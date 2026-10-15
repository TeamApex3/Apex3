#ifndef APEX3_SERVER_HTTPSERVER_H
#define APEX3_SERVER_HTTPSERVER_H

#include <string>

#include "config/Config.h"
#include "server/HttpRequest.h"

namespace apex3 {
namespace server {

// Adds the Server / X-Powered-By identity headers as raw HTTP lines
// ("Server: Apex3 <version>\r\nX-Powered-By: ...\r\n"). Exposed for tests.
std::string identityHeaders();

// Injects the `window.Apex3` identification script into an HTML body right
// before the first </body> (case-insensitive; appended when absent) so the
// browser devtools console can report the server name/version. Exposed for
// tests.
std::string withConsoleScript(const std::string& body);

// Minimal single-threaded HTTP/1.1 server built directly on WinSock (no
// external dependencies). Accepts one connection at a time, routes it through
// `routeRequest` and closes the connection after the response (Connection:
// close), which keeps the live dev loop simple and deterministic.
class HttpServer {
public:
    HttpServer();
    ~HttpServer();

    // Binds and listens. `port` 0 picks an ephemeral port (see `port()`).
    bool start(const std::string& host, int port, std::string& error);

    // The actually bound port (valid after start()).
    int port() const { return boundPort_; }

    // Accept-and-serve loop. Returns when stop() is called or on a fatal
    // socket error (`error` explains it).
    bool serve(const std::string& root, const Config& config, std::string& error);

    // Asks the serve loop to exit. Safe to call from another thread.
    void stop();

private:
    HttpServer(const HttpServer&);
    HttpServer& operator=(const HttpServer&);

    void handleClient(unsigned long long client, const std::string& root,
                      const Config& config);

    unsigned long long listenSocket_; // SOCKET as plain integer (header stays
                                      // free of winsock includes)
    bool listening_;
    int boundPort_;
    volatile bool running_;
};

} // namespace server
} // namespace apex3

#endif // APEX3_SERVER_HTTPSERVER_H
