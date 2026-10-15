#include "common/Http.h"

#include <cstdio>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <wininet.h>

#include "common/Fs.h"

namespace apex3 {

namespace {

const char* kUserAgent = "Apex3-PackageManager/0.1";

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

} // namespace

HttpResponse Http::get(const std::string& url) {
    HttpResponse response;

    InternetHandle internet(InternetOpenA(kUserAgent, INTERNET_OPEN_TYPE_PRECONFIG,
                                          0, 0, 0));
    if (!internet.valid()) {
        response.error = lastErrorMessage("InternetOpen basarisiz");
        return response;
    }

    DWORD timeout = 30000;
    InternetSetOptionA(internet.get(), INTERNET_OPTION_CONNECT_TIMEOUT, &timeout, sizeof(timeout));
    InternetSetOptionA(internet.get(), INTERNET_OPTION_RECEIVE_TIMEOUT, &timeout, sizeof(timeout));

    DWORD flags = INTERNET_FLAG_RELOAD | INTERNET_FLAG_NO_CACHE_WRITE |
                  INTERNET_FLAG_PRAGMA_NOCACHE;
    InternetHandle request(InternetOpenUrlA(internet.get(), url.c_str(), 0, 0, flags, 0));
    if (!request.valid()) {
        response.error = lastErrorMessage("cannot open URL: " + url);
        return response;
    }

    response.status = queryStatus(request.get());
    if (response.status >= 400) {
        response.error = "HTTP durum " + std::to_string(response.status);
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
        error = lastErrorMessage("InternetOpen basarisiz");
        return false;
    }

    DWORD timeout = 60000;
    InternetSetOptionA(internet.get(), INTERNET_OPTION_CONNECT_TIMEOUT, &timeout, sizeof(timeout));
    InternetSetOptionA(internet.get(), INTERNET_OPTION_RECEIVE_TIMEOUT, &timeout, sizeof(timeout));

    DWORD flags = INTERNET_FLAG_RELOAD | INTERNET_FLAG_NO_CACHE_WRITE |
                  INTERNET_FLAG_PRAGMA_NOCACHE;
    InternetHandle request(InternetOpenUrlA(internet.get(), url.c_str(), 0, 0, flags, 0));
    if (!request.valid()) {
        error = lastErrorMessage("cannot open URL: " + url);
        return false;
    }

    int status = queryStatus(request.get());
    if (status >= 400) {
        error = "HTTP durum " + std::to_string(status);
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
