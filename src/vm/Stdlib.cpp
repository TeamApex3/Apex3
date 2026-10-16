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

#include "common/Http.h"
#include "common/SqliteConn.h"
#include "interp/Session.h"
#include "server/ErrorPage.h"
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

double argNumber(Vm& vm, VmValue* args, int index, const char* fname,
                 const Span& span) {
    if (!vmutil::isNumber(args[index])) {
        vm.runtimeError(span, std::string(fname) + "() expects a number");
    }
    return vmutil::toDouble(args[index]);
}

long long argIntHandle(Vm& vm, VmValue* args, int index, const char* fname,
                       const Span& span) {
    if (args[index].type != VmValue::Type::Int) {
        vm.runtimeError(span, std::string(fname) + "() expects an integer handle");
    }
    return args[index].integer;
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

    vm.defineGlobal("array", ns);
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

    vm.defineGlobal("time", ns);
    vm.popRoot();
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
        std::vector<std::string> names = availableDbDrivers();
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

    vm.addNamespaceField(ns, "query", -1, [](Vm& vm, VmValue* args, int argc,
                                             const Span& span) {
        if (argc < 2 || argc > 3) {
            vm.runtimeError(span,
                            "db.query(db, sql [, params]) has an invalid signature");
        }
        long long handle = argIntHandle(vm, args, 0, "db.query", span);
        if (!args[1].isObjKind(VmObject::KString)) {
            vm.runtimeError(span, "db.query() expects a string SQL");
        }
        DbConn* conn = vm.dbConn(handle);
        if (!conn) vm.runtimeError(span, "db.query() invalid handle");
        const std::string& sql = static_cast<StringObj*>(args[1].obj)->value;
        std::vector<DbParam> params;
        if (argc == 3) {
            if (!args[2].isObjKind(VmObject::KArray)) {
                vm.runtimeError(span,
                                "db.query() expects an array of parameters");
            }
            ArrayObj* values = static_cast<ArrayObj*>(args[2].obj);
            params.reserve(values->items.size());
            for (std::size_t i = 0; i < values->items.size(); ++i) {
                params.push_back(
                    dbParamOf(vm, values->items[i], span, "db.query"));
            }
        }
        DbResult result;
        std::string error;
        if (!conn->queryPrepared(sql, params, result, error)) {
            vm.runtimeError(span, "db.query() failed: " + error);
        }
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

} // namespace

void registerStdlib(Vm& vm) {
    registerStringNamespace(vm);
    registerArrayNamespace(vm);
    registerMathNamespace(vm);
    registerTimeNamespace(vm);
    registerJsonNamespace(vm);
    registerHttpNamespace(vm);
    registerSqliteNamespace(vm);
    registerDbNamespace(vm);
    registerApex3Namespace(vm);
}

} // namespace apex3
