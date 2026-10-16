#include "interp/Interpreter.h"

#include <cstdlib>
#include <cstring>
#include <ctime>
#include <sstream>
#include <vector>
#include <cctype>
#include <algorithm>
#include <cmath>

#include "common/Http.h"
#include "interp/Session.h"
#include "lexer/Lexer.h"
#include "parser/TemplateParser.h"
#include "server/ErrorPage.h"
#include "template/TemplateScanner.h"

namespace apex3 {

namespace {

bool isNumber(const Value& v) {
    return v.type == Value::Type::Int || v.type == Value::Type::Float;
}

double toDouble(const Value& v) {
    return v.type == Value::Type::Int ? static_cast<double>(v.integer) : v.number;
}

bool isTruthy(const Value& v) {
    switch (v.type) {
    case Value::Type::Nil: return false;
    case Value::Type::Bool: return v.boolean;
    case Value::Type::Int: return v.integer != 0;
    case Value::Type::Float: return v.number != 0.0;
    case Value::Type::String: return !v.text->empty();
    default: return true;
    }
}

bool valuesEqual(const Value& a, const Value& b) {
    if (a.type == Value::Type::Nil || b.type == Value::Type::Nil) {
        return a.type == Value::Type::Nil && b.type == Value::Type::Nil;
    }
    if (isNumber(a) && isNumber(b)) return toDouble(a) == toDouble(b);
    if (a.type != b.type) return false;
    switch (a.type) {
    case Value::Type::Bool: return a.boolean == b.boolean;
    case Value::Type::String: return *a.text == *b.text;
    case Value::Type::Array: return a.array == b.array;
    case Value::Type::Callable: return a.callable == b.callable;
    case Value::Type::Instance: return a.instance == b.instance;
    default: return false;
    }
}

std::string lowerAscii(const std::string& value) {
    std::string out = value;
    for (std::size_t i = 0; i < out.size(); ++i) {
        if (out[i] >= 'A' && out[i] <= 'Z') out[i] = static_cast<char>(out[i] + 32);
    }
    return out;
}

// Extracts one percent-decoded value from a raw query string ("a=1&b=2").
std::string queryLookup(const std::string& query, const std::string& key) {
    std::size_t pos = 0;
    while (pos <= query.size()) {
        std::size_t amp = query.find('&', pos);
        std::string pair = query.substr(pos, amp == std::string::npos
                                                 ? std::string::npos
                                                 : amp - pos);
        std::size_t eq = pair.find('=');
        std::string name = eq == std::string::npos ? pair : pair.substr(0, eq);
        if (urlDecode(name) == key) {
            return urlDecode(eq == std::string::npos ? std::string()
                                                     : pair.substr(eq + 1));
        }
        if (amp == std::string::npos) break;
        pos = amp + 1;
    }
    return std::string();
}

// Parses a Cookie header ("a=1; b=2") into a map.  (shared, interp/Session.h)

// Builds a Set-Cookie header value honouring the <session> settings
// (SameSite/Secure/HttpOnly + CRLF sanitization). maxAge < 0 => session cookie.
std::string buildSetCookie(const SessionSettings& settings,
                           const std::string& name, const std::string& value,
                           long long maxAge) {
    return session::buildSetCookie(name, value, maxAge, settings);
}

// Converts an Apex3 scalar into a SQLite bind parameter. Booleans bind as the
// integers 1/0; arrays, instances, callables and namespaces are not bindable
// and raise a runtime error that is byte-identical in both engines.
SqliteParam sqliteParamOf(Interpreter& interp, const Value& v,
                          const Span& span, const char* fname) {
    switch (v.type) {
    case Value::Type::Nil: return SqliteParam::makeNull();
    case Value::Type::Bool: return SqliteParam::makeInt(v.boolean ? 1 : 0);
    case Value::Type::Int: return SqliteParam::makeInt(v.integer);
    case Value::Type::Float: return SqliteParam::makeFloat(v.number);
    case Value::Type::String: return SqliteParam::makeText(*v.text);
    default: break;
    }
    interp.runtimeError(span, std::string(fname) +
                                  "() parameters must be scalar values");
    return SqliteParam::makeNull(); // unreachable (runtimeError is noreturn)
}

// Converts an Apex3 scalar into a generic Db bind parameter. Same conversion
// rules as sqliteParamOf (bool -> 1/0, nil -> NULL, non-scalars rejected) so
// the runtime error stays byte-identical in both engines.
DbParam dbParamOf(Interpreter& interp, const Value& v, const Span& span,
                  const char* fname) {
    switch (v.type) {
    case Value::Type::Nil: return DbParam::makeNull();
    case Value::Type::Bool: return DbParam::makeInt(v.boolean ? 1 : 0);
    case Value::Type::Int: return DbParam::makeInt(v.integer);
    case Value::Type::Float: return DbParam::makeFloat(v.number);
    case Value::Type::String: return DbParam::makeText(*v.text);
    default: break;
    }
    interp.runtimeError(span, std::string(fname) +
                                  "() parameters must be scalar values");
    return DbParam::makeNull(); // unreachable (runtimeError is noreturn)
}

// Shared implementation of the http.post/put/delete/request natives.
// `method` NULL means the verb comes from args[0] (http.request); argument
// positions and signature/type messages are derived from it so both engines
// stay byte-identical. Returns [status, body].
Value httpCall(Interpreter& interp, std::vector<Value>& args, const Span& span,
               const char* fname, const char* signature, const char* method,
               std::size_t minArgs, std::size_t maxArgs) {
    std::string name(fname);
    if (args.size() < minArgs || args.size() > maxArgs) {
        interp.runtimeError(span, signature);
    }
    std::size_t urlIndex = method ? 0 : 1; // http.request carries the verb in args[0]
    if (!method && args[0].type != Value::Type::String) {
        interp.runtimeError(span, name + "() expects a string method");
    }
    if (args[urlIndex].type != Value::Type::String) {
        interp.runtimeError(span, name + "() expects a string URL");
    }
    std::string body;
    std::size_t bodyIndex = urlIndex + 1;
    if (args.size() > bodyIndex) {
        if (args[bodyIndex].type != Value::Type::String) {
            interp.runtimeError(span, name + "() expects a string body");
        }
        body = *args[bodyIndex].text;
    }
    std::string headerLines;
    std::size_t headersIndex = bodyIndex + 1;
    if (args.size() > headersIndex) {
        if (args[headersIndex].type != Value::Type::Array) {
            interp.runtimeError(span, name + "() expects an array of header strings");
        }
        const std::vector<Value>& entries = *args[headersIndex].array;
        for (std::size_t i = 0; i < entries.size(); ++i) {
            if (entries[i].type != Value::Type::String) {
                interp.runtimeError(span, name + "() header entries must be strings");
            }
            if (i) headerLines += "\r\n";
            headerLines += *entries[i].text;
        }
    }
    std::string verb = method ? method : *args[0].text;
    HttpResponse response = Http::request(verb, *args[urlIndex].text, body, headerLines);
    if (!response.ok) {
        interp.runtimeError(span, name + "() request failed: " + response.error);
    }
    std::shared_ptr<std::vector<Value>> arr = std::make_shared<std::vector<Value>>();
    arr->push_back(Value::makeInt(response.status));
    arr->push_back(Value::makeString(response.body));
    return Value::makeArray(arr);
}

} // namespace

// ------------------------------------------------------------------- Callables

Value NativeFunction::call(Interpreter& interp, std::vector<Value>& args,
                           const Span& span) {
    if (fixedArity >= 0 && static_cast<int>(args.size()) != fixedArity) {
        interp.runtimeError(span, "'" + fname + "' " +
                                      std::to_string(fixedArity) +
                                      " expects " +
                                      std::to_string(args.size()) + " argument(s), got ");
    }
    return fn(interp, args, span);
}

Value UserFunction::call(Interpreter& interp, std::vector<Value>& args,
                         const Span& span) {
    return interp.invokeUser(*this, closure, args, span);
}

Value BoundMethod::call(Interpreter& interp, std::vector<Value>& args,
                        const Span& span) {
    std::shared_ptr<Env> env = std::make_shared<Env>();
    env->parent = method->closure;
    env->define("this", Value::makeInstance(instance));
    return interp.invokeUser(*method, env, args, span);
}

// ------------------------------------------------------------------ Interpreter

Interpreter::Interpreter(const Source& source, Diagnostics& diagnostics,
                         std::ostream& out,
                         const ImportResolver& importResolver,
                         const RequestData* request, const Config* config)
    : source_(source), diagnostics_(diagnostics), out_(out),
      importResolver_(importResolver) {
    if (config) {
        config_ = *config;
    } else {
        config_ = Config::defaults();
    }
    sessionSettings_ = config_.session;
    sessionSecret_ = config_.sessionSecret();
    globals_ = std::make_shared<Env>();
    env_ = globals_;
    if (request) {
        hasRequest_ = true;
        request_ = *request;
        // Parse cookies from the Cookie header.
        for (std::size_t i = 0; i < request_.headers.size(); ++i) {
            if (lowerAscii(request_.headers[i].first) == "cookie") {
                session::parseCookieHeader(request_.headers[i].second,
                                           request_.cookies);
            }
        }
        // Load the session from the cookie. With a signing secret configured
        // the payload must carry a valid HMAC, so a forged cookie is ignored
        // instead of being trusted.
        std::string cookie = session::cookieName(sessionSettings_);
        std::map<std::string, std::string>::const_iterator it =
            request_.cookies.find(cookie);
        if (it != request_.cookies.end()) {
            std::string payload;
            if (sessionSettings_.enabled &&
                session::verifySessionCookie(it->second, sessionSecret_,
                                             payload)) {
                session::deserializeSession(payload, request_.session);
            }
        }
    }

    defineNative("Write", 1, [](Interpreter& interp, std::vector<Value>& args,
                                const Span&) {
        interp.emitValue(args[0]);
        return Value::makeNil();
    });
    defineNative("esc", 1, [](Interpreter& interp, std::vector<Value>& args,
                              const Span&) {
        return Value::makeString(server::htmlEscape(interp.stringify(args[0])));
    });
    defineNative("str", 1, [](Interpreter& interp, std::vector<Value>& args,
                              const Span&) {
        return Value::makeString(interp.stringify(args[0]));
    });
    defineNative("len", 1, [](Interpreter& interp, std::vector<Value>& args,
                              const Span& span) {
        const Value& v = args[0];
        if (v.type == Value::Type::Array) {
            return Value::makeInt(static_cast<long long>(v.array->size()));
        }
        if (v.type == Value::Type::String) {
            return Value::makeInt(static_cast<long long>(v.text->size()));
        }
        interp.runtimeError(span, "len() expects an array or a string");
        return Value::makeNil();
    });
    defineNative("int", 1, [](Interpreter& interp, std::vector<Value>& args,
                              const Span& span) {
        const Value& v = args[0];
        if (v.type == Value::Type::Int) return v;
        if (v.type == Value::Type::Float) {
            return Value::makeInt(static_cast<long long>(v.number));
        }
        if (v.type == Value::Type::Bool) {
            return Value::makeInt(v.boolean ? 1 : 0);
        }
        if (v.type == Value::Type::String) {
            return Value::makeInt(std::strtoll(v.text->c_str(), NULL, 10));
        }
        interp.runtimeError(span, "int() cannot convert this value");
        return Value::makeNil();
    });
    defineNative("now", 0, [](Interpreter&, std::vector<Value>&, const Span&) {
        std::time_t t = std::time(NULL);
        std::tm* local = std::localtime(&t);
        char buffer[32];
        buffer[0] = '\0';
        if (local) {
            std::strftime(buffer, sizeof(buffer), "%Y-%m-%d %H:%M:%S", local);
        }
        return Value::makeString(buffer);
    });
    defineNative("gc", 0, [](Interpreter&, std::vector<Value>&, const Span&) {
        return Value::makeInt(0);
    });

    // --- request access (server context; empty results outside a request) ---
    defineNative("header", 1, [](Interpreter& interp, std::vector<Value>& args,
                                 const Span& span) {
        if (args[0].type != Value::Type::String) {
            interp.runtimeError(span, "header() expects a string");
        }
        std::string wanted = lowerAscii(*args[0].text);
        const RequestData& req = interp.requestData();
        for (std::size_t i = 0; i < req.headers.size(); ++i) {
            if (lowerAscii(req.headers[i].first) == wanted) {
                return Value::makeString(req.headers[i].second);
            }
        }
        return Value::makeString(std::string());
    });
    defineNative("query", 1, [](Interpreter& interp, std::vector<Value>& args,
                                const Span& span) {
        if (args[0].type != Value::Type::String) {
            interp.runtimeError(span, "query() expects a string");
        }
        return Value::makeString(queryLookup(interp.requestData().query,
                                             *args[0].text));
    });
    defineNative("body", 0, [](Interpreter& interp, std::vector<Value>&, const Span&) {
        return Value::makeString(interp.requestData().body);
    });

    // --- response control ---
    defineNative("status", 1, [](Interpreter& interp, std::vector<Value>& args,
                                 const Span& span) {
        if (args[0].type != Value::Type::Int) {
            interp.runtimeError(span, "status() expects an integer");
        }
        interp.setResponseStatus(static_cast<int>(args[0].integer));
        return Value::makeNil();
    });
    defineNative("setHeader", 2, [](Interpreter& interp, std::vector<Value>& args,
                                    const Span& span) {
        if (args[0].type != Value::Type::String ||
            args[1].type != Value::Type::String) {
            interp.runtimeError(span, "setHeader() expects two strings");
        }
        interp.setResponseHeader(*args[0].text, *args[1].text);
        return Value::makeNil();
    });
    // --- cookie access ---
    defineNative("cookie", 1, [](Interpreter& interp, std::vector<Value>& args,
                                 const Span& span) {
        if (args[0].type != Value::Type::String) {
            interp.runtimeError(span, "cookie() expects a string");
        }
        const RequestData& req = interp.requestData();
        std::map<std::string, std::string>::const_iterator it =
            req.cookies.find(*args[0].text);
        if (it != req.cookies.end()) return Value::makeString(it->second);
        return Value::makeString(std::string());
    });
    defineNative("setCookie", -1, [](Interpreter& interp, std::vector<Value>& args,
                                     const Span& span) {
        if (args.size() < 2 || args.size() > 3) {
            interp.runtimeError(span,
                                "setCookie(name, value [, maxAge]) has an invalid signature");
        }
        if (args[0].type != Value::Type::String ||
            args[1].type != Value::Type::String) {
            interp.runtimeError(span, "setCookie() expects two strings");
        }
        long long maxAge = -1;
        if (args.size() == 3) {
            if (args[2].type != Value::Type::Int) {
                interp.runtimeError(span, "setCookie() third argument must be an integer");
            }
            maxAge = args[2].integer;
        }
        interp.appendResponseHeader(
            "Set-Cookie",
            buildSetCookie(interp.sessionSettings(), *args[0].text,
                           *args[1].text, maxAge));
        return Value::makeNil();
    });
    // --- session access ---
    defineNative("session", 1, [](Interpreter& interp, std::vector<Value>& args,
                                  const Span& span) {
        if (args[0].type != Value::Type::String) {
            interp.runtimeError(span, "session() expects a string");
        }
        const RequestData& req = interp.requestData();
        std::map<std::string, std::string>::const_iterator it =
            req.session.find(*args[0].text);
        if (it != req.session.end()) return Value::makeString(it->second);
        return Value::makeString(std::string());
    });
    defineNative("setSession", 2, [](Interpreter& interp, std::vector<Value>& args,
                                     const Span& span) {
        if (args[0].type != Value::Type::String ||
            args[1].type != Value::Type::String) {
            interp.runtimeError(span, "setSession() expects two strings");
        }
        interp.mutableRequestData().session[*args[0].text] = *args[1].text;
        interp.mutableRequestData().sessionDirty = true;
        return Value::makeNil();
    });
    defineNative("destroySession", 0,
                 [](Interpreter& interp, std::vector<Value>&, const Span&) {
                     interp.mutableRequestData().session.clear();
                     interp.mutableRequestData().sessionDirty = true;
                     interp.appendResponseHeader(
                         "Set-Cookie",
                         buildSetCookie(interp.sessionSettings(),
                                        session::cookieName(
                                            interp.sessionSettings()),
                                        std::string(), 0));
                     return Value::makeNil();
                 });
    defineNative("redirect", -1, [](Interpreter& interp, std::vector<Value>& args,
                                    const Span& span) {
        if (args.empty() || args.size() > 2) {
            interp.runtimeError(span, "redirect(url [, status]) has an invalid signature");
        }
        if (args[0].type != Value::Type::String) {
            interp.runtimeError(span, "redirect() expects a string");
        }
        int code = 302;
        if (args.size() == 2) {
            if (args[1].type != Value::Type::Int) {
                interp.runtimeError(span, "redirect() second argument must be an integer");
            }
            code = static_cast<int>(args[1].integer);
        }
        interp.setResponseStatus(code);
        interp.setResponseHeader("Location", *args[0].text);
        return Value::makeNil();
    });

    installApex3Namespace();
    installStringNamespace();
    installArrayNamespace();
    installMathNamespace();
    installTimeNamespace();
    installJsonNamespace();
    installHttpNamespace();
    installSqliteNamespace();
    installDbNamespace();
    if (hasRequest_) installRequestGlobals();

}

void Interpreter::installApex3Namespace() {
    std::shared_ptr<Namespace> ns = std::make_shared<Namespace>();
    ns->name = "Apex3";
    std::shared_ptr<NativeFunction> info = std::make_shared<NativeFunction>();
    info->fname = "Info";
    info->fixedArity = -1;
    info->fn = [](Interpreter& interp, std::vector<Value>& args,
                  const Span& span) -> Value {
        if (args.size() > 1) {
            interp.runtimeError(span, "Info() expects zero or one argument");
        }
        std::vector<server::InfoRow> rows = server::collectInfoRows(
            "tree", interp.hasRequest(), interp.requestData().method,
            interp.requestData().path,
            static_cast<long long>(interp.diagnostics_.errorCount()));
        if (args.size() == 1) {
            std::string key = args[0].type == Value::Type::String
                                  ? *args[0].text
                                  : interp.stringify(args[0]);
            for (std::size_t i = 0; i < rows.size(); ++i) {
                if (rows[i].key == key) {
                    if (key == "uptime" || key == "errors") {
                        return Value::makeInt(
                            std::strtoll(rows[i].value.c_str(), NULL, 10));
                    }
                    return Value::makeString(rows[i].value);
                }
            }
            return Value::makeNil();
        }
        std::shared_ptr<std::vector<Value>> array =
            std::make_shared<std::vector<Value>>();
        for (std::size_t i = 0; i < rows.size(); ++i) {
            std::shared_ptr<std::vector<Value>> pair =
                std::make_shared<std::vector<Value>>();
            pair->push_back(Value::makeString(rows[i].key));
            pair->push_back(Value::makeString(rows[i].value));
            array->push_back(Value::makeArray(pair));
        }
        Value result = Value::makeArray(array);
        result.pageData = true;
        return result;
    };
    ns->members["Info"] = Value::makeCallable(info);
    globals_->define("Apex3", Value::makeNamespace(ns));
}

void Interpreter::installStringNamespace() {
    std::shared_ptr<Namespace> ns = std::make_shared<Namespace>();
    ns->name = "string";
    auto add = [&](const std::string& name, int arity, NativeFn fn) {
        std::shared_ptr<NativeFunction> nf = std::make_shared<NativeFunction>();
        nf->fname = name;
        nf->fixedArity = arity;
        nf->fn = fn;
        ns->members[name] = Value::makeCallable(nf);
    };
    add("upper", 1, [](Interpreter& interp, std::vector<Value>& args, const Span& span) -> Value {
        if (args[0].type != Value::Type::String) interp.runtimeError(span, "string.upper() expects a string");
        std::string t = *args[0].text;
        for (char& c : t) if (c >= 'a' && c <= 'z') c -= 32;
        return Value::makeString(t);
    });
    add("lower", 1, [](Interpreter& interp, std::vector<Value>& args, const Span& span) -> Value {
        if (args[0].type != Value::Type::String) interp.runtimeError(span, "string.lower() expects a string");
        std::string t = *args[0].text;
        for (char& c : t) if (c >= 'A' && c <= 'Z') c += 32;
        return Value::makeString(t);
    });
    add("trim", 1, [](Interpreter& interp, std::vector<Value>& args, const Span& span) -> Value {
        if (args[0].type != Value::Type::String) interp.runtimeError(span, "string.trim() expects a string");
        const std::string& t = *args[0].text;
        size_t l = 0, r = t.size();
        while (l < r && std::isspace((unsigned char)t[l])) l++;
        while (r > l && std::isspace((unsigned char)t[r - 1])) r--;
        return Value::makeString(t.substr(l, r - l));
    });
    add("split", 2, [](Interpreter& interp, std::vector<Value>& args, const Span& span) -> Value {
        if (args[0].type != Value::Type::String) interp.runtimeError(span, "string.split() expects a string");
        if (args[1].type != Value::Type::String) interp.runtimeError(span, "string.split() expects a string");
        const std::string& text = *args[0].text;
        const std::string& sep = *args[1].text;
        if (sep.empty()) interp.runtimeError(span, "string.split() separator cannot be empty");
        std::shared_ptr<std::vector<Value>> arr = std::make_shared<std::vector<Value>>();
        size_t start = 0;
        for (;;) {
            size_t at = text.find(sep, start);
            if (at == std::string::npos) {
                arr->push_back(Value::makeString(text.substr(start)));
                break;
            }
            arr->push_back(Value::makeString(text.substr(start, at - start)));
            start = at + sep.size();
        }
        return Value::makeArray(arr);
    });
    add("replace", 3, [](Interpreter& interp, std::vector<Value>& args, const Span& span) -> Value {
        if (args[0].type != Value::Type::String || args[1].type != Value::Type::String || args[2].type != Value::Type::String)
            interp.runtimeError(span, "string.replace() expects strings");
        std::string text = *args[0].text;
        const std::string& from = *args[1].text;
        const std::string& to = *args[2].text;
        if (from.empty()) return Value::makeString(text);
        std::string out; size_t pos = 0;
        for (;;) {
            size_t at = text.find(from, pos);
            if (at == std::string::npos) { out += text.substr(pos); break; }
            out += text.substr(pos, at-pos); out += to; pos = at+from.size();
        }
        return Value::makeString(out);
    });
    add("contains", 2, [](Interpreter& interp, std::vector<Value>& args, const Span& span) -> Value {
        if (args[0].type != Value::Type::String || args[1].type != Value::Type::String)
            interp.runtimeError(span, "string.contains() expects strings");
        return Value::makeBool(args[0].text->find(*args[1].text) != std::string::npos);
    });
    add("indexOf", 2, [](Interpreter& interp, std::vector<Value>& args, const Span& span) -> Value {
        if (args[0].type != Value::Type::String || args[1].type != Value::Type::String)
            interp.runtimeError(span, "string.indexOf() expects strings");
        size_t at = args[0].text->find(*args[1].text);
        return Value::makeInt(at == std::string::npos ? -1 : (long long)at);
    });
    add("startsWith", 2, [](Interpreter& interp, std::vector<Value>& args, const Span& span) -> Value {
        if (args[0].type != Value::Type::String || args[1].type != Value::Type::String)
            interp.runtimeError(span, "string.startsWith() expects strings");
        const std::string& t = *args[0].text;
        const std::string& p = *args[1].text;
        return Value::makeBool(t.size() >= p.size() && t.compare(0, p.size(), p) == 0);
    });
    add("endsWith", 2, [](Interpreter& interp, std::vector<Value>& args, const Span& span) -> Value {
        if (args[0].type != Value::Type::String || args[1].type != Value::Type::String)
            interp.runtimeError(span, "string.endsWith() expects strings");
        const std::string& t = *args[0].text;
        const std::string& s = *args[1].text;
        return Value::makeBool(t.size() >= s.size() &&
                                t.compare(t.size() - s.size(), s.size(), s) == 0);
    });
    add("join", 2, [](Interpreter& interp, std::vector<Value>& args, const Span& span) -> Value {
        if (args[0].type != Value::Type::Array) interp.runtimeError(span, "string.join() expects an array");
        if (args[1].type != Value::Type::String) interp.runtimeError(span, "string.join() expects a string");
        const std::string& sep = *args[1].text;
        std::string out;
        const std::vector<Value>& arr = *args[0].array;
        for (std::size_t i = 0; i < arr.size(); ++i) {
            if (i) out += sep;
            out += interp.stringify(arr[i]);
        }
        return Value::makeString(out);
    });
    add("slice", -1, [](Interpreter& interp, std::vector<Value>& args, const Span& span) -> Value {
        int argc = static_cast<int>(args.size());
        if (argc < 2 || argc > 3) {
            interp.runtimeError(span, "string.slice(s, start [, len]) has an invalid signature");
        }
        if (args[0].type != Value::Type::String) interp.runtimeError(span, "string.slice() expects a string");
        if (args[1].type != Value::Type::Int) interp.runtimeError(span, "string.slice() start must be an integer");
        const std::string& text = *args[0].text;
        long long size = static_cast<long long>(text.size());
        long long start = args[1].integer;
        if (start < 0) start = size + start;
        if (start < 0) start = 0;
        if (start > size) start = size;
        long long length = -1;
        if (argc == 3) {
            if (args[2].type != Value::Type::Int) interp.runtimeError(span, "string.slice() length must be an integer");
            length = args[2].integer;
        }
        long long end = length < 0 ? size : start + length;
        if (end > size) end = size;
        if (end < start) end = start;
        return Value::makeString(text.substr(static_cast<std::size_t>(start),
                                             static_cast<std::size_t>(end - start)));
    });
    add("repeat", 2, [](Interpreter& interp, std::vector<Value>& args, const Span& span) -> Value {
        if (args[0].type != Value::Type::String) interp.runtimeError(span, "string.repeat() expects a string");
        if (args[1].type != Value::Type::Int) interp.runtimeError(span, "string.repeat() count must be an integer");
        long long count = args[1].integer;
        if (count < 0) interp.runtimeError(span, "string.repeat() cannot be negative");
        std::string out;
        for (long long i = 0; i < count; ++i) out += *args[0].text;
        return Value::makeString(out);
    });
    add("padLeft", -1, [](Interpreter& interp, std::vector<Value>& args, const Span& span) -> Value {
        int argc = static_cast<int>(args.size());
        if (argc < 2 || argc > 3) {
            interp.runtimeError(span, "string.padLeft(s, len [, fill]) has an invalid signature");
        }
        if (args[0].type != Value::Type::String) interp.runtimeError(span, "string.padLeft() expects a string");
        if (args[1].type != Value::Type::Int) interp.runtimeError(span, "string.padLeft() length must be an integer");
        std::string text = *args[0].text;
        std::string fill = argc == 3 && args[2].type == Value::Type::String
                               ? *args[2].text : std::string(" ");
        if (fill.empty()) interp.runtimeError(span, "string.padLeft() fill cannot be empty");
        long long target = args[1].integer;
        while (static_cast<long long>(text.size()) < target) text = fill + text;
        return Value::makeString(text);
    });
    add("padRight", -1, [](Interpreter& interp, std::vector<Value>& args, const Span& span) -> Value {
        int argc = static_cast<int>(args.size());
        if (argc < 2 || argc > 3) {
            interp.runtimeError(span, "string.padRight(s, len [, fill]) has an invalid signature");
        }
        if (args[0].type != Value::Type::String) interp.runtimeError(span, "string.padRight() expects a string");
        if (args[1].type != Value::Type::Int) interp.runtimeError(span, "string.padRight() length must be an integer");
        std::string text = *args[0].text;
        std::string fill = argc == 3 && args[2].type == Value::Type::String
                               ? *args[2].text : std::string(" ");
        if (fill.empty()) interp.runtimeError(span, "string.padRight() fill cannot be empty");
        long long target = args[1].integer;
        while (static_cast<long long>(text.size()) < target) text += fill;
        return Value::makeString(text);
    });
    add("toInt", 1, [](Interpreter& interp, std::vector<Value>& args, const Span& span) -> Value {
        if (args[0].type != Value::Type::String) interp.runtimeError(span, "string.toInt() expects a string");
        return Value::makeInt(std::strtoll(args[0].text->c_str(), NULL, 10));
    });
    add("toFloat", 1, [](Interpreter& interp, std::vector<Value>& args, const Span& span) -> Value {
        if (args[0].type != Value::Type::String) interp.runtimeError(span, "string.toFloat() expects a string");
        return Value::makeFloat(std::strtod(args[0].text->c_str(), NULL));
    });
    globals_->define("string", Value::makeNamespace(ns));
}

void Interpreter::installArrayNamespace() {
    std::shared_ptr<Namespace> ns = std::make_shared<Namespace>();
    ns->name = "array";
    auto add = [&](const std::string& name, int arity, NativeFn fn) {
        std::shared_ptr<NativeFunction> nf = std::make_shared<NativeFunction>();
        nf->fname = name;
        nf->fixedArity = arity;
        nf->fn = fn;
        ns->members[name] = Value::makeCallable(nf);
    };
    add("push", 2, [](Interpreter& interp, std::vector<Value>& args, const Span& span) -> Value {
        if (args[0].type != Value::Type::Array) interp.runtimeError(span, "array.push() expects an array");
        args[0].array->push_back(args[1]);
        return args[0];
    });
    add("pop", 1, [](Interpreter& interp, std::vector<Value>& args, const Span& span) -> Value {
        if (args[0].type != Value::Type::Array) interp.runtimeError(span, "array.pop() expects an array");
        if (args[0].array->empty()) interp.runtimeError(span, "array.pop() cannot be empty");
        Value v = args[0].array->back();
        args[0].array->pop_back();
        return v;
    });
    add("insert", 3, [](Interpreter& interp, std::vector<Value>& args, const Span& span) -> Value {
        if (args[0].type != Value::Type::Array) interp.runtimeError(span, "array.insert() expects an array");
        if (args[1].type != Value::Type::Int) interp.runtimeError(span, "array.insert() index must be an integer");
        long long index = args[1].integer;
        if (index < 0) interp.runtimeError(span, "array.insert() negative index");
        if (static_cast<std::size_t>(index) > args[0].array->size()) {
            args[0].array->resize(static_cast<std::size_t>(index) + 1);
        }
        args[0].array->insert(args[0].array->begin() + static_cast<std::ptrdiff_t>(index), args[2]);
        return args[0];
    });
    add("remove", 2, [](Interpreter& interp, std::vector<Value>& args, const Span& span) -> Value {
        if (args[0].type != Value::Type::Array) interp.runtimeError(span, "array.remove() expects an array");
        if (args[1].type != Value::Type::Int) interp.runtimeError(span, "array.remove() index must be an integer");
        long long index = args[1].integer;
        if (index < 0) interp.runtimeError(span, "array.remove() negative index");
        if (static_cast<std::size_t>(index) >= args[0].array->size()) {
            interp.runtimeError(span, "array.remove() index out of bounds");
        }
        Value v = (*args[0].array)[static_cast<std::size_t>(index)];
        args[0].array->erase(args[0].array->begin() + static_cast<std::ptrdiff_t>(index));
        return v;
    });
    add("indexOf", 2, [](Interpreter& interp, std::vector<Value>& args, const Span& span) -> Value {
        if (args[0].type != Value::Type::Array) interp.runtimeError(span, "array.indexOf() expects an array");
        for (std::size_t i = 0; i < args[0].array->size(); ++i) {
            if (valuesEqual((*args[0].array)[i], args[1])) return Value::makeInt(static_cast<long long>(i));
        }
        return Value::makeInt(-1);
    });
    add("contains", 2, [](Interpreter& interp, std::vector<Value>& args, const Span& span) -> Value {
        if (args[0].type != Value::Type::Array) interp.runtimeError(span, "array.contains() expects an array");
        for (std::size_t i = 0; i < args[0].array->size(); ++i) {
            if (valuesEqual((*args[0].array)[i], args[1])) return Value::makeBool(true);
        }
        return Value::makeBool(false);
    });
    add("sort", 1, [](Interpreter& interp, std::vector<Value>& args, const Span& span) -> Value {
        if (args[0].type != Value::Type::Array) interp.runtimeError(span, "array.sort() expects an array");
        bool strings = false, numbers = false;
        for (const Value& item : *args[0].array) {
            if (item.type == Value::Type::String) strings = true;
            else if (isNumber(item)) numbers = true;
            else interp.runtimeError(span, "array.sort() only accepts numbers or strings");
        }
        if (strings && numbers) interp.runtimeError(span, "array.sort() cannot sort mixed types");
        std::vector<Value>& arr = *args[0].array;
        if (strings) {
            std::sort(arr.begin(), arr.end(), [](const Value& a, const Value& b) {
                return *a.text < *b.text;
            });
        } else {
            std::sort(arr.begin(), arr.end(), [](const Value& a, const Value& b) {
                return toDouble(a) < toDouble(b);
            });
        }
        return args[0];
    });
    add("reverse", 1, [](Interpreter& interp, std::vector<Value>& args, const Span& span) -> Value {
        if (args[0].type != Value::Type::Array) interp.runtimeError(span, "array.reverse() expects an array");
        std::reverse(args[0].array->begin(), args[0].array->end());
        return args[0];
    });
    add("slice", -1, [](Interpreter& interp, std::vector<Value>& args, const Span& span) -> Value {
        int argc = static_cast<int>(args.size());
        if (argc < 2 || argc > 3) {
            interp.runtimeError(span, "array.slice(a, start [, len]) has an invalid signature");
        }
        if (args[0].type != Value::Type::Array) interp.runtimeError(span, "array.slice() expects an array");
        if (args[1].type != Value::Type::Int) interp.runtimeError(span, "array.slice() start must be an integer");
        long long size = static_cast<long long>(args[0].array->size());
        long long start = args[1].integer;
        if (start < 0) start = size + start;
        if (start < 0) start = 0;
        if (start > size) start = size;
        long long length = -1;
        if (argc == 3) {
            if (args[2].type != Value::Type::Int) interp.runtimeError(span, "array.slice() length must be an integer");
            length = args[2].integer;
        }
        long long end = length < 0 ? size : start + length;
        if (end > size) end = size;
        if (end < start) end = start;
        std::shared_ptr<std::vector<Value>> out = std::make_shared<std::vector<Value>>();
        for (long long i = start; i < end; ++i) out->push_back((*args[0].array)[static_cast<std::size_t>(i)]);
        return Value::makeArray(out);
    });
    add("concat", 2, [](Interpreter& interp, std::vector<Value>& args, const Span& span) -> Value {
        if (args[0].type != Value::Type::Array || args[1].type != Value::Type::Array)
            interp.runtimeError(span, "array.concat() expects arrays");
        std::shared_ptr<std::vector<Value>> out = std::make_shared<std::vector<Value>>();
        out->reserve(args[0].array->size() + args[1].array->size());
        for (const Value& v : *args[0].array) out->push_back(v);
        for (const Value& v : *args[1].array) out->push_back(v);
        return Value::makeArray(out);
    });
    add("clear", 1, [](Interpreter& interp, std::vector<Value>& args, const Span& span) -> Value {
        if (args[0].type != Value::Type::Array) interp.runtimeError(span, "array.clear() expects an array");
        args[0].array->clear();
        return args[0];
    });
    globals_->define("array", Value::makeNamespace(ns));
}

void Interpreter::installMathNamespace() {
    std::shared_ptr<Namespace> ns = std::make_shared<Namespace>();
    ns->name = "math";
    auto add = [&](const std::string& name, int arity, NativeFn fn) {
        std::shared_ptr<NativeFunction> nf = std::make_shared<NativeFunction>();
        nf->fname = name;
        nf->fixedArity = arity;
        nf->fn = fn;
        ns->members[name] = Value::makeCallable(nf);
    };
    add("abs", 1, [](Interpreter&, std::vector<Value>& args, const Span&) -> Value {
        if (args[0].type == Value::Type::Int) {
            long long v = args[0].integer;
            return Value::makeInt(v < 0 ? -v : v);
        }
        return Value::makeFloat(std::fabs(toDouble(args[0])));
    });
    add("floor", 1, [](Interpreter&, std::vector<Value>& args, const Span&) -> Value {
        return Value::makeInt(static_cast<long long>(std::floor(toDouble(args[0]))));
    });
    add("ceil", 1, [](Interpreter&, std::vector<Value>& args, const Span&) -> Value {
        return Value::makeInt(static_cast<long long>(std::ceil(toDouble(args[0]))));
    });
    add("round", 1, [](Interpreter&, std::vector<Value>& args, const Span&) -> Value {
        return Value::makeInt(static_cast<long long>(std::round(toDouble(args[0]))));
    });
    add("trunc", 1, [](Interpreter&, std::vector<Value>& args, const Span&) -> Value {
        return Value::makeInt(static_cast<long long>(std::trunc(toDouble(args[0]))));
    });
    add("sign", 1, [](Interpreter&, std::vector<Value>& args, const Span&) -> Value {
        double v = toDouble(args[0]);
        return Value::makeInt(v > 0 ? 1 : (v < 0 ? -1 : 0));
    });
    add("min", -1, [](Interpreter& interp, std::vector<Value>& args, const Span& span) -> Value {
        if (args.empty()) interp.runtimeError(span, "math.min() expects at least one value");
        double best = toDouble(args[0]);
        bool allInt = args[0].type == Value::Type::Int;
        for (std::size_t i = 1; i < args.size(); ++i) {
            if (args[i].type != Value::Type::Int) allInt = false;
            double v = toDouble(args[i]);
            if (v < best) best = v;
        }
        if (allInt) {
            long long bestInt = args[0].integer;
            for (std::size_t i = 1; i < args.size(); ++i) {
                if (args[i].integer < bestInt) bestInt = args[i].integer;
            }
            return Value::makeInt(bestInt);
        }
        return Value::makeFloat(best);
    });
    add("max", -1, [](Interpreter& interp, std::vector<Value>& args, const Span& span) -> Value {
        if (args.empty()) interp.runtimeError(span, "math.max() expects at least one value");
        double best = toDouble(args[0]);
        bool allInt = args[0].type == Value::Type::Int;
        for (std::size_t i = 1; i < args.size(); ++i) {
            if (args[i].type != Value::Type::Int) allInt = false;
            double v = toDouble(args[i]);
            if (v > best) best = v;
        }
        if (allInt) {
            long long bestInt = args[0].integer;
            for (std::size_t i = 1; i < args.size(); ++i) {
                if (args[i].integer > bestInt) bestInt = args[i].integer;
            }
            return Value::makeInt(bestInt);
        }
        return Value::makeFloat(best);
    });
    add("pow", 2, [](Interpreter&, std::vector<Value>& args, const Span&) -> Value {
        return Value::makeFloat(std::pow(toDouble(args[0]), toDouble(args[1])));
    });
    add("sqrt", 1, [](Interpreter& interp, std::vector<Value>& args, const Span& span) -> Value {
        double v = toDouble(args[0]);
        if (v < 0) interp.runtimeError(span, "math.sqrt() cannot be negative");
        return Value::makeFloat(std::sqrt(v));
    });
    add("random", 0, [](Interpreter&, std::vector<Value>&, const Span&) -> Value {
        static bool seeded = false;
        if (!seeded) {
            std::srand(static_cast<unsigned int>(std::time(NULL)));
            seeded = true;
        }
        return Value::makeFloat(static_cast<double>(std::rand()) / static_cast<double>(RAND_MAX));
    });
    globals_->define("math", Value::makeNamespace(ns));
}

void Interpreter::installTimeNamespace() {
    std::shared_ptr<Namespace> ns = std::make_shared<Namespace>();
    ns->name = "time";
    auto add = [&](const std::string& name, int arity, NativeFn fn) {
        std::shared_ptr<NativeFunction> nf = std::make_shared<NativeFunction>();
        nf->fname = name;
        nf->fixedArity = arity;
        nf->fn = fn;
        ns->members[name] = Value::makeCallable(nf);
    };
    add("now", 0, [](Interpreter&, std::vector<Value>&, const Span&) -> Value {
        std::time_t t = std::time(NULL);
        std::tm* local = std::localtime(&t);
        char buffer[32]; buffer[0] = '\0';
        if (local) std::strftime(buffer, sizeof(buffer), "%Y-%m-%d %H:%M:%S", local);
        return Value::makeString(buffer);
    });
    add("today", 0, [](Interpreter&, std::vector<Value>&, const Span&) -> Value {
        std::time_t t = std::time(NULL);
        std::tm* local = std::localtime(&t);
        char buffer[16]; buffer[0] = '\0';
        if (local) std::strftime(buffer, sizeof(buffer), "%Y-%m-%d", local);
        return Value::makeString(buffer);
    });
    add("epoch", 0, [](Interpreter&, std::vector<Value>&, const Span&) -> Value {
        return Value::makeInt(static_cast<long long>(std::time(NULL)));
    });
    add("format", -1, [](Interpreter& interp, std::vector<Value>& args, const Span& span) -> Value {
        int argc = static_cast<int>(args.size());
        if (argc < 1 || argc > 2) interp.runtimeError(span, "time.format(ts [, fmt]) has an invalid signature");
        if (args[0].type != Value::Type::Int) interp.runtimeError(span, "time.format() timestamp must be an integer");
        std::string format = "%Y-%m-%d %H:%M:%S";
        if (argc == 2 && args[1].type == Value::Type::String) format = *args[1].text;
        std::time_t t = static_cast<std::time_t>(args[0].integer);
        std::tm* local = std::localtime(&t);
        if (!local) interp.runtimeError(span, "time.format() could not resolve time");
        std::vector<char> buffer(128);
        if (std::strftime(buffer.data(), buffer.size(), format.c_str(), local) == 0) {
            interp.runtimeError(span, "time.format() invalid output or format");
        }
        return Value::makeString(buffer.data());
    });
    add("parse", -1, [](Interpreter& interp, std::vector<Value>& args, const Span& span) -> Value {
        int argc = static_cast<int>(args.size());
        if (argc < 1 || argc > 2) interp.runtimeError(span, "time.parse(text [, fmt]) has an invalid signature");
        if (args[0].type != Value::Type::String) interp.runtimeError(span, "time.parse() expects a string");
        const std::string& text = *args[0].text;
        std::string format = "%Y-%m-%d %H:%M:%S";
        if (argc == 2 && args[1].type == Value::Type::String) format = *args[1].text;
        std::tm parsed;
        std::memset(&parsed, 0, sizeof(parsed));
        parsed.tm_isdst = -1;
        std::size_t ti = 0, fi = 0;
        while (fi < format.size()) {
            if (format[fi] == '%' && fi + 1 < format.size()) {
                char code = format[fi + 1];
                fi += 2;
                int digits = code == 'Y' ? 4 : 2;
                long long value = 0; int read = 0;
                while (read < digits && ti < text.size() && text[ti] >= '0' && text[ti] <= '9') {
                    value = value * 10 + (text[ti] - '0'); ++ti; ++read;
                }
                if (read != digits) interp.runtimeError(span, "time.parse() could not parse text");
                switch (code) {
                case 'Y': parsed.tm_year = static_cast<int>(value) - 1900; break;
                case 'm': parsed.tm_mon = static_cast<int>(value) - 1; break;
                case 'd': parsed.tm_mday = static_cast<int>(value); break;
                case 'H': parsed.tm_hour = static_cast<int>(value); break;
                case 'M': parsed.tm_min = static_cast<int>(value); break;
                case 'S': parsed.tm_sec = static_cast<int>(value); break;
                default: interp.runtimeError(span, "time.parse() unknown format");
                }
                continue;
            }
            if (ti >= text.size() || text[ti] != format[fi]) interp.runtimeError(span, "time.parse() could not parse text");
            ++ti; ++fi;
        }
        if (ti != text.size()) interp.runtimeError(span, "time.parse() could not parse text");
        std::time_t result = std::mktime(&parsed);
        if (result == static_cast<std::time_t>(-1)) interp.runtimeError(span, "time.parse() could not parse text");
        return Value::makeInt(static_cast<long long>(result));
    });
    globals_->define("time", Value::makeNamespace(ns));
}

void Interpreter::installJsonNamespace() {
    std::shared_ptr<Namespace> ns = std::make_shared<Namespace>();
    ns->name = "json";
    auto add = [&](const std::string& name, int arity, NativeFn fn) {
        std::shared_ptr<NativeFunction> nf = std::make_shared<NativeFunction>();
        nf->fname = name;
        nf->fixedArity = arity;
        nf->fn = fn;
        ns->members[name] = Value::makeCallable(nf);
    };
    add("stringify", 1, [](Interpreter& interp, std::vector<Value>& args, const Span& span) -> Value {
        std::string out;
        std::function<void(const Value&, int)> emit = [&](const Value& v, int depth) {
            if (depth > 64) interp.runtimeError(span, "json.stringify() too deep");
            switch (v.type) {
            case Value::Type::Nil: out += "null"; return;
            case Value::Type::Bool: out += v.boolean ? "true" : "false"; return;
            case Value::Type::Int: out += std::to_string(v.integer); return;
            case Value::Type::Float: {
                if (!std::isfinite(v.number)) { out += "null"; return; }
                std::ostringstream stream; stream << v.number; out += stream.str(); return;
            }
            case Value::Type::String: {
                out += '"';
                for (char c : *v.text) {
                    switch (c) {
                    case '"': out += "\\\""; break;
                    case '\\': out += "\\\\"; break;
                    case '\b': out += "\\b"; break;
                    case '\f': out += "\\f"; break;
                    case '\n': out += "\\n"; break;
                    case '\r': out += "\\r"; break;
                    case '\t': out += "\\t"; break;
                    default: out += c;
                    }
                }
                out += '"'; return;
            }
            case Value::Type::Array: {
                out += '['; bool first = true;
                for (const Value& item : *v.array) { if (!first) out += ','; first = false; emit(item, depth + 1); }
                out += ']'; return;
            }
            case Value::Type::Instance: {
                out += '{'; bool first = true;
                for (const auto& kv : v.instance->fields) {
                    if (!first) out += ','; first = false;
                    out += '"'; out += kv.first; out += "\":";
                    emit(kv.second, depth + 1);
                }
                out += '}'; return;
            }
            default: out += "null"; return;
            }
        };
        emit(args[0], 0);
        return Value::makeString(out);
    });
    add("parse", 1, [](Interpreter& interp, std::vector<Value>& args, const Span& span) -> Value {
        if (args[0].type != Value::Type::String) interp.runtimeError(span, "json.parse() expects a string");
        const std::string& text = *args[0].text;
        std::size_t pos = 0;
        std::function<void()> skipSpace = [&]() {
            while (pos < text.size() && (text[pos]==' '||text[pos]=='\t'||text[pos]=='\n'||text[pos]=='\r')) ++pos;
        };
        std::function<Value(int)> parseValue;
        parseValue = [&](int depth) -> Value {
            if (depth > 64) interp.runtimeError(span, "json.parse() too deep");
            skipSpace();
            if (pos >= text.size()) interp.runtimeError(span, "json.parse() invalid JSON");
            char c = text[pos];
            if (c == 'n') {
                if (text.compare(pos, 4, "null") != 0) interp.runtimeError(span, "json.parse() invalid JSON");
                pos += 4; return Value::makeNil();
            }
            if (c == 't') {
                if (text.compare(pos, 4, "true") != 0) interp.runtimeError(span, "json.parse() invalid JSON");
                pos += 4; return Value::makeBool(true);
            }
            if (c == 'f') {
                if (text.compare(pos, 5, "false") != 0) interp.runtimeError(span, "json.parse() invalid JSON");
                pos += 5; return Value::makeBool(false);
            }
            if (c == '"') {
                ++pos; std::string out;
                while (pos < text.size()) {
                    char ch = text[pos];
                    if (ch == '"') { ++pos; return Value::makeString(out); }
                    if (ch == '\\') {
                        ++pos;
                        if (pos >= text.size()) interp.runtimeError(span, "json.parse() invalid JSON");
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
                            if (pos + 4 > text.size()) interp.runtimeError(span, "json.parse() invalid JSON");
                            unsigned long cp = 0;
                            for (int i = 0; i < 4; ++i) {
                                char h = text[pos + i];
                                int d = (h>='0'&&h<='9')?h-'0':(h>='a'&&h<='f')?h-'a'+10:(h>='A'&&h<='F')?h-'A'+10:-1;
                                if (d < 0) interp.runtimeError(span, "json.parse() invalid JSON");
                                cp = cp * 16 + d;
                            }
                            pos += 4;
                            if (cp < 0x80) out += static_cast<char>(cp);
                            else if (cp < 0x800) { out += static_cast<char>(0xc0 | (cp>>6)); out += static_cast<char>(0x80 | (cp&0x3f)); }
                            else { out += static_cast<char>(0xe0 | (cp>>12)); out += static_cast<char>(0x80 | ((cp>>6)&0x3f)); out += static_cast<char>(0x80 | (cp&0x3f)); }
                            break;
                        }
                        default: interp.runtimeError(span, "json.parse() invalid JSON");
                        }
                        continue;
                    }
                    out += ch; ++pos;
                }
                interp.runtimeError(span, "json.parse() invalid JSON");
            }
            if (c == '[') {
                ++pos; std::shared_ptr<std::vector<Value>> arr = std::make_shared<std::vector<Value>>();
                skipSpace();
                if (pos < text.size() && text[pos] == ']') { ++pos; return Value::makeArray(arr); }
                for (;;) {
                    arr->push_back(parseValue(depth + 1));
                    skipSpace();
                    if (pos < text.size() && text[pos] == ',') { ++pos; continue; }
                    if (pos < text.size() && text[pos] == ']') { ++pos; return Value::makeArray(arr); }
                    interp.runtimeError(span, "json.parse() invalid JSON");
                }
            }
            if (c == '{') {
                ++pos; std::shared_ptr<std::vector<Value>> pairs = std::make_shared<std::vector<Value>>();
                skipSpace();
                if (pos < text.size() && text[pos] == '}') { ++pos; return Value::makeArray(pairs); }
                for (;;) {
                    skipSpace();
                    if (pos >= text.size() || text[pos] != '"') interp.runtimeError(span, "json.parse() invalid JSON");
                    ++pos; std::string key;
                    while (pos < text.size() && text[pos] != '"') { if (text[pos]=='\\') interp.runtimeError(span, "json.parse() invalid JSON"); key += text[pos++]; }
                    if (pos >= text.size()) interp.runtimeError(span, "json.parse() invalid JSON");
                    ++pos;
                    skipSpace();
                    if (pos >= text.size() || text[pos] != ':') interp.runtimeError(span, "json.parse() invalid JSON");
                    ++pos;
                    Value item = parseValue(depth + 1);
                    std::shared_ptr<std::vector<Value>> pair = std::make_shared<std::vector<Value>>();
                    pair->push_back(Value::makeString(key));
                    pair->push_back(item);
                    pairs->push_back(Value::makeArray(pair));
                    skipSpace();
                    if (pos < text.size() && text[pos] == ',') { ++pos; continue; }
                    if (pos < text.size() && text[pos] == '}') { ++pos; return Value::makeArray(pairs); }
                    interp.runtimeError(span, "json.parse() invalid JSON");
                }
            }
            // number
            std::size_t start = pos;
            if (pos < text.size() && (text[pos]=='-'||text[pos]=='+')) ++pos;
            bool isFloat = false;
            while (pos < text.size() && (std::isdigit((unsigned char)text[pos])||text[pos]=='.'||text[pos]=='e'||text[pos]=='E'||text[pos]=='-'||text[pos]=='+')) {
                if (text[pos]=='.') isFloat = true;
                ++pos;
            }
            std::string numText = text.substr(start, pos - start);
            if (numText.empty()) interp.runtimeError(span, "json.parse() invalid JSON");
            if (isFloat) return Value::makeFloat(std::strtod(numText.c_str(), NULL));
            return Value::makeInt(std::strtoll(numText.c_str(), NULL, 10));
        };
        Value v = parseValue(0);
        skipSpace();
        if (pos != text.size()) interp.runtimeError(span, "json.parse() invalid JSON");
        return v;
    });
    globals_->define("json", Value::makeNamespace(ns));
}

