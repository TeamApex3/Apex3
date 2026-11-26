#ifndef APEX3_COMMON_APIMOREUTILS_H
#define APEX3_COMMON_APIMOREUTILS_H

// Shared logic for the `konu.eylem` expansion. The tree interpreter and the
// bytecode engine call these helpers directly and only marshal their own value
// representation in and out, so results and diagnostics stay byte-identical.

#include "Db.h"
#include "Fs.h"
#include "Hmac.h"
#include "Http.h"
#include "I18n.h"
#include "Platform.h"
#include "TemplateText.h"
#include "UrlUtils.h"
#include "Validation.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <map>
#include <mutex>
#include <random>
#include <regex>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace apex3 {
namespace apimore {

typedef std::vector<std::pair<std::string, std::string> > Pairs;

// ---------------------------------------------------------------------------
// Text / HTML helpers
// ---------------------------------------------------------------------------

inline std::string htmlSanitize(const std::string& value) {
    // Deliberately escape every markup character: a partial allow-list parser
    // is easy to bypass, while escaping is safe and deterministic.
    return tpltext::escape(value);
}

inline std::string textMask(const std::string& value, long long visible) {
    if (visible < 0) visible = 0;
    const std::size_t keep = static_cast<std::size_t>(visible);
    if (keep >= value.size()) return value;
    std::string out(value.size(), '*');
    for (std::size_t i = value.size() - keep; i < value.size(); ++i)
        out[i] = value[i];
    return out;
}

inline std::string textNormalize(const std::string& value) {
    std::string out;
    bool pendingSpace = false;
    for (std::size_t i = 0; i < value.size(); ++i) {
        const unsigned char c = static_cast<unsigned char>(value[i]);
        if (std::isspace(c)) {
            pendingSpace = !out.empty();
            continue;
        }
        if (pendingSpace) {
            out += ' ';
            pendingSpace = false;
        }
        out += value[i];
    }
    return out;
}

inline std::string logLine(const Pairs& context, const std::string& message) {
    std::string out = "[";
    for (std::size_t i = 0; i < context.size(); ++i) {
        if (i) out += ' ';
        out += context[i].first + "=" + context[i].second;
    }
    out += "] " + message;
    return out;
}

// ---------------------------------------------------------------------------
// Validation: check.validate(rules, values)
// ---------------------------------------------------------------------------

inline bool validateFields(const Pairs& rules, const Pairs& values,
                           Pairs& errors) {
    for (std::size_t r = 0; r < rules.size(); ++r) {
        const std::string& field = rules[r].first;
        std::string value;
        bool present = false;
        for (std::size_t i = 0; i < values.size(); ++i) {
            if (values[i].first == field) {
                value = values[i].second;
                present = true;
                break;
            }
        }
        // Rules are separated by ';' so `oneOf:a|b` and `range:1|9` keep their
        // established inner syntax.
        std::string spec = rules[r].second;
        std::size_t start = 0;
        std::string failed;
        while (start <= spec.size() && failed.empty()) {
            std::size_t end = spec.find(';', start);
            if (end == std::string::npos) end = spec.size();
            std::string token = spec.substr(start, end - start);
            start = end + 1;
            std::size_t colon = token.find(':');
            const std::string name = colon == std::string::npos
                ? token : token.substr(0, colon);
            const std::string arg = colon == std::string::npos
                ? std::string() : token.substr(colon + 1);
            if (name == "required") {
                if (!present || !validation::isRequired(value)) failed = token;
            } else if (value.empty()) {
                // Optional fields only fail their `required` rule.
                continue;
            } else if (name == "email") {
                if (!validation::isEmail(value)) failed = token;
            } else if (name == "int") {
                if (!validation::isInt(value)) failed = token;
            } else if (name == "url") {
                if (!validation::isUrl(value)) failed = token;
            } else if (name == "min" || name == "max") {
                std::size_t limit = static_cast<std::size_t>(std::strtoul(
                    arg.c_str(), NULL, 10));
                if ((name == "min" && value.size() < limit) ||
                    (name == "max" && value.size() > limit))
                    failed = token;
            } else if (name == "range" || name == "oneOf" || name == "regex") {
                std::size_t bar = arg.find('|');
                if (name == "range") {
                    double number = 0.0;
                    bool ok = validation::isNumber(value, number);
                    if (ok && bar != std::string::npos) {
                        const double low = std::strtod(arg.substr(0, bar).c_str(), NULL);
                        const double high = std::strtod(arg.substr(bar + 1).c_str(), NULL);
                        ok = number >= low && number <= high;
                    } else if (!ok) {
                        ok = false;
                    }
                    if (!ok) failed = token;
                } else if (name == "oneOf") {
                    std::vector<std::string> choices;
                    std::size_t from = 0;
                    while (from <= arg.size()) {
                        std::size_t to = arg.find('|', from);
                        if (to == std::string::npos) to = arg.size();
                        choices.push_back(arg.substr(from, to - from));
                        from = to + 1;
                    }
                    if (!validation::isOneOf(value, choices)) failed = token;
                } else {
                    try {
                        if (!std::regex_match(value, std::regex(arg))) failed = token;
                    } catch (const std::regex_error&) {
                        failed = token;
                    }
                }
            } else {
                failed = token;
            }
        }
        if (!failed.empty()) errors.push_back(std::make_pair(field, failed));
    }
    return errors.empty();
}

inline bool validateUpload(const std::string& filename, std::size_t size,
                           long long maxBytes, const std::string& extensions) {
    if (maxBytes >= 0 && size > static_cast<std::size_t>(maxBytes)) return false;
    std::string ext = fs::extension(filename);
    if (!ext.empty() && ext[0] == '.') ext.erase(0, 1);
    for (char& c : ext) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (ext.empty()) return extensions.empty();
    std::size_t start = 0;
    while (start <= extensions.size()) {
        std::size_t end = extensions.find(',', start);
        if (end == std::string::npos) end = extensions.size();
        std::string allowed = extensions.substr(start, end - start);
        for (char& c : allowed)
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        if (allowed == ext) return true;
        start = end + 1;
    }
    return false;
}

// ---------------------------------------------------------------------------
// JSON reader used by json.path(). Pure string in / string out so both engines
// share the same parse and serialization rules.
// ---------------------------------------------------------------------------

struct JsonValue {
    enum Kind { Null, Bool, Number, String, Array, Object };
    Kind kind = Null;
    std::string scalar;
    std::vector<JsonValue> items;
    std::vector<std::pair<std::string, JsonValue> > fields;
};

namespace jsonimpl {

inline void skipWs(const std::string& text, std::size_t& pos) {
    while (pos < text.size() && std::isspace(static_cast<unsigned char>(text[pos])))
        ++pos;
}

inline void appendEscaped(std::string& out, const std::string& value) {
    out += '"';
    for (std::size_t i = 0; i < value.size(); ++i) {
        const char c = value[i];
        if (c == '"') out += "\\\"";
        else if (c == '\\') out += "\\\\";
        else if (c == '\n') out += "\\n";
        else if (c == '\r') out += "\\r";
        else if (c == '\t') out += "\\t";
        else if (static_cast<unsigned char>(c) < 0x20) {
            static const char* digits = "0123456789abcdef";
            out += "\\u00";
            out += digits[(static_cast<unsigned char>(c) >> 4) & 0x0f];
            out += digits[static_cast<unsigned char>(c) & 0x0f];
        } else out += c;
    }
    out += '"';
}

inline void appendUtf8(std::string& out, unsigned int code) {
    if (code < 0x80) {
        out += static_cast<char>(code);
    } else if (code < 0x800) {
        out += static_cast<char>(0xc0 | (code >> 6));
        out += static_cast<char>(0x80 | (code & 0x3f));
    } else if (code < 0x10000) {
        out += static_cast<char>(0xe0 | (code >> 12));
        out += static_cast<char>(0x80 | ((code >> 6) & 0x3f));
        out += static_cast<char>(0x80 | (code & 0x3f));
    } else {
        out += static_cast<char>(0xf0 | (code >> 18));
        out += static_cast<char>(0x80 | ((code >> 12) & 0x3f));
        out += static_cast<char>(0x80 | ((code >> 6) & 0x3f));
        out += static_cast<char>(0x80 | (code & 0x3f));
    }
}

inline bool readHex4(const std::string& text, std::size_t& pos, unsigned int& code) {
    if (pos + 4 > text.size()) return false;
    code = 0;
    for (int i = 0; i < 4; ++i) {
        const char h = text[pos++];
        code <<= 4;
        if (h >= '0' && h <= '9') code += static_cast<unsigned int>(h - '0');
        else if (h >= 'a' && h <= 'f') code += static_cast<unsigned int>(h - 'a' + 10);
        else if (h >= 'A' && h <= 'F') code += static_cast<unsigned int>(h - 'A' + 10);
        else return false;
    }
    return true;
}

inline bool parseString(const std::string& text, std::size_t& pos,
                        std::string& out) {
    if (pos >= text.size() || text[pos] != '"') return false;
    ++pos;
    out.clear();
    while (pos < text.size()) {
        const char c = text[pos++];
        if (c == '"') return true;
        if (c != '\\') { out += c; continue; }
        if (pos >= text.size()) return false;
        const char e = text[pos++];
        if (e == '"' || e == '\\' || e == '/') out += e;
        else if (e == 'b') out += '\b';
        else if (e == 'f') out += '\f';
        else if (e == 'n') out += '\n';
        else if (e == 'r') out += '\r';
        else if (e == 't') out += '\t';
        else if (e == 'u') {
            unsigned int code = 0;
            if (!readHex4(text, pos, code)) return false;
            if (code >= 0xd800 && code <= 0xdbff) {
                if (pos + 6 > text.size() || text[pos] != '\\' || text[pos + 1] != 'u')
                    return false;
                pos += 2;
                unsigned int low = 0;
                if (!readHex4(text, pos, low) || low < 0xdc00 || low > 0xdfff)
                    return false;
                code = 0x10000 + ((code - 0xd800) << 10) + (low - 0xdc00);
            } else if (code >= 0xdc00 && code <= 0xdfff) {
                return false;
            }
            appendUtf8(out, code);
        } else return false;
    }
    return false;
}

inline bool parseValue(const std::string& text, std::size_t& pos,
                       JsonValue& out, int depth) {
    if (depth > 64) return false;
    skipWs(text, pos);
    if (pos >= text.size()) return false;
    const char c = text[pos];
    if (c == '"') {
        out = JsonValue();
        out.kind = JsonValue::String;
        return parseString(text, pos, out.scalar);
    }
    if (c == '{') {
        out = JsonValue();
        out.kind = JsonValue::Object;
        ++pos;
        skipWs(text, pos);
        if (pos < text.size() && text[pos] == '}') { ++pos; return true; }
        while (true) {
            std::string key;
            if (!parseString(text, pos, key)) return false;
            skipWs(text, pos);
            if (pos >= text.size() || text[pos] != ':') return false;
            ++pos;
            JsonValue value;
            if (!parseValue(text, pos, value, depth + 1)) return false;
            out.fields.push_back(std::make_pair(key, value));
            skipWs(text, pos);
            if (pos < text.size() && text[pos] == ',') { ++pos; continue; }
            if (pos < text.size() && text[pos] == '}') { ++pos; return true; }
            return false;
        }
    }
    if (c == '[') {
        out = JsonValue();
        out.kind = JsonValue::Array;
        ++pos;
        skipWs(text, pos);
        if (pos < text.size() && text[pos] == ']') { ++pos; return true; }
        while (true) {
            JsonValue item;
            if (!parseValue(text, pos, item, depth + 1)) return false;
            out.items.push_back(item);
            skipWs(text, pos);
            if (pos < text.size() && text[pos] == ',') { ++pos; continue; }
            if (pos < text.size() && text[pos] == ']') { ++pos; return true; }
            return false;
        }
    }
    if (text.compare(pos, 4, "true") == 0) {
        pos += 4; out = JsonValue(); out.kind = JsonValue::Bool; out.scalar = "true";
        return true;
    }
    if (text.compare(pos, 5, "false") == 0) {
        pos += 5; out = JsonValue(); out.kind = JsonValue::Bool; out.scalar = "false";
        return true;
    }
    if (text.compare(pos, 4, "null") == 0) {
        pos += 4; out = JsonValue(); out.kind = JsonValue::Null;
        return true;
    }
    const std::size_t begin = pos;
    if (pos < text.size() && text[pos] == '-') ++pos;
    if (pos >= text.size()) return false;
    if (text[pos] == '0') {
        ++pos;
    } else if (text[pos] >= '1' && text[pos] <= '9') {
        while (pos < text.size() && std::isdigit(static_cast<unsigned char>(text[pos])))
            ++pos;
    } else return false;
    if (pos < text.size() && text[pos] == '.') {
        ++pos;
        if (pos >= text.size() || !std::isdigit(static_cast<unsigned char>(text[pos])))
            return false;
        while (pos < text.size() && std::isdigit(static_cast<unsigned char>(text[pos])))
            ++pos;
    }
    if (pos < text.size() && (text[pos] == 'e' || text[pos] == 'E')) {
        ++pos;
        if (pos < text.size() && (text[pos] == '+' || text[pos] == '-')) ++pos;
        if (pos >= text.size() || !std::isdigit(static_cast<unsigned char>(text[pos])))
            return false;
        while (pos < text.size() && std::isdigit(static_cast<unsigned char>(text[pos])))
            ++pos;
    }
    out = JsonValue();
    out.kind = JsonValue::Number;
    out.scalar = text.substr(begin, pos - begin);
    return true;
}

inline void stringify(const JsonValue& value, std::string& out) {
    switch (value.kind) {
    case JsonValue::Null: out += "null"; break;
    case JsonValue::Bool:
    case JsonValue::Number: out += value.scalar; break;
    case JsonValue::String: appendEscaped(out, value.scalar); break;
    case JsonValue::Array:
        out += '[';
        for (std::size_t i = 0; i < value.items.size(); ++i) {
            if (i) out += ',';
            stringify(value.items[i], out);
        }
        out += ']';
        break;
    case JsonValue::Object:
        out += '{';
        for (std::size_t i = 0; i < value.fields.size(); ++i) {
            if (i) out += ',';
            appendEscaped(out, value.fields[i].first);
            out += ':';
            stringify(value.fields[i].second, out);
        }
        out += '}';
        break;
    }
}

} // namespace jsonimpl

inline bool parseJson(const std::string& text, JsonValue& out) {
    std::size_t pos = 0;
    if (!jsonimpl::parseValue(text, pos, out, 0)) return false;
    jsonimpl::skipWs(text, pos);
    return pos == text.size();
}

inline bool jsonStringField(const JsonValue& value, const std::string& key,
                            std::string& out) {
    if (value.kind != JsonValue::Object) return false;
    for (std::size_t i = 0; i < value.fields.size(); ++i) {
        if (value.fields[i].first == key &&
            value.fields[i].second.kind == JsonValue::String) {
            out = value.fields[i].second.scalar;
            return true;
        }
    }
    return false;
}

inline bool jsonPath(const std::string& text, const std::string& path,
                     std::string& out) {
    JsonValue root;
    if (!parseJson(text, root)) return false;
    JsonValue current = root;
    std::size_t start = 0;
    if (path.empty()) {
        jsonimpl::stringify(current, out);
        return true;
    }
    while (start <= path.size()) {
        std::size_t end = path.find('.', start);
        if (end == std::string::npos) end = path.size();
        const std::string token = path.substr(start, end - start);
        if (token.empty()) return false;
        bool numeric = !token.empty();
        for (std::size_t i = 0; i < token.size(); ++i)
            if (!std::isdigit(static_cast<unsigned char>(token[i]))) numeric = false;
        if (current.kind == JsonValue::Array && numeric) {
            const std::size_t index = static_cast<std::size_t>(std::strtoul(token.c_str(), NULL, 10));
            if (index >= current.items.size()) return false;
            current = current.items[index];
        } else if (current.kind == JsonValue::Object) {
            bool found = false;
            for (std::size_t i = 0; i < current.fields.size(); ++i) {
                if (current.fields[i].first == token) {
                    current = current.fields[i].second;
                    found = true;
                    break;
                }
            }
            if (!found) return false;
        } else return false;
        if (end == path.size()) break;
        start = end + 1;
    }
    if (current.kind == JsonValue::String) out = current.scalar;
    else jsonimpl::stringify(current, out);
    return true;
}

// ---------------------------------------------------------------------------
// Filesystem helpers
// ---------------------------------------------------------------------------

inline std::string tempPath(const std::string& prefix) {
    std::string dir = fs::getEnv("TEMP", fs::getEnv("TMP", "/tmp"));
    std::string name = prefix.empty() ? std::string("apex3-") : prefix;
    for (std::size_t i = 0; i < name.size(); ++i) {
        const unsigned char c = static_cast<unsigned char>(name[i]);
        if (!(std::isalnum(c) || c == '_' || c == '-')) name[i] = '_';
    }
    name += "-" + randomHex(8);
    return fs::join(dir, name);
}

inline bool atomicWrite(const std::string& path, const std::string& data) {
    if (!fs::isSafeRelativePath(path)) return false;
    const std::string parent = fs::parent(path);
    if (!parent.empty() && !fs::createDirectories(parent)) return false;
    const std::string temporary = tempPath("apex3-write");
    if (!fs::writeFileBytes(temporary, data)) return false;
    if (!fs::moveFile(temporary, path)) {
        fs::removeFile(temporary);
        return false;
    }
    return true;
}

// ---------------------------------------------------------------------------
// Base64url + HS256 JWT. The header is fixed so signatures are deterministic.
// ---------------------------------------------------------------------------

inline std::string base64UrlEncode(const std::string& raw) {
    static const char* table =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
    std::string out;
    for (std::size_t i = 0; i < raw.size(); i += 3) {
        const unsigned int a = static_cast<unsigned char>(raw[i]);
        const unsigned int b = i + 1 < raw.size() ? static_cast<unsigned char>(raw[i + 1]) : 0;
        const unsigned int c = i + 2 < raw.size() ? static_cast<unsigned char>(raw[i + 2]) : 0;
        const unsigned int value = (a << 16) | (b << 8) | c;
        out += table[(value >> 18) & 63];
        out += table[(value >> 12) & 63];
        if (i + 1 < raw.size()) out += table[(value >> 6) & 63];
        if (i + 2 < raw.size()) out += table[value & 63];
    }
    return out;
}

inline bool base64UrlDecode(const std::string& text, std::string& raw) {
    static const char* table =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
    raw.clear();
    std::size_t encoded = 0;
    while (encoded < text.size() && text[encoded] != '=') ++encoded;
    std::size_t padding = 0;
    for (std::size_t i = encoded; i < text.size(); ++i) {
        if (text[i] != '=' || padding == 2) return false;
        ++padding;
    }
    if (encoded % 4 == 1) return false;
    if (padding != 0 && padding != (4 - encoded % 4) % 4) return false;
    unsigned int buffer = 0;
    int bits = 0;
    for (std::size_t i = 0; i < encoded; ++i) {
        int value = -1;
        for (int j = 0; j < 64; ++j)
            if (table[j] == text[i]) { value = j; break; }
        if (value < 0) return false;
        buffer = (buffer << 6) | static_cast<unsigned int>(value);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            raw += static_cast<char>((buffer >> bits) & 0xff);
        }
    }
    if (bits > 0 && (buffer & ((1u << bits) - 1)) != 0) return false;
    return true;
}

