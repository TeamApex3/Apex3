#ifndef APEX3_SERVER_SCRIPT_ROUTES_H
#define APEX3_SERVER_SCRIPT_ROUTES_H

#include <memory>
#include <string>
#include <vector>

#include "interp/Value.h"

namespace apex3 {

// One `route.get("/x", fn)` registration collected while routes.apex3 runs.
// Tree callbacks are stored directly; VM callbacks are kept alive as hidden
// globals and referenced by name, so the VM GC never collects them mid-request.
struct ScriptRoute {
    std::string method;
    std::string pattern;
    std::shared_ptr<Callable> treeCallback;
    std::string vmGlobal;
};

struct ScriptRouteRegistry {
    std::vector<ScriptRoute> routes;
    bool hasFallback = false;
    std::shared_ptr<Callable> fallbackTree;
    std::string fallbackVmGlobal;
};

} // namespace apex3

#endif // APEX3_SERVER_SCRIPT_ROUTES_H
