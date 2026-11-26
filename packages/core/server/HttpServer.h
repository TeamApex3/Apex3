#ifndef APEX3_SERVER_HTTPSERVER_H
#define APEX3_SERVER_HTTPSERVER_H

#include <atomic>
#include <condition_variable>
#include <fstream>
#include <map>
#include <mutex>
#include <queue>
#include <string>
#include <thread>
#include <vector>

#include "config/Config.h"
#include "server/HttpRequest.h"
#include "server/Security.h"

namespace apex3 {
namespace server {

// Adds the Server / X-Powered-By identity headers as raw HTTP lines
// ("Server: Apex3 <version>\r\nX-Powered-By: ...\r\n"). Exposed for tests.
// With `enabled = false` nothing is emitted (`<server identity="off"/>`).
std::string identityHeaders(bool enabled = true);

// Injects the `window.Apex3` identification script into an HTML body right
// before the first </body> (case-insensitive; appended when absent) so the
// browser devtools console can report the server name/version. Exposed for
// tests.
std::string withConsoleScript(const std::string& body);

// gzip-compresses `body` with miniz. Returns false when the payload does not
// shrink (the caller then sends the original). Exposed for tests.
bool gzipEncode(const std::string& body, std::string& out);

// True for the content types that compress well (text, json, xml, svg, js).
bool isCompressible(const std::string& contentType);

// Applies everything that depends on the request: console script injection,
// ETag/304 (Router already sets it for cache-safe responses), gzip and the
// security/identity headers. Kept free of sockets so it is unit-testable.
ServerResponse finalizeResponse(const ServerResponse& response,
                                const HttpRequest& request,
                                const Config& config);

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

    // Enables server-side TLS (Faz 19). Must be called before start() or
    // passed via startTls(). Returns false if the cert/key cannot be loaded.
    bool startTls(const std::string& host, int port, const std::string& certFile,
                  const std::string& keyFile, std::string& error);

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
    void watchRoot(const std::string& root);
    void writeAccessLog(const std::string& client, const HttpRequest& request,
                        int status, std::size_t bytes, long long millis,
                        const Config& config);

    unsigned long long listenSocket_; // SOCKET as plain integer (header stays
                                      // free of winsock includes)
    bool listening_;
    int boundPort_;
    std::atomic<bool> running_;

    bool tlsEnabled_;
    void* tlsCtx_;
    std::string tlsCert_;
    std::string tlsKey_;

    int workerCount_;
    std::vector<std::thread> workers_;
    std::queue<unsigned long long> clientQueue_;
    std::mutex queueMutex_;
    std::condition_variable queueCv_;
    bool stopWorkers_;
    std::atomic<bool> stopWatcher_;
    std::thread watcher_;

    RateLimiter rateLimiter_;
    std::mutex rateMutex_;
    std::ofstream logStream_;
    std::mutex logMutex_;
};

} // namespace server
} // namespace apex3

#endif // APEX3_SERVER_HTTPSERVER_H