inline bool jwtSign(const std::string& payloadJson, const std::string& key,
                    std::string& token) {
    const std::string header =
        base64UrlEncode("{\"alg\":\"HS256\",\"typ\":\"JWT\"}");
    const std::string payload = base64UrlEncode(payloadJson);
    const std::string signingInput = header + "." + payload;
    const std::string signature = hmacSha256Raw(key, signingInput);
    token = signingInput + "." + base64UrlEncode(signature);
    return true;
}

inline bool jwtVerify(const std::string& token, const std::string& key,
                      std::string& payload) {
    const std::size_t first = token.find('.');
    if (first == std::string::npos) return false;
    const std::size_t second = token.find('.', first + 1);
    if (second == std::string::npos ||
        token.find('.', second + 1) != std::string::npos)
        return false;
    std::string headerJson;
    if (!base64UrlDecode(token.substr(0, first), headerJson)) return false;
    JsonValue header;
    if (!parseJson(headerJson, header)) return false;
    std::string algorithm;
    if (!jsonStringField(header, "alg", algorithm) || algorithm != "HS256")
        return false;
    const std::string signingInput = token.substr(0, second);
    const std::string expected = hmacSha256Raw(key, signingInput);
    std::string signature;
    if (!base64UrlDecode(token.substr(second + 1), signature)) return false;
    if (!constantTimeEquals(expected, signature)) return false;
    std::string decoded;
    if (!base64UrlDecode(token.substr(first + 1, second - first - 1), decoded))
        return false;
    JsonValue parsedPayload;
    if (!parseJson(decoded, parsedPayload)) return false;
    payload = decoded;
    return true;
}

