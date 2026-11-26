#include "server/HttpServer.h"

#include "common/ApiMoreUtils.h"
#include "common/Fs.h"
#include "common/Platform.h"
#include "common/Sha1.h"
#include "net/NetSocket.h"
#ifdef APEX3_WITH_TLS
#include <openssl/ssl.h>
#include <openssl/err.h>
#endif

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <iostream>
#include <map>
#include <mutex>
#include <sstream>
#include <string>
#include <vector>

#include "apex3/apex3.h"
#include "miniz.h"
#include "server/Router.h"
#include "server/WebSocket.h"

namespace apex3 {
namespace server {

#ifdef APEX3_WITH_TLS
thread_local SSL* tlsCurrent = NULL;
#endif

namespace {

// --- WebSocket (RFC 6455) helpers -------------------------------------------
static const char* wsMagic = "258EAFA5-E914-47DA-95CA-C5AB0DC85B11";

std::string base64Encode(const unsigned char* data, std::size_t len) {
    static const char* t = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    std::size_t i = 0;
    while (i + 2 < len) {
        unsigned int v = (data[i] << 16) | (data[i + 1] << 8) | data[i + 2];
        out += t[(v >> 18) & 63];
        out += t[(v >> 12) & 63];
        out += t[(v >> 6) & 63];
        out += t[v & 63];
        i += 3;
    }
    if (i + 1 == len) {
        unsigned int v = data[i] << 16;
        out += t[(v >> 18) & 63];
        out += t[(v >> 12) & 63];
        out += "==";
    } else if (i + 2 == len) {
        unsigned int v = (data[i] << 16) | (data[i + 1] << 8);
        out += t[(v >> 18) & 63];
        out += t[(v >> 12) & 63];
        out += t[(v >> 6) & 63];
        out += "=";
    }
    return out;
}

std::string wsAcceptKey(const std::string& clientKey) {
    // RFC 6455 §4.2.2: BASE64(SHA1(key + GUID)). Implemented locally so the
    // handshake is correct in TLS-disabled builds too.
    unsigned char hash[20];
    hash::sha1(clientKey + wsMagic, hash);
    return base64Encode(hash, 20);
}

bool wsSendAll(net::Handle sock, void* ssl, const char* data, std::size_t len) {
#ifdef APEX3_WITH_TLS
    if (ssl) {
        std::size_t total = 0;
        while (total < len) {
            int n = SSL_write(static_cast<SSL*>(ssl), data + total,
                              static_cast<int>(len - total));
            if (n <= 0) return false;
            total += static_cast<std::size_t>(n);
        }
        return true;
    }
#endif
    return net::sendAll(sock, data, len);
}

int wsReceive(net::Handle sock, void* ssl, char* buf, int cap) {
#ifdef APEX3_WITH_TLS
    if (ssl) return SSL_read(static_cast<SSL*>(ssl), buf, cap);
#endif
    return net::receive(sock, buf, cap);
}

bool wsSendText(net::Handle sock, void* ssl, const std::string& text) {
    std::string frame;
    frame += static_cast<char>(0x81);
    if (text.size() < 126) {
        frame += static_cast<char>(text.size());
    } else if (text.size() < 65536) {
        frame += static_cast<char>(126);
        frame += static_cast<char>((text.size() >> 8) & 0xFF);
        frame += static_cast<char>(text.size() & 0xFF);
    } else {
        frame += static_cast<char>(127);
        for (int i = 7; i >= 0; --i)
            frame += static_cast<char>((text.size() >> (i * 8)) & 0xFF);
    }
    frame += text;
    return wsSendAll(sock, ssl, frame.data(), frame.size());
}

void wsSendClose(net::Handle sock, void* ssl) {
    char frame[2] = { static_cast<char>(0x88), 0 };
    wsSendAll(sock, ssl, frame, 2);
}

struct WsClient {
    long long id;
    net::Handle sock;
    void* ssl;
};
static std::vector<WsClient> wsClients;
static std::map<std::string, std::vector<long long> > wsRooms;
static std::mutex wsMutex;
static long long wsNextId = 1;

void wsBroadcast(const std::string& text, net::Handle except) {
    std::lock_guard<std::mutex> lock(wsMutex);
    for (std::size_t i = 0; i < wsClients.size(); ++i) {
        if (wsClients[i].sock == except) continue;
        wsSendText(wsClients[i].sock, wsClients[i].ssl, text);
    }
}

void wsRemoveClient(net::Handle sock) {
    std::lock_guard<std::mutex> lock(wsMutex);
    for (std::size_t i = 0; i < wsClients.size();) {
        if (wsClients[i].sock == sock) {
            long long id = wsClients[i].id;
            wsClients.erase(wsClients.begin() + static_cast<std::ptrdiff_t>(i));
            for (std::map<std::string, std::vector<long long> >::iterator it =
                     wsRooms.begin(); it != wsRooms.end(); ++it) {
                std::vector<long long>& members = it->second;
                for (std::size_t j = 0; j < members.size();) {
                    if (members[j] == id)
                        members.erase(members.begin() + static_cast<std::ptrdiff_t>(j));
                    else
                        ++j;
                }
            }
        } else {
            ++i;
        }
    }
}

void collectSignature(const std::string& root, const std::string& path,
                      std::string& out, int depth) {
    if (depth > 8) return;
    std::vector<fs::DirEntry> entries = fs::listDirectory(path);
    for (std::size_t i = 0; i < entries.size(); ++i) {
        const fs::DirEntry& entry = entries[i];
        if (entry.name.empty() || entry.name[0] == '.') continue;
        std::string child = fs::join(path, entry.name);
        if (entry.isDirectory) {
            collectSignature(root, child, out, depth + 1);
            continue;
        }
        fs::Stat info = fs::stat(child);
        if (!info.exists) continue;
        out += child.substr(root.size());
        out += ':';
        out += std::to_string(info.modified);
        out += ':';
        out += std::to_string(info.size);
        out += '\n';
    }
}

std::string rootSignature(const std::string& root) {
    std::string out;
    collectSignature(root, root, out, 0);
    return out;
}

} // namespace

// Script-visible WebSocket hub. The registry itself stays in this translation
// unit; scripts only ever see the opaque 1-based handles allocated here.
namespace ws {

long long addClient(net::Handle socket, void* ssl) {
    std::lock_guard<std::mutex> lock(wsMutex);
    WsClient client;
    client.id = wsNextId++;
    client.sock = socket;
    client.ssl = ssl;
    wsClients.push_back(client);
    return client.id;
}

void removeClient(net::Handle socket) { wsRemoveClient(socket); }

bool send(long long handle, const std::string& text) {
    std::lock_guard<std::mutex> lock(wsMutex);
    for (std::size_t i = 0; i < wsClients.size(); ++i) {
        if (wsClients[i].id == handle)
            return wsSendText(wsClients[i].sock, wsClients[i].ssl, text);
    }
    return false;
}

int broadcast(const std::string& text) {
    std::lock_guard<std::mutex> lock(wsMutex);
    int delivered = 0;
    for (std::size_t i = 0; i < wsClients.size(); ++i) {
        if (wsSendText(wsClients[i].sock, wsClients[i].ssl, text)) ++delivered;
    }
    return delivered;
}

std::vector<long long> clients() {
    std::lock_guard<std::mutex> lock(wsMutex);
    std::vector<long long> out;
    out.reserve(wsClients.size());
    for (std::size_t i = 0; i < wsClients.size(); ++i) out.push_back(wsClients[i].id);
    return out;
}

bool joinRoom(long long handle, const std::string& room) {
    std::lock_guard<std::mutex> lock(wsMutex);
    for (std::size_t i = 0; i < wsClients.size(); ++i) {
        if (wsClients[i].id != handle) continue;
        std::vector<long long>& members = wsRooms[room];
        if (std::find(members.begin(), members.end(), handle) != members.end())
            return false;
        members.push_back(handle);
        return true;
    }
    return false;
}

bool leaveRoom(long long handle, const std::string& room) {
    std::lock_guard<std::mutex> lock(wsMutex);
    std::map<std::string, std::vector<long long> >::iterator it =
        wsRooms.find(room);
    if (it == wsRooms.end()) return false;
    std::vector<long long>& members = it->second;
    for (std::size_t i = 0; i < members.size(); ++i) {
        if (members[i] == handle) {
            members.erase(members.begin() + static_cast<std::ptrdiff_t>(i));
            return true;
        }
    }
    return false;
}

std::vector<long long> room(const std::string& name) {
    std::lock_guard<std::mutex> lock(wsMutex);
    std::map<std::string, std::vector<long long> >::const_iterator it =
        wsRooms.find(name);
    return it == wsRooms.end() ? std::vector<long long>() : it->second;
}

bool disconnect(long long handle) {
    net::Handle sock = static_cast<net::Handle>(0);
    void* ssl = NULL;
    bool found = false;
    {
        std::lock_guard<std::mutex> lock(wsMutex);
        for (std::size_t i = 0; i < wsClients.size(); ++i) {
            if (wsClients[i].id != handle) continue;
            sock = wsClients[i].sock;
            ssl = wsClients[i].ssl;
            found = true;
            break;
        }
    }
    if (!found) return false;
    wsSendClose(sock, ssl);
    wsRemoveClient(sock);
    return true;
}

} // namespace ws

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
    s << "<script data-apex3>window.Apex3=Object.freeze({"
      << "name:\"Apex3\","
      << "version:\"" << APEX3_VERSION_STRING << "\","
      << "server:Object.freeze({name:\"Apex3 Server\","
         "version:\""
      << APEX3_VERSION_STRING << "\"})"
      << "});</script>";
    return s.str();
}

// Injected when <server live="on"/> is set. The browser keeps one WebSocket
// open to /__apex3_live and reloads the page whenever the watcher reports a
// changed source file. Reconnects automatically after a server restart.
std::string liveScript(const std::string& token) {
    std::string url = "/__apex3_live";
    if (!token.empty()) {
        url += "?token=";
        url += token; // hex HMAC, safe inside a JS string literal
    }
    return "<script data-apex3>(function(){"
           "function connect(){"
           "var proto=location.protocol==='https:'?'wss:':'ws:';"
           "var ws=new WebSocket(proto+'//'+location.host+'" + url + "');"
           "ws.onmessage=function(e){try{var m=JSON.parse(e.data);"
           "if(m.type==='reload')location.reload();}catch(_){}};"
           "ws.onclose=function(){setTimeout(connect,500);};"
           "}connect();})();</script>";
}

std::string injectBeforeBodyEnd(const std::string& body,
                                 const std::string& script) {
    std::string lower;
    lower.reserve(body.size());
    for (std::size_t i = 0; i < body.size(); ++i) {
        char c = body[i];
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + 32);
        lower.push_back(c);
    }
    std::size_t pos = lower.find("</body>");
    if (pos != std::string::npos)
        return body.substr(0, pos) + script + body.substr(pos);
    return body + script;
}