void Interpreter::installHttpNamespace() {
    std::shared_ptr<Namespace> ns = std::make_shared<Namespace>();
    ns->name = "http";
    auto add = [&](const std::string& name, int arity, NativeFn fn) {
        std::shared_ptr<NativeFunction> nf = std::make_shared<NativeFunction>();
        nf->fname = name;
        nf->fixedArity = arity;
        nf->fn = fn;
        ns->members[name] = Value::makeCallable(nf);
    };
    add("get", 1, [](Interpreter& interp, std::vector<Value>& args, const Span& span) -> Value {
        if (args[0].type != Value::Type::String) interp.runtimeError(span, "http.get() expects a string URL");
        HttpResponse response = Http::get(*args[0].text);
        if (!response.ok) interp.runtimeError(span, "http.get() request failed: " + response.error);
        std::shared_ptr<std::vector<Value>> arr = std::make_shared<std::vector<Value>>();
        arr->push_back(Value::makeInt(response.status));
        arr->push_back(Value::makeString(response.body));
        return Value::makeArray(arr);
    });
    add("post", -1, [](Interpreter& interp, std::vector<Value>& args, const Span& span) -> Value {
        return httpCall(interp, args, span, "http.post",
                        "http.post(url [, body [, headers]]) has an invalid signature",
                        "POST", 1, 3);
    });
    add("put", -1, [](Interpreter& interp, std::vector<Value>& args, const Span& span) -> Value {
        return httpCall(interp, args, span, "http.put",
                        "http.put(url [, body [, headers]]) has an invalid signature",
                        "PUT", 1, 3);
    });
    add("delete", -1, [](Interpreter& interp, std::vector<Value>& args, const Span& span) -> Value {
        return httpCall(interp, args, span, "http.delete",
                        "http.delete(url [, body [, headers]]) has an invalid signature",
                        "DELETE", 1, 3);
    });
    add("request", -1, [](Interpreter& interp, std::vector<Value>& args, const Span& span) -> Value {
        return httpCall(interp, args, span, "http.request",
                        "http.request(method, url [, body [, headers]]) has an invalid signature",
                        NULL, 2, 4);
    });
    globals_->define("http", Value::makeNamespace(ns));
}

