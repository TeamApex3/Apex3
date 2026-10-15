#ifndef APEX3_SERVER_HTTPREQUEST_H
#define APEX3_SERVER_HTTPREQUEST_H

#include <string>
#include <utility>
#include <vector>

namespace apex3 {
namespace server {

// A parsed HTTP/1.x request.
struct HttpRequest {
    std::string method;  // upper-case: "GET", "POST", ...
    std::string target;  // raw request target as sent, e.g. "/a?b=1"
    std::string path;    // percent-decoded path without the query
    std::string query;   // raw query string (no leading '?')
    std::string version; // "HTTP/1.1"
    std::vector<std::pair<std::string, std::string> > headers;
    std::string body;

    // Case-insensitive header lookup; empty string when absent.
    std::string header(const std::string& name) const;
};

// The response the router produces; HttpServer serializes it.
struct ServerResponse {
    int status = 200;
    std::vector<std::pair<std::string, std::string> > headers;
    std::string body;
    bool head = false; // HEAD requests: headers only
};

// Parses a raw HTTP request ("GET /x?q=1 HTTP/1.1\r\nHost: h\r\n\r\nbody").
// Returns false and explains the problem in `error` for malformed input.
bool parseHttpRequest(const std::string& raw, HttpRequest& out, std::string& error);

// Standard reason phrase for a status code.
const char* statusText(int status);

} // namespace server
} // namespace apex3

#endif // APEX3_SERVER_HTTPREQUEST_H
