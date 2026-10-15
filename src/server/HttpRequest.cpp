#include "server/HttpRequest.h"

#include <cstdlib>

#include "common/Http.h"

namespace apex3 {
namespace server {

namespace {

std::string trim(const std::string& value) {
    std::size_t begin = 0;
    while (begin < value.size() &&
           (value[begin] == ' ' || value[begin] == '\t')) {
        ++begin;
    }
    std::size_t end = value.size();
    while (end > begin && (value[end - 1] == ' ' || value[end - 1] == '\t' ||
                           value[end - 1] == '\r' || value[end - 1] == '\n')) {
        --end;
    }
    return value.substr(begin, end - begin);
}

std::string upperAscii(const std::string& value) {
    std::string out = value;
    for (std::size_t i = 0; i < out.size(); ++i) {
        if (out[i] >= 'a' && out[i] <= 'z') out[i] = static_cast<char>(out[i] - 32);
    }
    return out;
}

} // namespace

std::string HttpRequest::header(const std::string& name) const {
    std::string wanted = upperAscii(name);
    for (std::size_t i = 0; i < headers.size(); ++i) {
        if (upperAscii(headers[i].first) == wanted) return headers[i].second;
    }
    return std::string();
}

bool parseHttpRequest(const std::string& raw, HttpRequest& out, std::string& error) {
    std::size_t headerEnd = raw.find("\r\n\r\n");
    if (headerEnd == std::string::npos) {
        error = "incomplete request headers";
        return false;
    }

    std::string head = raw.substr(0, headerEnd);
    std::size_t firstEnd = head.find("\r\n");
    std::string requestLine = head.substr(0, firstEnd);

    std::size_t sp1 = requestLine.find(' ');
    std::size_t sp2 = sp1 == std::string::npos ? std::string::npos
                                               : requestLine.find(' ', sp1 + 1);
    if (sp1 == std::string::npos || sp2 == std::string::npos) {
        error = "malformed request line";
        return false;
    }
    out.method = upperAscii(requestLine.substr(0, sp1));
    out.target = requestLine.substr(sp1 + 1, sp2 - sp1 - 1);
    out.version = requestLine.substr(sp2 + 1);
    if (out.version.find("HTTP/") != 0) {
        error = "unsupported protocol: " + out.version;
        return false;
    }

    std::string path = out.target;
    std::size_t question = path.find('?');
    if (question != std::string::npos) {
        out.query = path.substr(question + 1);
        path = path.substr(0, question);
    }
    out.path = urlDecode(path);

    out.headers.clear();
    std::size_t pos = firstEnd == std::string::npos ? head.size() : firstEnd + 2;
    while (pos < head.size()) {
        std::size_t lineEnd = head.find("\r\n", pos);
        std::string line = head.substr(
            pos, lineEnd == std::string::npos ? std::string::npos : lineEnd - pos);
        std::size_t colon = line.find(':');
        if (colon != std::string::npos) {
            out.headers.push_back(std::make_pair(trim(line.substr(0, colon)),
                                                 trim(line.substr(colon + 1))));
        }
        if (lineEnd == std::string::npos) break;
        pos = lineEnd + 2;
    }

    out.body = raw.substr(headerEnd + 4);
    return true;
}

const char* statusText(int status) {
    switch (status) {
    case 200: return "OK";
    case 201: return "Created";
    case 204: return "No Content";
    case 301: return "Moved Permanently";
    case 302: return "Found";
    case 304: return "Not Modified";
    case 400: return "Bad Request";
    case 401: return "Unauthorized";
    case 403: return "Forbidden";
    case 404: return "Not Found";
    case 405: return "Method Not Allowed";
    case 413: return "Payload Too Large";
    case 500: return "Internal Server Error";
    case 503: return "Service Unavailable";
    default: return "Status";
    }
}

} // namespace server
} // namespace apex3