long long Interpreter::sqliteOpen(const std::string& path, std::string& errorOut) {
    DbOptions options;
    options.driver = "sqlite";
    options.path = path;
    return dbOpen(options, errorOut);
}

SqliteConn* Interpreter::sqliteConn(long long handle) {
    return dynamic_cast<SqliteConn*>(dbConn(handle));
}

bool Interpreter::sqliteClose(long long handle) {
    return dbClose(handle);
}

long long Interpreter::dbOpen(const DbOptions& options, std::string& errorOut) {
    std::unique_ptr<DbConn> conn = createDbConn(options.driver, errorOut);
    if (!conn) return 0;
    if (!conn->open(options, &errorOut)) return 0;
    dbConnections_.push_back(
        std::shared_ptr<DbConn>(conn.release()));
    // 1-based so handle 0 always means "invalid".
    return static_cast<long long>(dbConnections_.size());
}

long long Interpreter::dbOpenNamed(const std::string& name,
                                   std::string& errorOut) {
    const DatabaseConnection* connection = config_.findConnection(name);
    if (!connection) {
        std::string wanted = name.empty() ? config_.database.defaultName : name;
        errorOut = "connection '" + wanted +
                   "' is not defined in config.xml (<database><connection/>)";
        return 0;
    }
    DbOptions options;
    options.driver = connection->driver;
    options.path = connection->path;
    options.host = connection->host;
    options.port = connection->port;
    options.database = connection->database;
    options.user = connection->user;
    options.password = connection->password;
    options.charset = connection->charset;
    options.dsn = connection->dsn;
    options.connectTimeout = connection->connectTimeout;
    return dbOpen(options, errorOut);
}

