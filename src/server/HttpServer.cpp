#include "server/HttpServer.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <iostream>
#include <sstream>
#include <string>

#include "apex3/apex3.h"
#include "miniz.h"
#include "server/Router.h"

namespace apex3 {
namespace server {

namespace {

// Value for the Server / X-Powered-By response headers (visible in the
// browser devtools Network tab).
std::string identityValue() {
    return std::string("Apex3 ") + APEX3_VERSION_STRING;
}

// The script injected into served HTML so the browser devtools console can
// identify the server: typing `Apex3` shows the version, `Apex3.server` the
// server identity.
std::string consoleScript() {
    std::ostringstream s;
    s << "<script>window.Apex3=Object.freeze({"
      << "name:\"Apex3\","
      << "version:\"" << APEX3_VERSION_STRING << "\","
      << "server:Object.freeze({name:\"Apex3 Server\","
         "version:\""
      << APEX3_VERSION_STRING << "\"})"
      << "});</script>";
    return s.str();
}

bool ensureWsa(std::string& error) {
    static bool done = false;
    if (done) return true;
    WSADATA data;
    if (WSAStartup(MAKEWORD(2, 2), &data) != 0) {
        error = "WSAStartup failed";
        return false;
    }
    done = true;
    return true;
}

std::string lowerAscii(const std::string& value) {
    std::string out = value;
    for (std::size_t i = 0; i < out.size(); ++i) {
        if (out[i] >= 'A' && out[i] <= 'Z') out[i] = static_cast<char>(out[i] + 32);
    }
    return out;
}

std::string escapeHtml(const std::string& value) {
    std::string out;
    for (std::size_t i = 0; i < value.size(); ++i) {
        char c = value[i];
        if (c == '&') out += "&amp;";
        else if (c == '<') out += "&lt;";
        else if (c == '>') out += "&gt;";
        else out += c;
    }
    return out;
}

// Reads one full request (headers + Content-Length body). Returns 0 on
// success, a positive HTTP status to answer before closing (400/413), or -1
// when the client vanished (close silently).
int readRequest(SOCKET client, std::string& raw, std::string& detail) {
    const std::size_t kMaxHeader = 64 * 1024;
    const std::size_t kMaxBody = 8 * 1024 * 1024;
    char buffer[4096];

    for (;;) {
        std::size_t headerEnd = raw.find("\r\n\r\n");
        if (headerEnd != std::string::npos) {
            std::string head = lowerAscii(raw.substr(0, headerEnd));
            std::size_t contentLength = 0;
            std::size_t cl = head.find("\r\ncontent-length:");
            if (cl != std::string::npos) {
                std::size_t valueStart = head.find(':', cl) + 1;
                std::size_t valueEnd = head.find("\r\n", valueStart);
                std::string value = head.substr(
                    valueStart, valueEnd == std::string::npos
                                    ? std::string::npos
                                    : valueEnd - valueStart);
                contentLength = std::strtoul(value.c_str(), NULL, 10);
            }
            if (contentLength > kMaxBody) {
                detail = "request body too large";
                return 413;
            }
            std::size_t total = headerEnd + 4 + contentLength;
            while (raw.size() < total) {
                int n = recv(client, buffer, static_cast<int>(sizeof(buffer)), 0);
                if (n > 0) {
                    raw.append(buffer, static_cast<std::size_t>(n));
                    continue;
                }
                detail = n == 0 ? "client closed the connection"
                                : "connection lost while reading the body";
                return -1;
            }
            if (raw.size() > total) raw.resize(total);
            return 0;
        }
        if (raw.size() > kMaxHeader) {
            detail = "request headers too large";
            return 413;
        }
        int n = recv(client, buffer, static_cast<int>(sizeof(buffer)), 0);
        if (n > 0) {
            raw.append(buffer, static_cast<std::size_t>(n));
            continue;
        }
        detail = n == 0 ? "client closed the connection"
                        : "connection lost while reading the request";
        return -1;
    }
}

bool sendAll(SOCKET socket, const char* data, std::size_t length) {
    std::size_t sent = 0;
    while (sent < length) {
        int n = send(socket, data + sent, static_cast<int>(length - sent), 0);
        if (n <= 0) return false;
        sent += static_cast<std::size_t>(n);
    }
    return true;
}

// Peer address of the connection (IPv4 dotted quad, or "unknown").
std::string peerAddress(SOCKET socket) {
    sockaddr_in address;
    std::memset(&address, 0, sizeof(address));
    int length = sizeof(address);
    if (getpeername(socket, reinterpret_cast<sockaddr*>(&address), &length) != 0) {
        return std::string();
    }
    char buffer[INET_ADDRSTRLEN];
    if (inet_ntop(AF_INET, &address.sin_addr, buffer, sizeof(buffer)) == NULL) {
        return std::string();
    }
    return std::string(buffer);
}

long long monotonicSeconds() {
    return static_cast<long long>(GetTickCount64() / 1000ULL);
}

void sendResponse(SOCKET socket, const ServerResponse& response,
                  const HttpRequest& request, const Config& config) {
    ServerResponse prepared = finalizeResponse(response, request, config);

    std::ostringstream out;
    out << "HTTP/1.1 " << prepared.status << " "
        << statusText(prepared.status) << "\r\n";
    bool hasLength = false;
    for (std::size_t i = 0; i < prepared.headers.size(); ++i) {
        std::string key = lowerAscii(prepared.headers[i].first);
        if (key == "content-length") hasLength = true;
        out << sanitizeHeaderValue(prepared.headers[i].first) << ": "
            << sanitizeHeaderValue(prepared.headers[i].second) << "\r\n";
    }
    if (!hasLength) out << "Content-Length: " << prepared.body.size() << "\r\n";
    out << "Connection: close\r\n\r\n";
    std::string head = out.str();
    if (!sendAll(socket, head.data(), head.size())) return;
    if (!prepared.head && !prepared.body.empty()) {
        sendAll(socket, prepared.body.data(), prepared.body.size());
    }
}

// Small pre-routing error page (malformed request, throttled client, ...).
void sendRaw(SOCKET socket, int status, const std::string& detail,
             const HttpRequest& request, const Config& config) {
    ServerResponse response;
    response.status = status;
    response.headers.push_back(
        std::make_pair("Content-Type", "text/html; charset=utf-8"));
    response.body = "<html><body><h1>" + std::to_string(status) + " " +
                    statusText(status) + "</h1><p>" + escapeHtml(detail) +
                    "</p></body></html>";
    sendResponse(socket, response, request, config);
}

} // namespace

std::string identityHeaders(bool enabled) {
    if (!enabled) return std::string();
    std::string value = identityValue();
    return "Server: " + value + "\r\nX-Powered-By: " + value + "\r\n";
}

std::string withConsoleScript(const std::string& body) {
    std::string script = consoleScript();
    std::string lower;
    lower.reserve(body.size());
    for (std::size_t i = 0; i < body.size(); ++i) {
        char c = body[i];
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + 32);
        lower.push_back(c);
    }
    std::size_t pos = lower.find("</body>");
    if (pos != std::string::npos) {
        return body.substr(0, pos) + script + body.substr(pos);
    }
    return body + script;
}

bool gzipEncode(const std::string& body, std::string& out) {
    if (body.empty()) return false;

    // Raw deflate stream wrapped in the gzip container (RFC 1952) so that
    // `Content-Encoding: gzip` is honoured exactly.
    mz_stream stream;
    std::memset(&stream, 0, sizeof(stream));
    if (mz_deflateInit2(&stream, MZ_DEFAULT_COMPRESSION, MZ_DEFLATED, -15, 8,
                        MZ_DEFAULT_STRATEGY) != MZ_OK) {
        return false;
    }

    std::string compressed;
    compressed.resize(body.size() + body.size() / 2 + 1024);
    stream.next_in = reinterpret_cast<unsigned char*>(
        const_cast<char*>(body.data()));
    stream.avail_in = static_cast<unsigned int>(body.size());
    stream.next_out =
        reinterpret_cast<unsigned char*>(&compressed[0]);
    stream.avail_out = static_cast<unsigned int>(compressed.size());

    int rc = mz_deflate(&stream, MZ_FINISH);
    if (rc != MZ_STREAM_END) {
        mz_deflateEnd(&stream);
        return false;
    }
    compressed.resize(static_cast<std::size_t>(stream.total_out));
    mz_deflateEnd(&stream);

    if (compressed.size() >= body.size()) return false; // not worth it

    std::string gzip;
    gzip.reserve(10 + compressed.size() + 8);
    gzip.push_back(static_cast<char>(0x1f)); // magic
    gzip.push_back(static_cast<char>(0x8b));
    gzip.push_back(static_cast<char>(8));    // deflate
    gzip.push_back(static_cast<char>(0));    // flags
    gzip += std::string(4, '\0');            // mtime
    gzip.push_back(static_cast<char>(0));    // XFL
    gzip.push_back(static_cast<char>(0xff)); // OS: unknown
    gzip += compressed;

    unsigned long crc = static_cast<unsigned long>(
        mz_crc32(0, reinterpret_cast<const unsigned char*>(body.data()),
                 body.size()));
    unsigned long isize = static_cast<unsigned long>(body.size() & 0xffffffffUL);
    for (int i = 0; i < 4; ++i) gzip.push_back(static_cast<char>((crc >> (i * 8)) & 0xff));
    for (int i = 0; i < 4; ++i) gzip.push_back(static_cast<char>((isize >> (i * 8)) & 0xff));

    out = gzip;
    return true;
}

bool isCompressible(const std::string& contentType) {
    std::string type = lowerAscii(contentType);
    if (type.find("text/") == 0) return true;
    if (type.find("json") != std::string::npos) return true;
    if (type.find("xml") != std::string::npos) return true;
    if (type.find("javascript") != std::string::npos) return true;
    if (type.find("svg") != std::string::npos) return true;
    return false;
}

namespace {

bool hasHeader(const ServerResponse& response, const std::string& name) {
    std::string wanted = lowerAscii(name);
    for (std::size_t i = 0; i < response.headers.size(); ++i) {
        if (lowerAscii(response.headers[i].first) == wanted) return true;
    }
    return false;
}

std::string headerValue(const ServerResponse& response, const std::string& name) {
    std::string wanted = lowerAscii(name);
    for (std::size_t i = 0; i < response.headers.size(); ++i) {
        if (lowerAscii(response.headers[i].first) == wanted) {
            return response.headers[i].second;
        }
    }
    return std::string();
}

void setHeader(ServerResponse& response, const std::string& name,
               const std::string& value) {
    std::string wanted = lowerAscii(name);
    for (std::size_t i = 0; i < response.headers.size(); ++i) {
        if (lowerAscii(response.headers[i].first) == wanted) {
            response.headers[i].second = value;
            return;
        }
    }
    response.headers.push_back(std::make_pair(name, value));
}

bool acceptsGzip(const std::string& acceptEncoding) {
    std::string value = lowerAscii(acceptEncoding);
    std::size_t pos = value.find("gzip");
    if (pos == std::string::npos) return false;
    // "gzip;q=0" means the client does not want it.
    std::size_t q = value.find("q=", pos);
    if (q != std::string::npos) {
        if (value.compare(q + 2, 1, "0") == 0 &&
            (q + 3 >= value.size() || value[q + 3] == ';' || value[q + 3] == ',')) {
            return false;
        }
    }
    return true;
}

} // namespace

ServerResponse finalizeResponse(const ServerResponse& response,
                                const HttpRequest& request,
                                const Config& config) {
    ServerResponse out = response;

    // 1. Identity: on by default (a curious visitor may look the runtime up),
    //    `<server identity="off"/>` makes the server anonymous.
    if (config.server.identity) {
        if (!hasHeader(out, "Server")) {
            out.headers.push_back(std::make_pair("Server", identityValue()));
        }
        if (!hasHeader(out, "X-Powered-By")) {
            out.headers.push_back(std::make_pair("X-Powered-By", identityValue()));
        }
    } else {
        for (std::size_t i = 0; i < out.headers.size();) {
            std::string key = lowerAscii(out.headers[i].first);
            if (key == "server" || key == "x-powered-by") {
                out.headers.erase(out.headers.begin() +
                                  static_cast<std::ptrdiff_t>(i));
                continue;
            }
            ++i;
        }
    }

    // 2. Hardening headers (nosniff, frame, referrer, csp, hsts).
    applyResponseHeaders(out, config);

    // 3. Header values are sanitized so a script-supplied value can never
    //    split the response.
    for (std::size_t i = 0; i < out.headers.size(); ++i) {
        out.headers[i].first = sanitizeHeaderValue(out.headers[i].first);
        out.headers[i].second = sanitizeHeaderValue(out.headers[i].second);
    }

    if (out.status == 304 || out.status == 204) {
        // A 304/204 must never carry a payload.
        out.body.clear();
        return out;
    }
    if (out.head || out.body.empty()) {
        // HEAD keeps the body around (Content-Length is derived from it);
        // the serializer skips writing it.
        return out;
    }

    // 4. Console identification script (HTML only, identity on).
    bool hasContentType = hasHeader(out, "Content-Type");
    std::string contentType = headerValue(out, "Content-Type");
    bool isHtml = !hasContentType || contentType.find("text/html") != std::string::npos;
    if (isHtml && config.server.identity) {
        out.body = withConsoleScript(out.body);
    }

    // 5. gzip when the client asked for it and the payload compresses.
    if (!hasHeader(out, "Content-Encoding") &&
        acceptsGzip(request.header("Accept-Encoding")) &&
        (isHtml || isCompressible(contentType))) {
        std::string compressed;
        if (gzipEncode(out.body, compressed)) {
            out.body = compressed;
            setHeader(out, "Content-Encoding", "gzip");
            setHeader(out, "Vary", "Accept-Encoding");
        }
    }

    return out;
}

HttpServer::HttpServer()
    : listenSocket_(0), listening_(false), boundPort_(0), running_(false) {}

HttpServer::~HttpServer() { stop(); }

bool HttpServer::start(const std::string& host, int port, std::string& error) {
    if (!ensureWsa(error)) return false;

    SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == INVALID_SOCKET) {
        error = "socket() failed (" + std::to_string(WSAGetLastError()) + ")";
        return false;
    }

