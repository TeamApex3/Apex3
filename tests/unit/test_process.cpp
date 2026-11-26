#include "test_framework.h"

#include <sstream>
#include <string>
#include <vector>

#include "common/ApiNames.h"
#include "common/Diagnostics.h"
#include "common/Proc.h"
#include "common/Source.h"
#include "config/Config.h"
#include "interp/Interpreter.h"
#include "lexer/Lexer.h"
#include "parser/Parser.h"
#include "vm/Vm.h"

using namespace apex3;

namespace {

std::string runTree(const std::string& code, Diagnostics& diagnostics,
                    const Config& config) {
    Source source("mem.apex3", code);
    std::ostringstream out;
    Interpreter interpreter(source, diagnostics, out, ImportResolver(), NULL,
                            &config);
    Lexer lexer(source, Span(0, static_cast<int>(source.size())), diagnostics);
    Parser parser(source, diagnostics, lexer.tokenize());
    std::vector<StmtPtr> program = parser.parseProgram();
    for (std::size_t i = 0; i < program.size(); ++i)
        interpreter.executeStatement(program[i].get());
    for (int pass = 0; pass < 20 && interpreter.runDueTimers(); ++pass) {}
    return out.str();
}

std::string runVm(const std::string& code, Diagnostics& diagnostics,
                  const Config& config) {
    Source source("mem.apex3", code);
    std::ostringstream out;
    Vm vm(source, diagnostics, out, ImportResolver(), NULL, &config);
    Lexer lexer(source, Span(0, static_cast<int>(source.size())), diagnostics);
    Parser parser(source, diagnostics, lexer.tokenize());
    std::vector<StmtPtr> program = parser.parseProgram();
    for (std::size_t i = 0; i < program.size(); ++i)
        vm.executeStatement(program[i].get());
    for (int pass = 0; pass < 20 && vm.runDueTimers(); ++pass) {}
    return out.str();
}

void checkParity(const std::string& code, const Config& config) {
    Diagnostics treeDiag;
    Diagnostics vmDiag;
    std::string treeOut = runTree(code, treeDiag, config);
    std::string vmOut = runVm(code, vmDiag, config);
    APX_CHECK(treeOut == vmOut);
    APX_CHECK(treeDiag.count() == vmDiag.count());
    for (std::size_t i = 0; i < treeDiag.count() && i < vmDiag.count(); ++i) {
        APX_CHECK(treeDiag.items()[i].message == vmDiag.items()[i].message);
    }
}

} // namespace

APX_TEST(api_names_canonical_mapping) {
    APX_CHECK(apinames::canonicalFor("string.indexOf") == "text.pos");
    APX_CHECK(apinames::canonicalFor("fs.readFile") == "fs.read");
    APX_CHECK(apinames::canonicalFor("console.log") == "log.print");
    APX_CHECK(apinames::canonicalFor("unknown.thing") == "unknown.thing");
    APX_CHECK(apinames::suggestionFor("array.push") == "arr.add");
    APX_CHECK(apinames::suggestionFor("arr.add").empty());
    std::vector<apinames::Alias> aliases =
        apinames::aliasesForNamespace("string");
    APX_CHECK(!aliases.empty());
    APX_CHECK(!apinames::allCanonicalNames().empty());
    APX_CHECK(apinames::isCanonicalName("rate.limit"));
    APX_CHECK(apinames::isCanonicalName("ws.broadcast"));
    APX_CHECK(apinames::isCanonicalName("tpl.partial"));
    APX_CHECK(apinames::isCanonicalName("i18n.t"));
    APX_CHECK(apinames::isCanonicalName("mail.send"));
    APX_CHECK(apinames::isCanonicalName("cron.every"));
    APX_CHECK(!apinames::isCanonicalName("not.a.real.api"));
}

APX_TEST(process_run_captures_stdout_and_exit_code) {
    process::Options options;
    options.timeoutMs = 5000;
    process::Result result;
#ifdef _WIN32
    result = process::run(std::vector<std::string>{
                              "cmd.exe", "/C", "echo hello"}, options, false);
#else
    result = process::run(std::vector<std::string>{"/bin/echo", "hello"},
                          options, false);
#endif
    APX_CHECK(result.started);
    APX_CHECK(result.code == 0);
    APX_CHECK(result.out.find("hello") != std::string::npos);
}

APX_TEST(timers_run_callbacks_in_both_engines) {
    Config config = Config::defaults();
    config.security.exec = "off";
    checkParity("fn tick(){ io.write(\"tick\"); }\n"
                "clock.after(tick, 0);", config);
}

APX_TEST(process_spawn_wait_returns_result) {
    process::Options options;
    options.timeoutMs = 5000;
#ifdef _WIN32
    std::vector<std::string> argv{"cmd.exe", "/C", "echo hello"};
#else
    std::vector<std::string> argv{"/bin/echo", "hello"};
#endif
    int handle = process::spawn(argv, options, false);
    APX_CHECK(handle > 0);
    process::Result result;
    APX_CHECK(process::wait(handle, result));
    APX_CHECK(result.started);
    APX_CHECK(result.code == 0);
    APX_CHECK(result.out.find("hello") != std::string::npos);
    APX_CHECK(!process::wait(handle, result)); // handle is consumed
}

APX_TEST(process_cancel_terminates_spawned_child) {
    process::Options options;
    options.timeoutMs = 30000;
#ifdef _WIN32
    std::vector<std::string> argv{"cmd.exe", "/C", "ping -n 30 127.0.0.1"};
#else
    std::vector<std::string> argv{"/bin/sleep", "30"};
#endif
    int handle = process::spawn(argv, options, false);
    APX_CHECK(process::cancel(handle));
    process::Result result;
    APX_CHECK(process::wait(handle, result));
    APX_CHECK(result.started);
    APX_CHECK(result.timedOut);
    APX_CHECK(!process::cancel(handle));
}

APX_TEST(process_spawn_policy_is_checked_in_both_engines) {
    Config config = Config::defaults();
    config.security.exec = "off";
    checkParity("let h = sys.spawn([\"echo\",\"x\"]);", config);
}

APX_TEST(process_policy_off_is_denied_in_both_engines) {
    Config config = Config::defaults();
    config.security.exec = "off";
    checkParity("sys.run([\"echo\",\"x\"]);", config);
}

APX_TEST(process_policy_argv_rejects_shell_in_both_engines) {
    Config config = Config::defaults();
    config.security.exec = "argv";
    checkParity("sys.shell(\"echo x\");", config);
}

APX_TEST(process_allowlist_denies_unknown_program) {
    Config config = Config::defaults();
    config.security.exec = "argv";
    config.security.execAllow.push_back("git");
    checkParity("sys.run([\"notallowed\",\"x\"]);", config);
}