DbConn* Interpreter::dbConn(long long handle) {
    if (handle < 1 || static_cast<std::size_t>(handle) > dbConnections_.size()) {
        return NULL;
    }
    DbConn* conn = dbConnections_[static_cast<std::size_t>(handle) - 1].get();
    return (conn && conn->isOpen()) ? conn : NULL;
}

bool Interpreter::dbClose(long long handle) {
    DbConn* conn = dbConn(handle);
    if (!conn) return false;
    conn->close();
    return true;
}

void Interpreter::installSqliteNamespace() {
    std::shared_ptr<Namespace> ns = std::make_shared<Namespace>();
    ns->name = "sqlite";
    auto add = [&](const std::string& name, int arity, NativeFn fn) {
        std::shared_ptr<NativeFunction> nf = std::make_shared<NativeFunction>();
        nf->fname = name;
        nf->fixedArity = arity;
        nf->fn = fn;
        ns->members[name] = Value::makeCallable(nf);
    };
    add("version", 0, [](Interpreter&, std::vector<Value>&, const Span&) -> Value {
        SqliteConn conn;
        return Value::makeString(conn.getVersion());
    });
    add("open", 1, [](Interpreter& interp, std::vector<Value>& args, const Span& span) -> Value {
        if (args[0].type != Value::Type::String) interp.runtimeError(span, "sqlite.open() expects a string path");
        std::string error;
        long long handle = interp.sqliteOpen(*args[0].text, error);
        if (handle == 0) interp.runtimeError(span, "sqlite.open() failed: " + error);
        return Value::makeInt(handle);
    });
    add("close", 1, [](Interpreter& interp, std::vector<Value>& args, const Span& span) -> Value {
        if (args[0].type != Value::Type::Int) interp.runtimeError(span, "sqlite.close() expects an integer handle");
        if (!interp.sqliteClose(args[0].integer)) interp.runtimeError(span, "sqlite.close() invalid handle");
        return Value::makeNil();
    });
    add("exec", -1, [](Interpreter& interp, std::vector<Value>& args, const Span& span) -> Value {
        if (args.size() < 2 || args.size() > 3)
            interp.runtimeError(span, "sqlite.exec(db, sql [, params]) has an invalid signature");
        if (args[0].type != Value::Type::Int) interp.runtimeError(span, "sqlite.exec() expects an integer handle");
        if (args[1].type != Value::Type::String) interp.runtimeError(span, "sqlite.exec() expects a string SQL");
        SqliteConn* conn = interp.sqliteConn(args[0].integer);
        if (!conn) interp.runtimeError(span, "sqlite.exec() invalid handle");
        std::string error;
        if (args.size() == 3) {
            // Parameterized form: one statement, ? placeholders, exact count.
            if (args[2].type != Value::Type::Array)
                interp.runtimeError(span, "sqlite.exec() expects an array of parameters");
            const std::vector<Value>& values = *args[2].array;
            std::vector<SqliteParam> params;
            params.reserve(values.size());
            for (std::size_t i = 0; i < values.size(); ++i)
                params.push_back(sqliteParamOf(interp, values[i], span, "sqlite.exec"));
            if (!conn->execPrepared(*args[1].text, params, &error))
                interp.runtimeError(span, "sqlite.exec() failed: " + error);
        } else if (!conn->exec(*args[1].text, &error)) {
            interp.runtimeError(span, "sqlite.exec() failed: " + error);
        }
        return Value::makeNil();
    });
    add("query", -1, [](Interpreter& interp, std::vector<Value>& args, const Span& span) -> Value {
        if (args.size() < 2 || args.size() > 3)
            interp.runtimeError(span, "sqlite.query(db, sql [, params]) has an invalid signature");
        if (args[0].type != Value::Type::Int) interp.runtimeError(span, "sqlite.query() expects an integer handle");
        if (args[1].type != Value::Type::String) interp.runtimeError(span, "sqlite.query() expects a string SQL");
        SqliteConn* conn = interp.sqliteConn(args[0].integer);
        if (!conn) interp.runtimeError(span, "sqlite.query() invalid handle");
        std::vector<SqliteParam> params;
        if (args.size() == 3) {
            if (args[2].type != Value::Type::Array)
                interp.runtimeError(span, "sqlite.query() expects an array of parameters");
            const std::vector<Value>& values = *args[2].array;
            params.reserve(values.size());
            for (std::size_t i = 0; i < values.size(); ++i)
                params.push_back(sqliteParamOf(interp, values[i], span, "sqlite.query"));
        }
        // One prepare pass supplies header + rows for both argument forms.
        SqliteConn::QueryResult result;
        std::string error;
        if (!conn->queryPrepared(*args[1].text, params, result, error))
            interp.runtimeError(span, "sqlite.query() failed: " + error);
        // Result shape: first row is the column header, the rest are data rows.
        std::shared_ptr<std::vector<Value>> out = std::make_shared<std::vector<Value>>();
        std::shared_ptr<std::vector<Value>> headerRow = std::make_shared<std::vector<Value>>();
        for (std::size_t i = 0; i < result.header.size(); ++i) headerRow->push_back(Value::makeString(result.header[i]));
        out->push_back(Value::makeArray(headerRow));
        for (std::size_t r = 0; r < result.rows.size(); ++r) {
            std::shared_ptr<std::vector<Value>> row = std::make_shared<std::vector<Value>>();
            for (std::size_t c = 0; c < result.rows[r].values.size(); ++c) row->push_back(Value::makeString(result.rows[r].values[c]));
            out->push_back(Value::makeArray(row));
        }
        return Value::makeArray(out);
    });
    add("lastId", 1, [](Interpreter& interp, std::vector<Value>& args, const Span& span) -> Value {
        if (args[0].type != Value::Type::Int) interp.runtimeError(span, "sqlite.lastId() expects an integer handle");
        SqliteConn* conn = interp.sqliteConn(args[0].integer);
        if (!conn) interp.runtimeError(span, "sqlite.lastId() invalid handle");
        return Value::makeInt(conn->lastInsertId());
    });
    add("changes", 1, [](Interpreter& interp, std::vector<Value>& args, const Span& span) -> Value {
        if (args[0].type != Value::Type::Int) interp.runtimeError(span, "sqlite.changes() expects an integer handle");
        SqliteConn* conn = interp.sqliteConn(args[0].integer);
        if (!conn) interp.runtimeError(span, "sqlite.changes() invalid handle");
        return Value::makeInt(conn->changes());
    });
    // Transaction shortcuts: BEGIN / COMMIT / ROLLBACK with engine-identical
    // error prefixes (e.g. "sqlite.begin() failed: ...").
    auto addTx = [&](const char* name, const char* sql) {
        add(name, 1, [name, sql](Interpreter& interp, std::vector<Value>& args, const Span& span) -> Value {
            std::string fname = std::string("sqlite.") + name;
            if (args[0].type != Value::Type::Int) interp.runtimeError(span, fname + "() expects an integer handle");
            SqliteConn* conn = interp.sqliteConn(args[0].integer);
            if (!conn) interp.runtimeError(span, fname + "() invalid handle");
            std::string error;
            if (!conn->exec(sql, &error)) interp.runtimeError(span, fname + "() failed: " + error);
            return Value::makeNil();
        });
    };
    addTx("begin", "BEGIN");
    addTx("commit", "COMMIT");
    addTx("rollback", "ROLLBACK");
    globals_->define("sqlite", Value::makeNamespace(ns));
}

