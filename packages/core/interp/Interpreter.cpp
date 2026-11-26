#include "interp/Interpreter.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <map>
#include <exception>
#include <sstream>
#include <vector>
#include <cctype>
#include <algorithm>
#include <cmath>

#include "common/ApiExtraUtils.h"
#include "common/ApiMoreUtils.h"
#include "common/ApiNames.h"
#include "common/Cache.h"
#include "common/CryptoExtra.h"
#include "common/Cron.h"
#include "common/Csv.h"
#include "common/Db.h"
#include "common/Encoding.h"
#include "common/ErrorCodes.h"
#include "common/I18n.h"
#include "common/Mail.h"
#include "common/OperatorMath.h"
#include "common/RateLimit.h"
#include "common/RequestUtils.h"
#include "common/SessionStore.h"
#include "common/TemplateText.h"
#include "common/Timer.h"
#include "common/Fs.h"
#include "common/Hmac.h"
#include "common/Http.h"
#include "common/Platform.h"
#include "common/Proc.h"
#include "common/Sha256.h"
#include "common/TimeUtils.h"
#include "common/Upload.h"
#include "common/UrlUtils.h"
#include "common/Validation.h"
#include "common/ValueUtils.h"
#include "common/Xml.h"
#include "interp/Session.h"
#include "lexer/Lexer.h"
#include "parser/TemplateParser.h"
#include "server/ErrorPage.h"
#include "server/WebSocket.h"
#include "template/TemplateScanner.h"