inline long long randomInt(long long max) {
    if (max <= 0) return 0;
    struct Generator {
        std::mutex mutex;
        std::mt19937_64 engine;
        Generator() : engine(std::random_device()()) {}
    };
    static Generator generator;
    std::lock_guard<std::mutex> lock(generator.mutex);
    std::uniform_int_distribution<long long> distribution(0, max - 1);
    return distribution(generator.engine);
}

// ---------------------------------------------------------------------------
// Date formatting and i18n plural lookup
// ---------------------------------------------------------------------------

inline bool formatDate(long long epoch, const std::string& format,
                       std::string& out) {
    std::time_t value = static_cast<std::time_t>(epoch);
    std::tm parts;
    std::memset(&parts, 0, sizeof(parts));
#if defined(_WIN32)
    if (gmtime_s(&parts, &value) != 0) return false;
#else
    if (gmtime_r(&value, &parts) == NULL) return false;
#endif
    char buffer[256];
    if (std::strftime(buffer, sizeof(buffer), format.c_str(), &parts) == 0)
        return false;
    out = buffer;
    return true;
}

inline std::string translate(const std::string& dir, const std::string& locale,
                             const std::string& fallback, const std::string& key,
                             const i18nutil::Values& variables) {
    const char* locales[2] = { locale.c_str(), fallback.c_str() };
    for (int i = 0; i < 2; ++i) {
        if (locales[i][0] == '\0') continue;
        const std::string path = fs::join(dir, std::string(locales[i]) + ".txt");
        const std::map<std::string, std::string> catalog = i18nutil::loadCatalog(path);
        std::map<std::string, std::string>::const_iterator it = catalog.find(key);
        if (it != catalog.end())
            return i18nutil::interpolate(it->second, variables);
    }
    return key;
}

