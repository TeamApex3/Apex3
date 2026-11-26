#include "common/Proc.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <future>
#include <iostream>
#include <mutex>
#include <unordered_map>

#ifdef _WIN32
#include <windows.h>
#else
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

#ifndef _WIN32
extern char** environ; // provided by libc; used for env="clean" filtering
#endif

namespace apex3 {
namespace process {

namespace {

std::string baseName(const std::string& path) {
    std::size_t pos = path.find_last_of("\\/");
    return pos == std::string::npos ? path : path.substr(pos + 1);
}

std::string lower(const std::string& value) {
    std::string out = value;
    for (std::size_t i = 0; i < out.size(); ++i) {
        if (out[i] >= 'A' && out[i] <= 'Z')
            out[i] = static_cast<char>(out[i] + 32);
    }
    return out;
}

// `env="clean"` keeps the variables a child needs to find its runtime and
// temporary directory, but never credentials. Everything else is dropped.
bool isSafeEnvKey(const std::string& key) {
    static const char* safeKeys[] = {
        "path", "pathext", "systemroot", "windir", "comspec", "temp", "tmp",
        "tmpdir", "home", "userprofile", "shell", "pwd", "lang", "lc_all",
        "lang", "number_of_processors", "processor_architecture", "os",
        "processor_identifier", NULL
    };
    std::string wanted = lower(key);
    for (int i = 0; safeKeys[i] != NULL; ++i) {
        if (wanted == safeKeys[i]) return true;
    }
    return false;
}

std::string auditProgram(const std::vector<std::string>& argv, bool shell) {
    if (argv.empty()) return std::string("<empty>");
    if (!shell) return baseName(argv[0]);
    // Shell commands may contain secrets in their text; audit only the first
    // token so a password on the command line never reaches a log file.
    std::string command = argv[0];
    std::size_t end = command.find_first_of(" \t\r\n");
    if (end != std::string::npos) command.resize(end);
    return baseName(command);
}

void appendCapped(std::string& target, const char* data, std::size_t length,
                  std::size_t cap) {
    if (target.size() >= cap) return;
    std::size_t room = cap - target.size();
    target.append(data, length < room ? length : room);
}

#ifdef _WIN32

std::string quoteArg(const std::string& arg) {
    if (!arg.empty() && arg.find_first_of(" \t\"") == std::string::npos)
        return arg;
    std::string out = "\"";
    for (std::size_t i = 0; i < arg.size(); ++i) {
        if (arg[i] == '"') out += '\\';
        out += arg[i];
    }
    out += '"';
    return out;
}

std::string buildCommandLine(const std::vector<std::string>& argv, bool shell) {
    if (shell) {
        std::string command = argv.empty() ? std::string() : argv[0];
        return "cmd.exe /C " + command;
    }
    std::string line;
    for (std::size_t i = 0; i < argv.size(); ++i) {
        if (i) line += ' ';
        line += quoteArg(argv[i]);
    }
    return line;
}

std::string buildEnvironment(
    const std::vector<std::pair<std::string, std::string> >& extra,
    bool cleanEnv) {
    std::string block;
    char* current = GetEnvironmentStringsA();
    if (current && !cleanEnv) {
        char* p = current;
        while (*p) {
            std::string entry(p);
            bool overridden = false;
            std::size_t eq = entry.find('=');
            if (eq != std::string::npos) {
                std::string key = lower(entry.substr(0, eq));
                for (std::size_t i = 0; i < extra.size(); ++i) {
                    if (lower(extra[i].first) == key) { overridden = true; break; }
                }
            }
            if (!overridden) { block += entry; block += '\0'; }
            p += entry.size() + 1;
        }
    }
    if (current && cleanEnv) {
        char* p = current;
        while (*p) {
            std::string entry(p);
            std::size_t eq = entry.find('=');
            if (eq != std::string::npos && eq > 0 &&
                isSafeEnvKey(entry.substr(0, eq))) {
                block += entry;
                block += '\0';
            }
            p += entry.size() + 1;
        }
    }
    if (current) FreeEnvironmentStringsA(current);
    for (std::size_t i = 0; i < extra.size(); ++i) {
        block += extra[i].first + "=" + extra[i].second;
        block += '\0';
    }
    block += '\0';
    return block;
}

void drainPipe(HANDLE handle, std::string& output, std::size_t cap) {
    for (;;) {
        DWORD available = 0;
        if (!PeekNamedPipe(handle, NULL, 0, NULL, &available, NULL)) break;
        if (!available) break;
        DWORD read = 0;
        char buffer[4096];
        DWORD want = available < sizeof(buffer) ? available : sizeof(buffer);
        if (!ReadFile(handle, buffer, want, &read, NULL) || !read) break;
        appendCapped(output, buffer, read, cap);
    }
}

#else

char** buildArgv(const std::vector<std::string>& argv, bool shell) {
    std::vector<std::string> values;
    if (shell) {
        values.push_back("/bin/sh");
        values.push_back("-c");
        values.push_back(argv.empty() ? std::string() : argv[0]);
    } else {
        values = argv;
    }
    char** result = new char*[values.size() + 1];
    for (std::size_t i = 0; i < values.size(); ++i) {
        result[i] = new char[values[i].size() + 1];
        std::memcpy(result[i], values[i].c_str(), values[i].size() + 1);
    }
    result[values.size()] = NULL;
    return result;
}

void freeArgv(char** argv) {
    if (!argv) return;
    for (std::size_t i = 0; argv[i]; ++i) delete[] argv[i];
    delete[] argv;
}

#endif

} // namespace

std::string policyError(Mode mode) {
    if (mode == Mode::Off)
        return "process execution is disabled (set <security exec=\"argv|shell\"> "
               "in config.xml)";
    return "process execution requires an argv array (use sys.shell() for shell commands)";
}

bool allowed(const std::string& program,
             const std::vector<std::string>& allowlist) {
    if (allowlist.empty()) return true;
    std::string name = lower(baseName(program));
    for (std::size_t i = 0; i < allowlist.size(); ++i) {
        if (lower(baseName(allowlist[i])) == name) return true;
    }
    return false;
}

bool isSensitiveEnvKey(const std::string& key) {
    std::string name = lower(key);
    static const char* markers[] = {
        "secret", "token", "password", "passwd", "credential", "private",
        "cookie", "session", "apikey", "api_key", "auth", "key", NULL
    };
    for (int i = 0; markers[i] != NULL; ++i) {
        if (name.find(markers[i]) != std::string::npos) return true;
    }
    return false;
}

std::string formatExecAudit(const std::vector<std::string>& argv, bool shell,
                            const Result& result, long long elapsedMs) {
    std::string line = "[exec] program=" + auditProgram(argv, shell) +
                       " mode=" + (shell ? std::string("shell")
                                         : std::string("argv")) +
                       " code=" + std::to_string(result.code) +
                       " ms=" + std::to_string(elapsedMs < 0 ? 0 : elapsedMs) +
                       (result.timedOut ? " timedOut=yes" : " timedOut=no") +
                       (result.started ? "" : " startFailed=yes");
    return line;
}

namespace {
std::mutex auditMutex;
void writeAudit(const std::string& line) {
    std::lock_guard<std::mutex> lock(auditMutex);
    std::cerr << line << std::endl;
}
} // namespace

Result run(const std::vector<std::string>& argv, const Options& options,
           bool shell) {
    Result result;
    if (argv.empty()) {
        result.error = "process.run() expects at least one argument";
        return result;
    }

#ifdef _WIN32
    SECURITY_ATTRIBUTES sa;
    sa.nLength = sizeof(sa);
    sa.lpSecurityDescriptor = NULL;
    sa.bInheritHandle = TRUE;

    HANDLE outRead = NULL, outWrite = NULL;
    HANDLE errRead = NULL, errWrite = NULL;
    HANDLE inRead = NULL, inWrite = NULL;
    if (!CreatePipe(&outRead, &outWrite, &sa, 0) ||
        !CreatePipe(&errRead, &errWrite, &sa, 0) ||
        !CreatePipe(&inRead, &inWrite, &sa, 0)) {
        result.error = "process.run() could not create pipes";
        return result;
    }
    SetHandleInformation(outRead, HANDLE_FLAG_INHERIT, 0);
    SetHandleInformation(errRead, HANDLE_FLAG_INHERIT, 0);
    SetHandleInformation(inWrite, HANDLE_FLAG_INHERIT, 0);

    STARTUPINFOA si;
    ZeroMemory(&si, sizeof(si));
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdOutput = outWrite;
    si.hStdError = errWrite;
    si.hStdInput = inRead;

    PROCESS_INFORMATION pi;
    ZeroMemory(&pi, sizeof(pi));
    std::string commandLine = buildCommandLine(argv, shell);
    std::string environment = buildEnvironment(options.env, options.cleanEnv);
    std::string cwd = options.cwd;

    // A Job Object with KILL_ON_JOB_CLOSE makes descendants die with the
    // child (and even if this process crashes) — required for shell commands.
    HANDLE job = NULL;
    bool jobActive = false;
    if (options.killTree) {
        job = CreateJobObject(NULL, NULL);
        if (job) {
            JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits;
            ZeroMemory(&limits, sizeof(limits));
            limits.BasicLimitInformation.LimitFlags =
                JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
            if (!SetInformationJobObject(job, JobObjectExtendedLimitInformation,
                                         &limits, sizeof(limits))) {
                CloseHandle(job);
                job = NULL;
            }
        }
    }
    DWORD flags = CREATE_NO_WINDOW;
    if (job) flags |= CREATE_SUSPENDED;
    BOOL created = CreateProcessA(
        NULL, const_cast<char*>(commandLine.c_str()), NULL, NULL, TRUE,
        flags,
        environment.empty() ? NULL : const_cast<char*>(environment.c_str()),
        cwd.empty() ? NULL : cwd.c_str(), &si, &pi);

    if (created && job) {
        if (AssignProcessToJobObject(job, pi.hProcess)) {
            ResumeThread(pi.hThread);
            jobActive = true;
        } else {
            TerminateProcess(pi.hProcess, 137);
            WaitForSingleObject(pi.hProcess, 1000);
            created = FALSE;
            result.error = "process.run() could not assign the child to a job";
        }
    }

    CloseHandle(outWrite);
    CloseHandle(errWrite);
    CloseHandle(inRead);

    if (!created) {
        if (job) CloseHandle(job);
        if (result.error.empty()) {
            result.error = "process.run() failed to start: " +
                           std::to_string(GetLastError());
        }
        CloseHandle(outRead); CloseHandle(errRead); CloseHandle(inWrite);
        return result;
    }
    result.started = true;

    if (!options.input.empty()) {
        DWORD written = 0;
        WriteFile(inWrite, options.input.data(),
                  static_cast<DWORD>(options.input.size()), &written, NULL);
    }
    CloseHandle(inWrite);

    const std::chrono::steady_clock::time_point startedAt =
        std::chrono::steady_clock::now();
    auto killChild = [&]() {
        if (jobActive) TerminateJobObject(job, 137);
        else TerminateProcess(pi.hProcess, 137);
        WaitForSingleObject(pi.hProcess, 1000);
        result.timedOut = true;
        result.code = 137; // same as POSIX for timeout/cancel
    };

    DWORD wait = WAIT_OBJECT_0;
    DWORD elapsed = 0;
    for (;;) {
        if (options.cancel && options.cancel->load()) {
            killChild();
            break;
        }
        DWORD slice = 50;
        if (options.timeoutMs >= 0) {
            long long left = static_cast<long long>(options.timeoutMs) -
                             static_cast<long long>(elapsed);
            if (left <= 0) { wait = WAIT_TIMEOUT; break; }
            if (left < static_cast<long long>(slice)) slice = static_cast<DWORD>(left);
        }
        wait = WaitForSingleObject(pi.hProcess, slice);
        if (wait != WAIT_TIMEOUT) break;
        elapsed += slice;
    }
    if (wait == WAIT_TIMEOUT) killChild();
    drainPipe(outRead, result.out, options.maxOutput);
    drainPipe(errRead, result.err, options.maxOutput);
    DWORD code = 1;
    GetExitCodeProcess(pi.hProcess, &code);
    if (!result.timedOut) result.code = static_cast<int>(code);
    CloseHandle(outRead); CloseHandle(errRead);
    CloseHandle(pi.hThread); CloseHandle(pi.hProcess);
    // Closing the job applies KILL_ON_JOB_CLOSE to any surviving descendant.
    if (job) CloseHandle(job);
    if (options.audit) {
        long long ms = static_cast<long long>(
            std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now() - startedAt)
                .count());
        writeAudit(formatExecAudit(argv, shell, result, ms));
    }
    return result;
#else
    int outPipe[2], errPipe[2], inPipe[2];
    if (pipe(outPipe) != 0 || pipe(errPipe) != 0 || pipe(inPipe) != 0) {
        result.error = "process.run() could not create pipes";
        return result;
    }

