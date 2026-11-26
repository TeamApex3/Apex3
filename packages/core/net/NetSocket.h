#ifndef APEX3_NET_NETSOCKET_H
#define APEX3_NET_NETSOCKET_H

#include <cstddef>
#include <string>

namespace apex3 {
namespace net {

// Common socket layer (Faz 18): both `apex3 serve` server and the future
// shared HTTP client use the same interface. Windows uses WinSock behind
// the scenes, POSIX uses BSD sockets; differences are isolated in this file.

#ifdef _WIN32
typedef unsigned long long Handle;
const Handle kInvalid = static_cast<Handle>(~0ULL); // INVALID_SOCKET
#else
typedef int Handle;
const Handle kInvalid = -1;
#endif

// WSAStartup on Windows; no-op on other platforms. Can be called multiple
// times; `error` is filled on first failure.
bool initialize(std::string& error);

// Sets up a listening TCP socket. `port` 0 lets the OS pick a free port
// and returns it via `boundPort`.
Handle listenTcp(const std::string& host, int port, int& boundPort,
                 std::string& error);

// Waits for readability for `timeoutMs`; returns true if data is available,
// false on timeout (so the loop can check `stop()` every 250ms).
bool waitReadable(Handle handle, int timeoutMs);

// Accepts a new connection; returns kInvalid on failure.
Handle accept(Handle listener, std::string& error);

// Connects a (client) TCP socket; returns kInvalid and `error` on failure.
Handle connectTcp(const std::string& host, int port, std::string& error);

// Peer's IP address (IPv4 dotted quad; empty if unavailable).
std::string peerAddress(Handle handle);

// Last network error code (WSAGetLastError on Windows, errno on POSIX).
int lastError();

// Receive timeout (milliseconds); zero means no wait.
void setReceiveTimeout(Handle handle, int milliseconds);

// Sends all data; returns false if the connection is lost.
bool sendAll(Handle handle, const char* data, std::size_t length);

// Reads into buffer: >0 bytes read, 0 connection closed, <0 error.
int receive(Handle handle, char* buffer, int capacity);

// Closes and invalidates; safe to call repeatedly.
void closeHandle(Handle handle);

} // namespace net
} // namespace apex3

#endif // APEX3_NET_NETSOCKET_H