std::string lowerAscii(const std::string& value) {
    std::string out = value;
    for (std::size_t i = 0; i < out.size(); ++i) {
        if (out[i] >= 'A' && out[i] <= 'Z') out[i] = static_cast<char>(out[i] + 32);
    }
    return out;
}

std::string queryValue(const std::string& query, const std::string& name) {
    std::size_t start = 0;
    while (start <= query.size()) {
        std::size_t end = query.find('&', start);
        std::string item = query.substr(
            start, end == std::string::npos ? std::string::npos : end - start);
        std::size_t eq = item.find('=');
        if (eq != std::string::npos && item.substr(0, eq) == name) {
            return item.substr(eq + 1);
        }
        if (end == std::string::npos) break;
        start = end + 1;
    }
    return std::string();
}

// RFC 6455 requires a base64-encoded 16-byte nonce (24 chars, "==" padded).
bool validWebSocketKey(const std::string& key) {
    static const char* alphabet =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    if (key.size() != 24 || key.compare(20, 4, "==") != 0) return false;
    for (std::size_t i = 0; i < 22; ++i) {
        if (std::strchr(alphabet, key[i]) == NULL) return false;
    }
    return true;
}

std::size_t wsFrameLimit(const Config& config) {
    const std::size_t hardCap = 64 * 1024;
    return config.security.maxBody < hardCap ? config.security.maxBody
                                             : hardCap;
}