namespace apex3 {

std::string jsonStringifyInterp(Interpreter& interp, const Value& value,
                                const Span& span, const char* fnName);
Value parseJsonInterp(Interpreter& interp, const std::string& text,
                      const Span& span, const char* fnName);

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

// Functional array callbacks. Mirrors the VM check so runtime error text is
// byte-identical in both engines.
void argCallback(Interpreter& interp, std::vector<Value>& args, int index,
                 const char* fname, const Span& span) {
    if (args[index].type != Value::Type::Callable) {
        interp.runtimeError(span, std::string(fname) + "() expects a function");
    }
}

// Session-bound CSRF helpers shared by the legacy globals and the canonical
// csrf.token()/csrf.verify() names installed from ApiNames.
Value csrfTokenCall(Interpreter& interp, const Span& span) {
    if (!interp.config().security.csrf) {
        interp.runtimeError(span, ErrorCodes::format(
            "E413", "csrf.token() requires <security csrf=\"on\"/>"));
    }
    RequestData& req = interp.mutableRequestData();
    std::map<std::string, std::string>::iterator it = req.session.find("_csrf");
    if (it == req.session.end()) {
        std::string token = randomHex(16);
        req.session["_csrf"] = token;
        req.sessionDirty = true;
        return Value::makeString(token);
    }
    return Value::makeString(it->second);
}

Value csrfVerifyCall(Interpreter& interp, std::vector<Value>& args,
                     const Span& span) {
    if (!interp.config().security.csrf) {
        interp.runtimeError(span, ErrorCodes::format(
            "E414", "csrf.verify() requires <security csrf=\"on\"/>"));
    }
    if (args.empty() || args[0].type != Value::Type::String) {
        interp.runtimeError(span, ErrorCodes::format(
            "E415", "csrf.verify() expects a string"));
    }
    const RequestData& req = interp.requestData();
    std::map<std::string, std::string>::const_iterator it =
        req.session.find("_csrf");
    if (it == req.session.end()) return Value::makeBool(false);
    return Value::makeBool(constantTimeEquals(it->second, *args[0].text));
}

Value csrfFieldCall(Interpreter& interp, const Span& span) {
    if (!interp.config().security.csrf) {
        interp.runtimeError(span, ErrorCodes::format(
            "E416", "csrf.field() requires <security csrf=\"on\"/>"));
    }
    RequestData& req = interp.mutableRequestData();
    std::map<std::string, std::string>::iterator it = req.session.find("_csrf");
    std::string token;
    if (it == req.session.end()) {
        token = randomHex(16);
        req.session["_csrf"] = token;
        req.sessionDirty = true;
    } else {
        token = it->second;
    }
    return Value::makeString(
        "<input type=\"hidden\" name=\"csrf_token\" value=\"" + token + "\">");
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

std::string percentDecode(const std::string& value) {
    std::string out;
    for (std::size_t i = 0; i < value.size(); ++i) {
        if (value[i] == '%' && i + 2 < value.size()) {
            char hex[3] = { value[i + 1], value[i + 2], 0 };
            char* end = NULL;
            long code = std::strtol(hex, &end, 16);
            if (end && *end == 0) {
                out += static_cast<char>(code);
                i += 2;
                continue;
            }
        }
        out += value[i] == '+' ? ' ' : value[i];
    }
    return out;
}

// Shared process execution for the tree engine. Mirrors Stdlib.cpp's VM helper
// so both engines return the same [code, stdout, stderr] shape and errors.
void readProcessRequest(Interpreter& interp, std::vector<Value>& args,
                        const Span& span, bool shell,
                        std::vector<std::string>& argv,
                        process::Options& options) {
    const SecuritySettings& security = interp.config().security;
    process::Mode mode = process::Mode::Off;
    if (security.exec == "argv") mode = process::Mode::Argv;
    else if (security.exec == "shell") mode = process::Mode::Shell;
    if (mode == process::Mode::Off) {
        interp.runtimeError(span, ErrorCodes::format("E400", process::policyError(mode)));
    }
    if (shell && mode != process::Mode::Shell) {
        interp.runtimeError(span, ErrorCodes::format("E401", process::policyError(mode)));
    }
    if (args.size() < 1 || args.size() > 2) {
        interp.runtimeError(span, ErrorCodes::format(
            "E402", shell ? "sys.shell(cmd [, options]) has an invalid signature"
                          : "sys.run(argv [, options]) has an invalid signature"));
    }

    if (!shell) {
        if (args[0].type != Value::Type::Array) {
            interp.runtimeError(span, ErrorCodes::format("E403", "sys.run() expects an argv array"));
        }
        for (std::size_t i = 0; i < args[0].array->size(); ++i) {
            if ((*args[0].array)[i].type != Value::Type::String) {
                interp.runtimeError(span, ErrorCodes::format("E404", "sys.run() argv items must be strings"));
            }
            argv.push_back(*(*args[0].array)[i].text);
        }
    } else {
        if (args[0].type != Value::Type::String) {
            interp.runtimeError(span, ErrorCodes::format("E405", "sys.shell() expects a command string"));
        }
        argv.push_back(*args[0].text);
    }
    if (argv.empty()) {
        interp.runtimeError(span, ErrorCodes::format("E406", "sys.run() expects at least one argument"));
    }
    if (!process::allowed(argv[0], security.execAllow)) {
        interp.runtimeError(span, ErrorCodes::format("E407", "process execution denied by <security allow=\"...\">"));
    }

    options.timeoutMs = security.execTimeout;
    options.maxOutput = security.execMaxOutput;
    options.cleanEnv = security.execEnvClean;
    options.killTree = security.execKillTree;
    options.audit = security.execLog;
    if (args.size() == 2) {
        if (args[1].type != Value::Type::Instance) {
            interp.runtimeError(span, ErrorCodes::format("E408", "sys.run() options must be an object"));
        }
        const std::unordered_map<std::string, Value>& fields =
            args[1].instance->fields;
        for (std::unordered_map<std::string, Value>::const_iterator it =
                 fields.begin(); it != fields.end(); ++it) {
            const Value& value = it->second;
            if (it->first == "cwd" && value.type == Value::Type::String) {
                options.cwd = *value.text;
            } else if (it->first == "input" && value.type == Value::Type::String) {
                options.input = *value.text;
            } else if (it->first == "timeout" && isNumber(value)) {
                options.timeoutMs = static_cast<int>(toDouble(value));
            } else if (it->first == "maxOutput" && isNumber(value)) {
                options.maxOutput = static_cast<std::size_t>(toDouble(value));
            } else if (it->first == "env" && value.type == Value::Type::Instance) {
                for (std::unordered_map<std::string, Value>::const_iterator e =
                         value.instance->fields.begin();
                     e != value.instance->fields.end(); ++e) {
                    if (e->second.type == Value::Type::String)
                        options.env.push_back(std::make_pair(e->first, *e->second.text));
                }
            } else if (it->first == "env" && value.type == Value::Type::String) {
                options.cleanEnv = *value.text == "clean";
            } else if (it->first == "envClean" && value.type == Value::Type::Bool) {
                options.cleanEnv = value.boolean;
            } else if (it->first == "killTree" && value.type == Value::Type::Bool) {
                options.killTree = value.boolean;
            } else if (it->first == "audit" && value.type == Value::Type::Bool) {
                options.audit = value.boolean;
            }
        }
    }

}

Value processResult(Interpreter& interp, const process::Result& result,
                    const Span& span) {
    if (!result.started) {
        interp.runtimeError(span, ErrorCodes::format("E409", std::string("process execution failed: ") + result.error));
    }
    std::shared_ptr<std::vector<Value> > output =
        std::make_shared<std::vector<Value> >();
    output->push_back(Value::makeInt(result.code));
    output->push_back(Value::makeString(result.out));
    output->push_back(Value::makeString(result.err));
    return Value::makeArray(output);
}

Value processCall(Interpreter& interp, std::vector<Value>& args,
                  const Span& span, bool shell) {
    std::vector<std::string> argv;
    process::Options options;
    readProcessRequest(interp, args, span, shell, argv, options);
    return processResult(interp, process::run(argv, options, shell), span);
}

Value processSpawnCall(Interpreter& interp, std::vector<Value>& args,
                       const Span& span, bool shell) {
    std::vector<std::string> argv;
    process::Options options;
    readProcessRequest(interp, args, span, shell, argv, options);
    return Value::makeInt(process::spawn(argv, options, shell));
}

Value processWaitCall(Interpreter& interp, std::vector<Value>& args,
                      const Span& span) {
    if (args.size() != 1 || args[0].type != Value::Type::Int) {
        interp.runtimeError(span, ErrorCodes::format(
            "E410", "process.wait(handle) expects an integer handle"));
    }
    process::Result result;
    if (!process::wait(static_cast<int>(args[0].integer), result)) {
        interp.runtimeError(span, ErrorCodes::format(
            "E411", "process.wait() got an unknown process handle"));
    }
    return processResult(interp, result, span);
}

Value processKillCall(Interpreter& interp, std::vector<Value>& args,
                      const Span& span) {
    if (args.size() != 1 || args[0].type != Value::Type::Int) {
        interp.runtimeError(span, ErrorCodes::format(
            "E410", "process.kill(handle) expects an integer handle"));
    }
    return Value::makeBool(process::cancel(static_cast<int>(args[0].integer)));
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
    defineNative("csrf_token", 0, [](Interpreter& interp, std::vector<Value>&,
                                     const Span& span) {
        return csrfTokenCall(interp, span);
    });
    defineNative("csrf_verify", 1, [](Interpreter& interp,
                                      std::vector<Value>& args,
                                      const Span& span) {
        return csrfVerifyCall(interp, args, span);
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
    installTestNamespace();
    installMathNamespace();
    installTimeNamespace();
    installJsonNamespace();
    installHttpNamespace();
    installSqliteNamespace();
    installDbNamespace();
    installSysNamespace();
    installMissingNamespaces();
    installExtendedNamespaces();
    installScriptApiNamespaces();
    installDerivedApiNamespaces();
    installCanonicalAliases();
    if (hasRequest_) installRequestGlobals();

}

int Interpreter::addTimer(const Value& callback, long long delayMs,
                          int periodMs, const Span& span) {
    if (callback.type != Value::Type::Callable) {
        runtimeError(span, "setTimeout() expects a function");
    }
    TimerEntry entry;
    entry.id = nextTimerId_++;
    entry.due = platform::monotonicMilliseconds() + delayMs;
    entry.period = periodMs;
    entry.callback = callback.callable;
    timers_.push_back(entry);
    return entry.id;
}

bool Interpreter::cancelTimer(int id) {
    for (std::size_t i = 0; i < timers_.size(); ++i) {
        if (timers_[i].id == id) {
            timers_.erase(timers_.begin() + static_cast<std::ptrdiff_t>(i));
            return true;
        }
    }
    return false;
}

bool Interpreter::runDueTimers() {
    bool ran = false;
    long long now = platform::monotonicMilliseconds();
    for (std::size_t i = 0; i < timers_.size();) {
        TimerEntry entry = timers_[i];
        if (entry.due > now) { ++i; continue; }
        if (entry.period > 0) {
            timers_[i].due = now + entry.period;
            ++i;
        } else {
            timers_.erase(timers_.begin() + static_cast<std::ptrdiff_t>(i));
        }
        std::vector<Value> args;
        Span span(0, static_cast<int>(source_.size()));
        entry.callback->call(*this, args, span);
        ran = true;
        now = platform::monotonicMilliseconds();
    }
    return ran;
}

bool Interpreter::hasTimers() const { return !timers_.empty(); }

std::vector<std::pair<int, int> > Interpreter::timerSnapshot() const {
    std::vector<std::pair<int, int> > out;
    for (std::size_t i = 0; i < timers_.size(); ++i)
        out.push_back(std::make_pair(timers_[i].id, timers_[i].period));
    return out;
}

void Interpreter::installSysNamespace() {
    auto makeNamespace = [](const char* name, bool processAlias) {
        std::shared_ptr<Namespace> ns = std::make_shared<Namespace>();
        ns->name = name;

        auto add = [&](const std::string& field, int arity, NativeFn fn) {
            std::shared_ptr<NativeFunction> native =
                std::make_shared<NativeFunction>();
            native->fname = field;
            native->fixedArity = arity;
            native->fn = fn;
            ns->members[field] = Value::makeCallable(native);
        };

        add("env", 1, [](Interpreter&, std::vector<Value>& args,
                         const Span&) -> Value {
            std::string key = args[0].type == Value::Type::String
                                  ? *args[0].text
                                  : std::string();
            return Value::makeString(fs::getEnv(key, ""));
        });
        add("platform", 0, [](Interpreter&, std::vector<Value>&,
                              const Span&) -> Value {
            return Value::makeString(platform::name());
        });
        add("pid", 0, [](Interpreter&, std::vector<Value>&,
                         const Span&) -> Value {
            return Value::makeInt(static_cast<long long>(platform::processId()));
        });
        add("arch", 0, [](Interpreter&, std::vector<Value>&,
                          const Span&) -> Value {
            return Value::makeString(platform::name());
        });
        add("home", 0, [](Interpreter&, std::vector<Value>&,
                          const Span&) -> Value {
            return Value::makeString(fs::getEnv("HOME", ""));
        });
        add("tmp", 0, [](Interpreter&, std::vector<Value>&,
                         const Span&) -> Value {
            return Value::makeString(fs::getEnv("TEMP", "/tmp"));
        });
        add("uptime", 0, [](Interpreter&, std::vector<Value>&,
                            const Span&) -> Value {
            return Value::makeInt(static_cast<long long>(
                platform::monotonicMilliseconds() / 1000));
        });
        add("version", 0, [](Interpreter&, std::vector<Value>&,
                             const Span&) -> Value {
            return Value::makeString(APEX3_VERSION);
        });
        add("run", -1, [](Interpreter& interp, std::vector<Value>& args,
                          const Span& span) -> Value {
            return processCall(interp, args, span, false);
        });
        add("shell", -1, [](Interpreter& interp, std::vector<Value>& args,
                            const Span& span) -> Value {
            return processCall(interp, args, span, true);
        });
        add("spawn", -1, [](Interpreter& interp, std::vector<Value>& args,
                            const Span& span) -> Value {
            return processSpawnCall(interp, args, span, false);
        });
        add("wait", -1, [](Interpreter& interp, std::vector<Value>& args,
                           const Span& span) -> Value {
            return processWaitCall(interp, args, span);
        });
        add("kill", -1, [](Interpreter& interp, std::vector<Value>& args,
                           const Span& span) -> Value {
            return processKillCall(interp, args, span);
        });
        if (processAlias) {
            add("exit", 1, [](Interpreter& interp, std::vector<Value>& args,
                              const Span& span) -> Value {
                if (args[0].type != Value::Type::Int) {
                    interp.runtimeError(span, "sys.exit() expects an integer code");
                }
                if (interp.hasRequest()) {
                    interp.runtimeError(span, ErrorCodes::format(
                        "E412", "exit() is not allowed while handling a server request"));
                }
                std::exit(static_cast<int>(args[0].integer));
                return Value::makeNil();
            });
        }
        return ns;
    };

    globals_->define("sys", Value::makeNamespace(makeNamespace("sys", false)));
    globals_->define("process",
                     Value::makeNamespace(makeNamespace("process", true)));
    globals_->define("os", Value::makeNamespace(makeNamespace("os", false)));
}

// Namespaces that existed only in the VM engine. Keeping them here (with the
// same legacy field names) restores VM ≡ tree parity for the canonical names
// installed from ApiNames.
void Interpreter::installMissingNamespaces() {
    auto make = [](const char* name) {
        std::shared_ptr<Namespace> ns = std::make_shared<Namespace>();
        ns->name = name;
        return ns;
    };
    auto add = [](std::shared_ptr<Namespace> ns, const std::string& field,
                  int arity, NativeFn fn) {
        std::shared_ptr<NativeFunction> native =
            std::make_shared<NativeFunction>();
        native->fname = field;
        native->fixedArity = arity;
        native->fn = fn;
        ns->members[field] = Value::makeCallable(native);
    };

    // security (canonical csrf.token/csrf.verify come from ApiNames)
    std::shared_ptr<Namespace> securityNs = make("security");
    add(securityNs, "csrfToken", 0,
        [](Interpreter& interp, std::vector<Value>&,
           const Span& span) -> Value {
            return csrfTokenCall(interp, span);
        });
    add(securityNs, "csrfVerify", 1,
        [](Interpreter& interp, std::vector<Value>& args,
           const Span& span) -> Value {
            return csrfVerifyCall(interp, args, span);
        });
    add(securityNs, "csrfField", 0,
        [](Interpreter& interp, std::vector<Value>&,
           const Span& span) -> Value {
            return csrfFieldCall(interp, span);
        });
    globals_->define("security", Value::makeNamespace(securityNs));

    // response.json(value [, status]) — canonical alias: res.json
    std::shared_ptr<Namespace> responseNs = make("response");
    add(responseNs, "json", -1,
        [](Interpreter& interp, std::vector<Value>& args,
           const Span& span) -> Value {
            if (args.size() < 1 || args.size() > 2) {
                interp.runtimeError(span,
                    "res.json(value [, status]) has an invalid signature");
            }
            if (args.size() == 2) {
                if (args[1].type != Value::Type::Int) {
                    interp.runtimeError(span, "res.json() status must be an integer");
                }
                interp.setResponseStatus(static_cast<int>(args[1].integer));
            }
            interp.setResponseHeader("Content-Type", "application/json");
            return Value::makeString(
                jsonStringifyInterp(interp, args[0], span, "res.json"));
        });
    globals_->define("response", Value::makeNamespace(responseNs));

    // sessions.regenerate() — fresh id, empty session, fresh CSRF token.
    std::shared_ptr<Namespace> sessionsNs = make("sessions");
    add(sessionsNs, "regenerate", 0,
        [](Interpreter& interp, std::vector<Value>&,
           const Span&) -> Value {
            RequestData& req = interp.mutableRequestData();
            std::map<std::string, std::string>::const_iterator old =
                req.session.find("_sid");
            if (old != req.session.end() && !old->second.empty())
                sessionstore::scriptStore().clear(old->second);
            req.session.clear();
            std::string id = randomHex(16);
            req.session["_sid"] = id;
            if (interp.config().security.csrf) {
                req.session["_csrf"] = randomHex(16);
            }
            req.sessionDirty = true;
            return Value::makeString(id);
        });
    globals_->define("sessions", Value::makeNamespace(sessionsNs));

    // requests.json() — parse an application/json request body.
    std::shared_ptr<Namespace> requestsNs = make("requests");
    add(requestsNs, "json", 0,
        [](Interpreter& interp, std::vector<Value>&,
           const Span& span) -> Value {
            if (!interp.hasRequest()) {
                interp.runtimeError(span,
                    "E417: req.json() is only available in server mode");
            }
            return parseJsonInterp(interp, interp.requestData().body, span,
                                   "req.json");
        });
    globals_->define("requests", Value::makeNamespace(requestsNs));

    // crypto — the tree engine previously had none, which broke VM ≡ tree
    // parity for every crypto.* call. Same field names and algorithms as VM.
    std::shared_ptr<Namespace> cryptoNs = make("crypto");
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
    auto base64Decode = [](const std::string& data) -> std::string {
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
                buf += static_cast<char>((bits >> bitcount) & 0xFF);
            }
        }
        return buf;
    };
    auto hexEncode = [](const std::string& data) -> std::string {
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
    auto hexDecode = [](const std::string& hex) -> std::string {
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
    add(cryptoNs, "sha256", 1,
        [](Interpreter& interp, std::vector<Value>& args,
           const Span& span) -> Value {
            if (args[0].type != Value::Type::String) {
                interp.runtimeError(span, "crypto.sha256() expects a string");
            }
            return Value::makeString(sha256Hex(*args[0].text));
        });
    add(cryptoNs, "hmacSha256", 2,
        [](Interpreter& interp, std::vector<Value>& args,
           const Span& span) -> Value {
            if (args[0].type != Value::Type::String ||
                args[1].type != Value::Type::String) {
                interp.runtimeError(span,
                    "crypto.hmacSha256() expects two strings");
            }
            return Value::makeString(hmacSha256Hex(*args[0].text, *args[1].text));
        });
    add(cryptoNs, "randomBytes", 1,
        [](Interpreter& interp, std::vector<Value>& args,
           const Span& span) -> Value {
            if (args[0].type != Value::Type::Int) {
                interp.runtimeError(span, "crypto.randomBytes() expects an integer");
            }
            if (args[0].integer < 0) {
                interp.runtimeError(span, "crypto.randomBytes() cannot be negative");
            }
            return Value::makeString(
                randomHex(static_cast<std::size_t>(args[0].integer)));
        });
    add(cryptoNs, "constantTimeEquals", 2,
        [](Interpreter& interp, std::vector<Value>& args,
           const Span& span) -> Value {
            if (args[0].type != Value::Type::String ||
                args[1].type != Value::Type::String) {
                interp.runtimeError(span,
                    "crypto.constantTimeEquals() expects two strings");
            }
            return Value::makeBool(constantTimeEquals(*args[0].text, *args[1].text));
        });
    add(cryptoNs, "base64Encode", 1, [base64Encode](Interpreter& interp,
        std::vector<Value>& args, const Span& span) -> Value {
            if (args[0].type != Value::Type::String) {
                interp.runtimeError(span, "crypto.base64Encode() expects a string");
            }
            return Value::makeString(base64Encode(*args[0].text));
        });
    add(cryptoNs, "base64Decode", 1, [base64Decode](Interpreter& interp,
        std::vector<Value>& args, const Span& span) -> Value {
            if (args[0].type != Value::Type::String) {
                interp.runtimeError(span, "crypto.base64Decode() expects a string");
            }
            return Value::makeString(base64Decode(*args[0].text));
        });
    add(cryptoNs, "passwordHash", 1, [hexEncode, hexDecode](Interpreter& interp,
        std::vector<Value>& args, const Span& span) -> Value {
            if (args[0].type != Value::Type::String) {
                interp.runtimeError(span, "crypto.passwordHash() expects a string");
            }
            const int iterations = 100000;
            std::string salt = randomHex(16);
            std::string key = pbkdf2Sha256(*args[0].text, hexDecode(salt),
                                           iterations, 32);
            return Value::makeString("$apex3$" + std::to_string(iterations) +
                                     "$" + salt + "$" + hexEncode(key));
        });
    add(cryptoNs, "passwordVerify", 2, [hexEncode, hexDecode](Interpreter& interp,
        std::vector<Value>& args, const Span& span) -> Value {
            if (args[0].type != Value::Type::String ||
                args[1].type != Value::Type::String) {
                interp.runtimeError(span,
                    "crypto.passwordVerify() expects two strings");
            }
            const std::string& encoded = *args[1].text;
            if (encoded.compare(0, 7, "$apex3$") != 0) return Value::makeBool(false);
            std::string rest = encoded.substr(7);
            std::size_t first = rest.find('$');
            std::size_t second = rest.find('$', first + 1);
            if (first == std::string::npos || second == std::string::npos) {
                return Value::makeBool(false);
            }
            int iterations = std::atoi(rest.substr(0, first).c_str());
            if (iterations <= 0) return Value::makeBool(false);
            std::string salt = rest.substr(first + 1, second - first - 1);
            std::string hash = rest.substr(second + 1);
            std::string key = pbkdf2Sha256(*args[0].text, hexDecode(salt),
                                           iterations, 32);
            return Value::makeBool(constantTimeEquals(hexEncode(key), hash));
        });
    add(cryptoNs, "uuid", 0, [](Interpreter&, std::vector<Value>&,
                               const Span&) -> Value {
        return Value::makeString(uuidV4());
    });
    add(cryptoNs, "sign", 2, [](Interpreter& interp, std::vector<Value>& args,
                               const Span& span) -> Value {
        if (args[0].type != Value::Type::String ||
            args[1].type != Value::Type::String)
            interp.runtimeError(span, "crypto.sign() expects two strings");
        return Value::makeString(hmacSha256Hex(*args[0].text, *args[1].text));
    });
    add(cryptoNs, "check", 3, [](Interpreter& interp, std::vector<Value>& args,
                                const Span& span) -> Value {
        if (args[0].type != Value::Type::String ||
            args[1].type != Value::Type::String ||
            args[2].type != Value::Type::String)
            interp.runtimeError(span, "crypto.check() expects three strings");
        std::string expected = hmacSha256Hex(*args[0].text, *args[1].text);
        return Value::makeBool(constantTimeEquals(expected, *args[2].text));
    });
    globals_->define("crypto", Value::makeNamespace(cryptoNs));

    // fs
    std::shared_ptr<Namespace> fsNs = make("fs");
    add(fsNs, "readFile", 1, [](Interpreter& interp, std::vector<Value>& args,
                                const Span& span) -> Value {
        if (args[0].type != Value::Type::String)
            interp.runtimeError(span, "fs.readFile() expects a string path");
        std::string data;
        if (!fs::readFileBytes(*args[0].text, data))
            interp.runtimeError(span, "fs.readFile() could not read file: " +
                                          *args[0].text);
        return Value::makeString(data);
    });
    add(fsNs, "writeFile", 2, [](Interpreter& interp, std::vector<Value>& args,
                                 const Span& span) -> Value {
        if (args[0].type != Value::Type::String)
            interp.runtimeError(span, "fs.writeFile() expects a string path");
        if (args[1].type != Value::Type::String)
            interp.runtimeError(span, "fs.writeFile() expects a string content");
        if (!fs::writeFileBytes(*args[0].text, *args[1].text))
            interp.runtimeError(span, "fs.writeFile() could not write file: " +
                                          *args[0].text);
        return Value::makeNil();
    });
    add(fsNs, "exists", 1, [](Interpreter& interp, std::vector<Value>& args,
                              const Span& span) -> Value {
        if (args[0].type != Value::Type::String)
            interp.runtimeError(span, "fs.exists() expects a string path");
        return Value::makeBool(fs::exists(*args[0].text));
    });
    add(fsNs, "mkdir", 1, [](Interpreter& interp, std::vector<Value>& args,
                             const Span& span) -> Value {
        if (args[0].type != Value::Type::String)
            interp.runtimeError(span, "fs.mkdir() expects a string path");
        if (!fs::createDirectories(*args[0].text))
            interp.runtimeError(span, "fs.mkdir() could not create directory: " +
                                          *args[0].text);
        return Value::makeNil();
    });
    add(fsNs, "appendFile", 2, [](Interpreter& interp,
                                  std::vector<Value>& args,
                                  const Span& span) -> Value {
        if (args[0].type != Value::Type::String)
            interp.runtimeError(span, "fs.appendFile() expects a string path");
        if (args[1].type != Value::Type::String)
            interp.runtimeError(span, "fs.appendFile() expects a string content");
        if (!fs::appendFileBytes(*args[0].text, *args[1].text))
            interp.runtimeError(span, "fs.appendFile() could not write file: " +
                                          *args[0].text);
        return Value::makeNil();
    });
    add(fsNs, "list", 1, [](Interpreter& interp, std::vector<Value>& args,
                            const Span& span) -> Value {
        if (args[0].type != Value::Type::String)
            interp.runtimeError(span, "fs.list() expects a string path");
        std::shared_ptr<std::vector<Value> > items =
            std::make_shared<std::vector<Value> >();
        std::vector<fs::DirEntry> entries = fs::listDirectory(*args[0].text);
        for (std::size_t i = 0; i < entries.size(); ++i) {
            std::shared_ptr<Namespace> entry = std::make_shared<Namespace>();
            entry->name = "DirEntry";
            entry->members["name"] = Value::makeString(entries[i].name);
            entry->members["isDirectory"] =
                Value::makeBool(entries[i].isDirectory);
            items->push_back(Value::makeNamespace(entry));
        }
        return Value::makeArray(items);
    });
    add(fsNs, "stat", 1, [](Interpreter& interp, std::vector<Value>& args,
                            const Span& span) -> Value {
        if (args[0].type != Value::Type::String)
            interp.runtimeError(span, "fs.stat() expects a string path");
        fs::Stat info = fs::stat(*args[0].text);
        std::shared_ptr<Namespace> result = std::make_shared<Namespace>();
        result->name = "Stat";
        result->members["exists"] = Value::makeBool(info.exists);
        result->members["size"] = Value::makeInt(info.size);
        result->members["modified"] = Value::makeInt(info.modified);
        result->members["isDirectory"] =
            Value::makeBool(fs::isDirectory(*args[0].text));
        return Value::makeNamespace(result);
    });
    add(fsNs, "remove", 1, [](Interpreter& interp, std::vector<Value>& args,
                              const Span& span) -> Value {
        if (args[0].type != Value::Type::String)
            interp.runtimeError(span, "fs.remove() expects a string path");
        const std::string path = *args[0].text;
        bool ok = fs::isDirectory(path) ? fs::removeDirectoryRecursive(path)
                                        : fs::removeFile(path);
        if (!ok)
            interp.runtimeError(span, "fs.remove() could not remove: " + path);
        return Value::makeNil();
    });
    add(fsNs, "copy", 2, [](Interpreter& interp, std::vector<Value>& args,
                            const Span& span) -> Value {
        if (args[0].type != Value::Type::String)
            interp.runtimeError(span, "fs.copy() expects a string source");
        if (args[1].type != Value::Type::String)
            interp.runtimeError(span, "fs.copy() expects a string destination");
        if (!fs::copyFile(*args[0].text, *args[1].text, true))
            interp.runtimeError(span, "fs.copy() could not copy " +
                                          *args[0].text + " to " + *args[1].text);
        return Value::makeNil();
    });
    add(fsNs, "glob", 1, [](Interpreter& interp, std::vector<Value>& args,
                            const Span& span) -> Value {
        if (args[0].type != Value::Type::String)
            interp.runtimeError(span, "fs.glob() expects a string pattern");
        std::vector<std::string> matches = fs::glob(*args[0].text);
        std::shared_ptr<std::vector<Value> > items =
            std::make_shared<std::vector<Value> >();
        for (std::size_t i = 0; i < matches.size(); ++i)
            items->push_back(Value::makeString(matches[i]));
        return Value::makeArray(items);
    });
    add(fsNs, "readJson", 1, [](Interpreter& interp, std::vector<Value>& args,
                                const Span& span) -> Value {
        if (args[0].type != Value::Type::String)
            interp.runtimeError(span, "fs.readJson() expects a path");
        std::string text;
        if (!fs::readFileBytes(*args[0].text, text))
            interp.runtimeError(span, "fs.readJson() could not read " + *args[0].text);
        return parseJsonInterp(interp, text, span, "fs.readJson");
    });
    add(fsNs, "writeJson", 2, [](Interpreter& interp, std::vector<Value>& args,
                                 const Span& span) -> Value {
        if (args[0].type != Value::Type::String)
            interp.runtimeError(span, "fs.writeJson() expects a path");
        std::string text = jsonStringifyInterp(interp, args[1], span, "fs.writeJson");
        if (!fs::writeFileBytes(*args[0].text, text))
            interp.runtimeError(span, "fs.writeJson() could not write " + *args[0].text);
        return Value::makeNil();
    });
    globals_->define("fs", Value::makeNamespace(fsNs));

    // path
    std::shared_ptr<Namespace> pathNs = make("path");
    add(pathNs, "join", 2, [](Interpreter& interp, std::vector<Value>& args,
                              const Span& span) -> Value {
        if (args[0].type != Value::Type::String ||
            args[1].type != Value::Type::String) {
            interp.runtimeError(span, "path.join() expects two strings");
            return Value::makeNil();
        }
        std::string result = *args[0].text;
        if (!result.empty() && result[result.size() - 1] != '/' &&
            result[result.size() - 1] != '\\') {
            result += '/';
        }
        result += *args[1].text;
        return Value::makeString(result);
    });
    add(pathNs, "dirname", 1, [](Interpreter& interp, std::vector<Value>& args,
                                 const Span& span) -> Value {
        if (args[0].type != Value::Type::String)
            interp.runtimeError(span, "path.dirname() expects a string");
        return Value::makeString(fs::parent(*args[0].text));
    });
    add(pathNs, "basename", 1, [](Interpreter& interp, std::vector<Value>& args,
                                  const Span& span) -> Value {
        if (args[0].type != Value::Type::String)
            interp.runtimeError(span, "path.basename() expects a string");
        return Value::makeString(fs::filename(*args[0].text));
    });
    add(pathNs, "ext", 1, [](Interpreter& interp, std::vector<Value>& args,
                             const Span& span) -> Value {
        if (args[0].type != Value::Type::String)
            interp.runtimeError(span, "path.ext() expects a string");
        return Value::makeString(fs::extension(*args[0].text));
    });
    add(pathNs, "normalize", 1, [](Interpreter& interp, std::vector<Value>& args,
                                   const Span& span) -> Value {
        if (args[0].type != Value::Type::String)
            interp.runtimeError(span, "path.normalize() expects a string");
        std::string value = *args[0].text;
        for (std::size_t i = 0; i < value.size(); ++i)
            if (value[i] == '\\') value[i] = '/';
        return Value::makeString(value);
    });
    globals_->define("path", Value::makeNamespace(pathNs));

    // console / log
    std::shared_ptr<Namespace> consoleNs = make("console");
    add(consoleNs, "log", -1, [](Interpreter& interp, std::vector<Value>& args,
                                 const Span&) -> Value {
        for (std::size_t i = 0; i < args.size(); ++i) {
            if (i) interp.out_ << ' ';
            interp.emitValue(args[i]);
        }
        return Value::makeNil();
    });
    add(consoleNs, "error", -1, [](Interpreter& interp, std::vector<Value>& args,
                                   const Span&) -> Value {
        for (std::size_t i = 0; i < args.size(); ++i) {
            if (i) interp.out_ << ' ';
            interp.emitValue(args[i]);
        }
        interp.out_ << '\n';
        return Value::makeNil();
    });
    const char* consoleLineLevels[] = {"warn", "info", "debug"};
    for (std::size_t i = 0;
         i < sizeof(consoleLineLevels) / sizeof(consoleLineLevels[0]); ++i) {
        add(consoleNs, consoleLineLevels[i], -1,
            [](Interpreter& interp, std::vector<Value>& args,
               const Span&) -> Value {
                for (std::size_t j = 0; j < args.size(); ++j) {
                    if (j) interp.out_ << ' ';
                    interp.emitValue(args[j]);
                }
                interp.out_ << '\n';
                return Value::makeNil();
            });
    }
    add(consoleNs, "table", 1, [](Interpreter& interp,
                                  std::vector<Value>& args,
                                  const Span& span) -> Value {
        if (args[0].type != Value::Type::Array)
            interp.runtimeError(span, "console.table() expects an array");
        for (std::size_t i = 0; i < args[0].array->size(); ++i) {
            if (i) interp.out_ << '\n';
            interp.emitValue((*args[0].array)[i]);
        }
        return Value::makeNil();
    });
    add(consoleNs, "clear", 0, [](Interpreter& interp, std::vector<Value>&,
                                  const Span&) -> Value {
        interp.out_ << "\033[2J\033[H";
        return Value::makeNil();
    });
    globals_->define("console", Value::makeNamespace(consoleNs));

    // encoding
    std::shared_ptr<Namespace> encodingNs = make("encoding");
    add(encodingNs, "urlEncode", 1, [](Interpreter& interp,
                                       std::vector<Value>& args,
                                       const Span& span) -> Value {
        if (args[0].type != Value::Type::String)
            interp.runtimeError(span, "encoding.urlEncode() expects a string");
        static const char* hex = "0123456789ABCDEF";
        std::string out;
        for (std::size_t i = 0; i < args[0].text->size(); ++i) {
            unsigned char c = static_cast<unsigned char>((*args[0].text)[i]);
            if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                (c >= '0' && c <= '9') || c == '-' || c == '_' ||
                c == '.' || c == '~') {
                out += static_cast<char>(c);
            } else if (c == ' ') {
                out += '+';
            } else {
                out += '%'; out += hex[(c >> 4) & 0xF]; out += hex[c & 0xF];
            }
        }
        return Value::makeString(out);
    });
    add(encodingNs, "urlDecode", 1, [](Interpreter& interp,
                                       std::vector<Value>& args,
                                       const Span& span) -> Value {
        if (args[0].type != Value::Type::String)
            interp.runtimeError(span, "encoding.urlDecode() expects a string");
        return Value::makeString(percentDecode(*args[0].text));
    });
    add(encodingNs, "hex", 1, [](Interpreter& interp,
                                 std::vector<Value>& args,
                                 const Span& span) -> Value {
        if (args[0].type != Value::Type::String)
            interp.runtimeError(span, "encoding.hex() expects a string");
        return Value::makeString(encoding::hexEncode(*args[0].text));
    });
    add(encodingNs, "unhex", 1, [](Interpreter& interp,
                                   std::vector<Value>& args,
                                   const Span& span) -> Value {
        if (args[0].type != Value::Type::String)
            interp.runtimeError(span, "encoding.unhex() expects a string");
        std::string bytes;
        if (!encoding::hexDecode(*args[0].text, bytes))
            interp.runtimeError(span, "encoding.unhex() expects a valid hex string");
        return Value::makeString(bytes);
    });
    globals_->define("encoding", Value::makeNamespace(encodingNs));

    // validation (canonical aliases live under `check`)
    std::shared_ptr<Namespace> validationNs = make("validation");
    add(validationNs, "required", 1, [](Interpreter&,
                                        std::vector<Value>& args,
                                        const Span&) -> Value {
        if (args[0].type == Value::Type::Nil) return Value::makeBool(false);
        if (args[0].type == Value::Type::Bool) return Value::makeBool(args[0].boolean);
        if (args[0].type == Value::Type::Int) return Value::makeBool(args[0].integer != 0);
        if (args[0].type == Value::Type::Float) return Value::makeBool(args[0].number != 0.0);
        if (args[0].type == Value::Type::String) return Value::makeBool(!args[0].text->empty());
        return Value::makeBool(true);
    });
    add(validationNs, "email", 1, [](Interpreter&,
                                     std::vector<Value>& args,
                                     const Span&) -> Value {
        if (args[0].type != Value::Type::String)
            return Value::makeBool(false);
        return Value::makeBool(validation::isEmail(*args[0].text));
    });
    auto minMaxCheck = [](Interpreter& interp, std::vector<Value>& args,
                          const Span& span, bool wantMin) -> Value {
        if (args[1].type != Value::Type::Int)
            interp.runtimeError(span, "check.min()/check.max() expects an integer bound");
        if (args[0].type == Value::Type::Int)
            return Value::makeBool(wantMin ? args[0].integer >= args[1].integer
                                           : args[0].integer <= args[1].integer);
        if (args[0].type == Value::Type::String)
            return Value::makeBool(wantMin
                ? args[0].text->size() >= static_cast<std::size_t>(args[1].integer)
                : args[0].text->size() <= static_cast<std::size_t>(args[1].integer));
        interp.runtimeError(span, "check.min()/check.max() expects a string or number");
        return Value::makeBool(false);
    };
    add(validationNs, "min", 2, [minMaxCheck](Interpreter& interp,
                                              std::vector<Value>& args,
                                              const Span& span) -> Value {
        return minMaxCheck(interp, args, span, true);
    });
    add(validationNs, "max", 2, [minMaxCheck](Interpreter& interp,
                                              std::vector<Value>& args,
                                              const Span& span) -> Value {
        return minMaxCheck(interp, args, span, false);
    });
    add(validationNs, "int", 1, [](Interpreter&, std::vector<Value>& args,
                                   const Span&) -> Value {
        if (args[0].type == Value::Type::Int) return Value::makeBool(true);
        if (args[0].type != Value::Type::String) return Value::makeBool(false);
        return Value::makeBool(validation::isInt(*args[0].text));
    });
    add(validationNs, "range", 3, [](Interpreter& interp,
                                     std::vector<Value>& args,
                                     const Span& span) -> Value {
        if (args[0].type != Value::Type::String ||
            (args[1].type != Value::Type::Int && args[1].type != Value::Type::Float) ||
            (args[2].type != Value::Type::Int && args[2].type != Value::Type::Float)) {
            interp.runtimeError(span, "check.range() expects a string and numeric bounds");
        }
        double min = args[1].type == Value::Type::Int
                         ? static_cast<double>(args[1].integer) : args[1].number;
        double max = args[2].type == Value::Type::Int
                         ? static_cast<double>(args[2].integer) : args[2].number;
        return Value::makeBool(validation::inRange(*args[0].text, min, max));
    });
    add(validationNs, "regex", 2, [](Interpreter& interp,
                                     std::vector<Value>& args,
                                     const Span& span) -> Value {
        if (args[0].type != Value::Type::String || args[1].type != Value::Type::String)
            interp.runtimeError(span, "check.regex() expects two strings");
        return Value::makeBool(validation::matchesRegex(*args[0].text, *args[1].text));
    });
    add(validationNs, "oneOf", 2, [](Interpreter& interp,
                                     std::vector<Value>& args,
                                     const Span& span) -> Value {
        if (args[0].type != Value::Type::String || args[1].type != Value::Type::Array)
            interp.runtimeError(span, "check.oneOf() expects a string and an array");
        std::vector<std::string> choices;
        for (std::size_t i = 0; i < args[1].array->size(); ++i) {
            if ((*args[1].array)[i].type == Value::Type::String)
                choices.push_back(*(*args[1].array)[i].text);
        }
        return Value::makeBool(validation::isOneOf(*args[0].text, choices));
    });
    add(validationNs, "url", 1, [](Interpreter& interp,
                                   std::vector<Value>& args,
                                   const Span& span) -> Value {
        if (args[0].type != Value::Type::String)
            interp.runtimeError(span, "check.url() expects a string");
        return Value::makeBool(validation::isUrl(*args[0].text));
    });
    add(validationNs, "collect", 2, [](Interpreter& interp,
                                       std::vector<Value>& args,
                                       const Span& span) -> Value {
        if (args[0].type != Value::Type::String || args[1].type != Value::Type::Array)
            interp.runtimeError(span, "check.collect() expects a string and an array of rules");
        std::vector<std::string> rules;
        for (std::size_t i = 0; i < args[1].array->size(); ++i) {
            if ((*args[1].array)[i].type == Value::Type::String)
                rules.push_back(*(*args[1].array)[i].text);
        }
        std::vector<bool> results = validation::collect(*args[0].text, rules);
        std::shared_ptr<std::vector<Value> > out = std::make_shared<std::vector<Value> >();
        for (std::size_t i = 0; i < results.size(); ++i)
            out->push_back(Value::makeBool(results[i]));
        return Value::makeArray(out);
    });
    auto boolArrayCheck = [](Interpreter& interp, std::vector<Value>& args,
                             const Span& span, bool wantAll) -> Value {
        if (args[0].type != Value::Type::Array)
            interp.runtimeError(span, "check.all()/check.any() expects an array");
        if (args[0].array->empty()) return Value::makeBool(wantAll);
        for (std::size_t i = 0; i < args[0].array->size(); ++i) {
            bool value = isTruthy((*args[0].array)[i]);
            if (wantAll && !value) return Value::makeBool(false);
            if (!wantAll && value) return Value::makeBool(true);
        }
        return Value::makeBool(!wantAll);
    };
    add(validationNs, "all", 1, [boolArrayCheck](Interpreter& interp,
                                                 std::vector<Value>& args,
                                                 const Span& span) -> Value {
        return boolArrayCheck(interp, args, span, true);
    });
    add(validationNs, "any", 1, [boolArrayCheck](Interpreter& interp,
                                                 std::vector<Value>& args,
                                                 const Span& span) -> Value {
        return boolArrayCheck(interp, args, span, false);
    });
    globals_->define("validation", Value::makeNamespace(validationNs));

    // upload — safe multipart access, same contract in both engines.
    std::shared_ptr<Namespace> uploadNs = make("upload");
    auto findPart = [](Interpreter& interp, std::vector<Value>& args,
                       const Span& span) -> const RequestData::FilePart* {
        if (!interp.hasRequest())
            interp.runtimeError(span, "upload.*() is only available in server mode");
        if (args[0].type != Value::Type::String)
            interp.runtimeError(span, "upload() expects a field name");
        const std::vector<RequestData::FilePart>& files = interp.requestData().files;
        for (std::size_t i = 0; i < files.size(); ++i) {
            if (files[i].name == *args[0].text) return &files[i];
        }
        return NULL;
    };
    add(uploadNs, "has", 1, [findPart](Interpreter& interp,
                                       std::vector<Value>& args,
                                       const Span& span) -> Value {
        return Value::makeBool(findPart(interp, args, span) != NULL);
    });
    add(uploadNs, "info", 1, [findPart](Interpreter& interp,
                                        std::vector<Value>& args,
                                        const Span& span) -> Value {
        const RequestData::FilePart* part = findPart(interp, args, span);
        if (!part) return Value::makeNil();
        std::shared_ptr<std::vector<Value> > info = std::make_shared<std::vector<Value> >();
        info->push_back(Value::makeString(part->filename));
        info->push_back(Value::makeString(part->contentType));
        info->push_back(Value::makeInt(static_cast<long long>(part->data.size())));
        return Value::makeArray(info);
    });
    add(uploadNs, "save", 2, [findPart](Interpreter& interp,
                                        std::vector<Value>& args,
                                        const Span& span) -> Value {
        const RequestData::FilePart* part = findPart(interp, args, span);
        if (!part) return Value::makeBool(false);
        if (args[1].type != Value::Type::String)
            interp.runtimeError(span, "upload.save() expects a destination directory");
        std::string path, error;
        if (!upload::save(interp.config().security,
                          interp.config().security.uploadDir, *args[1].text,
                          part->filename, part->data, path, error)) {
            interp.runtimeError(span, error);
        }
        return Value::makeBool(true);
    });
    globals_->define("upload", Value::makeNamespace(uploadNs));

    // csv.parse(text) / csv.stringify(rows) — RFC 4180 style, same in both engines.
    std::shared_ptr<Namespace> csvNs = make("csv");
    add(csvNs, "parse", 1, [](Interpreter& interp, std::vector<Value>& args,
                              const Span& span) -> Value {
        if (args[0].type != Value::Type::String)
            interp.runtimeError(span, "csv.parse() expects a string");
        std::vector<std::vector<std::string> > rows = csv::parse(*args[0].text);
        std::shared_ptr<std::vector<Value> > outer = std::make_shared<std::vector<Value> >();
        for (std::size_t r = 0; r < rows.size(); ++r) {
            std::shared_ptr<std::vector<Value> > row = std::make_shared<std::vector<Value> >();
            for (std::size_t c = 0; c < rows[r].size(); ++c)
                row->push_back(Value::makeString(rows[r][c]));
            outer->push_back(Value::makeArray(row));
        }
        return Value::makeArray(outer);
    });
    add(csvNs, "stringify", 1, [](Interpreter& interp, std::vector<Value>& args,
                                  const Span& span) -> Value {
        if (args[0].type != Value::Type::Array)
            interp.runtimeError(span, "csv.stringify() expects an array of rows");
        std::vector<std::vector<std::string> > rows;
        for (std::size_t r = 0; r < args[0].array->size(); ++r) {
            const Value& rowValue = (*args[0].array)[r];
            if (rowValue.type != Value::Type::Array)
                interp.runtimeError(span, "csv.stringify() expects an array of rows");
            std::vector<std::string> row;
            for (std::size_t c = 0; c < rowValue.array->size(); ++c) {
                const Value& cell = (*rowValue.array)[c];
                row.push_back(cell.type == Value::Type::String
                                  ? *cell.text : interp.stringify(cell));
            }
            rows.push_back(row);
        }
        return Value::makeString(csv::stringify(rows));
    });
    add(csvNs, "objects", 1, [](Interpreter& interp, std::vector<Value>& args,
                                const Span& span) -> Value {
        if (args[0].type != Value::Type::String)
            interp.runtimeError(span, "csv.objects() expects a string");
        std::vector<std::vector<std::string> > rows = csv::parse(*args[0].text);
        if (rows.empty()) return Value::makeArray(std::make_shared<std::vector<Value> >());
        const std::vector<std::string>& header = rows[0];
        std::shared_ptr<std::vector<Value> > out(new std::vector<Value>());
        for (std::size_t r = 1; r < rows.size(); ++r) {
            std::shared_ptr<std::vector<Value> > object(new std::vector<Value>());
            for (std::size_t c = 0; c < header.size(); ++c) {
                std::shared_ptr<std::vector<Value> > pair(new std::vector<Value>());
                pair->push_back(Value::makeString(header[c]));
                pair->push_back(Value::makeString(c < rows[r].size() ? rows[r][c] : ""));
                object->push_back(Value::makeArray(pair));
            }
            out->push_back(Value::makeArray(object));
        }
        return Value::makeArray(out);
    });
    add(csvNs, "fromObjects", 1, [](Interpreter& interp, std::vector<Value>& args,
                                    const Span& span) -> Value {
        if (args[0].type != Value::Type::Array)
            interp.runtimeError(span, "csv.fromObjects() expects an array of objects");
        const std::vector<Value>& objects = *args[0].array;
        std::vector<std::vector<std::string> > rows;
        std::vector<std::string> header;
        for (std::size_t i = 0; i < objects.size(); ++i) {
            if (objects[i].type != Value::Type::Array)
                interp.runtimeError(span, "csv.fromObjects() expects an array of objects");
            const std::vector<Value>& pairs = *objects[i].array;
            if (header.empty()) {
                for (std::size_t j = 0; j < pairs.size(); ++j) {
                    if (pairs[j].type != Value::Type::Array || pairs[j].array->empty() ||
                        (*pairs[j].array)[0].type != Value::Type::String)
                        interp.runtimeError(span, "csv.fromObjects() expects objects");
                    header.push_back(*(*pairs[j].array)[0].text);
                }
                rows.push_back(header);
            }
            std::vector<std::string> row(header.size(), "");
            for (std::size_t j = 0; j < pairs.size(); ++j) {
                const Value& pair = pairs[j];
                if (pair.type != Value::Type::Array || pair.array->size() < 2 ||
                    (*pair.array)[0].type != Value::Type::String)
                    interp.runtimeError(span, "csv.fromObjects() expects objects");
                std::string key = *(*pair.array)[0].text;
                for (std::size_t h = 0; h < header.size(); ++h) {
                    if (header[h] == key) {
                        row[h] = (*pair.array)[1].type == Value::Type::String
                                     ? *(*pair.array)[1].text
                                     : interp.stringify((*pair.array)[1]);
                        break;
                    }
                }
            }
            rows.push_back(row);
        }
        return Value::makeString(csv::stringify(rows));
    });
    globals_->define("csv", Value::makeNamespace(csvNs));

    // route — script-defined handlers collected from routes.apex3.
    std::shared_ptr<Namespace> routeNs = make("route");
    auto registerRoute = [](Interpreter& interp, std::vector<Value>& args,
                            const Span& span, const std::string& method) -> Value {
        if (args.size() != 2 || args[0].type != Value::Type::String ||
            args[1].type != Value::Type::Callable) {
            interp.runtimeError(span,
                "route." + method + "() expects a path and a function");
        }
        ScriptRouteRegistry* registry = interp.mutableRequestData().routeRegistry;
        if (!registry)
            interp.runtimeError(span, "route.*() is only available in routes.apex3");
        ScriptRoute route;
        std::string normalized = method;
        for (std::size_t j = 0; j < normalized.size(); ++j)
            normalized[j] = static_cast<char>(
                std::toupper(static_cast<unsigned char>(normalized[j])));
        route.method = method == "any" ? "*" : normalized;
        route.pattern = *args[0].text;
        route.treeCallback = args[1].callable;
        registry->routes.push_back(route);
        return Value::makeNil();
    };
    std::vector<std::string> routeMethods;
    routeMethods.push_back("get");
    routeMethods.push_back("post");
    routeMethods.push_back("put");
    routeMethods.push_back("delete");
    routeMethods.push_back("patch");
    routeMethods.push_back("any");
    for (std::size_t i = 0; i < routeMethods.size(); ++i) {
        const std::string method = routeMethods[i];
        add(routeNs, method, 2, [registerRoute, method](Interpreter& interp,
                                                        std::vector<Value>& args,
                                                        const Span& span) -> Value {
            return registerRoute(interp, args, span, method);
        });
    }
    add(routeNs, "param", 1, [](Interpreter& interp, std::vector<Value>& args,
                                const Span& span) -> Value {
        if (args[0].type != Value::Type::String)
            interp.runtimeError(span, "route.param() expects a name");
        const std::vector<std::pair<std::string, std::string> >& params =
            interp.requestData().params;
        for (std::size_t i = 0; i < params.size(); ++i) {
            if (params[i].first == *args[0].text)
                return Value::makeString(params[i].second);
        }
        return Value::makeNil();
    });
    add(routeNs, "fallback", 1, [](Interpreter& interp,
                                   std::vector<Value>& args,
                                   const Span& span) -> Value {
        if (args.size() != 1 || args[0].type != Value::Type::Callable)
            interp.runtimeError(span, "route.fallback() expects a function");
        ScriptRouteRegistry* registry = interp.mutableRequestData().routeRegistry;
        if (!registry)
            interp.runtimeError(span, "route.*() is only available in routes.apex3");
        registry->hasFallback = true;
        registry->fallbackTree = args[0].callable;
        return Value::makeNil();
    });
    globals_->define("route", Value::makeNamespace(routeNs));

    // io/conv — canonical homes for the classic output/conversion globals.
    // Globals stay registered unchanged.
    {
        std::shared_ptr<Namespace> ns = make("io");
        add(ns, "write", 1, [](Interpreter& interp, std::vector<Value>& args,
                               const Span&) -> Value {
            interp.emitValue(args[0]);
            return Value::makeNil();
        });
        globals_->define("io", Value::makeNamespace(ns));
    }
    {
        std::shared_ptr<Namespace> ns = make("conv");
        add(ns, "str", 1, [](Interpreter& interp, std::vector<Value>& args,
                             const Span&) -> Value {
            return Value::makeString(interp.stringify(args[0]));
        });
        add(ns, "len", 1, [](Interpreter& interp, std::vector<Value>& args,
                             const Span& span) -> Value {
            const Value& v = args[0];
            if (v.type == Value::Type::Array)
                return Value::makeInt(static_cast<long long>(v.array->size()));
            if (v.type == Value::Type::String)
                return Value::makeInt(static_cast<long long>(v.text->size()));
            interp.runtimeError(span, "conv.len() expects an array or a string");
            return Value::makeNil();
        });
        add(ns, "int", 1, [](Interpreter& interp, std::vector<Value>& args,
                             const Span& span) -> Value {
            const Value& v = args[0];
            if (v.type == Value::Type::Int) return v;
            if (v.type == Value::Type::Float)
                return Value::makeInt(static_cast<long long>(v.number));
            if (v.type == Value::Type::Bool)
                return Value::makeInt(v.boolean ? 1 : 0);
            if (v.type == Value::Type::String)
                return Value::makeInt(std::strtoll(v.text->c_str(), NULL, 10));
            interp.runtimeError(span, "conv.int() cannot convert this value");
            return Value::makeNil();
        });
        globals_->define("conv", Value::makeNamespace(ns));
    }
}

// ---------------------------------------------------------------------------
// Extended server-facing namespaces. Shared C++ helpers keep these byte-for-
// byte identical to the bytecode engine implementations in Stdlib.cpp.
// ---------------------------------------------------------------------------
void Interpreter::installExtendedNamespaces() {
    auto make = [](const char* name) {
        std::shared_ptr<Namespace> ns = std::make_shared<Namespace>();
        ns->name = name;
        return ns;
    };
    auto add = [](std::shared_ptr<Namespace> ns, const std::string& field,
                  int arity, NativeFn fn) {
        std::shared_ptr<NativeFunction> native =
            std::make_shared<NativeFunction>();
        native->fname = field;
        native->fixedArity = arity;
        native->fn = fn;
        ns->members[field] = Value::makeCallable(native);
    };
    auto toPairs = [](Interpreter& interp, const Value& value) -> tpltext::Values {
        tpltext::Values out;
        if (value.type == Value::Type::Instance) {
            for (std::unordered_map<std::string, Value>::const_iterator it =
                     value.instance->fields.begin();
                 it != value.instance->fields.end(); ++it)
                out.push_back(std::make_pair(it->first, interp.stringify(it->second)));
        } else if (value.type == Value::Type::Namespace) {
            for (std::unordered_map<std::string, Value>::const_iterator it =
                     value.ns->members.begin();
                 it != value.ns->members.end(); ++it)
                out.push_back(std::make_pair(it->first, interp.stringify(it->second)));
        } else if (value.type == Value::Type::Array) {
            for (std::size_t i = 0; i < value.array->size(); ++i) {
                const Value& entry = (*value.array)[i];
                if (entry.type == Value::Type::Array && entry.array->size() >= 2)
                    out.push_back(std::make_pair(interp.stringify((*entry.array)[0]),
                                                 interp.stringify((*entry.array)[1])));
            }
        }
        return out;
    };
    auto ensureSid = [](Interpreter& interp) -> std::string {
        RequestData& req = interp.mutableRequestData();
        std::map<std::string, std::string>::const_iterator it =
            req.session.find("_sid");
        if (it != req.session.end() && !it->second.empty()) return it->second;
        std::string id = randomHex(16);
        req.session["_sid"] = id;
        req.sessionDirty = true;
        return id;
    };

    // rate.limit(key, limit, window) — fixed-window counter per key.
    std::shared_ptr<Namespace> rateNs = make("rate");
    add(rateNs, "limit", 3, [](Interpreter& interp, std::vector<Value>& args,
                               const Span& span) -> Value {
        if (args[0].type != Value::Type::String)
            interp.runtimeError(span, "rate.limit() key must be a string");
        if (args[1].type != Value::Type::Int || args[2].type != Value::Type::Int)
            interp.runtimeError(span, "rate.limit() limit and window must be integers");
        if (args[1].integer <= 0 || args[2].integer <= 0)
            interp.runtimeError(span, "rate.limit() limit and window must be positive");
        return Value::makeBool(ratelimit::scriptLimiter().allow(
            *args[0].text, static_cast<int>(args[1].integer),
            static_cast<int>(args[2].integer)));
    });
    add(rateNs, "count", 2, [](Interpreter& interp, std::vector<Value>& args,
                               const Span& span) -> Value {
        if (args[0].type != Value::Type::String)
            interp.runtimeError(span, "rate.count() key must be a string");
        if (args[1].type != Value::Type::Int)
            interp.runtimeError(span, "rate.count() window must be an integer");
        return Value::makeInt(ratelimit::scriptLimiter().count(
            *args[0].text, static_cast<int>(args[1].integer)));
    });
    globals_->define("rate", Value::makeNamespace(rateNs));

    // ws — server-wide live socket hub. Handles come from ws.clients().
    std::shared_ptr<Namespace> wsNs = make("ws");
    add(wsNs, "clients", 0, [](Interpreter&, std::vector<Value>&,
                               const Span&) -> Value {
        std::shared_ptr<std::vector<Value> > out(new std::vector<Value>());
        std::vector<long long> ids = server::ws::clients();
        for (std::size_t i = 0; i < ids.size(); ++i)
            out->push_back(Value::makeInt(ids[i]));
        Value value = Value::makeArray(out);
        return value;
    });
    add(wsNs, "send", 2, [](Interpreter& interp, std::vector<Value>& args,
                            const Span& span) -> Value {
        if (args[0].type != Value::Type::Int)
            interp.runtimeError(span, "ws.send() handle must be an integer");
        if (args[1].type != Value::Type::String)
            interp.runtimeError(span, "ws.send() message must be a string");
        return Value::makeBool(server::ws::send(args[0].integer, *args[1].text));
    });
    add(wsNs, "broadcast", 1, [](Interpreter& interp, std::vector<Value>& args,
                                 const Span& span) -> Value {
        if (args[0].type != Value::Type::String)
            interp.runtimeError(span, "ws.broadcast() message must be a string");
        return Value::makeInt(server::ws::broadcast(*args[0].text));
    });
    add(wsNs, "room", 1, [](Interpreter& interp, std::vector<Value>& args,
                            const Span& span) -> Value {
        if (args[0].type != Value::Type::String)
            interp.runtimeError(span, "ws.room() room name must be a string");
        std::shared_ptr<std::vector<Value> > out(new std::vector<Value>());
        std::vector<long long> ids = server::ws::room(*args[0].text);
        for (std::size_t i = 0; i < ids.size(); ++i)
            out->push_back(Value::makeInt(ids[i]));
        return Value::makeArray(out);
    });
    add(wsNs, "join", 2, [](Interpreter& interp, std::vector<Value>& args,
                            const Span& span) -> Value {
        if (args[0].type != Value::Type::Int)
            interp.runtimeError(span, "ws.join() handle must be an integer");
        if (args[1].type != Value::Type::String)
            interp.runtimeError(span, "ws.join() room name must be a string");
        return Value::makeBool(
            server::ws::joinRoom(args[0].integer, *args[1].text));
    });
    add(wsNs, "leave", 2, [](Interpreter& interp, std::vector<Value>& args,
                             const Span& span) -> Value {
        if (args[0].type != Value::Type::Int)
            interp.runtimeError(span, "ws.leave() handle must be an integer");
        if (args[1].type != Value::Type::String)
            interp.runtimeError(span, "ws.leave() room name must be a string");
        return Value::makeBool(
            server::ws::leaveRoom(args[0].integer, *args[1].text));
    });
    add(wsNs, "on", -1, [](Interpreter& interp, std::vector<Value>& args,
                          const Span& span) -> Value {
        if (args.size() != 2 || args[0].type != Value::Type::String ||
            args[1].type != Value::Type::Callable) {
            interp.runtimeError(span,
                                "ws.on() expects an event name and a function");
            return Value::makeNil();
        }
        if (*args[0].text != "message") {
            interp.runtimeError(span, "ws.on() unknown event");
            return Value::makeNil();
        }
        interp.wsMessageCallbacks_.push_back(args[1].callable);
        return Value::makeNil();
    });
    add(wsNs, "emit", -1, [](Interpreter& interp, std::vector<Value>& args,
                            const Span& span) -> Value {
        if (args.size() != 3 || args[0].type != Value::Type::String ||
            args[1].type != Value::Type::Int ||
            args[2].type != Value::Type::String) {
            interp.runtimeError(span, "ws.emit() expects an event name, an "
                                      "integer handle and a string");
            return Value::makeInt(0);
        }
        if (*args[0].text != "message") {
            interp.runtimeError(span, "ws.emit() unknown event");
            return Value::makeInt(0);
        }
        std::vector<std::shared_ptr<Callable> > callbacks =
            interp.wsMessageCallbacks_;
        std::vector<Value> cbArgs;
        cbArgs.push_back(args[1]);
        cbArgs.push_back(args[2]);
        for (std::size_t i = 0; i < callbacks.size(); ++i)
            callbacks[i]->call(interp, cbArgs, span);
        return Value::makeInt(static_cast<long long>(callbacks.size()));
    });
    add(wsNs, "off", -1, [](Interpreter& interp, std::vector<Value>& args,
                           const Span& span) -> Value {
        if (args.size() != 1 || args[0].type != Value::Type::String) {
            interp.runtimeError(span, "ws.off() expects an event name");
            return Value::makeBool(false);
        }
        if (*args[0].text != "message") {
            interp.runtimeError(span, "ws.off() unknown event");
            return Value::makeBool(false);
        }
        bool had = !interp.wsMessageCallbacks_.empty();
        interp.wsMessageCallbacks_.clear();
        return Value::makeBool(had);
    });
    globals_->define("ws", Value::makeNamespace(wsNs));

    // tpl.partial(name, data) / tpl.layout(name, content [, data])
    std::shared_ptr<Namespace> tplNs = make("tpl");
    add(tplNs, "partial", -1, [toPairs](Interpreter& interp,
                                        std::vector<Value>& args,
                                        const Span& span) -> Value {
        if (args.size() < 1 || args.size() > 2)
            interp.runtimeError(span, "tpl.partial(name [, data]) has an invalid signature");
        if (args[0].type != Value::Type::String)
            interp.runtimeError(span, "tpl.partial() name must be a string");
        std::string text;
        if (!tpltext::readTemplate(interp.config().templates.dir, *args[0].text, text))
            interp.runtimeError(span, "tpl.partial() could not read '" + *args[0].text + "'");
        return Value::makeString(tpltext::render(text, apimore::templateValues(
            args.size() == 2 ? toPairs(interp, args[1]) : tpltext::Values())));
    });
    add(tplNs, "layout", -1, [toPairs](Interpreter& interp,
                                       std::vector<Value>& args,
                                       const Span& span) -> Value {
        if (args.size() < 2 || args.size() > 3)
            interp.runtimeError(span, "tpl.layout(name, content [, data]) has an invalid signature");
        if (args[0].type != Value::Type::String)
            interp.runtimeError(span, "tpl.layout() name must be a string");
        std::string text;
        if (!tpltext::readTemplate(interp.config().templates.dir, *args[0].text, text))
            interp.runtimeError(span, "tpl.layout() could not read '" + *args[0].text + "'");
        tpltext::Values values =
            args.size() == 3 ? toPairs(interp, args[2]) : tpltext::Values();
        values.push_back(std::make_pair(std::string("content"),
                                        interp.stringify(args[1])));
        return Value::makeString(
            tpltext::render(text, apimore::templateValues(values)));
    });
    globals_->define("tpl", Value::makeNamespace(tplNs));

    // i18n.t(key [, variables])
    std::shared_ptr<Namespace> i18nNs = make("i18n");
    add(i18nNs, "t", -1, [toPairs](Interpreter& interp,
                                   std::vector<Value>& args,
                                   const Span& span) -> Value {
        if (args.size() < 1 || args.size() > 2)
            interp.runtimeError(span, "i18n.t(key [, vars]) has an invalid signature");
        if (args[0].type != Value::Type::String)
            interp.runtimeError(span, "i18n.t() key must be a string");
        const I18nSettings& settings = interp.config().i18n;
        const char* locales[2] = { settings.locale.c_str(), settings.fallback.c_str() };
        for (int i = 0; i < 2; ++i) {
            if (locales[i][0] == '\0') continue;
            std::string path = fs::join(settings.dir,
                                        std::string(locales[i]) + ".txt");
            std::map<std::string, std::string> catalog = i18nutil::loadCatalog(path);
            std::map<std::string, std::string>::const_iterator it =
                catalog.find(*args[0].text);
            if (it != catalog.end()) {
                return Value::makeString(i18nutil::interpolate(
                    it->second, args.size() == 2 ? toPairs(interp, args[1])
                                                 : i18nutil::Values()));
            }
        }
        return Value::makeString(*args[0].text);
    });
    globals_->define("i18n", Value::makeNamespace(i18nNs));

    // mail.send({ to, subject, body [, from] })
    std::shared_ptr<Namespace> mailNs = make("mail");
    add(mailNs, "send", 1, [toPairs](Interpreter& interp,
                                     std::vector<Value>& args,
                                     const Span& span) -> Value {
        if (args[0].type != Value::Type::Instance &&
            args[0].type != Value::Type::Array &&
            args[0].type != Value::Type::Namespace)
            interp.runtimeError(span, "mail.send() expects an object of options");
        tpltext::Values options = toPairs(interp, args[0]);
        mail::Message message;
        for (std::size_t i = 0; i < options.size(); ++i) {
            if (options[i].first == "to") message.to = options[i].second;
            else if (options[i].first == "subject") message.subject = options[i].second;
            else if (options[i].first == "body") message.body = options[i].second;
            else if (options[i].first == "from") message.from = options[i].second;
        }
        return Value::makeBool(
            mail::sendMessage(interp.config().mail, message).ok);
    });
    globals_->define("mail", Value::makeNamespace(mailNs));

    // cron.every(interval, fn) — reuses the shared per-engine timer queue.
    std::shared_ptr<Namespace> cronNs = make("cron");
    add(cronNs, "every", 2, [](Interpreter& interp, std::vector<Value>& args,
                               const Span& span) -> Value {
        long long interval = 0;
        if (args[0].type == Value::Type::Int) interval = args[0].integer;
        else if (args[0].type == Value::Type::String) {
            if (!cronutil::parseIntervalMs(*args[0].text, interval))
                interp.runtimeError(span, "cron.every() interval must be like '500ms', '5s', '1m' or '1h'");
        } else {
            interp.runtimeError(span, "cron.every() interval must be a duration");
        }
        if (args[1].type != Value::Type::Callable)
            interp.runtimeError(span, "cron.every() expects a function");
        return Value::makeInt(
            interp.addTimer(args[1], interval, static_cast<int>(interval), span));
    });
    add(cronNs, "cancel", 1, [](Interpreter& interp, std::vector<Value>& args,
                                const Span& span) -> Value {
        if (args[0].type != Value::Type::Int)
            interp.runtimeError(span, "cron.cancel() expects an integer timer id");
        return Value::makeBool(interp.cancelTimer(args[0].integer));
    });
    globals_->define("cron", Value::makeNamespace(cronNs));

    // JS-style error factories. The VM exposes these as globals; the tree
    // engine builds the same class/instance shape (name + message fields).
    auto makeErrorValue = [](const std::string& name,
                             const std::string& message) -> Value {
        std::shared_ptr<Class> klass = std::make_shared<Class>();
        klass->name = name;
        std::shared_ptr<Instance> instance = std::make_shared<Instance>();
        instance->klass = klass;
        instance->fields["name"] = Value::makeString(name);
        instance->fields["message"] = Value::makeString(message);
        return Value::makeInstance(instance);
    };
    auto errorMessage = [](Interpreter& interp, std::vector<Value>& args,
                           const Span&) -> std::string {
        if (args.empty()) return std::string();
        if (args[0].type == Value::Type::String) return *args[0].text;
        return interp.stringify(args[0]);
    };
    defineNative("Error", 1, [makeErrorValue, errorMessage](
        Interpreter& interp, std::vector<Value>& args, const Span& span) -> Value {
        return makeErrorValue("Error", errorMessage(interp, args, span));
    });
    defineNative("TypeError", 1, [makeErrorValue, errorMessage](
        Interpreter& interp, std::vector<Value>& args, const Span& span) -> Value {
        return makeErrorValue("TypeError", errorMessage(interp, args, span));
    });
    defineNative("RangeError", 1, [makeErrorValue, errorMessage](
        Interpreter& interp, std::vector<Value>& args, const Span& span) -> Value {
        return makeErrorValue("RangeError", errorMessage(interp, args, span));
    });

    // Canonical spellings: err.make / err.type / err.range.
    {
        std::shared_ptr<Namespace> ns = make("err");
        auto addErr = [&](const char* field, const std::string& name) {
            add(ns, field, 1, [makeErrorValue, errorMessage, name](
                Interpreter& interp, std::vector<Value>& args,
                const Span& span) -> Value {
                return makeErrorValue(name, errorMessage(interp, args, span));
            });
        };
        addErr("make", "Error");
        addErr("type", "TypeError");
        addErr("range", "RangeError");
        globals_->define("err", Value::makeNamespace(ns));
    }

    // `net` mirrors the VM namespace. Canonical `net.*` aliases are installed
    // from the shared ApiNames table later in installCanonicalAliases().
    std::shared_ptr<Namespace> netNs = make("net");
    add(netNs, "get", 1, [](Interpreter& interp, std::vector<Value>& args,
                            const Span& span) -> Value {
        if (args[0].type != Value::Type::String) {
            interp.runtimeError(span, "net.get() expects a string URL");
            return Value::makeNil();
        }
        HttpResponse result = Http::get(*args[0].text);
        if (!result.ok) {
            interp.runtimeError(span, result.error);
            return Value::makeNil();
        }
        return Value::makeString(result.body);
    });
    add(netNs, "post", -1, [](Interpreter& interp, std::vector<Value>& args,
                              const Span& span) -> Value {
        if (args.empty() || args[0].type != Value::Type::String) {
            interp.runtimeError(span, "net.post() expects a string URL");
            return Value::makeNil();
        }
        std::string body;
        if (args.size() > 1 && args[1].type == Value::Type::String) body = *args[1].text;
        HttpResponse result = Http::request("POST", *args[0].text, body, "");
        if (!result.ok) {
            interp.runtimeError(span, result.error);
            return Value::makeNil();
        }
        return Value::makeString(result.body);
    });
    add(netNs, "download", 2, [](Interpreter& interp, std::vector<Value>& args,
                                 const Span& span) -> Value {
        if (args[0].type != Value::Type::String ||
            args[1].type != Value::Type::String) {
            interp.runtimeError(span, "net.download() expects (url, path)");
            return Value::makeNil();
        }
        HttpResponse result = Http::get(*args[0].text);
        if (!result.ok) {
            interp.runtimeError(span, result.error);
            return Value::makeNil();
        }
        if (!fs::writeFileBytes(*args[1].text, result.body)) {
            interp.runtimeError(span, "net.download() could not write file: " +
                                          *args[1].text);
            return Value::makeNil();
        }
        return Value::makeBool(true);
    });
    globals_->define("net", Value::makeNamespace(netNs));

    // Tree interpreter has no GC; the VM reports the live object count. The
    // documented zero-value keeps scripts and parity tests engine-agnostic.
    std::shared_ptr<Namespace> vmNs = make("vm");
    add(vmNs, "gc", 0, [](Interpreter&, std::vector<Value>&,
                          const Span&) -> Value { return Value::makeInt(0); });
    add(vmNs, "memoryInfo", 0, [](Interpreter&, std::vector<Value>&,
                                  const Span&) -> Value {
        std::shared_ptr<std::vector<Value> > info(new std::vector<Value>());
        info->push_back(Value::makeInt(0));
        return Value::makeArray(info);
    });
    globals_->define("vm", Value::makeNamespace(vmNs));

    // sessions.store* — private values kept on the server, keyed by `_sid`.
    Value sessionsValue;
    if (globals_->get("sessions", sessionsValue) &&
        sessionsValue.type == Value::Type::Namespace) {
        add(sessionsValue.ns, "storeSet", 2,
            [ensureSid](Interpreter& interp, std::vector<Value>& args,
                        const Span& span) -> Value {
                if (args[0].type != Value::Type::String)
                    interp.runtimeError(span, "sessions.storeSet() key must be a string");
                sessionstore::scriptStore().set(ensureSid(interp), *args[0].text,
                                                interp.stringify(args[1]));
                return Value::makeNil();
            });
        add(sessionsValue.ns, "storeGet", 1,
            [ensureSid](Interpreter& interp, std::vector<Value>& args,
                        const Span& span) -> Value {
                if (args[0].type != Value::Type::String)
                    interp.runtimeError(span, "sessions.storeGet() key must be a string");
                std::string value;
                if (!sessionstore::scriptStore().get(ensureSid(interp),
                                                     *args[0].text, value))
                    return Value::makeNil();
                return Value::makeString(value);
            });
        add(sessionsValue.ns, "storeDel", 1,
            [ensureSid](Interpreter& interp, std::vector<Value>& args,
                        const Span& span) -> Value {
                if (args[0].type != Value::Type::String)
                    interp.runtimeError(span, "sessions.storeDel() key must be a string");
                return Value::makeBool(sessionstore::scriptStore().remove(
                    ensureSid(interp), *args[0].text));
            });
        add(sessionsValue.ns, "storeClear", 0,
            [ensureSid](Interpreter& interp, std::vector<Value>&,
                        const Span&) -> Value {
                sessionstore::scriptStore().clear(ensureSid(interp));
                return Value::makeNil();
            });
        // Short cookie-backed session accessors (the legacy `session(k)`
        // global stays a function for backward compatibility).
        add(sessionsValue.ns, "get", 1,
            [](Interpreter& interp, std::vector<Value>& args,
               const Span& span) -> Value {
                if (args[0].type != Value::Type::String)
                    interp.runtimeError(span, "sessions.get() key must be a string");
                const RequestData& req = interp.requestData();
                std::map<std::string, std::string>::const_iterator it =
                    req.session.find(*args[0].text);
                return it == req.session.end() ? Value::makeString(std::string())
                                               : Value::makeString(it->second);
            });
        add(sessionsValue.ns, "set", 2,
            [](Interpreter& interp, std::vector<Value>& args,
               const Span& span) -> Value {
                if (args[0].type != Value::Type::String)
                    interp.runtimeError(span, "sessions.set() key must be a string");
                RequestData& req = interp.mutableRequestData();
                req.session[*args[0].text] = interp.stringify(args[1]);
                req.sessionDirty = true;
                return Value::makeNil();
            });
        add(sessionsValue.ns, "has", 1,
            [](Interpreter& interp, std::vector<Value>& args,
               const Span& span) -> Value {
                if (args[0].type != Value::Type::String)
                    interp.runtimeError(span, "sessions.has() key must be a string");
                const RequestData& req = interp.requestData();
                return Value::makeBool(req.session.find(*args[0].text) !=
                                       req.session.end());
            });
        add(sessionsValue.ns, "id", 0,
            [](Interpreter& interp, std::vector<Value>&,
               const Span&) -> Value {
                const RequestData& req = interp.requestData();
                std::map<std::string, std::string>::const_iterator it =
                    req.session.find("_sid");
                return it == req.session.end() ? Value::makeString(std::string())
                                               : Value::makeString(it->second);
            });
    }
}

// New canonical-only namespaces registered directly in the tree engine.
// They are installed before the alias pass so `req.json`/`res.json` land on
// the same namespace objects and both engines expose identical shapes.
void Interpreter::installScriptApiNamespaces() {
    auto make = [](const char* name) {
        std::shared_ptr<Namespace> ns = std::make_shared<Namespace>();
        ns->name = name;
        return ns;
    };
    auto add = [](std::shared_ptr<Namespace> ns, const std::string& field,
                  int arity, NativeFn fn) {
        std::shared_ptr<NativeFunction> native = std::make_shared<NativeFunction>();
        native->fname = field;
        native->fixedArity = arity;
        native->fn = fn;
        ns->members[field] = Value::makeCallable(native);
    };

    // app — safe configuration view. The rest of app.* comes from Apex3.Info.
    {
        std::shared_ptr<Namespace> ns = make("app");
        add(ns, "config", 0, [](Interpreter& interp, std::vector<Value>&,
                               const Span&) -> Value {
            const Config& config = interp.config();
            std::shared_ptr<std::vector<Value> > pairs(new std::vector<Value>());
            auto put = [&](const std::string& key, const std::string& value) {
                std::shared_ptr<std::vector<Value> > pair(new std::vector<Value>());
                pair->push_back(Value::makeString(key));
                pair->push_back(Value::makeString(value));
                pairs->push_back(Value::makeArray(pair));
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
            return Value::makeArray(pairs);
        });
        globals_->define("app", Value::makeNamespace(ns));
    }

    // log — audit helper. The rest of log.* is installed by the alias pass.
    {
        std::shared_ptr<Namespace> ns = make("log");
        add(ns, "audit", 1, [](Interpreter& interp, std::vector<Value>& args,
                              const Span& span) -> Value {
            if (args[0].type != Value::Type::String)
                interp.runtimeError(span, "log.audit() expects a string message");
            interp.out_ << "[AUDIT] " << *args[0].text << '\n';
            return Value::makeBool(true);
        });
        globals_->define("log", Value::makeNamespace(ns));
    }

    // cache — process-wide TTL cache, values are stored as strings.
    {
        std::shared_ptr<Namespace> ns = make("cache");
        add(ns, "set", 3, [](Interpreter& interp, std::vector<Value>& args,
                            const Span& span) -> Value {
            if (args[0].type != Value::Type::String)
                interp.runtimeError(span, "cache.set() expects a string key");
            scriptcache::scriptCache().set(*args[0].text, interp.stringify(args[1]),
                                           args[2].type == Value::Type::Int
                                               ? static_cast<int>(args[2].integer) : 0);
            return Value::makeNil();
        });
        add(ns, "get", 1, [](Interpreter& interp, std::vector<Value>& args,
                            const Span& span) -> Value {
            if (args[0].type != Value::Type::String)
                interp.runtimeError(span, "cache.get() expects a string key");
            std::string value;
            if (!scriptcache::scriptCache().get(*args[0].text, value))
                return Value::makeNil();
            return Value::makeString(value);
        });
        add(ns, "has", 1, [](Interpreter& interp, std::vector<Value>& args,
                            const Span& span) -> Value {
            if (args[0].type != Value::Type::String)
                interp.runtimeError(span, "cache.has() expects a string key");
            return Value::makeBool(scriptcache::scriptCache().has(*args[0].text));
        });
        add(ns, "del", 1, [](Interpreter& interp, std::vector<Value>& args,
                            const Span& span) -> Value {
            if (args[0].type != Value::Type::String)
                interp.runtimeError(span, "cache.del() expects a string key");
            return Value::makeBool(scriptcache::scriptCache().remove(*args[0].text));
        });
        add(ns, "clear", 0, [](Interpreter&, std::vector<Value>&,
                              const Span&) -> Value {
            scriptcache::scriptCache().clear();
            return Value::makeNil();
        });
        add(ns, "save", 1, [](Interpreter& interp, std::vector<Value>& args,
                             const Span& span) -> Value {
            if (args[0].type != Value::Type::String)
                interp.runtimeError(span, "cache.save() expects a string");
            return Value::makeBool(
                scriptcache::scriptCache().save(*args[0].text));
        });
        add(ns, "load", 1, [](Interpreter& interp, std::vector<Value>& args,
                             const Span& span) -> Value {
            if (args[0].type != Value::Type::String)
                interp.runtimeError(span, "cache.load() expects a string");
            return Value::makeBool(
                scriptcache::scriptCache().load(*args[0].text));
        });
        globals_->define("cache", Value::makeNamespace(ns));
    }

    // req — request metadata (query/header/body accessors).
    {
        std::shared_ptr<Namespace> ns = make("req");
        add(ns, "header", 1, [](Interpreter& interp, std::vector<Value>& args,
                               const Span& span) -> Value {
            if (args[0].type != Value::Type::String)
                interp.runtimeError(span, "req.header() expects a string name");
            const RequestData& request = interp.requestData();
            std::string key = lowerAscii(*args[0].text);
            for (std::size_t i = 0; i < request.headers.size(); ++i) {
                if (lowerAscii(request.headers[i].first) == key)
                    return Value::makeString(request.headers[i].second);
            }
            return Value::makeString(std::string());
        });
        add(ns, "query", 1, [](Interpreter& interp, std::vector<Value>& args,
                              const Span& span) -> Value {
            if (args[0].type != Value::Type::String)
                interp.runtimeError(span, "req.query() expects a string name");
            return Value::makeString(
                queryLookup(interp.requestData().query, *args[0].text));
        });
        add(ns, "body", 0, [](Interpreter& interp, std::vector<Value>&,
                             const Span&) -> Value {
            return Value::makeString(interp.requestData().body);
        });
        add(ns, "method", 0, [](Interpreter& interp, std::vector<Value>&,
                               const Span&) -> Value {
            return Value::makeString(interp.requestData().method);
        });
        add(ns, "path", 0, [](Interpreter& interp, std::vector<Value>&,
                             const Span&) -> Value {
            return Value::makeString(interp.requestData().path);
        });
        globals_->define("req", Value::makeNamespace(ns));
    }

    // res — response writers.
    {
        std::shared_ptr<Namespace> ns = make("res");
        add(ns, "status", 1, [](Interpreter& interp, std::vector<Value>& args,
                               const Span& span) -> Value {
            if (args[0].type != Value::Type::Int)
                interp.runtimeError(span, "res.status() expects an integer");
            interp.setResponseStatus(static_cast<int>(args[0].integer));
            return Value::makeNil();
        });
        add(ns, "header", 2, [](Interpreter& interp, std::vector<Value>& args,
                               const Span& span) -> Value {
            if (args[0].type != Value::Type::String ||
                args[1].type != Value::Type::String)
                interp.runtimeError(span, "res.header() expects two strings");
            interp.setResponseHeader(*args[0].text, *args[1].text);
            return Value::makeNil();
        });
        add(ns, "send", -1, [](Interpreter& interp, std::vector<Value>& args,
                              const Span& span) -> Value {
            if (args.empty()) interp.runtimeError(span, "res.send() expects a value");
            if (args.size() >= 2 && args[1].type == Value::Type::Int)
                interp.setResponseStatus(static_cast<int>(args[1].integer));
            interp.emitValue(args[0]);
            return Value::makeNil();
        });
        globals_->define("res", Value::makeNamespace(ns));
    }
}

// Canonical `konu.eylem` names come from the same table as the VM engine.
// Legacy globals stay untouched, so old templates keep their exact output.
void Interpreter::installDerivedApiNamespaces() {
    auto make = [](const char* name) {
        std::shared_ptr<Namespace> ns = std::make_shared<Namespace>();
        ns->name = name;
        return ns;
    };
    auto add = [](std::shared_ptr<Namespace> ns, const std::string& field,
                  int arity, NativeFn fn) {
        std::shared_ptr<NativeFunction> native = std::make_shared<NativeFunction>();
        native->fname = field;
        native->fixedArity = arity;
        native->fn = fn;
        ns->members[field] = Value::makeCallable(native);
    };
    auto getOrMake = [&](const char* name) -> std::shared_ptr<Namespace> {
        Value existing;
        if (globals_->get(name, existing) && existing.type == Value::Type::Namespace)
            return existing.ns;
        std::shared_ptr<Namespace> ns = make(name);
        globals_->define(name, Value::makeNamespace(ns));
        return ns;
    };
    auto strArg = [](Interpreter& interp, std::vector<Value>& args, std::size_t i,
                     const char* fname, const Span& span) -> std::string {
        if (args[i].type != Value::Type::String)
            interp.runtimeError(span, std::string(fname) + "() expects a string");
        return *args[i].text;
    };
    auto arrayArg = [](Interpreter& interp, std::vector<Value>& args, std::size_t i,
                       const char* fname, const Span& span) -> std::shared_ptr<std::vector<Value> > {
        if (args[i].type != Value::Type::Array)
            interp.runtimeError(span, std::string(fname) + "() expects an array");
        return args[i].array;
    };
    auto numbersArg = [&](Interpreter& interp, std::vector<Value>& args, std::size_t i,
                          const char* fname, const Span& span) -> std::vector<double> {
        std::shared_ptr<std::vector<Value> > arr = arrayArg(interp, args, i, fname, span);
        std::vector<double> out;
        for (std::size_t k = 0; k < arr->size(); ++k) {
            if (!isNumber((*arr)[k]))
                interp.runtimeError(span, std::string(fname) + "() expects numbers");
            out.push_back(toDouble((*arr)[k]));
        }
        return out;
    };
    auto keyOf = [](Interpreter& interp, const Value& value) -> std::string {
        return interp.stringify(value);
    };
    auto toTime = [&](Interpreter& interp, const Value& value, const char* fname,
                      const Span& span) -> std::time_t {
        if (value.type == Value::Type::Int)
            return static_cast<std::time_t>(value.integer);
        if (value.type == Value::Type::String) {
            std::time_t out = 0;
            if (timeutils::parseFlexible(*value.text, out)) return out;
        }
        interp.runtimeError(span, std::string(fname) +
                                      "() expects a formatted time string or epoch");
        return 0;
    };

    // Pair-array marshalling shared by qs.* / url.*. Error text is identical
    // in the VM engine; both sides validate the same [[key, value], ...] shape.
    auto pairsToValue = [](const urlutils::Pairs& pairs) -> Value {
        std::shared_ptr<std::vector<Value> > out(new std::vector<Value>());
        for (std::size_t i = 0; i < pairs.size(); ++i) {
            std::shared_ptr<std::vector<Value> > pair(new std::vector<Value>());
            pair->push_back(Value::makeString(pairs[i].first));
            pair->push_back(Value::makeString(pairs[i].second));
            out->push_back(Value::makeArray(pair));
        }
        return Value::makeArray(out);
    };
    auto valueToPairs = [](Interpreter& interp, const Value& value,
                           const char* fname, const Span& span) -> urlutils::Pairs {
        if (value.type != Value::Type::Array)
            interp.runtimeError(span, std::string(fname) +
                                          "() expects an array of [key, value] pairs");
        urlutils::Pairs out;
        const std::vector<Value>& items = *value.array;
        for (std::size_t i = 0; i < items.size(); ++i) {
            const Value& item = items[i];
            if (item.type != Value::Type::Array || item.array->size() < 2 ||
                (*item.array)[0].type != Value::Type::String ||
                (*item.array)[1].type != Value::Type::String)
                interp.runtimeError(span, std::string(fname) +
                                              "() expects an array of [key, value] pairs");
            out.push_back(std::make_pair(*(*item.array)[0].text,
                                         *(*item.array)[1].text));
        }
        return out;
    };

    // ---- qs / url: request-time string handling --------------------------
    {
        std::shared_ptr<Namespace> ns = getOrMake("qs");
        add(ns, "parse", 1, [pairsToValue, strArg](Interpreter& interp,
                                                   std::vector<Value>& args,
                                                   const Span& span) -> Value {
            return pairsToValue(urlutils::parseQuery(
                strArg(interp, args, 0, "qs.parse", span)));
        });
        add(ns, "stringify", 1, [valueToPairs](Interpreter& interp,
                                               std::vector<Value>& args,
                                               const Span& span) -> Value {
            return Value::makeString(urlutils::stringifyQuery(
                valueToPairs(interp, args[0], "qs.stringify", span)));
        });
    }
    {
        std::shared_ptr<Namespace> ns = getOrMake("url");
        add(ns, "parse", 1, [pairsToValue, strArg](Interpreter& interp,
                                                   std::vector<Value>& args,
                                                   const Span& span) -> Value {
            urlutils::ParsedUrl parsed;
            urlutils::parseUrl(strArg(interp, args, 0, "url.parse", span), parsed);
            return pairsToValue(urlutils::toPairs(parsed));
        });
        add(ns, "build", 1, [valueToPairs](Interpreter& interp,
                                           std::vector<Value>& args,
                                           const Span& span) -> Value {
            urlutils::Pairs pairs = valueToPairs(interp, args[0], "url.build", span);
            urlutils::ParsedUrl parsed;
            if (!urlutils::fromPairs(pairs, parsed))
                interp.runtimeError(span,
                    "url.build() expects fields: scheme, host, port, path, query, fragment");
            return Value::makeString(urlutils::build(parsed));
        });
    }

    // ---- arr -------------------------------------------------------------
    {
        std::shared_ptr<Namespace> ns = getOrMake("arr");
        add(ns, "groupBy", 2, [](Interpreter& interp, std::vector<Value>& args,
                                 const Span& span) -> Value {
            std::shared_ptr<std::vector<Value> > array = args[0].array;
            if (args[0].type != Value::Type::Array)
                interp.runtimeError(span, "arr.groupBy() expects an array");
            argCallback(interp, args, 1, "arr.groupBy", span);
            std::map<std::string, std::size_t> index;
            std::shared_ptr<std::vector<Value> > out(new std::vector<Value>());
            for (std::size_t i = 0; i < array->size(); ++i) {
                std::vector<Value> cbArgs(1, (*array)[i]);
                std::string key = interp.stringify(args[1].callable->call(interp, cbArgs, span));
                if (index.find(key) == index.end()) {
                    std::shared_ptr<std::vector<Value> > group(new std::vector<Value>());
                    std::shared_ptr<std::vector<Value> > pair(new std::vector<Value>());
                    pair->push_back(Value::makeString(key));
                    pair->push_back(Value::makeArray(group));
                    out->push_back(Value::makeArray(pair));
                    index[key] = out->size() - 1;
                }
                Value pairValue = (*out)[index[key]];
                pairValue.array->at(1).array->push_back((*array)[i]);
            }
            return Value::makeArray(out);
        });
        add(ns, "flatMap", 2, [](Interpreter& interp, std::vector<Value>& args,
                                 const Span& span) -> Value {
            if (args[0].type != Value::Type::Array)
                interp.runtimeError(span, "arr.flatMap() expects an array");
            argCallback(interp, args, 1, "arr.flatMap", span);
            std::shared_ptr<std::vector<Value> > out(new std::vector<Value>());
            for (std::size_t i = 0; i < args[0].array->size(); ++i) {
                std::vector<Value> cbArgs(1, (*args[0].array)[i]);
                Value mapped = args[1].callable->call(interp, cbArgs, span);
                if (mapped.type == Value::Type::Array) {
                    out->insert(out->end(), mapped.array->begin(), mapped.array->end());
                } else {
                    out->push_back(mapped);
                }
            }
            return Value::makeArray(out);
        });
        add(ns, "count", 2, [](Interpreter& interp, std::vector<Value>& args,
                               const Span& span) -> Value {
            if (args[0].type != Value::Type::Array)
                interp.runtimeError(span, "arr.count() expects an array");
            argCallback(interp, args, 1, "arr.count", span);
            int count = 0;
            for (std::size_t i = 0; i < args[0].array->size(); ++i) {
                std::vector<Value> cbArgs(1, (*args[0].array)[i]);
                if (isTruthy(args[1].callable->call(interp, cbArgs, span))) ++count;
            }
            return Value::makeInt(count);
        });
        add(ns, "partition", 2, [](Interpreter& interp, std::vector<Value>& args,
                                   const Span& span) -> Value {
            if (args[0].type != Value::Type::Array)
                interp.runtimeError(span, "arr.partition() expects an array");
            argCallback(interp, args, 1, "arr.partition", span);
            std::shared_ptr<std::vector<Value> > pass(new std::vector<Value>());
            std::shared_ptr<std::vector<Value> > fail(new std::vector<Value>());
            for (std::size_t i = 0; i < args[0].array->size(); ++i) {
                std::vector<Value> cbArgs(1, (*args[0].array)[i]);
                (isTruthy(args[1].callable->call(interp, cbArgs, span)) ? pass : fail)
                    ->push_back((*args[0].array)[i]);
            }
            std::shared_ptr<std::vector<Value> > out(new std::vector<Value>());
            out->push_back(Value::makeArray(pass));
            out->push_back(Value::makeArray(fail));
            return Value::makeArray(out);
        });
        auto setOp = [&](Interpreter& interp, std::vector<Value>& args,
                         const Span& span, int op, const char* fname) -> Value {
            std::shared_ptr<std::vector<Value> > a = arrayArg(interp, args, 0, fname, span);
            std::shared_ptr<std::vector<Value> > b = arrayArg(interp, args, 1, fname, span);
            std::vector<std::string> ak, bk;
            for (std::size_t i = 0; i < a->size(); ++i) ak.push_back(keyOf(interp, (*a)[i]));
            for (std::size_t i = 0; i < b->size(); ++i) bk.push_back(keyOf(interp, (*b)[i]));
            std::vector<std::string> keys;
            if (op == 0) keys = valueutils::unionStrings(ak, bk);
            else if (op == 1) keys = valueutils::intersectStrings(ak, bk);
            else keys = valueutils::diffStrings(ak, bk);
            std::shared_ptr<std::vector<Value> > out(new std::vector<Value>());
            for (std::size_t k = 0; k < keys.size(); ++k) {
                bool fromA = false;
                for (std::size_t i = 0; i < a->size(); ++i) {
                    if (keyOf(interp, (*a)[i]) == keys[k]) { out->push_back((*a)[i]); fromA = true; break; }
                }
                if (op == 0 && !fromA) {
                    for (std::size_t i = 0; i < b->size(); ++i) {
                        if (keyOf(interp, (*b)[i]) == keys[k]) { out->push_back((*b)[i]); break; }
                    }
                }
            }
            return Value::makeArray(out);
        };
        add(ns, "union", 2, [setOp](Interpreter& interp, std::vector<Value>& args,
                                    const Span& span) -> Value {
            return setOp(interp, args, span, 0, "arr.union");
        });
        add(ns, "intersect", 2, [setOp](Interpreter& interp, std::vector<Value>& args,
                                        const Span& span) -> Value {
            return setOp(interp, args, span, 1, "arr.intersect");
        });
        add(ns, "diff", 2, [setOp](Interpreter& interp, std::vector<Value>& args,
                                   const Span& span) -> Value {
            return setOp(interp, args, span, 2, "arr.diff");
        });
        add(ns, "range", 2, [](Interpreter& interp, std::vector<Value>& args,
                               const Span& span) -> Value {
            if (args[0].type != Value::Type::Int || args[1].type != Value::Type::Int)
                interp.runtimeError(span, "arr.range() expects integer bounds");
            std::vector<long long> values = valueutils::range(args[0].integer, args[1].integer);
            std::shared_ptr<std::vector<Value> > out(new std::vector<Value>());
            for (std::size_t i = 0; i < values.size(); ++i)
                out->push_back(Value::makeInt(values[i]));
            return Value::makeArray(out);
        });
        add(ns, "shuffle", -1, [arrayArg](Interpreter& interp, std::vector<Value>& args,
                                          const Span& span) -> Value {
            std::shared_ptr<std::vector<Value> > array = arrayArg(interp, args, 0, "arr.shuffle", span);
            unsigned int seed = 0x9E3779B9u;
            if (args.size() > 1 && args[1].type == Value::Type::Int)
                seed = static_cast<unsigned int>(args[1].integer);
            std::vector<std::size_t> order = valueutils::shuffledIndices(array->size(), seed);
            std::shared_ptr<std::vector<Value> > out(new std::vector<Value>());
            for (std::size_t i = 0; i < order.size(); ++i) out->push_back((*array)[order[i]]);
            return Value::makeArray(out);
        });
    }

    // ---- math ------------------------------------------------------------
    {
        std::shared_ptr<Namespace> ns = getOrMake("math");
        add(ns, "stddev", 1, [numbersArg](Interpreter& interp, std::vector<Value>& args,
                                          const Span& span) -> Value {
            return Value::makeFloat(valueutils::stddev(
                numbersArg(interp, args, 0, "math.stddev", span)));
        });
        add(ns, "variance", 1, [numbersArg](Interpreter& interp, std::vector<Value>& args,
                                            const Span& span) -> Value {
            return Value::makeFloat(valueutils::variance(
                numbersArg(interp, args, 0, "math.variance", span)));
        });
        add(ns, "percentile", 2, [numbersArg](Interpreter& interp, std::vector<Value>& args,
                                              const Span& span) -> Value {
            std::vector<double> values = numbersArg(interp, args, 0, "math.percentile", span);
            if (!isNumber(args[1]))
                interp.runtimeError(span, "math.percentile() expects a number");
            return Value::makeFloat(valueutils::percentile(values, toDouble(args[1])));
        });
        add(ns, "gcd", 2, [](Interpreter& interp, std::vector<Value>& args,
                             const Span& span) -> Value {
            if (args[0].type != Value::Type::Int || args[1].type != Value::Type::Int)
                interp.runtimeError(span, "math.gcd() expects integers");
            return Value::makeInt(valueutils::gcd(args[0].integer, args[1].integer));
        });
        add(ns, "lcm", 2, [](Interpreter& interp, std::vector<Value>& args,
                             const Span& span) -> Value {
            if (args[0].type != Value::Type::Int || args[1].type != Value::Type::Int)
                interp.runtimeError(span, "math.lcm() expects integers");
            return Value::makeInt(valueutils::lcm(args[0].integer, args[1].integer));
        });
        add(ns, "roundTo", 2, [](Interpreter& interp, std::vector<Value>& args,
                                 const Span& span) -> Value {
            if (!isNumber(args[0]))
                interp.runtimeError(span, "math.roundTo() expects a number");
            if (args[1].type != Value::Type::Int)
                interp.runtimeError(span, "math.roundTo() expects an integer digit count");
            return Value::makeFloat(valueutils::roundTo(
                toDouble(args[0]), static_cast<int>(args[1].integer)));
        });
    }

    // ---- text ------------------------------------------------------------
    {
        std::shared_ptr<Namespace> ns = getOrMake("text");
        add(ns, "title", 1, [strArg](Interpreter& interp, std::vector<Value>& args,
                                     const Span& span) -> Value {
            return Value::makeString(valueutils::title(
                strArg(interp, args, 0, "text.title", span)));
        });
        add(ns, "count", 2, [strArg](Interpreter& interp, std::vector<Value>& args,
                                     const Span& span) -> Value {
            std::string text = strArg(interp, args, 0, "text.count", span);
            std::string needle = strArg(interp, args, 1, "text.count", span);
            return Value::makeInt(static_cast<long long>(
                valueutils::countOccurrences(text, needle)));
        });
        add(ns, "match", 2, [strArg](Interpreter& interp, std::vector<Value>& args,
                                     const Span& span) -> Value {
            std::string text = strArg(interp, args, 0, "text.match", span);
            std::string pattern = strArg(interp, args, 1, "text.match", span);
            std::vector<std::string> matches = valueutils::regexMatches(text, pattern);
            std::shared_ptr<std::vector<Value> > out(new std::vector<Value>());
            for (std::size_t i = 0; i < matches.size(); ++i)
                out->push_back(Value::makeString(matches[i]));
            return Value::makeArray(out);
        });
    }

    // ---- clock -----------------------------------------------------------
    {
        std::shared_ptr<Namespace> ns = getOrMake("clock");
        add(ns, "diff", 2, [toTime](Interpreter& interp, std::vector<Value>& args,
                                    const Span& span) -> Value {
            std::time_t a = toTime(interp, args[0], "clock.diff", span);
            std::time_t b = toTime(interp, args[1], "clock.diff", span);
            return Value::makeInt(timeutils::diff(a, b));
        });
        add(ns, "add", 3, [toTime, strArg](Interpreter& interp, std::vector<Value>& args,
                                           const Span& span) -> Value {
            std::time_t t = toTime(interp, args[0], "clock.add", span);
            if (args[1].type != Value::Type::Int)
                interp.runtimeError(span, "clock.add() expects an integer amount");
            std::string unit = strArg(interp, args, 2, "clock.add", span);
            std::time_t out = t;
            if (!timeutils::add(t, args[1].integer, unit, out))
                interp.runtimeError(span, "clock.add() expects unit s/m/h/d");
            return Value::makeString(timeutils::formatDefault(out));
        });
        add(ns, "weekday", 1, [toTime](Interpreter& interp, std::vector<Value>& args,
                                       const Span& span) -> Value {
            return Value::makeInt(timeutils::weekday(
                toTime(interp, args[0], "clock.weekday", span)));
        });
        add(ns, "iso", 1, [toTime](Interpreter& interp, std::vector<Value>& args,
                                   const Span& span) -> Value {
            return Value::makeString(timeutils::iso(
                toTime(interp, args[0], "clock.iso", span)));
        });
        add(ns, "fromEpoch", 1, [](Interpreter& interp, std::vector<Value>& args,
                                   const Span& span) -> Value {
            if (args[0].type != Value::Type::Int)
                interp.runtimeError(span, "clock.fromEpoch() expects an integer epoch");
            return Value::makeString(timeutils::formatDefault(
                static_cast<std::time_t>(args[0].integer)));
        });
    }

    // ---- json ------------------------------------------------------------
    {
        std::shared_ptr<Namespace> ns = getOrMake("json");
        auto findPair = [](std::shared_ptr<std::vector<Value> > object,
                           const std::string& key) -> std::size_t {
            for (std::size_t i = 0; i < object->size(); ++i) {
                const Value& item = (*object)[i];
                if (item.type != Value::Type::Array || item.array->size() < 1) continue;
                const Value& first = (*item.array)[0];
                if (first.type == Value::Type::String && *first.text == key) return i;
            }
            return object->size();
        };
        add(ns, "get", -1, [findPair, strArg](Interpreter& interp, std::vector<Value>& args,
                                              const Span& span) -> Value {
            if (args.size() < 2 || args.size() > 3)
                interp.runtimeError(span, "json.get(o, key [, default]) has an invalid signature");
            if (args[0].type != Value::Type::Array)
                interp.runtimeError(span, "json.get() expects an array object");
            std::string key = strArg(interp, args, 1, "json.get", span);
            std::size_t at = findPair(args[0].array, key);
            if (at < args[0].array->size()) return (*args[0].array)[at].array->at(1);
            return args.size() == 3 ? args[2] : Value::makeNil();
        });
        add(ns, "has", 2, [findPair, strArg](Interpreter& interp, std::vector<Value>& args,
                                             const Span& span) -> Value {
            if (args[0].type != Value::Type::Array)
                interp.runtimeError(span, "json.has() expects an array object");
            std::string key = strArg(interp, args, 1, "json.has", span);
            return Value::makeBool(findPair(args[0].array, key) < args[0].array->size());
        });
        add(ns, "set", 3, [findPair, strArg](Interpreter& interp, std::vector<Value>& args,
                                             const Span& span) -> Value {
            if (args[0].type != Value::Type::Array)
                interp.runtimeError(span, "json.set() expects an array object");
            std::string key = strArg(interp, args, 1, "json.set", span);
            std::size_t at = findPair(args[0].array, key);
            if (at < args[0].array->size()) {
                (*args[0].array)[at].array->at(1) = args[2];
            } else {
                std::shared_ptr<std::vector<Value> > pair(new std::vector<Value>());
                pair->push_back(Value::makeString(key));
                pair->push_back(args[2]);
                args[0].array->push_back(Value::makeArray(pair));
            }
            return args[0];
        });
        add(ns, "del", 2, [findPair, strArg](Interpreter& interp, std::vector<Value>& args,
                                             const Span& span) -> Value {
            if (args[0].type != Value::Type::Array)
                interp.runtimeError(span, "json.del() expects an array object");
            std::string key = strArg(interp, args, 1, "json.del", span);
            std::size_t at = findPair(args[0].array, key);
            if (at == args[0].array->size()) return Value::makeBool(false);
            args[0].array->erase(args[0].array->begin() + static_cast<std::ptrdiff_t>(at));
            return Value::makeBool(true);
        });
    }

    // ---- fs --------------------------------------------------------------
    {
        std::shared_ptr<Namespace> ns = getOrMake("fs");
        add(ns, "readLines", 1, [strArg](Interpreter& interp, std::vector<Value>& args,
                                         const Span& span) -> Value {
            std::string path = strArg(interp, args, 0, "fs.readLines", span);
            std::string data;
            if (!fs::readFileBytes(path, data))
                interp.runtimeError(span, "fs.readLines() could not read file");
            std::vector<std::string> lines = valueutils::lines(data);
            std::shared_ptr<std::vector<Value> > out(new std::vector<Value>());
            for (std::size_t i = 0; i < lines.size(); ++i)
                out->push_back(Value::makeString(lines[i]));
            return Value::makeArray(out);
        });
        add(ns, "writeLines", 2, [strArg, arrayArg](Interpreter& interp, std::vector<Value>& args,
                                                   const Span& span) -> Value {
            std::string path = strArg(interp, args, 0, "fs.writeLines", span);
            std::shared_ptr<std::vector<Value> > lines = arrayArg(interp, args, 1, "fs.writeLines", span);
            std::string data;
            for (std::size_t i = 0; i < lines->size(); ++i) {
                if (i) data += '\n';
                if ((*lines)[i].type != Value::Type::String)
                    interp.runtimeError(span, "fs.writeLines() expects an array of strings");
                data += *(*lines)[i].text;
            }
            if (!lines->empty()) data += '\n';
            return Value::makeBool(fs::writeFileBytes(path, data));
        });
        add(ns, "move", 2, [strArg](Interpreter& interp, std::vector<Value>& args,
                                    const Span& span) -> Value {
            std::string from = strArg(interp, args, 0, "fs.move", span);
            std::string to = strArg(interp, args, 1, "fs.move", span);
            return Value::makeBool(fs::moveFile(from, to));
        });
    }

    // ---- cache / rate ----------------------------------------------------
    {
        std::shared_ptr<Namespace> ns = getOrMake("cache");
        add(ns, "keys", 0, [](Interpreter& interp, std::vector<Value>&,
                              const Span&) -> Value {
            std::vector<std::string> keys = scriptcache::scriptCache().keys();
            std::shared_ptr<std::vector<Value> > out(new std::vector<Value>());
            for (std::size_t i = 0; i < keys.size(); ++i)
                out->push_back(Value::makeString(keys[i]));
            return Value::makeArray(out);
        });
        add(ns, "size", 0, [](Interpreter&, std::vector<Value>&,
                              const Span&) -> Value {
            return Value::makeInt(static_cast<long long>(scriptcache::scriptCache().size()));
        });
        add(ns, "ttl", 1, [strArg](Interpreter& interp, std::vector<Value>& args,
                                   const Span& span) -> Value {
            return Value::makeInt(scriptcache::scriptCache().ttl(
                strArg(interp, args, 0, "cache.ttl", span)));
        });
        add(ns, "incr", -1, [strArg](Interpreter& interp, std::vector<Value>& args,
                                     const Span& span) -> Value {
            if (args.size() < 1 || args.size() > 2)
                interp.runtimeError(span, "cache.incr(key [, delta]) has an invalid signature");
            std::string key = strArg(interp, args, 0, "cache.incr", span);
            long long delta = 1;
            if (args.size() == 2) {
                if (args[1].type != Value::Type::Int)
                    interp.runtimeError(span, "cache.incr() expects an integer delta");
                delta = args[1].integer;
            }
            long long value = 0;
            if (!scriptcache::scriptCache().incr(key, delta, value))
                interp.runtimeError(span, "cache.incr() value is not an integer");
            return Value::makeInt(value);
        });
        add(ns, "expire", 2, [strArg](Interpreter& interp, std::vector<Value>& args,
                                      const Span& span) -> Value {
            std::string key = strArg(interp, args, 0, "cache.expire", span);
            if (args[1].type != Value::Type::Int)
                interp.runtimeError(span, "cache.expire() expects an integer TTL");
            return Value::makeBool(scriptcache::scriptCache().expire(
                key, static_cast<int>(args[1].integer)));
        });
    }
    {
        std::shared_ptr<Namespace> ns = getOrMake("rate");
        add(ns, "clear", 1, [strArg](Interpreter& interp, std::vector<Value>& args,
                                     const Span& span) -> Value {
            return Value::makeBool(ratelimit::scriptLimiter().clear(
                strArg(interp, args, 0, "rate.clear", span)));
        });
        add(ns, "peek", 2, [strArg](Interpreter& interp, std::vector<Value>& args,
                                    const Span& span) -> Value {
            std::string key = strArg(interp, args, 0, "rate.peek", span);
            if (args[1].type != Value::Type::Int)
                interp.runtimeError(span, "rate.peek() expects an integer window");
            return Value::makeInt(ratelimit::scriptLimiter().peek(
                key, static_cast<int>(args[1].integer)));
        });
    }

    // ---- log timing -------------------------------------------------------
    {
        std::shared_ptr<Namespace> ns = getOrMake("log");
        add(ns, "time", 1, [strArg](Interpreter& interp, std::vector<Value>& args,
                                    const Span& span) -> Value {
            scripttimer::scriptTimers().start(
                strArg(interp, args, 0, "log.time", span));
            return Value::makeNil();
        });
        add(ns, "timeEnd", 1, [strArg](Interpreter& interp, std::vector<Value>& args,
                                       const Span& span) -> Value {
            return Value::makeInt(scripttimer::scriptTimers().stop(
                strArg(interp, args, 0, "log.timeEnd", span)));
        });
    }

    // ---- sessions del/clear ----------------------------------------------
    {
        Value sessionsValue;
        if (globals_->get("sessions", sessionsValue) &&
            sessionsValue.type == Value::Type::Namespace) {
            std::shared_ptr<Namespace> ns = sessionsValue.ns;
            add(ns, "del", 1, [strArg](Interpreter& interp, std::vector<Value>& args,
                                       const Span& span) -> Value {
                std::string key = strArg(interp, args, 0, "sessions.del", span);
                RequestData& req = interp.mutableRequestData();
                bool removed = req.session.erase(key) != 0;
                if (removed) req.sessionDirty = true;
                return Value::makeBool(removed);
            });
            add(ns, "clear", 0, [](Interpreter& interp, std::vector<Value>&,
                                   const Span&) -> Value {
                RequestData& req = interp.mutableRequestData();
                bool had = !req.session.empty();
                req.session.clear();
                if (had) req.sessionDirty = true;
                return Value::makeBool(had);
            });
            add(ns, "touch", 0, [](Interpreter& interp, std::vector<Value>&,
                                   const Span&) -> Value {
                RequestData& req = interp.mutableRequestData();
                req.session["_last_activity"] =
                    std::to_string(static_cast<long long>(std::time(NULL)));
                req.sessionDirty = true;
                return Value::makeNil();
            });
            add(ns, "flashSet", 2, [strArg](Interpreter& interp,
                                            std::vector<Value>& args,
                                            const Span& span) -> Value {
                std::string key = strArg(interp, args, 0, "sessions.flashSet", span);
                std::string value = strArg(interp, args, 1, "sessions.flashSet", span);
                RequestData& req = interp.mutableRequestData();
                req.session["_flash_" + key] = value;
                req.sessionDirty = true;
                return Value::makeNil();
            });
            add(ns, "flashGet", 1, [strArg](Interpreter& interp,
                                            std::vector<Value>& args,
                                            const Span& span) -> Value {
                std::string key = "_flash_" +
                                  strArg(interp, args, 0, "sessions.flashGet", span);
                RequestData& req = interp.mutableRequestData();
                std::string out;
                std::map<std::string, std::string>::iterator it = req.session.find(key);
                if (it != req.session.end()) {
                    out = it->second;
                    req.session.erase(it);
                    req.sessionDirty = true;
                }
                return Value::makeString(out);
            });
        }
    }

    // ---- req / res -------------------------------------------------------
    {
        std::shared_ptr<Namespace> ns = getOrMake("req");
        add(ns, "form", 1, [strArg](Interpreter& interp, std::vector<Value>& args,
                                    const Span& span) -> Value {
            std::string key = strArg(interp, args, 0, "req.form", span);
            const RequestData& req = interp.requestData();
            for (std::size_t i = 0; i < req.form.size(); ++i)
                if (req.form[i].first == key) return Value::makeString(req.form[i].second);
            return Value::makeString(std::string());
        });
        add(ns, "file", 1, [strArg](Interpreter& interp, std::vector<Value>& args,
                                    const Span& span) -> Value {
            std::string key = strArg(interp, args, 0, "req.file", span);
            const RequestData& req = interp.requestData();
            for (std::size_t i = 0; i < req.files.size(); ++i) {
                if (req.files[i].name != key) continue;
                std::shared_ptr<std::vector<Value> > out(new std::vector<Value>());
                out->push_back(Value::makeString(req.files[i].filename));
                out->push_back(Value::makeString(req.files[i].contentType));
                out->push_back(Value::makeString(req.files[i].data));
                return Value::makeArray(out);
            }
            return Value::makeNil();
        });
        add(ns, "files", 0, [](Interpreter& interp, std::vector<Value>&,
                              const Span&) -> Value {
            const RequestData& req = interp.requestData();
            std::shared_ptr<std::vector<Value> > out(new std::vector<Value>());
            for (std::size_t i = 0; i < req.files.size(); ++i)
                out->push_back(Value::makeString(req.files[i].filename));
            return Value::makeArray(out);
        });
        add(ns, "cookie", 1, [strArg](Interpreter& interp, std::vector<Value>& args,
                                      const Span& span) -> Value {
            std::string key = strArg(interp, args, 0, "req.cookie", span);
            const RequestData& req = interp.requestData();
            for (std::size_t i = 0; i < req.headers.size(); ++i) {
                if (lowerAscii(req.headers[i].first) != "cookie") continue;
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
                        if (name == key) return Value::makeString(item.substr(eq + 1));
                    }
                    pos = end + 1;
                }
            }
            return Value::makeString(std::string());
        });
        add(ns, "ip", 0, [](Interpreter& interp, std::vector<Value>&,
                            const Span&) -> Value {
            const RequestData& req = interp.requestData();
            for (std::size_t i = 0; i < req.headers.size(); ++i) {
                std::string name = lowerAscii(req.headers[i].first);
                if (name == "x-forwarded-for") {
                    const std::string& value = req.headers[i].second;
                    std::size_t comma = value.find(',');
                    return Value::makeString(
                        comma == std::string::npos ? value : value.substr(0, comma));
                }
                if (name == "x-real-ip") return Value::makeString(req.headers[i].second);
            }
            return Value::makeString(std::string());
        });
        add(ns, "userAgent", 0, [](Interpreter& interp, std::vector<Value>&,
                                   const Span&) -> Value {
            const RequestData& req = interp.requestData();
            for (std::size_t i = 0; i < req.headers.size(); ++i) {
                if (lowerAscii(req.headers[i].first) == "user-agent")
                    return Value::makeString(req.headers[i].second);
            }
            return Value::makeString(std::string());
        });
        add(ns, "protocol", 0, [](Interpreter& interp, std::vector<Value>&,
                                  const Span&) -> Value {
            return Value::makeString(
                requestutils::protocol(interp.requestData().headers));
        });
        add(ns, "host", 0, [](Interpreter& interp, std::vector<Value>&,
                              const Span&) -> Value {
            return Value::makeString(requestutils::host(interp.requestData().headers));
        });
        add(ns, "secure", 0, [](Interpreter& interp, std::vector<Value>&,
                                const Span&) -> Value {
            return Value::makeBool(requestutils::secure(interp.requestData().headers));
        });
        add(ns, "url", 0, [](Interpreter& interp, std::vector<Value>&,
                             const Span&) -> Value {
            const RequestData& req = interp.requestData();
            return Value::makeString(requestutils::url(req.path, req.query));
        });
    }
    {
        std::shared_ptr<Namespace> ns = getOrMake("res");
        add(ns, "redirect", -1, [strArg](Interpreter& interp, std::vector<Value>& args,
                                         const Span& span) -> Value {
            if (args.size() < 1 || args.size() > 2)
                interp.runtimeError(span, "res.redirect(url [, status]) has an invalid signature");
            std::string url = strArg(interp, args, 0, "res.redirect", span);
            int code = 302;
            if (args.size() == 2) {
                if (args[1].type != Value::Type::Int)
                    interp.runtimeError(span, "res.redirect() status must be an integer");
                code = static_cast<int>(args[1].integer);
            }
            interp.setResponseStatus(code);
            interp.setResponseHeader("Location", url);
            return Value::makeNil();
        });
        add(ns, "cookie", 2, [strArg](Interpreter& interp, std::vector<Value>& args,
                                      const Span& span) -> Value {
            std::string key = strArg(interp, args, 0, "res.cookie", span);
            std::string value = strArg(interp, args, 1, "res.cookie", span);
            interp.setResponseHeader("Set-Cookie", key + "=" + value + "; Path=/");
            return Value::makeNil();
        });
        add(ns, "type", 1, [strArg](Interpreter& interp, std::vector<Value>& args,
                                    const Span& span) -> Value {
            interp.setResponseHeader("Content-Type",
                                     strArg(interp, args, 0, "res.type", span));
            return Value::makeNil();
        });
    }

    // ---- net -------------------------------------------------------------
    {
        std::shared_ptr<Namespace> ns = getOrMake("net");
        auto verbCall = [strArg](Interpreter& interp, std::vector<Value>& args,
                                 const char* method, const char* fname,
                                 const Span& span) -> Value {
            std::string url = strArg(interp, args, 0, fname, span);
            std::string body;
            std::string headers;
            if (args.size() >= 2) body = strArg(interp, args, 1, fname, span);
            if (args.size() >= 3) headers = strArg(interp, args, 2, fname, span);
            HttpResponse result = Http::request(method, url, body, headers);
            if (!result.ok) interp.runtimeError(span, result.error);
            return Value::makeString(result.body);
        };
        add(ns, "patch", -1, [verbCall](Interpreter& interp, std::vector<Value>& args,
                                        const Span& span) -> Value {
            return verbCall(interp, args, "PATCH", "net.patch", span);
        });
        add(ns, "head", -1, [verbCall](Interpreter& interp, std::vector<Value>& args,
                                       const Span& span) -> Value {
            return verbCall(interp, args, "HEAD", "net.head", span);
        });
        add(ns, "json", -1, [strArg](Interpreter& interp, std::vector<Value>& args,
                                     const Span& span) -> Value {
            if (args.size() < 1 || args.size() > 3)
                interp.runtimeError(span, "net.json(url [, body [, headers]]) has an invalid signature");
            std::string url = strArg(interp, args, 0, "net.json", span);
            std::string body;
            if (args.size() >= 2) {
                if (args[1].type == Value::Type::String) body = *args[1].text;
                else body = jsonStringifyInterp(interp, args[1], span, "json.stringify");
            }
            std::string headers;
            if (args.size() == 3) headers = strArg(interp, args, 2, "net.json", span);
            HttpResponse result = Http::request(args.size() >= 2 ? "POST" : "GET",
                                                url, body, headers);
            if (!result.ok) interp.runtimeError(span, result.error);
            return parseJsonInterp(interp, result.body, span, "json.parse");
        });
    }

    // ---- xml -------------------------------------------------------------
    {
        std::shared_ptr<Namespace> ns = getOrMake("xml");
        auto nodeToValue = [](const XmlNode& node, auto&& self) -> Value {
            std::shared_ptr<std::vector<Value> > out(new std::vector<Value>());
            out->push_back(Value::makeString(node.name));
            std::shared_ptr<std::vector<Value> > attrs(new std::vector<Value>());
            for (std::map<std::string, std::string>::const_iterator it =
                     node.attributes.begin(); it != node.attributes.end(); ++it) {
                std::shared_ptr<std::vector<Value> > pair(new std::vector<Value>());
                pair->push_back(Value::makeString(it->first));
                pair->push_back(Value::makeString(it->second));
                attrs->push_back(Value::makeArray(pair));
            }
            out->push_back(Value::makeArray(attrs));
            out->push_back(Value::makeString(node.text));
            std::shared_ptr<std::vector<Value> > children(new std::vector<Value>());
            for (std::size_t i = 0; i < node.children.size(); ++i)
                children->push_back(self(node.children[i], self));
            out->push_back(Value::makeArray(children));
            return Value::makeArray(out);
        };
        auto nodeArg = [](Interpreter& interp, std::vector<Value>& args, std::size_t i,
                          const char* fname, const Span& span) -> std::shared_ptr<std::vector<Value> > {
            if (args[i].type != Value::Type::Array)
                interp.runtimeError(span, std::string(fname) + "() expects an xml node");
            return args[i].array;
        };
        add(ns, "read", 1, [nodeToValue, strArg](Interpreter& interp, std::vector<Value>& args,
                                                 const Span& span) -> Value {
            std::string text = strArg(interp, args, 0, "xml.read", span);
            XmlNode root;
            std::string error;
            if (!XmlParser::parse(text, root, error))
                interp.runtimeError(span, "xml.read() invalid XML: " + error);
            return nodeToValue(root, nodeToValue);
        });
        add(ns, "name", 1, [nodeArg](Interpreter& interp, std::vector<Value>& args,
                                     const Span& span) -> Value {
            return (*nodeArg(interp, args, 0, "xml.name", span))[0];
        });
        add(ns, "text", 1, [nodeArg](Interpreter& interp, std::vector<Value>& args,
                                     const Span& span) -> Value {
            return (*nodeArg(interp, args, 0, "xml.text", span))[2];
        });
        add(ns, "attr", 2, [nodeArg, strArg](Interpreter& interp, std::vector<Value>& args,
                                             const Span& span) -> Value {
            std::shared_ptr<std::vector<Value> > node = nodeArg(interp, args, 0, "xml.attr", span);
            std::string key = strArg(interp, args, 1, "xml.attr", span);
            std::shared_ptr<std::vector<Value> > attrs = (*node)[1].array;
            for (std::size_t i = 0; i < attrs->size(); ++i) {
                std::shared_ptr<std::vector<Value> > pair = (*attrs)[i].array;
                if ((*pair)[0].type == Value::Type::String && *(*pair)[0].text == key)
                    return (*pair)[1];
            }
            return Value::makeString(std::string());
        });
        add(ns, "children", 1, [nodeArg](Interpreter& interp, std::vector<Value>& args,
                                         const Span& span) -> Value {
            return (*nodeArg(interp, args, 0, "xml.children", span))[3];
        });
        add(ns, "get", 2, [nodeArg, strArg](Interpreter& interp, std::vector<Value>& args,
                                            const Span& span) -> Value {
            std::shared_ptr<std::vector<Value> > node = nodeArg(interp, args, 0, "xml.get", span);
            std::string name = strArg(interp, args, 1, "xml.get", span);
            std::shared_ptr<std::vector<Value> > children = (*node)[3].array;
            for (std::size_t i = 0; i < children->size(); ++i) {
                std::shared_ptr<std::vector<Value> > child = (*children)[i].array;
                if ((*child)[0].type == Value::Type::String && *(*child)[0].text == name)
                    return (*children)[i];
            }
            return Value::makeNil();
        });
    }

    // ---- Phase 42: additional canonical `konu.eylem` APIs -------------------
    // Every native here is registered under the exact name listed in
    // ApiNames.cpp. The bytecode engine mirrors this block in
    // registerDerivedApiNamespaces() with the same arities and error text.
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
        auto intervalOf = [](Interpreter& interp, const Value& value,
                             const char* fname, const Span& span) -> long long {
            long long ms = 0;
            if (value.type == Value::Type::Int) {
                ms = value.integer;
            } else if (value.type == Value::Type::String) {
                if (!cronutil::parseIntervalMs(*value.text, ms))
                    interp.runtimeError(span, std::string(fname) +
                        "() interval must be like '500ms', '5s', '1m' or '1h'");
            } else {
                interp.runtimeError(span,
                                    std::string(fname) + "() interval must be a duration");
            }
            if (ms < 0)
                interp.runtimeError(span,
                                    std::string(fname) + "() interval must not be negative");
            return ms;
        };
        auto valueArray = [](const std::vector<Value>& items) -> Value {
            std::shared_ptr<std::vector<Value> > out =
                std::make_shared<std::vector<Value> >(items);
            return Value::makeArray(out);
        };
        auto stringArray = [](const std::vector<std::string>& items) -> Value {
            std::shared_ptr<std::vector<Value> > out =
                std::make_shared<std::vector<Value> >();
            for (std::size_t i = 0; i < items.size(); ++i)
                out->push_back(Value::makeString(items[i]));
            return Value::makeArray(out);
        };
        // Numbers sort before strings; other values form a third group. The
        // rank keeps the comparator a strict weak ordering when a callback
        // mixes numbers and strings (matching the VM helper).
        auto lessValue = [](Interpreter& interp, const Value& a,
                            const Value& b) -> bool {
            const bool aNumber = isNumber(a);
            const bool bNumber = isNumber(b);
            const bool aString = a.type == Value::Type::String;
            const bool bString = b.type == Value::Type::String;
            const int aRank = aNumber ? 0 : (aString ? 1 : 2);
            const int bRank = bNumber ? 0 : (bString ? 1 : 2);
            if (aRank != bRank) return aRank < bRank;
            if (aRank == 0) return toDouble(a) < toDouble(b);
            if (aRank == 1) return *a.text < *b.text;
            return interp.stringify(a) < interp.stringify(b);
        };
        auto dbParams = [](Interpreter& interp, const Value& value,
                           const Span& span, const char* fname) -> std::vector<DbParam> {
            if (value.type != Value::Type::Array)
                interp.runtimeError(span,
                                    std::string(fname) + "() expects an array of parameters");
            std::vector<DbParam> out;
            const std::vector<Value>& items = *value.array;
            for (std::size_t i = 0; i < items.size(); ++i)
                out.push_back(dbParamOf(interp, items[i], span, fname));
            return out;
        };
        auto dbHandle = [](Interpreter& interp, const Value& value,
                           const Span& span, const char* fname) -> DbConn* {
            if (value.type != Value::Type::Int)
                interp.runtimeError(span,
                                    std::string(fname) + "() expects an integer handle");
            DbConn* conn = interp.dbConn(value.integer);
            if (!conn)
                interp.runtimeError(span, std::string(fname) + "() invalid handle");
            return conn;
        };

        // json.pretty / json.clone
        add(getOrMake("json"), "pretty", 1, [strArg](Interpreter& interp,
                std::vector<Value>& args, const Span& span) -> Value {
            return Value::makeString(apiextra::jsonPretty(
                strArg(interp, args, 0, "json.pretty", span)));
        });
        add(getOrMake("json"), "clone", 1, [](Interpreter&,
                std::vector<Value>& args, const Span&) -> Value {
            std::function<Value(const Value&, int)> copyValue =
                [&](const Value& value, int depth) -> Value {
                if (depth > 64) return Value::makeNil();
                if (value.type != Value::Type::Array) return value;
                std::shared_ptr<std::vector<Value> > out =
                    std::make_shared<std::vector<Value> >();
                for (std::size_t i = 0; i < value.array->size(); ++i)
                    out->push_back(copyValue((*value.array)[i], depth + 1));
                return Value::makeArray(out);
            };
            return copyValue(args[0], 0);
        });

        // path.abs / isAbs / relative / sep
        {
            std::shared_ptr<Namespace> ns = getOrMake("path");
            add(ns, "abs", 1, [strArg](Interpreter& interp,
                    std::vector<Value>& args, const Span& span) -> Value {
                return Value::makeString(fs::absolute(
                    strArg(interp, args, 0, "path.abs", span)));
            });
            add(ns, "isAbs", 1, [strArg](Interpreter& interp,
                    std::vector<Value>& args, const Span& span) -> Value {
                return Value::makeBool(apiextra::pathIsAbsolute(
                    strArg(interp, args, 0, "path.isAbs", span)));
            });
            add(ns, "relative", 2, [strArg](Interpreter& interp,
                    std::vector<Value>& args, const Span& span) -> Value {
                std::string from = strArg(interp, args, 0, "path.relative", span);
                std::string to = strArg(interp, args, 1, "path.relative", span);
                return Value::makeString(apiextra::pathRelative(from, to));
            });
            add(ns, "sep", 0, [](Interpreter&, std::vector<Value>&,
                    const Span&) -> Value {
                return Value::makeString(apiextra::pathSeparator());
            });
        }

        // url.join / url.encodeQuery
        {
            std::shared_ptr<Namespace> ns = getOrMake("url");
            add(ns, "join", 2, [strArg](Interpreter& interp,
                    std::vector<Value>& args, const Span& span) -> Value {
                std::string base = strArg(interp, args, 0, "url.join", span);
                std::string relative = strArg(interp, args, 1, "url.join", span);
                return Value::makeString(apiextra::urlJoin(base, relative));
            });
            add(ns, "encodeQuery", 1, [valueToPairs](Interpreter& interp,
                    std::vector<Value>& args, const Span& span) -> Value {
                urlutils::Pairs pairs =
                    valueToPairs(interp, args[0], "url.encodeQuery", span);
                return Value::makeString(apiextra::encodeQuery(pairs));
            });
        }

        // mail.validate
        add(getOrMake("mail"), "validate", 1, [strArg](Interpreter& interp,
                std::vector<Value>& args, const Span& span) -> Value {
            return Value::makeBool(validation::isEmail(
                strArg(interp, args, 0, "mail.validate", span)));
        });

        // cron.once
        add(getOrMake("cron"), "once", 2, [intervalOf](Interpreter& interp,
                std::vector<Value>& args, const Span& span) -> Value {
            long long ms = intervalOf(interp, args[0], "cron.once", span);
            if (args[1].type != Value::Type::Callable)
                interp.runtimeError(span, "cron.once() expects a function");
            return Value::makeInt(interp.addTimer(args[1], ms, 0, span));
        });

        // i18n.has / i18n.locale
        {
            std::shared_ptr<Namespace> ns = getOrMake("i18n");
            add(ns, "has", 1, [strArg](Interpreter& interp,
                    std::vector<Value>& args, const Span& span) -> Value {
                std::string key = strArg(interp, args, 0, "i18n.has", span);
                const I18nSettings& settings = interp.config().i18n;
                const char* locales[2] = { settings.locale.c_str(),
                                           settings.fallback.c_str() };
                for (int i = 0; i < 2; ++i) {
                    if (locales[i][0] == '\0') continue;
                    std::string path = fs::join(
                        settings.dir, std::string(locales[i]) + ".txt");
                    std::map<std::string, std::string> catalog =
                        i18nutil::loadCatalog(path);
                    if (catalog.find(key) != catalog.end())
                        return Value::makeBool(true);
                }
                return Value::makeBool(false);
            });
            add(ns, "locale", 0, [](Interpreter& interp,
                    std::vector<Value>&, const Span&) -> Value {
                return Value::makeString(interp.config().i18n.locale);
            });
        }

        // test.contains / test.throws
        {
            std::shared_ptr<Namespace> ns = getOrMake("test");
            add(ns, "contains", 2, [](Interpreter& interp,
                    std::vector<Value>& args, const Span& span) -> Value {
                bool found = false;
                if (args[0].type == Value::Type::String &&
                    args[1].type == Value::Type::String) {
                    found = args[0].text->find(*args[1].text) != std::string::npos;
                } else if (args[0].type == Value::Type::Array) {
                    for (std::size_t i = 0; i < args[0].array->size(); ++i) {
                        if (valuesEqual((*args[0].array)[i], args[1])) {
                            found = true;
                            break;
                        }
                    }
                } else {
                    interp.runtimeError(span,
                        "test.contains() expects a string or array");
                }
                if (found) return Value::makeBool(true);
                interp.runtimeError(span, "test.contains failed: expected '" +
                    interp.stringify(args[1]) + "' in '" +
                    interp.stringify(args[0]) + "'");
                return Value::makeNil();
            });
            add(ns, "throws", 1, [](Interpreter& interp,
                    std::vector<Value>& args, const Span& span) -> Value {
                if (args[0].type != Value::Type::Callable)
                    interp.runtimeError(span, "test.throws() expects a function");
                bool threw = false;
                try {
                    std::vector<Value> none;
                    args[0].callable->call(interp, none, span);
                } catch (const UserThrow&) {
                    threw = true;
                } catch (const RuntimeError&) {
                    threw = true;
                }
                return Value::makeBool(threw);
            });
        }

        // regex.test / match / replace / split
        {
            std::shared_ptr<Namespace> ns = getOrMake("regex");
            add(ns, "test", 2, [strArg](Interpreter& interp,
                    std::vector<Value>& args, const Span& span) -> Value {
                std::string text = strArg(interp, args, 0, "regex.test", span);
                std::string pattern = strArg(interp, args, 1, "regex.test", span);
                std::vector<std::string> groups;
                std::string error;
                bool matched = apiextra::regexMatches(text, pattern, groups, error);
                if (!error.empty())
                    interp.runtimeError(span, "regex.test() invalid pattern: " + error);
                return Value::makeBool(matched);
            });
            add(ns, "match", 2, [strArg, stringArray](Interpreter& interp,
                    std::vector<Value>& args, const Span& span) -> Value {
                std::string text = strArg(interp, args, 0, "regex.match", span);
                std::string pattern = strArg(interp, args, 1, "regex.match", span);
                std::vector<std::string> groups;
                std::string error;
                bool matched = apiextra::regexMatches(text, pattern, groups, error);
                if (!error.empty())
                    interp.runtimeError(span, "regex.match() invalid pattern: " + error);
                return matched ? stringArray(groups) : Value::makeNil();
            });
            add(ns, "replace", 3, [strArg](Interpreter& interp,
                    std::vector<Value>& args, const Span& span) -> Value {
                std::string text = strArg(interp, args, 0, "regex.replace", span);
                std::string pattern = strArg(interp, args, 1, "regex.replace", span);
                std::string replacement = strArg(interp, args, 2, "regex.replace", span);
                std::string out;
                std::string error;
                if (!apiextra::regexReplace(text, pattern, replacement, out, error))
                    interp.runtimeError(span, "regex.replace() invalid pattern: " + error);
                return Value::makeString(out);
            });
            add(ns, "split", 2, [strArg, stringArray](Interpreter& interp,
                    std::vector<Value>& args, const Span& span) -> Value {
                std::string text = strArg(interp, args, 0, "regex.split", span);
                std::string pattern = strArg(interp, args, 1, "regex.split", span);
                std::vector<std::string> parts;
                std::string error;
                if (!apiextra::regexSplit(text, pattern, parts, error))
                    interp.runtimeError(span, "regex.split() invalid pattern: " + error);
                return stringArray(parts);
            });
        }

        // cache.remember
        add(getOrMake("cache"), "remember", 3, [strArg](Interpreter& interp,
                std::vector<Value>& args, const Span& span) -> Value {
            std::string key = strArg(interp, args, 0, "cache.remember", span);
            if (args[1].type != Value::Type::Int)
                interp.runtimeError(span, "cache.remember() expects an integer ttl");
            if (args[2].type != Value::Type::Callable)
                interp.runtimeError(span, "cache.remember() expects a function");
            std::string cached;
            if (scriptcache::scriptCache().get(key, cached))
                return Value::makeString(cached);
            std::vector<Value> none;
            Value computed = args[2].callable->call(interp, none, span);
            cached = interp.stringify(computed);
            scriptcache::scriptCache().set(
                key, cached, static_cast<int>(args[1].integer));
            return Value::makeString(cached);
        });

        // res.file / res.download
        {
            std::shared_ptr<Namespace> ns = getOrMake("res");
            add(ns, "file", 1, [strArg](Interpreter& interp,
                    std::vector<Value>& args, const Span& span) -> Value {
                std::string path = strArg(interp, args, 0, "res.file", span);
                if (!fs::isSafeRelativePath(path))
                    interp.runtimeError(span,
                        "res.file() path must be a safe relative path");
                std::string data;
                if (!fs::readFileBytes(path, data))
                    interp.runtimeError(span, "res.file() could not read '" + path + "'");
                interp.emitValue(Value::makeString(data));
                return Value::makeNil();
            });
            add(ns, "download", -1, [strArg](Interpreter& interp,
                    std::vector<Value>& args, const Span& span) -> Value {
                if (args.empty() || args.size() > 2)
                    interp.runtimeError(span,
                        "res.download(path [, name]) has an invalid signature");
                std::string path = strArg(interp, args, 0, "res.download", span);
                if (!fs::isSafeRelativePath(path))
                    interp.runtimeError(span,
                        "res.download() path must be a safe relative path");
                std::string name = args.size() == 2
                    ? strArg(interp, args, 1, "res.download", span)
                    : fs::filename(path);
                std::string data;
                if (!fs::readFileBytes(path, data))
                    interp.runtimeError(span, "res.download() could not read '" + path + "'");
                interp.setResponseHeader(
                    "Content-Disposition",
                    "attachment; filename=\"" +
                        apiextra::contentDispositionName(name) + "\"");
                interp.emitValue(Value::makeString(data));
                return Value::makeNil();
            });
        }

        // req.accepts / req.isJson
        {
            std::shared_ptr<Namespace> ns = getOrMake("req");
            add(ns, "accepts", 1, [strArg, headerOf](Interpreter& interp,
                    std::vector<Value>& args, const Span& span) -> Value {
                std::string type = strArg(interp, args, 0, "req.accepts", span);
                return Value::makeBool(apiextra::acceptsMime(
                    headerOf(interp.requestData(), "Accept"), type));
            });
            add(ns, "isJson", 0, [headerOf](Interpreter& interp,
                    std::vector<Value>&, const Span&) -> Value {
                return Value::makeBool(apiextra::isJsonContentType(
                    headerOf(interp.requestData(), "Content-Type")));
            });
        }

        // fs.safeWrite
        add(getOrMake("fs"), "safeWrite", 2, [strArg](Interpreter& interp,
                std::vector<Value>& args, const Span& span) -> Value {
            std::string path = strArg(interp, args, 0, "fs.safeWrite", span);
            std::string data = strArg(interp, args, 1, "fs.safeWrite", span);
            return Value::makeBool(apiextra::fsSafeWrite(path, data));
        });

        // db.count / db.exists / db.upsert
        {
            std::shared_ptr<Namespace> ns = getOrMake("db");
            add(ns, "count", -1, [strArg, dbParams, dbHandle](Interpreter& interp,
                    std::vector<Value>& args, const Span& span) -> Value {
                if (args.size() < 2 || args.size() > 3)
                    interp.runtimeError(span,
                        "db.count(db, sql [, params]) has an invalid signature");
                DbConn* conn = dbHandle(interp, args[0], span, "db.count");
                std::string sql = strArg(interp, args, 1, "db.count", span);
                std::vector<DbParam> params;
                if (args.size() == 3)
                    params = dbParams(interp, args[2], span, "db.count");
                DbResult result;
                std::string error;
                if (!conn->queryPrepared(sql, params, result, error))
                    interp.runtimeError(span, "db.count() failed: " + error);
                if (result.rows.empty() || result.rows[0].values.empty())
                    return Value::makeInt(0);
                return Value::makeInt(std::strtoll(
                    result.rows[0].values[0].c_str(), NULL, 10));
            });
            add(ns, "exists", -1, [strArg, dbParams, dbHandle](Interpreter& interp,
                    std::vector<Value>& args, const Span& span) -> Value {
                if (args.size() < 2 || args.size() > 3)
                    interp.runtimeError(span,
                        "db.exists(db, sql [, params]) has an invalid signature");
                DbConn* conn = dbHandle(interp, args[0], span, "db.exists");
                std::string sql = strArg(interp, args, 1, "db.exists", span);
                std::vector<DbParam> params;
                if (args.size() == 3)
                    params = dbParams(interp, args[2], span, "db.exists");
                DbResult result;
                std::string error;
                if (!conn->queryPrepared(sql, params, result, error))
                    interp.runtimeError(span, "db.exists() failed: " + error);
                return Value::makeBool(!result.rows.empty());
            });
            add(ns, "upsert", 3, [strArg, arrayArg, dbHandle](Interpreter& interp,
                    std::vector<Value>& args, const Span& span) -> Value {
                DbConn* conn = dbHandle(interp, args[0], span, "db.upsert");
                std::string table = strArg(interp, args, 1, "db.upsert", span);
                if (!apiextra::isSafeSqlIdentifier(table))
                    interp.runtimeError(span, "db.upsert() unsafe table name");
                std::shared_ptr<std::vector<Value> > pairs =
                    arrayArg(interp, args, 2, "db.upsert", span);
                std::vector<std::string> columns;
                std::vector<DbParam> params;
                for (std::size_t i = 0; i < pairs->size(); ++i) {
                    const Value& pair = (*pairs)[i];
                    if (pair.type != Value::Type::Array || pair.array->size() != 2 ||
                        (*pair.array)[0].type != Value::Type::String)
                        interp.runtimeError(span,
                            "db.upsert() expects an array of [column, value] pairs");
                    std::string column = *(*pair.array)[0].text;
                    if (!apiextra::isSafeSqlIdentifier(column))
                        interp.runtimeError(span, "db.upsert() unsafe column name");
                    columns.push_back(column);
                    params.push_back(dbParamOf(interp, (*pair.array)[1], span, "db.upsert"));
                }
                if (columns.empty())
                    interp.runtimeError(span, "db.upsert() expects at least one column");
                std::string error;
                if (!conn->execPrepared(apiextra::upsertSql(table, columns),
                                        params, &error))
                    interp.runtimeError(span, "db.upsert() failed: " + error);
                return Value::makeInt(conn->changes());
            });
        }

        // arr.sortBy / uniqueBy / min / max
        {
            std::shared_ptr<Namespace> ns = getOrMake("arr");
            add(ns, "sortBy", 2, [arrayArg, lessValue, valueArray](Interpreter& interp,
                    std::vector<Value>& args, const Span& span) -> Value {
                std::shared_ptr<std::vector<Value> > items =
                    arrayArg(interp, args, 0, "arr.sortBy", span);
                argCallback(interp, args, 1, "arr.sortBy", span);
                std::vector<std::pair<Value, Value> > keyed;
                for (std::size_t i = 0; i < items->size(); ++i) {
                    std::vector<Value> callArgs(1, (*items)[i]);
                    Value key = args[1].callable->call(interp, callArgs, span);
                    keyed.push_back(std::make_pair(key, (*items)[i]));
                }
                std::stable_sort(keyed.begin(), keyed.end(),
                    [&](const std::pair<Value, Value>& a,
                        const std::pair<Value, Value>& b) {
                        return lessValue(interp, a.first, b.first);
                    });
                std::vector<Value> out;
                for (std::size_t i = 0; i < keyed.size(); ++i)
                    out.push_back(keyed[i].second);
                return valueArray(out);
            });
            add(ns, "uniqueBy", 2, [arrayArg, valueArray](Interpreter& interp,
                    std::vector<Value>& args, const Span& span) -> Value {
                std::shared_ptr<std::vector<Value> > items =
                    arrayArg(interp, args, 0, "arr.uniqueBy", span);
                argCallback(interp, args, 1, "arr.uniqueBy", span);
                std::vector<std::string> seen;
                std::vector<Value> out;
                for (std::size_t i = 0; i < items->size(); ++i) {
                    std::vector<Value> callArgs(1, (*items)[i]);
                    std::string key = interp.stringify(
                        args[1].callable->call(interp, callArgs, span));
                    bool duplicate = false;
                    for (std::size_t j = 0; j < seen.size(); ++j) {
                        if (seen[j] == key) { duplicate = true; break; }
                    }
                    if (!duplicate) {
                        seen.push_back(key);
                        out.push_back((*items)[i]);
                    }
                }
                return valueArray(out);
            });
            auto pickExtreme = [arrayArg, lessValue, valueArray](Interpreter& interp,
                    std::vector<Value>& args, const Span& span,
                    bool wantMax) -> Value {
                if (args.size() < 1 || args.size() > 2)
                    interp.runtimeError(span,
                        std::string(wantMax ? "arr.max" : "arr.min") +
                        "(array [, fn]) has an invalid signature");
                std::shared_ptr<std::vector<Value> > items =
                    arrayArg(interp, args, 0, wantMax ? "arr.max" : "arr.min", span);
                if (args.size() == 2)
                    argCallback(interp, args, 1, wantMax ? "arr.max" : "arr.min", span);
                if (items->empty()) return Value::makeNil();
                std::size_t best = 0;
                for (std::size_t i = 1; i < items->size(); ++i) {
                    Value a = (*items)[i];
                    Value b = (*items)[best];
                    if (args.size() == 2) {
                        std::vector<Value> ca(1, a), cb(1, b);
                        a = args[1].callable->call(interp, ca, span);
                        b = args[1].callable->call(interp, cb, span);
                    }
                    const bool lower = lessValue(interp, a, b);
                    if (wantMax ? lessValue(interp, b, a) : lower) best = i;
                }
                return (*items)[best];
            };
            add(ns, "min", -1, [pickExtreme](Interpreter& interp,
                    std::vector<Value>& args, const Span& span) -> Value {
                return pickExtreme(interp, args, span, false);
            });
            add(ns, "max", -1, [pickExtreme](Interpreter& interp,
                    std::vector<Value>& args, const Span& span) -> Value {
                return pickExtreme(interp, args, span, true);
            });
        }

        // ws.roomClients / ws.disconnect
        {
            std::shared_ptr<Namespace> ns = getOrMake("ws");
            add(ns, "roomClients", 1, [strArg](Interpreter& interp,
                    std::vector<Value>& args, const Span& span) -> Value {
                std::string room = strArg(interp, args, 0, "ws.roomClients", span);
                std::vector<long long> ids = server::ws::room(room);
                std::shared_ptr<std::vector<Value> > out =
                    std::make_shared<std::vector<Value> >();
                for (std::size_t i = 0; i < ids.size(); ++i)
                    out->push_back(Value::makeInt(ids[i]));
                return Value::makeArray(out);
            });
            add(ns, "disconnect", 1, [](Interpreter& interp,
                    std::vector<Value>& args, const Span& span) -> Value {
                if (args[0].type != Value::Type::Int)
                    interp.runtimeError(span,
                        "ws.disconnect() handle must be an integer");
                return Value::makeBool(server::ws::disconnect(args[0].integer));
            });
        }

        // crypto.pbkdf2 / aesEncrypt / aesDecrypt
        {
            std::shared_ptr<Namespace> ns = getOrMake("crypto");
            add(ns, "pbkdf2", -1, [strArg](Interpreter& interp,
                    std::vector<Value>& args, const Span& span) -> Value {
                if (args.size() < 2 || args.size() > 4)
                    interp.runtimeError(span,
                        "crypto.pbkdf2(password, salt [, iterations [, length]]) has an invalid signature");
                std::string password = strArg(interp, args, 0, "crypto.pbkdf2", span);
                std::string salt = strArg(interp, args, 1, "crypto.pbkdf2", span);
                long long iterations = 100000;
                long long length = 32;
                if (args.size() >= 3) {
                    if (args[2].type != Value::Type::Int)
                        interp.runtimeError(span,
                            "crypto.pbkdf2() iterations must be an integer");
                    iterations = args[2].integer;
                }
                if (args.size() == 4) {
                    if (args[3].type != Value::Type::Int)
                        interp.runtimeError(span,
                            "crypto.pbkdf2() length must be an integer");
                    length = args[3].integer;
                }
                std::string out;
                if (!cryptoextra::pbkdf2Hex(password, salt, iterations, length, out))
                    interp.runtimeError(span,
                        "crypto.pbkdf2() expects iterations in 1..1000000 and length in 1..1024");
                return Value::makeString(out);
            });
            add(ns, "aesEncrypt", 2, [strArg](Interpreter& interp,
                    std::vector<Value>& args, const Span& span) -> Value {
                std::string plain = strArg(interp, args, 0, "crypto.aesEncrypt", span);
                std::string key = strArg(interp, args, 1, "crypto.aesEncrypt", span);
                std::string out;
                if (!cryptoextra::aesGcmEncrypt(plain, key, out))
                    interp.runtimeError(span,
                        "crypto.aesEncrypt() expects a hex key of 16, 24 or 32 bytes");
                return Value::makeString(out);
            });
            add(ns, "aesDecrypt", 2, [strArg](Interpreter& interp,
                    std::vector<Value>& args, const Span& span) -> Value {
                std::string payload = strArg(interp, args, 0, "crypto.aesDecrypt", span);
                std::string key = strArg(interp, args, 1, "crypto.aesDecrypt", span);
                std::string out;
                if (!cryptoextra::aesGcmDecrypt(payload, key, out))
                    interp.runtimeError(span,
                        "crypto.aesDecrypt() could not decrypt the payload");
                return Value::makeString(out);
            });
        }

        // tpl.render
        add(getOrMake("tpl"), "render", 2, [strArg, valueToPairs](
                Interpreter& interp, std::vector<Value>& args,
                const Span& span) -> Value {
            std::string source = strArg(interp, args, 0, "tpl.render", span);
            tpltext::Values values =
                valueToPairs(interp, args[1], "tpl.render", span);
            return Value::makeString(
                tpltext::render(source, apimore::templateValues(values)));
        });

        // upload.meta
        add(getOrMake("upload"), "meta", 1, [strArg, pairsToValue](
                Interpreter& interp, std::vector<Value>& args,
                const Span& span) -> Value {
            std::string name = strArg(interp, args, 0, "upload.meta", span);
            const std::vector<RequestData::FilePart>& files =
                interp.requestData().files;
            for (std::size_t i = 0; i < files.size(); ++i) {
                if (files[i].name != name) continue;
                urlutils::Pairs pairs;
                pairs.push_back(std::make_pair(std::string("filename"), files[i].filename));
                pairs.push_back(std::make_pair(std::string("contentType"), files[i].contentType));
                pairs.push_back(std::make_pair(std::string("size"),
                                               std::to_string(files[i].data.size())));
                return pairsToValue(pairs);
            }
            return Value::makeNil();
        });
    }

    // ---- Phase 44: remaining canonical `konu.eylem` APIs ------------------
    // Mirrored in registerDerivedApiNamespaces() with identical arities,
    // validation order and error strings. All algorithms live in
    // common/ApiMoreUtils.h so the two engines cannot drift.
    {
        auto intArg = [](Interpreter& interp, const Value& value,
                         const char* fname, const Span& span) -> long long {
            if (value.type != Value::Type::Int)
                interp.runtimeError(span, std::string(fname) + "() expects an integer");
            return value.integer;
        };
        auto valueArray = [](const std::vector<Value>& items) -> Value {
            return Value::makeArray(std::make_shared<std::vector<Value> >(items));
        };
        auto stringArray = [](const std::vector<std::string>& items) -> Value {
            std::shared_ptr<std::vector<Value> > out =
                std::make_shared<std::vector<Value> >();
            for (std::size_t i = 0; i < items.size(); ++i)
                out->push_back(Value::makeString(items[i]));
            return Value::makeArray(out);
        };
        auto dbParams = [](Interpreter& interp, const Value& value,
                           const Span& span, const char* fname) -> std::vector<DbParam> {
            if (value.type != Value::Type::Array)
                interp.runtimeError(span,
                                    std::string(fname) + "() expects an array of parameters");
            std::vector<DbParam> out;
            const std::vector<Value>& items = *value.array;
            for (std::size_t i = 0; i < items.size(); ++i)
                out.push_back(dbParamOf(interp, items[i], span, fname));
            return out;
        };
        auto dbHandle = [](Interpreter& interp, const Value& value,
                           const Span& span, const char* fname) -> DbConn* {
            if (value.type != Value::Type::Int)
                interp.runtimeError(span,
                                    std::string(fname) + "() expects an integer handle");
            DbConn* conn = interp.dbConn(value.integer);
            if (!conn)
                interp.runtimeError(span, std::string(fname) + "() invalid handle");
            return conn;
        };
        auto dbRowsValue = [](const DbResult& result) -> Value {
            std::shared_ptr<std::vector<Value> > out =
                std::make_shared<std::vector<Value> >();
            std::shared_ptr<std::vector<Value> > header =
                std::make_shared<std::vector<Value> >();
            for (std::size_t i = 0; i < result.header.size(); ++i)
                header->push_back(Value::makeString(result.header[i]));
            out->push_back(Value::makeArray(header));
            for (std::size_t r = 0; r < result.rows.size(); ++r) {
                std::shared_ptr<std::vector<Value> > row =
                    std::make_shared<std::vector<Value> >();
                for (std::size_t c = 0; c < result.rows[r].values.size(); ++c)
                    row->push_back(Value::makeString(result.rows[r].values[c]));
                out->push_back(Value::makeArray(row));
            }
            return Value::makeArray(out);
        };

        // req.input / req.all / req.headers / req.cookies
        add(getOrMake("req"), "input", 1, [strArg](Interpreter& interp,
                std::vector<Value>& args, const Span& span) -> Value {
            const std::string key = strArg(interp, args, 0, "req.input", span);
            const RequestData& req = interp.requestData();
            for (std::size_t i = 0; i < req.form.size(); ++i)
                if (req.form[i].first == key) return Value::makeString(req.form[i].second);
            for (std::size_t i = 0; i < req.params.size(); ++i)
                if (req.params[i].first == key) return Value::makeString(req.params[i].second);
            return Value::makeNil();
        });
        add(getOrMake("req"), "all", 0, [pairsToValue](Interpreter& interp,
                std::vector<Value>&, const Span&) -> Value {
            urlutils::Pairs out;
            const RequestData& req = interp.requestData();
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
            return pairsToValue(out);
        });
        add(getOrMake("req"), "headers", 0, [pairsToValue](Interpreter& interp,
                std::vector<Value>&, const Span&) -> Value {
            urlutils::Pairs out;
            const std::vector<std::pair<std::string, std::string> >& headers =
                interp.requestData().headers;
            for (std::size_t i = 0; i < headers.size(); ++i) out.push_back(headers[i]);
            return pairsToValue(out);
        });
        add(getOrMake("req"), "cookies", 0, [pairsToValue](Interpreter& interp,
                std::vector<Value>&, const Span&) -> Value {
            urlutils::Pairs out;
            const std::map<std::string, std::string>& cookies =
                interp.requestData().cookies;
            for (std::map<std::string, std::string>::const_iterator it = cookies.begin();
                 it != cookies.end(); ++it)
                out.push_back(*it);
            return pairsToValue(out);
        });

        // res.render / res.noCache / res.clearCookie / res.securityHeaders
        add(getOrMake("res"), "render", 2, [strArg, valueToPairs](Interpreter& interp,
                std::vector<Value>& args, const Span& span) -> Value {
            const std::string name = strArg(interp, args, 0, "res.render", span);
            const urlutils::Pairs pairs =
                valueToPairs(interp, args[1], "res.render", span);
            std::string source;
            if (!apimore::readSafeTemplate(interp.config().templates.dir, name, source))
                return Value::makeBool(false);
            interp.out_ << tpltext::render(
                source, apimore::templateValues(pairs));
            return Value::makeBool(true);
        });
        add(getOrMake("res"), "noCache", 0, [](Interpreter& interp,
                std::vector<Value>&, const Span&) -> Value {
            interp.setResponseHeader("Cache-Control", "no-store, no-cache, must-revalidate");
            interp.setResponseHeader("Pragma", "no-cache");
            interp.setResponseHeader("Expires", "0");
            return Value::makeBool(true);
        });
        add(getOrMake("res"), "clearCookie", 1, [strArg](Interpreter& interp,
                std::vector<Value>& args, const Span& span) -> Value {
            const std::string name = strArg(interp, args, 0, "res.clearCookie", span);
            if (!apiextra::isSafeSqlIdentifier(name))
                interp.runtimeError(span, "res.clearCookie() expects a safe cookie name");
            interp.setResponseHeader("Set-Cookie",
                name + "=; Path=/; Max-Age=0; HttpOnly; SameSite=Lax");
            return Value::makeBool(true);
        });
        add(getOrMake("res"), "securityHeaders", 0, [](Interpreter& interp,
                std::vector<Value>&, const Span&) -> Value {
            interp.setResponseHeader("X-Content-Type-Options", "nosniff");
            interp.setResponseHeader("X-Frame-Options", "DENY");
            interp.setResponseHeader("Referrer-Policy", "no-referrer");
            interp.setResponseHeader("Content-Security-Policy", "default-src 'self'");
            return Value::makeBool(true);
        });

        // app.health / app.metrics / app.setting / app.debug
        add(getOrMake("app"), "health", 0, [pairsToValue](Interpreter&,
                std::vector<Value>&, const Span&) -> Value {
            urlutils::Pairs out;
            out.push_back(std::make_pair(std::string("status"), std::string("ok")));
            out.push_back(std::make_pair(std::string("version"),
                                         std::string(APEX3_VERSION)));
            out.push_back(std::make_pair(std::string("platform"),
                                         platform::name()));
            return pairsToValue(out);
        });
        add(getOrMake("app"), "metrics", 0, [pairsToValue](Interpreter&,
                std::vector<Value>&, const Span&) -> Value {
            return pairsToValue(apimore::metricsSnapshot());
        });
        add(getOrMake("app"), "setting", 1, [strArg](Interpreter& interp,
                std::vector<Value>& args, const Span& span) -> Value {
            const std::string key = strArg(interp, args, 0, "app.setting", span);
            const Config& config = interp.config();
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
            return found ? Value::makeString(value) : Value::makeNil();
        });
        add(getOrMake("app"), "debug", 0, [](Interpreter& interp,
                std::vector<Value>&, const Span&) -> Value {
            const Config& config = interp.config();
            return Value::makeBool(config.server.live || config.errors.detail == "always");
        });

        // check.validate / html.sanitize
        add(getOrMake("check"), "validate", 2, [valueToPairs, pairsToValue](
                Interpreter& interp, std::vector<Value>& args,
                const Span& span) -> Value {
            const urlutils::Pairs rules = valueToPairs(interp, args[0], "check.validate", span);
            const urlutils::Pairs values = valueToPairs(interp, args[1], "check.validate", span);
            urlutils::Pairs errors;
            apimore::validateFields(rules, values, errors);
            return pairsToValue(errors);
        });
        add(getOrMake("html"), "sanitize", 1, [strArg](Interpreter& interp,
                std::vector<Value>& args, const Span& span) -> Value {
            return Value::makeString(apimore::htmlSanitize(
                strArg(interp, args, 0, "html.sanitize", span)));
        });

        // db.paginate / db.execMany
        add(getOrMake("db"), "paginate", 4, [dbHandle, strArg, intArg, dbRowsValue,
                pairsToValue](Interpreter& interp, std::vector<Value>& args,
                const Span& span) -> Value {
            DbConn* conn = dbHandle(interp, args[0], span, "db.paginate");
            const std::string sql = strArg(interp, args, 1, "db.paginate", span);
            const long long page = intArg(interp, args[2], "db.paginate", span);
            const long long perPage = intArg(interp, args[3], "db.paginate", span);
            apimore::PageResult result;
            if (!apimore::paginate(conn, sql, page, perPage, result))
                interp.runtimeError(span, "db.paginate() failed: " + result.error);
            urlutils::Pairs out;
            out.push_back(std::make_pair(std::string("total"), std::to_string(result.total)));
            out.push_back(std::make_pair(std::string("page"), std::to_string(result.page)));
            out.push_back(std::make_pair(std::string("perPage"), std::to_string(result.perPage)));
            out.push_back(std::make_pair(std::string("pages"), std::to_string(result.pages)));
            const Value meta = pairsToValue(out); // deterministic key order
            std::shared_ptr<std::vector<Value> > rows = std::make_shared<std::vector<Value> >();
            rows->push_back(meta);
            rows->push_back(dbRowsValue(result.rows));
            return Value::makeArray(rows);
        });
        add(getOrMake("db"), "execMany", 3, [dbHandle, strArg, arrayArg, dbParams](
                Interpreter& interp, std::vector<Value>& args,
                const Span& span) -> Value {
            DbConn* conn = dbHandle(interp, args[0], span, "db.execMany");
            const std::string sql = strArg(interp, args, 1, "db.execMany", span);
            const std::shared_ptr<std::vector<Value> > batches =
                arrayArg(interp, args, 2, "db.execMany", span);
            std::vector<std::vector<DbParam> > all;
            for (std::size_t i = 0; i < batches->size(); ++i)
                all.push_back(dbParams(interp, (*batches)[i], span, "db.execMany"));
            std::string error;
            long long changed = 0;
            if (!apimore::execMany(conn, sql, all, error, changed))
                interp.runtimeError(span, "db.execMany() failed: " + error);
            return Value::makeInt(changed);
        });

        // log.with
        add(getOrMake("log"), "with", 2, [valueToPairs, strArg](Interpreter& interp,
                std::vector<Value>& args, const Span& span) -> Value {
            const urlutils::Pairs context = valueToPairs(interp, args[0], "log.with", span);
            const std::string message = strArg(interp, args, 1, "log.with", span);
            interp.out_ << apimore::logLine(context, message) << '\n';
            return Value::makeBool(true);
        });

        // arr.pluck / arr.indexBy
        add(getOrMake("arr"), "pluck", 2, [strArg, arrayArg, valueArray](
                Interpreter& interp, std::vector<Value>& args,
                const Span& span) -> Value {
            const std::shared_ptr<std::vector<Value> > rows =
                arrayArg(interp, args, 0, "arr.pluck", span);
            const std::string key = strArg(interp, args, 1, "arr.pluck", span);
            std::vector<Value> out;
            for (std::size_t i = 0; i < rows->size(); ++i) {
                const Value& row = (*rows)[i];
                out.push_back(Value::makeNil());
                if (row.type != Value::Type::Array) continue;
                for (std::size_t j = 0; j < row.array->size(); ++j) {
                    const Value& pair = (*row.array)[j];
                    if (pair.type == Value::Type::Array && pair.array->size() >= 2 &&
                        (*pair.array)[0].type == Value::Type::String &&
                        *(*pair.array)[0].text == key) {
                        out.back() = (*pair.array)[1];
                        break;
                    }
                }
            }
            return valueArray(out);
        });
        add(getOrMake("arr"), "indexBy", 2, [strArg, arrayArg, valueArray](
                Interpreter& interp, std::vector<Value>& args,
                const Span& span) -> Value {
            const std::shared_ptr<std::vector<Value> > rows =
                arrayArg(interp, args, 0, "arr.indexBy", span);
            const std::string key = strArg(interp, args, 1, "arr.indexBy", span);
            std::vector<Value> out;
            for (std::size_t i = 0; i < rows->size(); ++i) {
                const Value& row = (*rows)[i];
                if (row.type != Value::Type::Array) continue;
                for (std::size_t j = 0; j < row.array->size(); ++j) {
                    const Value& pair = (*row.array)[j];
                    if (pair.type == Value::Type::Array && pair.array->size() >= 2 &&
                        (*pair.array)[0].type == Value::Type::String &&
                        *(*pair.array)[0].text == key) {
                        std::shared_ptr<std::vector<Value> > entry =
                            std::make_shared<std::vector<Value> >();
                        entry->push_back(
                            Value::makeString(interp.stringify((*pair.array)[1])));
                        entry->push_back(row);
                        out.push_back(Value::makeArray(entry));
                        break;
                    }
                }
            }
            return valueArray(out);
        });

        // json.path
        add(getOrMake("json"), "path", 2, [strArg](Interpreter& interp,
                std::vector<Value>& args, const Span& span) -> Value {
            const std::string text = strArg(interp, args, 0, "json.path", span);
            const std::string path = strArg(interp, args, 1, "json.path", span);
            std::string out;
            if (!apimore::jsonPath(text, path, out)) return Value::makeNil();
            return Value::makeString(out);
        });

        // i18n.plural / i18n.formatDate
        add(getOrMake("i18n"), "plural", 2, [strArg, intArg](Interpreter& interp,
                std::vector<Value>& args, const Span& span) -> Value {
            const std::string key = strArg(interp, args, 0, "i18n.plural", span);
            const long long count = intArg(interp, args[1], "i18n.plural", span);
            const I18nSettings& settings = interp.config().i18n;
            i18nutil::Values variables;
            variables.push_back(std::make_pair(std::string("count"), std::to_string(count)));
            const std::string key2 = apimore::pluralKey(key, count);
            std::string text = apimore::translate(
                settings.dir, settings.locale, settings.fallback, key2, variables);
            if (text == key2 && key2 != key)
                text = apimore::translate(settings.dir, settings.locale,
                                          settings.fallback, key, variables);
            return Value::makeString(text);
        });
        add(getOrMake("i18n"), "formatDate", -1, [intArg, strArg](Interpreter& interp,
                std::vector<Value>& args, const Span& span) -> Value {
            if (args.size() < 1 || args.size() > 2)
                interp.runtimeError(span,
                    "i18n.formatDate(epoch [, format]) has an invalid signature");
            const long long epoch = intArg(interp, args[0], "i18n.formatDate", span);
            std::string format = "%Y-%m-%d";
            if (args.size() == 2)
                format = strArg(interp, args, 1, "i18n.formatDate", span);
            std::string out;
            if (!apimore::formatDate(epoch, format, out))
                interp.runtimeError(span, "i18n.formatDate() could not format the date");
            return Value::makeString(out);
        });

        // crypto.jwtSign / crypto.jwtVerify / crypto.randomInt
        add(getOrMake("crypto"), "jwtSign", 2, [strArg](Interpreter& interp,
                std::vector<Value>& args, const Span& span) -> Value {
            const std::string payload = strArg(interp, args, 0, "crypto.jwtSign", span);
            const std::string key = strArg(interp, args, 1, "crypto.jwtSign", span);
            std::string token;
            apimore::jwtSign(payload, key, token);
            return Value::makeString(token);
        });
        add(getOrMake("crypto"), "jwtVerify", 2, [strArg](Interpreter& interp,
                std::vector<Value>& args, const Span& span) -> Value {
            const std::string token = strArg(interp, args, 0, "crypto.jwtVerify", span);
            const std::string key = strArg(interp, args, 1, "crypto.jwtVerify", span);
            std::string payload;
            return Value::makeBool(apimore::jwtVerify(token, key, payload));
        });
        add(getOrMake("crypto"), "randomInt", 1, [intArg](Interpreter& interp,
                std::vector<Value>& args, const Span& span) -> Value {
            const long long max = intArg(interp, args[0], "crypto.randomInt", span);
            if (max <= 0)
                interp.runtimeError(span, "crypto.randomInt() expects a positive maximum");
            return Value::makeInt(apimore::randomInt(max));
        });

        // mail.queue / mail.template / mail.attach
        add(getOrMake("mail"), "queue", 1, [valueToPairs](Interpreter& interp,
                std::vector<Value>& args, const Span& span) -> Value {
            const urlutils::Pairs options = valueToPairs(interp, args[0], "mail.queue", span);
            return Value::makeBool(apimore::enqueueMail(options));
        });
        add(getOrMake("mail"), "template", 2, [strArg, valueToPairs](
                Interpreter& interp, std::vector<Value>& args,
                const Span& span) -> Value {
            const std::string name = strArg(interp, args, 0, "mail.template", span);
            const urlutils::Pairs options = valueToPairs(interp, args[1], "mail.template", span);
            std::string source;
            if (!apimore::readSafeTemplate(interp.config().templates.dir, name, source))
                return Value::makeBool(false);
            const std::string body = tpltext::render(
                source, apimore::templateValues(options));
            mail::Message message;
            for (std::size_t i = 0; i < options.size(); ++i) {
                if (options[i].first == "to") message.to = options[i].second;
                else if (options[i].first == "from") message.from = options[i].second;
                else if (options[i].first == "subject") message.subject = options[i].second;
            }
            message.body = body;
            return Value::makeBool(mail::sendMessage(interp.config().mail, message).ok);
        });
        add(getOrMake("mail"), "attach", 1, [valueToPairs](Interpreter& interp,
                std::vector<Value>& args, const Span& span) -> Value {
            const urlutils::Pairs options = valueToPairs(interp, args[0], "mail.attach", span);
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
            return Value::makeBool(mail::sendMessage(interp.config().mail, message).ok);
        });

        // net.retry
        add(getOrMake("net"), "retry", -1, [intArg, strArg](Interpreter& interp,
                std::vector<Value>& args, const Span& span) -> Value {
            if (args.size() < 2 || args.size() > 6)
                interp.runtimeError(span,
                    "net.retry(method, url [, body [, headers [, attempts [, backoffMs]]]]) has an invalid signature");
            const std::string method = strArg(interp, args, 0, "net.retry", span);
            const std::string url = strArg(interp, args, 1, "net.retry", span);
            std::string body;
            std::string headers;
            long long attempts = 3;
            long long backoff = 0;
            if (args.size() > 2) body = strArg(interp, args, 2, "net.retry", span);
            if (args.size() > 3) headers = strArg(interp, args, 3, "net.retry", span);
            if (args.size() > 4) attempts = intArg(interp, args[4], "net.retry", span);
            if (args.size() > 5) backoff = intArg(interp, args[5], "net.retry", span);
            const HttpResponse response = apimore::requestWithRetry(
                method, url, body, headers, static_cast<int>(attempts),
                static_cast<int>(backoff));
            if (!response.ok)
                interp.runtimeError(span, std::string("net.retry() request failed: ") +
                                              response.error);
            std::shared_ptr<std::vector<Value> > out =
                std::make_shared<std::vector<Value> >();
            out->push_back(Value::makeInt(response.status));
            out->push_back(Value::makeString(response.body));
            return Value::makeArray(out);
        });

        // fs.atomicWrite / fs.temp / fs.size / fs.ensureDir
        add(getOrMake("fs"), "atomicWrite", 2, [strArg](Interpreter& interp,
                std::vector<Value>& args, const Span& span) -> Value {
            const std::string path = strArg(interp, args, 0, "fs.atomicWrite", span);
            const std::string data = strArg(interp, args, 1, "fs.atomicWrite", span);
            return Value::makeBool(apimore::atomicWrite(path, data));
        });
        add(getOrMake("fs"), "temp", -1, [strArg](Interpreter& interp,
                std::vector<Value>& args, const Span& span) -> Value {
            if (args.size() > 1)
                interp.runtimeError(span, "fs.temp([prefix]) has an invalid signature");
            std::string prefix = "apex3-tmp";
            if (args.size() == 1)
                prefix = strArg(interp, args, 0, "fs.temp", span);
            return Value::makeString(apimore::tempPath(prefix));
        });
        add(getOrMake("fs"), "size", 1, [strArg](Interpreter& interp,
                std::vector<Value>& args, const Span& span) -> Value {
            const fs::Stat info = fs::stat(strArg(interp, args, 0, "fs.size", span));
            return Value::makeInt(info.exists ? info.size : -1);
        });
        add(getOrMake("fs"), "ensureDir", 1, [strArg](Interpreter& interp,
                std::vector<Value>& args, const Span& span) -> Value {
            return Value::makeBool(fs::createDirectories(
                strArg(interp, args, 0, "fs.ensureDir", span)));
        });

        // cron.list / cron.status
        add(getOrMake("cron"), "list", 0, [pairsToValue, valueArray](Interpreter& interp,
                std::vector<Value>&, const Span&) -> Value {
            const std::vector<std::pair<int, int> > timers = interp.timerSnapshot();
            std::vector<Value> out;
            for (std::size_t i = 0; i < timers.size(); ++i) {
                urlutils::Pairs entry;
                entry.push_back(std::make_pair(std::string("id"),
                                               std::to_string(timers[i].first)));
                entry.push_back(std::make_pair(std::string("period"),
                                               std::to_string(timers[i].second)));
                out.push_back(pairsToValue(entry));
            }
            return valueArray(out);
        });
        add(getOrMake("cron"), "status", 1, [intArg](Interpreter& interp,
                std::vector<Value>& args, const Span& span) -> Value {
            const long long id = intArg(interp, args[0], "cron.status", span);
            const std::vector<std::pair<int, int> > timers = interp.timerSnapshot();
            for (std::size_t i = 0; i < timers.size(); ++i)
                if (timers[i].first == id) return Value::makeBool(true);
            return Value::makeBool(false);
        });

        // sessions.count / sessions.keys
        add(getOrMake("sessions"), "count", 0, [](Interpreter&,
                std::vector<Value>&, const Span&) -> Value {
            return Value::makeInt(
                static_cast<long long>(sessionstore::scriptStore().size()));
        });
        add(getOrMake("sessions"), "keys", 0, [stringArray](Interpreter&,
                std::vector<Value>&, const Span&) -> Value {
            return stringArray(sessionstore::scriptStore().keys());
        });

        // tpl.exists / tpl.setGlobal
        add(getOrMake("tpl"), "exists", 1, [strArg](Interpreter& interp,
                std::vector<Value>& args, const Span& span) -> Value {
            return Value::makeBool(apimore::templateExists(
                interp.config().templates.dir,
                strArg(interp, args, 0, "tpl.exists", span)));
        });
        add(getOrMake("tpl"), "setGlobal", 2, [strArg](Interpreter& interp,
                std::vector<Value>& args, const Span& span) -> Value {
            const std::string key = strArg(interp, args, 0, "tpl.setGlobal", span);
            const std::string value = strArg(interp, args, 1, "tpl.setGlobal", span);
            apimore::setTemplateGlobal(key, value);
            return Value::makeBool(true);
        });

        // upload.validate / text.mask / text.normalize
        add(getOrMake("upload"), "validate", 3, [strArg, intArg](
                Interpreter& interp, std::vector<Value>& args,
                const Span& span) -> Value {
            const std::string name = strArg(interp, args, 0, "upload.validate", span);
            const long long maxBytes = intArg(interp, args[1], "upload.validate", span);
            const std::string extensions = strArg(interp, args, 2, "upload.validate", span);
            const std::vector<RequestData::FilePart>& files = interp.requestData().files;
            for (std::size_t i = 0; i < files.size(); ++i) {
                if (files[i].name != name) continue;
                return Value::makeBool(apimore::validateUpload(
                    files[i].filename, files[i].data.size(), maxBytes, extensions));
            }
            return Value::makeBool(false);
        });
        add(getOrMake("text"), "mask", 2, [strArg, intArg](Interpreter& interp,
                std::vector<Value>& args, const Span& span) -> Value {
            const std::string value = strArg(interp, args, 0, "text.mask", span);
            const long long visible = intArg(interp, args[1], "text.mask", span);
            return Value::makeString(apimore::textMask(value, visible));
        });
        add(getOrMake("text"), "normalize", 1, [strArg](Interpreter& interp,
                std::vector<Value>& args, const Span& span) -> Value {
            return Value::makeString(apimore::textNormalize(
                strArg(interp, args, 0, "text.normalize", span)));
        });
    }
}

void Interpreter::installCanonicalAliases() {
    // Derived from ApiNames.cpp so adding a legacy mapping installs the alias
    // in both engines without touching a second hard-coded namespace list.
    const std::vector<std::string> namespaces =
        apinames::allLegacyNamespaces();
    for (std::size_t i = 0; i < namespaces.size(); ++i) {
        const std::string legacyNamespace = namespaces[i];
        Value sourceValue;
        if (!globals_->get(legacyNamespace, sourceValue) ||
            sourceValue.type != Value::Type::Namespace) continue;

        std::vector<apinames::Alias> aliases =
            apinames::aliasesForNamespace(legacyNamespace);
        for (std::size_t j = 0; j < aliases.size(); ++j) {
            const apinames::Alias& alias = aliases[j];
            Value targetValue;
            if (!globals_->get(alias.canonicalNamespace, targetValue)) {
                std::shared_ptr<Namespace> created = std::make_shared<Namespace>();
                created->name = alias.canonicalNamespace;
                targetValue = Value::makeNamespace(created);
                globals_->define(alias.canonicalNamespace, targetValue);
            } else if (targetValue.type != Value::Type::Namespace) {
                // `str`, `int`, ... are existing global functions. Never replace
                // them with a namespace alias.
                continue;
            }
            std::unordered_map<std::string, Value>::const_iterator member =
                sourceValue.ns->members.find(alias.legacyField);
            if (member == sourceValue.ns->members.end()) continue;
            targetValue.ns->members[alias.canonicalField] = member->second;
        }
    }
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
    add("html", 1, [escapeHtml](Interpreter& interp, std::vector<Value>& args,
                                     const Span& span) -> Value {
        if (args[0].type != Value::Type::String)
            interp.runtimeError(span, "html.escape() expects a string");
        return Value::makeString(escapeHtml(*args[0].text));
    });
    add("htmlAttr", 1, [escapeHtml](Interpreter& interp, std::vector<Value>& args,
                                         const Span& span) -> Value {
        if (args[0].type != Value::Type::String)
            interp.runtimeError(span, "html.attr() expects a string");
        return Value::makeString(escapeHtml(*args[0].text));
    });
    add("slug", 1, [](Interpreter& interp, std::vector<Value>& args,
                          const Span& span) -> Value {
        if (args[0].type != Value::Type::String)
            interp.runtimeError(span, "text.slug() expects a string");
        std::string out;
        bool dash = false;
        for (std::size_t i = 0; i < args[0].text->size(); ++i) {
            unsigned char c = static_cast<unsigned char>((*args[0].text)[i]);
            if (std::isalnum(c)) {
                out += static_cast<char>(std::tolower(c));
                dash = false;
            } else if (!dash && !out.empty()) {
                out += '-';
                dash = true;
            }
        }
        while (!out.empty() && out[out.size() - 1] == '-') out.erase(out.size() - 1);
        return Value::makeString(out);
    });
    add("truncate", 2, [](Interpreter& interp, std::vector<Value>& args,
                              const Span& span) -> Value {
        if (args[0].type != Value::Type::String || args[1].type != Value::Type::Int)
            interp.runtimeError(span, "text.truncate() expects a string and an integer");
        std::string text = *args[0].text;
        std::size_t limit = args[1].integer < 0 ? 0
                                                 : static_cast<std::size_t>(args[1].integer);
        if (text.size() <= limit) return Value::makeString(text);
        return Value::makeString(text.substr(0, limit) + "...");
    });
    add("words", 1, [](Interpreter& interp, std::vector<Value>& args,
                       const Span& span) -> Value {
        if (args[0].type != Value::Type::String)
            interp.runtimeError(span, "text.words() expects a string");
        std::vector<std::string> parts = valueutils::words(*args[0].text);
        std::shared_ptr<std::vector<Value> > arr(new std::vector<Value>());
        for (std::size_t i = 0; i < parts.size(); ++i)
            arr->push_back(Value::makeString(parts[i]));
        return Value::makeArray(arr);
    });
    add("lines", 1, [](Interpreter& interp, std::vector<Value>& args,
                       const Span& span) -> Value {
        if (args[0].type != Value::Type::String)
            interp.runtimeError(span, "text.lines() expects a string");
        std::vector<std::string> parts = valueutils::lines(*args[0].text);
        std::shared_ptr<std::vector<Value> > arr(new std::vector<Value>());
        for (std::size_t i = 0; i < parts.size(); ++i)
            arr->push_back(Value::makeString(parts[i]));
        return Value::makeArray(arr);
    });
    add("camel", 1, [](Interpreter& interp, std::vector<Value>& args,
                       const Span& span) -> Value {
        if (args[0].type != Value::Type::String)
            interp.runtimeError(span, "text.camel() expects a string");
        return Value::makeString(valueutils::camel(*args[0].text));
    });
    add("snake", 1, [](Interpreter& interp, std::vector<Value>& args,
                       const Span& span) -> Value {
        if (args[0].type != Value::Type::String)
            interp.runtimeError(span, "text.snake() expects a string");
        return Value::makeString(valueutils::snake(*args[0].text));
    });
    add("reverse", 1, [](Interpreter& interp, std::vector<Value>& args,
                         const Span& span) -> Value {
        if (args[0].type != Value::Type::String)
            interp.runtimeError(span, "text.reverse() expects a string");
        return Value::makeString(valueutils::reverse(*args[0].text));
    });
    add("format", -1, [](Interpreter& interp, std::vector<Value>& args,
                         const Span& span) -> Value {
        if (args.empty() || args[0].type != Value::Type::String)
            interp.runtimeError(span, "text.format() expects a pattern string");
        std::vector<std::string> values;
        for (std::size_t i = 1; i < args.size(); ++i)
            values.push_back(interp.stringify(args[i]));
        std::string out;
        if (!valueutils::format(*args[0].text, values, out))
            interp.runtimeError(span,
                "text.format() placeholder count does not match arguments");
        return Value::makeString(out);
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
    // Functional helpers. Callbacks receive (item) for map/filter/find/some/
    // every and (acc, item) for reduce — identical to the VM engine.
    add("map", 2, [](Interpreter& interp, std::vector<Value>& args, const Span& span) -> Value {
        if (args[0].type != Value::Type::Array) interp.runtimeError(span, "array.map() expects an array");
        argCallback(interp, args, 1, "array.map", span);
        std::shared_ptr<std::vector<Value>> out = std::make_shared<std::vector<Value>>();
        out->reserve(args[0].array->size());
        for (const Value& item : *args[0].array) {
            std::vector<Value> cbArgs;
            cbArgs.push_back(item);
            out->push_back(args[1].callable->call(interp, cbArgs, span));
        }
        return Value::makeArray(out);
    });
    add("filter", 2, [](Interpreter& interp, std::vector<Value>& args, const Span& span) -> Value {
        if (args[0].type != Value::Type::Array) interp.runtimeError(span, "array.filter() expects an array");
        argCallback(interp, args, 1, "array.filter", span);
        std::shared_ptr<std::vector<Value>> out = std::make_shared<std::vector<Value>>();
        for (const Value& item : *args[0].array) {
            std::vector<Value> cbArgs;
            cbArgs.push_back(item);
            if (isTruthy(args[1].callable->call(interp, cbArgs, span))) {
                out->push_back(item);
            }
        }
        return Value::makeArray(out);
    });
    add("reduce", -1, [](Interpreter& interp, std::vector<Value>& args, const Span& span) -> Value {
        int argc = static_cast<int>(args.size());
        if (argc < 2 || argc > 3) {
            interp.runtimeError(span, "array.reduce(a, fn [, initial]) has an invalid signature");
        }
        if (args[0].type != Value::Type::Array) interp.runtimeError(span, "array.reduce() expects an array");
        argCallback(interp, args, 1, "array.reduce", span);
        std::size_t start = 0;
        Value acc;
        if (argc == 3) {
            acc = args[2];
        } else {
            if (args[0].array->empty()) {
                interp.runtimeError(span, "array.reduce() of empty array with no initial value");
            }
            acc = (*args[0].array)[0];
            start = 1;
        }
        for (std::size_t i = start; i < args[0].array->size(); ++i) {
            std::vector<Value> cbArgs;
            cbArgs.push_back(acc);
            cbArgs.push_back((*args[0].array)[i]);
            acc = args[1].callable->call(interp, cbArgs, span);
        }
        return acc;
    });
    add("find", 2, [](Interpreter& interp, std::vector<Value>& args, const Span& span) -> Value {
        if (args[0].type != Value::Type::Array) interp.runtimeError(span, "array.find() expects an array");
        argCallback(interp, args, 1, "array.find", span);
        for (const Value& item : *args[0].array) {
            std::vector<Value> cbArgs;
            cbArgs.push_back(item);
            if (isTruthy(args[1].callable->call(interp, cbArgs, span))) return item;
        }
        return Value::makeNil();
    });
    add("some", 2, [](Interpreter& interp, std::vector<Value>& args, const Span& span) -> Value {
        if (args[0].type != Value::Type::Array) interp.runtimeError(span, "array.some() expects an array");
        argCallback(interp, args, 1, "array.some", span);
        for (const Value& item : *args[0].array) {
            std::vector<Value> cbArgs;
            cbArgs.push_back(item);
            if (isTruthy(args[1].callable->call(interp, cbArgs, span))) {
                return Value::makeBool(true);
            }
        }
        return Value::makeBool(false);
    });
    add("every", 2, [](Interpreter& interp, std::vector<Value>& args, const Span& span) -> Value {
        if (args[0].type != Value::Type::Array) interp.runtimeError(span, "array.every() expects an array");
        argCallback(interp, args, 1, "array.every", span);
        for (const Value& item : *args[0].array) {
            std::vector<Value> cbArgs;
            cbArgs.push_back(item);
            if (!isTruthy(args[1].callable->call(interp, cbArgs, span))) {
                return Value::makeBool(false);
            }
        }
        return Value::makeBool(true);
    });
    // Derived convenience helpers — unique/first/last/flatten/chunk/zip.
    add("unique", 1, [](Interpreter& interp, std::vector<Value>& args,
                        const Span& span) -> Value {
        if (args[0].type != Value::Type::Array) interp.runtimeError(span, "arr.unique() expects an array");
        std::shared_ptr<std::vector<Value> > out(new std::vector<Value>());
        for (std::size_t i = 0; i < args[0].array->size(); ++i) {
            const Value& item = (*args[0].array)[i];
            bool seen = false;
            for (std::size_t j = 0; j < out->size(); ++j) {
                if (valuesEqual((*out)[j], item)) { seen = true; break; }
            }
            if (!seen) out->push_back(item);
        }
        return Value::makeArray(out);
    });
    add("first", 1, [](Interpreter& interp, std::vector<Value>& args,
                       const Span& span) -> Value {
        if (args[0].type != Value::Type::Array) interp.runtimeError(span, "arr.first() expects an array");
        return args[0].array->empty() ? Value::makeNil() : (*args[0].array)[0];
    });
    add("last", 1, [](Interpreter& interp, std::vector<Value>& args,
                      const Span& span) -> Value {
        if (args[0].type != Value::Type::Array) interp.runtimeError(span, "arr.last() expects an array");
        return args[0].array->empty() ? Value::makeNil()
                                      : (*args[0].array)[args[0].array->size() - 1];
    });
    add("flatten", 1, [](Interpreter& interp, std::vector<Value>& args,
                         const Span& span) -> Value {
        if (args[0].type != Value::Type::Array) interp.runtimeError(span, "arr.flatten() expects an array");
        std::shared_ptr<std::vector<Value> > out(new std::vector<Value>());
        for (std::size_t i = 0; i < args[0].array->size(); ++i) {
            const Value& item = (*args[0].array)[i];
            if (item.type == Value::Type::Array) {
                for (std::size_t j = 0; j < item.array->size(); ++j)
                    out->push_back((*item.array)[j]);
            } else {
                out->push_back(item);
            }
        }
        return Value::makeArray(out);
    });
    add("chunk", 2, [](Interpreter& interp, std::vector<Value>& args,
                       const Span& span) -> Value {
        if (args[0].type != Value::Type::Array || args[1].type != Value::Type::Int)
            interp.runtimeError(span, "arr.chunk() expects an array and an integer");
        std::size_t size = args[1].integer < 1 ? 1 : static_cast<std::size_t>(args[1].integer);
        std::shared_ptr<std::vector<Value> > out(new std::vector<Value>());
        for (std::size_t i = 0; i < args[0].array->size(); i += size) {
            std::shared_ptr<std::vector<Value> > part(new std::vector<Value>());
            for (std::size_t j = i; j < args[0].array->size() && j < i + size; ++j)
                part->push_back((*args[0].array)[j]);
            out->push_back(Value::makeArray(part));
        }
        return Value::makeArray(out);
    });
    add("zip", 2, [](Interpreter& interp, std::vector<Value>& args,
                     const Span& span) -> Value {
        if (args[0].type != Value::Type::Array || args[1].type != Value::Type::Array)
            interp.runtimeError(span, "arr.zip() expects two arrays");
        std::size_t n = args[0].array->size() < args[1].array->size()
                            ? args[0].array->size() : args[1].array->size();
        std::shared_ptr<std::vector<Value> > out(new std::vector<Value>());
        for (std::size_t i = 0; i < n; ++i) {
            std::shared_ptr<std::vector<Value> > pair(new std::vector<Value>());
            pair->push_back((*args[0].array)[i]);
            pair->push_back((*args[1].array)[i]);
            out->push_back(Value::makeArray(pair));
        }
        return Value::makeArray(out);
    });

    globals_->define("array", Value::makeNamespace(ns));
}

void Interpreter::installTestNamespace() {
    std::shared_ptr<Namespace> ns = std::make_shared<Namespace>();
    ns->name = "test";
    auto add = [&](const std::string& name, int arity, NativeFn fn) {
        std::shared_ptr<NativeFunction> nf = std::make_shared<NativeFunction>();
        nf->fname = name;
        nf->fixedArity = arity;
        nf->fn = fn;
        ns->members[name] = Value::makeCallable(nf);
    };
    add("eq", 2, [](Interpreter& interp, std::vector<Value>& args, const Span& span) -> Value {
        if (valuesEqual(args[0], args[1])) return Value::makeBool(true);
        interp.runtimeError(span, "test.eq failed: expected '" + interp.stringify(args[1]) +
                                      "' but got '" + interp.stringify(args[0]) + "'");
        return Value::makeNil();
    });
    add("ok", 1, [](Interpreter& interp, std::vector<Value>& args, const Span& span) -> Value {
        if (isTruthy(args[0])) return Value::makeBool(true);
        interp.runtimeError(span, "test.ok failed: expected a truthy value");
        return Value::makeNil();
    });
    add("no", 1, [](Interpreter& interp, std::vector<Value>& args, const Span& span) -> Value {
        if (!isTruthy(args[0])) return Value::makeBool(true);
        interp.runtimeError(span, "test.no failed: expected a falsy value");
        return Value::makeNil();
    });
    add("fail", 1, [](Interpreter& interp, std::vector<Value>& args, const Span& span) -> Value {
        interp.runtimeError(span, "test.fail: " + interp.stringify(args[0]));
        return Value::makeNil();
    });

    globals_->define("test", Value::makeNamespace(ns));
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
    add("clamp", 3, [](Interpreter& interp, std::vector<Value>& args,
                       const Span& span) -> Value {
        for (std::size_t i = 0; i < 3; ++i) {
            if (!isNumber(args[i])) {
                interp.runtimeError(span, "math.clamp() expects a number");
                return Value::makeNil();
            }
        }
        double v = toDouble(args[0]);
        double lo = toDouble(args[1]);
        double hi = toDouble(args[2]);
        if (v < lo) v = lo;
        if (v > hi) v = hi;
        if (args[0].type == Value::Type::Int && args[1].type == Value::Type::Int &&
            args[2].type == Value::Type::Int) {
            return Value::makeInt(static_cast<long long>(v));
        }
        return Value::makeFloat(v);
    });
    add("randomInt", 2, [](Interpreter& interp, std::vector<Value>& args,
                           const Span& span) -> Value {
        if (args[0].type != Value::Type::Int || args[1].type != Value::Type::Int) {
            interp.runtimeError(span, "math.randomInt() expects two integers");
            return Value::makeNil();
        }
        long long lo = args[0].integer;
        long long hi = args[1].integer;
        if (hi < lo) { long long t = lo; lo = hi; hi = t; }
        static bool seeded = false;
        if (!seeded) {
            std::srand(static_cast<unsigned int>(std::time(NULL)));
            seeded = true;
        }
        long long range = hi - lo + 1;
        return Value::makeInt(lo + (std::rand() % static_cast<int>(range)));
    });
    add("lerp", 3, [](Interpreter& interp, std::vector<Value>& args,
                      const Span& span) -> Value {
        for (std::size_t i = 0; i < 3; ++i) {
            if (!isNumber(args[i])) {
                interp.runtimeError(span, "math.lerp() expects a number");
                return Value::makeNil();
            }
        }
        return Value::makeFloat(toDouble(args[0]) +
                                (toDouble(args[1]) - toDouble(args[0])) *
                                    toDouble(args[2]));
    });
    add("sum", 1, [](Interpreter& interp, std::vector<Value>& args,
                     const Span& span) -> Value {
        if (args[0].type != Value::Type::Array)
            interp.runtimeError(span, "math.sum() expects an array");
        std::vector<double> values;
        for (std::size_t i = 0; i < args[0].array->size(); ++i) {
            if (!isNumber((*args[0].array)[i]))
                interp.runtimeError(span, "math.sum() expects numbers");
            values.push_back(toDouble((*args[0].array)[i]));
        }
        return Value::makeFloat(valueutils::sum(values));
    });
    add("avg", 1, [](Interpreter& interp, std::vector<Value>& args,
                     const Span& span) -> Value {
        if (args[0].type != Value::Type::Array)
            interp.runtimeError(span, "math.avg() expects an array");
        std::vector<double> values;
        for (std::size_t i = 0; i < args[0].array->size(); ++i) {
            if (!isNumber((*args[0].array)[i]))
                interp.runtimeError(span, "math.avg() expects numbers");
            values.push_back(toDouble((*args[0].array)[i]));
        }
        return Value::makeFloat(valueutils::average(values));
    });
    add("median", 1, [](Interpreter& interp, std::vector<Value>& args,
                        const Span& span) -> Value {
        if (args[0].type != Value::Type::Array)
            interp.runtimeError(span, "math.median() expects an array");
        std::vector<double> values;
        for (std::size_t i = 0; i < args[0].array->size(); ++i) {
            if (!isNumber((*args[0].array)[i]))
                interp.runtimeError(span, "math.median() expects numbers");
            values.push_back(toDouble((*args[0].array)[i]));
        }
        return Value::makeFloat(valueutils::median(values));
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
    add("sleep", 1, [](Interpreter& interp, std::vector<Value>& args,
                       const Span& span) -> Value {
        if (args[0].type != Value::Type::Int)
            interp.runtimeError(span, "time.sleep() expects milliseconds");
        platform::sleepMs(args[0].integer < 0 ? 0 : args[0].integer);
        return Value::makeNil();
    });
    add("setTimeout", 2, [](Interpreter& interp, std::vector<Value>& args,
                            const Span& span) -> Value {
        if (args[0].type != Value::Type::String && args[0].type != Value::Type::Int &&
            args[0].type != Value::Type::Float && args[0].type != Value::Type::Bool &&
            args[0].type != Value::Type::Nil && args[0].type != Value::Type::Array &&
            args[0].type != Value::Type::Instance && args[0].type != Value::Type::Namespace &&
            args[0].type != Value::Type::Callable) {
            interp.runtimeError(span, "setTimeout(fn, ms) expects a function");
        }
        if (args[1].type != Value::Type::Int)
            interp.runtimeError(span, "setTimeout(fn, ms) expects milliseconds");
        return Value::makeInt(interp.addTimer(args[0], args[1].integer, 0, span));
    });
    add("setInterval", 2, [](Interpreter& interp, std::vector<Value>& args,
                             const Span& span) -> Value {
        if (args[1].type != Value::Type::Int)
            interp.runtimeError(span, "setInterval(fn, ms) expects milliseconds");
        return Value::makeInt(interp.addTimer(args[0], args[1].integer,
                                              static_cast<int>(args[1].integer), span));
    });
    add("clearTimeout", 1, [](Interpreter& interp, std::vector<Value>& args,
                              const Span&) -> Value {
        return Value::makeBool(args[0].type == Value::Type::Int &&
                               interp.cancelTimer(static_cast<int>(args[0].integer)));
    });
    add("clearInterval", 1, [](Interpreter& interp, std::vector<Value>& args,
                               const Span&) -> Value {
        return Value::makeBool(args[0].type == Value::Type::Int &&
                               interp.cancelTimer(static_cast<int>(args[0].integer)));
    });
    globals_->define("time", Value::makeNamespace(ns));

    defineNative("setTimeout", 2, [](Interpreter& interp,
                                     std::vector<Value>& args,
                                     const Span& span) -> Value {
        if (args[1].type != Value::Type::Int)
            interp.runtimeError(span, "setTimeout(fn, ms) expects milliseconds");
        return Value::makeInt(interp.addTimer(args[0], args[1].integer, 0, span));
    });
    defineNative("setInterval", 2, [](Interpreter& interp,
                                      std::vector<Value>& args,
                                      const Span& span) -> Value {
        if (args[1].type != Value::Type::Int)
            interp.runtimeError(span, "setInterval(fn, ms) expects milliseconds");
        return Value::makeInt(interp.addTimer(args[0], args[1].integer,
                                              static_cast<int>(args[1].integer), span));
    });
    defineNative("clearTimeout", 1, [](Interpreter& interp,
                                       std::vector<Value>& args,
                                       const Span&) -> Value {
        return Value::makeBool(args[0].type == Value::Type::Int &&
                               interp.cancelTimer(static_cast<int>(args[0].integer)));
    });
    defineNative("clearInterval", 1, [](Interpreter& interp,
                                        std::vector<Value>& args,
                                        const Span&) -> Value {
        return Value::makeBool(args[0].type == Value::Type::Int &&
                               interp.cancelTimer(static_cast<int>(args[0].integer)));
    });
}

// Shared by json.stringify() and res.json() so both produce identical JSON.
std::string jsonStringifyInterp(Interpreter& interp, const Value& value,
                                const Span& span, const char* fnName) {
    std::string out;
    std::function<void(const Value&, int)> emit = [&](const Value& v, int depth) {
        if (depth > 64) interp.runtimeError(span, std::string(fnName) + "() too deep");
        switch (v.type) {
        case Value::Type::Nil: out += "null"; return;
        case Value::Type::Bool: out += v.boolean ? "true" : "false"; return;
        case Value::Type::Int: out += std::to_string(v.integer); return;
        case Value::Type::Float: {
            if (!std::isfinite(v.number)) { out += "null"; return; }
            std::ostringstream os;
            os << v.number;
            out += os.str();
            return;
        }
        case Value::Type::String: {
            out += '"';
            const std::string& s = *v.text;
            for (std::size_t i = 0; i < s.size(); ++i) {
                unsigned char c = static_cast<unsigned char>(s[i]);
                switch (c) {
                case '"': out += "\\\""; break;
                case '\\': out += "\\\\"; break;
                case '\n': out += "\\n"; break;
                case '\r': out += "\\r"; break;
                case '\t': out += "\\t"; break;
                case '\b': out += "\\b"; break;
                case '\f': out += "\\f"; break;
                default:
                    if (c < 0x20) {
                        char buf[8];
                        std::snprintf(buf, sizeof(buf), "\\u%04x", c);
                        out += buf;
                    } else out += static_cast<char>(c);
                }
            }
            out += '"';
            return;
        }
        case Value::Type::Array: {
            out += '[';
            bool first = true;
            const std::vector<Value>& items = *v.array;
            for (std::size_t i = 0; i < items.size(); ++i) {
                if (!first) out += ',';
                first = false;
                emit(items[i], depth + 1);
            }
            out += ']';
            return;
        }
        case Value::Type::Instance: {
            out += '{';
            bool first = true;
            if (v.instance) {
                for (const auto& kv : v.instance->fields) {
                    if (!first) out += ',';
                    first = false;
                    out += '"';
                    out += kv.first;
                    out += "\":";
                    emit(kv.second, depth + 1);
                }
            }
            out += '}';
            return;
        }
        default: out += "null"; return;
        }
    };
    emit(value, 0);
    return out;
}

// Shared by json.parse() and req.json(): both engines must return the same
// value shape for the same body, so there is a single parser here.
Value parseJsonInterp(Interpreter& interp, const std::string& text,
                      const Span& span, const char* fnName) {
    auto fail = [&](const char* detail) -> Value {
        interp.runtimeError(span, std::string(fnName) + "() " + detail);
        return Value::makeNil(); // unreachable: runtimeError throws
    };
    std::size_t pos = 0;
    auto skipSpace = [&]() {
        while (pos < text.size() && (text[pos] == ' ' || text[pos] == '\t' ||
                                     text[pos] == '\n' || text[pos] == '\r')) ++pos;
    };
    std::function<Value(int)> parseValue;
    parseValue = [&](int depth) -> Value {
        if (depth > 64) return fail("too deep");
        skipSpace();
        if (pos >= text.size()) return fail("invalid JSON");
        char c = text[pos];
        if (c == 'n') {
            if (text.compare(pos, 4, "null") != 0) return fail("invalid JSON");
            pos += 4; return Value::makeNil();
        }
        if (c == 't') {
            if (text.compare(pos, 4, "true") != 0) return fail("invalid JSON");
            pos += 4; return Value::makeBool(true);
        }
        if (c == 'f') {
            if (text.compare(pos, 5, "false") != 0) return fail("invalid JSON");
            pos += 5; return Value::makeBool(false);
        }
        if (c == '"') {
            ++pos; std::string out;
            while (pos < text.size()) {
                char ch = text[pos];
                if (ch == '"') { ++pos; return Value::makeString(out); }
                if (ch == '\\') {
                    ++pos;
                    if (pos >= text.size()) return fail("invalid JSON");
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
                        if (pos + 4 > text.size()) return fail("invalid JSON");
                        unsigned long cp = 0;
                        for (int i = 0; i < 4; ++i) {
                            char h = text[pos + i];
                            int d = (h>='0'&&h<='9')?h-'0':(h>='a'&&h<='f')?h-'a'+10:(h>='A'&&h<='F')?h-'A'+10:-1;
                            if (d < 0) return fail("invalid JSON");
                            cp = cp * 16 + d;
                        }
                        pos += 4;
                        if (cp < 0x80) out += static_cast<char>(cp);
                        else if (cp < 0x800) {
                            out += static_cast<char>(0xc0 | (cp>>6));
                            out += static_cast<char>(0x80 | (cp&0x3f));
                        } else {
                            out += static_cast<char>(0xe0 | (cp>>12));
                            out += static_cast<char>(0x80 | ((cp>>6)&0x3f));
                            out += static_cast<char>(0x80 | (cp&0x3f));
                        }
                        break;
                    }
                    default: return fail("invalid JSON");
                    }
                    continue;
                }
                out += ch; ++pos;
            }
            return fail("invalid JSON");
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
                return fail("invalid JSON");
            }
        }
        if (c == '{') {
            ++pos; std::shared_ptr<std::vector<Value>> pairs = std::make_shared<std::vector<Value>>();
            skipSpace();
            if (pos < text.size() && text[pos] == '}') { ++pos; return Value::makeArray(pairs); }
            for (;;) {
                skipSpace();
                if (pos >= text.size() || text[pos] != '"') return fail("invalid JSON");
                ++pos; std::string key;
                while (pos < text.size() && text[pos] != '"') {
                    if (text[pos]=='\\') return fail("invalid JSON");
                    key += text[pos++];
                }
                if (pos >= text.size()) return fail("invalid JSON");
                ++pos;
                skipSpace();
                if (pos >= text.size() || text[pos] != ':') return fail("invalid JSON");
                ++pos;
                Value item = parseValue(depth + 1);
                std::shared_ptr<std::vector<Value>> pair = std::make_shared<std::vector<Value>>();
                pair->push_back(Value::makeString(key));
                pair->push_back(item);
                pairs->push_back(Value::makeArray(pair));
                skipSpace();
                if (pos < text.size() && text[pos] == ',') { ++pos; continue; }
                if (pos < text.size() && text[pos] == '}') { ++pos; return Value::makeArray(pairs); }
                return fail("invalid JSON");
            }
        }
        std::size_t start = pos;
        if (pos < text.size() && (text[pos]=='-'||text[pos]=='+')) ++pos;
        bool isFloat = false;
        while (pos < text.size() && (std::isdigit((unsigned char)text[pos])||
               text[pos]=='.'||text[pos]=='e'||text[pos]=='E'||text[pos]=='-'||text[pos]=='+')) {
            if (text[pos]=='.') isFloat = true;
            ++pos;
        }
        std::string numText = text.substr(start, pos - start);
        if (numText.empty()) return fail("invalid JSON");
        if (isFloat) return Value::makeFloat(std::strtod(numText.c_str(), NULL));
        return Value::makeInt(std::strtoll(numText.c_str(), NULL, 10));
    };
    Value value = parseValue(0);
    skipSpace();
    if (pos != text.size()) return fail("invalid JSON");
    return value;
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
        return Value::makeString(
            jsonStringifyInterp(interp, args[0], span, "json.stringify"));
    });
    add("parse", 1, [](Interpreter& interp, std::vector<Value>& args, const Span& span) -> Value {
        if (args[0].type != Value::Type::String) interp.runtimeError(span, "json.parse() expects a string");
        return parseJsonInterp(interp, *args[0].text, span, "json.parse");
    });
    add("keys", 1, [](Interpreter& interp, std::vector<Value>& args,
                      const Span& span) -> Value {
        if (args[0].type != Value::Type::Array)
            interp.runtimeError(span, "json.keys() expects an object");
        std::shared_ptr<std::vector<Value> > out(new std::vector<Value>());
        for (std::size_t i = 0; i < args[0].array->size(); ++i) {
            const Value& pair = (*args[0].array)[i];
            if (pair.type != Value::Type::Array || pair.array->empty() ||
                (*pair.array)[0].type != Value::Type::String)
                interp.runtimeError(span, "json.keys() expects an object");
            out->push_back((*pair.array)[0]);
        }
        return Value::makeArray(out);
    });
    add("values", 1, [](Interpreter& interp, std::vector<Value>& args,
                        const Span& span) -> Value {
        if (args[0].type != Value::Type::Array)
            interp.runtimeError(span, "json.values() expects an object");
        std::shared_ptr<std::vector<Value> > out(new std::vector<Value>());
        for (std::size_t i = 0; i < args[0].array->size(); ++i) {
            const Value& pair = (*args[0].array)[i];
            if (pair.type != Value::Type::Array || pair.array->size() < 2)
                interp.runtimeError(span, "json.values() expects an object");
            out->push_back((*pair.array)[1]);
        }
        return Value::makeArray(out);
    });
    add("merge", 2, [](Interpreter& interp, std::vector<Value>& args,
                       const Span& span) -> Value {
        if (args[0].type != Value::Type::Array || args[1].type != Value::Type::Array)
            interp.runtimeError(span, "json.merge() expects two objects");
        std::shared_ptr<std::vector<Value> > out(new std::vector<Value>());
        for (std::size_t a = 0; a < 2; ++a) {
            const Value& source = a == 0 ? args[0] : args[1];
            for (std::size_t i = 0; i < source.array->size(); ++i) {
                const Value& pair = (*source.array)[i];
                if (pair.type != Value::Type::Array || pair.array->size() < 2 ||
                    (*pair.array)[0].type != Value::Type::String)
                    interp.runtimeError(span, "json.merge() expects two objects");
                Value newPair;
                {
                    std::shared_ptr<std::vector<Value> > copy(new std::vector<Value>());
                    copy->push_back((*pair.array)[0]);
                    copy->push_back((*pair.array)[1]);
                    newPair = Value::makeArray(copy);
                }
                bool replaced = false;
                for (std::size_t j = 0; j < out->size(); ++j) {
                    if (valuesEqual((*(*out)[j].array)[0], (*newPair.array)[0])) {
                        (*out)[j] = newPair;
                        replaced = true;
                        break;
                    }
                }
                if (!replaced) out->push_back(newPair);
            }
        }
        return Value::makeArray(out);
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
    if (!conn->open(options, &errorOut)) {
        errorOut = maskDbSecret(errorOut, options.password);
        return 0;
    }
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
    options.odbcDriver = connection->odbcDriver;
    options.odbcDriverExplicit = !connection->odbcDriver.empty();
    options.connectTimeout = connection->connectTimeout;

    // Named connections are pooled: the physical connection outlives the
    // per-request engine that checked it out. Direct DSN opens (dbOpen) stay
    // fresh and are never pooled.
    DbPool::Settings poolSettings;
    poolSettings.enabled = config_.database.poolEnabled;
    poolSettings.maxIdle = config_.database.poolMaxIdle;
    poolSettings.idleTimeoutSeconds = config_.database.poolIdleTimeoutSeconds;
    poolSettings.healthCheck = config_.database.poolHealthCheck;
    DbPool::instance().configure(poolSettings);

    const std::string poolName =
        name.empty() ? config_.database.defaultName : name;
    const std::string key = dbPoolKey(poolName, options);
    std::shared_ptr<DbConn> conn = DbPool::instance().acquire(key);
    if (!conn) {
        std::unique_ptr<DbConn> fresh = createDbConn(options.driver, errorOut);
        if (!fresh) return 0;
        if (!fresh->open(options, &errorOut)) {
            errorOut = maskDbSecret(errorOut, options.password);
            return 0;
        }
        conn = std::shared_ptr<DbConn>(fresh.release());
        DbPool::instance().noteOpened();
    }
    dbConnections_.push_back(conn);
    dbConnPoolKeys_.push_back(key);
    // 1-based so handle 0 always means "invalid".
    return static_cast<long long>(dbConnections_.size());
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
    const std::size_t index = static_cast<std::size_t>(handle) - 1;
    if (index < dbConnPoolKeys_.size() && !dbConnPoolKeys_[index].empty()) {
        DbPool::instance().release(dbConnPoolKeys_[index],
                                   dbConnections_[index]);
        // The physical connection may still be open inside the pool, so this
        // handle must stop resolving even though the shared_ptr is still alive.
        dbConnections_[index].reset();
        dbConnPoolKeys_[index].clear();
    } else {
        conn->close();
    }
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
        std::vector<std::string> names = usableDbDrivers();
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

    // Shared by db.query / db.first / db.scalar so argument handling and error
    // text stay byte-identical (and identical to the VM engine).
    auto runDbQuery = [](Interpreter& interp, std::vector<Value>& args,
                         const Span& span, const char* fname, DbResult& result,
                         bool& typed) {
        if (args.size() < 2 || args.size() > 4) {
            interp.runtimeError(span, std::string(fname) +
                "(db, sql [, params [, options]]) has an invalid signature");
        }
        if (args[0].type != Value::Type::Int) {
            interp.runtimeError(span, std::string(fname) + "() expects an integer handle");
        }
        if (args[1].type != Value::Type::String) {
            interp.runtimeError(span, std::string(fname) + "() expects a string SQL");
        }
        DbConn* conn = interp.dbConn(args[0].integer);
        if (!conn) interp.runtimeError(span, std::string(fname) + "() invalid handle");
        std::vector<DbParam> params;
        if (args.size() >= 3) {
            if (args[2].type != Value::Type::Array) {
                interp.runtimeError(span,
                                    std::string(fname) + "() expects an array of parameters");
            }
            const std::vector<Value>& values = *args[2].array;
            params.reserve(values.size());
            for (std::size_t i = 0; i < values.size(); ++i) {
                params.push_back(dbParamOf(interp, values[i], span, fname));
            }
        }
        typed = false;
        if (args.size() == 4) {
            if (args[3].type == Value::Type::String) {
                typed = *args[3].text == "typed";
            } else if (args[3].type == Value::Type::Instance) {
                const std::unordered_map<std::string, Value>& fields =
                    args[3].instance->fields;
                std::unordered_map<std::string, Value>::const_iterator it =
                    fields.find("typed");
                if (it != fields.end() && it->second.type == Value::Type::Bool) {
                    typed = it->second.boolean;
                }
            } else {
                interp.runtimeError(span, std::string(fname) +
                    "() options must be a \"typed\" string or an object");
            }
        }
        std::string error;
        if (!conn->queryPrepared(*args[1].text, params, result, error, typed)) {
            interp.runtimeError(span, std::string(fname) + "() failed: " + error);
        }
    };
    auto dbCellValue = [](const DbRow& row, std::size_t c, bool typed) -> Value {
        if (!typed) return Value::makeString(row.values[c]);
        const DbValue& cell = row.typed[c];
        switch (cell.kind) {
        case DbValue::Null:  return Value::makeNil();
        case DbValue::Int:   return Value::makeInt(cell.i);
        case DbValue::Float: return Value::makeFloat(cell.d);
        case DbValue::Text:
        case DbValue::Blob:  return Value::makeString(cell.text);
        }
        return Value::makeNil();
    };
    auto dbRowValue = [&dbCellValue](const DbRow& row, bool typed) -> Value {
        std::shared_ptr<std::vector<Value>> out = std::make_shared<std::vector<Value>>();
        for (std::size_t c = 0; c < row.values.size(); ++c) {
            out->push_back(dbCellValue(row, c, typed));
        }
        return Value::makeArray(out);
    };

    add("query", -1, [&](Interpreter& interp, std::vector<Value>& args,
                        const Span& span) -> Value {
        DbResult result;
        bool typed = false;
        runDbQuery(interp, args, span, "db.query", result, typed);
        // Result shape: first row is the column header, the rest are data rows.
        std::shared_ptr<std::vector<Value>> out = std::make_shared<std::vector<Value>>();
        std::shared_ptr<std::vector<Value>> headerRow = std::make_shared<std::vector<Value>>();
        for (std::size_t i = 0; i < result.header.size(); ++i) {
            headerRow->push_back(Value::makeString(result.header[i]));
        }
        out->push_back(Value::makeArray(headerRow));
        for (std::size_t r = 0; r < result.rows.size(); ++r) {
            out->push_back(dbRowValue(result.rows[r], typed));
        }
        return Value::makeArray(out);
    });

    add("first", -1, [&](Interpreter& interp, std::vector<Value>& args,
                        const Span& span) -> Value {
        DbResult result;
        bool typed = false;
        runDbQuery(interp, args, span, "db.first", result, typed);
        if (result.rows.empty()) return Value::makeNil();
        return dbRowValue(result.rows[0], typed);
    });

    add("scalar", -1, [&](Interpreter& interp, std::vector<Value>& args,
                         const Span& span) -> Value {
        DbResult result;
        bool typed = false;
        runDbQuery(interp, args, span, "db.scalar", result, typed);
        if (result.rows.empty() || result.rows[0].values.empty()) {
            return Value::makeNil();
        }
        return dbCellValue(result.rows[0], 0, typed);
    });

    add("poolStats", 0, [](Interpreter&, std::vector<Value>&, const Span&) -> Value {
        DbPool::Stats s = DbPool::instance().stats();
        std::shared_ptr<std::vector<Value>> out = std::make_shared<std::vector<Value>>();
        out->push_back(Value::makeInt(static_cast<long long>(s.idle)));
        out->push_back(Value::makeInt(static_cast<long long>(s.opened)));
        out->push_back(Value::makeInt(static_cast<long long>(s.reused)));
        out->push_back(Value::makeInt(static_cast<long long>(s.reaped)));
        return Value::makeArray(out);
    });

    // Nested transactions: name is validated in the C++ layer (SQL-safe).
    auto addSavepoint = [&](const char* name) {
        add(name, 2, [name](Interpreter& interp, std::vector<Value>& args,
                            const Span& span) -> Value {
            const std::string fname = std::string("db.") + name;
            if (args[0].type != Value::Type::Int) {
                interp.runtimeError(span, fname + "() expects an integer handle");
            }
            if (args[1].type != Value::Type::String) {
                interp.runtimeError(span, fname + "() expects a string name");
            }
            DbConn* conn = interp.dbConn(args[0].integer);
            if (!conn) interp.runtimeError(span, fname + "() invalid handle");
            std::string error;
            bool ok = false;
            if (std::strcmp(name, "savepoint") == 0) {
                ok = conn->savepoint(*args[1].text, &error);
            } else if (std::strcmp(name, "release") == 0) {
                ok = conn->releaseSavepoint(*args[1].text, &error);
            } else {
                ok = conn->rollbackTo(*args[1].text, &error);
            }
            if (!ok) interp.runtimeError(span, fname + "() failed: " + error);
            return Value::makeNil();
        });
    };
    addSavepoint("savepoint");
    addSavepoint("release");
    addSavepoint("rollbackTo");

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

    // db.transaction(handle, fn) — BEGIN, call fn(), COMMIT. Any C++ error that
    // escapes the callback (runtime error, throw, return signal) rolls back.
    struct TxGuard {
        DbConn* conn;
        bool active;
        ~TxGuard() {
            if (!active || !conn) return;
            std::string ignored;
            conn->exec("ROLLBACK", &ignored);
        }
    };
    add("transaction", 2, [](Interpreter& interp, std::vector<Value>& args,
                             const Span& span) -> Value {
        if (args[0].type != Value::Type::Int)
            interp.runtimeError(span, "db.transaction() expects an integer handle");
        if (args[1].type != Value::Type::Callable)
            interp.runtimeError(span, "db.transaction() expects a function");
        DbConn* conn = interp.dbConn(args[0].integer);
        if (!conn) interp.runtimeError(span, "db.transaction() invalid handle");
        std::string error;
        if (!conn->exec("BEGIN", &error))
            interp.runtimeError(span, "db.transaction() BEGIN failed: " + error);
        TxGuard guard;
        guard.conn = conn;
        guard.active = true;
        std::vector<Value> noArgs;
        args[1].callable->call(interp, noArgs, span);
        if (!conn->exec("COMMIT", &error)) {
            interp.runtimeError(span, "db.transaction() COMMIT failed: " + error);
        }
        guard.active = false;
        return Value::makeNil();
    });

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
    instance->fields["body"] = Value::makeString(request_.body);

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
    } catch (BreakSignal&) {
        diagnostics_.report(Severity::Error, source_, stmt->span,
                            "break outside loop");
        return false;
    } catch (ContinueSignal&) {
        diagnostics_.report(Severity::Error, source_, stmt->span,
                            "continue outside loop");
        return false;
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

void Interpreter::runDeferredCalls(bool suppressErrors) {
    std::exception_ptr firstError;
    Span span(0, static_cast<int>(source_.size()));
    while (!defers_.empty()) {
        DeferredCall call = std::move(defers_.back());
        defers_.pop_back();
        try {
            callValue(call.callee, call.args, span);
        } catch (RuntimeError&) {
            if (!suppressErrors && !firstError)
                firstError = std::current_exception();
        }
    }
    if (firstError) std::rethrow_exception(firstError);
}

Value Interpreter::invokeUser(const UserFunction& fn, std::shared_ptr<Env> baseEnv,
                              std::vector<Value>& args, const Span& span) {
    if (args.size() > fn.params.size() ||
        args.size() < static_cast<std::size_t>(fn.minArgs)) {
        runtimeError(span, "function '" + fn.fname + "' " +
                               std::to_string(fn.params.size()) +
                               " expects " +
                               std::to_string(args.size()) + " argument(s), got ");
    }

    std::shared_ptr<Env> callEnv = std::make_shared<Env>();
    callEnv->parent = baseEnv;
    for (std::size_t i = 0; i < fn.params.size(); ++i) {
        callEnv->define(fn.params[i],
                        i < args.size() ? args[i] : Value::makeNil());
    }

    std::shared_ptr<Env> previous = env_;
    std::vector<DeferredCall> previousDefers;
    previousDefers.swap(defers_);
    env_ = callEnv;
    try {
        for (std::size_t i = 0; i < fn.defaults.size() && i < fn.params.size();
             ++i) {
            if (!fn.defaults[i]) continue;
            Value current;
            callEnv->get(fn.params[i], current);
            if (current.type == Value::Type::Nil)
                callEnv->define(fn.params[i], evaluate(fn.defaults[i]));
        }
        for (std::size_t i = 0; i < fn.body.size(); ++i) {
            execute(fn.body[i]);
        }
    } catch (ReturnSignal& signal) {
        std::exception_ptr deferError;
        try {
            runDeferredCalls(false);
        } catch (...) {
            deferError = std::current_exception();
        }
        defers_.swap(previousDefers);
        env_ = previous;
        if (deferError) std::rethrow_exception(deferError);
        return signal.value;
    } catch (...) {
        try {
            runDeferredCalls(true);
        } catch (...) {
            // An error from a deferred call must not replace the original one.
        }
        defers_.swap(previousDefers);
        env_ = previous;
        throw;
    }
    std::exception_ptr deferError;
    try {
        runDeferredCalls(false);
    } catch (...) {
        deferError = std::current_exception();
    }
    defers_.swap(previousDefers);
    env_ = previous;
    if (deferError) std::rethrow_exception(deferError);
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
            try {
                execute(s->body.get());
            } catch (BreakSignal&) {
                break;
            } catch (ContinueSignal&) {
                continue;
            }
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
                try {
                    execute(s->body.get());
                } catch (BreakSignal&) {
                    break;
                } catch (ContinueSignal&) {
                    // Skip to the increment, like the VM's continue jump.
                }
                if (s->increment) evaluate(s->increment.get());
            }
        } catch (...) {
            env_ = previous;
            throw;
        }
        env_ = previous;
        return;
    }
    if (const SwitchStmt* s = dynamic_cast<const SwitchStmt*>(stmt)) {
        Value cond = evaluate(s->condition.get());
        bool matched = false;
        for (std::size_t i = 0; i < s->cases.size() && !matched; ++i) {
            if (valuesEqual(cond, evaluate(s->cases[i].first.get()))) {
                matched = true;
                try {
                    execute(s->cases[i].second.get());
                } catch (BreakSignal&) {
                    // Leave the switch.
                }
            }
        }
        if (!matched && s->defaultCase) {
            try {
                execute(s->defaultCase.get());
            } catch (BreakSignal&) {
                // Leave the switch.
            }
        }
        return;
    }
    if (dynamic_cast<const BreakStmt*>(stmt)) {
        throw BreakSignal();
    }
    if (dynamic_cast<const ContinueStmt*>(stmt)) {
        throw ContinueSignal();
    }
    if (const DeferStmt* s = dynamic_cast<const DeferStmt*>(stmt)) {
        const CallExpr* call = dynamic_cast<const CallExpr*>(s->call.get());
        if (!call) return; // parser already reported the error
        DeferredCall deferred;
        deferred.callee = evaluate(call->callee.get());
        for (std::size_t i = 0; i < call->arguments.size(); ++i)
            deferred.args.push_back(evaluate(call->arguments[i].get()));
        defers_.push_back(std::move(deferred));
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
        // The VM runs the finally block only on the normal and caught paths:
        // OP_RETURN / OP_JUMP leave the frame before reaching that code. Keep
        // the tree engine on exactly the same paths so output stays identical.
        std::exception_ptr pending;
        try {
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
        } catch (...) {
            pending = std::current_exception();
        }
        if (s->finallyBlock && !pending) execute(s->finallyBlock.get());
        if (pending) std::rethrow_exception(pending);
        return;
    }
    if (const FunctionStmt* s = dynamic_cast<const FunctionStmt*>(stmt)) {
        std::shared_ptr<UserFunction> fn = std::make_shared<UserFunction>();
        fn->fname = s->name;
        fn->params = s->params;
        fn->minArgs = static_cast<int>(s->params.size());
        for (std::size_t i = 0; i < s->defaultValues.size(); ++i)
            fn->defaults.push_back(s->defaultValues[i].get());
        for (std::size_t i = 0; i < s->defaultValues.size() &&
                               i < s->params.size(); ++i) {
            if (s->defaultValues[i]) {
                fn->minArgs = static_cast<int>(i);
                break;
            }
        }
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
            runtimeError(e->span, "[E101] undefined variable '" + e->name + "'");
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
    if (const NullCoalesceExpr* e = dynamic_cast<const NullCoalesceExpr*>(expr)) {
        Value left = evaluate(e->left.get());
        // `??` is nil-only; false/0/"" are real values and must be preserved,
        // matching the VM's OP_JUMP_IF_NIL.
        return left.type == Value::Type::Nil ? evaluate(e->right.get()) : left;
    }
    if (const TernaryExpr* e = dynamic_cast<const TernaryExpr*>(expr)) {
        return isTruthy(evaluate(e->condition.get()))
                   ? evaluate(e->thenExpr.get())
                   : evaluate(e->elseExpr.get());
    }
    if (const TypeofExpr* e = dynamic_cast<const TypeofExpr*>(expr)) {
        const Value value = evaluate(e->operand.get());
        const char* name = "unknown";
        switch (value.type) {
        case Value::Type::Nil: name = "nil"; break;
        case Value::Type::Bool: name = "bool"; break;
        case Value::Type::Int: name = "int"; break;
        case Value::Type::Float: name = "float"; break;
        case Value::Type::String: name = "string"; break;
        case Value::Type::Array: name = "array"; break;
        case Value::Type::Callable: name = "function"; break;
        case Value::Type::Instance:
        case Value::Type::Namespace: name = "object"; break;
        }
        return Value::makeString(name);
    }
    if (const BinaryExpr* e = dynamic_cast<const BinaryExpr*>(expr)) {
        return evaluateBinary(*e);
    }
    if (const UnaryExpr* e = dynamic_cast<const UnaryExpr*>(expr)) {
        return evaluateUnary(*e);
    }
    if (const CallExpr* e = dynamic_cast<const CallExpr*>(expr)) {
        Value callee = evaluate(e->callee.get());
        // The VM evaluates every argument before OP_CALL_SPREAD validates
        // spreads or short-circuits an optional nil callee. Mirror that order
        // so side effects and diagnostics stay identical in both engines.
        std::vector<Value> evaluated;
        evaluated.reserve(e->arguments.size());
        for (std::size_t i = 0; i < e->arguments.size(); ++i)
            evaluated.push_back(evaluate(e->arguments[i].get()));
        if (e->optionalCall && callee.type == Value::Type::Nil) {
            return Value::makeNil();
        }
        std::vector<Value> args;
        for (std::size_t i = 0; i < evaluated.size(); ++i) {
            const bool spread = i < e->spreadArguments.size() &&
                                e->spreadArguments[i];
            if (!spread) {
                args.push_back(evaluated[i]);
                continue;
            }
            if (evaluated[i].type == Value::Type::Array) {
                for (std::size_t j = 0; j < evaluated[i].array->size(); ++j)
                    args.push_back((*evaluated[i].array)[j]);
            } else if (evaluated[i].type != Value::Type::Nil) {
                runtimeError(e->span, "spread '...' requires an array");
            }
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

    if (e.op == "==" || e.op == "!=" || e.op == "===" || e.op == "!==") {
        bool equal = valuesEqual(left, right);
        if (e.op == "===" || e.op == "!==") {
            equal = left.type == right.type && equal;
        }
        return Value::makeBool(e.op == "==" || e.op == "===" ? equal : !equal);
    }

    if (e.op == "**") {
        if (!isNumber(left) || !isNumber(right)) {
            runtimeError(e.span, "'**' requires numeric values");
        }
        if (left.type == Value::Type::Int &&
            right.type == Value::Type::Int) {
            long long exact = 0;
            if (opmath::integerPower(left.integer, right.integer, exact)) {
                return Value::makeInt(exact);
            }
        }
        return Value::makeFloat(std::pow(toDouble(left), toDouble(right)));
    }

    if (e.op == "in") {
        if (right.type == Value::Type::Array) {
            for (std::size_t i = 0; i < right.array->size(); ++i) {
                if (valuesEqual((*right.array)[i], left)) {
                    return Value::makeBool(true);
                }
            }
            return Value::makeBool(false);
        }
        if (right.type == Value::Type::String) {
            if (left.type != Value::Type::String) {
                runtimeError(e.span, "operator 'in' expects a string on the left");
            }
            return Value::makeBool(right.text->find(*left.text) !=
                                   std::string::npos);
        }
        runtimeError(e.span,
                     "operator 'in' expects an array or string on the right");
    }

    if (e.op == "~=") {
        if (right.type != Value::Type::String) {
            runtimeError(e.span,
                         "operator '~=' expects a string pattern on the right");
        }
        return Value::makeBool(
            validation::matchesRegex(stringify(left), *right.text));
    }

    if (e.op == ".." || e.op == "..<") {
        if (left.type != Value::Type::Int || right.type != Value::Type::Int) {
            runtimeError(e.span, "range '..' expects integer bounds");
        }
        const long long start = left.integer;
        const long long end = right.integer;
        const bool ascending = start <= end;
        // Unsigned subtraction avoids signed overflow for extreme bounds.
        const unsigned long long distance = ascending
            ? static_cast<unsigned long long>(end) -
                  static_cast<unsigned long long>(start)
            : static_cast<unsigned long long>(start) -
                  static_cast<unsigned long long>(end);
        if (distance >= 100000ULL) {
            runtimeError(e.span, "range is too large (maximum 100000 values)");
        }
        const std::size_t count = static_cast<std::size_t>(distance) +
            (e.op == ".." ? 1u : 0u);
        std::shared_ptr<std::vector<Value> > out =
            std::make_shared<std::vector<Value> >();
        for (std::size_t i = 0; i < count; ++i) {
            out->push_back(Value::makeInt(ascending
                ? start + static_cast<long long>(i)
                : start - static_cast<long long>(i)));
        }
        return Value::makeArray(out);
    }

    if (e.op == "&" || e.op == "|" || e.op == "^" || e.op == "<<" ||
        e.op == ">>") {
        if (left.type != Value::Type::Int || right.type != Value::Type::Int) {
            runtimeError(e.span,
                         std::string("operator '") + e.op +
                             "' requires integers");
        }
        long long value = 0;
        if (e.op == "&") value = left.integer & right.integer;
        else if (e.op == "|") value = left.integer | right.integer;
        else if (e.op == "^") value = left.integer ^ right.integer;
        else value = opmath::shiftBits(left.integer, right.integer,
                                       e.op == "<<");
        return Value::makeInt(value);
    }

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
    if (e.op == "~") {
        if (operand.type != Value::Type::Int) {
            runtimeError(e.span, "unary '~' requires an integer");
        }
        return Value::makeInt(~operand.integer);
    }
    runtimeError(e.span, "unknown unary operator '" + e.op + "'");
}

Value Interpreter::evaluateGet(const GetExpr& e) {
    Value object = evaluate(e.object.get());
    // `?.` mirrors the VM's OP_GET_PROP_OPT: a nil/non-instance receiver or a
    // missing member yields nil instead of raising. Both engines must agree.
    if (e.optional) {
        if (object.type != Value::Type::Instance) return Value::makeNil();
        std::unordered_map<std::string, Value>::iterator optIt =
            object.instance->fields.find(e.name);
        if (optIt != object.instance->fields.end()) return optIt->second;
        std::shared_ptr<UserFunction> optMethod =
            object.instance->klass->find(e.name);
        if (optMethod) {
            std::shared_ptr<BoundMethod> bound =
                std::make_shared<BoundMethod>();
            bound->instance = object.instance;
            bound->method = optMethod;
            return Value::makeCallable(bound);
        }
        return Value::makeNil();
    }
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
            runtimeError(span, "[E101] undefined variable '" + t->name + "'");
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


