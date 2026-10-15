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
#include <iostream>
#include <sstream>
#include <string>

#include "apex3/apex3.h"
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

void sendRaw(SOCKET socket, int status, const std::string& body) {
    std::ostringstream out;
    out << "HTTP/1.1 " << status << " " << statusText(status) << "\r\n"
        << identityHeaders()
        << "Content-Type: text/html; charset=utf-8\r\n"
        << "Content-Length: " << body.size() << "\r\n"
        << "Connection: close\r\n\r\n" << body;
    std::string data = out.str();
    sendAll(socket, data.data(), data.size());
}

void sendResponse(SOCKET socket, const ServerResponse& response) {
    // HTML bodies get the `window.Apex3` identification script so the
    // browser console can report the server name/version. The length must be
    // computed after injection, so the body is materialized first.
    std::string body = response.body;
    bool hasContentType = false;
    bool isHtml = false;
    for (std::size_t i = 0; i < response.headers.size(); ++i) {
        if (lowerAscii(response.headers[i].first) == "content-type") {
            hasContentType = true;
            if (response.headers[i].second.find("text/html") != std::string::npos) {
                isHtml = true;
            }
        }
    }
    if (!hasContentType) isHtml = true; // default response type is HTML
    if (isHtml && !body.empty()) body = withConsoleScript(body);

    std::ostringstream out;
    out << "HTTP/1.1 " << response.status << " "
        << statusText(response.status) << "\r\n";
    bool hasLength = false;
    bool hasIdentity = false;
    for (std::size_t i = 0; i < response.headers.size(); ++i) {
        std::string key = lowerAscii(response.headers[i].first);
        if (key == "content-length") {
            hasLength = true;
        }
        if (key == "server" || key == "x-powered-by") {
            hasIdentity = true;
        }
        out << response.headers[i].first << ": " << response.headers[i].second
            << "\r\n";
    }
    if (!hasIdentity) out << identityHeaders();
    if (!hasLength) out << "Content-Length: " << body.size() << "\r\n";
    out << "Connection: close\r\n\r\n";
    std::string head = out.str();
    if (!sendAll(socket, head.data(), head.size())) return;
    if (!response.head && !body.empty()) {
        sendAll(socket, body.data(), body.size());
    }
}

} // namespace

std::string identityHeaders() {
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
    return true;
}

void HttpServer::handleClient(unsigned long long clientHandle,
                              const std::string& root, const Config& config) {
    SOCKET client = static_cast<SOCKET>(clientHandle);

    std::string raw;
    std::string detail;
    int failure = readRequest(client, raw, detail);
    if (failure > 0) {
        sendRaw(client, failure,
                "<html><body><h1>" + std::to_string(failure) + " " +
                    statusText(failure) + "</h1><p>" + escapeHtml(detail) +
                    "</p></body></html>");
        return;
    }
    if (failure != 0) return;

    HttpRequest request;
    std::string parseError;
    if (!parseHttpRequest(raw, request, parseError)) {
        sendRaw(client, 400,
                "<html><body><h1>400 Bad Request</h1><p>" +
                    escapeHtml(parseError) + "</p></body></html>");
        return;
    }

    ServerResponse response = routeRequest(root, config, request);
    sendResponse(client, response);
    std::cout << request.method << " " << request.target << " -> "
              << response.status << std::endl;
}

} // namespace server
} // namespace apex3