// Only Apex3-generated scripts carry `data-apex3`. Giving those a nonce keeps
// CSP strict without breaking the identity/live/error helpers; an application's
// own inline scripts are intentionally NOT whitelisted.
std::string addNonceToOwnScripts(const std::string& body,
                                 const std::string& nonce) {
    if (nonce.empty()) return body;
    const std::string marker = "<script data-apex3";
    std::string lower = lowerAscii(body);
    std::string out;
    std::size_t pos = 0;
    for (;;) {
        std::size_t found = lower.find(marker, pos);
        if (found == std::string::npos) {
            out += body.substr(pos);
            break;
        }
        out += body.substr(pos, found - pos);
        out += "<script nonce=\"" + nonce + "\" data-apex3";
        pos = found + marker.size();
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
int readRequest(net::Handle client, const Config& config, long long startedMs,
                std::string& raw, std::string& detail) {
    const std::size_t maxHeader = config.security.maxHeader
                                      ? config.security.maxHeader
                                      : 16 * 1024;
    const std::size_t maxBody = config.security.maxBody
                                    ? config.security.maxBody
                                    : 1024 * 1024;
    const std::size_t maxUrl = config.security.maxUrl
                                   ? config.security.maxUrl
                                   : 8 * 1024;
    const int readTimeout = config.security.readTimeout > 0
                                ? config.security.readTimeout
                                : 5000;
    char buffer[4096];

    auto expired = [&]() {
        return platform::monotonicMilliseconds() - startedMs > readTimeout;
    };
    auto receiveMore = [&]() {
        int n = 0;
#ifdef APEX3_WITH_TLS
        if (tlsCurrent)
            n = SSL_read(tlsCurrent, buffer, static_cast<int>(sizeof(buffer)));
        else
#endif
        n = net::receive(client, buffer, static_cast<int>(sizeof(buffer)));
        if (n > 0) raw.append(buffer, static_cast<std::size_t>(n));
        return n;
    };

    for (;;) {
        if (expired()) {
            detail = "request timed out";
            return 408;
        }
        std::size_t headerEnd = raw.find("\r\n\r\n");
        std::size_t headerBytes =
            headerEnd == std::string::npos ? raw.size() : headerEnd + 4;
        // Apply the header bound even when one recv() delivered the complete
        // header block: the old check only ran while the terminator was absent.
        if (headerBytes > maxHeader) {
            detail = "request headers too large";
            return 431;
        }
        std::size_t lineEnd = raw.find("\r\n");
        if ((lineEnd != std::string::npos && lineEnd > maxUrl) ||
            (lineEnd == std::string::npos && raw.size() > maxUrl)) {
            detail = "request target too long";
            return 414;
        }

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
                // strtoul() silently accepted "12abc" as 12. A malformed
                // length must be rejected so pipelined bytes cannot be trusted.
                if (value.empty()) {
                    detail = "invalid Content-Length";
                    return 400;
                }
                for (std::size_t i = 0; i < value.size(); ++i) {
                    if (value[i] < '0' || value[i] > '9') {
                        detail = "invalid Content-Length";
                        return 400;
                    }
                    std::size_t digit = static_cast<std::size_t>(value[i] - '0');
                    if (digit > maxBody || contentLength > (maxBody - digit) / 10) {
                        detail = "request body too large";
                        return 413;
                    }
                    contentLength = contentLength * 10 + digit;
                }
            }
            if (contentLength > maxBody) {
                detail = "request body too large";
                return 413;
            }
            std::size_t total = headerBytes + contentLength;
            while (raw.size() < total) {
                if (expired()) {
                    detail = "request timed out";
                    return 408;
                }
                int n = receiveMore();
                if (n > 0) continue;
                detail = n == 0 ? "client closed the connection"
                                : "connection lost while reading the body";
                return -1;
            }
            if (raw.size() > total) raw.resize(total);
            return 0;
        }

        int n = receiveMore();
        if (n > 0) continue;
        detail = n == 0 ? "client closed the connection"
                        : "connection lost while reading the request";
        return -1;
    }
}

