#ifndef APEX3_COMMON_PROC_H
#define APEX3_COMMON_PROC_H

#include <atomic>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace apex3 {
namespace process {

// Execution policy. Off => API calls fail; Argv => no shell; Shell => explicit
// shell command (opt-in via config.xml or sys.shell()).
enum class Mode { Off, Argv, Shell };

struct Options {
    std::string cwd;
    std::vector<std::pair<std::string, std::string> > env;
    int timeoutMs = 5000;
    std::size_t maxOutput = 1024 * 1024;
    std::string input;
    // Set by spawn() so cancel() can terminate a running child.
    std::shared_ptr<std::atomic<bool> > cancel;

    // Security hardening (driven by <security env="clean" kill-tree="on"
    // exec-log="on"/>). cleanEnv keeps only a minimal, non-secret environment;
    // killTree terminates descendants as well as the direct child.
    bool cleanEnv = false;
    bool killTree = true;
    bool audit = false;
};

struct Result {
    int code = -1;
    std::string out;
    std::string err;
    bool started = false;
    bool timedOut = false;
    std::string error;
};

// Runs argv[0] with argv arguments. When `shell` is true, argv must contain a
// single command string which is passed to the platform shell.
Result run(const std::vector<std::string>& argv, const Options& options,
           bool shell);

// Starts a child on a background thread and returns an opaque handle id.
// wait() blocks until the child exits and consumes the handle; cancel()
// requests immediate termination. All three are safe to call from either
// engine and both platforms.
int spawn(const std::vector<std::string>& argv, const Options& options,
          bool shell);
bool wait(int id, Result& result);
bool cancel(int id);

// Prints a human-readable policy error used by both engines.
std::string policyError(Mode mode);

// Checks an optional allowlist against the first program token.
bool allowed(const std::string& program,
             const std::vector<std::string>& allowlist);

// True for variable names that must never reach a child in `env="clean"` mode
// (SECRET/TOKEN/PASSWORD/KEY/...). Exposed for tests and audit output.
bool isSensitiveEnvKey(const std::string& key);

// One-line, secret-free audit record: no environment or argument values are
// printed, only the program basename, mode, result and duration.
std::string formatExecAudit(const std::vector<std::string>& argv, bool shell,
                            const Result& result, long long elapsedMs);

} // namespace process
} // namespace apex3

#endif // APEX3_COMMON_PROC_H
