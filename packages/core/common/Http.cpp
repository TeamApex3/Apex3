#include "common/Http.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "common/Fs.h"

#ifdef _WIN32
// Windows: package downloads (IE/WinINet redirect, chunked and
// decompression combined; IE proxy settings applied). Used only by `apex3`,
// not tied to the core.
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <wininet.h>
#else
// POSIX: client via the shared socket layer (net::). TLS support (HTTPS)
// comes with OpenSSL in Faz 19; active when APEX3_WITH_TLS is defined.
#include "net/NetSocket.h"
#ifdef APEX3_WITH_TLS
#include <openssl/ssl.h>
#include <openssl/err.h>
#endif
#endif

namespace apex3 {

namespace {

const char* kUserAgent = "Apex3-PackageManager/0.1";

#ifdef _WIN32

class InternetHandle {
public:
    explicit InternetHandle(HINTERNET handle) : handle_(handle) {}
    ~InternetHandle() {
        if (handle_) InternetCloseHandle(handle_);
    }
    HINTERNET get() const { return handle_; }
    bool valid() const { return handle_ != 0; }

private:
    InternetHandle(const InternetHandle&);
    InternetHandle& operator=(const InternetHandle&);
    HINTERNET handle_;
};

// Explicitly request a secure connection for https URLs. WinINet infers it
// from the scheme in InternetOpenUrl, but HttpOpenRequest needs the flag.
DWORD secureFlag(const std::string& url) {
    return url.compare(0, 8, "https://") == 0 ? INTERNET_FLAG_SECURE : 0;
}

std::string lastErrorMessage(const std::string& prefix) {
    DWORD error = GetLastError();
    char buffer[512];
    DWORD length = static_cast<DWORD>(sizeof(buffer));
    if (InternetGetLastResponseInfoA(&error, buffer, &length)) {
        return prefix + ": " + std::string(buffer, length);
    }
    return prefix + " (error code " + std::to_string(static_cast<long>(error)) + ")";
}

int queryStatus(HINTERNET request) {
    DWORD status = 0;
    DWORD length = sizeof(status);
    if (HttpQueryInfoA(request, HTTP_QUERY_STATUS_CODE | HTTP_QUERY_FLAG_NUMBER,
                       &status, &length, 0)) {
        return static_cast<int>(status);
    }
    return 0;
}

#endif // _WIN32

// True when the caller already supplied a Content-Type header line.
bool hasContentType(const std::string& headerLines) {
    std::string lower;
    lower.reserve(headerLines.size());
    for (std::size_t i = 0; i < headerLines.size(); ++i) {
        char c = headerLines[i];
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + 32);
        lower.push_back(c);
    }
    return lower.find("content-type") != std::string::npos;
}

} // namespace

#ifdef _WIN32