inline std::string pluralKey(const std::string& key, long long count) {
    return count == 1 ? key : key + ".plural";
}

// ---------------------------------------------------------------------------
// Template globals: local values always win over process-wide globals.
// ---------------------------------------------------------------------------

struct TemplateGlobals {
    std::mutex mutex;
    Pairs values;
};

inline TemplateGlobals& templateGlobals() {
    static TemplateGlobals globals;
    return globals;
}

inline void setTemplateGlobal(const std::string& key, const std::string& value) {
    TemplateGlobals& globals = templateGlobals();
    std::lock_guard<std::mutex> lock(globals.mutex);
    for (std::size_t i = 0; i < globals.values.size(); ++i) {
        if (globals.values[i].first == key) {
            globals.values[i].second = value;
            return;
        }
    }
    globals.values.push_back(std::make_pair(key, value));
}

inline tpltext::Values templateValues(const tpltext::Values& local) {
    TemplateGlobals& globals = templateGlobals();
    std::lock_guard<std::mutex> lock(globals.mutex);
    tpltext::Values out = globals.values;
    for (std::size_t i = 0; i < local.size(); ++i) {
        bool replaced = false;
        for (std::size_t j = 0; j < out.size(); ++j) {
            if (out[j].first == local[i].first) {
                out[j].second = local[i].second;
                replaced = true;
                break;
            }
        }
        if (!replaced) out.push_back(local[i]);
    }
    return out;
}