void Interpreter::installDbNamespace() {
    std::shared_ptr<Namespace> ns = std::make_shared<Namespace>();
    ns->name = "db";
    auto add = [&](const std::string& name, int arity, NativeFn fn) {
        std::shared_ptr<NativeFunction> nf = std::make_shared<NativeFunction>();
        nf->fname = name;
        nf->fixedArity = arity;
        nf->fn = fn;
        ns->members[name] = Value::makeCallable(nf);
    };

    add("drivers", 0, [](Interpreter&, std::vector<Value>&, const Span&) -> Value {
        std::vector<std::string> names = availableDbDrivers();
        std::shared_ptr<std::vector<Value>> array =
            std::make_shared<std::vector<Value>>();
        for (std::size_t i = 0; i < names.size(); ++i) {
            array->push_back(Value::makeString(names[i]));
        }
        return Value::makeArray(array);
    });

    // db.open() | db.open(name) | db.open(dsn [, user [, password]])
    add("open", -1, [](Interpreter& interp, std::vector<Value>& args,
                       const Span& span) -> Value {
        std::string error;
        long long handle = 0;
        if (args.empty()) {
            handle = interp.dbOpenNamed(std::string(), error);
        } else if (args.size() == 1) {
            if (args[0].type != Value::Type::String) {
                interp.runtimeError(span,
                                    "db.open() expects a string name or DSN");
            }
            const std::string& name = *args[0].text;
            if (name.find(':') == std::string::npos) {
                // No driver prefix => a connection declared in config.xml.
                handle = interp.dbOpenNamed(name, error);
            } else {
                DbOptions options;
                if (!parseDbDsn(name, options, error)) {
                    interp.runtimeError(span, "db.open() failed: " + error);
                }
                handle = interp.dbOpen(options, error);
            }
        } else {
            if (args[0].type != Value::Type::String) {
                interp.runtimeError(span,
                                    "db.open() expects a string name or DSN");
            }
            if (args[1].type != Value::Type::String) {
                interp.runtimeError(span, "db.open() expects a string user");
            }
            if (args.size() > 2 && args[2].type != Value::Type::String) {
                interp.runtimeError(span, "db.open() expects a string password");
            }
            DbOptions options;
            if (!parseDbDsn(*args[0].text, options, error)) {
                interp.runtimeError(span, "db.open() failed: " + error);
            }
            options.user = *args[1].text;
            if (args.size() > 2) options.password = *args[2].text;
            handle = interp.dbOpen(options, error);
        }
        if (handle == 0) interp.runtimeError(span, "db.open() failed: " + error);
        return Value::makeInt(handle);
    });

    add("driver", 1, [](Interpreter& interp, std::vector<Value>& args,
                        const Span& span) -> Value {
        if (args[0].type != Value::Type::Int) {
            interp.runtimeError(span, "db.driver() expects an integer handle");
        }
        DbConn* conn = interp.dbConn(args[0].integer);
        if (!conn) interp.runtimeError(span, "db.driver() invalid handle");
        return Value::makeString(conn->driver());
    });

    add("version", 1, [](Interpreter& interp, std::vector<Value>& args,
                         const Span& span) -> Value {
        if (args[0].type != Value::Type::Int) {
            interp.runtimeError(span, "db.version() expects an integer handle");
        }
        DbConn* conn = interp.dbConn(args[0].integer);
        if (!conn) interp.runtimeError(span, "db.version() invalid handle");
        return Value::makeString(conn->version());
    });

    add("close", 1, [](Interpreter& interp, std::vector<Value>& args,
                       const Span& span) -> Value {
        if (args[0].type != Value::Type::Int) {
            interp.runtimeError(span, "db.close() expects an integer handle");
        }
        if (!interp.dbClose(args[0].integer)) {
            interp.runtimeError(span, "db.close() invalid handle");
        }
        return Value::makeNil();
    });

    add("exec", -1, [](Interpreter& interp, std::vector<Value>& args,
                       const Span& span) -> Value {
        if (args.size() < 2 || args.size() > 3) {
            interp.runtimeError(span,
                                "db.exec(db, sql [, params]) has an invalid signature");
        }
        if (args[0].type != Value::Type::Int) {
            interp.runtimeError(span, "db.exec() expects an integer handle");
        }
        if (args[1].type != Value::Type::String) {
            interp.runtimeError(span, "db.exec() expects a string SQL");
        }
        DbConn* conn = interp.dbConn(args[0].integer);
        if (!conn) interp.runtimeError(span, "db.exec() invalid handle");
        std::string error;
        if (args.size() == 3) {
            if (args[2].type != Value::Type::Array) {
                interp.runtimeError(span,
                                    "db.exec() expects an array of parameters");
            }
            const std::vector<Value>& values = *args[2].array;
            std::vector<DbParam> params;
            params.reserve(values.size());
            for (std::size_t i = 0; i < values.size(); ++i) {
                params.push_back(dbParamOf(interp, values[i], span, "db.exec"));
            }
            if (!conn->execPrepared(*args[1].text, params, &error)) {
                interp.runtimeError(span, "db.exec() failed: " + error);
            }
        } else if (!conn->exec(*args[1].text, &error)) {
            interp.runtimeError(span, "db.exec() failed: " + error);
        }
        return Value::makeNil();
    });

    add("query", -1, [](Interpreter& interp, std::vector<Value>& args,
                        const Span& span) -> Value {
        if (args.size() < 2 || args.size() > 3) {
            interp.runtimeError(span,
                                "db.query(db, sql [, params]) has an invalid signature");
        }
        if (args[0].type != Value::Type::Int) {
            interp.runtimeError(span, "db.query() expects an integer handle");
        }
        if (args[1].type != Value::Type::String) {
            interp.runtimeError(span, "db.query() expects a string SQL");
        }
        DbConn* conn = interp.dbConn(args[0].integer);
        if (!conn) interp.runtimeError(span, "db.query() invalid handle");
        std::vector<DbParam> params;
        if (args.size() == 3) {
            if (args[2].type != Value::Type::Array) {
                interp.runtimeError(span,
                                    "db.query() expects an array of parameters");
            }
            const std::vector<Value>& values = *args[2].array;
            params.reserve(values.size());
            for (std::size_t i = 0; i < values.size(); ++i) {
                params.push_back(dbParamOf(interp, values[i], span, "db.query"));
            }
        }
        DbResult result;
        std::string error;
        if (!conn->queryPrepared(*args[1].text, params, result, error)) {
            interp.runtimeError(span, "db.query() failed: " + error);
        }
        // Result shape: first row is the column header, the rest are data rows.
        std::shared_ptr<std::vector<Value>> out = std::make_shared<std::vector<Value>>();
        std::shared_ptr<std::vector<Value>> headerRow = std::make_shared<std::vector<Value>>();
        for (std::size_t i = 0; i < result.header.size(); ++i) {
            headerRow->push_back(Value::makeString(result.header[i]));
        }
        out->push_back(Value::makeArray(headerRow));
        for (std::size_t r = 0; r < result.rows.size(); ++r) {
            std::shared_ptr<std::vector<Value>> row = std::make_shared<std::vector<Value>>();
            for (std::size_t c = 0; c < result.rows[r].values.size(); ++c) {
                row->push_back(Value::makeString(result.rows[r].values[c]));
            }
            out->push_back(Value::makeArray(row));
        }
        return Value::makeArray(out);
    });

    add("lastId", 1, [](Interpreter& interp, std::vector<Value>& args,
                        const Span& span) -> Value {
        if (args[0].type != Value::Type::Int) {
            interp.runtimeError(span, "db.lastId() expects an integer handle");
        }
        DbConn* conn = interp.dbConn(args[0].integer);
        if (!conn) interp.runtimeError(span, "db.lastId() invalid handle");
        return Value::makeInt(conn->lastInsertId());
    });

    add("changes", 1, [](Interpreter& interp, std::vector<Value>& args,
                         const Span& span) -> Value {
        if (args[0].type != Value::Type::Int) {
            interp.runtimeError(span, "db.changes() expects an integer handle");
        }
        DbConn* conn = interp.dbConn(args[0].integer);
        if (!conn) interp.runtimeError(span, "db.changes() invalid handle");
        return Value::makeInt(conn->changes());
    });

    auto addTx = [&](const char* name, const char* sql) {
        add(name, 1, [name, sql](Interpreter& interp, std::vector<Value>& args,
                                 const Span& span) -> Value {
            std::string fname = std::string("db.") + name;
            if (args[0].type != Value::Type::Int) {
                interp.runtimeError(span,
                                    fname + "() expects an integer handle");
            }
            DbConn* conn = interp.dbConn(args[0].integer);
            if (!conn) interp.runtimeError(span, fname + "() invalid handle");
            std::string error;
            if (!conn->exec(sql, &error)) {
                interp.runtimeError(span, fname + "() failed: " + error);
            }
            return Value::makeNil();
        });
    };
    addTx("begin", "BEGIN");
    addTx("commit", "COMMIT");
    addTx("rollback", "ROLLBACK");

    globals_->define("db", Value::makeNamespace(ns));
}