    pid_t child = fork();
    if (child < 0) {
        result.error = "process.run() fork failed";
        return result;
    }
    if (child == 0) {
        dup2(outPipe[1], STDOUT_FILENO);
        dup2(errPipe[1], STDERR_FILENO);
        dup2(inPipe[0], STDIN_FILENO);
        close(outPipe[0]); close(errPipe[0]); close(inPipe[1]);
        if (options.killTree) setpgid(0, 0); // own process group for kill-tree
        if (!options.cwd.empty()) chdir(options.cwd.c_str());
        if (options.cleanEnv) {
            std::vector<std::string> drop;
            for (char** entry = environ; entry && *entry; ++entry) {
                std::string text(*entry);
                std::size_t eq = text.find('=');
                if (eq == std::string::npos) continue;
                std::string key = text.substr(0, eq);
                if (!isSafeEnvKey(key)) drop.push_back(key);
            }
            for (std::size_t i = 0; i < drop.size(); ++i) {
                unsetenv(drop[i].c_str());
            }
        }
        for (std::size_t i = 0; i < options.env.size(); ++i)
            setenv(options.env[i].first.c_str(),
                   options.env[i].second.c_str(), 1);
        char** args = buildArgv(argv, shell);
        execvp(args[0], args);
        freeArgv(args);
        _exit(127);
    }

