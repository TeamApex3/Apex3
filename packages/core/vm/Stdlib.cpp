#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cctype>
#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <sstream>
#include <string>
#include <vector>

#include "common/ApiExtraUtils.h"
#include "common/ApiMoreUtils.h"
#include "common/ApiNames.h"
#include "common/Cache.h"
#include "common/Cron.h"
#include "common/CryptoExtra.h"
#include "common/Csv.h"
#include "common/Encoding.h"
#include "common/Fs.h"
#include "common/I18n.h"
#include "common/Mail.h"
#include "common/RateLimit.h"
#include "common/RequestUtils.h"
#include "common/SessionStore.h"
#include "common/TemplateText.h"
#include "common/Timer.h"
#include "common/Hmac.h"
#include "common/Platform.h"
#include "common/Proc.h"
#include "common/Http.h"
#include "common/Sha256.h"
#include "common/SqliteConn.h"
#include "common/TimeUtils.h"
#include "common/Upload.h"
#include "common/UrlUtils.h"
#include "common/Xml.h"
#include "common/Validation.h"
#include "common/ValueUtils.h"
#include "interp/Session.h"
#include "server/ErrorPage.h"
#include "server/WebSocket.h"
#include "vm/Vm.h"

namespace apex3 {
namespace {

class RootGuard {
public:
    RootGuard(Vm& vm, VmValue& value) : vm_(vm) { vm_.pushRoot(&value); }
    ~RootGuard() { vm_.popRoot(); }

private:
    RootGuard(const RootGuard&);
    RootGuard& operator=(const RootGuard&);
    Vm& vm_;
};

const std::string& argString(Vm& vm, VmValue* args, int index,
                             const char* fname, const Span& span) {
    if (!args[index].isObjKind(VmObject::KString)) {
        vm.runtimeError(span, std::string(fname) + "() expects a string");
    }
    return static_cast<StringObj*>(args[index].obj)->value;
}

ArrayObj* argArray(Vm& vm, VmValue* args, int index, const char* fname,
                   const Span& span) {
    if (!args[index].isObjKind(VmObject::KArray)) {
        vm.runtimeError(span, std::string(fname) + "() expects an array");
    }
    return static_cast<ArrayObj*>(args[index].obj);
}

std::string lowerAsciiVm(const std::string& value) {
    std::string out = value;
    for (std::size_t i = 0; i < out.size(); ++i) {
        if (out[i] >= 'A' && out[i] <= 'Z')
            out[i] = static_cast<char>(out[i] - 'A' + 'a');
    }
    return out;
}

double argNumber(Vm& vm, VmValue* args, int index, const char* fname,
                 const Span& span) {
    if (!vmutil::isNumber(args[index])) {
        vm.runtimeError(span, std::string(fname) + "() expects a number");
    }
    return vmutil::toDouble(args[index]);
}

std::vector<double> collectNumbers(Vm& vm, VmValue* args, int index,
                                   const char* fname, const Span& span) {
    ArrayObj* array = argArray(vm, args, index, fname, span);
    std::vector<double> values;
    for (std::size_t i = 0; i < array->items.size(); ++i) {
        if (!vmutil::isNumber(array->items[i]))
            vm.runtimeError(span, std::string(fname) + "() expects numbers");
        values.push_back(vmutil::toDouble(array->items[i]));
    }
    return values;
}

long long argIntHandle(Vm& vm, VmValue* args, int index, const char* fname,
                       const Span& span) {
    if (args[index].type != VmValue::Type::Int) {
        vm.runtimeError(span, std::string(fname) + "() expects an integer handle");
    }
    return args[index].integer;
}

// A callback passed to a functional array method. Mirrors the tree engine's
// check so the runtime error text stays byte-identical in both engines.
void argCallback(Vm& vm, VmValue* args, int index, const char* fname,
                 const Span& span) {
    if (!args[index].isObjKind(VmObject::KClosure) &&
        !args[index].isObjKind(VmObject::KNative) &&
        !args[index].isObjKind(VmObject::KBound)) {
        vm.runtimeError(span, std::string(fname) + "() expects a function");
    }
}

// Converts an Apex3 scalar into a SQLite bind parameter. Booleans bind as the
// integers 1/0. Mirror of the tree helper in Interpreter.cpp — the runtime
// error text must stay byte-identical between both engines.
SqliteParam sqliteParamOf(Vm& vm, const VmValue& v, const Span& span,
                          const char* fname) {
    switch (v.type) {
    case VmValue::Type::Nil: return SqliteParam::makeNull();
    case VmValue::Type::Bool: return SqliteParam::makeInt(v.boolean ? 1 : 0);
    case VmValue::Type::Int: return SqliteParam::makeInt(v.integer);
    case VmValue::Type::Float: return SqliteParam::makeFloat(v.number);
    case VmValue::Type::Obj:
        if (v.isObjKind(VmObject::KString)) {
            return SqliteParam::makeText(static_cast<StringObj*>(v.obj)->value);
        }
        break;
    }
    vm.runtimeError(span, std::string(fname) +
                              "() parameters must be scalar values");
    return SqliteParam::makeNull(); // unreachable (runtimeError is noreturn)
}

// Converts an Apex3 scalar into a generic Db bind parameter. Same conversion
// rules as sqliteParamOf (bool -> 1/0, nil -> NULL, non-scalars rejected) so
// the runtime error stays byte-identical in both engines.
DbParam dbParamOf(Vm& vm, const VmValue& v, const Span& span,
                  const char* fname) {
    switch (v.type) {
    case VmValue::Type::Nil: return DbParam::makeNull();
    case VmValue::Type::Bool: return DbParam::makeInt(v.boolean ? 1 : 0);
    case VmValue::Type::Int: return DbParam::makeInt(v.integer);
    case VmValue::Type::Float: return DbParam::makeFloat(v.number);
    case VmValue::Type::Obj:
        if (v.isObjKind(VmObject::KString)) {
            return DbParam::makeText(static_cast<StringObj*>(v.obj)->value);
        }
        break;
    }
    vm.runtimeError(span, std::string(fname) +
                              "() parameters must be scalar values");
    return DbParam::makeNull(); // unreachable (runtimeError is noreturn)
}

// Shared implementation of the http.post/put/delete/request natives. Mirror of
// the tree helper in Interpreter.cpp — argument positions and error text must
// stay byte-identical between both engines. Returns [status, body].
VmValue httpCall(Vm& vm, VmValue* args, int argc, const Span& span,
                 const char* fname, const char* signature, const char* method,
                 int minArgs, int maxArgs) {
    std::string name(fname);
    if (argc < minArgs || argc > maxArgs) {
        vm.runtimeError(span, signature);
    }
    int urlIndex = method ? 0 : 1; // http.request carries the verb in args[0]
    if (!method && !args[0].isObjKind(VmObject::KString)) {
        vm.runtimeError(span, name + "() expects a string method");
    }
    if (!args[urlIndex].isObjKind(VmObject::KString)) {
        vm.runtimeError(span, name + "() expects a string URL");
    }
    std::string verb =
        method ? method : static_cast<StringObj*>(args[0].obj)->value;
    std::string url = static_cast<StringObj*>(args[urlIndex].obj)->value;
    std::string body;
    int bodyIndex = urlIndex + 1;
    if (argc > bodyIndex) {
        if (!args[bodyIndex].isObjKind(VmObject::KString)) {
            vm.runtimeError(span, name + "() expects a string body");
        }
        body = static_cast<StringObj*>(args[bodyIndex].obj)->value;
    }
    std::string headerLines;
    int headersIndex = bodyIndex + 1;
    if (argc > headersIndex) {
        if (!args[headersIndex].isObjKind(VmObject::KArray)) {
            vm.runtimeError(span, name + "() expects an array of header strings");
        }
        ArrayObj* entries = static_cast<ArrayObj*>(args[headersIndex].obj);
        for (std::size_t i = 0; i < entries->items.size(); ++i) {
            if (!entries->items[i].isObjKind(VmObject::KString)) {
                vm.runtimeError(span, name + "() header entries must be strings");
            }
            if (i) headerLines += "\r\n";
            headerLines += static_cast<StringObj*>(entries->items[i].obj)->value;
        }
    }
    HttpResponse response = Http::request(verb, url, body, headerLines);
    if (!response.ok) {
        vm.runtimeError(span, name + "() request failed: " + response.error);
    }
    ArrayObj* array = vm.newArray();
    VmValue value = VmValue::makeObj(array);
    RootGuard guard(vm, value);
    array->items.push_back(VmValue::makeInt(response.status));
    array->items.push_back(VmValue::makeObj(vm.newString(response.body)));
    return value;
}

std::string jsonEscape(const std::string& text) {
    std::string out;
    out.reserve(text.size() + 8);
    for (std::size_t i = 0; i < text.size(); ++i) {
        char c = text[i];
        switch (c) {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        case '\b': out += "\\b"; break;
        case '\f': out += "\\f"; break;
        default:
            if (static_cast<unsigned char>(c) < 0x20) {
                char buffer[8];
                std::snprintf(buffer, sizeof(buffer), "\\u%04x",
                              static_cast<unsigned>(static_cast<unsigned char>(c)));
                out += buffer;
            } else {
                out += c;
            }
        }
    }
    return out;
}

void jsonAppend(Vm& vm, const VmValue& value, std::string& out, int depth,
                const Span& span) {
    if (depth > 64) vm.runtimeError(span, "json.stringify() too deep");
    switch (value.type) {
    case VmValue::Type::Nil: out += "null"; return;
    case VmValue::Type::Bool: out += value.boolean ? "true" : "false"; return;
    case VmValue::Type::Int: out += std::to_string(value.integer); return;
    case VmValue::Type::Float: {
        if (!std::isfinite(value.number)) {
            out += "null";
            return;
        }
        std::ostringstream stream;
        stream << value.number;
        out += stream.str();
        return;
    }
    case VmValue::Type::Obj:
        switch (value.obj->kind) {
        case VmObject::KString:
            out += '"';
            out += jsonEscape(static_cast<StringObj*>(value.obj)->value);
            out += '"';
            return;
        case VmObject::KArray: {
            ArrayObj* array = static_cast<ArrayObj*>(value.obj);
            out += '[';
            for (std::size_t i = 0; i < array->items.size(); ++i) {
                if (i) out += ',';
                jsonAppend(vm, array->items[i], out, depth + 1, span);
            }
            out += ']';
            return;
        }
        case VmObject::KInstance: {
            InstanceObj* instance = static_cast<InstanceObj*>(value.obj);
            out += '{';
            bool first = true;
            for (std::unordered_map<std::string, VmValue>::iterator it =
                     instance->fields.begin();
                 it != instance->fields.end(); ++it) {
                if (!first) out += ',';
                first = false;
                out += '"';
                out += jsonEscape(it->first);
                out += "\":";
                jsonAppend(vm, it->second, out, depth + 1, span);
            }
            out += '}';
            return;
        }
        default:
            out += "null";
            return;
        }
    }
    out += "null";
}

void skipJsonSpace(const std::string& text, std::size_t& pos) {
    while (pos < text.size() &&
           (text[pos] == ' ' || text[pos] == '\t' || text[pos] == '\n' ||
            text[pos] == '\r')) {
        ++pos;
    }
}

void appendUtf8(std::string& out, unsigned long codepoint) {
    if (codepoint < 0x80) {
        out += static_cast<char>(codepoint);
    } else if (codepoint < 0x800) {
        out += static_cast<char>(0xc0 | (codepoint >> 6));
        out += static_cast<char>(0x80 | (codepoint & 0x3f));
    } else {
        out += static_cast<char>(0xe0 | (codepoint >> 12));
        out += static_cast<char>(0x80 | ((codepoint >> 6) & 0x3f));
        out += static_cast<char>(0x80 | (codepoint & 0x3f));
    }
}

VmValue jsonParseValue(Vm& vm, const std::string& text, std::size_t& pos,
                       const Span& span, int depth);

void jsonExpect(Vm& vm, const std::string& text, std::size_t& pos, char c,
                const Span& span) {
    skipJsonSpace(text, pos);
    if (pos >= text.size() || text[pos] != c) {
        vm.runtimeError(span, "json.parse() invalid JSON");
    }
    ++pos;
}

std::string jsonParseString(Vm& vm, const std::string& text, std::size_t& pos,
                            const Span& span) {
    if (pos >= text.size() || text[pos] != '"') {
        vm.runtimeError(span, "json.parse() invalid JSON");
    }
    ++pos;
    std::string out;
    while (pos < text.size()) {
        char c = text[pos];
        if (c == '"') {
            ++pos;
            return out;
        }
        if (c == '\\') {
            ++pos;
            if (pos >= text.size()) {
                vm.runtimeError(span, "json.parse() invalid JSON");
            }
            char esc = text[pos++];
            switch (esc) {
            case '"': out += '"'; break;
            case '\\': out += '\\'; break;
            case '/': out += '/'; break;
            case 'b': out += '\b'; break;
            case 'f': out += '\f'; break;
            case 'n': out += '\n'; break;
            case 'r': out += '\r'; break;
            case 't': out += '\t'; break;
            case 'u': {
                if (pos + 4 > text.size()) {
                    vm.runtimeError(span, "json.parse() invalid JSON");
                }
                unsigned long codepoint = 0;
                for (int i = 0; i < 4; ++i) {
                    char h = text[pos + static_cast<std::size_t>(i)];
                    int digit = (h >= '0' && h <= '9')    ? h - '0'
                                : (h >= 'a' && h <= 'f')  ? h - 'a' + 10
                                : (h >= 'A' && h <= 'F')  ? h - 'A' + 10
                                                          : -1;
                    if (digit < 0) {
                        vm.runtimeError(span, "json.parse() invalid JSON");
                    }
                    codepoint = codepoint * 16 + static_cast<unsigned long>(digit);
                }
                pos += 4;
                appendUtf8(out, codepoint);
                break;
            }
            default:
                vm.runtimeError(span, "json.parse() invalid JSON");
            }
            continue;
        }
        out += c;
        ++pos;
    }
    vm.runtimeError(span, "json.parse() invalid JSON");
    return out;
}

VmValue jsonParseValue(Vm& vm, const std::string& text, std::size_t& pos,
                       const Span& span, int depth) {
    if (depth > 64) vm.runtimeError(span, "json.parse() too deep");
    skipJsonSpace(text, pos);
    if (pos >= text.size()) vm.runtimeError(span, "json.parse() invalid JSON");

    char c = text[pos];
    if (c == 'n') {
        if (text.compare(pos, 4, "null") != 0) {
            vm.runtimeError(span, "json.parse() invalid JSON");
        }
        pos += 4;
        return VmValue::makeNil();
    }
    if (c == 't') {
        if (text.compare(pos, 4, "true") != 0) {
            vm.runtimeError(span, "json.parse() invalid JSON");
        }
        pos += 4;
        return VmValue::makeBool(true);
    }
    if (c == 'f') {
        if (text.compare(pos, 5, "false") != 0) {
            vm.runtimeError(span, "json.parse() invalid JSON");
        }
        pos += 5;
        return VmValue::makeBool(false);
    }
    if (c == '"') {
        std::string value = jsonParseString(vm, text, pos, span);
        StringObj* string = vm.newString(value);
        return VmValue::makeObj(string);
    }
    if (c == '-' || (c >= '0' && c <= '9')) {
        std::size_t start = pos;
        bool isFloat = false;
        if (text[pos] == '-') ++pos;
        while (pos < text.size() && text[pos] >= '0' && text[pos] <= '9') ++pos;
        if (pos < text.size() && text[pos] == '.') {
            isFloat = true;
            ++pos;
            while (pos < text.size() && text[pos] >= '0' && text[pos] <= '9') ++pos;
        }
        if (pos < text.size() && (text[pos] == 'e' || text[pos] == 'E')) {
            isFloat = true;
            ++pos;
            if (pos < text.size() && (text[pos] == '+' || text[pos] == '-')) ++pos;
            while (pos < text.size() && text[pos] >= '0' && text[pos] <= '9') ++pos;
        }
        std::string number = text.substr(start, pos - start);
        if (!isFloat) {
            return VmValue::makeInt(std::strtoll(number.c_str(), NULL, 10));
        }
        return VmValue::makeFloat(std::strtod(number.c_str(), NULL));
    }
    if (c == '[') {
        ++pos;
        ArrayObj* array = vm.newArray();
        VmValue value = VmValue::makeObj(array);
        RootGuard guard(vm, value);
        skipJsonSpace(text, pos);
        if (pos < text.size() && text[pos] == ']') {
            ++pos;
            return value;
        }
        for (;;) {
            VmValue item = jsonParseValue(vm, text, pos, span, depth + 1);
            array->items.push_back(item);
            skipJsonSpace(text, pos);
            if (pos < text.size() && text[pos] == ',') {
                ++pos;
                continue;
            }
            if (pos < text.size() && text[pos] == ']') {
                ++pos;
                return value;
            }
            vm.runtimeError(span, "json.parse() invalid JSON");
        }
    }
    if (c == '{') {
        ++pos;
        ArrayObj* pairs = vm.newArray();
        VmValue value = VmValue::makeObj(pairs);
        RootGuard guard(vm, value);
        skipJsonSpace(text, pos);
        if (pos < text.size() && text[pos] == '}') {
            ++pos;
            return value;
        }
        for (;;) {
            skipJsonSpace(text, pos);
            std::string key = jsonParseString(vm, text, pos, span);
            jsonExpect(vm, text, pos, ':', span);
            VmValue item = jsonParseValue(vm, text, pos, span, depth + 1);

            ArrayObj* pair = vm.newArray();
            VmValue pairValue = VmValue::makeObj(pair);
            RootGuard pairGuard(vm, pairValue);
            StringObj* keyString = vm.newString(key);
            pair->items.push_back(VmValue::makeObj(keyString));
            pair->items.push_back(item);
            pairs->items.push_back(pairValue);

            skipJsonSpace(text, pos);
            if (pos < text.size() && text[pos] == ',') {
                ++pos;
                continue;
            }
            if (pos < text.size() && text[pos] == '}') {
                ++pos;
                return value;
            }
            vm.runtimeError(span, "json.parse() invalid JSON");
        }
    }
    vm.runtimeError(span, "json.parse() invalid JSON");
    return VmValue::makeNil();
}

long long parseTimeText(Vm& vm, const std::string& text,
                        const std::string& format, const Span& span) {
    std::tm parsed;
    std::memset(&parsed, 0, sizeof(parsed));
    parsed.tm_isdst = -1;
    std::size_t ti = 0;
    std::size_t fi = 0;
    while (fi < format.size()) {
        if (format[fi] == '%' && fi + 1 < format.size()) {
            char code = format[fi + 1];
            fi += 2;
            int digits = code == 'Y' ? 4 : 2;
            long long value = 0;
            int read = 0;
            while (read < digits && ti < text.size() && text[ti] >= '0' &&
                   text[ti] <= '9') {
                value = value * 10 + (text[ti] - '0');
                ++ti;
                ++read;
            }
            if (read != digits) {
                vm.runtimeError(span, "time.parse() could not parse text");
            }
            switch (code) {
            case 'Y': parsed.tm_year = static_cast<int>(value) - 1900; break;
            case 'm': parsed.tm_mon = static_cast<int>(value) - 1; break;
            case 'd': parsed.tm_mday = static_cast<int>(value); break;
            case 'H': parsed.tm_hour = static_cast<int>(value); break;
            case 'M': parsed.tm_min = static_cast<int>(value); break;
            case 'S': parsed.tm_sec = static_cast<int>(value); break;
            default:
                vm.runtimeError(span, "time.parse() unknown format");
            }
            continue;
        }
        if (ti >= text.size() || text[ti] != format[fi]) {
            vm.runtimeError(span, "time.parse() could not parse text");
        }
        ++ti;
        ++fi;
    }
    if (ti != text.size()) {
        vm.runtimeError(span, "time.parse() could not parse text");
    }
    std::time_t result = std::mktime(&parsed);
    if (result == static_cast<std::time_t>(-1)) {
        vm.runtimeError(span, "time.parse() could not parse text");
    }
    return static_cast<long long>(result);
}

std::string sliceText(const std::string& text, long long start, long long length) {
    long long size = static_cast<long long>(text.size());
    if (start < 0) start = size + start;
    if (start < 0) start = 0;
    if (start > size) start = size;
    long long end = length < 0 ? size : start + length;
    if (end > size) end = size;
    if (end < start) end = start;
    return text.substr(static_cast<std::size_t>(start),
                       static_cast<std::size_t>(end - start));
}

void registerStringNamespace(Vm& vm) {
    VmValue ns = vm.makeNamespace("string");
    vm.pushRoot(&ns);

    vm.addNamespaceField(ns, "upper", 1, [](Vm& vm, VmValue* args, int,
                                            const Span& span) {
        std::string text = argString(vm, args, 0, "string.upper", span);
        for (std::size_t i = 0; i < text.size(); ++i) {
            if (text[i] >= 'a' && text[i] <= 'z') text[i] -= 32;
        }
        return VmValue::makeObj(vm.newString(text));
    });
    vm.addNamespaceField(ns, "lower", 1, [](Vm& vm, VmValue* args, int,
                                            const Span& span) {
        std::string text = argString(vm, args, 0, "string.lower", span);
        for (std::size_t i = 0; i < text.size(); ++i) {
            if (text[i] >= 'A' && text[i] <= 'Z') text[i] += 32;
        }
        return VmValue::makeObj(vm.newString(text));
    });
    vm.addNamespaceField(ns, "trim", 1, [](Vm& vm, VmValue* args, int,
                                           const Span& span) {
        std::string text = argString(vm, args, 0, "string.trim", span);
        std::size_t start = 0;
        std::size_t end = text.size();
        while (start < end && (text[start] == ' ' || text[start] == '\t' ||
                               text[start] == '\n' || text[start] == '\r')) {
            ++start;
        }
        while (end > start && (text[end - 1] == ' ' || text[end - 1] == '\t' ||
                               text[end - 1] == '\n' || text[end - 1] == '\r')) {
            --end;
        }
        return VmValue::makeObj(vm.newString(text.substr(start, end - start)));
    });
    vm.addNamespaceField(ns, "split", 2, [](Vm& vm, VmValue* args, int,
                                            const Span& span) {
        const std::string& text = argString(vm, args, 0, "string.split", span);
        const std::string& separator =
            argString(vm, args, 1, "string.split", span);
        if (separator.empty()) {
            vm.runtimeError(span, "string.split() separator cannot be empty");
        }
        ArrayObj* array = vm.newArray();
        VmValue value = VmValue::makeObj(array);
        RootGuard guard(vm, value);
        std::size_t start = 0;
        for (;;) {
            std::size_t at = text.find(separator, start);
            std::string piece =
                at == std::string::npos ? text.substr(start)
                                        : text.substr(start, at - start);
            StringObj* item = vm.newString(piece);
            array->items.push_back(VmValue::makeObj(item));
            if (at == std::string::npos) break;
            start = at + separator.size();
        }
        return value;
    });
    vm.addNamespaceField(ns, "join", 2, [](Vm& vm, VmValue* args, int,
                                           const Span& span) {
        ArrayObj* array = argArray(vm, args, 0, "string.join", span);
        const std::string& separator =
            argString(vm, args, 1, "string.join", span);
        std::string out;
        for (std::size_t i = 0; i < array->items.size(); ++i) {
            if (i) out += separator;
            out += vm.stringify(array->items[i]);
        }
        return VmValue::makeObj(vm.newString(out));
    });
    vm.addNamespaceField(ns, "replace", 3, [](Vm& vm, VmValue* args, int,
                                              const Span& span) {
        std::string text = argString(vm, args, 0, "string.replace", span);
        const std::string& from = argString(vm, args, 1, "string.replace", span);
        const std::string& to = argString(vm, args, 2, "string.replace", span);
        if (from.empty()) {
            return VmValue::makeObj(vm.newString(text));
        }
        std::string out;
        std::size_t pos = 0;
        for (;;) {
            std::size_t at = text.find(from, pos);
            if (at == std::string::npos) {
                out += text.substr(pos);
                break;
            }
            out += text.substr(pos, at - pos);
            out += to;
            pos = at + from.size();
        }
        return VmValue::makeObj(vm.newString(out));
    });
    vm.addNamespaceField(ns, "indexOf", 2, [](Vm& vm, VmValue* args, int,
                                              const Span& span) {
        const std::string& text = argString(vm, args, 0, "string.indexOf", span);
        const std::string& needle =
            argString(vm, args, 1, "string.indexOf", span);
        std::size_t at = text.find(needle);
        return VmValue::makeInt(at == std::string::npos
                                    ? -1
                                    : static_cast<long long>(at));
    });
    vm.addNamespaceField(ns, "contains", 2, [](Vm& vm, VmValue* args, int,
                                               const Span& span) {
        const std::string& text =
            argString(vm, args, 0, "string.contains", span);
        const std::string& needle =
            argString(vm, args, 1, "string.contains", span);
        return VmValue::makeBool(text.find(needle) != std::string::npos);
    });
    vm.addNamespaceField(ns, "startsWith", 2, [](Vm& vm, VmValue* args, int,
                                                 const Span& span) {
        const std::string& text =
            argString(vm, args, 0, "string.startsWith", span);
        const std::string& prefix =
            argString(vm, args, 1, "string.startsWith", span);
        return VmValue::makeBool(text.size() >= prefix.size() &&
                                 text.compare(0, prefix.size(), prefix) == 0);
    });
    vm.addNamespaceField(ns, "endsWith", 2, [](Vm& vm, VmValue* args, int,
                                               const Span& span) {
        const std::string& text =
            argString(vm, args, 0, "string.endsWith", span);
        const std::string& suffix =
            argString(vm, args, 1, "string.endsWith", span);
        return VmValue::makeBool(
            text.size() >= suffix.size() &&
            text.compare(text.size() - suffix.size(), suffix.size(), suffix) == 0);
    });
    vm.addNamespaceField(ns, "slice", -1, [](Vm& vm, VmValue* args, int argc,
                                             const Span& span) {
        if (argc < 2 || argc > 3) {
            vm.runtimeError(span, "string.slice(s, start [, len]) has an invalid signature");
        }
        const std::string& text = argString(vm, args, 0, "string.slice", span);
        if (args[1].type != VmValue::Type::Int) {
            vm.runtimeError(span, "string.slice() start must be an integer");
        }
        long long length = -1;
        if (argc == 3) {
            if (args[2].type != VmValue::Type::Int) {
                vm.runtimeError(span, "string.slice() length must be an integer");
            }
            length = args[2].integer;
        }
        return VmValue::makeObj(
            vm.newString(sliceText(text, args[1].integer, length)));
    });
    vm.addNamespaceField(ns, "repeat", 2, [](Vm& vm, VmValue* args, int,
                                             const Span& span) {
        const std::string& text = argString(vm, args, 0, "string.repeat", span);
        if (args[1].type != VmValue::Type::Int) {
            vm.runtimeError(span, "string.repeat() count must be an integer");
        }
        long long count = args[1].integer;
        if (count < 0) vm.runtimeError(span, "string.repeat() cannot be negative");
        std::string out;
        for (long long i = 0; i < count; ++i) out += text;
        return VmValue::makeObj(vm.newString(out));
    });
    vm.addNamespaceField(ns, "padLeft", -1, [](Vm& vm, VmValue* args, int argc,
                                               const Span& span) {
        if (argc < 2 || argc > 3) {
            vm.runtimeError(span, "string.padLeft(s, len [, fill]) has an invalid signature");
        }
        std::string text = argString(vm, args, 0, "string.padLeft", span);
        if (args[1].type != VmValue::Type::Int) {
            vm.runtimeError(span, "string.padLeft() length must be an integer");
        }
        std::string fill = argc == 3 ? argString(vm, args, 2, "string.padLeft", span)
                                     : std::string(" ");
        if (fill.empty()) vm.runtimeError(span, "string.padLeft() fill cannot be empty");
        long long target = args[1].integer;
        while (static_cast<long long>(text.size()) < target) {
            text = fill + text;
        }
        return VmValue::makeObj(vm.newString(text));
    });
    vm.addNamespaceField(ns, "padRight", -1, [](Vm& vm, VmValue* args, int argc,
                                                const Span& span) {
        if (argc < 2 || argc > 3) {
            vm.runtimeError(span, "string.padRight(s, len [, fill]) has an invalid signature");
        }
        std::string text = argString(vm, args, 0, "string.padRight", span);
        if (args[1].type != VmValue::Type::Int) {
            vm.runtimeError(span, "string.padRight() length must be an integer");
        }
        std::string fill = argc == 3 ? argString(vm, args, 2, "string.padRight", span)
                                     : std::string(" ");
        if (fill.empty()) vm.runtimeError(span, "string.padRight() fill cannot be empty");
        long long target = args[1].integer;
        while (static_cast<long long>(text.size()) < target) {
            text += fill;
        }
        return VmValue::makeObj(vm.newString(text));
    });
    vm.addNamespaceField(ns, "toInt", 1, [](Vm& vm, VmValue* args, int,
                                            const Span& span) {
        const std::string& text = argString(vm, args, 0, "string.toInt", span);
        return VmValue::makeInt(std::strtoll(text.c_str(), NULL, 10));
    });
    vm.addNamespaceField(ns, "toFloat", 1, [](Vm& vm, VmValue* args, int,
                                              const Span& span) {
        const std::string& text = argString(vm, args, 0, "string.toFloat", span);
        return VmValue::makeFloat(std::strtod(text.c_str(), NULL));
    });

    // Canonical html.escape / html.attr come from these two legacy fields.
    auto escapeHtml = [](const std::string& text) {
        std::string out;
        out.reserve(text.size() + 8);
        const char* entities[] = {"&amp;", "&lt;", "&gt;", "&quot;", "&#39;"};
        const char chars[] = {'&', '<', '>', '"', '\''};
        for (std::size_t i = 0; i < text.size(); ++i) {
            bool replaced = false;
            for (int k = 0; k < 5; ++k) {
                if (text[i] == chars[k]) { out += entities[k]; replaced = true; break; }
            }
            if (!replaced) out += text[i];
        }
        return out;
    };
    vm.addNamespaceField(ns, "html", 1, [escapeHtml](Vm& vm, VmValue* args, int,
                                                       const Span& span) {
        return VmValue::makeObj(vm.newString(
            escapeHtml(argString(vm, args, 0, "html.escape", span))));
    });
    vm.addNamespaceField(ns, "htmlAttr", 1, [escapeHtml](Vm& vm, VmValue* args,
                                                          int, const Span& span) {
        return VmValue::makeObj(vm.newString(
            escapeHtml(argString(vm, args, 0, "html.attr", span))));
    });
    vm.addNamespaceField(ns, "slug", 1, [](Vm& vm, VmValue* args, int,
                                            const Span& span) {
        std::string text = argString(vm, args, 0, "text.slug", span);
        std::string out;
        bool dash = false;
        for (std::size_t i = 0; i < text.size(); ++i) {
            unsigned char c = static_cast<unsigned char>(text[i]);
            if (std::isalnum(c)) {
                out += static_cast<char>(std::tolower(c));
                dash = false;
            } else if (!dash && !out.empty()) {
                out += '-';
                dash = true;
            }
        }
        while (!out.empty() && out[out.size() - 1] == '-') out.erase(out.size() - 1);
        return VmValue::makeObj(vm.newString(out));
    });
    vm.addNamespaceField(ns, "truncate", 2, [](Vm& vm, VmValue* args, int,
                                                const Span& span) {
        std::string text = argString(vm, args, 0, "text.truncate", span);
        if (args[1].type != VmValue::Type::Int) {
            vm.runtimeError(span, "E304", "text.truncate() expects an integer length");
        }
        std::size_t limit = args[1].integer < 0 ? 0
                                                 : static_cast<std::size_t>(args[1].integer);
        if (text.size() <= limit) return VmValue::makeObj(vm.newString(text));
        return VmValue::makeObj(vm.newString(text.substr(0, limit) + "..."));
    });
    vm.addNamespaceField(ns, "words", 1, [](Vm& vm, VmValue* args, int,
                                             const Span& span) -> VmValue {
        std::string text = argString(vm, args, 0, "text.words", span);
        std::vector<std::string> parts = valueutils::words(text);
        VmValue root = VmValue::makeObj(vm.newArray());
        RootGuard rootGuard(vm, root);
        ArrayObj* arr = static_cast<ArrayObj*>(root.obj);
        for (std::size_t i = 0; i < parts.size(); ++i)
            arr->items.push_back(VmValue::makeObj(vm.newString(parts[i])));
        return root;
    });
    vm.addNamespaceField(ns, "lines", 1, [](Vm& vm, VmValue* args, int,
                                             const Span& span) -> VmValue {
        std::string text = argString(vm, args, 0, "text.lines", span);
        std::vector<std::string> parts = valueutils::lines(text);
        VmValue root = VmValue::makeObj(vm.newArray());
        RootGuard rootGuard(vm, root);
        ArrayObj* arr = static_cast<ArrayObj*>(root.obj);
        for (std::size_t i = 0; i < parts.size(); ++i)
            arr->items.push_back(VmValue::makeObj(vm.newString(parts[i])));
        return root;
    });
    vm.addNamespaceField(ns, "camel", 1, [](Vm& vm, VmValue* args, int,
                                             const Span& span) -> VmValue {
        return VmValue::makeObj(
            vm.newString(valueutils::camel(argString(vm, args, 0, "text.camel", span))));
    });
    vm.addNamespaceField(ns, "snake", 1, [](Vm& vm, VmValue* args, int,
                                             const Span& span) -> VmValue {
        return VmValue::makeObj(
            vm.newString(valueutils::snake(argString(vm, args, 0, "text.snake", span))));
    });
    vm.addNamespaceField(ns, "reverse", 1, [](Vm& vm, VmValue* args, int,
                                               const Span& span) -> VmValue {
        return VmValue::makeObj(
            vm.newString(valueutils::reverse(argString(vm, args, 0, "text.reverse", span))));
    });
    vm.addNamespaceField(ns, "format", -1, [](Vm& vm, VmValue* args, int argc,
                                               const Span& span) -> VmValue {
        if (argc < 1) {
            vm.runtimeError(span, "text.format() expects a pattern string");
            return VmValue::makeNil();
        }
        std::string pattern = argString(vm, args, 0, "text.format", span);
        std::vector<std::string> values;
        for (int i = 1; i < argc; ++i) values.push_back(vm.stringify(args[i]));
        std::string out;
        if (!valueutils::format(pattern, values, out)) {
            vm.runtimeError(span,
                "text.format() placeholder count does not match arguments");
            return VmValue::makeNil();
        }
        return VmValue::makeObj(vm.newString(out));
    });

    vm.defineGlobal("string", ns);
    vm.popRoot();
}

void registerArrayNamespace(Vm& vm) {
    VmValue ns = vm.makeNamespace("array");
    vm.pushRoot(&ns);

    vm.addNamespaceField(ns, "push", 2, [](Vm& vm, VmValue* args, int,
                                           const Span& span) {
        ArrayObj* array = argArray(vm, args, 0, "array.push", span);
        array->items.push_back(args[1]);
        return args[0];
    });
    vm.addNamespaceField(ns, "pop", 1, [](Vm& vm, VmValue* args, int,
                                          const Span& span) {
        ArrayObj* array = argArray(vm, args, 0, "array.pop", span);
        if (array->items.empty()) {
            vm.runtimeError(span, "array.pop() cannot be empty");
        }
        VmValue value = array->items.back();
        array->items.pop_back();
        return value;
    });
    vm.addNamespaceField(ns, "insert", 3, [](Vm& vm, VmValue* args, int,
                                             const Span& span) {
        ArrayObj* array = argArray(vm, args, 0, "array.insert", span);
        if (args[1].type != VmValue::Type::Int) {
            vm.runtimeError(span, "array.insert() index must be an integer");
        }
        long long index = args[1].integer;
        if (index < 0) vm.runtimeError(span, "array.insert() negative index");
        if (static_cast<std::size_t>(index) > array->items.size()) {
            array->items.resize(static_cast<std::size_t>(index) + 1);
        }
        array->items.insert(
            array->items.begin() + static_cast<std::ptrdiff_t>(index), args[2]);
        return args[0];
    });
    vm.addNamespaceField(ns, "remove", 2, [](Vm& vm, VmValue* args, int,
                                             const Span& span) {
        ArrayObj* array = argArray(vm, args, 0, "array.remove", span);
        if (args[1].type != VmValue::Type::Int) {
            vm.runtimeError(span, "array.remove() index must be an integer");
        }
        long long index = args[1].integer;
        if (index < 0) vm.runtimeError(span, "array.remove() negative index");
        if (static_cast<std::size_t>(index) >= array->items.size()) {
            vm.runtimeError(span, "array.remove() index out of bounds");
        }
        VmValue value = array->items[static_cast<std::size_t>(index)];
        array->items.erase(array->items.begin() +
                           static_cast<std::ptrdiff_t>(index));
        return value;
    });
    vm.addNamespaceField(ns, "indexOf", 2, [](Vm& vm, VmValue* args, int,
                                              const Span& span) {
        ArrayObj* array = argArray(vm, args, 0, "array.indexOf", span);
        for (std::size_t i = 0; i < array->items.size(); ++i) {
            if (vmutil::valuesEqual(array->items[i], args[1])) {
                return VmValue::makeInt(static_cast<long long>(i));
            }
        }
        return VmValue::makeInt(-1);
    });
    vm.addNamespaceField(ns, "contains", 2, [](Vm& vm, VmValue* args, int,
                                               const Span& span) {
        ArrayObj* array = argArray(vm, args, 0, "array.contains", span);
        for (std::size_t i = 0; i < array->items.size(); ++i) {
            if (vmutil::valuesEqual(array->items[i], args[1])) {
                return VmValue::makeBool(true);
            }
        }
        return VmValue::makeBool(false);
    });
    vm.addNamespaceField(ns, "sort", 1, [](Vm& vm, VmValue* args, int,
                                           const Span& span) {
        ArrayObj* array = argArray(vm, args, 0, "array.sort", span);
        bool strings = false;
        bool numbers = false;
        for (std::size_t i = 0; i < array->items.size(); ++i) {
            const VmValue& item = array->items[i];
            if (item.isObjKind(VmObject::KString)) strings = true;
            else if (vmutil::isNumber(item)) numbers = true;
            else vm.runtimeError(span, "array.sort() only accepts numbers or strings");
        }
        if (strings && numbers) {
            vm.runtimeError(span, "array.sort() cannot sort mixed types");
        }
        std::vector<VmValue> items = array->items;
        if (strings) {
            std::sort(items.begin(), items.end(),
                      [](const VmValue& a, const VmValue& b) {
                          return static_cast<StringObj*>(a.obj)->value <
                                 static_cast<StringObj*>(b.obj)->value;
                      });
        } else {
            std::sort(items.begin(), items.end(),
                      [](const VmValue& a, const VmValue& b) {
                          return vmutil::toDouble(a) < vmutil::toDouble(b);
                      });
        }
        array->items = items;
        return args[0];
    });
    vm.addNamespaceField(ns, "reverse", 1, [](Vm& vm, VmValue* args, int,
                                              const Span& span) {
        ArrayObj* array = argArray(vm, args, 0, "array.reverse", span);
        std::vector<VmValue> items = array->items;
        std::reverse(items.begin(), items.end());
        array->items = items;
        return args[0];
    });
    vm.addNamespaceField(ns, "slice", -1, [](Vm& vm, VmValue* args, int argc,
                                             const Span& span) {
        if (argc < 2 || argc > 3) {
            vm.runtimeError(span, "array.slice(a, start [, len]) has an invalid signature");
        }
        ArrayObj* array = argArray(vm, args, 0, "array.slice", span);
        if (args[1].type != VmValue::Type::Int) {
            vm.runtimeError(span, "array.slice() start must be an integer");
        }
        long long size = static_cast<long long>(array->items.size());
        long long start = args[1].integer;
        if (start < 0) start = size + start;
        if (start < 0) start = 0;
        if (start > size) start = size;
        long long length = -1;
        if (argc == 3) {
            if (args[2].type != VmValue::Type::Int) {
                vm.runtimeError(span, "array.slice() length must be an integer");
            }
            length = args[2].integer;
        }
        long long end = length < 0 ? size : start + length;
        if (end > size) end = size;
        if (end < start) end = start;

        ArrayObj* out = vm.newArray();
        VmValue value = VmValue::makeObj(out);
        RootGuard guard(vm, value);
        for (long long i = start; i < end; ++i) {
            out->items.push_back(array->items[static_cast<std::size_t>(i)]);
        }
        return value;
    });
    vm.addNamespaceField(ns, "concat", 2, [](Vm& vm, VmValue* args, int,
                                             const Span& span) {
        ArrayObj* left = argArray(vm, args, 0, "array.concat", span);
        ArrayObj* right = argArray(vm, args, 1, "array.concat", span);
        ArrayObj* out = vm.newArray();
        VmValue value = VmValue::makeObj(out);
        RootGuard guard(vm, value);
        out->items.reserve(left->items.size() + right->items.size());
        for (std::size_t i = 0; i < left->items.size(); ++i) {
            out->items.push_back(left->items[i]);
        }
        for (std::size_t i = 0; i < right->items.size(); ++i) {
            out->items.push_back(right->items[i]);
        }
        return value;
    });
    vm.addNamespaceField(ns, "clear", 1, [](Vm& vm, VmValue* args, int,
                                            const Span& span) {
        ArrayObj* array = argArray(vm, args, 0, "array.clear", span);
        array->items.clear();
        return args[0];
    });

    // Functional helpers. Callbacks receive (item) for map/filter/find/some/
    // every and (acc, item) for reduce. The tree engine uses the same
    // signatures, so the same script runs identically in both engines.
    vm.addNamespaceField(ns, "map", 2, [](Vm& vm, VmValue* args, int,
                                          const Span& span) {
        ArrayObj* array = argArray(vm, args, 0, "array.map", span);
        argCallback(vm, args, 1, "array.map", span);
        VmValue out = VmValue::makeObj(vm.newArray());
        RootGuard guard(vm, out);
        ArrayObj* result = static_cast<ArrayObj*>(out.obj);
        result->items.reserve(array->items.size());
        for (std::size_t i = 0; i < array->items.size(); ++i) {
            std::vector<VmValue> cbArgs(1, array->items[i]);
            VmValue mapped = vm.callExternal(args[1], cbArgs);
            RootGuard mappedGuard(vm, mapped);
            result->items.push_back(mapped);
        }
        return out;
    });
    vm.addNamespaceField(ns, "filter", 2, [](Vm& vm, VmValue* args, int,
                                             const Span& span) {
        ArrayObj* array = argArray(vm, args, 0, "array.filter", span);
        argCallback(vm, args, 1, "array.filter", span);
        VmValue out = VmValue::makeObj(vm.newArray());
        RootGuard guard(vm, out);
        ArrayObj* result = static_cast<ArrayObj*>(out.obj);
        for (std::size_t i = 0; i < array->items.size(); ++i) {
            std::vector<VmValue> cbArgs(1, array->items[i]);
            if (vmutil::isTruthy(vm.callExternal(args[1], cbArgs))) {
                result->items.push_back(array->items[i]);
            }
        }
        return out;
    });
    vm.addNamespaceField(ns, "reduce", -1, [](Vm& vm, VmValue* args, int argc,
                                              const Span& span) {
        if (argc < 2 || argc > 3) {
            vm.runtimeError(span,
                "array.reduce(a, fn [, initial]) has an invalid signature");
        }
        ArrayObj* array = argArray(vm, args, 0, "array.reduce", span);
        argCallback(vm, args, 1, "array.reduce", span);
        std::size_t start = 0;
        VmValue acc;
        if (argc == 3) {
            acc = args[2];
        } else {
            if (array->items.empty()) {
                vm.runtimeError(span,
                    "array.reduce() of empty array with no initial value");
            }
            acc = array->items[0];
            start = 1;
        }
        RootGuard accGuard(vm, acc);
        for (std::size_t i = start; i < array->items.size(); ++i) {
            std::vector<VmValue> cbArgs;
            cbArgs.push_back(acc);
            cbArgs.push_back(array->items[i]);
            acc = vm.callExternal(args[1], cbArgs);
        }
        return acc;
    });
    vm.addNamespaceField(ns, "find", 2, [](Vm& vm, VmValue* args, int,
                                           const Span& span) {
        ArrayObj* array = argArray(vm, args, 0, "array.find", span);
        argCallback(vm, args, 1, "array.find", span);
        for (std::size_t i = 0; i < array->items.size(); ++i) {
            std::vector<VmValue> cbArgs(1, array->items[i]);
            if (vmutil::isTruthy(vm.callExternal(args[1], cbArgs))) {
                return array->items[i];
            }
        }
        return VmValue::makeNil();
    });
    vm.addNamespaceField(ns, "some", 2, [](Vm& vm, VmValue* args, int,
                                           const Span& span) {
        ArrayObj* array = argArray(vm, args, 0, "array.some", span);
        argCallback(vm, args, 1, "array.some", span);
        for (std::size_t i = 0; i < array->items.size(); ++i) {
            std::vector<VmValue> cbArgs(1, array->items[i]);
            if (vmutil::isTruthy(vm.callExternal(args[1], cbArgs))) {
                return VmValue::makeBool(true);
            }
        }
        return VmValue::makeBool(false);
    });
    vm.addNamespaceField(ns, "every", 2, [](Vm& vm, VmValue* args, int,
                                            const Span& span) {
        ArrayObj* array = argArray(vm, args, 0, "array.every", span);
        argCallback(vm, args, 1, "array.every", span);
        for (std::size_t i = 0; i < array->items.size(); ++i) {
            std::vector<VmValue> cbArgs(1, array->items[i]);
            if (!vmutil::isTruthy(vm.callExternal(args[1], cbArgs))) {
                return VmValue::makeBool(false);
            }
        }
        return VmValue::makeBool(true);
    });
    // Derived convenience helpers — unique/first/last/flatten/chunk/zip.
    vm.addNamespaceField(ns, "unique", 1, [](Vm& vm, VmValue* args, int,
                                             const Span& span) -> VmValue {
        ArrayObj* array = argArray(vm, args, 0, "arr.unique", span);
        VmValue root = VmValue::makeObj(vm.newArray());
        RootGuard rootGuard(vm, root);
        ArrayObj* out = static_cast<ArrayObj*>(root.obj);
        for (std::size_t i = 0; i < array->items.size(); ++i) {
            bool seen = false;
            for (std::size_t j = 0; j < out->items.size(); ++j) {
                if (vmutil::valuesEqual(out->items[j], array->items[i])) {
                    seen = true;
                    break;
                }
            }
            if (!seen) out->items.push_back(array->items[i]);
        }
        return root;
    });
    vm.addNamespaceField(ns, "first", 1, [](Vm& vm, VmValue* args, int,
                                            const Span& span) -> VmValue {
        ArrayObj* array = argArray(vm, args, 0, "arr.first", span);
        return array->items.empty() ? VmValue::makeNil() : array->items[0];
    });
    vm.addNamespaceField(ns, "last", 1, [](Vm& vm, VmValue* args, int,
                                           const Span& span) -> VmValue {
        ArrayObj* array = argArray(vm, args, 0, "arr.last", span);
        return array->items.empty() ? VmValue::makeNil()
                                    : array->items[array->items.size() - 1];
    });
    vm.addNamespaceField(ns, "flatten", 1, [](Vm& vm, VmValue* args, int,
                                              const Span& span) -> VmValue {
        ArrayObj* array = argArray(vm, args, 0, "arr.flatten", span);
        VmValue root = VmValue::makeObj(vm.newArray());
        RootGuard rootGuard(vm, root);
        ArrayObj* out = static_cast<ArrayObj*>(root.obj);
        for (std::size_t i = 0; i < array->items.size(); ++i) {
            const VmValue& item = array->items[i];
            if (item.isObjKind(VmObject::KArray)) {
                ArrayObj* inner = static_cast<ArrayObj*>(item.obj);
                for (std::size_t j = 0; j < inner->items.size(); ++j)
                    out->items.push_back(inner->items[j]);
            } else {
                out->items.push_back(item);
            }
        }
        return root;
    });
    vm.addNamespaceField(ns, "chunk", 2, [](Vm& vm, VmValue* args, int,
                                            const Span& span) -> VmValue {
        ArrayObj* array = argArray(vm, args, 0, "arr.chunk", span);
        if (args[1].type != VmValue::Type::Int) {
            vm.runtimeError(span, "arr.chunk() expects an integer");
            return VmValue::makeNil();
        }
        std::size_t size = args[1].integer < 1 ? 1
                                               : static_cast<std::size_t>(args[1].integer);
        VmValue root = VmValue::makeObj(vm.newArray());
        RootGuard rootGuard(vm, root);
        ArrayObj* out = static_cast<ArrayObj*>(root.obj);
        for (std::size_t i = 0; i < array->items.size(); i += size) {
            VmValue partValue = VmValue::makeObj(vm.newArray());
            RootGuard partGuard(vm, partValue);
            ArrayObj* part = static_cast<ArrayObj*>(partValue.obj);
            for (std::size_t j = i; j < array->items.size() && j < i + size; ++j)
                part->items.push_back(array->items[j]);
            out->items.push_back(partValue);
        }
        return root;
    });
    vm.addNamespaceField(ns, "zip", 2, [](Vm& vm, VmValue* args, int,
                                          const Span& span) -> VmValue {
        ArrayObj* a = argArray(vm, args, 0, "arr.zip", span);
        ArrayObj* b = argArray(vm, args, 1, "arr.zip", span);
        std::size_t n = a->items.size() < b->items.size() ? a->items.size()
                                                          : b->items.size();
        VmValue root = VmValue::makeObj(vm.newArray());
        RootGuard rootGuard(vm, root);
        ArrayObj* out = static_cast<ArrayObj*>(root.obj);
        for (std::size_t i = 0; i < n; ++i) {
            VmValue pairValue = VmValue::makeObj(vm.newArray());
            RootGuard pairGuard(vm, pairValue);
            ArrayObj* pair = static_cast<ArrayObj*>(pairValue.obj);
            pair->items.push_back(a->items[i]);
            pair->items.push_back(b->items[i]);
            out->items.push_back(pairValue);
        }
        return root;
    });

    vm.defineGlobal("array", ns);
    vm.popRoot();
}

// Assertions for `apex3 test`. A failed check raises the same RuntimeError as
// any other stdlib function, so the runner sees it as a diagnostic and the
// tree engine reports byte-identical text.
void registerTestNamespace(Vm& vm) {
    VmValue ns = vm.makeNamespace("test");
    vm.pushRoot(&ns);

    vm.addNamespaceField(ns, "eq", 2, [](Vm& vm, VmValue* args, int,
                                         const Span& span) {
        if (vmutil::valuesEqual(args[0], args[1])) return VmValue::makeBool(true);
        vm.runtimeError(span, "test.eq failed: expected '" + vm.stringify(args[1]) +
                                  "' but got '" + vm.stringify(args[0]) + "'");
        return VmValue::makeNil();
    });
    vm.addNamespaceField(ns, "ok", 1, [](Vm& vm, VmValue* args, int,
                                         const Span& span) {
        if (vmutil::isTruthy(args[0])) return VmValue::makeBool(true);
        vm.runtimeError(span, "test.ok failed: expected a truthy value");
        return VmValue::makeNil();
    });
    vm.addNamespaceField(ns, "no", 1, [](Vm& vm, VmValue* args, int,
                                         const Span& span) {
        if (!vmutil::isTruthy(args[0])) return VmValue::makeBool(true);
        vm.runtimeError(span, "test.no failed: expected a falsy value");
        return VmValue::makeNil();
    });
    vm.addNamespaceField(ns, "fail", 1, [](Vm& vm, VmValue* args, int,
                                           const Span& span) {
        vm.runtimeError(span, "test.fail: " + vm.stringify(args[0]));
        return VmValue::makeNil();
    });

    vm.defineGlobal("test", ns);
    vm.popRoot();
}

void registerMathNamespace(Vm& vm) {
    VmValue ns = vm.makeNamespace("math");
    vm.pushRoot(&ns);

    vm.addNamespaceField(ns, "abs", 1, [](Vm& vm, VmValue* args, int,
                                          const Span& span) {
        if (args[0].type == VmValue::Type::Int) {
            long long v = args[0].integer;
            return VmValue::makeInt(v < 0 ? -v : v);
        }
        return VmValue::makeFloat(
            std::fabs(argNumber(vm, args, 0, "math.abs", span)));
    });
    vm.addNamespaceField(ns, "floor", 1, [](Vm& vm, VmValue* args, int,
                                            const Span& span) {
        return VmValue::makeInt(static_cast<long long>(
            std::floor(argNumber(vm, args, 0, "math.floor", span))));
    });
    vm.addNamespaceField(ns, "ceil", 1, [](Vm& vm, VmValue* args, int,
                                           const Span& span) {
        return VmValue::makeInt(static_cast<long long>(
            std::ceil(argNumber(vm, args, 0, "math.ceil", span))));
    });
    vm.addNamespaceField(ns, "round", 1, [](Vm& vm, VmValue* args, int,
                                            const Span& span) {
        return VmValue::makeInt(static_cast<long long>(
            std::round(argNumber(vm, args, 0, "math.round", span))));
    });
    vm.addNamespaceField(ns, "trunc", 1, [](Vm& vm, VmValue* args, int,
                                            const Span& span) {
        return VmValue::makeInt(static_cast<long long>(
            std::trunc(argNumber(vm, args, 0, "math.trunc", span))));
    });
    vm.addNamespaceField(ns, "sign", 1, [](Vm& vm, VmValue* args, int,
                                           const Span& span) {
        double v = argNumber(vm, args, 0, "math.sign", span);
        return VmValue::makeInt(v > 0 ? 1 : (v < 0 ? -1 : 0));
    });
    vm.addNamespaceField(ns, "min", -1, [](Vm& vm, VmValue* args, int argc,
                                           const Span& span) {
        if (argc < 1) vm.runtimeError(span, "math.min() expects at least one value");
        double best = argNumber(vm, args, 0, "math.min", span);
        for (int i = 1; i < argc; ++i) {
            double v = argNumber(vm, args, i, "math.min", span);
            if (v < best) best = v;
        }
        if (args[0].type == VmValue::Type::Int) {
            bool allInt = true;
            for (int i = 0; i < argc; ++i) {
                if (args[i].type != VmValue::Type::Int) allInt = false;
            }
            if (allInt) {
                long long bestInt = args[0].integer;
                for (int i = 1; i < argc; ++i) {
                    if (args[i].integer < bestInt) bestInt = args[i].integer;
                }
                return VmValue::makeInt(bestInt);
            }
        }
        return VmValue::makeFloat(best);
    });
    vm.addNamespaceField(ns, "max", -1, [](Vm& vm, VmValue* args, int argc,
                                           const Span& span) {
        if (argc < 1) vm.runtimeError(span, "math.max() expects at least one value");
        double best = argNumber(vm, args, 0, "math.max", span);
        for (int i = 1; i < argc; ++i) {
            double v = argNumber(vm, args, i, "math.max", span);
            if (v > best) best = v;
        }
        if (args[0].type == VmValue::Type::Int) {
            bool allInt = true;
            for (int i = 0; i < argc; ++i) {
                if (args[i].type != VmValue::Type::Int) allInt = false;
            }
            if (allInt) {
                long long bestInt = args[0].integer;
                for (int i = 1; i < argc; ++i) {
                    if (args[i].integer > bestInt) bestInt = args[i].integer;
                }
                return VmValue::makeInt(bestInt);
            }
        }
        return VmValue::makeFloat(best);
    });
    vm.addNamespaceField(ns, "pow", 2, [](Vm& vm, VmValue* args, int,
                                          const Span& span) {
        double base = argNumber(vm, args, 0, "math.pow", span);
        double exponent = argNumber(vm, args, 1, "math.pow", span);
        return VmValue::makeFloat(std::pow(base, exponent));
    });
    vm.addNamespaceField(ns, "sqrt", 1, [](Vm& vm, VmValue* args, int,
                                           const Span& span) {
        double v = argNumber(vm, args, 0, "math.sqrt", span);
        if (v < 0) vm.runtimeError(span, "math.sqrt() cannot be negative");
        return VmValue::makeFloat(std::sqrt(v));
    });
    vm.addNamespaceField(ns, "random", 0, [](Vm&, VmValue*, int, const Span&) {
        static bool seeded = false;
        if (!seeded) {
            std::srand(static_cast<unsigned int>(std::time(NULL)));
            seeded = true;
        }
        return VmValue::makeFloat(
            static_cast<double>(std::rand()) / static_cast<double>(RAND_MAX));
    });

    vm.addNamespaceField(ns, "clamp", 3, [](Vm& vm, VmValue* args, int,
                                            const Span& span) {
        double v = argNumber(vm, args, 0, "math.clamp", span);
        double lo = argNumber(vm, args, 1, "math.clamp", span);
        double hi = argNumber(vm, args, 2, "math.clamp", span);
        if (v < lo) v = lo;
        if (v > hi) v = hi;
        if (args[0].type == VmValue::Type::Int &&
            args[1].type == VmValue::Type::Int &&
            args[2].type == VmValue::Type::Int) {
            return VmValue::makeInt(static_cast<long long>(v));
        }
        return VmValue::makeFloat(v);
    });
    vm.addNamespaceField(ns, "randomInt", 2, [](Vm& vm, VmValue* args, int,
                                                const Span& span) {
        if (args[0].type != VmValue::Type::Int ||
            args[1].type != VmValue::Type::Int) {
            vm.runtimeError(span, "math.randomInt() expects two integers");
        }
        long long lo = args[0].integer;
        long long hi = args[1].integer;
        if (hi < lo) { long long t = lo; lo = hi; hi = t; }
        static bool seeded = false;
        if (!seeded) { std::srand(static_cast<unsigned int>(std::time(NULL))); seeded = true; }
        long long range = hi - lo + 1;
        return VmValue::makeInt(lo + (std::rand() % static_cast<int>(range)));
    });
    vm.addNamespaceField(ns, "lerp", 3, [](Vm& vm, VmValue* args, int,
                                           const Span& span) {
        double a = argNumber(vm, args, 0, "math.lerp", span);
        double b = argNumber(vm, args, 1, "math.lerp", span);
        double t = argNumber(vm, args, 2, "math.lerp", span);
        return VmValue::makeFloat(a + (b - a) * t);
    });
    vm.addNamespaceField(ns, "sum", 1, [](Vm& vm, VmValue* args, int,
                                          const Span& span) {
        std::vector<double> values = collectNumbers(vm, args, 0, "math.sum", span);
        return VmValue::makeFloat(valueutils::sum(values));
    });
    vm.addNamespaceField(ns, "avg", 1, [](Vm& vm, VmValue* args, int,
                                          const Span& span) {
        std::vector<double> values = collectNumbers(vm, args, 0, "math.avg", span);
        return VmValue::makeFloat(valueutils::average(values));
    });
    vm.addNamespaceField(ns, "median", 1, [](Vm& vm, VmValue* args, int,
                                             const Span& span) {
        std::vector<double> values = collectNumbers(vm, args, 0, "math.median", span);
        return VmValue::makeFloat(valueutils::median(values));
    });

    vm.defineGlobal("math", ns);
    vm.popRoot();
}

void registerTimeNamespace(Vm& vm) {
    VmValue ns = vm.makeNamespace("time");
    vm.pushRoot(&ns);

    vm.addNamespaceField(ns, "now", 0, [](Vm& vm, VmValue*, int, const Span&) {
        std::time_t t = std::time(NULL);
        std::tm* local = std::localtime(&t);
        char buffer[32];
        buffer[0] = '\0';
        if (local) {
            std::strftime(buffer, sizeof(buffer), "%Y-%m-%d %H:%M:%S", local);
        }
        return VmValue::makeObj(vm.newString(buffer));
    });
    vm.addNamespaceField(ns, "today", 0, [](Vm& vm, VmValue*, int, const Span&) {
        std::time_t t = std::time(NULL);
        std::tm* local = std::localtime(&t);
        char buffer[16];
        buffer[0] = '\0';
        if (local) std::strftime(buffer, sizeof(buffer), "%Y-%m-%d", local);
        return VmValue::makeObj(vm.newString(buffer));
    });
    vm.addNamespaceField(ns, "epoch", 0, [](Vm&, VmValue*, int, const Span&) {
        return VmValue::makeInt(static_cast<long long>(std::time(NULL)));
    });
    vm.addNamespaceField(ns, "format", -1, [](Vm& vm, VmValue* args, int argc,
                                              const Span& span) {
        if (argc < 1 || argc > 2) {
            vm.runtimeError(span, "time.format(ts [, fmt]) has an invalid signature");
        }
        if (args[0].type != VmValue::Type::Int) {
            vm.runtimeError(span, "time.format() timestamp must be an integer");
        }
        std::string format = "%Y-%m-%d %H:%M:%S";
        if (argc == 2) format = argString(vm, args, 1, "time.format", span);
        std::time_t t = static_cast<std::time_t>(args[0].integer);
        std::tm* local = std::localtime(&t);
        if (!local) vm.runtimeError(span, "time.format() could not resolve time");
        std::vector<char> buffer(128);
        if (std::strftime(buffer.data(), buffer.size(), format.c_str(), local) == 0) {
            vm.runtimeError(span, "time.format() invalid output or format");
        }
        return VmValue::makeObj(vm.newString(buffer.data()));
    });
    vm.addNamespaceField(ns, "parse", -1, [](Vm& vm, VmValue* args, int argc,
                                             const Span& span) {
        if (argc < 1 || argc > 2) {
            vm.runtimeError(span, "time.parse(text [, fmt]) has an invalid signature");
        }
        const std::string& text = argString(vm, args, 0, "time.parse", span);
        std::string format = "%Y-%m-%d %H:%M:%S";
        if (argc == 2) format = argString(vm, args, 1, "time.parse", span);
        return VmValue::makeInt(parseTimeText(vm, text, format, span));
    });

    vm.addNamespaceField(ns, "sleep", 1, [](Vm& vm, VmValue* args, int,
                                             const Span& span) {
        if (args[0].type != VmValue::Type::Int) {
            vm.runtimeError(span, "time.sleep() expects milliseconds");
        }
        platform::sleepMs(args[0].integer < 0 ? 0 : args[0].integer);
        return VmValue::makeNil();
    });
    vm.addNamespaceField(ns, "setTimeout", 2, [](Vm& vm, VmValue* args, int,
                                                  const Span& span) {
        if (args[0].type != VmValue::Type::Obj || args[1].type != VmValue::Type::Int) {
            vm.runtimeError(span, "setTimeout(fn, ms) expects a function and milliseconds");
        }
        return VmValue::makeInt(vm.addTimer(args[0], args[1].integer, 0));
    });
    vm.addNamespaceField(ns, "setInterval", 2, [](Vm& vm, VmValue* args, int,
                                                   const Span& span) {
        if (args[0].type != VmValue::Type::Obj || args[1].type != VmValue::Type::Int) {
            vm.runtimeError(span, "setInterval(fn, ms) expects a function and milliseconds");
        }
        return VmValue::makeInt(vm.addTimer(args[0], args[1].integer,
                                            static_cast<int>(args[1].integer)));
    });
    vm.addNamespaceField(ns, "clearTimeout", 1, [](Vm& vm, VmValue* args, int,
                                                    const Span&) {
        return VmValue::makeBool(args[0].type == VmValue::Type::Int &&
                                 vm.cancelTimer(static_cast<int>(args[0].integer)));
    });
    vm.addNamespaceField(ns, "clearInterval", 1, [](Vm& vm, VmValue* args, int,
                                                     const Span&) {
        return VmValue::makeBool(args[0].type == VmValue::Type::Int &&
                                 vm.cancelTimer(static_cast<int>(args[0].integer)));
    });

    vm.defineGlobal("time", ns);
    vm.popRoot();

    auto addTimerGlobal = [&vm](const char* name, int arity, VmNativeFn fn) {
        vm.addNative(name, arity, fn);
    };
    addTimerGlobal("setTimeout", 2, [](Vm& vm, VmValue* args, int,
                                       const Span&) {
        return VmValue::makeInt(vm.addTimer(args[0], args[1].integer, 0));
    });
    addTimerGlobal("setInterval", 2, [](Vm& vm, VmValue* args, int,
                                        const Span&) {
        return VmValue::makeInt(vm.addTimer(args[0], args[1].integer,
                                            static_cast<int>(args[1].integer)));
    });
    addTimerGlobal("clearTimeout", 1, [](Vm& vm, VmValue* args, int,
                                         const Span&) {
        return VmValue::makeBool(args[0].type == VmValue::Type::Int &&
                                 vm.cancelTimer(static_cast<int>(args[0].integer)));
    });
    addTimerGlobal("clearInterval", 1, [](Vm& vm, VmValue* args, int,
                                          const Span&) {
        return VmValue::makeBool(args[0].type == VmValue::Type::Int &&
                                 vm.cancelTimer(static_cast<int>(args[0].integer)));
    });
}

void registerJsonNamespace(Vm& vm) {
    VmValue ns = vm.makeNamespace("json");
    vm.pushRoot(&ns);

    vm.addNamespaceField(ns, "stringify", 1, [](Vm& vm, VmValue* args, int,
                                                const Span& span) {
        std::string out;
        jsonAppend(vm, args[0], out, 0, span);
        return VmValue::makeObj(vm.newString(out));
    });
    vm.addNamespaceField(ns, "parse", 1, [](Vm& vm, VmValue* args, int,
                                            const Span& span) {
        const std::string& text = argString(vm, args, 0, "json.parse", span);
        std::size_t pos = 0;
        VmValue value = jsonParseValue(vm, text, pos, span, 0);
        skipJsonSpace(text, pos);
        if (pos != text.size()) {
            vm.runtimeError(span, "json.parse() invalid JSON");
        }
        return value;
    });
    vm.addNamespaceField(ns, "keys", 1, [](Vm& vm, VmValue* args, int,
                                           const Span& span) -> VmValue {
        ArrayObj* object = argArray(vm, args, 0, "json.keys", span);
        VmValue root = VmValue::makeObj(vm.newArray());
        RootGuard rootGuard(vm, root);
        ArrayObj* out = static_cast<ArrayObj*>(root.obj);
        for (std::size_t i = 0; i < object->items.size(); ++i) {
            if (!object->items[i].isObjKind(VmObject::KArray)) {
                vm.runtimeError(span, "json.keys() expects an object");
                return VmValue::makeNil();
            }
            ArrayObj* p = static_cast<ArrayObj*>(object->items[i].obj);
            if (p->items.empty() || !p->items[0].isObjKind(VmObject::KString)) {
                vm.runtimeError(span, "json.keys() expects an object");
                return VmValue::makeNil();
            }
            out->items.push_back(p->items[0]);
        }
        return root;
    });
    vm.addNamespaceField(ns, "values", 1, [](Vm& vm, VmValue* args, int,
                                             const Span& span) -> VmValue {
        ArrayObj* object = argArray(vm, args, 0, "json.values", span);
        VmValue root = VmValue::makeObj(vm.newArray());
        RootGuard rootGuard(vm, root);
        ArrayObj* out = static_cast<ArrayObj*>(root.obj);
        for (std::size_t i = 0; i < object->items.size(); ++i) {
            if (!object->items[i].isObjKind(VmObject::KArray)) {
                vm.runtimeError(span, "json.values() expects an object");
                return VmValue::makeNil();
            }
            ArrayObj* pair = static_cast<ArrayObj*>(object->items[i].obj);
            if (pair->items.size() < 2) {
                vm.runtimeError(span, "json.values() expects an object");
                return VmValue::makeNil();
            }
            out->items.push_back(pair->items[1]);
        }
        return root;
    });
    vm.addNamespaceField(ns, "merge", 2, [](Vm& vm, VmValue* args, int,
                                            const Span& span) -> VmValue {
        ArrayObj* a = argArray(vm, args, 0, "json.merge", span);
        ArrayObj* b = argArray(vm, args, 1, "json.merge", span);
        VmValue root = VmValue::makeObj(vm.newArray());
        RootGuard rootGuard(vm, root);
        ArrayObj* out = static_cast<ArrayObj*>(root.obj);
        for (int source = 0; source < 2; ++source) {
            ArrayObj* obj = source == 0 ? a : b;
            for (std::size_t i = 0; i < obj->items.size(); ++i) {
                if (!obj->items[i].isObjKind(VmObject::KArray)) {
                    vm.runtimeError(span, "json.merge() expects two objects");
                    return VmValue::makeNil();
                }
                ArrayObj* pair = static_cast<ArrayObj*>(obj->items[i].obj);
                if (pair->items.size() < 2 ||
                    !pair->items[0].isObjKind(VmObject::KString)) {
                    vm.runtimeError(span, "json.merge() expects two objects");
                    return VmValue::makeNil();
                }
                VmValue newPairValue = VmValue::makeObj(vm.newArray());
                RootGuard pairGuard(vm, newPairValue);
                ArrayObj* newPair = static_cast<ArrayObj*>(newPairValue.obj);
                newPair->items.push_back(pair->items[0]);
                newPair->items.push_back(pair->items[1]);
                bool replaced = false;
                for (std::size_t j = 0; j < out->items.size(); ++j) {
                    ArrayObj* existing = static_cast<ArrayObj*>(out->items[j].obj);
                    if (vmutil::valuesEqual(existing->items[0], newPair->items[0])) {
                        out->items[j] = newPairValue;
                        replaced = true;
                        break;
                    }
                }
                if (!replaced) out->items.push_back(newPairValue);
            }
        }
        return root;
    });

    vm.defineGlobal("json", ns);
    vm.popRoot();
}

void registerHttpNamespace(Vm& vm) {
    VmValue ns = vm.makeNamespace("http");
    vm.pushRoot(&ns);

    vm.addNamespaceField(ns, "get", 1, [](Vm& vm, VmValue* args, int,
                                          const Span& span) {
        if (!args[0].isObjKind(VmObject::KString)) {
            vm.runtimeError(span, "http.get() expects a string URL");
        }
        const std::string& url = static_cast<StringObj*>(args[0].obj)->value;
        HttpResponse response = Http::get(url);
        if (!response.ok) {
            vm.runtimeError(span,
                            "http.get() request failed: " + response.error);
        }
        ArrayObj* array = vm.newArray();
        VmValue value = VmValue::makeObj(array);
        RootGuard guard(vm, value);
        array->items.push_back(VmValue::makeInt(response.status));
        StringObj* body = vm.newString(response.body);
        array->items.push_back(VmValue::makeObj(body));
        return value;
    });

    vm.addNamespaceField(ns, "post", -1, [](Vm& vm, VmValue* args, int argc,
                                            const Span& span) {
        return httpCall(vm, args, argc, span, "http.post",
                        "http.post(url [, body [, headers]]) has an invalid signature",
                        "POST", 1, 3);
    });

    vm.addNamespaceField(ns, "put", -1, [](Vm& vm, VmValue* args, int argc,
                                           const Span& span) {
        return httpCall(vm, args, argc, span, "http.put",
                        "http.put(url [, body [, headers]]) has an invalid signature",
                        "PUT", 1, 3);
    });

    vm.addNamespaceField(ns, "delete", -1, [](Vm& vm, VmValue* args, int argc,
                                              const Span& span) {
        return httpCall(vm, args, argc, span, "http.delete",
                        "http.delete(url [, body [, headers]]) has an invalid signature",
                        "DELETE", 1, 3);
    });

    vm.addNamespaceField(ns, "request", -1, [](Vm& vm, VmValue* args, int argc,
                                               const Span& span) {
        return httpCall(vm, args, argc, span, "http.request",
                        "http.request(method, url [, body [, headers]]) has an invalid signature",
                        NULL, 2, 4);
    });

    vm.defineGlobal("http", ns);
    vm.popRoot();
}

void registerSqliteNamespace(Vm& vm) {
    VmValue ns = vm.makeNamespace("sqlite");
    vm.pushRoot(&ns);

    vm.addNamespaceField(ns, "version", 0, [](Vm& vm, VmValue*, int,
                                              const Span&) {
        SqliteConn conn;
        return VmValue::makeObj(vm.newString(conn.getVersion()));
    });

    vm.addNamespaceField(ns, "open", 1, [](Vm& vm, VmValue* args, int,
                                           const Span& span) {
        if (!args[0].isObjKind(VmObject::KString)) {
            vm.runtimeError(span, "sqlite.open() expects a string path");
        }
        const std::string& path =
            static_cast<StringObj*>(args[0].obj)->value;
        std::string error;
        long long handle = vm.sqliteOpen(path, error);
        if (handle == 0) {
            vm.runtimeError(span, "sqlite.open() failed: " + error);
        }
        return VmValue::makeInt(handle);
    });

    vm.addNamespaceField(ns, "close", 1, [](Vm& vm, VmValue* args, int,
                                            const Span& span) {
        long long handle = argIntHandle(vm, args, 0, "sqlite.close", span);
        if (!vm.sqliteClose(handle)) {
            vm.runtimeError(span, "sqlite.close() invalid handle");
        }
        return VmValue::makeNil();
    });

    vm.addNamespaceField(ns, "exec", -1, [](Vm& vm, VmValue* args, int argc,
                                            const Span& span) {
        if (argc < 2 || argc > 3) {
            vm.runtimeError(span,
                            "sqlite.exec(db, sql [, params]) has an invalid signature");
        }
        long long handle = argIntHandle(vm, args, 0, "sqlite.exec", span);
        if (!args[1].isObjKind(VmObject::KString)) {
            vm.runtimeError(span, "sqlite.exec() expects a string SQL");
        }
        const std::string& sql =
            static_cast<StringObj*>(args[1].obj)->value;
        SqliteConn* conn = vm.sqliteConn(handle);
        if (!conn) vm.runtimeError(span, "sqlite.exec() invalid handle");
        std::string error;
        if (argc == 3) {
            // Parameterized form: one statement, ? placeholders, exact count.
            if (!args[2].isObjKind(VmObject::KArray)) {
                vm.runtimeError(span,
                                "sqlite.exec() expects an array of parameters");
            }
            ArrayObj* values = static_cast<ArrayObj*>(args[2].obj);
            std::vector<SqliteParam> params;
            params.reserve(values->items.size());
            for (std::size_t i = 0; i < values->items.size(); ++i) {
                params.push_back(
                    sqliteParamOf(vm, values->items[i], span, "sqlite.exec"));
            }
            if (!conn->execPrepared(sql, params, &error)) {
                vm.runtimeError(span, "sqlite.exec() failed: " + error);
            }
        } else if (!conn->exec(sql, &error)) {
            vm.runtimeError(span, "sqlite.exec() failed: " + error);
        }
        return VmValue::makeNil();
    });

    vm.addNamespaceField(ns, "query", -1, [](Vm& vm, VmValue* args, int argc,
                                             const Span& span) {
        if (argc < 2 || argc > 3) {
            vm.runtimeError(span,
                            "sqlite.query(db, sql [, params]) has an invalid signature");
        }
        long long handle = argIntHandle(vm, args, 0, "sqlite.query", span);
        if (!args[1].isObjKind(VmObject::KString)) {
            vm.runtimeError(span, "sqlite.query() expects a string SQL");
        }
        const std::string& sql =
            static_cast<StringObj*>(args[1].obj)->value;
        SqliteConn* conn = vm.sqliteConn(handle);
        if (!conn) vm.runtimeError(span, "sqlite.query() invalid handle");
        std::vector<SqliteParam> params;
        if (argc == 3) {
            if (!args[2].isObjKind(VmObject::KArray)) {
                vm.runtimeError(span,
                                "sqlite.query() expects an array of parameters");
            }
            ArrayObj* values = static_cast<ArrayObj*>(args[2].obj);
            params.reserve(values->items.size());
            for (std::size_t i = 0; i < values->items.size(); ++i) {
                params.push_back(
                    sqliteParamOf(vm, values->items[i], span, "sqlite.query"));
            }
        }
        // One prepare pass supplies header + rows for both argument forms.
        SqliteConn::QueryResult result;
        std::string error;
        if (!conn->queryPrepared(sql, params, result, error)) {
            vm.runtimeError(span, "sqlite.query() failed: " + error);
        }
        // Result shape: first row is the column header, the rest are data rows.
        VmValue outValue = VmValue::makeObj(vm.newArray());
        RootGuard outGuard(vm, outValue);
        ArrayObj* out = static_cast<ArrayObj*>(outValue.obj);
        VmValue headerValue = VmValue::makeObj(vm.newArray());
        RootGuard headerGuard(vm, headerValue);
        ArrayObj* headerArr = static_cast<ArrayObj*>(headerValue.obj);
        for (std::size_t i = 0; i < result.header.size(); ++i) {
            headerArr->items.push_back(VmValue::makeObj(vm.newString(result.header[i])));
        }
        out->items.push_back(headerValue);
        for (std::size_t r = 0; r < result.rows.size(); ++r) {
            VmValue rowValue = VmValue::makeObj(vm.newArray());
            RootGuard rowGuard(vm, rowValue);
            ArrayObj* rowArr = static_cast<ArrayObj*>(rowValue.obj);
            for (std::size_t c = 0; c < result.rows[r].values.size(); ++c) {
                rowArr->items.push_back(
                    VmValue::makeObj(vm.newString(result.rows[r].values[c])));
            }
            out->items.push_back(rowValue);
        }
        return outValue;
    });

    vm.addNamespaceField(ns, "lastId", 1, [](Vm& vm, VmValue* args, int,
                                             const Span& span) {
        long long handle = argIntHandle(vm, args, 0, "sqlite.lastId", span);
        SqliteConn* conn = vm.sqliteConn(handle);
        if (!conn) vm.runtimeError(span, "sqlite.lastId() invalid handle");
        return VmValue::makeInt(conn->lastInsertId());
    });

    vm.addNamespaceField(ns, "changes", 1, [](Vm& vm, VmValue* args, int,
                                              const Span& span) {
        long long handle = argIntHandle(vm, args, 0, "sqlite.changes", span);
        SqliteConn* conn = vm.sqliteConn(handle);
        if (!conn) vm.runtimeError(span, "sqlite.changes() invalid handle");
        return VmValue::makeInt(conn->changes());
    });

    // Transaction shortcuts: BEGIN / COMMIT / ROLLBACK with engine-identical
    // error prefixes (e.g. "sqlite.begin() failed: ...").
    auto addTx = [&vm](VmValue& nsValue, const char* name, const char* sql) {
        std::string fname = std::string("sqlite.") + name;
        vm.addNamespaceField(nsValue, name, 1,
                             [fname, sql](Vm& vm, VmValue* args, int,
                                          const Span& span) {
            long long handle = argIntHandle(vm, args, 0, fname.c_str(), span);
            SqliteConn* conn = vm.sqliteConn(handle);
            if (!conn) vm.runtimeError(span, fname + "() invalid handle");
            std::string error;
            if (!conn->exec(sql, &error)) {
                vm.runtimeError(span, fname + "() failed: " + error);
            }
            return VmValue::makeNil();
        });
    };
    addTx(ns, "begin", "BEGIN");
    addTx(ns, "commit", "COMMIT");
    addTx(ns, "rollback", "ROLLBACK");

    vm.defineGlobal("sqlite", ns);
    vm.popRoot();
}

void registerDbNamespace(Vm& vm) {
    VmValue ns = vm.makeNamespace("db");
    vm.pushRoot(&ns);

    vm.addNamespaceField(ns, "drivers", 0, [](Vm& vm, VmValue*, int,
                                              const Span&) {
        std::vector<std::string> names = usableDbDrivers();
        VmValue outValue = VmValue::makeObj(vm.newArray());
        RootGuard guard(vm, outValue);
        ArrayObj* out = static_cast<ArrayObj*>(outValue.obj);
        for (std::size_t i = 0; i < names.size(); ++i) {
            out->items.push_back(VmValue::makeObj(vm.newString(names[i])));
        }
        return outValue;
    });

    // db.open() | db.open(name) | db.open(dsn [, user [, password]])
    vm.addNamespaceField(ns, "open", -1, [](Vm& vm, VmValue* args, int argc,
                                            const Span& span) {
        std::string error;
        long long handle = 0;
        if (argc == 0) {
            handle = vm.dbOpenNamed(std::string(), error);
        } else if (argc == 1) {
            if (!args[0].isObjKind(VmObject::KString)) {
                vm.runtimeError(span, "db.open() expects a string name or DSN");
            }
            const std::string& name =
                static_cast<StringObj*>(args[0].obj)->value;
            if (name.find(':') == std::string::npos) {
                // No driver prefix => a connection declared in config.xml.
                handle = vm.dbOpenNamed(name, error);
            } else {
                DbOptions options;
                if (!parseDbDsn(name, options, error)) {
                    vm.runtimeError(span, "db.open() failed: " + error);
                }
                handle = vm.dbOpen(options, error);
            }
        } else {
            if (!args[0].isObjKind(VmObject::KString)) {
                vm.runtimeError(span, "db.open() expects a string name or DSN");
            }
            if (!args[1].isObjKind(VmObject::KString)) {
                vm.runtimeError(span, "db.open() expects a string user");
            }
            if (argc > 2 && !args[2].isObjKind(VmObject::KString)) {
                vm.runtimeError(span, "db.open() expects a string password");
            }
            DbOptions options;
            const std::string& dsn =
                static_cast<StringObj*>(args[0].obj)->value;
            if (!parseDbDsn(dsn, options, error)) {
                vm.runtimeError(span, "db.open() failed: " + error);
            }
            options.user = static_cast<StringObj*>(args[1].obj)->value;
            if (argc > 2) {
                options.password = static_cast<StringObj*>(args[2].obj)->value;
            }
            handle = vm.dbOpen(options, error);
        }
        if (handle == 0) vm.runtimeError(span, "db.open() failed: " + error);
        return VmValue::makeInt(handle);
    });

    vm.addNamespaceField(ns, "driver", 1, [](Vm& vm, VmValue* args, int,
                                             const Span& span) {
        long long handle = argIntHandle(vm, args, 0, "db.driver", span);
        DbConn* conn = vm.dbConn(handle);
        if (!conn) vm.runtimeError(span, "db.driver() invalid handle");
        return VmValue::makeObj(vm.newString(conn->driver()));
    });

    vm.addNamespaceField(ns, "version", 1, [](Vm& vm, VmValue* args, int,
                                              const Span& span) {
        long long handle = argIntHandle(vm, args, 0, "db.version", span);
        DbConn* conn = vm.dbConn(handle);
        if (!conn) vm.runtimeError(span, "db.version() invalid handle");
        return VmValue::makeObj(vm.newString(conn->version()));
    });

    vm.addNamespaceField(ns, "close", 1, [](Vm& vm, VmValue* args, int,
                                            const Span& span) {
        long long handle = argIntHandle(vm, args, 0, "db.close", span);
        if (!vm.dbClose(handle)) {
            vm.runtimeError(span, "db.close() invalid handle");
        }
        return VmValue::makeNil();
    });

    vm.addNamespaceField(ns, "exec", -1, [](Vm& vm, VmValue* args, int argc,
                                            const Span& span) {
        if (argc < 2 || argc > 3) {
            vm.runtimeError(span,
                            "db.exec(db, sql [, params]) has an invalid signature");
        }
        long long handle = argIntHandle(vm, args, 0, "db.exec", span);
        if (!args[1].isObjKind(VmObject::KString)) {
            vm.runtimeError(span, "db.exec() expects a string SQL");
        }
        DbConn* conn = vm.dbConn(handle);
        if (!conn) vm.runtimeError(span, "db.exec() invalid handle");
        const std::string& sql = static_cast<StringObj*>(args[1].obj)->value;
        std::string error;
        if (argc == 3) {
            if (!args[2].isObjKind(VmObject::KArray)) {
                vm.runtimeError(span,
                                "db.exec() expects an array of parameters");
            }
            ArrayObj* values = static_cast<ArrayObj*>(args[2].obj);
            std::vector<DbParam> params;
            params.reserve(values->items.size());
            for (std::size_t i = 0; i < values->items.size(); ++i) {
                params.push_back(
                    dbParamOf(vm, values->items[i], span, "db.exec"));
            }
            if (!conn->execPrepared(sql, params, &error)) {
                vm.runtimeError(span, "db.exec() failed: " + error);
            }
        } else if (!conn->exec(sql, &error)) {
            vm.runtimeError(span, "db.exec() failed: " + error);
        }
        return VmValue::makeNil();
    });

    // Shared by db.query / db.first / db.scalar, mirroring the tree engine.
    auto runDbQuery = [](Vm& vm, VmValue* args, int argc, const Span& span,
                         const char* fname, DbResult& result, bool& typed) {
        if (argc < 2 || argc > 4) {
            vm.runtimeError(span, std::string(fname) +
                "(db, sql [, params [, options]]) has an invalid signature");
        }
        long long handle = argIntHandle(vm, args, 0, fname, span);
        if (!args[1].isObjKind(VmObject::KString)) {
            vm.runtimeError(span, std::string(fname) + "() expects a string SQL");
        }
        DbConn* conn = vm.dbConn(handle);
        if (!conn) vm.runtimeError(span, std::string(fname) + "() invalid handle");
        const std::string& sql = static_cast<StringObj*>(args[1].obj)->value;
        std::vector<DbParam> params;
        if (argc >= 3) {
            if (!args[2].isObjKind(VmObject::KArray)) {
                vm.runtimeError(span,
                                std::string(fname) + "() expects an array of parameters");
            }
            ArrayObj* values = static_cast<ArrayObj*>(args[2].obj);
            params.reserve(values->items.size());
            for (std::size_t i = 0; i < values->items.size(); ++i) {
                params.push_back(dbParamOf(vm, values->items[i], span, fname));
            }
        }
        typed = false;
        if (argc == 4) {
            if (args[3].isObjKind(VmObject::KString)) {
                typed = static_cast<StringObj*>(args[3].obj)->value == "typed";
            } else if (args[3].isObjKind(VmObject::KInstance)) {
                InstanceObj* options = static_cast<InstanceObj*>(args[3].obj);
                std::unordered_map<std::string, VmValue>::const_iterator it =
                    options->fields.find("typed");
                if (it != options->fields.end() &&
                    it->second.type == VmValue::Type::Bool) {
                    typed = it->second.boolean;
                }
            } else {
                vm.runtimeError(span, std::string(fname) +
                    "() options must be a \"typed\" string or an object");
            }
        }
        std::string error;
        if (!conn->queryPrepared(sql, params, result, error, typed)) {
            vm.runtimeError(span, std::string(fname) + "() failed: " + error);
        }
    };
    auto dbCellValue = [](Vm& vm, const DbRow& row, std::size_t c,
                          bool typed) -> VmValue {
        if (!typed) return VmValue::makeObj(vm.newString(row.values[c]));
        const DbValue& cell = row.typed[c];
        switch (cell.kind) {
        case DbValue::Null:  return VmValue::makeNil();
        case DbValue::Int:   return VmValue::makeInt(cell.i);
        case DbValue::Float: return VmValue::makeFloat(cell.d);
        case DbValue::Text:
        case DbValue::Blob:  return VmValue::makeObj(vm.newString(cell.text));
        }
        return VmValue::makeNil();
    };
    auto dbRowValue = [&dbCellValue](Vm& vm, const DbRow& row, bool typed) -> VmValue {
        VmValue out = VmValue::makeObj(vm.newArray());
        RootGuard guard(vm, out);
        ArrayObj* arr = static_cast<ArrayObj*>(out.obj);
        for (std::size_t c = 0; c < row.values.size(); ++c) {
            arr->items.push_back(dbCellValue(vm, row, c, typed));
        }
        return out;
    };

    vm.addNamespaceField(ns, "query", -1, [&](Vm& vm, VmValue* args, int argc,
                                             const Span& span) {
        DbResult result;
        bool typed = false;
        runDbQuery(vm, args, argc, span, "db.query", result, typed);
        // Result shape: first row is the column header, the rest are data rows.
        VmValue outValue = VmValue::makeObj(vm.newArray());
        RootGuard outGuard(vm, outValue);
        ArrayObj* out = static_cast<ArrayObj*>(outValue.obj);
        VmValue headerValue = VmValue::makeObj(vm.newArray());
        RootGuard headerGuard(vm, headerValue);
        ArrayObj* headerArr = static_cast<ArrayObj*>(headerValue.obj);
        for (std::size_t i = 0; i < result.header.size(); ++i) {
            headerArr->items.push_back(
                VmValue::makeObj(vm.newString(result.header[i])));
        }
        out->items.push_back(headerValue);
        for (std::size_t r = 0; r < result.rows.size(); ++r) {
            VmValue rowValue = dbRowValue(vm, result.rows[r], typed);
            RootGuard rowGuard(vm, rowValue);
            out->items.push_back(rowValue);
        }
        return outValue;
    });

    vm.addNamespaceField(ns, "first", -1, [&](Vm& vm, VmValue* args, int argc,
                                             const Span& span) {
        DbResult result;
        bool typed = false;
        runDbQuery(vm, args, argc, span, "db.first", result, typed);
        if (result.rows.empty()) return VmValue::makeNil();
        VmValue row = dbRowValue(vm, result.rows[0], typed);
        RootGuard guard(vm, row);
        return row;
    });

    vm.addNamespaceField(ns, "scalar", -1, [&](Vm& vm, VmValue* args, int argc,
                                              const Span& span) {
        DbResult result;
        bool typed = false;
        runDbQuery(vm, args, argc, span, "db.scalar", result, typed);
        if (result.rows.empty() || result.rows[0].values.empty()) {
            return VmValue::makeNil();
        }
        VmValue cell = dbCellValue(vm, result.rows[0], 0, typed);
        RootGuard guard(vm, cell);
        return cell;
    });

    vm.addNamespaceField(ns, "poolStats", 0, [](Vm& vm, VmValue*, int,
                                               const Span&) {
        DbPool::Stats s = DbPool::instance().stats();
        VmValue out = VmValue::makeObj(vm.newArray());
        RootGuard guard(vm, out);
        ArrayObj* arr = static_cast<ArrayObj*>(out.obj);
        arr->items.push_back(VmValue::makeInt(static_cast<long long>(s.idle)));
        arr->items.push_back(VmValue::makeInt(static_cast<long long>(s.opened)));
        arr->items.push_back(VmValue::makeInt(static_cast<long long>(s.reused)));
        arr->items.push_back(VmValue::makeInt(static_cast<long long>(s.reaped)));
        return out;
    });

    // Nested transactions: the name is validated in the C++ layer.
    auto addSavepoint = [&](const char* name) {
        vm.addNamespaceField(ns, name, 2, [name](Vm& vm, VmValue* args, int,
                                                 const Span& span) {
            const std::string fname = std::string("db.") + name;
            long long handle = argIntHandle(vm, args, 0, fname.c_str(), span);
            if (!args[1].isObjKind(VmObject::KString)) {
                vm.runtimeError(span, fname + "() expects a string name");
            }
            DbConn* conn = vm.dbConn(handle);
            if (!conn) vm.runtimeError(span, fname + "() invalid handle");
            const std::string& spName = static_cast<StringObj*>(args[1].obj)->value;
            std::string error;
            bool ok = false;
            if (std::strcmp(name, "savepoint") == 0) {
                ok = conn->savepoint(spName, &error);
            } else if (std::strcmp(name, "release") == 0) {
                ok = conn->releaseSavepoint(spName, &error);
            } else {
                ok = conn->rollbackTo(spName, &error);
            }
            if (!ok) vm.runtimeError(span, fname + "() failed: " + error);
            return VmValue::makeNil();
        });
    };
    addSavepoint("savepoint");
    addSavepoint("release");
    addSavepoint("rollbackTo");

    vm.addNamespaceField(ns, "lastId", 1, [](Vm& vm, VmValue* args, int,
                                             const Span& span) {
        long long handle = argIntHandle(vm, args, 0, "db.lastId", span);
        DbConn* conn = vm.dbConn(handle);
        if (!conn) vm.runtimeError(span, "db.lastId() invalid handle");
        return VmValue::makeInt(conn->lastInsertId());
    });

    vm.addNamespaceField(ns, "changes", 1, [](Vm& vm, VmValue* args, int,
                                              const Span& span) {
        long long handle = argIntHandle(vm, args, 0, "db.changes", span);
        DbConn* conn = vm.dbConn(handle);
        if (!conn) vm.runtimeError(span, "db.changes() invalid handle");
        return VmValue::makeInt(conn->changes());
    });

    // Transaction shortcuts: BEGIN / COMMIT / ROLLBACK with engine-identical
    // error prefixes (e.g. "db.begin() failed: ...").
    auto addTx = [&vm](VmValue& nsValue, const char* name, const char* sql) {
        std::string fname = std::string("db.") + name;
        vm.addNamespaceField(nsValue, name, 1,
                             [fname, sql](Vm& vm, VmValue* args, int,
                                          const Span& span) {
            long long handle = argIntHandle(vm, args, 0, fname.c_str(), span);
            DbConn* conn = vm.dbConn(handle);
            if (!conn) vm.runtimeError(span, fname + "() invalid handle");
            std::string error;
            if (!conn->exec(sql, &error)) {
                vm.runtimeError(span, fname + "() failed: " + error);
            }
            return VmValue::makeNil();
        });
    };
    addTx(ns, "begin", "BEGIN");
    addTx(ns, "commit", "COMMIT");
    addTx(ns, "rollback", "ROLLBACK");

    // db.transaction(handle, fn) — BEGIN, call fn(), COMMIT. The error hook
    // rolls back even when an outer try/catch consumes the script error.
    struct VmTxGuard {
        Vm& vm;
        DbConn* conn;
        bool active;
        VmTxGuard(Vm& vmIn, DbConn* connIn) : vm(vmIn), conn(connIn), active(true) {}
        void rollback() {
            if (!active || !conn) return;
            std::string ignored;
            conn->exec("ROLLBACK", &ignored);
            active = false;
        }
        ~VmTxGuard() {
            vm.popErrorHook();
            rollback();
        }
    };
    vm.addNamespaceField(ns, "transaction", 2,
                         [](Vm& vm, VmValue* args, int, const Span& span) -> VmValue {
        long long handle = argIntHandle(vm, args, 0, "db.transaction", span);
        if (!args[1].isObjKind(VmObject::KClosure) &&
            !args[1].isObjKind(VmObject::KNative) &&
            !args[1].isObjKind(VmObject::KBound)) {
            vm.runtimeError(span, "db.transaction() expects a function");
        }
        DbConn* conn = vm.dbConn(handle);
        if (!conn) vm.runtimeError(span, "db.transaction() invalid handle");
        std::string error;
        if (!conn->exec("BEGIN", &error)) {
            vm.runtimeError(span, "db.transaction() BEGIN failed: " + error);
        }
        VmTxGuard guard(vm, conn);
        vm.pushErrorHook([&guard]() { guard.rollback(); });
        try {
            vm.callExternal(args[1], std::vector<VmValue>());
        } catch (RuntimeError&) {
            guard.rollback();
            throw;
        }
        if (!guard.active) return VmValue::makeNil(); // outer catch unwound
        if (!conn->exec("COMMIT", &error)) {
            vm.runtimeError(span, "db.transaction() COMMIT failed: " + error);
        }
        guard.active = false;
        return VmValue::makeNil();
    });

    vm.defineGlobal("db", ns);
    vm.popRoot();
}

void registerApex3Namespace(Vm& vm) {
    VmValue ns = vm.makeNamespace("Apex3");
    vm.pushRoot(&ns);

    vm.addNamespaceField(ns, "Info", -1, [](Vm& vm, VmValue* args, int argc,
                                            const Span& span) {
        if (argc > 1) {
            vm.runtimeError(span, "Info() expects zero or one argument");
        }
        std::vector<server::InfoRow> rows = server::collectInfoRows(
            "vm", vm.hasRequest(), vm.requestData().method,
            vm.requestData().path, static_cast<long long>(vm.errorCount()));
        if (argc == 1) {
            std::string key = args[0].isObjKind(VmObject::KString)
                                  ? static_cast<StringObj*>(args[0].obj)->value
                                  : vm.stringify(args[0]);
            for (std::size_t i = 0; i < rows.size(); ++i) {
                if (rows[i].key == key) {
                    if (key == "uptime" || key == "errors") {
                        return VmValue::makeInt(
                            std::strtoll(rows[i].value.c_str(), NULL, 10));
                    }
                    return VmValue::makeObj(vm.newString(rows[i].value));
                }
            }
            return VmValue::makeNil();
        }
        VmValue arrayValue = VmValue::makeObj(vm.newArray());
        RootGuard arrayGuard(vm, arrayValue);
        static_cast<ArrayObj*>(arrayValue.obj)->pageData = true;
        for (std::size_t i = 0; i < rows.size(); ++i) {
            VmValue pairValue = VmValue::makeObj(vm.newArray());
            RootGuard pairGuard(vm, pairValue);
            ArrayObj* pair = static_cast<ArrayObj*>(pairValue.obj);
            pair->items.push_back(VmValue::makeObj(vm.newString(rows[i].key)));
            pair->items.push_back(
                VmValue::makeObj(vm.newString(rows[i].value)));
            static_cast<ArrayObj*>(arrayValue.obj)->items.push_back(pairValue);
        }
        return arrayValue;
    });

    vm.defineGlobal("Apex3", ns);
    vm.popRoot();
}

void registerFsNamespace(Vm& vm) {
    VmValue ns = vm.makeNamespace("fs");
    vm.pushRoot(&ns);

    vm.addNamespaceField(ns, "readFile", 1, [](Vm& vm, VmValue* args, int,
                                                const Span& span) {
        if (!args[0].isObjKind(VmObject::KString)) {
            vm.runtimeError(span, "fs.readFile() expects a string path");
        }
        std::string path = static_cast<StringObj*>(args[0].obj)->value;
        std::string data;
        if (!fs::readFileBytes(path, data)) {
            vm.runtimeError(span, "fs.readFile() could not read file: " + path);
        }
        return VmValue::makeObj(vm.newString(data));
    });

    vm.addNamespaceField(ns, "writeFile", 2, [](Vm& vm, VmValue* args, int,
                                                 const Span& span) {
        if (!args[0].isObjKind(VmObject::KString)) {
            vm.runtimeError(span, "fs.writeFile() expects a string path");
        }
        if (!args[1].isObjKind(VmObject::KString)) {
            vm.runtimeError(span, "fs.writeFile() expects a string content");
        }
        std::string path = static_cast<StringObj*>(args[0].obj)->value;
        std::string content = static_cast<StringObj*>(args[1].obj)->value;
        if (!fs::writeFileBytes(path, content)) {
            vm.runtimeError(span, "fs.writeFile() could not write file: " + path);
        }
        return VmValue::makeNil();
    });

    vm.addNamespaceField(ns, "exists", 1, [](Vm& vm, VmValue* args, int,
                                              const Span& span) {
        if (!args[0].isObjKind(VmObject::KString)) {
            vm.runtimeError(span, "fs.exists() expects a string path");
        }
        return VmValue::makeBool(
            fs::exists(static_cast<StringObj*>(args[0].obj)->value));
    });

    vm.addNamespaceField(ns, "mkdir", 1, [](Vm& vm, VmValue* args, int,
                                             const Span& span) {
        if (!args[0].isObjKind(VmObject::KString)) {
            vm.runtimeError(span, "fs.mkdir() expects a string path");
        }
        std::string path = static_cast<StringObj*>(args[0].obj)->value;
        if (!fs::createDirectories(path)) {
            vm.runtimeError(span, "fs.mkdir() could not create directory: " + path);
        }
        return VmValue::makeNil();
    });

    vm.addNamespaceField(ns, "appendFile", 2, [](Vm& vm, VmValue* args, int,
                                                 const Span& span) {
        std::string path = argString(vm, args, 0, "fs.appendFile", span);
        std::string content = argString(vm, args, 1, "fs.appendFile", span);
        if (!fs::appendFileBytes(path, content))
            vm.runtimeError(span, "fs.appendFile() could not write file: " + path);
        return VmValue::makeNil();
    });

    vm.addNamespaceField(ns, "list", 1, [](Vm& vm, VmValue* args, int,
                                           const Span& span) {
        std::string path = argString(vm, args, 0, "fs.list", span);
        std::vector<fs::DirEntry> entries = fs::listDirectory(path);
        VmValue outValue = VmValue::makeObj(vm.newArray());
        RootGuard guard(vm, outValue);
        ArrayObj* out = static_cast<ArrayObj*>(outValue.obj);
        for (std::size_t i = 0; i < entries.size(); ++i) {
            VmValue itemValue = VmValue::makeObj(vm.alloc<InstanceObj>());
            RootGuard itemGuard(vm, itemValue);
            InstanceObj* item = static_cast<InstanceObj*>(itemValue.obj);
            item->fields["name"] =
                VmValue::makeObj(vm.newString(entries[i].name));
            item->fields["isDirectory"] =
                VmValue::makeBool(entries[i].isDirectory);
            out->items.push_back(itemValue);
        }
        return outValue;
    });

    vm.addNamespaceField(ns, "stat", 1, [](Vm& vm, VmValue* args, int,
                                           const Span& span) {
        std::string path = argString(vm, args, 0, "fs.stat", span);
        fs::Stat info = fs::stat(path);
        VmValue result = VmValue::makeObj(vm.alloc<InstanceObj>());
        RootGuard guard(vm, result);
        InstanceObj* object = static_cast<InstanceObj*>(result.obj);
        object->fields["exists"] = VmValue::makeBool(info.exists);
        object->fields["size"] = VmValue::makeInt(info.size);
        object->fields["modified"] = VmValue::makeInt(info.modified);
        object->fields["isDirectory"] = VmValue::makeBool(fs::isDirectory(path));
        return result;
    });

    vm.addNamespaceField(ns, "remove", 1, [](Vm& vm, VmValue* args, int,
                                             const Span& span) {
        std::string path = argString(vm, args, 0, "fs.remove", span);
        bool ok = fs::isDirectory(path) ? fs::removeDirectoryRecursive(path)
                                        : fs::removeFile(path);
        if (!ok)
            vm.runtimeError(span, "fs.remove() could not remove: " + path);
        return VmValue::makeNil();
    });

    vm.addNamespaceField(ns, "copy", 2, [](Vm& vm, VmValue* args, int,
                                           const Span& span) {
        std::string from = argString(vm, args, 0, "fs.copy", span);
        std::string to = argString(vm, args, 1, "fs.copy", span);
        if (!fs::copyFile(from, to, true))
            vm.runtimeError(span, "fs.copy() could not copy " + from + " to " + to);
        return VmValue::makeNil();
    });

    vm.addNamespaceField(ns, "glob", 1, [](Vm& vm, VmValue* args, int,
                                           const Span& span) {
        if (!args[0].isObjKind(VmObject::KString)) {
            vm.runtimeError(span, "fs.glob() expects a string pattern");
        }
        std::vector<std::string> matches = fs::glob(
            static_cast<StringObj*>(args[0].obj)->value);
        ArrayObj* out = vm.newArray();
        VmValue outValue = VmValue::makeObj(out);
        RootGuard guard(vm, outValue);
        for (std::size_t i = 0; i < matches.size(); ++i)
            out->items.push_back(VmValue::makeObj(vm.newString(matches[i])));
        return outValue;
    });
    vm.addNamespaceField(ns, "readJson", 1, [](Vm& vm, VmValue* args, int,
                                               const Span& span) -> VmValue {
        std::string path = argString(vm, args, 0, "fs.readJson", span);
        std::string text;
        if (!fs::readFileBytes(path, text)) {
            vm.runtimeError(span, "fs.readJson() could not read " + path);
            return VmValue::makeNil();
        }
        std::size_t pos = 0;
        VmValue value = jsonParseValue(vm, text, pos, span, 0);
        skipJsonSpace(text, pos);
        if (pos != text.size()) {
            vm.runtimeError(span, "fs.readJson() invalid JSON");
            return VmValue::makeNil();
        }
        return value;
    });
    vm.addNamespaceField(ns, "writeJson", 2, [](Vm& vm, VmValue* args, int,
                                                const Span& span) -> VmValue {
        std::string path = argString(vm, args, 0, "fs.writeJson", span);
        std::string text;
        jsonAppend(vm, args[1], text, 0, span);
        if (!fs::writeFileBytes(path, text)) {
            vm.runtimeError(span, "fs.writeJson() could not write " + path);
            return VmValue::makeNil();
        }
        return VmValue::makeNil();
    });

    vm.defineGlobal("fs", ns);
    vm.popRoot();
}

void registerCryptoNamespace(Vm& vm) {
    VmValue ns = vm.makeNamespace("crypto");
    vm.pushRoot(&ns);

    // Base64 encode/decode — identical algorithm to the tree interpreter so
    // crypto.base64*() stays in parity across engines.
    auto base64Encode = [](const std::string& data) -> std::string {
        static const char* table =
            "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
        std::string out;
        out.reserve(((data.size() + 2) / 3) * 4);
        for (std::size_t i = 0; i < data.size(); i += 3) {
            unsigned int b0 = (unsigned char)data[i];
            unsigned int b1 = (i + 1 < data.size()) ? (unsigned char)data[i + 1] : 0;
            unsigned int b2 = (i + 2 < data.size()) ? (unsigned char)data[i + 2] : 0;
            unsigned int triple = (b0 << 16) | (b1 << 8) | b2;
            out += table[(triple >> 18) & 0x3F];
            out += table[(triple >> 12) & 0x3F];
            out += (i + 1 < data.size()) ? table[(triple >> 6) & 0x3F] : '=';
            out += (i + 2 < data.size()) ? table[triple & 0x3F] : '=';
        }
        return out;
    };

    auto base64Decode = [](const std::string& data, std::string& out) -> bool {
        static const char* table =
            "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
        int v[256];
        for (int i = 0; i < 256; ++i) v[i] = -1;
        for (int i = 0; i < 64; ++i) v[(unsigned char)table[i]] = i;
        std::string buf;
        int bits = 0, bitcount = 0;
        for (std::size_t i = 0; i < data.size(); ++i) {
            unsigned char c = (unsigned char)data[i];
            if (c == '=') break;
            if (v[c] == -1) continue;
            bits = (bits << 6) | v[c];
            bitcount += 6;
            if (bitcount >= 8) {
                bitcount -= 8;
                buf += (char)((bits >> bitcount) & 0xFF);
            }
        }
        out = buf;
        return true;
    };

    vm.addNamespaceField(ns, "sha256", 1, [](Vm& vm, VmValue* args, int,
                                              const Span& span) {
        if (!args[0].isObjKind(VmObject::KString)) {
            vm.runtimeError(span, "crypto.sha256() expects a string");
        }
        std::string data = static_cast<StringObj*>(args[0].obj)->value;
        return VmValue::makeObj(vm.newString(sha256Hex(data)));
    });

    vm.addNamespaceField(ns, "hmacSha256", 2, [](Vm& vm, VmValue* args, int,
                                                  const Span& span) {
        if (!args[0].isObjKind(VmObject::KString)) {
            vm.runtimeError(span, "crypto.hmacSha256() expects a string key");
        }
        if (!args[1].isObjKind(VmObject::KString)) {
            vm.runtimeError(span, "crypto.hmacSha256() expects a string message");
        }
        std::string key = static_cast<StringObj*>(args[0].obj)->value;
        std::string message = static_cast<StringObj*>(args[1].obj)->value;
        return VmValue::makeObj(vm.newString(hmacSha256Hex(key, message)));
    });

    vm.addNamespaceField(ns, "randomBytes", 1, [](Vm& vm, VmValue* args, int,
                                                   const Span& span) {
        if (args[0].type != VmValue::Type::Int) {
            vm.runtimeError(span, "crypto.randomBytes() expects an integer");
        }
        long long count = args[0].integer;
        if (count < 0) {
            vm.runtimeError(span, "crypto.randomBytes() cannot be negative");
        }
        return VmValue::makeObj(
            vm.newString(randomHex(static_cast<std::size_t>(count))));
    });

    vm.addNamespaceField(ns, "constantTimeEquals", 2, [](Vm& vm, VmValue* args, int,
                                                          const Span& span) {
        if (!args[0].isObjKind(VmObject::KString) ||
            !args[1].isObjKind(VmObject::KString)) {
            vm.runtimeError(span, "crypto.constantTimeEquals() expects two strings");
        }
        std::string a = static_cast<StringObj*>(args[0].obj)->value;
        std::string b = static_cast<StringObj*>(args[1].obj)->value;
        return VmValue::makeBool(constantTimeEquals(a, b));
    });

    vm.addNamespaceField(ns, "base64Encode", 1, [base64Encode](Vm& vm, VmValue* args, int,
                                                                const Span& span) {
        if (!args[0].isObjKind(VmObject::KString)) {
            vm.runtimeError(span, "crypto.base64Encode() expects a string");
        }
        std::string data = static_cast<StringObj*>(args[0].obj)->value;
        return VmValue::makeObj(vm.newString(base64Encode(data)));
    });

    vm.addNamespaceField(ns, "base64Decode", 1, [base64Decode](Vm& vm, VmValue* args, int,
                                                                const Span& span) {
        if (!args[0].isObjKind(VmObject::KString)) {
            vm.runtimeError(span, "crypto.base64Decode() expects a string");
        }
        std::string data = static_cast<StringObj*>(args[0].obj)->value;
        std::string out;
        if (!base64Decode(data, out)) {
            vm.runtimeError(span, "crypto.base64Decode() invalid base64");
        }
        return VmValue::makeObj(vm.newString(out));
    });

    // --- password hashing (PBKDF2-HMAC-SHA256) -----------------------------
    // Encoded form: $apex3$<iterations>$<salt-hex>$<hash-hex>
    const int kPasswordIterations = 100000;
    const std::size_t kPasswordSaltBytes = 16;
    const std::size_t kPasswordKeyBytes = 32;
    auto hexEncodeVm = [](const std::string& data) -> std::string {
        static const char* digits = "0123456789abcdef";
        std::string out;
        out.reserve(data.size() * 2);
        for (std::size_t i = 0; i < data.size(); ++i) {
            unsigned char byte = static_cast<unsigned char>(data[i]);
            out += digits[(byte >> 4) & 0x0F];
            out += digits[byte & 0x0F];
        }
        return out;
    };
    auto hexDecodeVm = [](const std::string& hex) -> std::string {
        std::string out;
        out.reserve(hex.size() / 2);
        for (std::size_t i = 0; i + 1 < hex.size(); i += 2) {
            auto hn = [](char c) -> int {
                if (c >= '0' && c <= '9') return c - '0';
                if (c >= 'a' && c <= 'f') return c - 'a' + 10;
                if (c >= 'A' && c <= 'F') return c - 'A' + 10;
                return -1;
            };
            int high = hn(hex[i]);
            int low = hn(hex[i + 1]);
            if (high < 0 || low < 0) return std::string();
            out += static_cast<char>((high << 4) | low);
        }
        return out;
    };

    vm.addNamespaceField(ns, "passwordHash", 1, [hexEncodeVm, hexDecodeVm](Vm& vm,
                                                               VmValue* args,
                                                               int,
                                                               const Span& span) {
        if (!args[0].isObjKind(VmObject::KString)) {
            vm.runtimeError(span, "crypto.passwordHash() expects a string");
        }
        std::string password = static_cast<StringObj*>(args[0].obj)->value;
        std::string salt = randomHex(kPasswordSaltBytes);
        std::string key = pbkdf2Sha256(password, hexDecodeVm(salt),
                                       kPasswordIterations, kPasswordKeyBytes);
        return VmValue::makeObj(vm.newString("$apex3$" +
                                             std::to_string(kPasswordIterations) +
                                             "$" + salt + "$" + hexEncodeVm(key)));
    });

    vm.addNamespaceField(ns, "passwordVerify", 2, [hexEncodeVm, hexDecodeVm](Vm& vm,
                                                                 VmValue* args,
                                                                 int,
                                                                 const Span& span) {
        if (!args[0].isObjKind(VmObject::KString)) {
            vm.runtimeError(span, "crypto.passwordVerify() expects a string password");
        }
        if (!args[1].isObjKind(VmObject::KString)) {
            vm.runtimeError(span, "crypto.passwordVerify() expects a string hash");
        }
        std::string password = static_cast<StringObj*>(args[0].obj)->value;
        std::string encoded = static_cast<StringObj*>(args[1].obj)->value;
        bool ok = false;
        if (encoded.compare(0, 7, "$apex3$") == 0) {
            std::string rest = encoded.substr(7);
            std::size_t first = rest.find('$');
            std::size_t second = rest.find('$', first + 1);
            if (first != std::string::npos && second != std::string::npos) {
                std::string iterStr = rest.substr(0, first);
                std::string salt = rest.substr(first + 1, second - first - 1);
                // The hash runs to the end of the string (no trailing '$').
                std::string hash = rest.substr(second + 1);
                int iterations = 0;
                try {
                    iterations = std::stoi(iterStr);
                } catch (...) {
                    iterations = 0;
                }
                if (iterations > 0) {
                    std::string key = pbkdf2Sha256(
                        password, hexDecodeVm(salt), iterations, kPasswordKeyBytes);
                    ok = constantTimeEquals(hexEncodeVm(key), hash);
                }
            }
        }
        return VmValue::makeBool(ok);
    });
    vm.addNamespaceField(ns, "uuid", 0, [](Vm& vm, VmValue*, int,
                                           const Span&) -> VmValue {
        return VmValue::makeObj(vm.newString(uuidV4()));
    });
    vm.addNamespaceField(ns, "sign", 2, [](Vm& vm, VmValue* args, int,
                                           const Span& span) -> VmValue {
        std::string key = argString(vm, args, 0, "crypto.sign", span);
        std::string message = argString(vm, args, 1, "crypto.sign", span);
        return VmValue::makeObj(vm.newString(hmacSha256Hex(key, message)));
    });
    vm.addNamespaceField(ns, "check", 3, [](Vm& vm, VmValue* args, int,
                                            const Span& span) -> VmValue {
        std::string key = argString(vm, args, 0, "crypto.check", span);
        std::string message = argString(vm, args, 1, "crypto.check", span);
        std::string signature = argString(vm, args, 2, "crypto.check", span);
        std::string expected = hmacSha256Hex(key, message);
        return VmValue::makeBool(constantTimeEquals(expected, signature));
    });

    vm.defineGlobal("crypto", ns);
    vm.popRoot();
}

namespace {
std::string jsonEscapeVm(const std::string& text) {
    std::string out;
    out.reserve(text.size() + 8);
    for (std::size_t i = 0; i < text.size(); ++i) {
        char c = text[i];
        switch (c) {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        case '\b': out += "\\b"; break;
        case '\f': out += "\\f"; break;
        default:
            if (static_cast<unsigned char>(c) < 0x20) {
                char buffer[8];
                std::snprintf(buffer, sizeof(buffer), "\\u%04x",
                              static_cast<unsigned>(static_cast<unsigned char>(c)));
                out += buffer;
            } else {
                out += c;
            }
        }
    }
    return out;
}

std::string valueToJsonVm(const VmValue& v) {
    switch (v.type) {
    case VmValue::Type::Nil: return "null";
    case VmValue::Type::Bool: return v.boolean ? "true" : "false";
    case VmValue::Type::Int: return std::to_string(v.integer);
    case VmValue::Type::Float: {
        std::ostringstream stream;
        stream << v.number;
        return stream.str();
    }
    case VmValue::Type::Obj: {
        switch (v.obj->kind) {
        case VmObject::KString:
            return std::string("\"") + jsonEscapeVm(static_cast<StringObj*>(v.obj)->value) + "\"";
        case VmObject::KArray: {
            ArrayObj* array = static_cast<ArrayObj*>(v.obj);
            std::string out = "[";
            for (std::size_t i = 0; i < array->items.size(); ++i) {
                if (i) out += ',';
                out += valueToJsonVm(array->items[i]);
            }
            out += ']';
            return out;
        }
        case VmObject::KInstance: {
            InstanceObj* instance = static_cast<InstanceObj*>(v.obj);
            std::string out = "{";
            bool first = true;
            for (auto& kv : instance->fields) {
                if (!first) out += ',';
                first = false;
                out += std::string("\"") + jsonEscapeVm(kv.first) + "\":" + valueToJsonVm(kv.second);
            }
            out += '}';
            return out;
        }
        default:
            return "null";
        }
    }
    default:
        return "null";
    }
}
} // namespace

void registerResponseNamespace(Vm& vm) {
    VmValue ns = vm.makeNamespace("response");
    vm.pushRoot(&ns);

    vm.addNamespaceField(ns, "json", -1, [](Vm& vm, VmValue* args, int argc,
                                            const Span& span) {
        if (argc < 1 || argc > 2) {
            vm.runtimeError(span, "res.json(value [, status]) has an invalid signature");
        }
        if (argc == 2) {
            if (args[1].type != VmValue::Type::Int) {
                vm.runtimeError(span, "res.json() status must be an integer");
            }
            vm.setResponseStatus(static_cast<int>(args[1].integer));
        }
        vm.setResponseHeader("Content-Type", "application/json");
        return VmValue::makeObj(vm.newString(valueToJsonVm(args[0])));
    });

    vm.defineGlobal("response", ns);
    vm.popRoot();
}

bool validationRequiredVm(const VmValue& v) {
    switch (v.type) {
    case VmValue::Type::Nil: return false;
    case VmValue::Type::Bool: return v.boolean;
    case VmValue::Type::Int: return v.integer != 0;
    case VmValue::Type::Float: return v.number != 0.0;
    case VmValue::Type::Obj:
        if (v.isObjKind(VmObject::KString))
            return !static_cast<StringObj*>(v.obj)->value.empty();
        return true;
    default:
        return true;
    }
}

bool validationEmailVm(const std::string& value) {
    std::size_t at = value.find('@');
    if (at == 0 || at == std::string::npos || at == value.size() - 1) return false;
    std::size_t dot = value.find('.', at + 1);
    return dot != std::string::npos && dot < value.size() - 1;
}

void registerValidationNamespace(Vm& vm) {
    VmValue ns = vm.makeNamespace("validation");
    vm.pushRoot(&ns);

    vm.addNamespaceField(ns, "required", 1, [](Vm&, VmValue* args, int,
                                                const Span&) -> VmValue {
        return VmValue::makeBool(validationRequiredVm(args[0]));
    });

    vm.addNamespaceField(ns, "email", 1, [](Vm&, VmValue* args, int,
                                             const Span&) -> VmValue {
        if (!args[0].isObjKind(VmObject::KString)) return VmValue::makeBool(false);
        return VmValue::makeBool(
            validationEmailVm(static_cast<StringObj*>(args[0].obj)->value));
    });

    vm.addNamespaceField(ns, "min", 2, [](Vm& vm, VmValue* args, int,
                                           const Span& span) -> VmValue {
        if (args[0].type == VmValue::Type::Int &&
            args[1].type == VmValue::Type::Int)
            return VmValue::makeBool(args[0].integer >= args[1].integer);
        if (args[0].isObjKind(VmObject::KString) &&
            args[1].type == VmValue::Type::Int)
            return VmValue::makeBool(
                static_cast<StringObj*>(args[0].obj)->value.size() >=
                static_cast<std::size_t>(args[1].integer));
        vm.runtimeError(span, "E303",
                        "validation.min() expects a string or number and an integer");
        return VmValue::makeBool(false);
    });

    vm.addNamespaceField(ns, "max", 2, [](Vm& vm, VmValue* args, int,
                                           const Span& span) -> VmValue {
        if (args[0].type == VmValue::Type::Int &&
            args[1].type == VmValue::Type::Int)
            return VmValue::makeBool(args[0].integer <= args[1].integer);
        if (args[0].isObjKind(VmObject::KString) &&
            args[1].type == VmValue::Type::Int)
            return VmValue::makeBool(
                static_cast<StringObj*>(args[0].obj)->value.size() <=
                static_cast<std::size_t>(args[1].integer));
        vm.runtimeError(span, "E303",
                        "validation.max() expects a string or number and an integer");
        return VmValue::makeBool(false);
    });

    vm.addNamespaceField(ns, "int", 1, [](Vm&, VmValue* args, int,
                                          const Span&) {
        if (args[0].type == VmValue::Type::Int) return VmValue::makeBool(true);
        if (!args[0].isObjKind(VmObject::KString)) return VmValue::makeBool(false);
        return VmValue::makeBool(validation::isInt(
            static_cast<StringObj*>(args[0].obj)->value));
    });
    vm.addNamespaceField(ns, "range", 3, [](Vm& vm, VmValue* args, int,
                                             const Span& span) {
        const std::string text = argString(vm, args, 0, "check.range", span);
        if (args[1].type != VmValue::Type::Int && args[1].type != VmValue::Type::Float)
            vm.runtimeError(span, "E305", "check.range() expects numeric bounds");
        if (args[2].type != VmValue::Type::Int && args[2].type != VmValue::Type::Float)
            vm.runtimeError(span, "E305", "check.range() expects numeric bounds");
        double min = args[1].type == VmValue::Type::Int
                         ? static_cast<double>(args[1].integer) : args[1].number;
        double max = args[2].type == VmValue::Type::Int
                         ? static_cast<double>(args[2].integer) : args[2].number;
        return VmValue::makeBool(validation::inRange(text, min, max));
    });
    vm.addNamespaceField(ns, "regex", 2, [](Vm& vm, VmValue* args, int,
                                             const Span& span) {
        const std::string text = argString(vm, args, 0, "check.regex", span);
        const std::string pattern = argString(vm, args, 1, "check.regex", span);
        return VmValue::makeBool(validation::matchesRegex(text, pattern));
    });
    vm.addNamespaceField(ns, "oneOf", 2, [](Vm& vm, VmValue* args, int,
                                             const Span& span) {
        const std::string text = argString(vm, args, 0, "check.oneOf", span);
        if (!args[1].isObjKind(VmObject::KArray)) {
            vm.runtimeError(span, "E306", "check.oneOf() expects an array");
        }
        ArrayObj* choices = static_cast<ArrayObj*>(args[1].obj);
        std::vector<std::string> values;
        for (std::size_t i = 0; i < choices->items.size(); ++i) {
            if (!choices->items[i].isObjKind(VmObject::KString)) continue;
            values.push_back(static_cast<StringObj*>(choices->items[i].obj)->value);
        }
        return VmValue::makeBool(validation::isOneOf(text, values));
    });
    vm.addNamespaceField(ns, "url", 1, [](Vm& vm, VmValue* args, int,
                                           const Span& span) {
        return VmValue::makeBool(validation::isUrl(
            argString(vm, args, 0, "check.url", span)));
    });
    vm.addNamespaceField(ns, "collect", 2, [](Vm& vm, VmValue* args, int,
                                               const Span& span) {
        const std::string text = argString(vm, args, 0, "check.collect", span);
        if (!args[1].isObjKind(VmObject::KArray)) {
            vm.runtimeError(span, "E307", "check.collect() expects an array of rules");
        }
        ArrayObj* ruleArray = static_cast<ArrayObj*>(args[1].obj);
        std::vector<std::string> rules;
        for (std::size_t i = 0; i < ruleArray->items.size(); ++i) {
            if (ruleArray->items[i].isObjKind(VmObject::KString))
                rules.push_back(static_cast<StringObj*>(ruleArray->items[i].obj)->value);
        }
        std::vector<bool> results = validation::collect(text, rules);
        ArrayObj* out = vm.newArray();
        for (std::size_t i = 0; i < results.size(); ++i)
            out->items.push_back(VmValue::makeBool(results[i]));
        return VmValue::makeObj(out);
    });
    auto boolArrayCheck = [](Vm& vm, VmValue* args, const Span& span,
                             bool wantAll) {
        if (!args[0].isObjKind(VmObject::KArray)) {
            vm.runtimeError(span, "E308", "check.all()/check.any() expects an array");
        }
        ArrayObj* items = static_cast<ArrayObj*>(args[0].obj);
        if (items->items.empty()) return VmValue::makeBool(wantAll);
        for (std::size_t i = 0; i < items->items.size(); ++i) {
            bool value = items->items[i].type == VmValue::Type::Bool
                             ? items->items[i].boolean
                             : validationRequiredVm(items->items[i]);
            if (wantAll && !value) return VmValue::makeBool(false);
            if (!wantAll && value) return VmValue::makeBool(true);
        }
        return VmValue::makeBool(!wantAll);
    };
    vm.addNamespaceField(ns, "all", 1, [boolArrayCheck](Vm& vm, VmValue* args, int,
                                                          const Span& span) {
        return boolArrayCheck(vm, args, span, true);
    });
    vm.addNamespaceField(ns, "any", 1, [boolArrayCheck](Vm& vm, VmValue* args, int,
                                                          const Span& span) {
        return boolArrayCheck(vm, args, span, false);
    });

    vm.defineGlobal("validation", ns);
    vm.popRoot();
}

// ---------------------------------------------------------------------------
// Shared process execution (sys.run / sys.shell). Uses common/Process so both
// engines and both platforms behave identically.
// ---------------------------------------------------------------------------
void readProcessRequest(Vm& vm, VmValue* args, int argc, const Span& span,
                        bool shell, std::vector<std::string>& argv,
                        process::Options& options) {
    const Config& config = vm.config();
    const SecuritySettings& security = config.security;
    process::Mode mode = process::Mode::Off;
    if (security.exec == "argv") mode = process::Mode::Argv;
    else if (security.exec == "shell") mode = process::Mode::Shell;
    if (mode == process::Mode::Off) {
        vm.runtimeError(span, "E400", process::policyError(mode));
    }
    if (shell && mode != process::Mode::Shell) {
        vm.runtimeError(span, "E401", process::policyError(mode));
    }
    if (argc < 1 || argc > 2) {
        vm.runtimeError(span, "E402",
                        shell ? "sys.shell(cmd [, options]) has an invalid signature"
                              : "sys.run(argv [, options]) has an invalid signature");
    }

    if (!shell) {
        if (!args[0].isObjKind(VmObject::KArray)) {
            vm.runtimeError(span, "E403", "sys.run() expects an argv array");
        }
        ArrayObj* array = static_cast<ArrayObj*>(args[0].obj);
        for (std::size_t i = 0; i < array->items.size(); ++i) {
            if (!array->items[i].isObjKind(VmObject::KString)) {
                vm.runtimeError(span, "E404", "sys.run() argv items must be strings");
            }
            argv.push_back(static_cast<StringObj*>(array->items[i].obj)->value);
        }
    } else {
        if (!args[0].isObjKind(VmObject::KString)) {
            vm.runtimeError(span, "E405", "sys.shell() expects a command string");
        }
        argv.push_back(static_cast<StringObj*>(args[0].obj)->value);
    }
    if (argv.empty()) {
        vm.runtimeError(span, "E406", "sys.run() expects at least one argument");
    }
    if (!process::allowed(argv[0], security.execAllow)) {
        vm.runtimeError(span, "E407",
                        "process execution denied by <security allow=\"...\">");
    }

    options.timeoutMs = security.execTimeout;
    options.maxOutput = security.execMaxOutput;
    options.cleanEnv = security.execEnvClean;
    options.killTree = security.execKillTree;
    options.audit = security.execLog;
    if (argc == 2) {
        if (!args[1].isObjKind(VmObject::KInstance)) {
            vm.runtimeError(span, "E408", "sys.run() options must be an object");
        }
        InstanceObj* object = static_cast<InstanceObj*>(args[1].obj);
        for (std::unordered_map<std::string, VmValue>::const_iterator it =
                 object->fields.begin(); it != object->fields.end(); ++it) {
            const VmValue& value = it->second;
            if (it->first == "cwd" && value.isObjKind(VmObject::KString)) {
                options.cwd = static_cast<StringObj*>(value.obj)->value;
            } else if (it->first == "input" && value.isObjKind(VmObject::KString)) {
                options.input = static_cast<StringObj*>(value.obj)->value;
            } else if (it->first == "timeout" && value.type == VmValue::Type::Int) {
                options.timeoutMs = static_cast<int>(value.integer);
            } else if (it->first == "maxOutput" && value.type == VmValue::Type::Int) {
                options.maxOutput = static_cast<std::size_t>(value.integer);
            } else if (it->first == "env" && value.isObjKind(VmObject::KInstance)) {
                InstanceObj* env = static_cast<InstanceObj*>(value.obj);
                for (std::unordered_map<std::string, VmValue>::const_iterator e =
                         env->fields.begin(); e != env->fields.end(); ++e) {
                    if (e->second.isObjKind(VmObject::KString)) {
                        options.env.push_back(std::make_pair(
                            e->first,
                            static_cast<StringObj*>(e->second.obj)->value));
                    }
                }
            } else if (it->first == "env" && value.isObjKind(VmObject::KString)) {
                options.cleanEnv =
                    static_cast<StringObj*>(value.obj)->value == "clean";
            } else if (it->first == "envClean" && value.type == VmValue::Type::Bool) {
                options.cleanEnv = value.boolean;
            } else if (it->first == "killTree" && value.type == VmValue::Type::Bool) {
                options.killTree = value.boolean;
            } else if (it->first == "audit" && value.type == VmValue::Type::Bool) {
                options.audit = value.boolean;
            }
        }
    }
}

VmValue processResult(Vm& vm, const process::Result& result,
                      const Span& span) {
    if (!result.started) {
        vm.runtimeError(span, "E409",
                        std::string("process execution failed: ") + result.error);
    }
    ArrayObj* output = vm.newArray();
    output->items.push_back(VmValue::makeInt(result.code));
    output->items.push_back(VmValue::makeObj(vm.newString(result.out)));
    output->items.push_back(VmValue::makeObj(vm.newString(result.err)));
    return VmValue::makeObj(output);
}

VmValue processCall(Vm& vm, VmValue* args, int argc, const Span& span,
                    bool shell) {
    std::vector<std::string> argv;
    process::Options options;
    readProcessRequest(vm, args, argc, span, shell, argv, options);
    return processResult(vm, process::run(argv, options, shell), span);
}

VmValue processSpawnCall(Vm& vm, VmValue* args, int argc, const Span& span,
                         bool shell) {
    std::vector<std::string> argv;
    process::Options options;
    readProcessRequest(vm, args, argc, span, shell, argv, options);
    return VmValue::makeInt(process::spawn(argv, options, shell));
}

VmValue processWaitCall(Vm& vm, VmValue* args, int argc, const Span& span) {
    if (argc != 1 || args[0].type != VmValue::Type::Int) {
        vm.runtimeError(span, "E410", "process.wait(handle) expects an integer handle");
    }
    process::Result result;
    if (!process::wait(static_cast<int>(args[0].integer), result)) {
        vm.runtimeError(span, "E411", "process.wait() got an unknown process handle");
    }
    return processResult(vm, result, span);
}

VmValue processKillCall(Vm& vm, VmValue* args, int argc, const Span& span) {
    if (argc != 1 || args[0].type != VmValue::Type::Int) {
        vm.runtimeError(span, "E410", "process.kill(handle) expects an integer handle");
    }
    return VmValue::makeBool(process::cancel(static_cast<int>(args[0].integer)));
}

// ---------------------------------------------------------------------------
// console namespace — console.log / warn / error / info / debug / table / clear
// ---------------------------------------------------------------------------
void registerConsoleNamespace(Vm& vm) {
    VmValue ns = vm.makeNamespace("console");
    vm.pushRoot(&ns);

    vm.addNamespaceField(ns, "log", -1, [](Vm& vm, VmValue* args, int argc,
                                            const Span&) {
        for (int i = 0; i < argc; ++i) {
            if (i) vm.print(VmValue::makeObj(vm.newString(" ")));
            vm.print(args[i]);
        }
        return VmValue::makeNil();
    });

    vm.addNamespaceField(ns, "warn", -1, [](Vm& vm, VmValue* args, int argc,
                                            const Span&) {
        for (int i = 0; i < argc; ++i) {
            if (i) vm.print(VmValue::makeObj(vm.newString(" ")));
            vm.print(args[i]);
        }
        vm.print(VmValue::makeObj(vm.newString("\n")));
        return VmValue::makeNil();
    });

    vm.addNamespaceField(ns, "error", -1, [](Vm& vm, VmValue* args, int argc,
                                              const Span&) {
        for (int i = 0; i < argc; ++i) {
            if (i) vm.print(VmValue::makeObj(vm.newString(" ")));
            vm.print(args[i]);
        }
        vm.print(VmValue::makeObj(vm.newString("\n")));
        return VmValue::makeNil();
    });

    vm.addNamespaceField(ns, "info", -1, [](Vm& vm, VmValue* args, int argc,
                                             const Span&) {
        for (int i = 0; i < argc; ++i) {
            if (i) vm.print(VmValue::makeObj(vm.newString(" ")));
            vm.print(args[i]);
        }
        vm.print(VmValue::makeObj(vm.newString("\n")));
        return VmValue::makeNil();
    });

    vm.addNamespaceField(ns, "debug", -1, [](Vm& vm, VmValue* args, int argc,
                                              const Span&) {
        for (int i = 0; i < argc; ++i) {
            if (i) vm.print(VmValue::makeObj(vm.newString(" ")));
            vm.print(args[i]);
        }
        vm.print(VmValue::makeObj(vm.newString("\n")));
        return VmValue::makeNil();
    });

    vm.addNamespaceField(ns, "table", 1, [](Vm& vm, VmValue* args, int,
                                             const Span& span) {
        if (!args[0].isObjKind(VmObject::KArray)) {
            vm.runtimeError(span, "console.table() expects an array");
            return VmValue::makeNil();
        }
        ArrayObj* arr = static_cast<ArrayObj*>(args[0].obj);
        for (std::size_t i = 0; i < arr->items.size(); ++i) {
            if (i) vm.print(VmValue::makeObj(vm.newString("\n")));
            vm.print(arr->items[i]);
        }
        return VmValue::makeNil();
    });

    vm.addNamespaceField(ns, "clear", 0, [](Vm& vm, VmValue*, int,
                                              const Span&) -> VmValue {
        // ANSI clear screen: return the clear sequence so the caller prints it
        vm.print(VmValue::makeObj(vm.newString("\033[2J\033[H")));
        return VmValue::makeNil();
    });

    vm.defineGlobal("console", ns);
    vm.popRoot();
}

// ---------------------------------------------------------------------------
// security namespace — session-bound CSRF helpers. The canonical names
// csrf.token()/csrf.verify() are installed from ApiNames below; `security.*`
// stays as the legacy spelling.
// ---------------------------------------------------------------------------
void registerSecurityNamespace(Vm& vm) {
    VmValue ns = vm.makeNamespace("security");
    vm.pushRoot(&ns);

    vm.addNamespaceField(ns, "csrfToken", 0, [](Vm& vm, VmValue*, int,
                                                 const Span& span) -> VmValue {
        if (!vm.config().security.csrf) {
            vm.runtimeError(span, "E413",
                            "csrf.token() requires <security csrf=\"on\"/>");
        }
        RequestData& req = vm.mutableRequestData();
        std::map<std::string, std::string>::iterator it = req.session.find("_csrf");
        if (it == req.session.end()) {
            std::string token = randomHex(16);
            req.session["_csrf"] = token;
            req.sessionDirty = true;
            return VmValue::makeObj(vm.newString(token));
        }
        return VmValue::makeObj(vm.newString(it->second));
    });

    vm.addNamespaceField(
        ns, "csrfVerify", 1,
        [](Vm& vm, VmValue* args, int, const Span& span) -> VmValue {
            if (!vm.config().security.csrf) {
                vm.runtimeError(span, "E414",
                                "csrf.verify() requires <security csrf=\"on\"/>");
            }
            if (!args[0].isObjKind(VmObject::KString)) {
                vm.runtimeError(span, "E415", "csrf.verify() expects a string");
            }
            const RequestData& req = vm.requestData();
            std::map<std::string, std::string>::const_iterator it =
                req.session.find("_csrf");
            if (it == req.session.end()) return VmValue::makeBool(false);
            return VmValue::makeBool(constantTimeEquals(
                it->second, static_cast<StringObj*>(args[0].obj)->value));
        });

    // csrf.field() renders a ready-to-use hidden form input. The token is hex,
    // so it is safe to embed verbatim in a quoted attribute.
    vm.addNamespaceField(ns, "csrfField", 0, [](Vm& vm, VmValue*, int,
                                                const Span& span) -> VmValue {
        if (!vm.config().security.csrf) {
            vm.runtimeError(span, "E416",
                            "csrf.field() requires <security csrf=\"on\"/>");
        }
        RequestData& req = vm.mutableRequestData();
        std::map<std::string, std::string>::iterator it =
            req.session.find("_csrf");
        std::string token;
        if (it == req.session.end()) {
            token = randomHex(16);
            req.session["_csrf"] = token;
            req.sessionDirty = true;
        } else {
            token = it->second;
        }
        return VmValue::makeObj(vm.newString(
            "<input type=\"hidden\" name=\"csrf_token\" value=\"" + token +
            "\">"));
    });

    vm.defineGlobal("security", ns);
    vm.popRoot();
}

// ---------------------------------------------------------------------------
// sessions / requests — small helpers used by the canonical `session.*` and
// `req.*` namespaces (installed from ApiNames).
// ---------------------------------------------------------------------------
void registerSessionsNamespace(Vm& vm) {
    VmValue ns = vm.makeNamespace("sessions");
    vm.pushRoot(&ns);
    vm.addNamespaceField(ns, "regenerate", 0, [](Vm& vm, VmValue*, int,
                                                 const Span&) -> VmValue {
        RequestData& req = vm.mutableRequestData();
        req.session.clear();
        std::string id = randomHex(16);
        req.session["_sid"] = id;
        if (vm.config().security.csrf) {
            req.session["_csrf"] = randomHex(16);
        }
        req.sessionDirty = true;
        return VmValue::makeObj(vm.newString(id));
    });
    vm.addNamespaceField(ns, "touch", 0, [](Vm& vm, VmValue*, int,
                                            const Span&) -> VmValue {
        RequestData& req = vm.mutableRequestData();
        req.session["_last_activity"] =
            std::to_string(static_cast<long long>(std::time(NULL)));
        req.sessionDirty = true;
        return VmValue::makeNil();
    });
    vm.addNamespaceField(ns, "flashSet", 2, [](Vm& vm, VmValue* args, int,
                                              const Span& span) -> VmValue {
        std::string key = argString(vm, args, 0, "sessions.flashSet", span);
        std::string value = argString(vm, args, 1, "sessions.flashSet", span);
        RequestData& req = vm.mutableRequestData();
        req.session["_flash_" + key] = value;
        req.sessionDirty = true;
        return VmValue::makeNil();
    });
    vm.addNamespaceField(ns, "flashGet", 1, [](Vm& vm, VmValue* args, int,
                                              const Span& span) -> VmValue {
        std::string key = "_flash_" +
                          argString(vm, args, 0, "sessions.flashGet", span);
        RequestData& req = vm.mutableRequestData();
        std::string out;
        std::map<std::string, std::string>::iterator it = req.session.find(key);
        if (it != req.session.end()) {
            out = it->second;
            req.session.erase(it);
            req.sessionDirty = true;
        }
        return VmValue::makeObj(vm.newString(out));
    });
    vm.defineGlobal("sessions", ns);
    vm.popRoot();
}

void registerRequestsNamespace(Vm& vm) {
    VmValue ns = vm.makeNamespace("requests");
    vm.pushRoot(&ns);
    vm.addNamespaceField(ns, "json", 0, [](Vm& vm, VmValue*, int,
                                           const Span& span) -> VmValue {
        if (!vm.hasRequest()) {
            vm.runtimeError(span, "E417",
                            "req.json() is only available in server mode");
        }
        const std::string& body = vm.requestData().body;
        std::size_t pos = 0;
        VmValue value = jsonParseValue(vm, body, pos, span, 0);
        skipJsonSpace(body, pos);
        if (pos != body.size()) {
            vm.runtimeError(span, "E418", "req.json() invalid JSON body");
        }
        return value;
    });
    vm.defineGlobal("requests", ns);
    vm.popRoot();
}

// ---------------------------------------------------------------------------
// sys namespace — sys.env / sys.platform / sys.pid / sys.exit / sys.version
// ---------------------------------------------------------------------------
void registerSysNamespace(Vm& vm) {
    VmValue ns = vm.makeNamespace("sys");
    vm.pushRoot(&ns);

    vm.addNamespaceField(ns, "env", 1, [](Vm& vm, VmValue* args, int,
                                           const Span& span) {
        if (!args[0].isObjKind(VmObject::KString)) {
            vm.runtimeError(span, "sys.env() expects a string");
            return VmValue::makeNil();
        }
        std::string name = static_cast<StringObj*>(args[0].obj)->value;
        return VmValue::makeObj(vm.newString(fs::getEnv(name, "")));
    });

    vm.addNamespaceField(ns, "platform", 0, [](Vm& vm, VmValue*, int,
                                                const Span&) -> VmValue {
        return VmValue::makeObj(vm.newString(platform::name()));
    });

    vm.addNamespaceField(ns, "pid", 0, [](Vm&, VmValue*, int,
                                           const Span&) -> VmValue {
        return VmValue::makeInt(static_cast<long long>(platform::processId()));
    });

    vm.addNamespaceField(ns, "exit", 1, [](Vm& vm, VmValue* args, int,
                                            const Span& span) -> VmValue {
        if (args[0].type != VmValue::Type::Int) {
            vm.runtimeError(span, "sys.exit() expects an integer code");
            return VmValue::makeNil();
        }
        if (vm.hasRequest()) {
            vm.runtimeError(span, "E412",
                            "exit() is not allowed while handling a server request");
        }
        std::exit(static_cast<int>(args[0].integer));
        return VmValue::makeNil(); // unreachable
    });

    vm.addNamespaceField(ns, "run", -1, [](Vm& vm, VmValue* args, int argc,
                                           const Span& span) -> VmValue {
        return processCall(vm, args, argc, span, false);
    });
    vm.addNamespaceField(ns, "shell", -1, [](Vm& vm, VmValue* args, int argc,
                                             const Span& span) -> VmValue {
        return processCall(vm, args, argc, span, true);
    });
    vm.addNamespaceField(ns, "spawn", -1, [](Vm& vm, VmValue* args, int argc,
                                             const Span& span) -> VmValue {
        return processSpawnCall(vm, args, argc, span, false);
    });
    vm.addNamespaceField(ns, "wait", -1, [](Vm& vm, VmValue* args, int argc,
                                            const Span& span) -> VmValue {
        return processWaitCall(vm, args, argc, span);
    });
    vm.addNamespaceField(ns, "kill", -1, [](Vm& vm, VmValue* args, int argc,
                                            const Span& span) -> VmValue {
        return processKillCall(vm, args, argc, span);
    });

    vm.addNamespaceField(ns, "version", 0, [](Vm& vm, VmValue*, int,
                                               const Span&) -> VmValue {
        return VmValue::makeObj(vm.newString(APEX3_VERSION));
    });

    vm.defineGlobal("sys", ns);
    vm.popRoot();
}

// ---------------------------------------------------------------------------
// os namespace — os.homedir / os.tmpdir / os.uptime / os.arch
// ---------------------------------------------------------------------------
void registerOsNamespace(Vm& vm) {
    VmValue ns = vm.makeNamespace("os");
    vm.pushRoot(&ns);

    vm.addNamespaceField(ns, "homedir", 0, [](Vm& vm, VmValue*, int,
                                               const Span&) -> VmValue {
        return VmValue::makeObj(vm.newString(fs::getEnv("HOME", "")));
    });

    vm.addNamespaceField(ns, "tmpdir", 0, [](Vm& vm, VmValue*, int,
                                              const Span&) -> VmValue {
        return VmValue::makeObj(vm.newString(fs::getEnv("TEMP", "/tmp")));
    });

    vm.addNamespaceField(ns, "uptime", 0, [](Vm&, VmValue*, int,
                                              const Span&) -> VmValue {
        return VmValue::makeInt(
            static_cast<long long>(platform::monotonicMilliseconds() / 1000));
    });

    vm.addNamespaceField(ns, "arch", 0, [](Vm& vm, VmValue*, int,
                                            const Span&) -> VmValue {
        return VmValue::makeObj(vm.newString(platform::name()));
    });

    vm.defineGlobal("os", ns);
    vm.popRoot();
}

// ---------------------------------------------------------------------------
// vm namespace — vm.gc / vm.memoryInfo
// ---------------------------------------------------------------------------
void registerVmNamespace(Vm& vm) {
    VmValue ns = vm.makeNamespace("vm");
    vm.pushRoot(&ns);

    vm.addNamespaceField(ns, "gc", 0, [](Vm& v, VmValue*, int,
                                          const Span&) -> VmValue {
        return VmValue::makeInt(static_cast<long long>(v.collectGarbage()));
    });

    vm.addNamespaceField(ns, "memoryInfo", 0, [](Vm& v, VmValue*, int,
                                                  const Span&) -> VmValue {
        ArrayObj* arr = v.newArray();
        arr->items.push_back(VmValue::makeInt(
            static_cast<long long>(v.heapObjectCount())));
        return VmValue::makeObj(arr);
    });

    vm.defineGlobal("vm", ns);
    vm.popRoot();
}

// ---------------------------------------------------------------------------
// process namespace — alias for sys (Node.js compatibility)
// ---------------------------------------------------------------------------
void registerProcessNamespace(Vm& vm) {
    VmValue ns = vm.makeNamespace("process");
    vm.pushRoot(&ns);

    vm.addNamespaceField(ns, "env", 1, [](Vm& vm, VmValue* args, int,
                                           const Span& span) {
        if (!args[0].isObjKind(VmObject::KString)) {
            vm.runtimeError(span, "process.env() expects a string");
            return VmValue::makeNil();
        }
        std::string name = static_cast<StringObj*>(args[0].obj)->value;
        return VmValue::makeObj(vm.newString(fs::getEnv(name, "")));
    });

    vm.addNamespaceField(ns, "platform", 0, [](Vm& vm, VmValue*, int,
                                                const Span&) -> VmValue {
        return VmValue::makeObj(vm.newString(platform::name()));
    });

    vm.addNamespaceField(ns, "pid", 0, [](Vm&, VmValue*, int,
                                           const Span&) -> VmValue {
        return VmValue::makeInt(static_cast<long long>(platform::processId()));
    });

    vm.addNamespaceField(ns, "exit", 1, [](Vm& vm, VmValue* args, int,
                                            const Span& span) -> VmValue {
        if (args[0].type != VmValue::Type::Int) {
            vm.runtimeError(span, "process.exit() expects an integer code");
            return VmValue::makeNil();
        }
        if (vm.hasRequest()) {
            vm.runtimeError(span, "E412",
                            "exit() is not allowed while handling a server request");
        }
        std::exit(static_cast<int>(args[0].integer));
        return VmValue::makeNil(); // unreachable
    });

    vm.addNamespaceField(ns, "run", -1, [](Vm& vm, VmValue* args, int argc,
                                           const Span& span) -> VmValue {
        return processCall(vm, args, argc, span, false);
    });
    vm.addNamespaceField(ns, "shell", -1, [](Vm& vm, VmValue* args, int argc,
                                             const Span& span) -> VmValue {
        return processCall(vm, args, argc, span, true);
    });
    vm.addNamespaceField(ns, "spawn", -1, [](Vm& vm, VmValue* args, int argc,
                                             const Span& span) -> VmValue {
        return processSpawnCall(vm, args, argc, span, false);
    });
    vm.addNamespaceField(ns, "wait", -1, [](Vm& vm, VmValue* args, int argc,
                                            const Span& span) -> VmValue {
        return processWaitCall(vm, args, argc, span);
    });
    vm.addNamespaceField(ns, "kill", -1, [](Vm& vm, VmValue* args, int argc,
                                            const Span& span) -> VmValue {
        return processKillCall(vm, args, argc, span);
    });

    vm.addNamespaceField(ns, "version", 0, [](Vm& vm, VmValue*, int,
                                               const Span&) -> VmValue {
        return VmValue::makeObj(vm.newString(APEX3_VERSION));
    });

    vm.defineGlobal("process", ns);
    vm.popRoot();
}

// ---------------------------------------------------------------------------
// path namespace — path join / dirname / basename / ext / normalize
// ---------------------------------------------------------------------------
void registerPathNamespace(Vm& vm) {
    VmValue ns = vm.makeNamespace("path");
    vm.pushRoot(&ns);

    vm.addNamespaceField(ns, "join", 2, [](Vm& vm, VmValue* args, int,
                                           const Span& span) -> VmValue {
        if (!args[0].isObjKind(VmObject::KString) ||
            !args[1].isObjKind(VmObject::KString)) {
            vm.runtimeError(span, "path.join() expects two strings");
            return VmValue::makeNil();
        }
        std::string a = static_cast<StringObj*>(args[0].obj)->value;
        std::string b = static_cast<StringObj*>(args[1].obj)->value;
        std::string result = a;
        if (!result.empty() && result[result.size() - 1] != '/' &&
            result[result.size() - 1] != '\\') {
            result += '/';
        }
        result += b;
        return VmValue::makeObj(vm.newString(result));
    });

    vm.addNamespaceField(ns, "dirname", 1, [](Vm& vm, VmValue* args, int,
                                               const Span& span) -> VmValue {
        if (!args[0].isObjKind(VmObject::KString)) {
            vm.runtimeError(span, "path.dirname() expects a string");
            return VmValue::makeNil();
        }
        std::string p = static_cast<StringObj*>(args[0].obj)->value;
        std::size_t pos = p.find_last_of("\\/");
        if (pos == std::string::npos) return VmValue::makeObj(vm.newString(""));
        return VmValue::makeObj(vm.newString(p.substr(0, pos)));
    });

    vm.addNamespaceField(ns, "basename", 1, [](Vm& vm, VmValue* args, int,
                                                const Span& span) -> VmValue {
        if (!args[0].isObjKind(VmObject::KString)) {
            vm.runtimeError(span, "path.basename() expects a string");
            return VmValue::makeNil();
        }
        std::string p = static_cast<StringObj*>(args[0].obj)->value;
        std::size_t pos = p.find_last_of("\\/");
        if (pos == std::string::npos) return VmValue::makeObj(vm.newString(p));
        return VmValue::makeObj(vm.newString(p.substr(pos + 1)));
    });

    vm.addNamespaceField(ns, "ext", 1, [](Vm& vm, VmValue* args, int,
                                           const Span& span) -> VmValue {
        if (!args[0].isObjKind(VmObject::KString)) {
            vm.runtimeError(span, "path.ext() expects a string");
            return VmValue::makeNil();
        }
        std::string p = static_cast<StringObj*>(args[0].obj)->value;
        std::size_t pos = p.find_last_of("\\/");
        std::string base = (pos == std::string::npos) ? p : p.substr(pos + 1);
        std::size_t dot = base.find_last_of('.');
        if (dot == std::string::npos) return VmValue::makeObj(vm.newString(""));
        return VmValue::makeObj(vm.newString(base.substr(dot)));
    });

    vm.addNamespaceField(ns, "normalize", 1, [](Vm& vm, VmValue* args, int,
                                                 const Span& span) -> VmValue {
        if (!args[0].isObjKind(VmObject::KString)) {
            vm.runtimeError(span, "path.normalize() expects a string");
            return VmValue::makeNil();
        }
        std::string p = static_cast<StringObj*>(args[0].obj)->value;
        // Simple normalize: replace backslashes with forward slashes on non-Windows
        for (std::size_t i = 0; i < p.size(); ++i) {
            if (p[i] == '\\') p[i] = '/';
        }
        return VmValue::makeObj(vm.newString(p));
    });

    vm.defineGlobal("path", ns);
    vm.popRoot();
}

// ---------------------------------------------------------------------------
// net namespace — net.download / net.fetch / net.post / net.get
// ---------------------------------------------------------------------------
void registerNetNamespace(Vm& vm) {
    VmValue ns = vm.makeNamespace("net");
    vm.pushRoot(&ns);

    vm.addNamespaceField(ns, "get", 1, [](Vm& vm, VmValue* args, int,
                                          const Span& span) -> VmValue {
        if (!args[0].isObjKind(VmObject::KString)) {
            vm.runtimeError(span, "net.get() expects a string URL");
            return VmValue::makeNil();
        }
        std::string url = static_cast<StringObj*>(args[0].obj)->value;
        HttpResponse result = Http::get(url);
        if (!result.ok) {
            vm.runtimeError(span, result.error);
            return VmValue::makeNil();
        }
        return VmValue::makeObj(vm.newString(result.body));
    });

    vm.addNamespaceField(ns, "post", -1, [](Vm& vm, VmValue* args, int argc,
                                             const Span& span) -> VmValue {
        if (!args[0].isObjKind(VmObject::KString)) {
            vm.runtimeError(span, "net.post() expects a string URL");
            return VmValue::makeNil();
        }
        std::string url = static_cast<StringObj*>(args[0].obj)->value;
        std::string body = (argc >= 2 && args[1].isObjKind(VmObject::KString))
            ? static_cast<StringObj*>(args[1].obj)->value : "";
        HttpResponse result = Http::request("POST", url, body, "");
        if (!result.ok) {
            vm.runtimeError(span, result.error);
            return VmValue::makeNil();
        }
        return VmValue::makeObj(vm.newString(result.body));
    });

    vm.addNamespaceField(ns, "download", 2, [](Vm& vm, VmValue* args, int,
                                                const Span& span) -> VmValue {
        if (!args[0].isObjKind(VmObject::KString) ||
            !args[1].isObjKind(VmObject::KString)) {
            vm.runtimeError(span, "net.download() expects (url, path)");
            return VmValue::makeNil();
        }
        std::string url = static_cast<StringObj*>(args[0].obj)->value;
        std::string path = static_cast<StringObj*>(args[1].obj)->value;
        HttpResponse result = Http::get(url);
        if (!result.ok) {
            vm.runtimeError(span, result.error);
            return VmValue::makeNil();
        }
        if (!fs::writeFileBytes(path, result.body)) {
            vm.runtimeError(span, "net.download() could not write file: " + path);
            return VmValue::makeNil();
        }
        return VmValue::makeBool(true);
    });

    vm.defineGlobal("net", ns);
    vm.popRoot();
}

// ---------------------------------------------------------------------------
// encoding namespace — urlEncode / urlDecode / base64Encode / base64Decode
// ---------------------------------------------------------------------------
void registerEncodingNamespace(Vm& vm) {
    VmValue ns = vm.makeNamespace("encoding");
    vm.pushRoot(&ns);

    auto urlEncode = [](const std::string& s) -> std::string {
        std::string out;
        for (std::size_t i = 0; i < s.size(); ++i) {
            unsigned char c = static_cast<unsigned char>(s[i]);
            if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                (c >= '0' && c <= '9') || c == '-' || c == '_' ||
                c == '.' || c == '~') {
                out += static_cast<char>(c);
            } else {
                char buf[8];
                std::snprintf(buf, sizeof(buf), "%%%02X", c);
                out += buf;
            }
        }
        return out;
    };
    auto urlDecode = [](const std::string& s) -> std::string {
        std::string out;
        for (std::size_t i = 0; i < s.size(); ++i) {
            if (s[i] == '%' && i + 2 < s.size()) {
                char buf[3] = { s[i + 1], s[i + 2], '\0' };
                out += static_cast<char>(std::strtol(buf, NULL, 16));
                i += 2;
            } else if (s[i] == '+') {
                out += ' ';
            } else {
                out += s[i];
            }
        }
        return out;
    };