void Interpreter::defineNative(const std::string& name, int arity, NativeFn fn) {
    std::shared_ptr<NativeFunction> native = std::make_shared<NativeFunction>();
    native->fname = name;
    native->fixedArity = arity;
    native->fn = fn;
    globals_->define(name, Value::makeCallable(native));
}

void Interpreter::setResponseHeader(const std::string& name,
                                    const std::string& value) {
    std::string wanted = lowerAscii(name);
    for (std::size_t i = 0; i < responseHeaders_.size(); ++i) {
        if (lowerAscii(responseHeaders_[i].first) == wanted) {
            responseHeaders_[i].second = value;
            return;
        }
    }
    responseHeaders_.push_back(std::make_pair(name, value));
}

void Interpreter::appendResponseHeader(const std::string& name,
                                       const std::string& value) {
    responseHeaders_.push_back(std::make_pair(name, value));
}

void Interpreter::installRequestGlobals() {
    requestClass_ = std::make_shared<Class>();
    requestClass_->name = "Request";

    std::shared_ptr<Instance> instance = std::make_shared<Instance>();
    instance->klass = requestClass_;
    instance->fields["method"] = Value::makeString(request_.method);
    instance->fields["path"] = Value::makeString(request_.path);
    instance->fields["query"] = Value::makeString(request_.query);

    std::shared_ptr<std::vector<Value> > headers =
        std::make_shared<std::vector<Value> >();
    for (std::size_t i = 0; i < request_.headers.size(); ++i) {
        headers->push_back(Value::makeString(request_.headers[i].first + ": " +
                                             request_.headers[i].second));
    }
    instance->fields["headers"] = Value::makeArray(headers);

    globals_->define("request", Value::makeInstance(instance));
}