    BOOL reuse = TRUE;
    setsockopt(s, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&reuse),
               sizeof(reuse));

    sockaddr_in addr;
    std::memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons(static_cast<u_short>(port));
    if (host.empty() || host == "0.0.0.0" || host == "*") {
        addr.sin_addr.s_addr = htonl(INADDR_ANY);
    } else {
        unsigned long ip = inet_addr(host.c_str());
        if (ip == INADDR_NONE) {
            struct hostent* entry = gethostbyname(host.c_str());
            if (entry == NULL || entry->h_addr_list[0] == NULL) {
                closesocket(s);
                error = "cannot resolve host '" + host + "'";
                return false;
            }
            std::memcpy(&addr.sin_addr, entry->h_addr_list[0],
                        static_cast<std::size_t>(entry->h_length));
        } else {
            addr.sin_addr.s_addr = ip;
        }
    }

    int rc = bind(s, reinterpret_cast<const sockaddr*>(&addr), sizeof(addr));
    if (rc == SOCKET_ERROR) {
        closesocket(s);
        error = "bind() failed (" + std::to_string(WSAGetLastError()) + ")";
        return false;
    }
    if (listen(s, 16) == SOCKET_ERROR) {
        closesocket(s);
        error = "listen() failed (" + std::to_string(WSAGetLastError()) + ")";
        return false;
    }

    sockaddr_in bound;
    int boundLength = sizeof(bound);
    if (getsockname(s, reinterpret_cast<sockaddr*>(&bound), &boundLength) == 0) {
        boundPort_ = ntohs(bound.sin_port);
    } else {
        boundPort_ = port;
    }

    listenSocket_ = static_cast<unsigned long long>(s);
    listening_ = true;
    running_ = true;
    return true;
}

