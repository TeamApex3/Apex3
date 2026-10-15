#include "server/Router.h"

#include <sstream>
#include <utility>
#include <vector>

#include "common/Fs.h"
#include "common/Http.h"
#include "common/Source.h"
#include "interp/ImportResolver.h"
#include "interp/Renderer.h"
#include "server/ErrorPage.h"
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
    if (ext == ".js") return "application/javascript; charset=utf-8";
    if (ext == ".json") return "application/json; charset=utf-8";
    if (ext == ".xml") return "application/xml; charset=utf-8";
    if (ext == ".txt") return "text/plain; charset=utf-8";
    if (ext == ".png") return "image/png";
    if (ext == ".jpg" || ext == ".jpeg") return "image/jpeg";
    if (ext == ".gif") return "image/gif";
    if (ext == ".svg") return "image/svg+xml";
    if (ext == ".ico") return "image/x-icon";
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

// Walks from the requested file's directory up to the root and merges the
// nearest config.xml over the project config (`.htaccess` style). Only
// `<errors>` and `<packages>` overrides from the sub-config are honoured.
Config nearestConfig(const std::string& root, const Config& projectConfig,
                     const std::string& startDir) {
    Config config = projectConfig;
    std::string rootAbs = fs::toForwardSlashes(fs::absolute(root));
    std::string dir = startDir;

    for (;;) {
        std::string candidate = fs::join(dir, "config.xml");
        if (fs::isFile(candidate)) {
            Config sub;
            sub = projectConfig; // base values first
            std::string error;
            if (sub.loadFile(candidate, error)) {
                config = sub;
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

} // namespace

ServerResponse routeRequest(const std::string& root, const Config& projectConfig,
                            const HttpRequest& request) {
    bool head = request.method == "HEAD";

    if (request.method != "GET" && request.method != "HEAD" &&
        request.method != "POST") {
        ServerResponse response = htmlPage(
            basePage(405, "Method Not Allowed",
                     "This route supports GET/HEAD/POST only."),
            head);
        response.headers.push_back(std::make_pair("Allow", "GET, HEAD, POST"));
        return response;
    }

    // Reject path traversal: no ".." segments and the resolved file must stay
    // under the served root.
    std::string path = request.path;
    if (path.find("\\") != std::string::npos) {
        return htmlPage(basePage(403, "Forbidden", "Invalid path."), head);
    }
    if (path.find("..") != std::string::npos) {
        return htmlPage(
            basePage(403, "Forbidden", "Path traversal is blocked."), head);
    }
    if (path.empty() || path[0] != '/') path = "/" + path;

    std::string rel = path.substr(1); // drop leading '/'
    for (std::size_t i = 0; i < rel.size(); ++i) {
        if (rel[i] == '\\') rel[i] = '/';
    }

    std::string rootAbs = fs::toForwardSlashes(fs::absolute(root));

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
    if (fileAbs != rootAbs && fileAbs.find(rootAbs + "/") != 0) {
        return htmlPage(
            basePage(403, "Forbidden", "Path traversal is blocked."), head);
    }

    if (!fs::isFile(filePath)) {
        return htmlPage(basePage(404, "Not Found", "Not found: " + path), head);
    }

    if (!hasServerExtension(projectConfig, filePath)) {
        ServerResponse response;
        response.status = 200;
        response.head = head;
        response.headers.push_back(
            std::make_pair("Content-Type", contentTypeFor(filePath)));
        std::string bytes;
        if (!fs::readFileBytes(filePath, bytes)) {
            return htmlPage(
                basePage(404, "Not Found", "File could not be read."), head);
        }
        response.body = bytes;
        return response;
    }

    // --- render (hot reload: nothing is cached between requests) ---
    Config config = nearestConfig(root, projectConfig, fs::parent(filePath));

    std::string text;
    if (!fs::readFileBytes(filePath, text)) {
        return htmlPage(
            basePage(404, "Not Found", "File could not be read."), head);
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
                      config.vm.enabled ? Engine::Bytecode : Engine::Tree);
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
        if (!items.empty()) {
            in.message = items[0].message;
            in.file = items[0].path;
            in.line = items[0].position.line;
            in.column = items[0].position.column;
            in.lineText = items[0].lineText;
        }
        in.engine = config.vm.enabled ? "bytecode VM" : "tree";
        in.request = request.method + " " + request.path;
        in.errorCount = diagnostics.errorCount();
        in.autoRefresh = config.errors.mode == "report" && config.errors.overlay;
        return htmlPage(in, head);
    }
    response.body = rendered.str();
    return response;
}

} // namespace server
} // namespace apex3