std::string Interpreter::stringify(const Value& v) const {
    switch (v.type) {
    case Value::Type::Nil: return "";
    case Value::Type::Bool: return v.boolean ? "true" : "false";
    case Value::Type::Int: return std::to_string(v.integer);
    case Value::Type::Float: {
        std::ostringstream out;
        out << v.number;
        return out.str();
    }
    case Value::Type::String: return *v.text;
    case Value::Type::Array: return "Array";
    case Value::Type::Callable: return "<fn " + v.callable->name() + ">";
    case Value::Type::Instance: return v.instance->klass->name + " object";
    case Value::Type::Namespace: return v.ns->name + " object";
    }
    return "";
}

void Interpreter::emitValue(const Value& value) {
    if (value.type == Value::Type::Array && value.pageData) {
        std::vector<server::InfoRow> rows;
        for (std::size_t i = 0; i < value.array->size(); ++i) {
            const Value& pair = (*value.array)[i];
            if (pair.type == Value::Type::Array && pair.array->size() >= 2) {
                server::InfoRow row;
                row.key = stringify((*pair.array)[0]);
                row.value = stringify((*pair.array)[1]);
                rows.push_back(row);
            }
        }
        out_ << server::renderInfoPage(rows);
        return;
    }
    out_ << stringify(value);
}

void Interpreter::runtimeError(const Span& span, const std::string& message) {
    RuntimeError error;
    error.span = span;
    error.message = message;
    throw error;
}

bool Interpreter::executeStatement(const Stmt* stmt) {
    try {
        execute(stmt);
        return true;
    } catch (RuntimeError& error) {
        diagnostics_.report(Severity::Error, source_, error.span, error.message);
        return false;
    } catch (UserThrow& signal) {
        diagnostics_.report(Severity::Error, source_, stmt->span,
                            "uncaught throw: " + stringify(signal.value));
        return false;
    } catch (ReturnSignal&) {
        return true;
    }
}

bool Interpreter::evaluateToOutput(const Expr* expr) {
    try {
        Value value = evaluate(expr);
        if (value.type == Value::Type::Array && value.pageData) {
            emitValue(value);
        } else {
            out_ << server::htmlEscape(stringify(value));
        }
        return true;
    } catch (RuntimeError& error) {
        diagnostics_.report(Severity::Error, source_, error.span, error.message);
        return false;
    }
}

Value Interpreter::invokeUser(const UserFunction& fn, std::shared_ptr<Env> baseEnv,
                              std::vector<Value>& args, const Span& span) {
    if (args.size() != fn.params.size()) {
        runtimeError(span, "function '" + fn.fname + "' " +
                               std::to_string(fn.params.size()) +
                               " expects " +
                               std::to_string(args.size()) + " argument(s), got ");
    }

    std::shared_ptr<Env> callEnv = std::make_shared<Env>();
    callEnv->parent = baseEnv;
    for (std::size_t i = 0; i < fn.params.size(); ++i) {
        callEnv->define(fn.params[i], args[i]);
    }

    std::shared_ptr<Env> previous = env_;
    env_ = callEnv;
    try {
        for (std::size_t i = 0; i < fn.body.size(); ++i) {
            execute(fn.body[i]);
        }
    } catch (ReturnSignal& signal) {
        env_ = previous;
        return signal.value;
    } catch (...) {
        env_ = previous;
        throw;
    }
    env_ = previous;
    return Value::makeNil();
}

void Interpreter::executeBlock(const std::vector<StmtPtr>& body,
                               std::shared_ptr<Env> env) {
    std::shared_ptr<Env> previous = env_;
    env_ = env;
    try {
        for (std::size_t i = 0; i < body.size(); ++i) {
            execute(body[i].get());
        }
    } catch (...) {
        env_ = previous;
        throw;
    }
    env_ = previous;
}

void Interpreter::execute(const Stmt* stmt) {
    if (const ExprStmt* s = dynamic_cast<const ExprStmt*>(stmt)) {
        evaluate(s->expr.get());
        return;
    }
    if (const LetStmt* s = dynamic_cast<const LetStmt*>(stmt)) {
        Value value = Value::makeNil();
        if (s->initializer) value = evaluate(s->initializer.get());
        env_->define(s->name, value);
        return;
    }
    if (const BlockStmt* s = dynamic_cast<const BlockStmt*>(stmt)) {
        std::shared_ptr<Env> blockEnv = std::make_shared<Env>();
        blockEnv->parent = env_;
        executeBlock(s->statements, blockEnv);
        return;
    }
    if (const IfStmt* s = dynamic_cast<const IfStmt*>(stmt)) {
        if (isTruthy(evaluate(s->condition.get()))) {
            execute(s->thenBranch.get());
        } else if (s->elseBranch) {
            execute(s->elseBranch.get());
        }
        return;
    }
    if (const WhileStmt* s = dynamic_cast<const WhileStmt*>(stmt)) {
        while (isTruthy(evaluate(s->condition.get()))) {
            execute(s->body.get());
        }
        return;
    }
    if (const ForStmt* s = dynamic_cast<const ForStmt*>(stmt)) {
        std::shared_ptr<Env> loopEnv = std::make_shared<Env>();
        loopEnv->parent = env_;
        std::shared_ptr<Env> previous = env_;
        env_ = loopEnv;
        try {
            if (s->initializer) execute(s->initializer.get());
            while (!s->condition || isTruthy(evaluate(s->condition.get()))) {
                execute(s->body.get());
                if (s->increment) evaluate(s->increment.get());
            }
        } catch (...) {
            env_ = previous;
            throw;
        }
        env_ = previous;
        return;
    }
    if (const ReturnStmt* s = dynamic_cast<const ReturnStmt*>(stmt)) {
        ReturnSignal signal;
        signal.value = Value::makeNil();
        if (s->value) signal.value = evaluate(s->value.get());
        throw signal;
    }
    if (const ThrowStmt* s = dynamic_cast<const ThrowStmt*>(stmt)) {
        UserThrow signal;
        signal.value = evaluate(s->value.get());
        throw signal;
    }
    if (const TryStmt* s = dynamic_cast<const TryStmt*>(stmt)) {
        try {
            execute(s->tryBlock.get());
        } catch (UserThrow& signal) {
            std::shared_ptr<Env> catchEnv = std::make_shared<Env>();
            catchEnv->parent = env_;
            catchEnv->define(s->catchVar, signal.value);
            executeBlock(
                dynamic_cast<const BlockStmt*>(s->catchBlock.get())->statements,
                catchEnv);
        } catch (RuntimeError& error) {
            std::shared_ptr<Instance> errObj = std::make_shared<Instance>();
            std::shared_ptr<Class> errClass = std::make_shared<Class>();
            errClass->name = "Error";
            errObj->klass = errClass;
            errObj->fields["message"] = Value::makeString(error.message);
            std::shared_ptr<Env> catchEnv = std::make_shared<Env>();
            catchEnv->parent = env_;
            catchEnv->define(s->catchVar, Value::makeInstance(errObj));
            executeBlock(
                dynamic_cast<const BlockStmt*>(s->catchBlock.get())->statements,
                catchEnv);
        }
        return;
    }
    if (const FunctionStmt* s = dynamic_cast<const FunctionStmt*>(stmt)) {
        std::shared_ptr<UserFunction> fn = std::make_shared<UserFunction>();
        fn->fname = s->name;
        fn->params = s->params;
        for (std::size_t i = 0; i < s->body.size(); ++i) {
            fn->body.push_back(s->body[i].get());
        }
        fn->closure = env_;
        env_->define(s->name, Value::makeCallable(fn));
        return;
    }
    if (const ClassStmt* s = dynamic_cast<const ClassStmt*>(stmt)) {
        std::shared_ptr<Class> klass = std::make_shared<Class>();
        klass->name = s->name;
        if (!s->baseName.empty()) {
            std::unordered_map<std::string, std::shared_ptr<Class>>::iterator it =
                classes_.find(s->baseName);
            if (it == classes_.end()) {
                runtimeError(s->span, "undefined base class '" + s->baseName + "'");
            }
            klass->super = it->second;
        }
        for (std::size_t i = 0; i < s->methods.size(); ++i) {
            const MethodDecl& method = s->methods[i];
            std::shared_ptr<UserFunction> fn = std::make_shared<UserFunction>();
            fn->fname = method.name;
            fn->params = method.params;
            for (std::size_t j = 0; j < method.body.size(); ++j) {
                fn->body.push_back(method.body[j].get());
            }
            fn->closure = env_;
            klass->methods[method.name] = fn;
        }
        classes_[s->name] = klass;
        return;
    }
    if (const EchoStmt* s = dynamic_cast<const EchoStmt*>(stmt)) {
        Value value = evaluate(s->expr.get());
        if (value.type == Value::Type::Array && value.pageData) {
            emitValue(value);
        } else {
            out_ << server::htmlEscape(stringify(value));
        }
        return;
    }
    if (const ImportStmt* s = dynamic_cast<const ImportStmt*>(stmt)) {
        executeImport(s);
        return;
    }
    runtimeError(stmt->span, "unsupported statement");
}