    vm.addNamespaceField(ns, "urlEncode", 1, [urlEncode](Vm& vm, VmValue* args, int,
                                                         const Span& span) {
        if (!args[0].isObjKind(VmObject::KString)) {
            vm.runtimeError(span, "encoding.urlEncode() expects a string");
            return VmValue::makeNil();
        }
        return VmValue::makeObj(vm.newString(urlEncode(static_cast<StringObj*>(args[0].obj)->value)));
    });
    vm.addNamespaceField(ns, "urlDecode", 1, [urlDecode](Vm& vm, VmValue* args, int,
                                                         const Span& span) {
        if (!args[0].isObjKind(VmObject::KString)) {
            vm.runtimeError(span, "encoding.urlDecode() expects a string");
            return VmValue::makeNil();
        }
        return VmValue::makeObj(vm.newString(urlDecode(static_cast<StringObj*>(args[0].obj)->value)));
    });

    vm.addNamespaceField(ns, "hex", 1, [](Vm& vm, VmValue* args, int,
                                          const Span& span) {
        if (!args[0].isObjKind(VmObject::KString)) {
            vm.runtimeError(span, "encoding.hex() expects a string");
            return VmValue::makeNil();
        }
        return VmValue::makeObj(vm.newString(
            encoding::hexEncode(static_cast<StringObj*>(args[0].obj)->value)));
    });
    vm.addNamespaceField(ns, "unhex", 1, [](Vm& vm, VmValue* args, int,
                                            const Span& span) {
        if (!args[0].isObjKind(VmObject::KString)) {
            vm.runtimeError(span, "encoding.unhex() expects a string");
            return VmValue::makeNil();
        }
        std::string bytes;
        if (!encoding::hexDecode(static_cast<StringObj*>(args[0].obj)->value,
                                 bytes)) {
            vm.runtimeError(span,
                            "encoding.unhex() expects a valid hex string");
            return VmValue::makeNil();
        }
        return VmValue::makeObj(vm.newString(bytes));
    });

