#ifndef APEX3_INTERP_IMPORTRESOLVER_H
#define APEX3_INTERP_IMPORTRESOLVER_H

#include <string>

#include "config/Config.h"
#include "interp/Interpreter.h"

namespace apex3 {

// Builds the `import "..."` resolver used by `apex3 run` and the HTTP server.
//
// Relative paths resolve against the directory of the entry file (with
// ".apx3"/".apex3" appended when no extension is given). "@scope/name" resolves
// against the local then the global package store, looking for index.apx3 /
// main.apx3 / <name>.apx3 / index.apex3 entries.
ImportResolver makeImportResolver(const Config& config, const std::string& entryFile);

} // namespace apex3

#endif // APEX3_INTERP_IMPORTRESOLVER_H