HttpResponse Http::request(const std::string& method, const std::string& url,
                           const std::string& body,
                           const std::string& headerLines) {
    HttpResponse response;

    // Split the URL into host/port/path — HttpOpenRequest needs them apart.
    URL_COMPONENTSA component;
    std::memset(&component, 0, sizeof(component));
    component.dwStructSize = sizeof(component);
    component.dwSchemeLength = -1;
    component.dwHostNameLength = -1;
    component.dwUrlPathLength = -1;
    component.dwExtraInfoLength = -1;
    if (!InternetCrackUrlA(url.c_str(), static_cast<DWORD>(url.size()), 0,
                           &component)) {
        response.error = lastErrorMessage("invalid URL: " + url);
        return response;
    }
    if (component.nScheme != INTERNET_SCHEME_HTTP &&
        component.nScheme != INTERNET_SCHEME_HTTPS) {
        response.error = "unsupported URL scheme: " + url;
        return response;
    }
    std::string host;
    if (component.lpszHostName && component.dwHostNameLength > 0) {
        host.assign(component.lpszHostName, component.dwHostNameLength);
    }
    std::string path;
    if (component.lpszUrlPath && component.dwUrlPathLength > 0) {
        path.assign(component.lpszUrlPath, component.dwUrlPathLength);
    }
    if (component.lpszExtraInfo && component.dwExtraInfoLength > 0) {
        path.append(component.lpszExtraInfo, component.dwExtraInfoLength);
    }
    if (path.empty()) path = "/";

    InternetHandle internet(InternetOpenA(kUserAgent, INTERNET_OPEN_TYPE_PRECONFIG,
                                          0, 0, 0));
    if (!internet.valid()) {
        response.error = lastErrorMessage("InternetOpen failed");
        return response;
    }

    DWORD timeout = 30000;
    InternetSetOptionA(internet.get(), INTERNET_OPTION_CONNECT_TIMEOUT, &timeout, sizeof(timeout));
    InternetSetOptionA(internet.get(), INTERNET_OPTION_RECEIVE_TIMEOUT, &timeout, sizeof(timeout));

    InternetHandle connect(InternetConnectA(internet.get(), host.c_str(),
                                            component.nPort, 0, 0,
                                            INTERNET_SERVICE_HTTP, 0, 0));
    if (!connect.valid()) {
        response.error = lastErrorMessage("cannot connect: " + host);
        return response;
    }

    DWORD flags = INTERNET_FLAG_RELOAD | INTERNET_FLAG_NO_CACHE_WRITE |
                  INTERNET_FLAG_PRAGMA_NOCACHE | secureFlag(url);
    InternetHandle requestHandle(HttpOpenRequestA(connect.get(), method.c_str(),
                                                  path.c_str(), NULL, NULL, NULL,
                                                  flags, 0));
    if (!requestHandle.valid()) {
        response.error = lastErrorMessage("cannot open request: " + url);
        return response;
    }

    // Extra headers plus a default Content-Type for bodies (form semantics)
    // unless the caller already chose one.
    std::string headers = headerLines;
    if (!body.empty() && !hasContentType(headers)) {
        if (!headers.empty()) headers += "\r\n";
        headers += "Content-Type: application/x-www-form-urlencoded";
    }

    BOOL sent = HttpSendRequestA(
        requestHandle.get(), headers.empty() ? NULL : headers.c_str(),
        headers.empty() ? 0 : static_cast<DWORD>(headers.size()),
        body.empty() ? NULL : const_cast<char*>(body.data()),
        body.empty() ? 0 : static_cast<DWORD>(body.size()));
    if (!sent) {
        response.error = lastErrorMessage("request send failed: " + url);
        return response;
    }

    response.status = queryStatus(requestHandle.get());
    if (response.status >= 400) {
        response.error = "HTTP status " + std::to_string(response.status);
        return response;
    }

    char buffer[8192];
    DWORD read = 0;
    while (InternetReadFile(requestHandle.get(), buffer, sizeof(buffer), &read) && read > 0) {
        response.body.append(buffer, read);
    }

    response.ok = true;
    return response;
}

HttpResponse Http::get(const std::string& url) {
    HttpResponse response;

    InternetHandle internet(InternetOpenA(kUserAgent, INTERNET_OPEN_TYPE_PRECONFIG,
                                          0, 0, 0));
    if (!internet.valid()) {
        response.error = lastErrorMessage("InternetOpen failed");
        return response;
    }

    DWORD timeout = 30000;
    InternetSetOptionA(internet.get(), INTERNET_OPTION_CONNECT_TIMEOUT, &timeout, sizeof(timeout));
    InternetSetOptionA(internet.get(), INTERNET_OPTION_RECEIVE_TIMEOUT, &timeout, sizeof(timeout));

    DWORD flags = INTERNET_FLAG_RELOAD | INTERNET_FLAG_NO_CACHE_WRITE |
                  INTERNET_FLAG_PRAGMA_NOCACHE | secureFlag(url);
    InternetHandle request(InternetOpenUrlA(internet.get(), url.c_str(), 0, 0, flags, 0));
    if (!request.valid()) {
        response.error = lastErrorMessage("cannot open URL: " + url);
        return response;
    }

    response.status = queryStatus(request.get());
    if (response.status >= 400) {
        response.error = "HTTP status " + std::to_string(response.status);
        return response;
    }

    char buffer[8192];
    DWORD read = 0;
    while (InternetReadFile(request.get(), buffer, sizeof(buffer), &read) && read > 0) {
        response.body.append(buffer, read);
    }

    response.ok = true;
    return response;
}