    vm.defineGlobal("encoding", ns);
    vm.popRoot();
}

// ---------------------------------------------------------------------------
// errors — Error / TypeError / RangeError factory functions
// ---------------------------------------------------------------------------
void registerErrorsNamespace(Vm& vm) {
    auto makeError = [&vm](const std::string& name, const std::string& message) {
        ClassObj* klass = vm.alloc<ClassObj>();
        klass->name = name;
        VmValue klassValue = VmValue::makeObj(klass);
        vm.pushRoot(&klassValue);
        InstanceObj* instance = vm.alloc<InstanceObj>();
        instance->klass = klass;
        vm.popRoot();
        instance->fields["name"] = VmValue::makeObj(vm.newString(name));
        instance->fields["message"] = VmValue::makeObj(vm.newString(message));
        return VmValue::makeObj(instance);
    };

    // Exposed as globals (JS-style): Error("msg")
    vm.addNative("Error", 1, [makeError](Vm& vm, VmValue* args, int,
                                            const Span&) {
        std::string msg;
        if (args[0].isObjKind(VmObject::KString)) {
            msg = static_cast<StringObj*>(args[0].obj)->value;
        } else {
            msg = vm.stringify(args[0]);
        }
        return makeError("Error", msg);
    });
    vm.addNative("TypeError", 1, [makeError](Vm& vm, VmValue* args, int,
                                                const Span&) {
        std::string msg;
        if (args[0].isObjKind(VmObject::KString)) {
            msg = static_cast<StringObj*>(args[0].obj)->value;
        } else {
            msg = vm.stringify(args[0]);
        }
        return makeError("TypeError", msg);
    });
    vm.addNative("RangeError", 1, [makeError](Vm& vm, VmValue* args, int,
                                                 const Span&) {
        std::string msg;
        if (args[0].isObjKind(VmObject::KString)) {
            msg = static_cast<StringObj*>(args[0].obj)->value;
        } else {
            msg = vm.stringify(args[0]);
        }
        return makeError("RangeError", msg);
    });

    // Canonical `konu.eylem` spellings: err.make / err.type / err.range.
    VmValue errNs = vm.makeNamespace("err");
    vm.pushRoot(&errNs);
    auto addErrField = [&](const char* field, const char* name) {
        vm.addNamespaceField(errNs, field, 1,
            [makeError, name](Vm& vm, VmValue* args, int, const Span&) -> VmValue {
                std::string msg;
                if (args[0].isObjKind(VmObject::KString))
                    msg = static_cast<StringObj*>(args[0].obj)->value;
                else
                    msg = vm.stringify(args[0]);
                return makeError(name, msg);
            });
    };
    addErrField("make", "Error");
    addErrField("type", "TypeError");
    addErrField("range", "RangeError");
    vm.popRoot();
    vm.defineGlobal("err", errNs);
}

} // namespace