void HttpServer::stop() {
    running_ = false;
    if (listening_) {
        closesocket(static_cast<SOCKET>(listenSocket_));
        listening_ = false;
        listenSocket_ = 0;
        boundPort_ = 0;
    }
}

bool HttpServer::serve(const std::string& root, const Config& config,
                       std::string& error) {
    if (!listening_) {
        error = "server is not listening";
        return false;
    }
    SOCKET listenSocket = static_cast<SOCKET>(listenSocket_);
    running_ = true;

    if (config.log.enabled && !config.log.file.empty()) {
        logStream_.open(config.log.file.c_str(),
                        std::ios::out | std::ios::app);
        if (!logStream_) {
            std::cerr << "apex3: warning: cannot open access log "
                      << config.log.file << "\n";
        }
    }

    while (running_) {
        fd_set readSet;
        FD_ZERO(&readSet);
        FD_SET(listenSocket, &readSet);
        timeval timeout;
        timeout.tv_sec = 0;
        timeout.tv_usec = 250000; // wake up every 250ms so stop() is noticed

        int sel = select(0, &readSet, NULL, NULL, &timeout);
        if (sel == SOCKET_ERROR) {
            if (!running_) break;
            error = "select() failed (" + std::to_string(WSAGetLastError()) + ")";
            return false;
        }
        if (sel == 0) continue;

        SOCKET client = accept(listenSocket, NULL, NULL);
        if (client == INVALID_SOCKET) {
            if (!running_) break;
            continue;
        }

        DWORD receiveTimeout = 10000; // a stalled client cannot hang the server
        setsockopt(client, SOL_SOCKET, SO_RCVTIMEO,
                   reinterpret_cast<const char*>(&receiveTimeout),
                   sizeof(receiveTimeout));

        handleClient(static_cast<unsigned long long>(client), root, config);
        closesocket(client);
    }

    if (logStream_.is_open()) logStream_.close();
    return true;
}