    close(outPipe[1]); close(errPipe[1]); close(inPipe[0]);
    // Close the parent/child setpgid race: either side may win.
    bool grouped = false;
    if (options.killTree) {
        grouped = ::setpgid(child, child) == 0 || errno == EACCES ||
                  errno == ESRCH;
    }
    bool childDone = false;
    auto killChild = [&]() {
        if (childDone) return; // never signal a reaped (possibly reused) pid
        if (grouped) kill(-child, SIGKILL);
        else kill(child, SIGKILL);
    };
    auto setNonBlocking = [](int fd) {
        int flags = fcntl(fd, F_GETFL, 0);
        if (flags >= 0) fcntl(fd, F_SETFL, flags | O_NONBLOCK);
    };
    // Input must not be written in one blocking burst: a child that writes a
    // lot of output can fill its stdout pipe while the parent is still in
    // write(), which deadlocks until the timeout expires.
    setNonBlocking(outPipe[0]);
    setNonBlocking(errPipe[0]);
    const std::chrono::steady_clock::time_point startedAt =
        std::chrono::steady_clock::now();
    const std::chrono::steady_clock::time_point deadline =
        startedAt + std::chrono::milliseconds(options.timeoutMs >= 0
                                                  ? options.timeoutMs : 0);
    auto remainingMs = [&]() -> int {
        if (options.timeoutMs < 0) return -1;
        const long long left =
            std::chrono::duration_cast<std::chrono::milliseconds>(
                deadline - std::chrono::steady_clock::now()).count();
        return left > 0 ? static_cast<int>(left) : 0;
    };
    result.started = true;
    std::size_t written = 0;
    int inputFd = inPipe[1];
    if (options.input.empty()) {
        close(inputFd);
        inputFd = -1;
    } else {
        setNonBlocking(inputFd);
    }