inline bool safeTemplateName(const std::string& name) {
    return fs::isSafeRelativePath(name);
}

inline bool readSafeTemplate(const std::string& root, const std::string& name,
                             std::string& out) {
    if (!safeTemplateName(name)) return false;
    return tpltext::readTemplate(root, name, out);
}

inline bool templateExists(const std::string& root, const std::string& name) {
    std::string unused;
    return readSafeTemplate(root, name, unused);
}

// ---------------------------------------------------------------------------
// Process counters used by app.metrics()/app.health()
// ---------------------------------------------------------------------------

struct Metrics {
    std::atomic<long long> requests;
    std::atomic<long long> errors;
    std::atomic<long long> totalMs;
    Metrics() : requests(0), errors(0), totalMs(0) {}
};

inline Metrics& metrics() {
    static Metrics instance;
    return instance;
}

inline void recordRequest(int status, long long milliseconds) {
    Metrics& value = metrics();
    ++value.requests;
    value.totalMs += milliseconds;
    if (status >= 400) ++value.errors;
}

inline Pairs metricsSnapshot() {
    const Metrics& value = metrics();
    Pairs out;
    out.push_back(std::make_pair(std::string("requests"),
                                 std::to_string(value.requests.load())));
    out.push_back(std::make_pair(std::string("errors"),
                                 std::to_string(value.errors.load())));
    out.push_back(std::make_pair(std::string("totalMs"),
                                 std::to_string(value.totalMs.load())));
    return out;
}