// Installs the canonical `konu.eylem` names from the shared ApiNames table.
// Legacy names are left in place, so existing scripts keep working byte-for-byte.
// New canonical-only namespaces registered directly in the VM engine.
// Installed before the alias pass so `req.json`/`res.json` land on the same
// namespace objects and both engines expose identical shapes.
void registerScriptApiNamespaces(Vm& vm) {
    // app — safe configuration view. The rest of app.* comes from Apex3.Info.
    {
        VmValue ns = vm.findGlobal("app") ? *vm.findGlobal("app")
                                          : vm.makeNamespace("app");
        if (!vm.findGlobal("app")) vm.defineGlobal("app", ns);
        vm.pushRoot(&ns);
        vm.addNamespaceField(ns, "config", 0, [](Vm& vm, VmValue*, int,
                                                const Span&) -> VmValue {
            const Config& config = vm.config();
            ArrayObj* pairs = vm.newArray();
            VmValue result = VmValue::makeObj(pairs);
            RootGuard guard(vm, result);
            auto put = [&](const std::string& key, const std::string& value) {
                ArrayObj* pair = vm.newArray();
                VmValue pairValue = VmValue::makeObj(pair);
                RootGuard pairGuard(vm, pairValue);
                pair->items.push_back(VmValue::makeObj(vm.newString(key)));
                pair->items.push_back(VmValue::makeObj(vm.newString(value)));
                pairs->items.push_back(pairValue);
            };
            put("server.host", config.server.host);
            put("server.port", std::to_string(config.server.port));
            put("server.root", config.server.root);
            put("server.identity", config.server.identity ? "true" : "false");
            put("server.live", config.server.live ? "true" : "false");
            put("session.enabled", config.session.enabled ? "true" : "false");
            put("session.cookieName", config.session.cookieName);
            put("session.maxAge", std::to_string(config.session.maxAge));
            put("i18n.locale", config.i18n.locale);
            put("i18n.fallback", config.i18n.fallback);
            put("mail.from", config.mail.from);
            return result;
        });
        vm.popRoot();
    }

    // io/conv — canonical `konu.eylem` homes for the classic output and
    // conversion globals. The globals stay registered unchanged.
    {
        VmValue ns = vm.makeNamespace("io");
        vm.pushRoot(&ns);
        vm.addNamespaceField(ns, "write", 1, [](Vm& vm, VmValue* args, int,
                                                const Span&) -> VmValue {
            vm.print(args[0]);
            return VmValue::makeNil();
        });
        vm.popRoot();
        vm.defineGlobal("io", ns);
    }
    {
        VmValue ns = vm.makeNamespace("conv");
        vm.pushRoot(&ns);
        vm.addNamespaceField(ns, "str", 1, [](Vm& vm, VmValue* args, int,
                                             const Span&) -> VmValue {
            return VmValue::makeObj(vm.newString(vm.stringify(args[0])));
        });
        vm.addNamespaceField(ns, "len", 1, [](Vm& vm, VmValue* args, int,
                                             const Span& span) -> VmValue {
            if (args[0].isObjKind(VmObject::KArray))
                return VmValue::makeInt(static_cast<long long>(
                    static_cast<ArrayObj*>(args[0].obj)->items.size()));
            if (args[0].isObjKind(VmObject::KString))
                return VmValue::makeInt(static_cast<long long>(
                    static_cast<StringObj*>(args[0].obj)->value.size()));
            vm.runtimeError(span, "conv.len() expects an array or a string");
            return VmValue::makeNil();
        });
        vm.addNamespaceField(ns, "int", 1, [](Vm& vm, VmValue* args, int,
                                             const Span& span) -> VmValue {
            const VmValue& v = args[0];
            if (v.type == VmValue::Type::Int) return v;
            if (v.type == VmValue::Type::Float)
                return VmValue::makeInt(static_cast<long long>(v.number));
            if (v.type == VmValue::Type::Bool)
                return VmValue::makeInt(v.boolean ? 1 : 0);
            if (v.isObjKind(VmObject::KString))
                return VmValue::makeInt(std::strtoll(
                    static_cast<StringObj*>(v.obj)->value.c_str(), NULL, 10));
            vm.runtimeError(span, "conv.int() cannot convert this value");
            return VmValue::makeNil();
        });
        vm.popRoot();
        vm.defineGlobal("conv", ns);
    }

    // log — audit helper. The rest of log.* is installed by the alias pass.
    {
        VmValue ns = vm.findGlobal("log") ? *vm.findGlobal("log")
                                          : vm.makeNamespace("log");
        if (!vm.findGlobal("log")) vm.defineGlobal("log", ns);
        vm.pushRoot(&ns);
        vm.addNamespaceField(ns, "audit", 1, [](Vm& vm, VmValue* args, int,
                                                const Span& span) -> VmValue {
            std::string message = argString(vm, args, 0, "log.audit", span);
            vm.out() << "[AUDIT] " << message << '\n';
            return VmValue::makeBool(true);
        });
        vm.popRoot();
    }

    // cache — process-wide TTL cache, values are stored as strings.
    {
        VmValue ns = vm.makeNamespace("cache");
        vm.pushRoot(&ns);
        vm.addNamespaceField(ns, "set", 3, [](Vm& vm, VmValue* args, int,
                                              const Span& span) -> VmValue {
            std::string key = argString(vm, args, 0, "cache.set", span);
            int ttl = args[2].type == VmValue::Type::Int
                          ? static_cast<int>(args[2].integer) : 0;
            scriptcache::scriptCache().set(key, vm.stringify(args[1]), ttl);
            return VmValue::makeNil();
        });
        vm.addNamespaceField(ns, "get", 1, [](Vm& vm, VmValue* args, int,
                                              const Span& span) -> VmValue {
            std::string key = argString(vm, args, 0, "cache.get", span);
            std::string value;
            if (!scriptcache::scriptCache().get(key, value))
                return VmValue::makeNil();
            return VmValue::makeObj(vm.newString(value));
        });
        vm.addNamespaceField(ns, "has", 1, [](Vm& vm, VmValue* args, int,
                                              const Span& span) -> VmValue {
            std::string key = argString(vm, args, 0, "cache.has", span);
            return VmValue::makeBool(scriptcache::scriptCache().has(key));
        });
        vm.addNamespaceField(ns, "del", 1, [](Vm& vm, VmValue* args, int,
                                              const Span& span) -> VmValue {
            std::string key = argString(vm, args, 0, "cache.del", span);
            return VmValue::makeBool(scriptcache::scriptCache().remove(key));
        });
        vm.addNamespaceField(ns, "clear", 0, [](Vm&, VmValue*, int,
                                                const Span&) -> VmValue {
            scriptcache::scriptCache().clear();
            return VmValue::makeNil();
        });
        vm.addNamespaceField(ns, "save", 1, [](Vm& vm, VmValue* args, int,
                                              const Span& span) -> VmValue {
            std::string path = argString(vm, args, 0, "cache.save", span);
            return VmValue::makeBool(scriptcache::scriptCache().save(path));
        });
        vm.addNamespaceField(ns, "load", 1, [](Vm& vm, VmValue* args, int,
                                              const Span& span) -> VmValue {
            std::string path = argString(vm, args, 0, "cache.load", span);
            return VmValue::makeBool(scriptcache::scriptCache().load(path));
        });
        vm.defineGlobal("cache", ns);
        vm.popRoot();
    }

    // req — request metadata (query/header/body accessors).
    {
        VmValue ns = vm.findGlobal("req")
                         ? *vm.findGlobal("req") : vm.makeNamespace("req");
        if (!vm.findGlobal("req")) vm.defineGlobal("req", ns);
        vm.pushRoot(&ns);
        vm.addNamespaceField(ns, "header", 1, [](Vm& vm, VmValue* args, int,
                                                 const Span& span) -> VmValue {
            std::string key = lowerAsciiVm(argString(vm, args, 0, "req.header", span));
            const RequestData& req = vm.requestData();
            for (std::size_t i = 0; i < req.headers.size(); ++i) {
                if (lowerAsciiVm(req.headers[i].first) == key)
                    return VmValue::makeObj(vm.newString(req.headers[i].second));
            }
            return VmValue::makeObj(vm.newString(std::string()));
        });
        vm.addNamespaceField(ns, "query", 1, [](Vm& vm, VmValue* args, int,
                                                const Span& span) -> VmValue {
            std::string key = argString(vm, args, 0, "req.query", span);
            return VmValue::makeObj(vm.newString(
                vmutil::queryLookup(vm.requestData().query, key)));
        });
        vm.addNamespaceField(ns, "body", 0, [](Vm& vm, VmValue*, int,
                                               const Span&) -> VmValue {
            return VmValue::makeObj(vm.newString(vm.requestData().body));
        });
        vm.addNamespaceField(ns, "method", 0, [](Vm& vm, VmValue*, int,
                                                 const Span&) -> VmValue {
            return VmValue::makeObj(vm.newString(vm.requestData().method));
        });
        vm.addNamespaceField(ns, "path", 0, [](Vm& vm, VmValue*, int,
                                               const Span&) -> VmValue {
            return VmValue::makeObj(vm.newString(vm.requestData().path));
        });
        vm.popRoot();
    }

    // res — response writers.
    {
        VmValue ns = vm.findGlobal("res")
                         ? *vm.findGlobal("res") : vm.makeNamespace("res");
        if (!vm.findGlobal("res")) vm.defineGlobal("res", ns);
        vm.pushRoot(&ns);
        vm.addNamespaceField(ns, "status", 1, [](Vm& vm, VmValue* args, int,
                                                 const Span& span) -> VmValue {
            if (args[0].type != VmValue::Type::Int) {
                vm.runtimeError(span, "res.status() expects an integer");
                return VmValue::makeNil();
            }
            vm.setResponseStatus(static_cast<int>(args[0].integer));
            return VmValue::makeNil();
        });
        vm.addNamespaceField(ns, "header", 2, [](Vm& vm, VmValue* args, int,
                                                 const Span& span) -> VmValue {
            std::string key = argString(vm, args, 0, "res.header", span);
            std::string value = argString(vm, args, 1, "res.header", span);
            vm.setResponseHeader(key, value);
            return VmValue::makeNil();
        });
        vm.addNamespaceField(ns, "send", -1, [](Vm& vm, VmValue* args, int argc,
                                                const Span& span) -> VmValue {
            if (argc < 1) {
                vm.runtimeError(span, "res.send() expects a value");
                return VmValue::makeNil();
            }
            if (argc >= 2 && args[1].type == VmValue::Type::Int)
                vm.setResponseStatus(static_cast<int>(args[1].integer));
            vm.print(args[0]);
            return VmValue::makeNil();
        });
        vm.popRoot();
    }

    // sessions.get/set/has/id — short cookie-backed session accessors.
    {
        VmValue* found = vm.findGlobal("sessions");
        if (found && found->isObjKind(VmObject::KInstance)) {
            vm.pushRoot(found);
            vm.addNamespaceField(*found, "get", 1, [](Vm& vm, VmValue* args, int,
                                                      const Span& span) -> VmValue {
                std::string key = argString(vm, args, 0, "sessions.get", span);
                const RequestData& req = vm.requestData();
                std::map<std::string, std::string>::const_iterator it =
                    req.session.find(key);
                return it == req.session.end()
                           ? VmValue::makeObj(vm.newString(std::string()))
                           : VmValue::makeObj(vm.newString(it->second));
            });
            vm.addNamespaceField(*found, "set", 2, [](Vm& vm, VmValue* args, int,
                                                      const Span& span) -> VmValue {
                std::string key = argString(vm, args, 0, "sessions.set", span);
                RequestData& req = vm.mutableRequestData();
                req.session[key] = vm.stringify(args[1]);
                req.sessionDirty = true;
                return VmValue::makeNil();
            });
            vm.addNamespaceField(*found, "has", 1, [](Vm& vm, VmValue* args, int,
                                                      const Span& span) -> VmValue {
                std::string key = argString(vm, args, 0, "sessions.has", span);
                const RequestData& req = vm.requestData();
                return VmValue::makeBool(req.session.find(key) != req.session.end());
            });
            vm.addNamespaceField(*found, "id", 0, [](Vm& vm, VmValue*, int,
                                                     const Span&) -> VmValue {
                const RequestData& req = vm.requestData();
                std::map<std::string, std::string>::const_iterator it =
                    req.session.find("_sid");
                return it == req.session.end()
                           ? VmValue::makeObj(vm.newString(std::string()))
                           : VmValue::makeObj(vm.newString(it->second));
            });
            vm.popRoot();
        }
    }
}