    int fds[2] = { outPipe[0], errPipe[0] };
    std::chrono::steady_clock::time_point drainUntil =
        std::chrono::steady_clock::time_point::max();
    for (;;) {
        if (options.cancel && options.cancel->load()) {
            killChild();
            if (!childDone) {
                int status = 0;
                waitpid(child, &status, 0);
            }
            result.timedOut = true;
            result.code = 137;
            break;
        }

        pollfd descriptors[3];
        int outIndex = -1, errIndex = -1, inputIndex = -1;
        int count = 0;
        if (fds[0] != -1) {
            outIndex = count;
            descriptors[count].fd = fds[0];
            descriptors[count].events = POLLIN;
            descriptors[count].revents = 0;
            ++count;
        }
        if (fds[1] != -1) {
            errIndex = count;
            descriptors[count].fd = fds[1];
            descriptors[count].events = POLLIN;
            descriptors[count].revents = 0;
            ++count;
        }
        if (inputFd != -1) {
            inputIndex = count;
            descriptors[count].fd = inputFd;
            descriptors[count].events = POLLOUT;
            descriptors[count].revents = 0;
            ++count;
        }
        if (count == 0) break;
        int waitMs = remainingMs();
        if (waitMs > 10) waitMs = 10;
        int ready = poll(descriptors, static_cast<nfds_t>(count), waitMs);
        if (ready > 0) {
            for (int i = 0; i < 2; ++i) {
                const int index = i == 0 ? outIndex : errIndex;
                if (index < 0) continue;
                short events = descriptors[index].revents;
                if (!(events & (POLLIN | POLLHUP | POLLERR))) continue;
                bool closed = false;
                for (;;) {
                    char buffer[4096];
                    ssize_t n = read(fds[i], buffer, sizeof(buffer));
                    if (n > 0) {
                        appendCapped(i == 0 ? result.out : result.err, buffer,
                                     static_cast<std::size_t>(n), options.maxOutput);
                        continue;
                    }
                    if (n == 0) closed = true;
                    else if (errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR)
                        closed = true;
                    break;
                }
                if (closed) {
                    close(fds[i]);
                    fds[i] = -1;
                }
            }
            if (inputIndex >= 0 && (descriptors[inputIndex].revents & POLLOUT)) {
                std::size_t chunk = options.input.size() - written;
                if (chunk > 4096u) chunk = 4096u;
                ssize_t n = write(inputFd, options.input.data() + written, chunk);
                if (n > 0) {
                    written += static_cast<std::size_t>(n);
                    if (written == options.input.size()) {
                        close(inputFd);
                        inputFd = -1;
                    }
                } else if (n < 0 && errno != EAGAIN && errno != EWOULDBLOCK &&
                           errno != EINTR) {
                    close(inputFd);
                    inputFd = -1;
                } else if (n == 0) {
                    close(inputFd);
                    inputFd = -1;
                }
            }
        }

        int status = 0;
        pid_t done = waitpid(child, &status, WNOHANG);
        if (done == child) {
            childDone = true;
            result.code = WIFEXITED(status) ? WEXITSTATUS(status) : 128;
            drainUntil = std::chrono::steady_clock::now() +
                         std::chrono::milliseconds(50);
        } else if (done < 0 && errno == ECHILD) {
            childDone = true;
            drainUntil = std::chrono::steady_clock::now() +
                         std::chrono::milliseconds(50);
        }
        if (fds[0] == -1 && fds[1] == -1) {
            if (!childDone) {
                waitpid(child, &status, 0);
                result.code = WIFEXITED(status) ? WEXITSTATUS(status) : 128;
            }
            break;
        }
        if (childDone &&
            std::chrono::steady_clock::now() >= drainUntil) break;
        if (options.timeoutMs >= 0 && remainingMs() == 0) {
            result.timedOut = true;
            killChild();
            if (!childDone) {
                waitpid(child, &status, 0);
                result.code = 137;
            }
            break;
        }
    }
    for (int i = 0; i < 2; ++i) if (fds[i] != -1) close(fds[i]);
    if (inputFd != -1) close(inputFd);
    if (options.audit) {
        long long ms = static_cast<long long>(
            std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now() - startedAt)
                .count());
        writeAudit(formatExecAudit(argv, shell, result, ms));
    }
    return result;
#endif
}