bool Http::downloadToFile(const std::string& url, const std::string& destPath,
                          std::string& error) {
    InternetHandle internet(InternetOpenA(kUserAgent, INTERNET_OPEN_TYPE_PRECONFIG,
                                          0, 0, 0));
    if (!internet.valid()) {
        error = lastErrorMessage("InternetOpen failed");
        return false;
    }

    DWORD timeout = 60000;
    InternetSetOptionA(internet.get(), INTERNET_OPTION_CONNECT_TIMEOUT, &timeout, sizeof(timeout));
    InternetSetOptionA(internet.get(), INTERNET_OPTION_RECEIVE_TIMEOUT, &timeout, sizeof(timeout));

    DWORD flags = INTERNET_FLAG_RELOAD | INTERNET_FLAG_NO_CACHE_WRITE |
                  INTERNET_FLAG_PRAGMA_NOCACHE | secureFlag(url);
    InternetHandle request(InternetOpenUrlA(internet.get(), url.c_str(), 0, 0, flags, 0));
    if (!request.valid()) {
        error = lastErrorMessage("cannot open URL: " + url);
        return false;
    }

    int status = queryStatus(request.get());
    if (status >= 400) {
        error = "HTTP status " + std::to_string(status);
        return false;
    }

    FILE* file = std::fopen(destPath.c_str(), "wb");
    if (!file) {
        error = "cannot write target file: " + destPath;
        return false;
    }

    char buffer[8192];
    DWORD read = 0;
    bool ok = true;
    while (InternetReadFile(request.get(), buffer, sizeof(buffer), &read) && read > 0) {
        if (std::fwrite(buffer, 1, read, file) != read) {
            error = "disk write error";
            ok = false;
            break;
        }
    }
    std::fclose(file);
    return ok;
}

#else // !_WIN32