// ---------------------------------------------------------------------------
// Derived API layer. Canonical-only conveniences whose algorithms live in
// common/ValueUtils.h, common/TimeUtils.h and common/Xml.h so the tree engine
// executes exactly the same code. Installed before the alias pass.
// ---------------------------------------------------------------------------
void registerDerivedApiNamespaces(Vm& vm) {
    auto getOrMake = [&](const char* name) -> VmValue {
        const VmValue* found = vm.findGlobal(name);
        if (found) return *found;
        VmValue ns = vm.makeNamespace(name);
        vm.defineGlobal(name, ns);
        return ns;
    };

    auto toTime = [&](const VmValue& v, const char* fname,
                      const Span& span) -> std::time_t {
        if (v.type == VmValue::Type::Int)
            return static_cast<std::time_t>(v.integer);
        if (v.isObjKind(VmObject::KString)) {
            std::time_t out = 0;
            if (timeutils::parseFlexible(
                    static_cast<StringObj*>(v.obj)->value, out))
                return out;
        }
        vm.runtimeError(span, std::string(fname) +
                                  "() expects a formatted time string or epoch");
        return 0;
    };

    // Pair-array marshalling for the new live-system APIs. JSON objects and
    // query objects share the same [[key, value], ...] representation.
    auto pairsToVm = [](Vm& vm, const urlutils::Pairs& pairs) -> VmValue {
        VmValue out = VmValue::makeObj(vm.newArray());
        RootGuard outGuard(vm, out);
        ArrayObj* result = static_cast<ArrayObj*>(out.obj);
        for (std::size_t i = 0; i < pairs.size(); ++i) {
            VmValue pair = VmValue::makeObj(vm.newArray());
            RootGuard pairGuard(vm, pair);
            ArrayObj* pairArray = static_cast<ArrayObj*>(pair.obj);
            pairArray->items.push_back(
                VmValue::makeObj(vm.newString(pairs[i].first)));
            pairArray->items.push_back(
                VmValue::makeObj(vm.newString(pairs[i].second)));
            result->items.push_back(pair);
        }
        return out;
    };
    auto vmToPairs = [](Vm& vm, VmValue* value, const char* fname,
                        const Span& span) -> urlutils::Pairs {
        if (!value->isObjKind(VmObject::KArray)) {
            vm.runtimeError(span, std::string(fname) +
                                      "() expects an array of [key, value] pairs");
        }
        ArrayObj* array = static_cast<ArrayObj*>(value->obj);
        urlutils::Pairs out;
        for (std::size_t i = 0; i < array->items.size(); ++i) {
            const VmValue& item = array->items[i];
            if (!item.isObjKind(VmObject::KArray)) {
                vm.runtimeError(span, std::string(fname) +
                                          "() expects an array of [key, value] pairs");
            }
            ArrayObj* pair = static_cast<ArrayObj*>(item.obj);
            if (pair->items.size() < 2 ||
                !pair->items[0].isObjKind(VmObject::KString) ||
                !pair->items[1].isObjKind(VmObject::KString)) {
                vm.runtimeError(span, std::string(fname) +
                                          "() expects an array of [key, value] pairs");
            }
            out.push_back(std::make_pair(
                static_cast<StringObj*>(pair->items[0].obj)->value,
                static_cast<StringObj*>(pair->items[1].obj)->value));
        }
        return out;
    };

    // ---- qs / url: request-time string handling --------------------------
    {
        VmValue ns = getOrMake("qs");
        vm.pushRoot(&ns);
        vm.addNamespaceField(ns, "parse", 1, [pairsToVm](Vm& vm, VmValue* args,
                                                         int, const Span& span) -> VmValue {
            std::string text = argString(vm, args, 0, "qs.parse", span);
            return pairsToVm(vm, urlutils::parseQuery(text));
        });
        vm.addNamespaceField(ns, "stringify", 1, [vmToPairs](Vm& vm, VmValue* args,
                                                             int, const Span& span) -> VmValue {
            urlutils::Pairs pairs = vmToPairs(vm, args, "qs.stringify", span);
            return VmValue::makeObj(vm.newString(urlutils::stringifyQuery(pairs)));
        });
        vm.popRoot();
    }
    {
        VmValue ns = getOrMake("url");
        vm.pushRoot(&ns);
        vm.addNamespaceField(ns, "parse", 1, [pairsToVm](Vm& vm, VmValue* args,
                                                         int, const Span& span) -> VmValue {
            std::string text = argString(vm, args, 0, "url.parse", span);
            urlutils::ParsedUrl parsed;
            urlutils::parseUrl(text, parsed);
            return pairsToVm(vm, urlutils::toPairs(parsed));
        });
        vm.addNamespaceField(ns, "build", 1, [vmToPairs](Vm& vm, VmValue* args,
                                                         int, const Span& span) -> VmValue {
            urlutils::Pairs pairs = vmToPairs(vm, args, "url.build", span);
            urlutils::ParsedUrl parsed;
            if (!urlutils::fromPairs(pairs, parsed)) {
                vm.runtimeError(span,
                    "url.build() expects fields: scheme, host, port, path, query, fragment");
            }
            return VmValue::makeObj(vm.newString(urlutils::build(parsed)));
        });
        vm.popRoot();
    }

    // ---- arr -------------------------------------------------------------
    {
        VmValue ns = getOrMake("arr");
        vm.pushRoot(&ns);

        vm.addNamespaceField(ns, "groupBy", 2, [](Vm& vm, VmValue* args, int,
                                                  const Span& span) -> VmValue {
            ArrayObj* array = argArray(vm, args, 0, "arr.groupBy", span);
            argCallback(vm, args, 1, "arr.groupBy", span);
            VmValue out = VmValue::makeObj(vm.newArray());
            RootGuard guard(vm, out);
            ArrayObj* result = static_cast<ArrayObj*>(out.obj);
            std::map<std::string, std::size_t> index;
            for (std::size_t i = 0; i < array->items.size(); ++i) {
                std::vector<VmValue> cbArgs(1, array->items[i]);
                VmValue keyValue = vm.callExternal(args[1], cbArgs);
                RootGuard keyGuard(vm, keyValue);
                std::string key = vm.stringify(keyValue);
                if (index.find(key) == index.end()) {
                    VmValue group = VmValue::makeObj(vm.newArray());
                    RootGuard groupGuard(vm, group);
                    VmValue pair = VmValue::makeObj(vm.newArray());
                    RootGuard pairGuard(vm, pair);
                    ArrayObj* pairArray = static_cast<ArrayObj*>(pair.obj);
                    pairArray->items.push_back(VmValue::makeObj(vm.newString(key)));
                    pairArray->items.push_back(group);
                    result->items.push_back(pair);
                    index[key] = result->items.size() - 1;
                }
                ArrayObj* pair =
                    static_cast<ArrayObj*>(result->items[index[key]].obj);
                static_cast<ArrayObj*>(pair->items[1].obj)->items.push_back(
                    array->items[i]);
            }
            return out;
        });

        vm.addNamespaceField(ns, "flatMap", 2, [](Vm& vm, VmValue* args, int,
                                                  const Span& span) -> VmValue {
            ArrayObj* array = argArray(vm, args, 0, "arr.flatMap", span);
            argCallback(vm, args, 1, "arr.flatMap", span);
            VmValue out = VmValue::makeObj(vm.newArray());
            RootGuard guard(vm, out);
            ArrayObj* result = static_cast<ArrayObj*>(out.obj);
            for (std::size_t i = 0; i < array->items.size(); ++i) {
                std::vector<VmValue> cbArgs(1, array->items[i]);
                VmValue mapped = vm.callExternal(args[1], cbArgs);
                RootGuard mappedGuard(vm, mapped);
                if (mapped.isObjKind(VmObject::KArray)) {
                    ArrayObj* inner = static_cast<ArrayObj*>(mapped.obj);
                    result->items.insert(result->items.end(),
                                         inner->items.begin(), inner->items.end());
                } else {
                    result->items.push_back(mapped);
                }
            }
            return out;
        });

        vm.addNamespaceField(ns, "count", 2, [](Vm& vm, VmValue* args, int,
                                                const Span& span) -> VmValue {
            ArrayObj* array = argArray(vm, args, 0, "arr.count", span);
            argCallback(vm, args, 1, "arr.count", span);
            int count = 0;
            for (std::size_t i = 0; i < array->items.size(); ++i) {
                std::vector<VmValue> cbArgs(1, array->items[i]);
                if (vmutil::isTruthy(vm.callExternal(args[1], cbArgs))) ++count;
            }
            return VmValue::makeInt(count);
        });

        vm.addNamespaceField(ns, "partition", 2, [](Vm& vm, VmValue* args, int,
                                                    const Span& span) -> VmValue {
            ArrayObj* array = argArray(vm, args, 0, "arr.partition", span);
            argCallback(vm, args, 1, "arr.partition", span);
            VmValue pass = VmValue::makeObj(vm.newArray());
            RootGuard passGuard(vm, pass);
            VmValue fail = VmValue::makeObj(vm.newArray());
            RootGuard failGuard(vm, fail);
            for (std::size_t i = 0; i < array->items.size(); ++i) {
                std::vector<VmValue> cbArgs(1, array->items[i]);
                ArrayObj* target = vmutil::isTruthy(vm.callExternal(args[1], cbArgs))
                                       ? static_cast<ArrayObj*>(pass.obj)
                                       : static_cast<ArrayObj*>(fail.obj);
                target->items.push_back(array->items[i]);
            }
            VmValue out = VmValue::makeObj(vm.newArray());
            RootGuard outGuard(vm, out);
            ArrayObj* result = static_cast<ArrayObj*>(out.obj);
            result->items.push_back(pass);
            result->items.push_back(fail);
            return out;
        });

        auto setOp = [](Vm& vm, VmValue* args, const Span& span, int op,
                        const char* fname) -> VmValue {
            ArrayObj* a = argArray(vm, args, 0, fname, span);
            ArrayObj* b = argArray(vm, args, 1, fname, span);
            std::vector<std::string> ak, bk;
            for (std::size_t i = 0; i < a->items.size(); ++i)
                ak.push_back(vm.stringify(a->items[i]));
            for (std::size_t i = 0; i < b->items.size(); ++i)
                bk.push_back(vm.stringify(b->items[i]));
            std::vector<std::string> keys;
            if (op == 0) keys = valueutils::unionStrings(ak, bk);
            else if (op == 1) keys = valueutils::intersectStrings(ak, bk);
            else keys = valueutils::diffStrings(ak, bk);
            VmValue out = VmValue::makeObj(vm.newArray());
            RootGuard guard(vm, out);
            ArrayObj* result = static_cast<ArrayObj*>(out.obj);
            for (std::size_t k = 0; k < keys.size(); ++k) {
                for (std::size_t i = 0; i < a->items.size(); ++i) {
                    if (vm.stringify(a->items[i]) == keys[k]) {
                        result->items.push_back(a->items[i]);
                        break;
                    }
                }
                if (op == 0) {
                    bool fromA = false;
                    for (std::size_t i = 0; i < a->items.size(); ++i) {
                        if (vm.stringify(a->items[i]) == keys[k]) { fromA = true; break; }
                    }
                    if (!fromA) {
                        for (std::size_t i = 0; i < b->items.size(); ++i) {
                            if (vm.stringify(b->items[i]) == keys[k]) {
                                result->items.push_back(b->items[i]);
                                break;
                            }
                        }
                    }
                }
            }
            return out;
        };
        vm.addNamespaceField(ns, "union", 2, [setOp](Vm& vm, VmValue* args, int,
                                                     const Span& span) -> VmValue {
            return setOp(vm, args, span, 0, "arr.union");
        });
        vm.addNamespaceField(ns, "intersect", 2, [setOp](Vm& vm, VmValue* args, int,
                                                        const Span& span) -> VmValue {
            return setOp(vm, args, span, 1, "arr.intersect");
        });
        vm.addNamespaceField(ns, "diff", 2, [setOp](Vm& vm, VmValue* args, int,
                                                   const Span& span) -> VmValue {
            return setOp(vm, args, span, 2, "arr.diff");
        });

        vm.addNamespaceField(ns, "range", 2, [](Vm& vm, VmValue* args, int,
                                                const Span& span) -> VmValue {
            if (args[0].type != VmValue::Type::Int ||
                args[1].type != VmValue::Type::Int)
                vm.runtimeError(span, "arr.range() expects integer bounds");
            std::vector<long long> values =
                valueutils::range(args[0].integer, args[1].integer);
            VmValue out = VmValue::makeObj(vm.newArray());
            RootGuard guard(vm, out);
            ArrayObj* result = static_cast<ArrayObj*>(out.obj);
            for (std::size_t i = 0; i < values.size(); ++i)
                result->items.push_back(VmValue::makeInt(values[i]));
            return out;
        });

        vm.addNamespaceField(ns, "shuffle", -1, [](Vm& vm, VmValue* args, int argc,
                                                   const Span& span) -> VmValue {
            ArrayObj* array = argArray(vm, args, 0, "arr.shuffle", span);
            unsigned int seed = 0x9E3779B9u;
            if (argc > 1 && args[1].type == VmValue::Type::Int)
                seed = static_cast<unsigned int>(args[1].integer);
            std::vector<std::size_t> order =
                valueutils::shuffledIndices(array->items.size(), seed);
            VmValue out = VmValue::makeObj(vm.newArray());
            RootGuard guard(vm, out);
            ArrayObj* result = static_cast<ArrayObj*>(out.obj);
            for (std::size_t i = 0; i < order.size(); ++i)
                result->items.push_back(array->items[order[i]]);
            return out;
        });

        vm.popRoot();
    }

    // ---- math ------------------------------------------------------------
    {
        VmValue ns = getOrMake("math");
        vm.pushRoot(&ns);
        vm.addNamespaceField(ns, "stddev", 1, [](Vm& vm, VmValue* args, int,
                                                 const Span& span) -> VmValue {
            return VmValue::makeFloat(valueutils::stddev(
                collectNumbers(vm, args, 0, "math.stddev", span)));
        });
        vm.addNamespaceField(ns, "variance", 1, [](Vm& vm, VmValue* args, int,
                                                   const Span& span) -> VmValue {
            return VmValue::makeFloat(valueutils::variance(
                collectNumbers(vm, args, 0, "math.variance", span)));
        });
        vm.addNamespaceField(ns, "percentile", 2, [](Vm& vm, VmValue* args, int,
                                                     const Span& span) -> VmValue {
            std::vector<double> values =
                collectNumbers(vm, args, 0, "math.percentile", span);
            double p = argNumber(vm, args, 1, "math.percentile", span);
            return VmValue::makeFloat(valueutils::percentile(values, p));
        });
        vm.addNamespaceField(ns, "gcd", 2, [](Vm& vm, VmValue* args, int,
                                              const Span& span) -> VmValue {
            if (args[0].type != VmValue::Type::Int ||
                args[1].type != VmValue::Type::Int)
                vm.runtimeError(span, "math.gcd() expects integers");
            return VmValue::makeInt(valueutils::gcd(args[0].integer, args[1].integer));
        });
        vm.addNamespaceField(ns, "lcm", 2, [](Vm& vm, VmValue* args, int,
                                              const Span& span) -> VmValue {
            if (args[0].type != VmValue::Type::Int ||
                args[1].type != VmValue::Type::Int)
                vm.runtimeError(span, "math.lcm() expects integers");
            return VmValue::makeInt(valueutils::lcm(args[0].integer, args[1].integer));
        });
        vm.addNamespaceField(ns, "roundTo", 2, [](Vm& vm, VmValue* args, int,
                                                  const Span& span) -> VmValue {
            double value = argNumber(vm, args, 0, "math.roundTo", span);
            if (args[1].type != VmValue::Type::Int)
                vm.runtimeError(span, "math.roundTo() expects an integer digit count");
            return VmValue::makeFloat(
                valueutils::roundTo(value, static_cast<int>(args[1].integer)));
        });
        vm.popRoot();
    }

    // ---- text ------------------------------------------------------------
    {
        VmValue ns = getOrMake("text");
        vm.pushRoot(&ns);
        vm.addNamespaceField(ns, "title", 1, [](Vm& vm, VmValue* args, int,
                                                 const Span& span) -> VmValue {
            return VmValue::makeObj(vm.newString(valueutils::title(
                argString(vm, args, 0, "text.title", span))));
        });
        vm.addNamespaceField(ns, "count", 2, [](Vm& vm, VmValue* args, int,
                                                 const Span& span) -> VmValue {
            const std::string& text = argString(vm, args, 0, "text.count", span);
            const std::string& needle = argString(vm, args, 1, "text.count", span);
            return VmValue::makeInt(
                static_cast<long long>(valueutils::countOccurrences(text, needle)));
        });
        vm.addNamespaceField(ns, "match", 2, [](Vm& vm, VmValue* args, int,
                                                 const Span& span) -> VmValue {
            const std::string& text = argString(vm, args, 0, "text.match", span);
            const std::string& pattern = argString(vm, args, 1, "text.match", span);
            std::vector<std::string> matches = valueutils::regexMatches(text, pattern);
            VmValue out = VmValue::makeObj(vm.newArray());
            RootGuard guard(vm, out);
            ArrayObj* result = static_cast<ArrayObj*>(out.obj);
            for (std::size_t i = 0; i < matches.size(); ++i)
                result->items.push_back(VmValue::makeObj(vm.newString(matches[i])));
            return out;
        });
        vm.popRoot();
    }

    // ---- clock -----------------------------------------------------------
    {
        VmValue ns = getOrMake("clock");
        vm.pushRoot(&ns);
        vm.addNamespaceField(ns, "diff", 2, [toTime](Vm& vm, VmValue* args, int,
                                                     const Span& span) -> VmValue {
            std::time_t a = toTime(args[0], "clock.diff", span);
            std::time_t b = toTime(args[1], "clock.diff", span);
            return VmValue::makeInt(timeutils::diff(a, b));
        });
        vm.addNamespaceField(ns, "add", 3, [toTime](Vm& vm, VmValue* args, int,
                                                    const Span& span) -> VmValue {
            std::time_t t = toTime(args[0], "clock.add", span);
            if (args[1].type != VmValue::Type::Int)
                vm.runtimeError(span, "clock.add() expects an integer amount");
            std::string unit = argString(vm, args, 2, "clock.add", span);
            std::time_t out = t;
            if (!timeutils::add(t, args[1].integer, unit, out))
                vm.runtimeError(span, "clock.add() expects unit s/m/h/d");
            return VmValue::makeObj(vm.newString(timeutils::formatDefault(out)));
        });
        vm.addNamespaceField(ns, "weekday", 1, [toTime](Vm& vm, VmValue* args, int,
                                                        const Span& span) -> VmValue {
            return VmValue::makeInt(timeutils::weekday(toTime(args[0], "clock.weekday", span)));
        });
        vm.addNamespaceField(ns, "iso", 1, [toTime](Vm& vm, VmValue* args, int,
                                                    const Span& span) -> VmValue {
            return VmValue::makeObj(vm.newString(
                timeutils::iso(toTime(args[0], "clock.iso", span))));
        });
        vm.addNamespaceField(ns, "fromEpoch", 1, [](Vm& vm, VmValue* args, int,
                                                    const Span& span) -> VmValue {
            if (args[0].type != VmValue::Type::Int)
                vm.runtimeError(span, "clock.fromEpoch() expects an integer epoch");
            return VmValue::makeObj(vm.newString(timeutils::formatDefault(
                static_cast<std::time_t>(args[0].integer))));
        });
        vm.popRoot();
    }

    // ---- json: safe field access on [key, value] pair objects -------------
    {
        VmValue ns = getOrMake("json");
        vm.pushRoot(&ns);
        auto findPair = [](ArrayObj* object, const std::string& key) -> std::size_t {
            for (std::size_t i = 0; i < object->items.size(); ++i) {
                const VmValue& item = object->items[i];
                if (!item.isObjKind(VmObject::KArray)) continue;
                ArrayObj* pair = static_cast<ArrayObj*>(item.obj);
                if (pair->items.size() >= 1 &&
                    pair->items[0].isObjKind(VmObject::KString) &&
                    static_cast<StringObj*>(pair->items[0].obj)->value == key)
                    return i;
            }
            return object->items.size();
        };
        vm.addNamespaceField(ns, "get", -1, [findPair](Vm& vm, VmValue* args, int argc,
                                                       const Span& span) -> VmValue {
            if (argc < 2 || argc > 3)
                vm.runtimeError(span, "json.get(o, key [, default]) has an invalid signature");
            ArrayObj* object = argArray(vm, args, 0, "json.get", span);
            std::string key = argString(vm, args, 1, "json.get", span);
            std::size_t at = findPair(object, key);
            if (at < object->items.size())
                return static_cast<ArrayObj*>(object->items[at].obj)->items[1];
            return argc == 3 ? args[2] : VmValue::makeNil();
        });
        vm.addNamespaceField(ns, "has", 2, [findPair](Vm& vm, VmValue* args, int,
                                                      const Span& span) -> VmValue {
            ArrayObj* object = argArray(vm, args, 0, "json.has", span);
            std::string key = argString(vm, args, 1, "json.has", span);
            return VmValue::makeBool(findPair(object, key) < object->items.size());
        });
        vm.addNamespaceField(ns, "set", 3, [findPair](Vm& vm, VmValue* args, int,
                                                      const Span& span) -> VmValue {
            ArrayObj* object = argArray(vm, args, 0, "json.set", span);
            std::string key = argString(vm, args, 1, "json.set", span);
            std::size_t at = findPair(object, key);
            if (at < object->items.size()) {
                static_cast<ArrayObj*>(object->items[at].obj)->items[1] = args[2];
            } else {
                VmValue pair = VmValue::makeObj(vm.newArray());
                RootGuard guard(vm, pair);
                ArrayObj* pairArray = static_cast<ArrayObj*>(pair.obj);
                pairArray->items.push_back(VmValue::makeObj(vm.newString(key)));
                pairArray->items.push_back(args[2]);
                object->items.push_back(pair);
            }
            return args[0];
        });
        vm.addNamespaceField(ns, "del", 2, [findPair](Vm& vm, VmValue* args, int,
                                                      const Span& span) -> VmValue {
            ArrayObj* object = argArray(vm, args, 0, "json.del", span);
            std::string key = argString(vm, args, 1, "json.del", span);
            std::size_t at = findPair(object, key);
            if (at == object->items.size()) return VmValue::makeBool(false);
            object->items.erase(object->items.begin() + static_cast<std::ptrdiff_t>(at));
            return VmValue::makeBool(true);
        });
        vm.popRoot();
    }

    // ---- fs: line-oriented helpers and rename ----------------------------
    {
        VmValue ns = getOrMake("fs");
        vm.pushRoot(&ns);
        vm.addNamespaceField(ns, "readLines", 1, [](Vm& vm, VmValue* args, int,
                                                    const Span& span) -> VmValue {
            std::string path = argString(vm, args, 0, "fs.readLines", span);
            std::string data;
            if (!fs::readFileBytes(path, data))
                vm.runtimeError(span, "fs.readLines() could not read file");
            std::vector<std::string> lines = valueutils::lines(data);
            VmValue out = VmValue::makeObj(vm.newArray());
            RootGuard guard(vm, out);
            ArrayObj* result = static_cast<ArrayObj*>(out.obj);
            for (std::size_t i = 0; i < lines.size(); ++i)
                result->items.push_back(VmValue::makeObj(vm.newString(lines[i])));
            return out;
        });
        vm.addNamespaceField(ns, "writeLines", 2, [](Vm& vm, VmValue* args, int,
                                                     const Span& span) -> VmValue {
            std::string path = argString(vm, args, 0, "fs.writeLines", span);
            ArrayObj* array = argArray(vm, args, 1, "fs.writeLines", span);
            std::string data;
            for (std::size_t i = 0; i < array->items.size(); ++i) {
                if (i) data += '\n';
                data += argString(vm, array->items.data() + i, 0, "fs.writeLines", span);
            }
            if (!array->items.empty()) data += '\n';
            return VmValue::makeBool(fs::writeFileBytes(path, data));
        });
        vm.addNamespaceField(ns, "move", 2, [](Vm& vm, VmValue* args, int,
                                               const Span& span) -> VmValue {
            std::string from = argString(vm, args, 0, "fs.move", span);
            std::string to = argString(vm, args, 1, "fs.move", span);
            return VmValue::makeBool(fs::moveFile(from, to));
        });
        vm.popRoot();
    }

    // ---- cache / rate introspection --------------------------------------
    {
        VmValue ns = getOrMake("cache");
        vm.pushRoot(&ns);
        vm.addNamespaceField(ns, "keys", 0, [](Vm& vm, VmValue*, int,
                                               const Span&) -> VmValue {
            std::vector<std::string> keys = scriptcache::scriptCache().keys();
            VmValue out = VmValue::makeObj(vm.newArray());
            RootGuard guard(vm, out);
            ArrayObj* result = static_cast<ArrayObj*>(out.obj);
            for (std::size_t i = 0; i < keys.size(); ++i)
                result->items.push_back(VmValue::makeObj(vm.newString(keys[i])));
            return out;
        });
        vm.addNamespaceField(ns, "size", 0, [](Vm&, VmValue*, int,
                                               const Span&) -> VmValue {
            return VmValue::makeInt(
                static_cast<long long>(scriptcache::scriptCache().size()));
        });
        vm.addNamespaceField(ns, "ttl", 1, [](Vm& vm, VmValue* args, int,
                                              const Span& span) -> VmValue {
            std::string key = argString(vm, args, 0, "cache.ttl", span);
            return VmValue::makeInt(scriptcache::scriptCache().ttl(key));
        });
        vm.addNamespaceField(ns, "incr", -1, [](Vm& vm, VmValue* args, int argc,
                                                const Span& span) -> VmValue {
            if (argc < 1 || argc > 2)
                vm.runtimeError(span, "cache.incr(key [, delta]) has an invalid signature");
            std::string key = argString(vm, args, 0, "cache.incr", span);
            long long delta = 1;
            if (argc == 2) {
                if (args[1].type != VmValue::Type::Int)
                    vm.runtimeError(span, "cache.incr() expects an integer delta");
                delta = args[1].integer;
            }
            long long value = 0;
            if (!scriptcache::scriptCache().incr(key, delta, value))
                vm.runtimeError(span, "cache.incr() value is not an integer");
            return VmValue::makeInt(value);
        });
        vm.addNamespaceField(ns, "expire", 2, [](Vm& vm, VmValue* args, int,
                                                 const Span& span) -> VmValue {
            std::string key = argString(vm, args, 0, "cache.expire", span);
            if (args[1].type != VmValue::Type::Int)
                vm.runtimeError(span, "cache.expire() expects an integer TTL");
            return VmValue::makeBool(scriptcache::scriptCache().expire(
                key, static_cast<int>(args[1].integer)));
        });
        vm.popRoot();
    }
    {
        VmValue ns = getOrMake("rate");
        vm.pushRoot(&ns);
        vm.addNamespaceField(ns, "clear", 1, [](Vm& vm, VmValue* args, int,
                                                const Span& span) -> VmValue {
            std::string key = argString(vm, args, 0, "rate.clear", span);
            return VmValue::makeBool(ratelimit::scriptLimiter().clear(key));
        });
        vm.addNamespaceField(ns, "peek", 2, [](Vm& vm, VmValue* args, int,
                                               const Span& span) -> VmValue {
            std::string key = argString(vm, args, 0, "rate.peek", span);
            if (args[1].type != VmValue::Type::Int)
                vm.runtimeError(span, "rate.peek() expects an integer window");
            return VmValue::makeInt(ratelimit::scriptLimiter().peek(
                key, static_cast<int>(args[1].integer)));
        });
        vm.popRoot();
    }

    // ---- log timing -------------------------------------------------------
    {
        VmValue ns = getOrMake("log");
        vm.pushRoot(&ns);
        vm.addNamespaceField(ns, "time", 1, [](Vm& vm, VmValue* args, int,
                                               const Span& span) -> VmValue {
            std::string label = argString(vm, args, 0, "log.time", span);
            scripttimer::scriptTimers().start(label);
            return VmValue::makeNil();
        });
        vm.addNamespaceField(ns, "timeEnd", 1, [](Vm& vm, VmValue* args, int,
                                                  const Span& span) -> VmValue {
            std::string label = argString(vm, args, 0, "log.timeEnd", span);
            return VmValue::makeInt(scripttimer::scriptTimers().stop(label));
        });
        vm.popRoot();
    }

    // ---- sessions del/clear ----------------------------------------------
    {
        VmValue* found = vm.findGlobal("sessions");
        if (found) {
            vm.pushRoot(found);
            vm.addNamespaceField(*found, "del", 1, [](Vm& vm, VmValue* args, int,
                                                      const Span& span) -> VmValue {
                std::string key = argString(vm, args, 0, "sessions.del", span);
                RequestData& req = vm.mutableRequestData();
                bool removed = req.session.erase(key) != 0;
                if (removed) req.sessionDirty = true;
                return VmValue::makeBool(removed);
            });
            vm.addNamespaceField(*found, "clear", 0, [](Vm& vm, VmValue*, int,
                                                        const Span&) -> VmValue {
                RequestData& req = vm.mutableRequestData();
                bool had = !req.session.empty();
                req.session.clear();
                if (had) req.sessionDirty = true;
                return VmValue::makeBool(had);
            });
            vm.popRoot();
        }
    }

    // ---- req / res accessors ---------------------------------------------
    {
        VmValue ns = getOrMake("req");
        vm.pushRoot(&ns);
        vm.addNamespaceField(ns, "form", 1, [](Vm& vm, VmValue* args, int,
                                               const Span& span) -> VmValue {
            std::string key = argString(vm, args, 0, "req.form", span);
            const RequestData& req = vm.requestData();
            for (std::size_t i = 0; i < req.form.size(); ++i)
                if (req.form[i].first == key)
                    return VmValue::makeObj(vm.newString(req.form[i].second));
            return VmValue::makeObj(vm.newString(std::string()));
        });
        vm.addNamespaceField(ns, "file", 1, [](Vm& vm, VmValue* args, int,
                                               const Span& span) -> VmValue {
            std::string key = argString(vm, args, 0, "req.file", span);
            const RequestData& req = vm.requestData();
            for (std::size_t i = 0; i < req.files.size(); ++i) {
                if (req.files[i].name != key) continue;
                VmValue out = VmValue::makeObj(vm.newArray());
                RootGuard guard(vm, out);
                ArrayObj* result = static_cast<ArrayObj*>(out.obj);
                result->items.push_back(VmValue::makeObj(vm.newString(req.files[i].filename)));
                result->items.push_back(VmValue::makeObj(vm.newString(req.files[i].contentType)));
                result->items.push_back(VmValue::makeObj(vm.newString(req.files[i].data)));
                return out;
            }
            return VmValue::makeNil();
        });
        vm.addNamespaceField(ns, "files", 0, [](Vm& vm, VmValue*, int,
                                                const Span&) -> VmValue {
            const RequestData& req = vm.requestData();
            VmValue out = VmValue::makeObj(vm.newArray());
            RootGuard guard(vm, out);
            ArrayObj* result = static_cast<ArrayObj*>(out.obj);
            for (std::size_t i = 0; i < req.files.size(); ++i)
                result->items.push_back(
                    VmValue::makeObj(vm.newString(req.files[i].filename)));
            return out;
        });
        vm.addNamespaceField(ns, "cookie", 1, [](Vm& vm, VmValue* args, int,
                                                 const Span& span) -> VmValue {
            std::string key = argString(vm, args, 0, "req.cookie", span);
            const RequestData& req = vm.requestData();
            for (std::size_t i = 0; i < req.headers.size(); ++i) {
                if (lowerAsciiVm(req.headers[i].first) != "cookie") continue;
                const std::string& header = req.headers[i].second;
                std::size_t pos = 0;
                while (pos < header.size()) {
                    std::size_t end = header.find(';', pos);
                    if (end == std::string::npos) end = header.size();
                    std::string item = header.substr(pos, end - pos);
                    std::size_t eq = item.find('=');
                    if (eq != std::string::npos) {
                        std::string name = item.substr(0, eq);
                        while (!name.empty() && name[0] == ' ') name.erase(0, 1);
                        if (name == key)
                            return VmValue::makeObj(vm.newString(item.substr(eq + 1)));
                    }
                    pos = end + 1;
                }
            }
            return VmValue::makeObj(vm.newString(std::string()));
        });
        vm.addNamespaceField(ns, "ip", 0, [](Vm& vm, VmValue*, int,
                                            const Span&) -> VmValue {
            const RequestData& req = vm.requestData();
            for (std::size_t i = 0; i < req.headers.size(); ++i) {
                std::string name = lowerAsciiVm(req.headers[i].first);
                if (name == "x-forwarded-for") {
                    const std::string& value = req.headers[i].second;
                    std::size_t comma = value.find(',');
                    return VmValue::makeObj(vm.newString(
                        comma == std::string::npos ? value : value.substr(0, comma)));
                }
                if (name == "x-real-ip")
                    return VmValue::makeObj(vm.newString(req.headers[i].second));
            }
            return VmValue::makeObj(vm.newString(std::string()));
        });
        vm.addNamespaceField(ns, "userAgent", 0, [](Vm& vm, VmValue*, int,
                                                    const Span&) -> VmValue {
            const RequestData& req = vm.requestData();
            for (std::size_t i = 0; i < req.headers.size(); ++i) {
                if (lowerAsciiVm(req.headers[i].first) == "user-agent")
                    return VmValue::makeObj(vm.newString(req.headers[i].second));
            }
            return VmValue::makeObj(vm.newString(std::string()));
        });
        vm.addNamespaceField(ns, "protocol", 0, [](Vm& vm, VmValue*, int,
                                                   const Span&) -> VmValue {
            return VmValue::makeObj(vm.newString(
                requestutils::protocol(vm.requestData().headers)));
        });
        vm.addNamespaceField(ns, "host", 0, [](Vm& vm, VmValue*, int,
                                               const Span&) -> VmValue {
            return VmValue::makeObj(
                vm.newString(requestutils::host(vm.requestData().headers)));
        });
        vm.addNamespaceField(ns, "secure", 0, [](Vm& vm, VmValue*, int,
                                                 const Span&) -> VmValue {
            return VmValue::makeBool(
                requestutils::secure(vm.requestData().headers));
        });
        vm.addNamespaceField(ns, "url", 0, [](Vm& vm, VmValue*, int,
                                              const Span&) -> VmValue {
            const RequestData& req = vm.requestData();
            return VmValue::makeObj(
                vm.newString(requestutils::url(req.path, req.query)));
        });
        vm.popRoot();
    }
    {
        VmValue ns = getOrMake("res");
        vm.pushRoot(&ns);
        vm.addNamespaceField(ns, "redirect", -1, [](Vm& vm, VmValue* args, int argc,
                                                    const Span& span) -> VmValue {
            if (argc < 1 || argc > 2)
                vm.runtimeError(span, "res.redirect(url [, status]) has an invalid signature");
            std::string url = argString(vm, args, 0, "res.redirect", span);
            int code = 302;
            if (argc == 2) {
                if (args[1].type != VmValue::Type::Int)
                    vm.runtimeError(span, "res.redirect() status must be an integer");
                code = static_cast<int>(args[1].integer);
            }
            vm.setResponseStatus(code);
            vm.setResponseHeader("Location", url);
            return VmValue::makeNil();
        });
        vm.addNamespaceField(ns, "cookie", 2, [](Vm& vm, VmValue* args, int,
                                                 const Span& span) -> VmValue {
            std::string key = argString(vm, args, 0, "res.cookie", span);
            std::string value = argString(vm, args, 1, "res.cookie", span);
            vm.setResponseHeader("Set-Cookie", key + "=" + value + "; Path=/");
            return VmValue::makeNil();
        });
        vm.addNamespaceField(ns, "type", 1, [](Vm& vm, VmValue* args, int,
                                               const Span& span) -> VmValue {
            std::string mime = argString(vm, args, 0, "res.type", span);
            vm.setResponseHeader("Content-Type", mime);
            return VmValue::makeNil();
        });
        vm.popRoot();
    }

    // ---- net: complete the HTTP verb set ---------------------------------
    {
        VmValue ns = getOrMake("net");
        vm.pushRoot(&ns);
        auto verbCall = [](Vm& vm, VmValue* args, int argc, const Span& span,
                           const char* method, const char* fname) -> VmValue {
            std::string url = argString(vm, args, 0, fname, span);
            std::string body;
            std::string headers;
            if (argc >= 2) body = argString(vm, args, 1, fname, span);
            if (argc >= 3) headers = argString(vm, args, 2, fname, span);
            HttpResponse result = Http::request(method, url, body, headers);
            if (!result.ok) vm.runtimeError(span, result.error);
            return VmValue::makeObj(vm.newString(result.body));
        };
        vm.addNamespaceField(ns, "patch", -1, [verbCall](Vm& vm, VmValue* args,
                                                         int argc, const Span& span) -> VmValue {
            return verbCall(vm, args, argc, span, "PATCH", "net.patch");
        });
        vm.addNamespaceField(ns, "head", -1, [verbCall](Vm& vm, VmValue* args,
                                                        int argc, const Span& span) -> VmValue {
            return verbCall(vm, args, argc, span, "HEAD", "net.head");
        });
        vm.addNamespaceField(ns, "json", -1, [](Vm& vm, VmValue* args, int argc,
                                                const Span& span) -> VmValue {
            if (argc < 1 || argc > 3)
                vm.runtimeError(span, "net.json(url [, body [, headers]]) has an invalid signature");
            std::string url = argString(vm, args, 0, "net.json", span);
            std::string body;
            if (argc >= 2) {
                if (args[1].isObjKind(VmObject::KString)) {
                    body = static_cast<StringObj*>(args[1].obj)->value;
                } else {
                    jsonAppend(vm, args[1], body, 0, span);
                }
            }
            std::string headers;
            if (argc == 3) headers = argString(vm, args, 2, "net.json", span);
            HttpResponse result = Http::request(argc >= 2 ? "POST" : "GET",
                                                url, body, headers);
            if (!result.ok) vm.runtimeError(span, result.error);
            std::size_t pos = 0;
            VmValue parsed = jsonParseValue(vm, result.body, pos, span, 0);
            skipJsonSpace(result.body, pos);
            if (pos != result.body.size())
                vm.runtimeError(span, "json.parse() invalid JSON");
            return parsed;
        });
        vm.popRoot();
    }

    // ---- xml: expose the existing config parser to scripts ---------------
    {
        VmValue ns = getOrMake("xml");
        vm.pushRoot(&ns);
        auto nodeToVm = [&](const XmlNode& node, auto&& self) -> VmValue {
            VmValue out = VmValue::makeObj(vm.newArray());
            RootGuard guard(vm, out);
            ArrayObj* arr = static_cast<ArrayObj*>(out.obj);
            arr->items.push_back(VmValue::makeObj(vm.newString(node.name)));
            VmValue attrs = VmValue::makeObj(vm.newArray());
            RootGuard attrsGuard(vm, attrs);
            ArrayObj* attrsArr = static_cast<ArrayObj*>(attrs.obj);
            for (std::map<std::string, std::string>::const_iterator it =
                     node.attributes.begin(); it != node.attributes.end(); ++it) {
                VmValue pair = VmValue::makeObj(vm.newArray());
                RootGuard pairGuard(vm, pair);
                ArrayObj* pairArr = static_cast<ArrayObj*>(pair.obj);
                pairArr->items.push_back(VmValue::makeObj(vm.newString(it->first)));
                pairArr->items.push_back(VmValue::makeObj(vm.newString(it->second)));
                attrsArr->items.push_back(pair);
            }
            arr->items.push_back(attrs);
            arr->items.push_back(VmValue::makeObj(vm.newString(node.text)));
            VmValue children = VmValue::makeObj(vm.newArray());
            RootGuard childrenGuard(vm, children);
            ArrayObj* childrenArr = static_cast<ArrayObj*>(children.obj);
            for (std::size_t i = 0; i < node.children.size(); ++i)
                childrenArr->items.push_back(self(node.children[i], self));
            arr->items.push_back(children);
            return out;
        };
        auto nodeField = [](Vm& vm, VmValue* args, int index, const char* fname,
                            const Span& span) -> ArrayObj* {
            if (!args[index].isObjKind(VmObject::KArray))
                vm.runtimeError(span, std::string(fname) + "() expects an xml node");
            return static_cast<ArrayObj*>(args[index].obj);
        };
        vm.addNamespaceField(ns, "read", 1, [nodeToVm](Vm& vm, VmValue* args, int,
                                                       const Span& span) -> VmValue {
            std::string text = argString(vm, args, 0, "xml.read", span);
            XmlNode root;
            std::string error;
            if (!XmlParser::parse(text, root, error))
                vm.runtimeError(span, "xml.read() invalid XML: " + error);
            return nodeToVm(root, nodeToVm);
        });
        vm.addNamespaceField(ns, "name", 1, [nodeField](Vm& vm, VmValue* args, int,
                                                        const Span& span) -> VmValue {
            ArrayObj* node = nodeField(vm, args, 0, "xml.name", span);
            return node->items[0];
        });
        vm.addNamespaceField(ns, "text", 1, [nodeField](Vm& vm, VmValue* args, int,
                                                        const Span& span) -> VmValue {
            ArrayObj* node = nodeField(vm, args, 0, "xml.text", span);
            return node->items[2];
        });
        vm.addNamespaceField(ns, "attr", 2, [nodeField](Vm& vm, VmValue* args, int,
                                                        const Span& span) -> VmValue {
            ArrayObj* node = nodeField(vm, args, 0, "xml.attr", span);
            std::string key = argString(vm, args, 1, "xml.attr", span);
            ArrayObj* attrs = static_cast<ArrayObj*>(node->items[1].obj);
            for (std::size_t i = 0; i < attrs->items.size(); ++i) {
                ArrayObj* pair = static_cast<ArrayObj*>(attrs->items[i].obj);
                if (static_cast<StringObj*>(pair->items[0].obj)->value == key)
                    return pair->items[1];
            }
            return VmValue::makeObj(vm.newString(std::string()));
        });
        vm.addNamespaceField(ns, "children", 1, [nodeField](Vm& vm, VmValue* args, int,
                                                            const Span& span) -> VmValue {
            ArrayObj* node = nodeField(vm, args, 0, "xml.children", span);
            return node->items[3];
        });
        vm.addNamespaceField(ns, "get", 2, [nodeField](Vm& vm, VmValue* args, int,
                                                       const Span& span) -> VmValue {
            ArrayObj* node = nodeField(vm, args, 0, "xml.get", span);
            std::string name = argString(vm, args, 1, "xml.get", span);
            ArrayObj* children = static_cast<ArrayObj*>(node->items[3].obj);
            for (std::size_t i = 0; i < children->items.size(); ++i) {
                ArrayObj* child = static_cast<ArrayObj*>(children->items[i].obj);
                if (static_cast<StringObj*>(child->items[0].obj)->value == name)
                    return children->items[i];
            }
            return VmValue::makeNil();
        });
        vm.popRoot();
    }

    // ---- Phase 42: additional canonical `konu.eylem` APIs -------------------
    // Mirrors Interpreter::installDerivedApiNamespaces() exactly: same names,
    // arities, argument validation order and error strings.
    {
        auto headerOf = [](const RequestData& req, const std::string& name) -> std::string {
            std::string wanted = name;
            for (std::size_t i = 0; i < wanted.size(); ++i)
                wanted[i] = static_cast<char>(std::tolower(static_cast<unsigned char>(wanted[i])));
            for (std::size_t i = 0; i < req.headers.size(); ++i) {
                std::string key = req.headers[i].first;
                for (std::size_t j = 0; j < key.size(); ++j)
                    key[j] = static_cast<char>(std::tolower(static_cast<unsigned char>(key[j])));
                if (key == wanted) return req.headers[i].second;
            }
            return std::string();
        };
        auto intervalOf = [&](Vm& vm, const VmValue& value, const char* fname,
                              const Span& span) -> long long {
            long long ms = 0;
            if (value.type == VmValue::Type::Int) {
                ms = value.integer;
            } else if (value.isObjKind(VmObject::KString)) {
                std::string text = static_cast<StringObj*>(value.obj)->value;
                if (!cronutil::parseIntervalMs(text, ms))
                    vm.runtimeError(span, std::string(fname) +
                        "() interval must be like '500ms', '5s', '1m' or '1h'");
            } else {
                vm.runtimeError(span,
                                std::string(fname) + "() interval must be a duration");
            }
            if (ms < 0)
                vm.runtimeError(span,
                                std::string(fname) + "() interval must not be negative");
            return ms;
        };
        auto makeStringArray = [](Vm& vm,
                const std::vector<std::string>& items) -> VmValue {
            VmValue out = VmValue::makeObj(vm.newArray());
            RootGuard guard(vm, out);
            ArrayObj* arr = static_cast<ArrayObj*>(out.obj);
            for (std::size_t i = 0; i < items.size(); ++i)
                arr->items.push_back(
                    VmValue::makeObj(vm.newString(items[i])));
            return out;
        };
        // Numbers sort before strings; other values form a third group. A
        // type rank keeps the comparator a strict weak ordering even when a
        // callback mixes numbers and strings.
        auto lessValue = [](Vm& vm, const VmValue& a, const VmValue& b) -> bool {
            const bool aNumber = vmutil::isNumber(a);
            const bool bNumber = vmutil::isNumber(b);
            const bool aString = a.isObjKind(VmObject::KString);
            const bool bString = b.isObjKind(VmObject::KString);
            const int aRank = aNumber ? 0 : (aString ? 1 : 2);
            const int bRank = bNumber ? 0 : (bString ? 1 : 2);
            if (aRank != bRank) return aRank < bRank;
            if (aRank == 0) return vmutil::toDouble(a) < vmutil::toDouble(b);
            if (aRank == 1)
                return static_cast<StringObj*>(a.obj)->value <
                       static_cast<StringObj*>(b.obj)->value;
            return vm.stringify(a) < vm.stringify(b);
        };
        auto dbParams = [](Vm& vm, VmValue* value, const Span& span,
                           const char* fname) -> std::vector<DbParam> {
            if (value->type != VmValue::Type::Obj ||
                !value->isObjKind(VmObject::KArray)) {
                vm.runtimeError(span, std::string(fname) +
                                          "() expects an array of parameters");
            }
            ArrayObj* array = static_cast<ArrayObj*>(value->obj);
            std::vector<DbParam> out;
            for (std::size_t i = 0; i < array->items.size(); ++i)
                out.push_back(dbParamOf(vm, array->items[i], span, fname));
            return out;
        };
        auto dbHandle = [](Vm& vm, const VmValue& value, const Span& span,
                           const char* fname) -> DbConn* {
            if (value.type != VmValue::Type::Int)
                vm.runtimeError(span,
                                std::string(fname) + "() expects an integer handle");
            DbConn* conn = vm.dbConn(value.integer);
            if (!conn)
                vm.runtimeError(span, std::string(fname) + "() invalid handle");
            return conn;
        };

        // json.pretty / json.clone
        {
            VmValue ns = getOrMake("json");
            vm.pushRoot(&ns);
            vm.addNamespaceField(ns, "pretty", 1, [](Vm& vm, VmValue* args, int,
                    const Span& span) -> VmValue {
                std::string text = argString(vm, args, 0, "json.pretty", span);
                return VmValue::makeObj(vm.newString(apiextra::jsonPretty(text)));
            });
            vm.addNamespaceField(ns, "clone", 1, [](Vm& vm, VmValue* args, int,
                    const Span&) -> VmValue {
                std::function<VmValue(Vm&, const VmValue&, int)> copyValue =
                    [&](Vm& vm, const VmValue& value, int depth) -> VmValue {
                    if (depth > 64) return VmValue::makeNil();
                    if (!value.isObjKind(VmObject::KArray)) return value;
                    VmValue out = VmValue::makeObj(vm.newArray());
                    RootGuard guard(vm, out);
                    ArrayObj* source = static_cast<ArrayObj*>(value.obj);
                    ArrayObj* target = static_cast<ArrayObj*>(out.obj);
                    for (std::size_t i = 0; i < source->items.size(); ++i)
                        target->items.push_back(copyValue(vm, source->items[i], depth + 1));
                    return out;
                };
                return copyValue(vm, args[0], 0);
            });
            vm.popRoot();
        }

        // path.abs / isAbs / relative / sep
        {
            VmValue ns = getOrMake("path");
            vm.pushRoot(&ns);
            vm.addNamespaceField(ns, "abs", 1, [](Vm& vm, VmValue* args, int,
                    const Span& span) -> VmValue {
                std::string path = argString(vm, args, 0, "path.abs", span);
                return VmValue::makeObj(vm.newString(fs::absolute(path)));
            });
            vm.addNamespaceField(ns, "isAbs", 1, [](Vm& vm, VmValue* args, int,
                    const Span& span) -> VmValue {
                std::string path = argString(vm, args, 0, "path.isAbs", span);
                return VmValue::makeBool(apiextra::pathIsAbsolute(path));
            });
            vm.addNamespaceField(ns, "relative", 2, [](Vm& vm, VmValue* args, int,
                    const Span& span) -> VmValue {
                std::string from = argString(vm, args, 0, "path.relative", span);
                std::string to = argString(vm, args, 1, "path.relative", span);
                return VmValue::makeObj(vm.newString(apiextra::pathRelative(from, to)));
            });
            vm.addNamespaceField(ns, "sep", 0, [](Vm& vm, VmValue*, int,
                    const Span&) -> VmValue {
                return VmValue::makeObj(vm.newString(apiextra::pathSeparator()));
            });
            vm.popRoot();
        }

        // url.join / url.encodeQuery
        {
            VmValue ns = getOrMake("url");
            vm.pushRoot(&ns);
            vm.addNamespaceField(ns, "join", 2, [](Vm& vm, VmValue* args, int,
                    const Span& span) -> VmValue {
                std::string base = argString(vm, args, 0, "url.join", span);
                std::string relative = argString(vm, args, 1, "url.join", span);
                return VmValue::makeObj(vm.newString(apiextra::urlJoin(base, relative)));
            });
            vm.addNamespaceField(ns, "encodeQuery", 1, [vmToPairs](Vm& vm,
                    VmValue* args, int, const Span& span) -> VmValue {
                urlutils::Pairs pairs = vmToPairs(vm, args, "url.encodeQuery", span);
                return VmValue::makeObj(
                    vm.newString(apiextra::encodeQuery(pairs)));
            });
            vm.popRoot();
        }

        // mail.validate
        {
            VmValue ns = getOrMake("mail");
            vm.pushRoot(&ns);
            vm.addNamespaceField(ns, "validate", 1, [](Vm& vm, VmValue* args, int,
                    const Span& span) -> VmValue {
                std::string address = argString(vm, args, 0, "mail.validate", span);
                return VmValue::makeBool(validation::isEmail(address));
            });
            vm.popRoot();
        }

        // cron.once
        {
            VmValue ns = getOrMake("cron");
            vm.pushRoot(&ns);
            vm.addNamespaceField(ns, "once", 2, [intervalOf](Vm& vm, VmValue* args,
                    int, const Span& span) -> VmValue {
                long long ms = intervalOf(vm, args[0], "cron.once", span);
                argCallback(vm, args, 1, "cron.once", span);
                return VmValue::makeInt(vm.addTimer(args[1], ms, 0));
            });
            vm.popRoot();
        }

        // i18n.has / i18n.locale
        {
            VmValue ns = getOrMake("i18n");
            vm.pushRoot(&ns);
            vm.addNamespaceField(ns, "has", 1, [](Vm& vm, VmValue* args, int,
                    const Span& span) -> VmValue {
                std::string key = argString(vm, args, 0, "i18n.has", span);
                const I18nSettings& settings = vm.config().i18n;
                const char* locales[2] = { settings.locale.c_str(),
                                           settings.fallback.c_str() };
                for (int i = 0; i < 2; ++i) {
                    if (locales[i][0] == '\0') continue;
                    std::string path = fs::join(
                        settings.dir, std::string(locales[i]) + ".txt");
                    std::map<std::string, std::string> catalog =
                        i18nutil::loadCatalog(path);
                    if (catalog.find(key) != catalog.end())
                        return VmValue::makeBool(true);
                }
                return VmValue::makeBool(false);
            });
            vm.addNamespaceField(ns, "locale", 0, [](Vm& vm, VmValue*, int,
                    const Span&) -> VmValue {
                return VmValue::makeObj(vm.newString(vm.config().i18n.locale));
            });
            vm.popRoot();
        }

        // test.contains / test.throws
        {
            VmValue ns = getOrMake("test");
            vm.pushRoot(&ns);
            vm.addNamespaceField(ns, "contains", 2, [](Vm& vm, VmValue* args, int,
                    const Span& span) -> VmValue {
                bool found = false;
                if (args[0].isObjKind(VmObject::KString) &&
                    args[1].isObjKind(VmObject::KString)) {
                    std::string hay = static_cast<StringObj*>(args[0].obj)->value;
                    std::string needle = static_cast<StringObj*>(args[1].obj)->value;
                    found = hay.find(needle) != std::string::npos;
                } else if (args[0].isObjKind(VmObject::KArray)) {
                    ArrayObj* arr = static_cast<ArrayObj*>(args[0].obj);
                    for (std::size_t i = 0; i < arr->items.size(); ++i) {
                        if (vmutil::valuesEqual(arr->items[i], args[1])) {
                            found = true;
                            break;
                        }
                    }
                } else {
                    vm.runtimeError(span,
                        "test.contains() expects a string or array");
                }
                if (found) return VmValue::makeBool(true);
                vm.runtimeError(span, "test.contains failed: expected '" +
                    vm.stringify(args[1]) + "' in '" + vm.stringify(args[0]) + "'");
                return VmValue::makeNil();
            });
            vm.addNamespaceField(ns, "throws", 1, [](Vm& vm, VmValue* args, int,
                    const Span& span) -> VmValue {
                argCallback(vm, args, 0, "test.throws", span);
                bool threw = false;
                try {
                    std::vector<VmValue> none;
                    vm.callExternal(args[0], none);
                } catch (const RuntimeError&) {
                    threw = true;
                }
                return VmValue::makeBool(threw);
            });
            vm.popRoot();
        }

        // regex.test / match / replace / split
        {
            VmValue ns = getOrMake("regex");
            vm.pushRoot(&ns);
            vm.addNamespaceField(ns, "test", 2, [](Vm& vm, VmValue* args, int,
                    const Span& span) -> VmValue {
                std::string text = argString(vm, args, 0, "regex.test", span);
                std::string pattern = argString(vm, args, 1, "regex.test", span);
                std::vector<std::string> groups;
                std::string error;
                bool matched = apiextra::regexMatches(text, pattern, groups, error);
                if (!error.empty())
                    vm.runtimeError(span, "regex.test() invalid pattern: " + error);
                return VmValue::makeBool(matched);
            });
            vm.addNamespaceField(ns, "match", 2, [makeStringArray](Vm& vm,
                    VmValue* args, int, const Span& span) -> VmValue {
                std::string text = argString(vm, args, 0, "regex.match", span);
                std::string pattern = argString(vm, args, 1, "regex.match", span);
                std::vector<std::string> groups;
                std::string error;
                bool matched = apiextra::regexMatches(text, pattern, groups, error);
                if (!error.empty())
                    vm.runtimeError(span, "regex.match() invalid pattern: " + error);
                return matched ? makeStringArray(vm, groups) : VmValue::makeNil();
            });
            vm.addNamespaceField(ns, "replace", 3, [](Vm& vm, VmValue* args, int,
                    const Span& span) -> VmValue {
                std::string text = argString(vm, args, 0, "regex.replace", span);
                std::string pattern = argString(vm, args, 1, "regex.replace", span);
                std::string replacement = argString(vm, args, 2, "regex.replace", span);
                std::string out;
                std::string error;
                if (!apiextra::regexReplace(text, pattern, replacement, out, error))
                    vm.runtimeError(span, "regex.replace() invalid pattern: " + error);
                return VmValue::makeObj(vm.newString(out));
            });
            vm.addNamespaceField(ns, "split", 2, [makeStringArray](Vm& vm,
                    VmValue* args, int, const Span& span) -> VmValue {
                std::string text = argString(vm, args, 0, "regex.split", span);
                std::string pattern = argString(vm, args, 1, "regex.split", span);
                std::vector<std::string> parts;
                std::string error;
                if (!apiextra::regexSplit(text, pattern, parts, error))
                    vm.runtimeError(span, "regex.split() invalid pattern: " + error);
                return makeStringArray(vm, parts);
            });
            vm.popRoot();
        }

        // cache.remember
        {
            VmValue ns = getOrMake("cache");
            vm.pushRoot(&ns);
            vm.addNamespaceField(ns, "remember", 3, [](Vm& vm, VmValue* args, int,
                    const Span& span) -> VmValue {
                std::string key = argString(vm, args, 0, "cache.remember", span);
                if (args[1].type != VmValue::Type::Int)
                    vm.runtimeError(span, "cache.remember() expects an integer ttl");
                argCallback(vm, args, 2, "cache.remember", span);
                std::string cached;
                if (scriptcache::scriptCache().get(key, cached))
                    return VmValue::makeObj(vm.newString(cached));
                std::vector<VmValue> none;
                VmValue computed = vm.callExternal(args[2], none);
                cached = vm.stringify(computed);
                scriptcache::scriptCache().set(
                    key, cached, static_cast<int>(args[1].integer));
                return VmValue::makeObj(vm.newString(cached));
            });
            vm.popRoot();
        }

        // res.file / res.download
        {
            VmValue ns = getOrMake("res");
            vm.pushRoot(&ns);
            vm.addNamespaceField(ns, "file", 1, [](Vm& vm, VmValue* args, int,
                    const Span& span) -> VmValue {
                std::string path = argString(vm, args, 0, "res.file", span);
                if (!fs::isSafeRelativePath(path))
                    vm.runtimeError(span, "res.file() path must be a safe relative path");
                std::string data;
                if (!fs::readFileBytes(path, data))
                    vm.runtimeError(span, "res.file() could not read '" + path + "'");
                vm.print(VmValue::makeObj(vm.newString(data)));
                return VmValue::makeNil();
            });
            vm.addNamespaceField(ns, "download", -1, [](Vm& vm, VmValue* args,
                    int argc, const Span& span) -> VmValue {
                if (argc < 1 || argc > 2)
                    vm.runtimeError(span,
                        "res.download(path [, name]) has an invalid signature");
                std::string path = argString(vm, args, 0, "res.download", span);
                if (!fs::isSafeRelativePath(path))
                    vm.runtimeError(span, "res.download() path must be a safe relative path");
                std::string name = argc == 2
                    ? argString(vm, args, 1, "res.download", span)
                    : fs::filename(path);
                std::string data;
                if (!fs::readFileBytes(path, data))
                    vm.runtimeError(span, "res.download() could not read '" + path + "'");
                vm.setResponseHeader(
                    "Content-Disposition",
                    "attachment; filename=\"" +
                        apiextra::contentDispositionName(name) + "\"");
                vm.print(VmValue::makeObj(vm.newString(data)));
                return VmValue::makeNil();
            });
            vm.popRoot();
        }

        // req.accepts / req.isJson
        {
            VmValue ns = getOrMake("req");
            vm.pushRoot(&ns);
            vm.addNamespaceField(ns, "accepts", 1, [headerOf](Vm& vm,
                    VmValue* args, int, const Span& span) -> VmValue {
                std::string type = argString(vm, args, 0, "req.accepts", span);
                return VmValue::makeBool(apiextra::acceptsMime(
                    headerOf(vm.requestData(), "Accept"), type));
            });
            vm.addNamespaceField(ns, "isJson", 0, [headerOf](Vm& vm, VmValue*,
                    int, const Span&) -> VmValue {
                return VmValue::makeBool(apiextra::isJsonContentType(
                    headerOf(vm.requestData(), "Content-Type")));
            });
            vm.popRoot();
        }

        // fs.safeWrite
        {
            VmValue ns = getOrMake("fs");
            vm.pushRoot(&ns);
            vm.addNamespaceField(ns, "safeWrite", 2, [](Vm& vm, VmValue* args,
                    int, const Span& span) -> VmValue {
                std::string path = argString(vm, args, 0, "fs.safeWrite", span);
                std::string data = argString(vm, args, 1, "fs.safeWrite", span);
                return VmValue::makeBool(apiextra::fsSafeWrite(path, data));
            });
            vm.popRoot();
        }

        // db.count / db.exists / db.upsert
        {
            VmValue ns = getOrMake("db");
            vm.pushRoot(&ns);
            vm.addNamespaceField(ns, "count", -1, [dbParams, dbHandle](Vm& vm,
                    VmValue* args, int argc, const Span& span) -> VmValue {
                if (argc < 2 || argc > 3)
                    vm.runtimeError(span,
                        "db.count(db, sql [, params]) has an invalid signature");
                DbConn* conn = dbHandle(vm, args[0], span, "db.count");
                std::string sql = argString(vm, args, 1, "db.count", span);
                std::vector<DbParam> params;
                if (argc == 3) params = dbParams(vm, args + 2, span, "db.count");
                DbResult result;
                std::string error;
                if (!conn->queryPrepared(sql, params, result, error))
                    vm.runtimeError(span, "db.count() failed: " + error);
                if (result.rows.empty() || result.rows[0].values.empty())
                    return VmValue::makeInt(0);
                return VmValue::makeInt(std::strtoll(
                    result.rows[0].values[0].c_str(), NULL, 10));
            });
            vm.addNamespaceField(ns, "exists", -1, [dbParams, dbHandle](Vm& vm,
                    VmValue* args, int argc, const Span& span) -> VmValue {
                if (argc < 2 || argc > 3)
                    vm.runtimeError(span,
                        "db.exists(db, sql [, params]) has an invalid signature");
                DbConn* conn = dbHandle(vm, args[0], span, "db.exists");
                std::string sql = argString(vm, args, 1, "db.exists", span);
                std::vector<DbParam> params;
                if (argc == 3) params = dbParams(vm, args + 2, span, "db.exists");
                DbResult result;
                std::string error;
                if (!conn->queryPrepared(sql, params, result, error))
                    vm.runtimeError(span, "db.exists() failed: " + error);
                return VmValue::makeBool(!result.rows.empty());
            });
            vm.addNamespaceField(ns, "upsert", 3, [dbHandle](Vm& vm, VmValue* args,
                    int, const Span& span) -> VmValue {
                DbConn* conn = dbHandle(vm, args[0], span, "db.upsert");
                std::string table = argString(vm, args, 1, "db.upsert", span);
                if (!apiextra::isSafeSqlIdentifier(table))
                    vm.runtimeError(span, "db.upsert() unsafe table name");
                ArrayObj* pairs = argArray(vm, args, 2, "db.upsert", span);
                std::vector<std::string> columns;
                std::vector<DbParam> params;
                for (std::size_t i = 0; i < pairs->items.size(); ++i) {
                    if (!pairs->items[i].isObjKind(VmObject::KArray))
                        vm.runtimeError(span,
                            "db.upsert() expects an array of [column, value] pairs");
                    ArrayObj* pair = static_cast<ArrayObj*>(pairs->items[i].obj);
                    if (pair->items.size() != 2 ||
                        !pair->items[0].isObjKind(VmObject::KString))
                        vm.runtimeError(span,
                            "db.upsert() expects an array of [column, value] pairs");
                    std::string column =
                        static_cast<StringObj*>(pair->items[0].obj)->value;
                    if (!apiextra::isSafeSqlIdentifier(column))
                        vm.runtimeError(span, "db.upsert() unsafe column name");
                    columns.push_back(column);
                    params.push_back(dbParamOf(vm, pair->items[1], span, "db.upsert"));
                }
                if (columns.empty())
                    vm.runtimeError(span, "db.upsert() expects at least one column");
                std::string error;
                if (!conn->execPrepared(apiextra::upsertSql(table, columns),
                                        params, &error))
                    vm.runtimeError(span, "db.upsert() failed: " + error);
                return VmValue::makeInt(conn->changes());
            });
            vm.popRoot();
        }

        // arr.sortBy / uniqueBy / min / max
        {
            VmValue ns = getOrMake("arr");
            vm.pushRoot(&ns);
            vm.addNamespaceField(ns, "sortBy", 2, [lessValue](Vm& vm, VmValue* args,
                    int, const Span& span) -> VmValue {
                ArrayObj* items = argArray(vm, args, 0, "arr.sortBy", span);
                argCallback(vm, args, 1, "arr.sortBy", span);
                // Keep every callback key reachable from a rooted array while
                // later callbacks may trigger a cycle. Only indices travel in
                // the sort vector, so no raw key is left unrooted.
                VmValue keys = VmValue::makeObj(vm.newArray());
                RootGuard keysGuard(vm, keys);
                ArrayObj* keyArray = static_cast<ArrayObj*>(keys.obj);
                std::vector<std::pair<std::size_t, VmValue> > keyed;
                for (std::size_t i = 0; i < items->items.size(); ++i) {
                    std::vector<VmValue> callArgs(1, items->items[i]);
                    keyArray->items.push_back(vm.callExternal(args[1], callArgs));
                    keyed.push_back(std::make_pair(i, items->items[i]));
                }
                std::stable_sort(keyed.begin(), keyed.end(),
                    [&](const std::pair<std::size_t, VmValue>& a,
                        const std::pair<std::size_t, VmValue>& b) {
                        return lessValue(vm, keyArray->items[a.first],
                                             keyArray->items[b.first]);
                    });
                VmValue out = VmValue::makeObj(vm.newArray());
                RootGuard guard(vm, out);
                ArrayObj* result = static_cast<ArrayObj*>(out.obj);
                for (std::size_t i = 0; i < keyed.size(); ++i)
                    result->items.push_back(keyed[i].second);
                return out;
            });
            vm.addNamespaceField(ns, "uniqueBy", 2, [](Vm& vm, VmValue* args,
                    int, const Span& span) -> VmValue {
                ArrayObj* items = argArray(vm, args, 0, "arr.uniqueBy", span);
                argCallback(vm, args, 1, "arr.uniqueBy", span);
                std::vector<std::string> seen;
                VmValue out = VmValue::makeObj(vm.newArray());
                RootGuard guard(vm, out);
                ArrayObj* result = static_cast<ArrayObj*>(out.obj);
                for (std::size_t i = 0; i < items->items.size(); ++i) {
                    std::vector<VmValue> callArgs(1, items->items[i]);
                    std::string key = vm.stringify(vm.callExternal(args[1], callArgs));
                    bool duplicate = false;
                    for (std::size_t j = 0; j < seen.size(); ++j) {
                        if (seen[j] == key) { duplicate = true; break; }
                    }
                    if (!duplicate) {
                        seen.push_back(key);
                        result->items.push_back(items->items[i]);
                    }
                }
                return out;
            });
            auto pickExtreme = [lessValue](Vm& vm, VmValue* args, int argc,
                    const Span& span, bool wantMax) -> VmValue {
                const char* fname = wantMax ? "arr.max" : "arr.min";
                if (argc < 1 || argc > 2)
                    vm.runtimeError(span, std::string(fname) +
                                              "(array [, fn]) has an invalid signature");
                ArrayObj* items = argArray(vm, args, 0, fname, span);
                if (argc == 2) argCallback(vm, args, 1, fname, span);
                if (items->items.empty()) return VmValue::makeNil();
                std::size_t best = 0;
                for (std::size_t i = 1; i < items->items.size(); ++i) {
                    VmValue a = items->items[i];
                    VmValue b = items->items[best];
                    if (argc == 2) {
                        std::vector<VmValue> ca(1, a), cb(1, b);
                        a = vm.callExternal(args[1], ca);
                        RootGuard aGuard(vm, a);
                        b = vm.callExternal(args[1], cb);
                        RootGuard bGuard(vm, b);
                    }
                    const bool lower = lessValue(vm, a, b);
                    if (wantMax ? lessValue(vm, b, a) : lower) best = i;
                }
                return items->items[best];
            };
            vm.addNamespaceField(ns, "min", -1, [pickExtreme](Vm& vm, VmValue* args,
                    int argc, const Span& span) -> VmValue {
                return pickExtreme(vm, args, argc, span, false);
            });
            vm.addNamespaceField(ns, "max", -1, [pickExtreme](Vm& vm, VmValue* args,
                    int argc, const Span& span) -> VmValue {
                return pickExtreme(vm, args, argc, span, true);
            });
            vm.popRoot();
        }

        // ws.roomClients / ws.disconnect
        {
            VmValue ns = getOrMake("ws");
            vm.pushRoot(&ns);
            vm.addNamespaceField(ns, "roomClients", 1, [](Vm& vm, VmValue* args,
                    int, const Span& span) -> VmValue {
                std::string room = argString(vm, args, 0, "ws.roomClients", span);
                std::vector<long long> ids = server::ws::room(room);
                VmValue out = VmValue::makeObj(vm.newArray());
                RootGuard guard(vm, out);
                ArrayObj* arr = static_cast<ArrayObj*>(out.obj);
                for (std::size_t i = 0; i < ids.size(); ++i)
                    arr->items.push_back(VmValue::makeInt(ids[i]));
                return out;
            });
            vm.addNamespaceField(ns, "disconnect", 1, [](Vm& vm, VmValue* args,
                    int, const Span& span) -> VmValue {
                if (args[0].type != VmValue::Type::Int)
                    vm.runtimeError(span, "ws.disconnect() handle must be an integer");
                return VmValue::makeBool(server::ws::disconnect(args[0].integer));
            });
            vm.popRoot();
        }

        // crypto.pbkdf2 / aesEncrypt / aesDecrypt
        {
            VmValue ns = getOrMake("crypto");
            vm.pushRoot(&ns);
            vm.addNamespaceField(ns, "pbkdf2", -1, [](Vm& vm, VmValue* args,
                    int argc, const Span& span) -> VmValue {
                if (argc < 2 || argc > 4)
                    vm.runtimeError(span,
                        "crypto.pbkdf2(password, salt [, iterations [, length]]) has an invalid signature");
                std::string password = argString(vm, args, 0, "crypto.pbkdf2", span);
                std::string salt = argString(vm, args, 1, "crypto.pbkdf2", span);
                long long iterations = 100000;
                long long length = 32;
                if (argc >= 3) {
                    if (args[2].type != VmValue::Type::Int)
                        vm.runtimeError(span,
                            "crypto.pbkdf2() iterations must be an integer");
                    iterations = args[2].integer;
                }
                if (argc == 4) {
                    if (args[3].type != VmValue::Type::Int)
                        vm.runtimeError(span,
                            "crypto.pbkdf2() length must be an integer");
                    length = args[3].integer;
                }
                std::string out;
                if (!cryptoextra::pbkdf2Hex(password, salt, iterations, length, out))
                    vm.runtimeError(span,
                        "crypto.pbkdf2() expects iterations in 1..1000000 and length in 1..1024");
                return VmValue::makeObj(vm.newString(out));
            });
            vm.addNamespaceField(ns, "aesEncrypt", 2, [](Vm& vm, VmValue* args,
                    int, const Span& span) -> VmValue {
                std::string plain = argString(vm, args, 0, "crypto.aesEncrypt", span);
                std::string key = argString(vm, args, 1, "crypto.aesEncrypt", span);
                std::string out;
                if (!cryptoextra::aesGcmEncrypt(plain, key, out))
                    vm.runtimeError(span,
                        "crypto.aesEncrypt() expects a hex key of 16, 24 or 32 bytes");
                return VmValue::makeObj(vm.newString(out));
            });
            vm.addNamespaceField(ns, "aesDecrypt", 2, [](Vm& vm, VmValue* args,
                    int, const Span& span) -> VmValue {
                std::string payload = argString(vm, args, 0, "crypto.aesDecrypt", span);
                std::string key = argString(vm, args, 1, "crypto.aesDecrypt", span);
                std::string out;
                if (!cryptoextra::aesGcmDecrypt(payload, key, out))
                    vm.runtimeError(span,
                        "crypto.aesDecrypt() could not decrypt the payload");
                return VmValue::makeObj(vm.newString(out));
            });
            vm.popRoot();
        }

        // tpl.render
        {
            VmValue ns = getOrMake("tpl");
            vm.pushRoot(&ns);
            vm.addNamespaceField(ns, "render", 2, [vmToPairs](Vm& vm, VmValue* args,
                    int, const Span& span) -> VmValue {
                std::string source = argString(vm, args, 0, "tpl.render", span);
                urlutils::Pairs pairs = vmToPairs(vm, args + 1, "tpl.render", span);
                tpltext::Values values;
                for (std::size_t i = 0; i < pairs.size(); ++i)
                    values.push_back(pairs[i]);
                return VmValue::makeObj(
                    vm.newString(tpltext::render(source, apimore::templateValues(values))));
            });
            vm.popRoot();
        }

        // upload.meta
        {
            VmValue ns = getOrMake("upload");
            vm.pushRoot(&ns);
            vm.addNamespaceField(ns, "meta", 1, [pairsToVm](Vm& vm, VmValue* args,
                    int, const Span& span) -> VmValue {
                std::string name = argString(vm, args, 0, "upload.meta", span);
                const std::vector<RequestData::FilePart>& files =
                    vm.requestData().files;
                for (std::size_t i = 0; i < files.size(); ++i) {
                    if (files[i].name != name) continue;
                    urlutils::Pairs pairs;
                    pairs.push_back(std::make_pair(
                        std::string("filename"), files[i].filename));
                    pairs.push_back(std::make_pair(
                        std::string("contentType"), files[i].contentType));
                    pairs.push_back(std::make_pair(
                        std::string("size"), std::to_string(files[i].data.size())));
                    return pairsToVm(vm, pairs);
                }
                return VmValue::makeNil();
            });
            vm.popRoot();
        }
    }

    // ---- Phase 44: remaining canonical `konu.eylem` APIs ------------------
    // Mirrors Interpreter::installDerivedApiNamespaces() exactly: same names,
    // arities, validation order and error strings.
    {
        auto intArg = [](Vm& vm, VmValue* args, int index, const char* fname,
                         const Span& span) -> long long {
            if (args[index].type != VmValue::Type::Int)
                vm.runtimeError(span, std::string(fname) + "() expects an integer");
            return args[index].integer;
        };
        // Build directly into rooted arrays: staging freshly allocated
        // VmValues in C++ vectors would leave them untracked by the GC when the
        // next allocation triggers a collection.
        auto makeStringArray = [](Vm& vm,
                const std::vector<std::string>& items) -> VmValue {
            VmValue out = VmValue::makeObj(vm.newArray());
            RootGuard outGuard(vm, out);
            ArrayObj* array = static_cast<ArrayObj*>(out.obj);
            for (std::size_t i = 0; i < items.size(); ++i)
                array->items.push_back(VmValue::makeObj(vm.newString(items[i])));
            return out;
        };
        auto dbParams = [](Vm& vm, VmValue* value, const Span& span,
                           const char* fname) -> std::vector<DbParam> {
            if (!value->isObjKind(VmObject::KArray)) {
                vm.runtimeError(span, std::string(fname) +
                                          "() expects an array of parameters");
            }
            ArrayObj* array = static_cast<ArrayObj*>(value->obj);
            std::vector<DbParam> out;
            for (std::size_t i = 0; i < array->items.size(); ++i)
                out.push_back(dbParamOf(vm, array->items[i], span, fname));
            return out;
        };
        auto dbHandle = [](Vm& vm, const VmValue& value, const Span& span,
                           const char* fname) -> DbConn* {
            if (value.type != VmValue::Type::Int)
                vm.runtimeError(span,
                                std::string(fname) + "() expects an integer handle");
            DbConn* conn = vm.dbConn(value.integer);
            if (!conn)
                vm.runtimeError(span, std::string(fname) + "() invalid handle");
            return conn;
        };
        auto dbRowsValue = [makeStringArray](Vm& vm,
                const DbResult& result) -> VmValue {
            VmValue out = VmValue::makeObj(vm.newArray());
            RootGuard outGuard(vm, out);
            ArrayObj* rows = static_cast<ArrayObj*>(out.obj);
            rows->items.push_back(makeStringArray(vm, result.header));
            for (std::size_t r = 0; r < result.rows.size(); ++r)
                rows->items.push_back(makeStringArray(vm, result.rows[r].values));
            return out;
        };

        // req.input / req.all / req.headers / req.cookies
        {
            VmValue ns = getOrMake("req");
            vm.pushRoot(&ns);
            vm.addNamespaceField(ns, "input", 1, [](Vm& vm, VmValue* args, int,
                    const Span& span) -> VmValue {
                const std::string key = argString(vm, args, 0, "req.input", span);
                const RequestData& req = vm.requestData();
                for (std::size_t i = 0; i < req.form.size(); ++i)
                    if (req.form[i].first == key)
                        return VmValue::makeObj(vm.newString(req.form[i].second));
                for (std::size_t i = 0; i < req.params.size(); ++i)
                    if (req.params[i].first == key)
                        return VmValue::makeObj(vm.newString(req.params[i].second));
                return VmValue::makeNil();
            });
            vm.addNamespaceField(ns, "all", 0, [pairsToVm](Vm& vm, VmValue*, int,
                    const Span&) -> VmValue {
                urlutils::Pairs out;
                const RequestData& req = vm.requestData();
                for (std::size_t i = 0; i < req.params.size(); ++i)
                    out.push_back(req.params[i]);
                for (std::size_t i = 0; i < req.form.size(); ++i) {
                    bool replaced = false;
                    for (std::size_t j = 0; j < out.size(); ++j) {
                        if (out[j].first == req.form[i].first) {
                            out[j].second = req.form[i].second;
                            replaced = true;
                            break;
                        }
                    }
                    if (!replaced) out.push_back(req.form[i]);
                }
                return pairsToVm(vm, out);
            });
            vm.addNamespaceField(ns, "headers", 0, [pairsToVm](Vm& vm, VmValue*, int,
                    const Span&) -> VmValue {
                urlutils::Pairs out;
                const std::vector<std::pair<std::string, std::string> >& headers =
                    vm.requestData().headers;
                for (std::size_t i = 0; i < headers.size(); ++i) out.push_back(headers[i]);
                return pairsToVm(vm, out);
            });
            vm.addNamespaceField(ns, "cookies", 0, [pairsToVm](Vm& vm, VmValue*, int,
                    const Span&) -> VmValue {
                urlutils::Pairs out;
                const std::map<std::string, std::string>& cookies =
                    vm.requestData().cookies;
                for (std::map<std::string, std::string>::const_iterator it = cookies.begin();
                     it != cookies.end(); ++it)
                    out.push_back(*it);
                return pairsToVm(vm, out);
            });
            vm.popRoot();
        }

        // res.render / res.noCache / res.clearCookie / res.securityHeaders
        {
            VmValue ns = getOrMake("res");
            vm.pushRoot(&ns);
            vm.addNamespaceField(ns, "render", 2, [vmToPairs](Vm& vm, VmValue* args,
                    int, const Span& span) -> VmValue {
                const std::string name = argString(vm, args, 0, "res.render", span);
                const urlutils::Pairs pairs = vmToPairs(vm, args + 1, "res.render", span);
                std::string source;
                if (!apimore::readSafeTemplate(vm.config().templates.dir, name, source))
                    return VmValue::makeBool(false);
                vm.out() << tpltext::render(source, apimore::templateValues(pairs));
                return VmValue::makeBool(true);
            });
            vm.addNamespaceField(ns, "noCache", 0, [](Vm& vm, VmValue*, int,
                    const Span&) -> VmValue {
                vm.setResponseHeader("Cache-Control", "no-store, no-cache, must-revalidate");
                vm.setResponseHeader("Pragma", "no-cache");
                vm.setResponseHeader("Expires", "0");
                return VmValue::makeBool(true);
            });
            vm.addNamespaceField(ns, "clearCookie", 1, [](Vm& vm, VmValue* args,
                    int, const Span& span) -> VmValue {
                const std::string name = argString(vm, args, 0, "res.clearCookie", span);
                if (!apiextra::isSafeSqlIdentifier(name))
                    vm.runtimeError(span, "res.clearCookie() expects a safe cookie name");
                vm.setResponseHeader("Set-Cookie",
                    name + "=; Path=/; Max-Age=0; HttpOnly; SameSite=Lax");
                return VmValue::makeBool(true);
            });
            vm.addNamespaceField(ns, "securityHeaders", 0, [](Vm& vm, VmValue*, int,
                    const Span&) -> VmValue {
                vm.setResponseHeader("X-Content-Type-Options", "nosniff");
                vm.setResponseHeader("X-Frame-Options", "DENY");
                vm.setResponseHeader("Referrer-Policy", "no-referrer");
                vm.setResponseHeader("Content-Security-Policy", "default-src 'self'");
                return VmValue::makeBool(true);
            });
            vm.popRoot();
        }

        // app.health / app.metrics / app.setting / app.debug
        {
            VmValue ns = getOrMake("app");
            vm.pushRoot(&ns);
            vm.addNamespaceField(ns, "health", 0, [pairsToVm](Vm& vm, VmValue*, int,
                    const Span&) -> VmValue {
                urlutils::Pairs out;
                out.push_back(std::make_pair(std::string("status"), std::string("ok")));
                out.push_back(std::make_pair(std::string("version"),
                                             std::string(APEX3_VERSION)));
                out.push_back(std::make_pair(std::string("platform"), platform::name()));
                return pairsToVm(vm, out);
            });
            vm.addNamespaceField(ns, "metrics", 0, [pairsToVm](Vm& vm, VmValue*, int,
                    const Span&) -> VmValue {
                return pairsToVm(vm, apimore::metricsSnapshot());
            });
            vm.addNamespaceField(ns, "setting", 1, [](Vm& vm, VmValue* args, int,
                    const Span& span) -> VmValue {
                const std::string key = argString(vm, args, 0, "app.setting", span);
                const Config& config = vm.config();
                std::string value;
                bool found = true;
                if (key == "server.host") value = config.server.host;
                else if (key == "server.port") value = std::to_string(config.server.port);
                else if (key == "server.root") value = config.server.root;
                else if (key == "server.identity") value = config.server.identity ? "true" : "false";
                else if (key == "server.live") value = config.server.live ? "true" : "false";
                else if (key == "session.enabled") value = config.session.enabled ? "true" : "false";
                else if (key == "session.cookieName") value = config.session.cookieName;
                else if (key == "session.maxAge") value = std::to_string(config.session.maxAge);
                else if (key == "i18n.locale") value = config.i18n.locale;
                else if (key == "i18n.fallback") value = config.i18n.fallback;
                else if (key == "mail.from") value = config.mail.from;
                else if (key == "templates.dir") value = config.templates.dir;
                else if (key == "upload.dir") value = config.security.uploadDir;
                else found = false;
                if (!found) return VmValue::makeNil();
                return VmValue::makeObj(vm.newString(value));
            });
            vm.addNamespaceField(ns, "debug", 0, [](Vm& vm, VmValue*, int,
                    const Span&) -> VmValue {
                const Config& config = vm.config();
                return VmValue::makeBool(config.server.live || config.errors.detail == "always");
            });
            vm.popRoot();
        }

        // check.validate / html.sanitize
        {
            VmValue ns = getOrMake("check");
            vm.pushRoot(&ns);
            vm.addNamespaceField(ns, "validate", 2, [vmToPairs, pairsToVm](
                    Vm& vm, VmValue* args, int, const Span& span) -> VmValue {
                const urlutils::Pairs rules = vmToPairs(vm, args, "check.validate", span);
                const urlutils::Pairs values = vmToPairs(vm, args + 1, "check.validate", span);
                urlutils::Pairs errors;
                apimore::validateFields(rules, values, errors);
                return pairsToVm(vm, errors);
            });
            vm.popRoot();
        }
        {
            VmValue ns = getOrMake("html");
            vm.pushRoot(&ns);
            vm.addNamespaceField(ns, "sanitize", 1, [](Vm& vm, VmValue* args,
                    int, const Span& span) -> VmValue {
                const std::string text = argString(vm, args, 0, "html.sanitize", span);
                return VmValue::makeObj(vm.newString(apimore::htmlSanitize(text)));
            });
            vm.popRoot();
        }

        // db.paginate / db.execMany
        {
            VmValue ns = getOrMake("db");
            vm.pushRoot(&ns);
            vm.addNamespaceField(ns, "paginate", 4, [dbHandle, intArg, pairsToVm,
                    dbRowsValue](Vm& vm, VmValue* args, int,
                    const Span& span) -> VmValue {
                DbConn* conn = dbHandle(vm, args[0], span, "db.paginate");
                const std::string sql = argString(vm, args, 1, "db.paginate", span);
                const long long page = intArg(vm, args, 2, "db.paginate", span);
                const long long perPage = intArg(vm, args, 3, "db.paginate", span);
                apimore::PageResult result;
                if (!apimore::paginate(conn, sql, page, perPage, result))
                    vm.runtimeError(span, "db.paginate() failed: " + result.error);
                urlutils::Pairs meta;
                meta.push_back(std::make_pair(std::string("total"), std::to_string(result.total)));
                meta.push_back(std::make_pair(std::string("page"), std::to_string(result.page)));
                meta.push_back(std::make_pair(std::string("perPage"), std::to_string(result.perPage)));
                meta.push_back(std::make_pair(std::string("pages"), std::to_string(result.pages)));
                VmValue out = VmValue::makeObj(vm.newArray());
                RootGuard outGuard(vm, out);
                ArrayObj* array = static_cast<ArrayObj*>(out.obj);
                VmValue metaValue = pairsToVm(vm, meta);
                RootGuard metaGuard(vm, metaValue);
                array->items.push_back(metaValue);
                array->items.push_back(dbRowsValue(vm, result.rows));
                return out;
            });
            vm.addNamespaceField(ns, "execMany", 3, [dbHandle, dbParams](
                    Vm& vm, VmValue* args, int, const Span& span) -> VmValue {
                DbConn* conn = dbHandle(vm, args[0], span, "db.execMany");
                const std::string sql = argString(vm, args, 1, "db.execMany", span);
                ArrayObj* batches = argArray(vm, args, 2, "db.execMany", span);
                std::vector<std::vector<DbParam> > all;
                for (std::size_t i = 0; i < batches->items.size(); ++i)
                    all.push_back(dbParams(vm, &batches->items[i], span, "db.execMany"));
                std::string error;
                long long changed = 0;
                if (!apimore::execMany(conn, sql, all, error, changed))
                    vm.runtimeError(span, "db.execMany() failed: " + error);
                return VmValue::makeInt(changed);
            });
            vm.popRoot();
        }

        // log.with
        {
            VmValue ns = getOrMake("log");
            vm.pushRoot(&ns);
            vm.addNamespaceField(ns, "with", 2, [vmToPairs](Vm& vm, VmValue* args,
                    int, const Span& span) -> VmValue {
                const urlutils::Pairs context = vmToPairs(vm, args, "log.with", span);
                const std::string message = argString(vm, args, 1, "log.with", span);
                vm.out() << apimore::logLine(context, message) << '\n';
                return VmValue::makeBool(true);
            });
            vm.popRoot();
        }

        // arr.pluck / arr.indexBy
        {
            VmValue ns = getOrMake("arr");
            vm.pushRoot(&ns);
            vm.addNamespaceField(ns, "pluck", 2, [](Vm& vm, VmValue* args,
                    int, const Span& span) -> VmValue {
                ArrayObj* rows = argArray(vm, args, 0, "arr.pluck", span);
                const std::string key = argString(vm, args, 1, "arr.pluck", span);
                VmValue out = VmValue::makeObj(vm.newArray());
                RootGuard outGuard(vm, out);
                ArrayObj* array = static_cast<ArrayObj*>(out.obj);
                for (std::size_t i = 0; i < rows->items.size(); ++i) {
                    array->items.push_back(VmValue::makeNil());
                    if (!rows->items[i].isObjKind(VmObject::KArray)) continue;
                    ArrayObj* row = static_cast<ArrayObj*>(rows->items[i].obj);
                    for (std::size_t j = 0; j < row->items.size(); ++j) {
                        if (!row->items[j].isObjKind(VmObject::KArray)) continue;
                        ArrayObj* pair = static_cast<ArrayObj*>(row->items[j].obj);
                        if (pair->items.size() < 2 ||
                            !pair->items[0].isObjKind(VmObject::KString)) continue;
                        if (static_cast<StringObj*>(pair->items[0].obj)->value == key) {
                            array->items.back() = pair->items[1];
                            break;
                        }
                    }
                }
                return out;
            });
            vm.addNamespaceField(ns, "indexBy", 2, [](Vm& vm, VmValue* args,
                    int, const Span& span) -> VmValue {
                ArrayObj* rows = argArray(vm, args, 0, "arr.indexBy", span);
                const std::string key = argString(vm, args, 1, "arr.indexBy", span);
                VmValue out = VmValue::makeObj(vm.newArray());
                RootGuard outGuard(vm, out);
                ArrayObj* array = static_cast<ArrayObj*>(out.obj);
                for (std::size_t i = 0; i < rows->items.size(); ++i) {
                    if (!rows->items[i].isObjKind(VmObject::KArray)) continue;
                    ArrayObj* row = static_cast<ArrayObj*>(rows->items[i].obj);
                    for (std::size_t j = 0; j < row->items.size(); ++j) {
                        if (!row->items[j].isObjKind(VmObject::KArray)) continue;
                        ArrayObj* pair = static_cast<ArrayObj*>(row->items[j].obj);
                        if (pair->items.size() < 2 ||
                            !pair->items[0].isObjKind(VmObject::KString)) continue;
                        if (static_cast<StringObj*>(pair->items[0].obj)->value != key) continue;
                        VmValue entry = VmValue::makeObj(vm.newArray());
                        RootGuard entryGuard(vm, entry);
                        ArrayObj* entryArray = static_cast<ArrayObj*>(entry.obj);
                        entryArray->items.push_back(VmValue::makeObj(
                            vm.newString(vm.stringify(pair->items[1]))));
                        entryArray->items.push_back(rows->items[i]);
                        array->items.push_back(entry);
                        break;
                    }
                }
                return out;
            });
            vm.popRoot();
        }

        // json.path
        {
            VmValue ns = getOrMake("json");
            vm.pushRoot(&ns);
            vm.addNamespaceField(ns, "path", 2, [](Vm& vm, VmValue* args, int,
                    const Span& span) -> VmValue {
                const std::string text = argString(vm, args, 0, "json.path", span);
                const std::string path = argString(vm, args, 1, "json.path", span);
                std::string out;
                if (!apimore::jsonPath(text, path, out)) return VmValue::makeNil();
                return VmValue::makeObj(vm.newString(out));
            });
            vm.popRoot();
        }

        // i18n.plural / i18n.formatDate
        {
            VmValue ns = getOrMake("i18n");
            vm.pushRoot(&ns);
            vm.addNamespaceField(ns, "plural", 2, [intArg](Vm& vm, VmValue* args, int,
                    const Span& span) -> VmValue {
                const std::string key = argString(vm, args, 0, "i18n.plural", span);
                const long long count = intArg(vm, args, 1, "i18n.plural", span);
                const I18nSettings& settings = vm.config().i18n;
                i18nutil::Values variables;
                variables.push_back(std::make_pair(std::string("count"), std::to_string(count)));
                const std::string plural = apimore::pluralKey(key, count);
                std::string text = apimore::translate(
                    settings.dir, settings.locale, settings.fallback, plural, variables);
                if (text == plural && plural != key)
                    text = apimore::translate(settings.dir, settings.locale,
                                              settings.fallback, key, variables);
                return VmValue::makeObj(vm.newString(text));
            });
            vm.addNamespaceField(ns, "formatDate", -1, [intArg](Vm& vm, VmValue* args,
                    int argc, const Span& span) -> VmValue {
                if (argc < 1 || argc > 2) {
                    vm.runtimeError(span,
                        "i18n.formatDate(epoch [, format]) has an invalid signature");
                    return VmValue::makeNil();
                }
                const long long epoch = intArg(vm, args, 0, "i18n.formatDate", span);
                std::string format = "%Y-%m-%d";
                if (argc == 2) format = argString(vm, args, 1, "i18n.formatDate", span);
                std::string out;
                if (!apimore::formatDate(epoch, format, out)) {
                    vm.runtimeError(span, "i18n.formatDate() could not format the date");
                    return VmValue::makeNil();
                }
                return VmValue::makeObj(vm.newString(out));
            });
            vm.popRoot();
        }

        // crypto.jwtSign / crypto.jwtVerify / crypto.randomInt
        {
            VmValue ns = getOrMake("crypto");
            vm.pushRoot(&ns);
            vm.addNamespaceField(ns, "jwtSign", 2, [](Vm& vm, VmValue* args, int,
                    const Span& span) -> VmValue {
                const std::string payload = argString(vm, args, 0, "crypto.jwtSign", span);
                const std::string key = argString(vm, args, 1, "crypto.jwtSign", span);
                std::string token;
                apimore::jwtSign(payload, key, token);
                return VmValue::makeObj(vm.newString(token));
            });
            vm.addNamespaceField(ns, "jwtVerify", 2, [](Vm& vm, VmValue* args, int,
                    const Span& span) -> VmValue {
                const std::string token = argString(vm, args, 0, "crypto.jwtVerify", span);
                const std::string key = argString(vm, args, 1, "crypto.jwtVerify", span);
                std::string payload;
                return VmValue::makeBool(apimore::jwtVerify(token, key, payload));
            });
            vm.addNamespaceField(ns, "randomInt", 1, [intArg](Vm& vm, VmValue* args, int,
                    const Span& span) -> VmValue {
                const long long max = intArg(vm, args, 0, "crypto.randomInt", span);
                if (max <= 0)
                    vm.runtimeError(span, "crypto.randomInt() expects a positive maximum");
                return VmValue::makeInt(apimore::randomInt(max));
            });
            vm.popRoot();
        }

        // mail.queue / mail.template / mail.attach
        {
            VmValue ns = getOrMake("mail");
            vm.pushRoot(&ns);
            vm.addNamespaceField(ns, "queue", 1, [vmToPairs](Vm& vm, VmValue* args,
                    int, const Span& span) -> VmValue {
                const urlutils::Pairs options = vmToPairs(vm, args, "mail.queue", span);
                return VmValue::makeBool(apimore::enqueueMail(options));
            });
            vm.addNamespaceField(ns, "template", 2, [vmToPairs](Vm& vm, VmValue* args,
                    int, const Span& span) -> VmValue {
                const std::string name = argString(vm, args, 0, "mail.template", span);
                const urlutils::Pairs options = vmToPairs(vm, args + 1, "mail.template", span);
                std::string source;
                if (!apimore::readSafeTemplate(vm.config().templates.dir, name, source))
                    return VmValue::makeBool(false);
                const std::string body = tpltext::render(
                    source, apimore::templateValues(options));
                mail::Message message;
                for (std::size_t i = 0; i < options.size(); ++i) {
                    if (options[i].first == "to") message.to = options[i].second;
                    else if (options[i].first == "from") message.from = options[i].second;
                    else if (options[i].first == "subject") message.subject = options[i].second;
                }
                message.body = body;
                return VmValue::makeBool(mail::sendMessage(vm.config().mail, message).ok);
            });
            vm.addNamespaceField(ns, "attach", 1, [vmToPairs](Vm& vm, VmValue* args,
                    int, const Span& span) -> VmValue {
                const urlutils::Pairs options = vmToPairs(vm, args, "mail.attach", span);
                mail::Message message;
                std::string filename;
                std::string attachment;
                for (std::size_t i = 0; i < options.size(); ++i) {
                    const std::string& key = options[i].first;
                    if (key == "to") message.to = options[i].second;
                    else if (key == "from") message.from = options[i].second;
                    else if (key == "subject") message.subject = options[i].second;
                    else if (key == "body") message.body = options[i].second;
                    else if (key == "filename") filename = options[i].second;
                    else if (key == "data") attachment = options[i].second;
                }
                message.body = apimore::buildMimeBody(message.body, filename, attachment);
                return VmValue::makeBool(mail::sendMessage(vm.config().mail, message).ok);
            });
            vm.popRoot();
        }

        // net.retry
        {
            VmValue ns = getOrMake("net");
            vm.pushRoot(&ns);
            vm.addNamespaceField(ns, "retry", -1, [intArg](Vm& vm,
                    VmValue* args, int argc, const Span& span) -> VmValue {
                if (argc < 2 || argc > 6) {
                    vm.runtimeError(span,
                        "net.retry(method, url [, body [, headers [, attempts [, backoffMs]]]]) has an invalid signature");
                    return VmValue::makeNil();
                }
                const std::string method = argString(vm, args, 0, "net.retry", span);
                const std::string url = argString(vm, args, 1, "net.retry", span);
                std::string body;
                std::string headers;
                long long attempts = 3;
                long long backoff = 0;
                if (argc > 2) body = argString(vm, args, 2, "net.retry", span);
                if (argc > 3) headers = argString(vm, args, 3, "net.retry", span);
                if (argc > 4) attempts = intArg(vm, args, 4, "net.retry", span);
                if (argc > 5) backoff = intArg(vm, args, 5, "net.retry", span);
                const HttpResponse response = apimore::requestWithRetry(
                    method, url, body, headers, static_cast<int>(attempts),
                    static_cast<int>(backoff));
                if (!response.ok) {
                    vm.runtimeError(span, std::string("net.retry() request failed: ") +
                                              response.error);
                    return VmValue::makeNil();
                }
                VmValue out = VmValue::makeObj(vm.newArray());
                RootGuard outGuard(vm, out);
                ArrayObj* array = static_cast<ArrayObj*>(out.obj);
                array->items.push_back(VmValue::makeInt(response.status));
                array->items.push_back(VmValue::makeObj(vm.newString(response.body)));
                return out;
            });
            vm.popRoot();
        }

        // fs.atomicWrite / fs.temp / fs.size / fs.ensureDir
        {
            VmValue ns = getOrMake("fs");
            vm.pushRoot(&ns);
            vm.addNamespaceField(ns, "atomicWrite", 2, [](Vm& vm, VmValue* args,
                    int, const Span& span) -> VmValue {
                const std::string path = argString(vm, args, 0, "fs.atomicWrite", span);
                const std::string data = argString(vm, args, 1, "fs.atomicWrite", span);
                return VmValue::makeBool(apimore::atomicWrite(path, data));
            });
            vm.addNamespaceField(ns, "temp", -1, [](Vm& vm, VmValue* args,
                    int argc, const Span& span) -> VmValue {
                if (argc > 1) {
                    vm.runtimeError(span, "fs.temp([prefix]) has an invalid signature");
                    return VmValue::makeNil();
                }
                std::string prefix = "apex3-tmp";
                if (argc == 1) prefix = argString(vm, args, 0, "fs.temp", span);
                return VmValue::makeObj(vm.newString(apimore::tempPath(prefix)));
            });
            vm.addNamespaceField(ns, "size", 1, [](Vm& vm, VmValue* args, int,
                    const Span& span) -> VmValue {
                const fs::Stat info = fs::stat(argString(vm, args, 0, "fs.size", span));
                return VmValue::makeInt(info.exists ? info.size : -1);
            });
            vm.addNamespaceField(ns, "ensureDir", 1, [](Vm& vm, VmValue* args, int,
                    const Span& span) -> VmValue {
                return VmValue::makeBool(fs::createDirectories(
                    argString(vm, args, 0, "fs.ensureDir", span)));
            });
            vm.popRoot();
        }

        // cron.list / cron.status
        {
            VmValue ns = getOrMake("cron");
            vm.pushRoot(&ns);
            vm.addNamespaceField(ns, "list", 0, [pairsToVm](Vm& vm,
                    VmValue*, int, const Span&) -> VmValue {
                const std::vector<std::pair<int, int> > timers = vm.timerSnapshot();
                VmValue out = VmValue::makeObj(vm.newArray());
                RootGuard outGuard(vm, out);
                ArrayObj* array = static_cast<ArrayObj*>(out.obj);
                for (std::size_t i = 0; i < timers.size(); ++i) {
                    urlutils::Pairs entry;
                    entry.push_back(std::make_pair(std::string("id"),
                                                   std::to_string(timers[i].first)));
                    entry.push_back(std::make_pair(std::string("period"),
                                                   std::to_string(timers[i].second)));
                    array->items.push_back(pairsToVm(vm, entry));
                }
                return out;
            });
            vm.addNamespaceField(ns, "status", 1, [intArg](Vm& vm, VmValue* args, int,
                    const Span& span) -> VmValue {
                const long long id = intArg(vm, args, 0, "cron.status", span);
                const std::vector<std::pair<int, int> > timers = vm.timerSnapshot();
                for (std::size_t i = 0; i < timers.size(); ++i)
                    if (timers[i].first == id) return VmValue::makeBool(true);
                return VmValue::makeBool(false);
            });
            vm.popRoot();
        }

        // sessions.count / sessions.keys
        {
            VmValue ns = getOrMake("sessions");
            vm.pushRoot(&ns);
            vm.addNamespaceField(ns, "count", 0, [](Vm&, VmValue*, int,
                    const Span&) -> VmValue {
                return VmValue::makeInt(
                    static_cast<long long>(sessionstore::scriptStore().size()));
            });
            vm.addNamespaceField(ns, "keys", 0, [makeStringArray](Vm& vm, VmValue*,
                    int, const Span&) -> VmValue {
                return makeStringArray(vm, sessionstore::scriptStore().keys());
            });
            vm.popRoot();
        }

        // tpl.exists / tpl.setGlobal
        {
            VmValue ns = getOrMake("tpl");
            vm.pushRoot(&ns);
            vm.addNamespaceField(ns, "exists", 1, [](Vm& vm, VmValue* args, int,
                    const Span& span) -> VmValue {
                const std::string name = argString(vm, args, 0, "tpl.exists", span);
                return VmValue::makeBool(apimore::templateExists(
                    vm.config().templates.dir, name));
            });
            vm.addNamespaceField(ns, "setGlobal", 2, [](Vm& vm, VmValue* args, int,
                    const Span& span) -> VmValue {
                const std::string key = argString(vm, args, 0, "tpl.setGlobal", span);
                const std::string value = argString(vm, args, 1, "tpl.setGlobal", span);
                apimore::setTemplateGlobal(key, value);
                return VmValue::makeBool(true);
            });
            vm.popRoot();
        }

        // upload.validate / text.mask / text.normalize
        {
            VmValue ns = getOrMake("upload");
            vm.pushRoot(&ns);
            vm.addNamespaceField(ns, "validate", 3, [intArg](Vm& vm, VmValue* args, int,
                    const Span& span) -> VmValue {
                const std::string name = argString(vm, args, 0, "upload.validate", span);
                const long long maxBytes = intArg(vm, args, 1, "upload.validate", span);
                const std::string extensions =
                    argString(vm, args, 2, "upload.validate", span);
                const std::vector<RequestData::FilePart>& files = vm.requestData().files;
                for (std::size_t i = 0; i < files.size(); ++i) {
                    if (files[i].name != name) continue;
                    return VmValue::makeBool(apimore::validateUpload(
                        files[i].filename, files[i].data.size(), maxBytes, extensions));
                }
                return VmValue::makeBool(false);
            });
            vm.popRoot();
        }
        {
            VmValue ns = getOrMake("text");
            vm.pushRoot(&ns);
            vm.addNamespaceField(ns, "mask", 2, [intArg](Vm& vm, VmValue* args, int,
                    const Span& span) -> VmValue {
                const std::string value = argString(vm, args, 0, "text.mask", span);
                const long long visible = intArg(vm, args, 1, "text.mask", span);
                return VmValue::makeObj(vm.newString(apimore::textMask(value, visible)));
            });
            vm.addNamespaceField(ns, "normalize", 1, [](Vm& vm, VmValue* args, int,
                    const Span& span) -> VmValue {
                const std::string value = argString(vm, args, 0, "text.normalize", span);
                return VmValue::makeObj(vm.newString(apimore::textNormalize(value)));
            });
            vm.popRoot();
        }
    }
}

