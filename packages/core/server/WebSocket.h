#ifndef APEX3_SERVER_WEBSOCKET_H
#define APEX3_SERVER_WEBSOCKET_H

#include "net/NetSocket.h"

#include <string>
#include <vector>

namespace apex3 {
namespace server {
namespace ws {

// Script-visible, opaque 1-based connection handles. They intentionally do
// not expose the platform socket type (or the TLS pointer) to templates.
long long addClient(net::Handle socket, void* ssl);
void removeClient(net::Handle socket);
bool send(long long handle, const std::string& text);
int broadcast(const std::string& text);
std::vector<long long> clients();

// Room membership. Handles are the same opaque ids returned by clients().
bool joinRoom(long long handle, const std::string& room);
bool leaveRoom(long long handle, const std::string& room);
std::vector<long long> room(const std::string& name);
// Sends a WebSocket close frame, drops all room memberships and removes the
// client from the hub. Returns false for an unknown handle.
bool disconnect(long long handle);

} // namespace ws
} // namespace server
} // namespace apex3

#endif