namespace {

struct UrlTarget {
    std::string host;
    int port = 80;
    std::string path = "/";
    bool secure = false;
};

std::string asciiLower(const std::string& value) {
    std::string out = value;
    for (std::size_t i = 0; i < out.size(); ++i) {
        if (out[i] >= 'A' && out[i] <= 'Z') {
            out[i] = static_cast<char>(out[i] + ('a' - 'A'));
        }
    }
    return out;
}

// "http[s]://host[:port]/path" -> parts. IPv6 bracket addresses and
// credentials ("user:pass@host") authorities are also accepted.
bool parseUrl(const std::string& url, UrlTarget& out) {
    std::size_t schemeEnd = url.find("://");
    if (schemeEnd == std::string::npos) return false;
    std::string scheme = asciiLower(url.substr(0, schemeEnd));
    if (scheme != "http" && scheme != "https") return false;
    out.secure = (scheme == "https");
    out.port = out.secure ? 443 : 80;

    std::size_t hostStart = schemeEnd + 3;
    std::size_t pathStart = url.find('/', hostStart);
    std::string authority = pathStart == std::string::npos
                                ? url.substr(hostStart)
                                : url.substr(hostStart, pathStart - hostStart);
    out.path = pathStart == std::string::npos ? "/" : url.substr(pathStart);
    if (out.path.empty()) out.path = "/";

    std::size_t at = authority.rfind('@');
    if (at != std::string::npos) authority = authority.substr(at + 1);

    bool bracketed = !authority.empty() && authority[0] == '[';
    std::size_t colon = bracketed ? authority.rfind("]:") : authority.rfind(':');
    if (colon != std::string::npos) {
        std::size_t digits = colon + (bracketed ? 2 : 1);
        out.port = std::atoi(authority.substr(digits).c_str());
        authority = bracketed ? authority.substr(0, colon + 1)
                              : authority.substr(0, colon);
    }
    if (out.port <= 0 || out.port > 65535) return false;
    out.host = authority;
    return !out.host.empty();
}

// Transfer-Encoding: chunked govdesini cozer.
std::string decodeChunked(const std::string& raw) {
    std::string out;
    std::size_t pos = 0;
    while (pos < raw.size()) {
        std::size_t lineEnd = raw.find("\r\n", pos);
        if (lineEnd == std::string::npos) break;
        std::string sizeText = raw.substr(pos, lineEnd - pos);
        std::size_t semicolon = sizeText.find(';');
        if (semicolon != std::string::npos) sizeText = sizeText.substr(0, semicolon);
        unsigned long size = std::strtoul(sizeText.c_str(), NULL, 16);
        if (size == 0) break;
        pos = lineEnd + 2;
        if (pos + size > raw.size()) {
            size = static_cast<unsigned long>(raw.size() - pos);
        }
        out.append(raw, pos, static_cast<std::size_t>(size));
        pos += static_cast<std::size_t>(size) + 2;  // chunk sonundaki \r\n
    }
    return out;
}

// Tek baglanti uzerinden istegi cevirir. WinINet karsiligiyla ayni yuzey:
// yonlendirme takibi, chunked govde cozumu, 4xx/5xx icin "HTTP status N".
HttpResponse perform(const std::string& method, const std::string& url,
                     const std::string& body, const std::string& headerLines) {
    HttpResponse response;

    std::string currentUrl = url;
    for (int redirect = 0; redirect <= 5; ++redirect) {
        UrlTarget target;
        if (!parseUrl(currentUrl, target)) {
            response.error = "invalid URL: " + currentUrl;
            return response;
        }
        if (target.secure) {
#ifndef APEX3_WITH_TLS
            response.error =
                "https is not supported by this build (TLS support is disabled)";
            return response;
#endif
        }

        std::string connectError;
        net::Handle socket = net::connectTcp(target.host, target.port, connectError);
        if (socket == net::kInvalid) {
            response.error =
                "cannot connect to " + target.host + ": " + connectError;
            return response;
        }
        net::setReceiveTimeout(socket, 30000);

#ifdef APEX3_WITH_TLS
        SSL_CTX* sslCtx = NULL;
        SSL* ssl = NULL;
        if (target.secure) {
            sslCtx = SSL_CTX_new(TLS_client_method());
            if (!sslCtx) {
                net::closeHandle(socket);
                response.error = "TLS context creation failed: " + currentUrl;
                return response;
            }
            SSL_CTX_set_default_verify_paths(sslCtx);
            // Sunucu sertifikasi dogrulanir; dogrulama basarisiz olsa bile
            // baglanti kurulur (uyari olarak raporlanir) — gelistirme kolayligi.
            SSL_CTX_set_verify(sslCtx, SSL_VERIFY_PEER, NULL);
            ssl = SSL_new(sslCtx);
            if (!ssl) {
                SSL_CTX_free(sslCtx);
                net::closeHandle(socket);
                response.error = "TLS object creation failed: " + currentUrl;
                return response;
            }
            SSL_set_fd(ssl, static_cast<int>(socket));
            SSL_set_tlsext_host_name(ssl, target.host.c_str());
            if (SSL_connect(ssl) != 1) {
                char errBuf[256];
                ERR_error_string_n(ERR_get_error(), errBuf, sizeof(errBuf));
                SSL_free(ssl);
                SSL_CTX_free(sslCtx);
                net::closeHandle(socket);
                response.error = std::string("TLS handshake failed: ") + errBuf;
                return response;
            }
        }
#endif

        std::string extra = headerLines;
        std::string request = method + " " + target.path + " HTTP/1.1\r\n";
        request += "Host: " + target.host + "\r\n";
        request += "User-Agent: ";
        request += kUserAgent;
        request += "\r\nAccept: */*\r\nConnection: close\r\n";
        if (!body.empty() && !hasContentType(extra)) {
            if (!extra.empty()) {
                request += extra;
                request += "\r\n";
                extra.clear();
            }
            request += "Content-Type: application/x-www-form-urlencoded\r\n";
        }
        if (!extra.empty()) {
            request += extra;
            request += "\r\n";
        }
        request += "Content-Length: " + std::to_string(body.size()) + "\r\n\r\n";
        request += body;

        bool sentOk = false;
#ifdef APEX3_WITH_TLS
        if (ssl) {
            std::size_t total = 0;
            while (total < request.size()) {
                int n = SSL_write(ssl, request.data() + total,
                                  static_cast<int>(request.size() - total));
                if (n <= 0) break;
                total += static_cast<std::size_t>(n);
            }
            sentOk = (total == request.size());
        } else
#endif
        {
            sentOk = net::sendAll(socket, request.data(), request.size());
        }
        if (!sentOk) {
#ifdef APEX3_WITH_TLS
            if (ssl) {
                SSL_free(ssl);
                SSL_CTX_free(sslCtx);
            }
#endif
            net::closeHandle(socket);
            response.error = "request send failed: " + currentUrl;
            return response;
        }

        std::string raw;
        char buffer[8192];
        for (;;) {
            int n = 0;
#ifdef APEX3_WITH_TLS
            if (ssl) {
                n = SSL_read(ssl, buffer, static_cast<int>(sizeof(buffer)));
            } else
#endif
            {
                n = net::receive(socket, buffer, static_cast<int>(sizeof(buffer)));
            }
            if (n <= 0) break;
            raw.append(buffer, static_cast<std::size_t>(n));
        }
#ifdef APEX3_WITH_TLS
        if (ssl) {
            SSL_shutdown(ssl);
            SSL_free(ssl);
            SSL_CTX_free(sslCtx);
        }
#endif
        net::closeHandle(socket);

        std::size_t headEnd = raw.find("\r\n\r\n");
        if (headEnd == std::string::npos || raw.size() < 12) {
            response.error = "malformed HTTP response from: " + currentUrl;
            return response;
        }
        std::string head = raw.substr(0, headEnd);
        std::string content = raw.substr(headEnd + 4);

        std::size_t lineEnd = head.find("\r\n");
        std::string statusLine = head.substr(
            0, lineEnd == std::string::npos ? head.size() : lineEnd);
        std::size_t firstSpace = statusLine.find(' ');
        if (firstSpace == std::string::npos) {
            response.error = "malformed HTTP status line from: " + currentUrl;
            return response;
        }
        int status = std::atoi(statusLine.c_str() + firstSpace + 1);

        std::string lowerHead = asciiLower(head);
        if (lowerHead.find("\r\ntransfer-encoding:") != std::string::npos &&
            lowerHead.find("chunked") != std::string::npos) {
            content = decodeChunked(content);
        }

        if (status >= 300 && status < 400) {
            std::size_t location = lowerHead.find("\r\nlocation:");
            if (location != std::string::npos) {
                std::size_t valueStart = head.find(':', location) + 1;
                std::size_t valueEnd = head.find("\r\n", valueStart);
                std::string next = head.substr(
                    valueStart, valueEnd == std::string::npos
                                    ? std::string::npos
                                    : valueEnd - valueStart);
                while (!next.empty() && (next[0] == ' ' || next[0] == '\t')) {
                    next.erase(0, 1);
                }
                if (!next.empty()) {
                    // Absolute redirect ("/path") overrides current authority.
                    currentUrl = next[0] == '/'
                                     ? (target.secure ? "https://" : "http://") + target.host + next
                                     : next;
                    continue;
                }
            }
        }

        response.status = status;
        response.body = content;
        if (status >= 400) {
            response.error = "HTTP status " + std::to_string(status);
            return response;
        }
        response.ok = true;
        return response;
    }

    response.error = "too many redirects: " + url;
    return response;
}

} // namespace