// ---------------------------------------------------------------------------
// mail.queue(): deterministic in-process spool (no background delivery worker)
// ---------------------------------------------------------------------------

struct MailQueue {
    std::mutex mutex;
    std::vector<Pairs> messages;
};

inline MailQueue& mailQueue() {
    static MailQueue queue;
    return queue;
}

inline bool enqueueMail(const Pairs& message) {
    MailQueue& queue = mailQueue();
    std::lock_guard<std::mutex> lock(queue.mutex);
    if (queue.messages.size() >= 10000) return false;
    queue.messages.push_back(message);
    return true;
}

inline std::string buildMimeBody(const std::string& body,
                                 const std::string& filename,
                                 const std::string& attachment) {
    static const char* table =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string encoded;
    for (std::size_t i = 0; i < attachment.size(); i += 3) {
        const unsigned int a = static_cast<unsigned char>(attachment[i]);
        const unsigned int b = i + 1 < attachment.size() ? static_cast<unsigned char>(attachment[i + 1]) : 0;
        const unsigned int c = i + 2 < attachment.size() ? static_cast<unsigned char>(attachment[i + 2]) : 0;
        const unsigned int value = (a << 16) | (b << 8) | c;
        encoded += table[(value >> 18) & 63];
        encoded += table[(value >> 12) & 63];
        encoded += i + 1 < attachment.size() ? table[(value >> 6) & 63] : '=';
        encoded += i + 2 < attachment.size() ? table[value & 63] : '=';
    }
    const std::string boundary = "----Apex3Boundary" + randomHex(12);
    std::string out = "--" + boundary + "\r\nContent-Type: text/plain; charset=utf-8\r\n\r\n";
    out += body + "\r\n--" + boundary + "\r\nContent-Type: application/octet-stream\r\n";
    out += "Content-Disposition: attachment; filename=\"" + filename + "\"\r\n";
    out += "Content-Transfer-Encoding: base64\r\n\r\n";
    for (std::size_t i = 0; i < encoded.size(); i += 76) {
        out += encoded.substr(i, 76);
        out += "\r\n";
    }
    out += "--" + boundary + "--\r\n";
    return out;
}