void registerCanonicalAliases(Vm& vm) {
    // Derived from ApiNames.cpp so adding a legacy mapping installs the alias
    // in both engines without touching a second hard-coded namespace list.
    const std::vector<std::string> namespaces =
        apinames::allLegacyNamespaces();
    for (std::size_t i = 0; i < namespaces.size(); ++i) {
        const std::string legacyNamespace = namespaces[i];
        const VmValue* source = vm.findGlobal(legacyNamespace);
        if (!source) continue;

        std::vector<apinames::Alias> aliases =
            apinames::aliasesForNamespace(legacyNamespace);
        for (std::size_t j = 0; j < aliases.size(); ++j) {
            const apinames::Alias& alias = aliases[j];
            VmValue* target = vm.findGlobal(alias.canonicalNamespace);
            if (!target) {
                VmValue created = vm.makeNamespace(alias.canonicalNamespace);
                vm.defineGlobal(alias.canonicalNamespace, created);
                target = vm.findGlobal(alias.canonicalNamespace);
            }
            vm.aliasNamespaceField(*source, alias.legacyField, *target,
                                   alias.canonicalField);
        }
    }
}

// ---------------------------------------------------------------------------
// route — script-defined handlers collected from routes.apex3.
// ---------------------------------------------------------------------------
void registerRouteNamespace(Vm& vm) {
    VmValue ns = vm.makeNamespace("route");
    vm.pushRoot(&ns);

    auto registerRoute = [](Vm& vm, VmValue* args, int, const Span& span,
                            const std::string& method) -> VmValue {
        if (!args[0].isObjKind(VmObject::KString) ||
            (!args[1].isObjKind(VmObject::KClosure) &&
             !args[1].isObjKind(VmObject::KNative) &&
             !args[1].isObjKind(VmObject::KBound))) {
            vm.runtimeError(span, "E310",
                            "route." + method + "() expects a path and a function");
        }
        ScriptRouteRegistry* registry = vm.mutableRequestData().routeRegistry;
        if (!registry)
            vm.runtimeError(span, "E310", "route.*() is only available in routes.apex3");
        ScriptRoute route;
        std::string normalized = method;
        for (std::size_t j = 0; j < normalized.size(); ++j)
            normalized[j] = static_cast<char>(
                std::toupper(static_cast<unsigned char>(normalized[j])));
        route.method = method == "any" ? "*" : normalized;
        route.pattern = static_cast<StringObj*>(args[0].obj)->value;
        route.vmGlobal = "__apex3_script_route_" +
                         std::to_string(registry->routes.size());
        vm.defineGlobal(route.vmGlobal, args[1]);
        registry->routes.push_back(route);
        return VmValue::makeNil();
    };

    const char* methods[] = {"get", "post", "put", "delete", "patch", "any"};
    for (std::size_t i = 0; i < sizeof(methods) / sizeof(methods[0]); ++i) {
        std::string method = methods[i];
        vm.addNamespaceField(ns, method, 2,
            [registerRoute, method](Vm& vm, VmValue* args, int argc,
                                    const Span& span) -> VmValue {
            return registerRoute(vm, args, argc, span, method);
        });
    }

    vm.addNamespaceField(ns, "param", 1, [](Vm& vm, VmValue* args, int,
                                            const Span& span) -> VmValue {
        std::string name = argString(vm, args, 0, "route.param", span);
        const std::vector<std::pair<std::string, std::string> >& params =
            vm.requestData().params;
        for (std::size_t i = 0; i < params.size(); ++i) {
            if (params[i].first == name)
                return VmValue::makeObj(vm.newString(params[i].second));
        }
        return VmValue::makeNil();
    });

    vm.addNamespaceField(ns, "fallback", 1, [](Vm& vm, VmValue* args, int,
                                               const Span& span) -> VmValue {
        if (!args[0].isObjKind(VmObject::KClosure) &&
            !args[0].isObjKind(VmObject::KNative) &&
            !args[0].isObjKind(VmObject::KBound)) {
            vm.runtimeError(span, "E310", "route.fallback() expects a function");
        }
        ScriptRouteRegistry* registry = vm.mutableRequestData().routeRegistry;
        if (!registry)
            vm.runtimeError(span, "E310", "route.*() is only available in routes.apex3");
        registry->hasFallback = true;
        registry->fallbackVmGlobal = "__apex3_script_fallback";
        vm.defineGlobal(registry->fallbackVmGlobal, args[0]);
        return VmValue::makeNil();
    });

    vm.defineGlobal("route", ns);
    vm.popRoot();
}