HttpResponse Http::request(const std::string& method, const std::string& url,
                           const std::string& body,
                           const std::string& headerLines) {
    return perform(method, url, body, headerLines);
}

HttpResponse Http::get(const std::string& url) {
    return perform("GET", url, std::string(), std::string());
}

bool Http::downloadToFile(const std::string& url, const std::string& destPath,
                          std::string& error) {
    HttpResponse response = perform("GET", url, std::string(), std::string());
    if (!response.ok) {
        error = response.error.empty() ? "download failed: " + url : response.error;
        return false;
    }
    if (!fs::writeFileBytes(destPath, response.body)) {
        error = "cannot write target file: " + destPath;
        return false;
    }
    return true;
}

#endif // _WIN32

std::string urlDecode(const std::string& value) {
    std::string out;
    out.reserve(value.size());
    for (std::size_t i = 0; i < value.size(); ++i) {
        char c = value[i];
        if (c == '+') {
            out += ' ';
        } else if (c == '%' && i + 2 < value.size()) {
            char h1 = value[i + 1];
            char h2 = value[i + 2];
            int hi = (h1 >= '0' && h1 <= '9')   ? h1 - '0'
                     : (h1 >= 'A' && h1 <= 'F') ? h1 - 'A' + 10
                     : (h1 >= 'a' && h1 <= 'f') ? h1 - 'a' + 10
                                                : -1;
            int lo = (h2 >= '0' && h2 <= '9')   ? h2 - '0'
                     : (h2 >= 'A' && h2 <= 'F') ? h2 - 'A' + 10
                     : (h2 >= 'a' && h2 <= 'f') ? h2 - 'a' + 10
                                                : -1;
            if (hi >= 0 && lo >= 0) {
                out += static_cast<char>((hi << 4) | lo);
                i += 2;
            } else {
                out += c;
            }
        } else {
            out += c;
        }
    }
    return out;
}

} // namespace apex3