void HttpServer::writeAccessLog(const std::string& client,
                                const HttpRequest& request, int status,
                                std::size_t bytes, long long millis,
                                const Config& config) {
    bool combined = config.log.format == "combined";
    std::time_t now = std::time(NULL);
    std::tm brokenDown;
    localtime_s(&brokenDown, &now);
    char timestamp[64];
    std::strftime(timestamp, sizeof(timestamp), "%d/%b/%Y:%H:%M:%S %z",
                  &brokenDown);

    std::ostringstream line;
    line << (client.empty() ? "-" : client) << " - - [" << timestamp << "] \""
         << request.method << " " << request.target << " " << request.version
         << "\" " << status << " " << bytes;
    if (combined) {
        line << " \"" << request.header("Referer") << "\" \""
             << request.header("User-Agent") << "\"";
    }
    line << " " << millis << "ms\n";

    if (logStream_.is_open()) {
        logStream_ << line.str();
        logStream_.flush();
    } else {
        std::cout << line.str() << std::flush;
    }
}

void HttpServer::handleClient(unsigned long long clientHandle,
                              const std::string& root, const Config& config) {
    SOCKET client = static_cast<SOCKET>(clientHandle);
    std::string clientAddress = peerAddress(client);
    std::string started = std::to_string(GetTickCount64());

    std::string raw;
    std::string detail;
    int failure = readRequest(client, raw, detail);
    if (failure > 0) {
        HttpRequest empty;
        sendRaw(client, failure, detail, empty, config);
        return;
    }
    if (failure != 0) return;

    HttpRequest request;
    std::string parseError;
    if (!parseHttpRequest(raw, request, parseError)) {
        sendRaw(client, 400, parseError, request, config);
        return;
    }

    // DNS-rebinding protection: the Host header must be expected.
    if (!isAllowedHost(config, request.header("Host"))) {
        sendRaw(client, 403, "Unknown Host header.", request, config);
        writeAccessLog(clientAddress, request, 403, 0, 0, config);
        return;
    }

    // Per-client rate limiting (<security rate="..." window="..." ban="..."/>).
    int retryAfter = 0;
    if (!rateLimiter_.allow(clientAddress, monotonicSeconds(), config,
                            retryAfter)) {
        ServerResponse throttled;
        throttled.status = 429;
        throttled.headers.push_back(
            std::make_pair("Content-Type", "text/html; charset=utf-8"));
        throttled.headers.push_back(std::make_pair(
            "Retry-After", std::to_string(retryAfter > 0 ? retryAfter : 1)));
        throttled.body = "<html><body><h1>429 Too Many Requests</h1>"
                         "<p>Too many requests. Try again later.</p></body></html>";
        sendResponse(client, throttled, request, config);
        writeAccessLog(clientAddress, request, 429, 0, 0, config);
        rateLimiter_.prune(monotonicSeconds(), config);
        return;
    }

    ServerResponse response = routeRequest(root, config, request, clientAddress);
    sendResponse(client, response, request, config);

    long long millis =
        static_cast<long long>(GetTickCount64()) -
        std::strtoull(started.c_str(), NULL, 10);
    writeAccessLog(clientAddress, request, response.status, response.body.size(),
                   millis, config);
}

} // namespace server
} // namespace apex3