// ---------------------------------------------------------------------------
// csv — RFC 4180 style rows, same contract in both engines.
// ---------------------------------------------------------------------------
void registerCsvNamespace(Vm& vm) {
    VmValue ns = vm.makeNamespace("csv");
    vm.pushRoot(&ns);

    vm.addNamespaceField(ns, "parse", 1, [](Vm& vm, VmValue* args, int,
                                            const Span& span) -> VmValue {
        std::string text = argString(vm, args, 0, "csv.parse", span);
        std::vector<std::vector<std::string> > rows = csv::parse(text);
        VmValue root = VmValue::makeObj(vm.newArray());
        RootGuard rootGuard(vm, root);
        ArrayObj* outer = static_cast<ArrayObj*>(root.obj);
        for (std::size_t r = 0; r < rows.size(); ++r) {
            VmValue rowValue = VmValue::makeObj(vm.newArray());
            ArrayObj* row = static_cast<ArrayObj*>(rowValue.obj);
            for (std::size_t c = 0; c < rows[r].size(); ++c)
                row->items.push_back(VmValue::makeObj(vm.newString(rows[r][c])));
            outer->items.push_back(rowValue);
        }
        return root;
    });

    vm.addNamespaceField(ns, "stringify", 1, [](Vm& vm, VmValue* args, int,
                                                const Span& span) -> VmValue {
        if (!args[0].isObjKind(VmObject::KArray))
            vm.runtimeError(span, "E309", "csv.stringify() expects an array of rows");
        ArrayObj* input = static_cast<ArrayObj*>(args[0].obj);
        std::vector<std::vector<std::string> > rows;
        for (std::size_t r = 0; r < input->items.size(); ++r) {
            if (!input->items[r].isObjKind(VmObject::KArray))
                vm.runtimeError(span, "E309", "csv.stringify() expects an array of rows");
            ArrayObj* row = static_cast<ArrayObj*>(input->items[r].obj);
            std::vector<std::string> cells;
            for (std::size_t c = 0; c < row->items.size(); ++c) {
                cells.push_back(row->items[c].isObjKind(VmObject::KString)
                                    ? static_cast<StringObj*>(row->items[c].obj)->value
                                    : vm.stringify(row->items[c]));
            }
            rows.push_back(cells);
        }
        return VmValue::makeObj(vm.newString(csv::stringify(rows)));
    });
    vm.addNamespaceField(ns, "objects", 1, [](Vm& vm, VmValue* args, int,
                                              const Span& span) -> VmValue {
        std::string text = argString(vm, args, 0, "csv.objects", span);
        std::vector<std::vector<std::string> > rows = csv::parse(text);
        VmValue root = VmValue::makeObj(vm.newArray());
        RootGuard rootGuard(vm, root);
        ArrayObj* out = static_cast<ArrayObj*>(root.obj);
        if (rows.empty()) return root;
        const std::vector<std::string>& header = rows[0];
        for (std::size_t r = 1; r < rows.size(); ++r) {
            VmValue objectValue = VmValue::makeObj(vm.newArray());
            RootGuard objectGuard(vm, objectValue);
            ArrayObj* object = static_cast<ArrayObj*>(objectValue.obj);
            for (std::size_t c = 0; c < header.size(); ++c) {
                VmValue pairValue = VmValue::makeObj(vm.newArray());
                RootGuard pairGuard(vm, pairValue);
                ArrayObj* pair = static_cast<ArrayObj*>(pairValue.obj);
                pair->items.push_back(VmValue::makeObj(vm.newString(header[c])));
                pair->items.push_back(VmValue::makeObj(
                    vm.newString(c < rows[r].size() ? rows[r][c] : "")));
                object->items.push_back(pairValue);
            }
            out->items.push_back(objectValue);
        }
        return root;
    });
    vm.addNamespaceField(ns, "fromObjects", 1, [](Vm& vm, VmValue* args, int,
                                                  const Span& span) -> VmValue {
        if (!args[0].isObjKind(VmObject::KArray)) {
            vm.runtimeError(span, "E309", "csv.fromObjects() expects an array of objects");
            return VmValue::makeNil();
        }
        ArrayObj* objects = static_cast<ArrayObj*>(args[0].obj);
        std::vector<std::vector<std::string> > rows;
        std::vector<std::string> header;
        for (std::size_t i = 0; i < objects->items.size(); ++i) {
            if (!objects->items[i].isObjKind(VmObject::KArray)) {
                vm.runtimeError(span, "E309", "csv.fromObjects() expects an array of objects");
                return VmValue::makeNil();
            }
            ArrayObj* pairs = static_cast<ArrayObj*>(objects->items[i].obj);
            if (header.empty()) {
                for (std::size_t j = 0; j < pairs->items.size(); ++j) {
                    if (!pairs->items[j].isObjKind(VmObject::KArray)) {
                        vm.runtimeError(span, "E309", "csv.fromObjects() expects objects");
                        return VmValue::makeNil();
                    }
                    ArrayObj* pair = static_cast<ArrayObj*>(pairs->items[j].obj);
                    if (pair->items.empty() ||
                        !pair->items[0].isObjKind(VmObject::KString)) {
                        vm.runtimeError(span, "E309", "csv.fromObjects() expects objects");
                        return VmValue::makeNil();
                    }
                    header.push_back(
                        static_cast<StringObj*>(pair->items[0].obj)->value);
                }
                rows.push_back(header);
            }
            std::vector<std::string> row(header.size(), "");
            for (std::size_t j = 0; j < pairs->items.size(); ++j) {
                ArrayObj* pair = static_cast<ArrayObj*>(pairs->items[j].obj);
                std::string key = static_cast<StringObj*>(pair->items[0].obj)->value;
                for (std::size_t h = 0; h < header.size(); ++h) {
                    if (header[h] == key) {
                        row[h] = pair->items[1].isObjKind(VmObject::KString)
                                     ? static_cast<StringObj*>(pair->items[1].obj)->value
                                     : vm.stringify(pair->items[1]);
                        break;
                    }
                }
            }
            rows.push_back(row);
        }
        return VmValue::makeObj(vm.newString(csv::stringify(rows)));
    });

    vm.defineGlobal("csv", ns);
    vm.popRoot();
}

