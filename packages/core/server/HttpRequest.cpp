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

// Parses application/x-www-form-urlencoded body.
void parseUrlEncoded(const std::string& body,
                    std::vector<std::pair<std::string, std::string> >& out) {
    std::size_t pos = 0;
    while (pos < body.size()) {
        std::size_t amp = body.find('&', pos);
        std::string pair = body.substr(pos, amp == std::string::npos
                                                ? std::string::npos
                                                : amp - pos);
        std::size_t eq = pair.find('=');
        if (eq != std::string::npos) {
            out.push_back(std::make_pair(urlDecode(pair.substr(0, eq)),
                                         urlDecode(pair.substr(eq + 1))));
        } else if (!pair.empty()) {
            out.push_back(std::make_pair(urlDecode(pair), std::string()));
        }
        if (amp == std::string::npos) break;
        pos = amp + 1;
    }
}

// Parses multipart/form-data body.
void parseMultipart(const std::string& body, const std::string& boundary,
                    std::vector<std::pair<std::string, std::string> >& form,
                    std::vector<HttpUpload>& files) {
    if (boundary.empty()) return;
    std::string delim = "--" + boundary;
    std::size_t pos = 0;
    // Find the first boundary.
    std::size_t start = body.find(delim);
    if (start == std::string::npos) return;
    pos = start + delim.size();
    for (;;) {
        // Skip CRLF
        if (pos + 2 <= body.size() && body[pos] == '\r' && body[pos + 1] == '\n')
            pos += 2;
        else if (pos < body.size() && body[pos] == '\n') ++pos;
        // Son boundary (--boundary--)?
        if (pos + 2 <= body.size() && body[pos] == '-' && body[pos + 1] == '-') break;
        std::size_t next = body.find(delim, pos);
        if (next == std::string::npos) break;
        // Part: pos .. next-2 (CRLF before boundary)
        std::string part = body.substr(pos, next - pos);
        // Part headers / body split
        std::size_t hdrEnd = part.find("\r\n\r\n");
        std::size_t sep = 4;
        if (hdrEnd == std::string::npos) {
            hdrEnd = part.find("\n\n");
            sep = 2;
        }
        if (hdrEnd == std::string::npos) { pos = next + delim.size(); continue; }
        std::string headers = part.substr(0, hdrEnd);
        std::string content = part.substr(hdrEnd + sep);
        // Trim trailing CRLF
        if (content.size() >= 2 && content[content.size() - 2] == '\r' &&
            content[content.size() - 1] == '\n') {
            content.resize(content.size() - 2);
        } else if (!content.empty() && content[content.size() - 1] == '\n') {
            content.resize(content.size() - 1);
        }

        // Content-Disposition parse
        std::string name, filename, contentType;
        std::size_t cd = headers.find("Content-Disposition");
        if (cd == std::string::npos) cd = headers.find("content-disposition");
        if (cd != std::string::npos) {
            std::size_t lineEnd = headers.find("\r\n", cd);
            std::string line = headers.substr(cd, lineEnd == std::string::npos
                                                     ? std::string::npos
                                                     : lineEnd - cd);
            std::size_t npos = line.find("name=\"");
            if (npos != std::string::npos) {
                npos += 6;
                std::size_t ne = line.find('"', npos);
                if (ne != std::string::npos) name = line.substr(npos, ne - npos);
            }
            std::size_t fpos = line.find("filename=\"");
            if (fpos != std::string::npos) {
                fpos += 10;
                std::size_t fe = line.find('"', fpos);
                if (fe != std::string::npos) filename = line.substr(fpos, fe - fpos);
            }
        }
        std::size_t ct = headers.find("Content-Type");
        if (ct == std::string::npos) ct = headers.find("content-type");
        if (ct != std::string::npos) {
            std::size_t lineEnd = headers.find("\r\n", ct);
            std::string line = headers.substr(ct, lineEnd == std::string::npos
                                                     ? std::string::npos
                                                     : lineEnd - ct);
            std::size_t colon = line.find(':');
            if (colon != std::string::npos) {
                contentType = trim(line.substr(colon + 1));
            }
        }

        if (filename.empty()) {
            form.push_back(std::make_pair(name, content));
        } else {
            HttpUpload up;
            up.name = name;
            up.filename = filename;
            up.contentType = contentType;
            up.data = content;
            files.push_back(up);
        }

        pos = next + delim.size();
    }
}

} // namespace

std::string HttpRequest::header(const std::string& name) const {
    std::string wanted = upperAscii(name);
    for (std::size_t i = 0; i < headers.size(); ++i) {
        if (upperAscii(headers[i].first) == wanted) return headers[i].second;
    }
    return std::string();
}

std::string HttpRequest::formValue(const std::string& name) const {
    for (std::size_t i = 0; i < form.size(); ++i) {
        if (form[i].first == name) return form[i].second;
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

    std::string contentType = out.header("Content-Type");
    std::string lowerCt = upperAscii(contentType);
    if (lowerCt.find("APPLICATION/X-WWW-FORM-URLENCODED") != std::string::npos) {
        parseUrlEncoded(out.body, out.form);
    } else if (lowerCt.find("MULTIPART/FORM-DATA") != std::string::npos) {
        // Extract boundary parameter
        std::string boundary;
        std::size_t bpos = contentType.find("boundary=");
        if (bpos != std::string::npos) {
            bpos += 9;
            if (bpos < contentType.size() && (contentType[bpos] == '"' )) {
                ++bpos;
                std::size_t be = contentType.find('"', bpos);
                boundary = contentType.substr(bpos, be == std::string::npos
                                                       ? std::string::npos
                                                       : be - bpos);
            } else {
                std::size_t be = contentType.find(';', bpos);
                boundary = contentType.substr(bpos, be == std::string::npos
                                                       ? std::string::npos
                                                       : be - bpos);
                // Trim trailing whitespace
                while (!boundary.empty() && boundary[boundary.size() - 1] == ' ')
                    boundary.resize(boundary.size() - 1);
            }
        }
        parseMultipart(out.body, boundary, out.form, out.files);
    }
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
    case 408: return "Request Timeout";
    case 413: return "Payload Too Large";
    case 414: return "URI Too Long";
    case 431: return "Request Header Fields Too Large";
    case 500: return "Internal Server Error";
    case 503: return "Service Unavailable";
    default: return "Status";
    }
}

} // namespace server
} // namespace apex3