// ---------------------------------------------------------------------------
// HTTP retry wrapper (bounded, no unbounded sleeps)
// ---------------------------------------------------------------------------

inline HttpResponse requestWithRetry(const std::string& method,
                                      const std::string& url,
                                      const std::string& body,
                                      const std::string& headers,
                                      int attempts, int backoffMs) {
    if (attempts < 1) attempts = 1;
    if (attempts > 10) attempts = 10;
    if (backoffMs < 0) backoffMs = 0;
    if (backoffMs > 5000) backoffMs = 5000;
    HttpResponse last;
    for (int attempt = 0; attempt < attempts; ++attempt) {
        last = Http::request(method, url, body, headers);
        if (last.ok && (last.status < 500 && last.status != 429)) return last;
        if (attempt + 1 < attempts && backoffMs > 0)
            platform::sleepMs(backoffMs);
    }
    return last;
}

// ---------------------------------------------------------------------------
// Database convenience helpers
// ---------------------------------------------------------------------------

struct PageResult {
    long long total = 0;
    long long page = 1;
    long long perPage = 10;
    long long pages = 0;
    long long offset = 0;
    DbResult rows;
    std::string error;
};

inline bool paginate(DbConn* conn, const std::string& sql, long long page,
                     long long perPage, PageResult& out) {
    if (page < 1 || perPage < 1 || perPage > 1000) {
        out.error = "db.paginate() expects page >= 1 and perPage in 1..1000";
        return false;
    }
    out.page = page;
    out.perPage = perPage;
    out.offset = (page - 1) * perPage;
    const std::string countSql = "SELECT COUNT(*) AS n FROM (" + sql + ") AS __apex3_page";
    DbResult counted;
    if (!conn->queryPrepared(countSql, std::vector<DbParam>(), counted, out.error)) {
        if (out.error.empty()) out.error = "db.paginate() count query failed";
        return false;
    }
    if (counted.rows.empty() || counted.rows[0].values.empty()) {
        out.error = "db.paginate() count query returned no value";
        return false;
    }
    out.total = std::strtoll(counted.rows[0].values[0].c_str(), NULL, 10);
    out.pages = out.total == 0 ? 0 : (out.total + perPage - 1) / perPage;
    std::ostringstream paged;
    paged << sql << " LIMIT " << perPage << " OFFSET " << out.offset;
    if (!conn->queryPrepared(paged.str(), std::vector<DbParam>(), out.rows, out.error)) {
        if (out.error.empty()) out.error = "db.paginate() query failed";
        return false;
    }
    return true;
}

inline bool execMany(DbConn* conn, const std::string& sql,
                     const std::vector<std::vector<DbParam> >& batches,
                     std::string& error, long long& changed) {
    changed = 0;
    for (std::size_t i = 0; i < batches.size(); ++i) {
        if (!conn->execPrepared(sql, batches[i], &error)) {
            if (error.empty()) error = "db.execMany() statement failed";
            return false;
        }
        changed += conn->changes();
    }
    return true;
}

} // namespace apimore
} // namespace apex3

#endif // APEX3_COMMON_APIMOREUTILS_H