// Measures elapsed time between two events in milliseconds (for rate limit
// and access log duration).
long long monotonicSeconds() {
    return platform::monotonicMilliseconds() / 1000;
}

void sendResponse(net::Handle socket, const ServerResponse& response,
                  const HttpRequest& request, const Config& config,
                  bool keepAlive = false) {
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
    out << (keepAlive ? "Connection: keep-alive\r\n\r\n"
                      : "Connection: close\r\n\r\n");
    std::string head = out.str();
    bool sendOk = true;
#ifdef APEX3_WITH_TLS
    if (tlsCurrent) {
        std::size_t total = 0;
        while (total < head.size()) {
            int n = SSL_write(tlsCurrent, head.data() + total,
                              static_cast<int>(head.size() - total));
            if (n <= 0) { sendOk = false; break; }
            total += static_cast<std::size_t>(n);
        }
    } else
#endif
    {
        sendOk = net::sendAll(socket, head.data(), head.size());
    }
    if (!sendOk) return;
    if (!prepared.head && !prepared.body.empty()) {
#ifdef APEX3_WITH_TLS
        if (tlsCurrent) {
            std::size_t total = 0;
            while (total < prepared.body.size()) {
                int n = SSL_write(tlsCurrent, prepared.body.data() + total,
                                  static_cast<int>(prepared.body.size() - total));
                if (n <= 0) break;
                total += static_cast<std::size_t>(n);
            }
        } else
#endif
        {
            net::sendAll(socket, prepared.body.data(), prepared.body.size());
        }
    }
}