namespace {

struct SpawnState {
    std::future<Result> future;
    std::shared_ptr<std::atomic<bool> > cancel;
};

std::mutex spawnMutex;
std::unordered_map<int, std::shared_ptr<SpawnState> > spawnRegistry;
int nextSpawnId = 1;

} // namespace

int spawn(const std::vector<std::string>& argv, const Options& options,
          bool shell) {
    std::shared_ptr<SpawnState> state(new SpawnState());
    state->cancel.reset(new std::atomic<bool>(false));
    Options copy = options;
    copy.cancel = state->cancel;
    std::vector<std::string> args = argv;
    state->future = std::async(std::launch::async, [args, copy, shell]() {
        return run(args, copy, shell);
    });
    std::lock_guard<std::mutex> lock(spawnMutex);
    int id = nextSpawnId++;
    spawnRegistry[id] = state;
    return id;
}

bool wait(int id, Result& result) {
    std::shared_ptr<SpawnState> state;
    {
        std::lock_guard<std::mutex> lock(spawnMutex);
        std::unordered_map<int, std::shared_ptr<SpawnState> >::iterator it =
            spawnRegistry.find(id);
        if (it == spawnRegistry.end()) return false;
        state = it->second;
        spawnRegistry.erase(it);
    }
    result = state->future.get();
    return true;
}

bool cancel(int id) {
    std::lock_guard<std::mutex> lock(spawnMutex);
    std::unordered_map<int, std::shared_ptr<SpawnState> >::iterator it =
        spawnRegistry.find(id);
    if (it == spawnRegistry.end()) return false;
    it->second->cancel->store(true);
    return true;
}

} // namespace process
} // namespace apex3
