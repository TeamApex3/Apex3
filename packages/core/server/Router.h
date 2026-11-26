#ifndef APEX3_SERVER_ROUTER_H
#define APEX3_SERVER_ROUTER_H

#include <string>

#include "config/Config.h"
#include "server/HttpRequest.h"

namespace apex3 {
namespace server {

// Maps an incoming request to a response.
//
// - `.apex3`/`.apx3` files are rendered through the interpreter (hot reload:
//   files are re-read on every request, so edits show up immediately).
// - other files are served as static content.
// - runtime/parse errors produce the error layer: `errors mode="report"`
//   returns the partial output plus an auto-refreshing overlay; `throw`
//   returns a 500 error page. The server itself never dies.
// - the nearest `config.xml` from the requested file up to the root is merged
//   over the project config (`.htaccess` style); only a safe subset of keys
//   may be inherited (see nearestConfig below).
// - denied paths (config.xml, dotfiles, backups, databases, ...) answer 404
//   and the resolution is anchored with the on-disk canonical path so a
//   junction / symlink cannot point outside the served root.
// - `clientAddress` gates the error detail (`errors detail="local|always|never"`)
//   and is empty for offline runs, which keeps full diagnostics.
ServerResponse routeRequest(const std::string& root, const Config& projectConfig,
                            const HttpRequest& request,
                            const std::string& clientAddress = std::string());

// Runs `ws.apex3` from the served root for one incoming WebSocket text frame.
// The script registers `ws.on("message", fn)` handlers; they are then fired with
// `(handle, text)` via `ws.emit`. A fresh engine is used per frame (same hot
// reload / isolation model as HTTP routing). Returns the callback output (or
// the first diagnostic message on failure). No work is done when the file is
// absent, so the common live-reload-only setup stays allocation-free here.
std::string dispatchScriptWebSocketMessage(const std::string& root,
                                           const Config& projectConfig,
                                           long long handle,
                                           const std::string& text);

} // namespace server
} // namespace apex3

#endif // APEX3_SERVER_ROUTER_H
