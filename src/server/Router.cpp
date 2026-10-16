#include "server/Router.h"

#include <sstream>
#include <utility>
#include <vector>

#include "common/Fs.h"
#include "common/Http.h"
#include "common/Sha256.h"
#include "common/Source.h"
#include "interp/ImportResolver.h"
#include "interp/Renderer.h"
#include "server/ErrorPage.h"
#include "server/Security.h"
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

ServerResponse routeRequest(const std::string& root, const Config& projectConfig,
                            const HttpRequest& request,
                            const std::string& clientAddress) {
    bool head = request.method == "HEAD";
    bool detail = showErrorDetail(projectConfig, clientAddress);

    if (request.method != "GET" && request.method != "HEAD" &&
        request.method != "POST") {
        ServerResponse response = htmlPage(
            basePage(405, "Method Not Allowed",
                     "This route supports GET/HEAD/POST only."),
            head);
        response.headers.push_back(std::make_pair("Allow", "GET, HEAD, POST"));
        applyResponseHeaders(response, projectConfig);
        return response;
    }

    // Reject path traversal: no ".." segments and the resolved file must stay
    // under the served root.
    std::string path = request.path;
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

    std::ostringstream rendered;
    Renderer renderer(source, diagnostics, rendered,
                      makeImportResolver(config, filePath), &requestData,
                      config.vm.enabled ? Engine::Bytecode : Engine::Tree,
                      &config);
    renderer.render(segments);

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
