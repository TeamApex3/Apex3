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
//   over the project config (`.htaccess` style).
ServerResponse routeRequest(const std::string& root, const Config& projectConfig,
                            const HttpRequest& request);

} // namespace server
} // namespace apex3

#endif // APEX3_SERVER_ROUTER_H