// ---------------------------------------------------------------------------
// upload — safe access to multipart file parts from the current request.
// ---------------------------------------------------------------------------
void registerUploadNamespace(Vm& vm) {
    VmValue ns = vm.makeNamespace("upload");
    vm.pushRoot(&ns);
    auto findPart = [](Vm& vm, VmValue* args, const Span& span)
        -> const RequestData::FilePart* {
        if (!vm.hasRequest()) {
            vm.runtimeError(span, "E420", "upload.*() is only available in server mode");
        }
        std::string name = argString(vm, args, 0, "upload", span);
        const std::vector<RequestData::FilePart>& files = vm.requestData().files;
        for (std::size_t i = 0; i < files.size(); ++i) {
            if (files[i].name == name) return &files[i];
        }
        return NULL;
    };
    vm.addNamespaceField(ns, "has", 1, [findPart](Vm& vm, VmValue* args, int,
                                                    const Span& span) {
        return VmValue::makeBool(findPart(vm, args, span) != NULL);
    });
    vm.addNamespaceField(ns, "info", 1, [findPart](Vm& vm, VmValue* args, int,
                                                     const Span& span) {
        const RequestData::FilePart* part = findPart(vm, args, span);
        if (!part) return VmValue::makeNil();
        ArrayObj* out = vm.newArray();
        out->items.push_back(VmValue::makeObj(vm.newString(part->filename)));
        out->items.push_back(VmValue::makeObj(vm.newString(part->contentType)));
        out->items.push_back(VmValue::makeInt(static_cast<long long>(part->data.size())));
        return VmValue::makeObj(out);
    });
    vm.addNamespaceField(ns, "save", 2, [findPart](Vm& vm, VmValue* args, int,
                                                     const Span& span) {
        const RequestData::FilePart* part = findPart(vm, args, span);
        if (!part) return VmValue::makeBool(false);
        std::string dir = argString(vm, args, 1, "upload.save", span);
        std::string path, error;
        if (!upload::save(vm.config().security,
                          vm.config().security.uploadDir, dir, part->filename,
                          part->data, path, error)) {
            vm.runtimeError(span, "E421", error);
        }
        return VmValue::makeBool(true);
    });
    vm.defineGlobal("upload", ns);
    vm.popRoot();
}

// ---------------------------------------------------------------------------
// Extended namespaces — mirrors Interpreter::installExtendedNamespaces().
// ---------------------------------------------------------------------------
void registerExtendedNamespaces(Vm& vm) {
    auto toPairs = [](Vm& vm, VmValue value) -> tpltext::Values {
        tpltext::Values out;
        if (value.isObjKind(VmObject::KInstance)) {
            InstanceObj* instance = static_cast<InstanceObj*>(value.obj);
            for (std::unordered_map<std::string, VmValue>::const_iterator it =
                     instance->fields.begin();
                 it != instance->fields.end(); ++it)
                out.push_back(std::make_pair(it->first, vm.stringify(it->second)));
        } else if (value.isObjKind(VmObject::KArray)) {
            ArrayObj* array = static_cast<ArrayObj*>(value.obj);
            for (std::size_t i = 0; i < array->items.size(); ++i) {
                VmValue entry = array->items[i];
                if (entry.isObjKind(VmObject::KArray)) {
                    ArrayObj* pair = static_cast<ArrayObj*>(entry.obj);
                    if (pair->items.size() >= 2)
                        out.push_back(std::make_pair(vm.stringify(pair->items[0]),
                                                     vm.stringify(pair->items[1])));
                }
            }
        }
        return out;
    };
    auto ensureSid = [](Vm& vm) -> std::string {
        RequestData& req = vm.mutableRequestData();
        std::map<std::string, std::string>::const_iterator it =
            req.session.find("_sid");
        if (it != req.session.end() && !it->second.empty()) return it->second;
        std::string id = randomHex(16);
        req.session["_sid"] = id;
        req.sessionDirty = true;
        return id;
    };

    // rate
    VmValue rateNs = vm.makeNamespace("rate");
    vm.pushRoot(&rateNs);
    vm.addNamespaceField(rateNs, "limit", 3,
        [](Vm& vm, VmValue* args, int, const Span& span) -> VmValue {
            if (!args[0].isObjKind(VmObject::KString)) {
                vm.runtimeError(span, "rate.limit() key must be a string");
                return VmValue::makeNil();
            }
            if (args[1].type != VmValue::Type::Int ||
                args[2].type != VmValue::Type::Int) {
                vm.runtimeError(span, "rate.limit() limit and window must be integers");
                return VmValue::makeNil();
            }
            if (args[1].integer <= 0 || args[2].integer <= 0) {
                vm.runtimeError(span, "rate.limit() limit and window must be positive");
                return VmValue::makeNil();
            }
            return VmValue::makeBool(ratelimit::scriptLimiter().allow(
                static_cast<StringObj*>(args[0].obj)->value,
                static_cast<int>(args[1].integer),
                static_cast<int>(args[2].integer)));
        });
    vm.addNamespaceField(rateNs, "count", 2,
        [](Vm& vm, VmValue* args, int, const Span& span) -> VmValue {
            if (!args[0].isObjKind(VmObject::KString)) {
                vm.runtimeError(span, "rate.count() key must be a string");
                return VmValue::makeNil();
            }
            if (args[1].type != VmValue::Type::Int) {
                vm.runtimeError(span, "rate.count() window must be an integer");
                return VmValue::makeNil();
            }
            return VmValue::makeInt(ratelimit::scriptLimiter().count(
                static_cast<StringObj*>(args[0].obj)->value,
                static_cast<int>(args[1].integer)));
        });
    vm.defineGlobal("rate", rateNs);
    vm.popRoot();

    // ws
    VmValue wsNs = vm.makeNamespace("ws");
    vm.pushRoot(&wsNs);
    vm.addNamespaceField(wsNs, "clients", 0,
        [](Vm& vm, VmValue*, int, const Span&) -> VmValue {
            ArrayObj* out = vm.newArray();
            VmValue value = VmValue::makeObj(out);
            RootGuard guard(vm, value);
            std::vector<long long> ids = server::ws::clients();
            for (std::size_t i = 0; i < ids.size(); ++i)
                out->items.push_back(VmValue::makeInt(ids[i]));
            return value;
        });
    vm.addNamespaceField(wsNs, "send", 2,
        [](Vm& vm, VmValue* args, int, const Span& span) -> VmValue {
            if (args[0].type != VmValue::Type::Int) {
                vm.runtimeError(span, "ws.send() handle must be an integer");
                return VmValue::makeNil();
            }
            if (!args[1].isObjKind(VmObject::KString)) {
                vm.runtimeError(span, "ws.send() message must be a string");
                return VmValue::makeNil();
            }
            return VmValue::makeBool(server::ws::send(
                args[0].integer, static_cast<StringObj*>(args[1].obj)->value));
        });
    vm.addNamespaceField(wsNs, "broadcast", 1,
        [](Vm& vm, VmValue* args, int, const Span& span) -> VmValue {
            if (!args[0].isObjKind(VmObject::KString)) {
                vm.runtimeError(span, "ws.broadcast() message must be a string");
                return VmValue::makeNil();
            }
            return VmValue::makeInt(server::ws::broadcast(
                static_cast<StringObj*>(args[0].obj)->value));
        });
    vm.addNamespaceField(wsNs, "room", 1,
        [](Vm& vm, VmValue* args, int, const Span& span) -> VmValue {
            if (!args[0].isObjKind(VmObject::KString)) {
                vm.runtimeError(span, "ws.room() room name must be a string");
                return VmValue::makeNil();
            }
            ArrayObj* out = vm.newArray();
            VmValue value = VmValue::makeObj(out);
            RootGuard guard(vm, value);
            std::vector<long long> ids =
                server::ws::room(static_cast<StringObj*>(args[0].obj)->value);
            for (std::size_t i = 0; i < ids.size(); ++i)
                out->items.push_back(VmValue::makeInt(ids[i]));
            return value;
        });
    vm.addNamespaceField(wsNs, "join", 2,
        [](Vm& vm, VmValue* args, int, const Span& span) -> VmValue {
            if (args[0].type != VmValue::Type::Int) {
                vm.runtimeError(span, "ws.join() handle must be an integer");
                return VmValue::makeNil();
            }
            if (!args[1].isObjKind(VmObject::KString)) {
                vm.runtimeError(span, "ws.join() room name must be a string");
                return VmValue::makeNil();
            }
            return VmValue::makeBool(server::ws::joinRoom(
                args[0].integer, static_cast<StringObj*>(args[1].obj)->value));
        });
    vm.addNamespaceField(wsNs, "leave", 2,
        [](Vm& vm, VmValue* args, int, const Span& span) -> VmValue {
            if (args[0].type != VmValue::Type::Int) {
                vm.runtimeError(span, "ws.leave() handle must be an integer");
                return VmValue::makeNil();
            }
            if (!args[1].isObjKind(VmObject::KString)) {
                vm.runtimeError(span, "ws.leave() room name must be a string");
                return VmValue::makeNil();
            }
            return VmValue::makeBool(server::ws::leaveRoom(
                args[0].integer, static_cast<StringObj*>(args[1].obj)->value));
        });
    vm.addNamespaceField(wsNs, "on", -1, [](Vm& vm, VmValue* args, int argc,
                                           const Span& span) -> VmValue {
        if (argc != 2 || !args[0].isObjKind(VmObject::KString) ||
            (!args[1].isObjKind(VmObject::KClosure) &&
             !args[1].isObjKind(VmObject::KNative) &&
             !args[1].isObjKind(VmObject::KBound))) {
            vm.runtimeError(span,
                            "ws.on() expects an event name and a function");
            return VmValue::makeNil();
        }
        if (static_cast<StringObj*>(args[0].obj)->value != "message") {
            vm.runtimeError(span, "ws.on() unknown event");
            return VmValue::makeNil();
        }
        vm.wsMessageCallbacks_.push_back(args[1]);
        return VmValue::makeNil();
    });
    vm.addNamespaceField(wsNs, "emit", -1,
        [](Vm& vm, VmValue* args, int argc, const Span& span) -> VmValue {
            if (argc != 3 || !args[0].isObjKind(VmObject::KString) ||
                args[1].type != VmValue::Type::Int ||
                !args[2].isObjKind(VmObject::KString)) {
                vm.runtimeError(span, "ws.emit() expects an event name, an "
                                      "integer handle and a string");
                return VmValue::makeInt(0);
            }
            if (static_cast<StringObj*>(args[0].obj)->value != "message") {
                vm.runtimeError(span, "ws.emit() unknown event");
                return VmValue::makeInt(0);
            }
            std::vector<VmValue> callbacks = vm.wsMessageCallbacks_;
            std::vector<VmValue> cbArgs;
            cbArgs.push_back(args[1]);
            cbArgs.push_back(args[2]);
            for (std::size_t i = 0; i < callbacks.size(); ++i)
                vm.callExternal(callbacks[i], cbArgs);
            return VmValue::makeInt(static_cast<long long>(callbacks.size()));
        });
    vm.addNamespaceField(wsNs, "off", -1,
        [](Vm& vm, VmValue* args, int argc, const Span& span) -> VmValue {
            if (argc != 1 || !args[0].isObjKind(VmObject::KString)) {
                vm.runtimeError(span, "ws.off() expects an event name");
                return VmValue::makeBool(false);
            }
            if (static_cast<StringObj*>(args[0].obj)->value != "message") {
                vm.runtimeError(span, "ws.off() unknown event");
                return VmValue::makeBool(false);
            }
            bool had = !vm.wsMessageCallbacks_.empty();
            vm.wsMessageCallbacks_.clear();
            return VmValue::makeBool(had);
        });
    vm.defineGlobal("ws", wsNs);
    vm.popRoot();

    // tpl
    VmValue tplNs = vm.makeNamespace("tpl");
    vm.pushRoot(&tplNs);
    vm.addNamespaceField(tplNs, "partial", -1,
        [toPairs](Vm& vm, VmValue* args, int argc, const Span& span) -> VmValue {
            if (argc < 1 || argc > 2) {
                vm.runtimeError(span, "tpl.partial(name [, data]) has an invalid signature");
                return VmValue::makeNil();
            }
            if (!args[0].isObjKind(VmObject::KString)) {
                vm.runtimeError(span, "tpl.partial() name must be a string");
                return VmValue::makeNil();
            }
            const std::string& name = static_cast<StringObj*>(args[0].obj)->value;
            std::string text;
            if (!tpltext::readTemplate(vm.config().templates.dir, name, text)) {
                vm.runtimeError(span, "tpl.partial() could not read '" + name + "'");
                return VmValue::makeNil();
            }
            return VmValue::makeObj(vm.newString(tpltext::render(text,
                apimore::templateValues(
                    argc == 2 ? toPairs(vm, args[1]) : tpltext::Values()))));
        });
    vm.addNamespaceField(tplNs, "layout", -1,
        [toPairs](Vm& vm, VmValue* args, int argc, const Span& span) -> VmValue {
            if (argc < 2 || argc > 3) {
                vm.runtimeError(span, "tpl.layout(name, content [, data]) has an invalid signature");
                return VmValue::makeNil();
            }
            if (!args[0].isObjKind(VmObject::KString)) {
                vm.runtimeError(span, "tpl.layout() name must be a string");
                return VmValue::makeNil();
            }
            const std::string& name = static_cast<StringObj*>(args[0].obj)->value;
            std::string text;
            if (!tpltext::readTemplate(vm.config().templates.dir, name, text)) {
                vm.runtimeError(span, "tpl.layout() could not read '" + name + "'");
                return VmValue::makeNil();
            }
            tpltext::Values values =
                argc == 3 ? toPairs(vm, args[2]) : tpltext::Values();
            values.push_back(std::make_pair(std::string("content"),
                                            vm.stringify(args[1])));
            return VmValue::makeObj(vm.newString(
                tpltext::render(text, apimore::templateValues(values))));
        });
    vm.defineGlobal("tpl", tplNs);
    vm.popRoot();

    // i18n
    VmValue i18nNs = vm.makeNamespace("i18n");
    vm.pushRoot(&i18nNs);
    vm.addNamespaceField(i18nNs, "t", -1,
        [toPairs](Vm& vm, VmValue* args, int argc, const Span& span) -> VmValue {
            if (argc < 1 || argc > 2) {
                vm.runtimeError(span, "i18n.t(key [, vars]) has an invalid signature");
                return VmValue::makeNil();
            }
            if (!args[0].isObjKind(VmObject::KString)) {
                vm.runtimeError(span, "i18n.t() key must be a string");
                return VmValue::makeNil();
            }
            const std::string& key = static_cast<StringObj*>(args[0].obj)->value;
            const I18nSettings& settings = vm.config().i18n;
            const char* locales[2] = { settings.locale.c_str(), settings.fallback.c_str() };
            for (int i = 0; i < 2; ++i) {
                if (locales[i][0] == '\0') continue;
                std::string path = fs::join(settings.dir,
                                            std::string(locales[i]) + ".txt");
                std::map<std::string, std::string> catalog = i18nutil::loadCatalog(path);
                std::map<std::string, std::string>::const_iterator it =
                    catalog.find(key);
                if (it != catalog.end()) {
                    return VmValue::makeObj(vm.newString(i18nutil::interpolate(
                        it->second, argc == 2 ? toPairs(vm, args[1])
                                              : i18nutil::Values())));
                }
            }
            return VmValue::makeObj(vm.newString(key));
        });
    vm.defineGlobal("i18n", i18nNs);
    vm.popRoot();

    // mail
    VmValue mailNs = vm.makeNamespace("mail");
    vm.pushRoot(&mailNs);
    vm.addNamespaceField(mailNs, "send", 1,
        [toPairs](Vm& vm, VmValue* args, int, const Span& span) -> VmValue {
            if (!args[0].isObjKind(VmObject::KInstance) &&
                !args[0].isObjKind(VmObject::KArray)) {
                vm.runtimeError(span, "mail.send() expects an object of options");
                return VmValue::makeNil();
            }
            tpltext::Values options = toPairs(vm, args[0]);
            mail::Message message;
            for (std::size_t i = 0; i < options.size(); ++i) {
                if (options[i].first == "to") message.to = options[i].second;
                else if (options[i].first == "subject") message.subject = options[i].second;
                else if (options[i].first == "body") message.body = options[i].second;
                else if (options[i].first == "from") message.from = options[i].second;
            }
            return VmValue::makeBool(
                mail::sendMessage(vm.config().mail, message).ok);
        });
    vm.defineGlobal("mail", mailNs);
    vm.popRoot();

    // cron
    VmValue cronNs = vm.makeNamespace("cron");
    vm.pushRoot(&cronNs);
    vm.addNamespaceField(cronNs, "every", 2,
        [](Vm& vm, VmValue* args, int, const Span& span) -> VmValue {
            long long interval = 0;
            if (args[0].type == VmValue::Type::Int) {
                interval = args[0].integer;
            } else if (args[0].isObjKind(VmObject::KString)) {
                if (!cronutil::parseIntervalMs(
                        static_cast<StringObj*>(args[0].obj)->value, interval)) {
                    vm.runtimeError(span, "cron.every() interval must be like '500ms', '5s', '1m' or '1h'");
                    return VmValue::makeNil();
                }
            } else {
                vm.runtimeError(span, "cron.every() interval must be a duration");
                return VmValue::makeNil();
            }
            return VmValue::makeInt(
                vm.addTimer(args[1], interval, static_cast<int>(interval)));
        });
        vm.addNamespaceField(cronNs, "cancel", 1, [](Vm& vm, VmValue* args, int,
                                                     const Span& span) -> VmValue {
            if (args[0].type != VmValue::Type::Int) {
                vm.runtimeError(span, "cron.cancel() expects an integer timer id");
                return VmValue::makeNil();
            }
            return VmValue::makeBool(vm.cancelTimer(args[0].integer));
        });
    vm.defineGlobal("cron", cronNs);
    vm.popRoot();

    // sessions.store* — extend the existing sessions namespace.
    if (VmValue* sessions = vm.findGlobal("sessions")) {
        vm.addNamespaceField(*sessions, "storeSet", 2,
            [ensureSid](Vm& vm, VmValue* args, int, const Span& span) -> VmValue {
                if (!args[0].isObjKind(VmObject::KString)) {
                    vm.runtimeError(span, "sessions.storeSet() key must be a string");
                    return VmValue::makeNil();
                }
                sessionstore::scriptStore().set(
                    ensureSid(vm), static_cast<StringObj*>(args[0].obj)->value,
                    vm.stringify(args[1]));
                return VmValue::makeNil();
            });
        vm.addNamespaceField(*sessions, "storeGet", 1,
            [ensureSid](Vm& vm, VmValue* args, int, const Span& span) -> VmValue {
                if (!args[0].isObjKind(VmObject::KString)) {
                    vm.runtimeError(span, "sessions.storeGet() key must be a string");
                    return VmValue::makeNil();
                }
                std::string value;
                if (!sessionstore::scriptStore().get(
                        ensureSid(vm), static_cast<StringObj*>(args[0].obj)->value,
                        value))
                    return VmValue::makeNil();
                return VmValue::makeObj(vm.newString(value));
            });
        vm.addNamespaceField(*sessions, "storeDel", 1,
            [ensureSid](Vm& vm, VmValue* args, int, const Span& span) -> VmValue {
                if (!args[0].isObjKind(VmObject::KString)) {
                    vm.runtimeError(span, "sessions.storeDel() key must be a string");
                    return VmValue::makeNil();
                }
                return VmValue::makeBool(sessionstore::scriptStore().remove(
                    ensureSid(vm), static_cast<StringObj*>(args[0].obj)->value));
            });
        vm.addNamespaceField(*sessions, "storeClear", 0,
            [ensureSid](Vm& vm, VmValue*, int, const Span&) -> VmValue {
                sessionstore::scriptStore().clear(ensureSid(vm));
                return VmValue::makeNil();
            });
    }
}

void registerStdlib(Vm& vm) {
    registerStringNamespace(vm);
    registerArrayNamespace(vm);
    registerTestNamespace(vm);
    registerMathNamespace(vm);
    registerTimeNamespace(vm);
    registerJsonNamespace(vm);
    registerHttpNamespace(vm);
    registerSqliteNamespace(vm);
    registerDbNamespace(vm);
    registerFsNamespace(vm);
    registerCryptoNamespace(vm);
    registerResponseNamespace(vm);
    registerValidationNamespace(vm);
    registerSecurityNamespace(vm);
    registerSessionsNamespace(vm);
    registerRequestsNamespace(vm);
    registerRouteNamespace(vm);
    registerCsvNamespace(vm);
    registerUploadNamespace(vm);
    registerApex3Namespace(vm);
    registerConsoleNamespace(vm);
    registerSysNamespace(vm);
    registerOsNamespace(vm);
    registerVmNamespace(vm);
    registerProcessNamespace(vm);
    registerPathNamespace(vm);
    registerNetNamespace(vm);
    registerEncodingNamespace(vm);
    registerErrorsNamespace(vm);
    registerExtendedNamespaces(vm);
    registerScriptApiNamespaces(vm);
    registerDerivedApiNamespaces(vm);
    registerCanonicalAliases(vm);
}

} // namespace apex3
