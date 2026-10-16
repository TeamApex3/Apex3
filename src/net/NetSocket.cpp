#include "net/NetSocket.h"

#include <cstring>
#include <sstream>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <errno.h>
#include <netdb.h>
#include <netinet/in.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/types.h>
#include <unistd.h>
#endif

namespace apex3 {
namespace net {

namespace {

bool isAnyHost(const std::string& host) {
    return host.empty() || host == "0.0.0.0" || host == "*" || host == "::";
}

int socketError() {
#ifdef _WIN32
    return WSAGetLastError();
#else
    return errno;
#endif
}

#ifdef _WIN32
// WinSock `INVALID_SOCKET` değeri 32-bit derlemede dört bayttır (0xFFFFFFFF),
// Handle ise sekiz bayt. OS'ten gelen değer böylece `kInvalid`'a birebir
// eşlenir; aksi halde 32-bit Windows'ta "geçersiz soket" fark edilmez.
Handle fromNative(SOCKET s) {
    return s == INVALID_SOCKET ? kInvalid : static_cast<Handle>(s);
}
#endif

} // namespace

bool initialize(std::string& error) {
#ifdef _WIN32
    static bool done = false;
    if (done) return true;
    WSADATA data;
    if (WSAStartup(MAKEWORD(2, 2), &data) != 0) {
        error = "WSAStartup failed";
        return false;
    }
    done = true;
#else
    (void)error;  // POSIX'te baslatilacak bir sey yoktur
#endif
    return true;
}

Handle listenTcp(const std::string& host, int port, int& boundPort,
                 std::string& error) {
    if (!initialize(error)) return kInvalid;

    // getaddrinfo hem çözümleme hem de bağlantı kurma yolunu tek başına
    // taşır; `gethostbyname`/`inet_addr` her iki platformda da artık
    // kullanımdan kalkmakta ve POSIX'te uyarılara yol açıyor.
    struct addrinfo hints;
    std::memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_protocol = IPPROTO_TCP;
    hints.ai_flags = AI_PASSIVE;

    std::ostringstream portText;
    portText << port;
    struct addrinfo* list = NULL;
    const char* node = isAnyHost(host) ? NULL : host.c_str();
    if (::getaddrinfo(node, portText.str().c_str(), &hints, &list) != 0 ||
        list == NULL) {
        error = "cannot resolve host '" + host + "'";
        return kInvalid;
    }

    Handle bound = kInvalid;
    for (struct addrinfo* entry = list; entry != NULL && bound == kInvalid;
         entry = entry->ai_next) {
#ifdef _WIN32
        SOCKET raw = ::socket(entry->ai_family, entry->ai_socktype,
                              entry->ai_protocol);
        if (raw == INVALID_SOCKET) continue;
        Handle candidate = static_cast<Handle>(raw);
#else
        int raw = ::socket(entry->ai_family, entry->ai_socktype,
                           entry->ai_protocol);
        if (raw < 0) continue;
        Handle candidate = raw;
#endif
        int reuse = 1;
        ::setsockopt(candidate, SOL_SOCKET, SO_REUSEADDR,
                     reinterpret_cast<const char*>(&reuse), sizeof(reuse));
        if (::bind(candidate, entry->ai_addr,
                   static_cast<int>(entry->ai_addrlen)) != 0) {
            closeHandle(candidate);
            continue;
        }
        if (::listen(candidate, 16) != 0) {
            closeHandle(candidate);
            continue;
        }
        bound = candidate;
    }
    ::freeaddrinfo(list);

    if (bound == kInvalid) {
        error = "bind() failed (" + std::to_string(socketError()) + ")";
        return kInvalid;
    }

    struct sockaddr_in address;
    std::memset(&address, 0, sizeof(address));
#ifdef _WIN32
    int length = sizeof(address);
#else
    socklen_t length = sizeof(address);
#endif
    if (::getsockname(bound, reinterpret_cast<struct sockaddr*>(&address),
                      &length) == 0) {
        boundPort = static_cast<int>(ntohs(address.sin_port));
    } else {
        boundPort = port;
    }
    return bound;
}

bool waitReadable(Handle handle, int timeoutMs) {
    if (handle == kInvalid) return false;

    fd_set set;
    FD_ZERO(&set);
    FD_SET(handle, &set);

    struct timeval timeout;
    timeout.tv_sec = timeoutMs / 1000;
    timeout.tv_usec = (timeoutMs % 1000) * 1000;

#ifdef _WIN32
    // Windows select()'te ilk argüman yok sayılmaz.
    int rc = ::select(0, &set, NULL, NULL, &timeout);
#else
    int rc = ::select(handle + 1, &set, NULL, NULL, &timeout);
#endif
    return rc > 0;
}

Handle connectTcp(const std::string& host, int port, std::string& error) {
    if (!initialize(error)) return kInvalid;

    struct addrinfo hints;
    std::memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_protocol = IPPROTO_TCP;

    std::ostringstream portText;
    portText << port;
    struct addrinfo* list = NULL;
    if (::getaddrinfo(host.c_str(), portText.str().c_str(), &hints, &list) != 0 ||
        list == NULL) {
        error = "cannot resolve host '" + host + "'";
        return kInvalid;
    }

    Handle connected = kInvalid;
    for (struct addrinfo* entry = list; entry != NULL && connected == kInvalid;
         entry = entry->ai_next) {
#ifdef _WIN32
        SOCKET raw = ::socket(entry->ai_family, entry->ai_socktype,
                              entry->ai_protocol);
        if (raw == INVALID_SOCKET) continue;
        Handle candidate = static_cast<Handle>(raw);
#else
        int raw = ::socket(entry->ai_family, entry->ai_socktype,
                           entry->ai_protocol);
        if (raw < 0) continue;
        Handle candidate = raw;
#endif
        if (::connect(candidate, entry->ai_addr,
                      static_cast<int>(entry->ai_addrlen)) == 0) {
            connected = candidate;
            continue;
        }
        closeHandle(candidate);
    }
    ::freeaddrinfo(list);

    if (connected == kInvalid) {
        error = "connect() failed (" + std::to_string(socketError()) + ")";
    }
    return connected;
}

Handle accept(Handle listener, std::string& error) {
    if (listener == kInvalid) return kInvalid;
#ifdef _WIN32
    Handle client = fromNative(::accept(listener, NULL, NULL));
#else
    Handle client = ::accept(listener, NULL, NULL);
#endif
    if (client == kInvalid) {
        error = "accept() failed (" + std::to_string(socketError()) + ")";
    }
    return client;
}

std::string peerAddress(Handle handle) {
    if (handle == kInvalid) return std::string();

    struct sockaddr_in address;
    std::memset(&address, 0, sizeof(address));
#ifdef _WIN32
    int length = sizeof(address);
#else
    socklen_t length = sizeof(address);
#endif
    if (::getpeername(handle, reinterpret_cast<struct sockaddr*>(&address),
                      &length) != 0) {
        return std::string();
    }
    char buffer[INET_ADDRSTRLEN];
    if (::inet_ntop(AF_INET, &address.sin_addr, buffer, sizeof(buffer)) == NULL) {
        return std::string();
    }
    return std::string(buffer);
}

int lastError() {
    return socketError();
}

void setReceiveTimeout(Handle handle, int milliseconds) {
    if (handle == kInvalid) return;
    if (milliseconds < 0) milliseconds = 0;
#ifdef _WIN32
    DWORD value = static_cast<DWORD>(milliseconds);
    ::setsockopt(handle, SOL_SOCKET, SO_RCVTIMEO,
                 reinterpret_cast<const char*>(&value), sizeof(value));
#else
    struct timeval value;
    value.tv_sec = milliseconds / 1000;
    value.tv_usec = (milliseconds % 1000) * 1000;
    ::setsockopt(handle, SOL_SOCKET, SO_RCVTIMEO, &value, sizeof(value));
#endif
}

bool sendAll(Handle handle, const char* data, std::size_t length) {
    std::size_t sent = 0;
    while (sent < length) {
        int chunk = static_cast<int>(length - sent);
        int n = static_cast<int>(::send(handle, data + sent, chunk, 0));
        if (n <= 0) return false;
        sent += static_cast<std::size_t>(n);
    }
    return true;
}

int receive(Handle handle, char* buffer, int capacity) {
    if (handle == kInvalid || capacity <= 0) return -1;
    return static_cast<int>(::recv(handle, buffer, capacity, 0));
}

void closeHandle(Handle handle) {
    if (handle == kInvalid) return;
#ifdef _WIN32
    ::closesocket(static_cast<SOCKET>(handle));
#else
    ::close(handle);
#endif
}

} // namespace net
} // namespace apex3