Value Interpreter::evaluate(const Expr* expr) {
    if (const LiteralExpr* e = dynamic_cast<const LiteralExpr*>(expr)) {
        switch (e->kind) {
        case LiteralExpr::Kind::Nil: return Value::makeNil();
        case LiteralExpr::Kind::Bool: return Value::makeBool(e->boolValue);
        case LiteralExpr::Kind::Int: return Value::makeInt(e->intValue);
        case LiteralExpr::Kind::Float: return Value::makeFloat(e->floatValue);
        case LiteralExpr::Kind::String: return Value::makeString(e->stringValue);
        }
        return Value::makeNil();
    }
    if (const VariableExpr* e = dynamic_cast<const VariableExpr*>(expr)) {
        Value value;
        if (!env_->get(e->name, value)) {
            runtimeError(e->span, "undefined variable '" + e->name + "'");
        }
        return value;
    }
    if (dynamic_cast<const ThisExpr*>(expr)) {
        Value value;
        if (!env_->get("this", value)) {
            runtimeError(expr->span, "'this' can only be used inside a method");
        }
        return value;
    }
    if (const AssignExpr* e = dynamic_cast<const AssignExpr*>(expr)) {
        Value value = evaluate(e->value.get());
        assignTarget(e->target.get(), value, e->span);
        return value;
    }
    if (const BinaryExpr* e = dynamic_cast<const BinaryExpr*>(expr)) {
        return evaluateBinary(*e);
    }
    if (const UnaryExpr* e = dynamic_cast<const UnaryExpr*>(expr)) {
        return evaluateUnary(*e);
    }
    if (const CallExpr* e = dynamic_cast<const CallExpr*>(expr)) {
        Value callee = evaluate(e->callee.get());
        std::vector<Value> args;
        for (std::size_t i = 0; i < e->arguments.size(); ++i) {
            args.push_back(evaluate(e->arguments[i].get()));
        }
        return callValue(callee, args, e->span);
    }
    if (const GetExpr* e = dynamic_cast<const GetExpr*>(expr)) {
        return evaluateGet(*e);
    }
    if (const IndexExpr* e = dynamic_cast<const IndexExpr*>(expr)) {
        Value object = evaluate(e->object.get());
        Value index = evaluate(e->index.get());
        return indexGet(object, index, e->span);
    }
    if (const ArrayExpr* e = dynamic_cast<const ArrayExpr*>(expr)) {
        std::shared_ptr<std::vector<Value>> elements =
            std::make_shared<std::vector<Value>>();
        for (std::size_t i = 0; i < e->elements.size(); ++i) {
            elements->push_back(evaluate(e->elements[i].get()));
        }
        return Value::makeArray(elements);
    }
    if (const NewExpr* e = dynamic_cast<const NewExpr*>(expr)) {
        return evaluateNew(*e);
    }
    runtimeError(expr->span, "unsupported expression");
}

Value Interpreter::callValue(const Value& callee, std::vector<Value>& args,
                             const Span& span) {
    if (callee.type != Value::Type::Callable) {
        runtimeError(span, "value is not callable");
    }
    return callee.callable->call(*this, args, span);
}

Value Interpreter::evaluateBinary(const BinaryExpr& e) {
    if (e.op == "&&") {
        if (!isTruthy(evaluate(e.left.get()))) return Value::makeBool(false);
        return Value::makeBool(isTruthy(evaluate(e.right.get())));
    }
    if (e.op == "||") {
        if (isTruthy(evaluate(e.left.get()))) return Value::makeBool(true);
        return Value::makeBool(isTruthy(evaluate(e.right.get())));
    }

    Value left = evaluate(e.left.get());
    Value right = evaluate(e.right.get());

    if (e.op == "==") return Value::makeBool(valuesEqual(left, right));
    if (e.op == "!=") return Value::makeBool(!valuesEqual(left, right));

    if (e.op == "+" &&
        (left.type == Value::Type::String || right.type == Value::Type::String)) {
        return Value::makeString(stringify(left) + stringify(right));
    }

    if (e.op == "<" || e.op == "<=" || e.op == ">" || e.op == ">=") {
        int cmp = 0;
        if (isNumber(left) && isNumber(right)) {
            double a = toDouble(left);
            double b = toDouble(right);
            cmp = a < b ? -1 : (a > b ? 1 : 0);
        } else if (left.type == Value::Type::String &&
                   right.type == Value::Type::String) {
            int c = left.text->compare(*right.text);
            cmp = c < 0 ? -1 : (c > 0 ? 1 : 0);
        } else {
            runtimeError(e.span, "incompatible types for '" + e.op + "'");
        }
        if (e.op == "<") return Value::makeBool(cmp < 0);
        if (e.op == "<=") return Value::makeBool(cmp <= 0);
        if (e.op == ">") return Value::makeBool(cmp > 0);
        return Value::makeBool(cmp >= 0);
    }

    return arithmetic(e.op, left, right, e.span);
}

Value Interpreter::arithmetic(const std::string& op, const Value& left,
                              const Value& right, const Span& span) {
    if (!isNumber(left) || !isNumber(right)) {
        runtimeError(span, "'" + op + "' requires numeric values");
    }
    bool bothInt = left.type == Value::Type::Int && right.type == Value::Type::Int;

    if (op == "+") {
        return bothInt ? Value::makeInt(left.integer + right.integer)
                       : Value::makeFloat(toDouble(left) + toDouble(right));
    }
    if (op == "-") {
        return bothInt ? Value::makeInt(left.integer - right.integer)
                       : Value::makeFloat(toDouble(left) - toDouble(right));
    }
    if (op == "*") {
        return bothInt ? Value::makeInt(left.integer * right.integer)
                       : Value::makeFloat(toDouble(left) * toDouble(right));
    }
    if (op == "/") {
        if (toDouble(right) == 0.0) runtimeError(span, "division by zero");
        if (bothInt && left.integer % right.integer == 0) {
            return Value::makeInt(left.integer / right.integer);
        }
        return Value::makeFloat(toDouble(left) / toDouble(right));
    }
    if (op == "%") {
        if (!bothInt) runtimeError(span, "operator '%' requires integers");
        if (right.integer == 0) runtimeError(span, "division by zero (modulo)");
        return Value::makeInt(left.integer % right.integer);
    }
    runtimeError(span, "unknown operator '" + op + "'");
}

Value Interpreter::evaluateUnary(const UnaryExpr& e) {
    Value operand = evaluate(e.operand.get());
    if (e.op == "!") return Value::makeBool(!isTruthy(operand));
    if (e.op == "-") {
        if (operand.type == Value::Type::Int) return Value::makeInt(-operand.integer);
        if (operand.type == Value::Type::Float) return Value::makeFloat(-operand.number);
        runtimeError(e.span, "unary '-' requires a numeric value");
    }
    runtimeError(e.span, "unknown unary operator '" + e.op + "'");
}

Value Interpreter::evaluateGet(const GetExpr& e) {
    Value object = evaluate(e.object.get());
    if (object.type == Value::Type::Namespace) {
        std::unordered_map<std::string, Value>::const_iterator it =
            object.ns->members.find(e.name);
        if (it != object.ns->members.end()) return it->second;
        runtimeError(e.span, "property '" + e.name + "' not found on '" +
                                 object.ns->name + "'");
    }
    if (object.type != Value::Type::Instance) {
        runtimeError(e.span, "'.' can only be used on objects");
    }
    std::unordered_map<std::string, Value>::iterator it =
        object.instance->fields.find(e.name);
    if (it != object.instance->fields.end()) return it->second;

    std::shared_ptr<UserFunction> method = object.instance->klass->find(e.name);
    if (method) {
        std::shared_ptr<BoundMethod> bound = std::make_shared<BoundMethod>();
        bound->instance = object.instance;
        bound->method = method;
        return Value::makeCallable(bound);
    }
    runtimeError(e.span, "property '" + e.name + "' not found on '" +
                             object.instance->klass->name + "'");
}

Value Interpreter::evaluateNew(const NewExpr& e) {
    std::unordered_map<std::string, std::shared_ptr<Class>>::iterator it =
        classes_.find(e.className);
    if (it == classes_.end()) {
        runtimeError(e.span, "undefined class '" + e.className + "'");
    }
    std::shared_ptr<Instance> instance = std::make_shared<Instance>();
    instance->klass = it->second;

    std::shared_ptr<UserFunction> ctor = it->second->find("__construct");
    if (ctor) {
        std::vector<Value> args;
        for (std::size_t i = 0; i < e.arguments.size(); ++i) {
            args.push_back(evaluate(e.arguments[i].get()));
        }
        std::shared_ptr<BoundMethod> bound = std::make_shared<BoundMethod>();
        bound->instance = instance;
        bound->method = ctor;
        bound->call(*this, args, e.span);
    }
    return Value::makeInstance(instance);
}

Value Interpreter::indexGet(const Value& object, const Value& index,
                            const Span& span) {
    if (object.type != Value::Type::Array) {
        runtimeError(span, "'[]' can only be used on arrays");
    }
    if (index.type != Value::Type::Int) {
        runtimeError(span, "array index must be an integer");
    }
    long long i = index.integer;
    if (i < 0 || static_cast<std::size_t>(i) >= object.array->size()) {
        runtimeError(span, "array index out of bounds");
    }
    return (*object.array)[static_cast<std::size_t>(i)];
}

void Interpreter::assignTarget(const Expr* target, const Value& value,
                               const Span& span) {
    if (const VariableExpr* t = dynamic_cast<const VariableExpr*>(target)) {
        if (!env_->assign(t->name, value)) {
            runtimeError(span, "undefined variable '" + t->name + "'");
        }
        return;
    }
    if (const GetExpr* t = dynamic_cast<const GetExpr*>(target)) {
        Value object = evaluate(t->object.get());
        if (object.type != Value::Type::Instance) {
            runtimeError(span, "can only assign to object properties");
        }
        object.instance->fields[t->name] = value;
        return;
    }
    if (const IndexExpr* t = dynamic_cast<const IndexExpr*>(target)) {
        Value object = evaluate(t->object.get());
        Value index = evaluate(t->index.get());
        if (object.type != Value::Type::Array) {
            runtimeError(span, "can only assign to array elements");
        }
        if (index.type != Value::Type::Int) {
            runtimeError(span, "array index must be an integer");
        }
        long long i = index.integer;
        if (i < 0) runtimeError(span, "negative array index");
        if (static_cast<std::size_t>(i) >= object.array->size()) {
            object.array->resize(static_cast<std::size_t>(i) + 1);
        }
        (*object.array)[static_cast<std::size_t>(i)] = value;
        return;
    }
    runtimeError(span, "invalid assignment target");
}

void Interpreter::executeImport(const ImportStmt* statement) {
    if (!importResolver_) {
        runtimeError(statement->span, "import resolver saglanmadi");
    }

    for (std::size_t i = 0; i < imported_.size(); ++i) {
        if (imported_[i] == statement->path) return; // import-once semantics
    }

    std::string content;
    std::string resolvedPath;
    std::string message;
    if (!importResolver_(statement->path, content, resolvedPath, message)) {
        runtimeError(statement->span, message);
    }

    Source modSource(resolvedPath.empty() ? statement->path : resolvedPath,
                     content);
    TemplateScanner scanner(modSource, diagnostics_);
    std::vector<TemplateSegment> segments = scanner.scan();

    // A part (.apx3) is usually raw code with no `<apex3>` tags. When the file
    // contains no server-side segments at all, treat the whole file as one
    // code block instead of skipping it as literal HTML.
    bool hasServerSide = false;
    for (std::size_t s = 0; s < segments.size(); ++s) {
        if (segments[s].kind != SegmentKind::Text) hasServerSide = true;
    }
    if (!hasServerSide) {
        TemplateSegment whole;
        whole.kind = SegmentKind::Code;
        whole.span = Span(0, static_cast<int>(content.size()));
        segments.clear();
        segments.push_back(whole);
    }

    if (diagnostics_.hasErrors()) return;

    TemplateParser tparser(modSource, diagnostics_);
    std::vector<StmtPtr> modProgram = tparser.parse(segments);
    if (diagnostics_.hasErrors()) return;

    imported_.push_back(statement->path);
    importedAsts_.push_back(std::move(modProgram));

    // Index, not reference: a nested import may grow importedAsts_ and
    // reallocate it while this module is still executing.
    std::size_t index = importedAsts_.size() - 1;
    std::shared_ptr<Env> previousEnv = env_;
    env_ = globals_;
    try {
        for (std::size_t i = 0; i < importedAsts_[index].size(); ++i) {
            try {
                execute(importedAsts_[index][i].get());
            } catch (RuntimeError& error) {
                // Report against the module's own source, keep going.
                diagnostics_.report(Severity::Error, modSource, error.span,
                                    error.message);
                break;
            } catch (ReturnSignal&) {
                break;
            }
        }
    } catch (...) {
        env_ = previousEnv;
        throw;
    }
    env_ = previousEnv;
}

} // namespace apex3
