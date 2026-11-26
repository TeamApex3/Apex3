#include "server/Router.h"

#include <memory>
#include <sstream>
#include <utility>
#include <vector>

#include "common/Fs.h"
#include "common/Http.h"
#include "common/Sha256.h"
#include "common/Source.h"
#include "interp/ImportResolver.h"
#include "interp/Renderer.h"
#include "interp/Session.h"
#include "lexer/Lexer.h"
#include "parser/Parser.h"
#include "server/ErrorPage.h"
#include "server/ScriptRoutes.h"
#include "server/Security.h"
#include "vm/Vm.h"
#include "template/TemplateScanner.h"

namespace apex3 {
namespace server {

namespace {

std::string contentTypeFor(const std::string& path) {
    std::string ext = fs::extension(path);
    for (std::size_t i = 0; i < ext.size(); ++i) {
        if (ext[i] >= 'A' && ext[i] <= 'Z') ext[i] = static_cast<char>(ext[i] + 32);
    }
    if (ext == ".apex3" || ext == ".apx3" || ext == ".html" || ext == ".htm") {
        return "text/html; charset=utf-8";
    }
    if (ext == ".css") return "text/css; charset=utf-8";
    if (ext == ".js" || ext == ".mjs") return "application/javascript; charset=utf-8";
    if (ext == ".json" || ext == ".map") return "application/json; charset=utf-8";
    if (ext == ".xml" || ext == ".xsl") return "application/xml; charset=utf-8";
    if (ext == ".txt" || ext == ".md") return "text/plain; charset=utf-8";
    if (ext == ".pdf") return "application/pdf";
    if (ext == ".wasm") return "application/wasm";
    if (ext == ".png") return "image/png";
    if (ext == ".jpg" || ext == ".jpeg") return "image/jpeg";
    if (ext == ".gif") return "image/gif";
    if (ext == ".webp") return "image/webp";
    if (ext == ".svg") return "image/svg+xml";
    if (ext == ".ico") return "image/x-icon";
    if (ext == ".woff") return "font/woff";
    if (ext == ".woff2") return "font/woff2";
    if (ext == ".mp4") return "video/mp4";
    return "application/octet-stream";
}

ServerResponse htmlPage(const ErrorPageInput& in, bool head) {
    ServerResponse response;
    response.status = in.status;
    response.head = head;
    response.headers.push_back(
        std::make_pair("Content-Type", "text/html; charset=utf-8"));
    response.body = renderErrorPage(in);
    return response;
}

ErrorPageInput basePage(int status, const std::string& kind,
                        const std::string& message) {
    ErrorPageInput in;
    in.status = status;
    in.kind = kind;
    in.message = message;
    return in;
}

// `errors detail`:
//   always => every client sees file/line/source
//   local  => only loopback (or an unknown/offline client) does
//   never  => nobody does
bool showErrorDetail(const Config& config, const std::string& clientAddress) {
    if (config.errors.detail == "always") return true;
    if (config.errors.detail == "never") return false;
    return fs::isLoopbackAddress(clientAddress);
}

// Walks from the requested file's directory up to the root and merges the
// nearest config.xml over the project config (`.htaccess` style). Only a
// whitelist of keys may be inherited: errors / vm / extensions and the
// security header settings. Anything that can change the listening socket,
// read credentials or weaken the server (`<server>`, `<database>`,
// `<session>`, `<log>`, `<packages>`, deny patterns) stays root-only, so a
// config.xml dropped into the web root is inert.
Config nearestConfig(const std::string& root, const Config& projectConfig,
                     const std::string& startDir) {
    Config config = projectConfig;
    std::string rootAbs = fs::toForwardSlashes(fs::absolute(root));
    std::string dir = startDir;

    for (;;) {
        std::string candidate = fs::join(dir, "config.xml");
        if (fs::isFile(candidate)) {
            Config sub = projectConfig; // base values first
            std::string error;
            if (sub.loadFile(candidate, error)) {
                // --- whitelisted inheritance -------------------------------
                config.errors = sub.errors;
                config.vm = sub.vm;
                config.extensions = sub.extensions;
                config.security.nosniff = sub.security.nosniff;
                config.security.frameOptions = sub.security.frameOptions;
                config.security.referrerPolicy = sub.security.referrerPolicy;
                config.security.contentSecurityPolicy =
                    sub.security.contentSecurityPolicy;
                config.security.hsts = sub.security.hsts;
                // rate limiting stays global (root config only)
            }
            break;
        }
        std::string dirAbs = fs::toForwardSlashes(fs::absolute(dir));
        if (dirAbs == rootAbs) break;
        std::string parent = fs::parent(dir);
        if (parent.empty() || parent == dir) break;
        dir = parent;
    }
    return config;
}

bool hasServerExtension(const Config& config, const std::string& path) {
    return config.isApex3File(path);
}

std::string lowerCopy(const std::string& value) {
    std::string out = value;
    for (std::size_t i = 0; i < out.size(); ++i) {
        if (out[i] >= 'A' && out[i] <= 'Z') out[i] = static_cast<char>(out[i] + 32);
    }
    return out;
}

bool hasHeader(const ServerResponse& response, const std::string& name) {
    std::string wanted = lowerCopy(name);
    for (std::size_t i = 0; i < response.headers.size(); ++i) {
        if (lowerCopy(response.headers[i].first) == wanted) return true;
    }
    return false;
}

void setHeader(ServerResponse& response, const std::string& name,
               const std::string& value) {
    std::string wanted = lowerCopy(name);
    for (std::size_t i = 0; i < response.headers.size(); ++i) {
        if (lowerCopy(response.headers[i].first) == wanted) {
            response.headers[i].second = value;
            return;
        }
    }
    response.headers.push_back(std::make_pair(name, value));
}

// Content-hash ETag + conditional GET. Only applied to cache-safe responses:
// successful pages without a Set-Cookie (a personalized page must never be
// replayed from the browser cache) and static files.
void applyEtagAndCaching(ServerResponse& response, const HttpRequest& request) {
    if (response.status != 200) return;
    if (hasHeader(response, "Set-Cookie")) {
        setHeader(response, "Cache-Control", "private, no-store");
        return;
    }
    if (request.method != "GET" && request.method != "HEAD") return;

    std::string digest = sha256Hex(response.body);
    if (digest.empty()) return; // hashing failed: no ETag
    std::string etag = "\"" + digest.substr(0, 32) + "\"";
    setHeader(response, "ETag", etag);

    std::string ifNoneMatch = request.header("If-None-Match");
    if (!ifNoneMatch.empty() &&
        (ifNoneMatch == etag || ifNoneMatch == "*")) {
        response.status = 304;
        response.body.clear();
        response.head = true;
    }
}

} // namespace

namespace {
std::vector<std::string> splitPathSegments(const std::string& value) {
    std::vector<std::string> out;
    std::string cur;
    for (std::size_t i = 0; i < value.size(); ++i) {
        if (value[i] == '/') {
            if (!cur.empty()) { out.push_back(cur); cur.clear(); }
        } else {
            cur += value[i];
        }
    }
    if (!cur.empty()) out.push_back(cur);
    return out;
}
bool matchRoutePattern(const std::string& pattern, const std::string& path,
                       std::vector<std::pair<std::string, std::string> >& params) {
    std::vector<std::string> pSegs = splitPathSegments(pattern);
    std::vector<std::string> uSegs = splitPathSegments(path);
    if (pSegs.size() != uSegs.size()) return false;
    params.clear();
    for (std::size_t i = 0; i < pSegs.size(); ++i) {
        if (pSegs[i].size() >= 3 && pSegs[i][0] == '<' &&
            pSegs[i][pSegs[i].size() - 1] == '>') {
            params.push_back(std::make_pair(
                pSegs[i].substr(1, pSegs[i].size() - 2),
                urlDecode(uSegs[i])));
        } else if (pSegs[i] != uSegs[i]) {
            return false;
        }
    }
    return true;
}
} // namespace

namespace {

RequestData makeScriptRequestData(
    const HttpRequest& request,
    const std::vector<std::pair<std::string, std::string> >& params,
    ScriptRouteRegistry* registry) {
    RequestData data;
    data.method = request.method;
    data.path = request.path;
    data.query = request.query;
    data.body = request.body;
    data.headers = request.headers;
    data.form = request.form;
    data.params = params;
    data.routeRegistry = registry;
    for (std::size_t i = 0; i < request.files.size(); ++i) {
        RequestData::FilePart f;
        f.name = request.files[i].name;
        f.filename = request.files[i].filename;
        f.contentType = request.files[i].contentType;
        f.data = request.files[i].data;
        data.files.push_back(f);
    }
    return data;
}

void flushSessionCookie(
    Interpreter& interpreter,
    std::vector<std::pair<std::string, std::string> >& headers) {
    if (!interpreter.mutableRequestData().sessionDirty) return;
    const SessionSettings& settings = interpreter.sessionSettings();
    std::string payload = session::serializeSession(interpreter.requestData().session);
    std::string value = session::signSessionPayload(payload, interpreter.sessionSecret());
    headers.push_back(std::make_pair(
        "Set-Cookie", session::buildSetCookie(session::cookieName(settings), value,
                                              settings.maxAge, settings)));
}

void flushSessionCookie(
    Vm& vm, std::vector<std::pair<std::string, std::string> >& headers) {
    if (!vm.mutableRequestData().sessionDirty) return;
    const SessionSettings& settings = vm.sessionSettings();
    std::string payload = session::serializeSession(vm.requestData().session);
    std::string value = session::signSessionPayload(payload, vm.sessionSecret());
    headers.push_back(std::make_pair(
        "Set-Cookie", session::buildSetCookie(session::cookieName(settings), value,
                                              settings.maxAge, settings)));
}

} // namespace

namespace {

// Emits a string literal understood by the Apex3 lexer (see Lexer::string).
std::string scriptStringLiteral(const std::string& text) {
    std::string out = "\"";
    for (std::size_t i = 0; i < text.size(); ++i) {
        char c = text[i];
        switch (c) {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        // A raw `${` would start string interpolation in the synthetic source;
        // `\$` is decoded back to a plain '$' by the lexer's default escape.
        case '$': out += "\\$"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        case '\0': out += "\\0"; break;
        default: out += c; break;
        }
    }
    out += '"';
    return out;
}

} // namespace

std::string dispatchScriptWebSocketMessage(const std::string& root,
                                           const Config& projectConfig,
                                           long long handle,
                                           const std::string& text) {
    const std::string scriptPath = fs::join(root, "ws.apex3");
    std::string scriptText;
    if (!fs::isFile(scriptPath) || !fs::readFileBytes(scriptPath, scriptText))
        return std::string();

    Config cfg = nearestConfig(root, projectConfig, root);
    std::string call = "\nws.emit(\"message\", " + std::to_string(handle) +
                       ", " + scriptStringLiteral(text) + ");\n";
    Source source(scriptPath, scriptText + call);
    Diagnostics diagnostics;
    std::ostringstream sink;
    Lexer lexer(source, Span(0, static_cast<int>(source.size())), diagnostics);
    Parser parser(source, diagnostics, lexer.tokenize());
    std::vector<StmtPtr> program = parser.parseProgram();
    if (diagnostics.hasErrors())
        return diagnostics.items().empty()
                   ? std::string("ws.apex3 could not be parsed.")
                   : diagnostics.items()[0].message;

    RequestData requestData;
    requestData.method = "WS";
    requestData.path = "/__apex3_ws";
    if (cfg.vm.enabled) {
        Vm vm(source, diagnostics, sink, makeImportResolver(cfg, scriptPath),
              &requestData, &cfg);
        for (std::size_t i = 0; i < program.size(); ++i)
            vm.executeStatement(program[i].get());
        if (!diagnostics.hasErrors()) vm.runDueTimers();
    } else {
        Interpreter interp(source, diagnostics, sink,
                           makeImportResolver(cfg, scriptPath), &requestData,
                           &cfg);
        for (std::size_t i = 0; i < program.size(); ++i)
            interp.executeStatement(program[i].get());
        if (!diagnostics.hasErrors()) interp.runDueTimers();
    }
    if (diagnostics.hasErrors())
        return diagnostics.items().empty()
                   ? std::string("ws.apex3 could not be evaluated.")
                   : diagnostics.items()[0].message;
    return sink.str();
}

ServerResponse routeRequest(const std::string& root, const Config& projectConfig,
                            const HttpRequest& request,
                            const std::string& clientAddress) {
    bool head = request.method == "HEAD";
    bool detail = showErrorDetail(projectConfig, clientAddress);
    std::string path = request.path;
    std::vector<std::pair<std::string, std::string> > routeParams;

    // --- script-defined routes (routes.apex3) ------------------------------
    // The file is re-read per request (hot reload) and evaluated with the same
    // engine the served tree would use. The engine stays alive until the
    // handler has run, so tree callbacks keep their ASTs and VM callbacks keep
    // their hidden global values. Nothing is shared across worker threads.
    Config routeConfig = nearestConfig(root, projectConfig, root);
    const std::string routesPath = fs::join(root, "routes.apex3");
    std::string routesText;
    bool haveRoutes = fs::isFile(routesPath) &&
                      fs::readFileBytes(routesPath, routesText);
    ScriptRouteRegistry registry;
    Source routeSource;
    Diagnostics routeDiag;
    std::ostringstream routeSink;
    std::vector<StmtPtr> routeProgram;
    std::unique_ptr<Interpreter> routeInterpreter;
    std::unique_ptr<Vm> routeVm;
    if (haveRoutes) {
        routeSource = Source(routesPath, routesText);
        Lexer routeLexer(routeSource,
                         Span(0, static_cast<int>(routeSource.size())), routeDiag);
        Parser routeParser(routeSource, routeDiag, routeLexer.tokenize());
        routeProgram = routeParser.parseProgram();
        RequestData routeRequestData =
            makeScriptRequestData(request, routeParams, &registry);
        if (routeConfig.vm.enabled) {
            routeVm.reset(new Vm(routeSource, routeDiag, routeSink,
                                 makeImportResolver(routeConfig, routesPath),
                                 &routeRequestData, &routeConfig));
            for (std::size_t i = 0; i < routeProgram.size(); ++i)
                routeVm->executeStatement(routeProgram[i].get());
        } else {
            routeInterpreter.reset(new Interpreter(
                routeSource, routeDiag, routeSink,
                makeImportResolver(routeConfig, routesPath),
                &routeRequestData, &routeConfig));
            for (std::size_t i = 0; i < routeProgram.size(); ++i)
                routeInterpreter->executeStatement(routeProgram[i].get());
        }
        if (routeDiag.hasErrors()) {
            ServerResponse failure = htmlPage(
                basePage(500, "Route Error",
                         detail && !routeDiag.items().empty()
                             ? routeDiag.items()[0].message
                             : "routes.apex3 could not be evaluated."),
                head);
            applyResponseHeaders(failure, routeConfig);
            return failure;
        }
        routeDiag.clear();
        routeSink.str("");
        routeSink.clear();
    }

    const ScriptRoute* matchedRoute = NULL;
    std::vector<std::pair<std::string, std::string> > scriptParams;
    if (haveRoutes) {
        const std::string method =
            request.method == "HEAD" ? std::string("GET") : request.method;
        for (std::size_t i = 0; i < registry.routes.size(); ++i) {
            const ScriptRoute& candidate = registry.routes[i];
            if (candidate.method != "*" && candidate.method != method) continue;
            std::vector<std::pair<std::string, std::string> > captured;
            if (matchRoutePattern(candidate.pattern, request.path, captured)) {
                matchedRoute = &candidate;
                scriptParams = captured;
                break;
            }
        }
    }

    auto dispatchScript = [&](bool fallback) -> ServerResponse {
        int status = 200;
        std::vector<std::pair<std::string, std::string> > headers;
        if (routeVm) {
            RequestData& data = routeVm->mutableRequestData();
            data.params = scriptParams;
            data.routeRegistry = NULL;
            const std::string& globalName = fallback
                ? registry.fallbackVmGlobal
                : matchedRoute->vmGlobal;
            const VmValue* callback = routeVm->findGlobal(globalName);
            if (callback) routeVm->callExternal(*callback, std::vector<VmValue>());
            routeVm->runDueTimers();
            flushSessionCookie(*routeVm, headers);
            status = routeVm->responseStatus();
            headers.insert(headers.end(), routeVm->responseHeaders().begin(),
                           routeVm->responseHeaders().end());
        } else if (routeInterpreter) {
            RequestData& data = routeInterpreter->mutableRequestData();
            data.params = scriptParams;
            data.routeRegistry = NULL;
            std::shared_ptr<Callable> callback = fallback
                ? registry.fallbackTree : matchedRoute->treeCallback;
            if (callback) {
                std::vector<Value> noArgs;
                Span span(0, static_cast<int>(routeSource.size()));
                callback->call(*routeInterpreter, noArgs, span);
            }
            routeInterpreter->runDueTimers();
            flushSessionCookie(*routeInterpreter, headers);
            status = routeInterpreter->responseStatus();
            headers.insert(headers.end(),
                           routeInterpreter->responseHeaders().begin(),
                           routeInterpreter->responseHeaders().end());
        }
        ServerResponse response;
        response.head = head;
        response.status = routeDiag.hasErrors() ? 500 : status;
        bool hasContentType = false;
        for (std::size_t i = 0; i < headers.size(); ++i) {
            if (headers[i].first == "Content-Type") hasContentType = true;
            response.headers.push_back(headers[i]);
        }
        if (!hasContentType)
            response.headers.push_back(
                std::make_pair("Content-Type", "text/html; charset=utf-8"));
        if (routeDiag.hasErrors()) {
            return htmlPage(basePage(500, "Route Error",
                                     detail && !routeDiag.items().empty()
                                         ? routeDiag.items()[0].message
                                         : "The route could not be executed."),
                            head);
        }
        response.body = routeSink.str();
        applyResponseHeaders(response, routeConfig);
        applyEtagAndCaching(response, request);
        return response;
    };

    if (matchedRoute) return dispatchScript(false);

    // CORS preflight: never render a template for OPTIONS. The response still
    // passes through applyResponseHeaders(), so the configured origin (and all
    // security headers) are present on the 204 as well.
    if (request.method == "OPTIONS") {
        ServerResponse response;
        response.status = 204;
        response.head = head;
        response.headers.push_back(std::make_pair(
            "Allow", "GET, HEAD, POST, PUT, DELETE, PATCH, OPTIONS"));
        if (!projectConfig.security.corsOrigin.empty()) {
            response.headers.push_back(std::make_pair(
                "Access-Control-Allow-Methods",
                "GET, HEAD, POST, PUT, DELETE, PATCH, OPTIONS"));
            const std::string requested =
                sanitizeHeaderValue(request.header("Access-Control-Request-Headers"));
            if (!requested.empty()) {
                response.headers.push_back(
                    std::make_pair("Access-Control-Allow-Headers", requested));
            }
            response.headers.push_back(
                std::make_pair("Access-Control-Max-Age", "600"));
        }
        applyResponseHeaders(response, projectConfig);
        return response;
    }

    // Template files accept the same methods as script routes; the method is
    // available to the page through request.method.
    if (request.method != "GET" && request.method != "HEAD" &&
        request.method != "POST" && request.method != "PUT" &&
        request.method != "DELETE" && request.method != "PATCH") {
        ServerResponse response = htmlPage(
            basePage(405, "Method Not Allowed",
                     "This route supports GET/HEAD/POST/PUT/DELETE/PATCH only."),
            head);
        response.headers.push_back(std::make_pair(
            "Allow", "GET, HEAD, POST, PUT, DELETE, PATCH, OPTIONS"));
        applyResponseHeaders(response, projectConfig);
        return response;
    }

    // Routing (Faz 23): configured <route> entries take precedence over
    // direct file resolution. The matched params are carried into RequestData.
    for (std::size_t i = 0; i < projectConfig.routes.size(); ++i) {
        const RouteSettings& route = projectConfig.routes[i];
        if (route.method != "*" && route.method != request.method) continue;
        std::vector<std::pair<std::string, std::string> > candidate;
        if (matchRoutePattern(route.path, path, candidate)) {
            routeParams = candidate;
            path = "/" + route.target;
            break;
        }
    }

    // Reject path traversal: no ".." segments and the resolved file must stay
    // under the served root.
    if (path.find("\\") != std::string::npos) {
        ServerResponse response =
            htmlPage(basePage(403, "Forbidden", "Invalid path."), head);
        applyResponseHeaders(response, projectConfig);
        return response;
    }
    if (path.find("..") != std::string::npos) {
        ServerResponse response = htmlPage(
            basePage(403, "Forbidden", "Path traversal is blocked."), head);
        applyResponseHeaders(response, projectConfig);
        return response;
    }
    if (path.empty() || path[0] != '/') path = "/" + path;

    std::string rel = path.substr(1); // drop leading '/'
    for (std::size_t i = 0; i < rel.size(); ++i) {
        if (rel[i] == '\\') rel[i] = '/';
    }

    // Never served: config.xml (credentials!), dotfiles, backups, databases,
    // logs, keys, the package store... Answer 404 so the file's existence is
    // not confirmed.
    if (isDeniedPath(projectConfig, rel)) {
        ServerResponse response =
            htmlPage(basePage(404, "Not Found", "Not found: " + path), head);
        applyResponseHeaders(response, projectConfig);
        return response;
    }

    std::string rootAbs = fs::toForwardSlashes(fs::absolute(root));
    std::string rootCanonical = fs::toForwardSlashes(fs::canonical(root));

    std::string filePath = rel.empty() ? root : fs::join(root, rel);

    // Directories (or "/") resolve to index.apex3.
    bool trailingSlash = !path.empty() && path[path.size() - 1] == '/';
    if (rel.empty() || trailingSlash || fs::isDirectory(filePath)) {
        filePath = fs::join(filePath, "index.apex3");
    } else if (!fs::isFile(filePath) && fs::extension(filePath).empty()) {
        // Extension-less URLs try `<path>.apex3` first.
        if (fs::isFile(filePath + ".apex3")) filePath += ".apex3";
    }

    std::string fileAbs = fs::toForwardSlashes(fs::absolute(filePath));
    std::string fileCanonical = fs::toForwardSlashes(fs::canonical(filePath));
    // Both the logical and the on-disk (junction/symlink resolved) location
    // must stay inside the root.
    bool insideRoot =
        fileAbs == rootAbs || fileAbs.find(rootAbs + "/") == 0;
    bool insideCanonical =
        fileCanonical == rootCanonical ||
        fileCanonical.find(rootCanonical + "/") == 0;
    if (!insideRoot || !insideCanonical) {
        ServerResponse response = htmlPage(
            basePage(403, "Forbidden", "Path traversal is blocked."), head);
        applyResponseHeaders(response, projectConfig);
        return response;
    }

    if (!fs::isFile(filePath)) {
        if (haveRoutes && registry.hasFallback) {
            scriptParams.clear();
            return dispatchScript(true);
        }
        ServerResponse response =
            htmlPage(basePage(404, "Not Found", "Not found: " + path), head);
        applyResponseHeaders(response, projectConfig);
        return response;
    }

    if (!hasServerExtension(projectConfig, filePath)) {
        ServerResponse response;
        response.status = 200;
        response.head = head;
        response.headers.push_back(
            std::make_pair("Content-Type", contentTypeFor(filePath)));
        std::string bytes;
        if (!fs::readFileBytes(filePath, bytes)) {
            ServerResponse failure =
                htmlPage(basePage(404, "Not Found", "File could not be read."), head);
            applyResponseHeaders(failure, projectConfig);
            return failure;
        }
        response.body = bytes;
        applyResponseHeaders(response, projectConfig);
        applyEtagAndCaching(response, request);
        return response;
    }

    // --- render (hot reload: nothing is cached between requests) ---
    Config config = nearestConfig(root, projectConfig, fs::parent(filePath));

    std::string text;
    if (!fs::readFileBytes(filePath, text)) {
        ServerResponse response =
            htmlPage(basePage(404, "Not Found", "File could not be read."), head);
        applyResponseHeaders(response, projectConfig);
        return response;
    }

    Source source(filePath, text);
    Diagnostics diagnostics;
    TemplateScanner scanner(source, diagnostics);
    std::vector<TemplateSegment> segments = scanner.scan();

    RequestData requestData;
    requestData.method = request.method;
    requestData.path = request.path;
    requestData.query = request.query;
    requestData.body = request.body;
    requestData.headers = request.headers;
    requestData.form = request.form;
    requestData.params = routeParams;
    for (std::size_t i = 0; i < request.files.size(); ++i) {
        RequestData::FilePart f;
        f.name = request.files[i].name;
        f.filename = request.files[i].filename;
        f.contentType = request.files[i].contentType;
        f.data = request.files[i].data;
        requestData.files.push_back(f);
    }

    std::ostringstream rendered;
    Renderer renderer(source, diagnostics, rendered,
                      makeImportResolver(config, filePath), &requestData,
                      config.vm.enabled ? Engine::Bytecode : Engine::Tree,
                      &config);
    renderer.render(segments);
    renderer.runTimers();

    ServerResponse response;
    response.head = head;
    response.status = diagnostics.hasErrors() ? 500 : renderer.responseStatus();

    const std::vector<std::pair<std::string, std::string> >& scriptHeaders =
        renderer.responseHeaders();
    bool hasContentType = false;
    for (std::size_t i = 0; i < scriptHeaders.size(); ++i) {
        if (scriptHeaders[i].first == "Content-Type") hasContentType = true;
        response.headers.push_back(scriptHeaders[i]);
    }
    if (!hasContentType) {
        response.headers.push_back(
            std::make_pair("Content-Type", "text/html; charset=utf-8"));
    }

    if (diagnostics.hasErrors()) {
        ErrorPageInput in;
        in.status = 500;
        in.kind = "Runtime Error";
        const std::vector<ReportedDiagnostic>& items = diagnostics.items();
        if (detail && !items.empty()) {
            in.message = items[0].message;
            in.file = items[0].path;
            in.line = items[0].position.line;
            in.column = items[0].position.column;
            in.lineText = items[0].lineText;
        } else {
            in.kind = "Internal Server Error";
            in.message =
                "The server could not process this request. The details were "
                "logged for the operator.";
        }
        in.engine = config.vm.enabled ? "bytecode VM" : "tree";
        in.request = request.method + " " + request.path;
        in.errorCount = diagnostics.errorCount();
        in.autoRefresh =
            detail && config.errors.mode == "report" && config.errors.overlay;
        ServerResponse failure = htmlPage(in, head);
        applyResponseHeaders(failure, projectConfig);
        return failure;
    }
    response.body = rendered.str();
    applyResponseHeaders(response, projectConfig);
    applyEtagAndCaching(response, request);
    return response;
}

} // namespace server
} // namespace apex3