// Small pre-routing error page (malformed request, throttled client, ...).
void sendRaw(net::Handle socket, int status, const std::string& detail,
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

std::string withLiveScript(const std::string& body,
                           const std::string& token) {
    return injectBeforeBodyEnd(body, liveScript(token));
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

    bool hasContentType = hasHeader(out, "Content-Type");
    std::string contentType = headerValue(out, "Content-Type");
    bool isHtml = !hasContentType ||
                  contentType.find("text/html") != std::string::npos;
    bool hasBody = out.status != 304 && out.status != 204 && !out.head &&
                   !out.body.empty();
    // Nonces are generated per response. Only HTML pages that actually carry
    // Apex3 scripts need one; static/JSON responses keep the configured CSP.
    std::string nonce;
    if (hasBody && isHtml && config.security.cspNonce) nonce = freshCspNonce();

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
    applyResponseHeaders(out, config, nonce);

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
    if (isHtml && config.server.identity) {
        out.body = withConsoleScript(out.body);
    }
    if (isHtml && config.server.live) {
        out.body = withLiveScript(out.body, liveTokenForConfig(config));
    }
    // Only scripts marked `data-apex3` receive the nonce. Application scripts
    // stay subject to the strict policy instead of being silently allowed.
    if (!nonce.empty()) out.body = addNonceToOwnScripts(out.body, nonce);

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
    : listenSocket_(0), listening_(false), boundPort_(0), running_(false),
      tlsEnabled_(false), tlsCtx_(0), workerCount_(8), stopWorkers_(false),
      stopWatcher_(false) {}

HttpServer::~HttpServer() {
    stop();
#ifdef APEX3_WITH_TLS
    // Workers are joined by serve()/stop(); freeing the context here avoids
    // a use-after-free when stop() is called while requests are in flight.
    if (tlsCtx_) {
        SSL_CTX_free(static_cast<SSL_CTX*>(tlsCtx_));
        tlsCtx_ = 0;
    }
    tlsEnabled_ = false;
#endif
}

bool HttpServer::start(const std::string& host, int port, std::string& error) {
    std::string socketError;
    net::Handle s = net::listenTcp(host, port, boundPort_, socketError);
    if (s == net::kInvalid) {
        error = socketError;
        return false;
    }

    listenSocket_ = static_cast<unsigned long long>(s);
    listening_ = true;
    running_ = true;
    return true;
}

bool HttpServer::startTls(const std::string& host, int port,
                          const std::string& certFile, const std::string& keyFile,
                          std::string& error) {
#ifdef APEX3_WITH_TLS
    tlsCert_ = certFile;
    tlsKey_ = keyFile;
    SSL_CTX* ctx = SSL_CTX_new(TLS_server_method());
    if (!ctx) {
        error = "TLS context creation failed";
        return false;
    }
    if (SSL_CTX_use_certificate_file(ctx, certFile.c_str(), SSL_FILETYPE_PEM) != 1) {
        SSL_CTX_free(ctx);
        error = "cannot load TLS certificate: " + certFile;
        return false;
    }
    if (SSL_CTX_use_PrivateKey_file(ctx, keyFile.c_str(), SSL_FILETYPE_PEM) != 1) {
        SSL_CTX_free(ctx);
        error = "cannot load TLS private key: " + keyFile;
        return false;
    }
    tlsCtx_ = ctx;
    tlsEnabled_ = true;
    return start(host, port, error);
#else
    (void)host; (void)port; (void)certFile; (void)keyFile;
    error = "TLS support is disabled in this build";
    return false;
#endif
}

void HttpServer::stop() {
    running_ = false;
    stopWatcher_ = true;
    {
        std::lock_guard<std::mutex> lock(queueMutex_);
        stopWorkers_ = true;
    }
    queueCv_.notify_all();
    if (listening_) {
        net::closeHandle(static_cast<net::Handle>(listenSocket_));
        listening_ = false;
        listenSocket_ = 0;
        boundPort_ = 0;
    }
}

void HttpServer::watchRoot(const std::string& root) {
    std::string previous = rootSignature(root);
    while (!stopWatcher_) {
        for (int i = 0; i < 25 && !stopWatcher_; ++i)
            platform::sleepMs(20);
        if (stopWatcher_) break;
        std::string current = rootSignature(root);
        if (current != previous) {
            previous = current;
            wsBroadcast("{\"type\":\"reload\"}", net::kInvalid);
        }
    }
}

bool HttpServer::serve(const std::string& root, const Config& config,
                       std::string& error) {
    if (!listening_) {
        error = "server is not listening";
        return false;
    }
    net::Handle listenSocket = static_cast<net::Handle>(listenSocket_);
    running_ = true;

    stopWatcher_ = false;
    if (config.server.live) {
        watcher_ = std::thread([this, &root]() { watchRoot(root); });
    }

    if (config.log.enabled && !config.log.file.empty()) {
        logStream_.open(config.log.file.c_str(),
                        std::ios::out | std::ios::app);
        if (!logStream_) {
            std::cerr << "apex3: warning: cannot open access log "
                      << config.log.file << "\n";
        }
    }

    // Worker threads: her biri kuyruktan istemci alip isler (Faz 24).
    stopWorkers_ = false;
    workers_.clear();
    for (int i = 0; i < workerCount_; ++i) {
        workers_.push_back(std::thread([this, &root, &config]() {
            for (;;) {
                unsigned long long clientHandle = 0;
                {
                    std::unique_lock<std::mutex> lock(queueMutex_);
                    queueCv_.wait(lock, [this]() {
                        return stopWorkers_ || !clientQueue_.empty();
                    });
                    if (stopWorkers_ && clientQueue_.empty()) return;
                    if (clientQueue_.empty()) continue;
                    clientHandle = clientQueue_.front();
                    clientQueue_.pop();
                }
                net::Handle client = static_cast<net::Handle>(clientHandle);
#ifdef APEX3_WITH_TLS
                void* ssl = NULL;
                if (tlsEnabled_) {
                    SSL* s = SSL_new(static_cast<SSL_CTX*>(tlsCtx_));
                    if (s) {
                        SSL_set_fd(s, static_cast<int>(client));
                        if (SSL_accept(s) == 1) {
                            ssl = s;
                            tlsCurrent = s;
                        } else {
                            SSL_free(s);
                            net::closeHandle(client);
                            continue;
                        }
                    } else {
                        // Never fall through to plaintext on a TLS listener.
                        net::closeHandle(client);
                        continue;
                    }
                }
#endif
                net::setReceiveTimeout(client, config.security.readTimeout);
                handleClient(clientHandle, root, config);
#ifdef APEX3_WITH_TLS
                if (ssl) {
                    SSL_shutdown(static_cast<SSL*>(ssl));
                    SSL_free(static_cast<SSL*>(ssl));
                }
                tlsCurrent = NULL;
#endif
                net::closeHandle(client);
            }
        }));
    }

    while (running_) {
        // 250ms'de bir uyanip stop()'un gorulmesini saglar.
        if (!net::waitReadable(listenSocket, 250)) continue;

        std::string acceptError;
        net::Handle client = net::accept(listenSocket, acceptError);
        if (client == net::kInvalid) {
            if (!running_) break;
            continue;
        }

        {
            std::lock_guard<std::mutex> lock(queueMutex_);
            clientQueue_.push(static_cast<unsigned long long>(client));
        }
        queueCv_.notify_one();
    }

    // Stop workers.
    {
        std::lock_guard<std::mutex> lock(queueMutex_);
        stopWorkers_ = true;
    }
    queueCv_.notify_all();
    for (std::size_t i = 0; i < workers_.size(); ++i) {
        if (workers_[i].joinable()) workers_[i].join();
    }
    workers_.clear();

    stopWatcher_ = true;
    if (watcher_.joinable()) watcher_.join();

    // Kuyrukta kalan istemcileri kapat.
    std::queue<unsigned long long> empty;
    {
        std::lock_guard<std::mutex> lock(queueMutex_);
        std::swap(clientQueue_, empty);
    }
    while (!empty.empty()) {
        net::closeHandle(static_cast<net::Handle>(empty.front()));
        empty.pop();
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
    platform::localTime(now, brokenDown);
    char timestamp[64];
    std::strftime(timestamp, sizeof(timestamp), "%d/%b/%Y:%H:%M:%S %z",
                  &brokenDown);

    std::ostringstream line;
    line << (client.empty() ? "-" : client) << " - - [" << timestamp << "] \""
         << request.method << " " << redactQueryToken(request.target) << " "
         << request.version << "\" " << status << " " << bytes;
    if (combined) {
        line << " \"" << request.header("Referer") << "\" \""
             << request.header("User-Agent") << "\"";
    }
    line << " " << millis << "ms\n";

    std::lock_guard<std::mutex> lock(logMutex_);
    if (logStream_.is_open()) {
        logStream_ << line.str();
        logStream_.flush();
    } else {
        std::cout << line.str() << std::flush;
    }
}

void HttpServer::handleClient(unsigned long long clientHandle,
                              const std::string& root, const Config& config) {
    net::Handle client = static_cast<net::Handle>(clientHandle);
    std::string clientAddress = net::peerAddress(client);
    long long startedMs = platform::monotonicMilliseconds();

    for (;;) {
    std::string raw;
    std::string detail;
    int failure = readRequest(client, config, startedMs, raw, detail);
    if (failure == -1) return; // client closed / timeout
    if (failure > 0) {
        HttpRequest empty;
        sendRaw(client, failure, detail, empty, config);
        writeAccessLog(clientAddress, empty, failure, 0, 0, config);
        return;
    }

    HttpRequest request;
    std::string parseError;
    if (!parseHttpRequest(raw, request, parseError)) {
        sendRaw(client, 400, parseError, request, config);
        writeAccessLog(clientAddress, request, 400, 0, 0, config);
        return;
    }

    // HTTP/1.1 keeps the connection open by default; HTTP/1.0 needs an
    // explicit Connection: keep-alive. Calculated before sending so the
    // response header and the loop below always agree.
    std::string connLower;
    {
        std::string conn = request.header("Connection");
        connLower.reserve(conn.size());
        for (std::size_t i = 0; i < conn.size(); ++i) {
            char c = conn[i];
            if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + 32);
            connLower.push_back(c);
        }
    }
    bool keepAlive = request.version == "HTTP/1.0"
                         ? connLower.find("keep-alive") != std::string::npos
                         : connLower.find("close") == std::string::npos;

    // DNS-rebinding protection + rate limiting. These used to run only for
    // normal requests, which left the WebSocket upgrade completely unchecked.
    if (!isAllowedHost(config, request.header("Host"))) {
        sendRaw(client, 403, "Unknown Host header.", request, config);
        writeAccessLog(clientAddress, request, 403, 0, 0, config);
        break;
    }

    int retryAfter = 0;
    bool allowed = false;
    {
        std::lock_guard<std::mutex> lock(rateMutex_);
        allowed = rateLimiter_.allow(clientAddress, monotonicSeconds(), config,
                                     retryAfter);
    }
    if (!allowed) {
        ServerResponse throttled;
        throttled.status = 429;
        throttled.headers.push_back(
            std::make_pair("Content-Type", "text/html; charset=utf-8"));
        throttled.headers.push_back(std::make_pair(
            "Retry-After", std::to_string(retryAfter > 0 ? retryAfter : 1)));
        throttled.body = "<html><body><h1>429 Too Many Requests</h1>"
                         "<p>Too many requests. Try again later.</p></body></html>";
        sendResponse(client, throttled, request, config, keepAlive);
        writeAccessLog(clientAddress, request, 429, 0, 0, config);
        {
            std::lock_guard<std::mutex> lock(rateMutex_);
            rateLimiter_.prune(monotonicSeconds(), config);
        }
        break;
    }

    // WebSocket upgrade (Faz 19): 101 Switching Protocols + frame loop.
    std::string upgradeHeader = request.header("Upgrade");
    std::string connHeader = request.header("Connection");
    std::string lowerUpgrade = upgradeHeader;
    std::string lowerConn = connHeader;
    for (std::size_t i = 0; i < lowerUpgrade.size(); ++i)
        if (lowerUpgrade[i] >= 'A' && lowerUpgrade[i] <= 'Z')
            lowerUpgrade[i] = static_cast<char>(lowerUpgrade[i] + 32);
    for (std::size_t i = 0; i < lowerConn.size(); ++i)
        if (lowerConn[i] >= 'A' && lowerConn[i] <= 'Z')
            lowerConn[i] = static_cast<char>(lowerConn[i] + 32);
    if (lowerUpgrade.find("websocket") != std::string::npos &&
        lowerConn.find("upgrade") != std::string::npos) {
        // Only the internal live-reload endpoint speaks WebSocket. The path,
        // origin and token gates all run before a single 101 byte is sent.
        if (!config.server.live || request.path != "/__apex3_live") {
            sendRaw(client, 404, "Unknown WebSocket endpoint.", request, config);
            writeAccessLog(clientAddress, request, 404, 0, 0, config);
            break;
        }
        if (request.header("Sec-WebSocket-Version") != "13") {
            sendRaw(client, 400, "Unsupported WebSocket version.", request, config);
            writeAccessLog(clientAddress, request, 400, 0, 0, config);
            break;
        }
        if (!isAllowedWsOrigin(config, request.header("Origin"),
                               request.header("Host"))) {
            sendRaw(client, 403, "WebSocket origin not allowed.", request, config);
            writeAccessLog(clientAddress, request, 403, 0, 0, config);
            break;
        }
        std::string token = queryValue(request.query, "token");
        if (config.security.wsToken && !validLiveToken(config, token)) {
            sendRaw(client, 403, "WebSocket token missing or invalid.", request,
                    config);
            writeAccessLog(clientAddress, request, 403, 0, 0, config);
            break;
        }
        std::string key = request.header("Sec-WebSocket-Key");
        if (!validWebSocketKey(key)) {
            sendRaw(client, 400, "Invalid WebSocket key.", request, config);
            writeAccessLog(clientAddress, request, 400, 0, 0, config);
            break;
        }
        std::string accept = wsAcceptKey(key);
        std::string resp =
            "HTTP/1.1 101 Switching Protocols\r\n"
            "Upgrade: websocket\r\n"
            "Connection: Upgrade\r\n"
            "Sec-WebSocket-Accept: " + accept + "\r\n\r\n";
        wsSendAll(client, tlsCurrent, resp.data(), resp.size());
        writeAccessLog(clientAddress, request, 101, 0,
                       platform::monotonicMilliseconds() - startedMs, config);

        // Register client with a script-visible opaque handle. Scripts can
        // enumerate it through ws.clients() and target it with ws.send().
        long long wsHandle = ws::addClient(client, tlsCurrent);

        // Frame read loop. A malformed frame can no longer make the server
        // allocate gigabytes via a 64-bit WebSocket length field.
        const std::size_t frameLimit = wsFrameLimit(config);
        std::string buffer;
        char tmp[4096];
        for (;;) {
            int n = wsReceive(client, tlsCurrent, tmp, sizeof(tmp));
            if (n <= 0) break;
            buffer.append(tmp, static_cast<std::size_t>(n));
            if (buffer.size() > frameLimit * 2) break;
            // Process complete frames
            std::size_t pos = 0;
            bool closeConn = false;
            while (pos + 2 <= buffer.size()) {
                unsigned char b0 = static_cast<unsigned char>(buffer[pos]);
                unsigned char b1 = static_cast<unsigned char>(buffer[pos + 1]);
                bool fin = (b0 & 0x80) != 0;
                unsigned char opcode = b0 & 0x0F;
                bool masked = (b1 & 0x80) != 0;
                unsigned long long payloadLen = b1 & 0x7F;
                std::size_t headerLen = 2;
                if (payloadLen == 126) {
                    if (pos + 4 > buffer.size()) break;
                    payloadLen = (static_cast<unsigned char>(buffer[pos + 2]) << 8) |
                                 static_cast<unsigned char>(buffer[pos + 3]);
                    headerLen = 4;
                } else if (payloadLen == 127) {
                    if (pos + 10 > buffer.size()) break;
                    payloadLen = 0;
                    for (int i = 0; i < 8; ++i)
                        payloadLen = (payloadLen << 8) |
                                     static_cast<unsigned char>(buffer[pos + 2 + i]);
                    headerLen = 10;
                }
                // The live socket only needs small, unfragmented, masked
                // frames. Reject everything else instead of buffering it.
                if (payloadLen > frameLimit || !fin || !masked ||
                    ((opcode & 0x8) != 0 && payloadLen > 125)) {
                    closeConn = true;
                    break;
                }
                std::size_t maskLen = 4;
                if (pos + headerLen + maskLen + payloadLen > buffer.size()) break;
                // mask
                unsigned char mask[4] = {0,0,0,0};
                std::size_t payloadStart = pos + headerLen;
                if (masked) {
                    for (int i = 0; i < 4; ++i) mask[i] = static_cast<unsigned char>(buffer[payloadStart + i]);
                    payloadStart += 4;
                }
                std::string payload;
                payload.resize(static_cast<std::size_t>(payloadLen));
                for (std::size_t i = 0; i < payloadLen; ++i) {
                    unsigned char m = masked ? mask[i % 4] : 0;
                    payload[i] = static_cast<char>(
                        static_cast<unsigned char>(buffer[payloadStart + i]) ^ m);
                }
                std::size_t frameEnd = payloadStart + payloadLen;

                if (opcode == 0x8) { // close
                    wsSendClose(client, tlsCurrent);
                    closeConn = true;
                } else if (opcode == 0x9) { // ping
                    // pong
                    std::string pong;
                    pong += static_cast<char>(0x8A);
                    pong += static_cast<char>(payload.size());
                    pong += payload;
                    wsSendAll(client, tlsCurrent, pong.data(), pong.size());
                } else if (opcode == 0x1 || opcode == 0x2) { // text/binary
                    // broadcast to others
                    wsBroadcast(payload, client);
                    // echo back to sender? optional: wsSendText(client, tlsCurrent, payload);
                    // Optional script hook: a `ws.apex3` file in the served root
                    // registers `ws.on("message", fn)` handlers that receive
                    // (handle, text) through ws.emit. Runs without wsMutex held.
                    if (opcode == 0x1)
                        (void)dispatchScriptWebSocketMessage(root, config,
                                                             wsHandle, payload);
                }

                pos = frameEnd;
                if (closeConn) break;
            }
            if (pos > 0) buffer.erase(0, pos);
            if (closeConn) break;
        }

        wsRemoveClient(client);
        return;
    }

    ServerResponse response = routeRequest(root, config, request, clientAddress);
    sendResponse(client, response, request, config, keepAlive);

    long long millis = platform::monotonicMilliseconds() - startedMs;
    apimore::recordRequest(response.status, millis);
    writeAccessLog(clientAddress, request, response.status, response.body.size(),
                   millis, config);

    if (!keepAlive) break;
    } // for(;;)
}

} // namespace server
} // namespace apex3
