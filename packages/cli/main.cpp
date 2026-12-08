#include "cli_common.h"

using namespace apex3;
using namespace apex3cli;

int main(int argc, char** argv) {
    if (argc > 0 && argv[0]) gSelf = argv[0];
    std::string configPath;
    bool configGiven = false;
    bool global = false;
    bool frozen = false;
    std::string command;
    std::string arg1;
    std::string arg2;
    std::vector<std::string> extraArgs;
    std::string tlsCert;
    std::string tlsKey;
    std::string registryUrl;
    std::string initTemplate = "minimal";
    std::string initName;
    bool fmtWrite = false;
    bool auditJson = false;
    int engineOverride = -1;

    std::vector<std::string> args(argv + 1, argv + argc);

    // No argument: if this is a self-extracting setup binary, run the installer.
    if (args.empty()) {
        std::string selfPath;
        if (SelfExtract::selfPath(selfPath) && SelfExtract::hasPayload(selfPath)) {
            std::vector<std::string> none;
            return cmdSelfInstall(none);
        }
        printUsage(std::cout);
        return 0;
    }

    for (std::size_t i = 0; i < args.size(); ++i) {
        const std::string& arg = args[i];
        bool hasNext = i + 1 < args.size();
        // Self-install passthrough: setup exe may be invoked directly as
        //   Apex3-Setup-*.exe --extract-to <dir>
        if (command.empty() && arg == "selfinstall") { command = "selfinstall"; continue; }
        if (command == "selfinstall" || (command.empty() && (arg == "--extract-to" || arg == "--install-dir" || arg == "--scope" || arg == "--no-path" || arg == "--quiet"))) {
            command = "selfinstall";
            extraArgs.push_back(arg);
            if ((arg == "--extract-to" || arg == "--install-dir" || arg == "--scope") && hasNext) extraArgs.push_back(args[++i]);
            continue;
        }
        if (arg == "-h" || arg == "--help") {
            printUsage(std::cout);
            return 0;
        }
        if (arg == "-v" || arg == "--version") {
            command = "version";
            continue;
        }
        if ((arg == "-c" || arg == "--config") && hasNext) {
            configPath = args[++i];
            configGiven = true;
            continue;
        }
        if (arg == "-g" || arg == "--global") {
            global = true;
            continue;
        }
        if (arg == "--frozen" || arg == "--locked") {
            frozen = true;
            continue;
        }
        if (arg == "--vm") { engineOverride = 1; continue; }
        if (arg == "--tree") { engineOverride = 0; continue; }
#ifdef APEX3_WITH_TLS
        if (arg == "--tls-cert" && hasNext) { tlsCert = args[++i]; continue; }
        if (arg == "--tls-key" && hasNext) { tlsKey = args[++i]; continue; }
#endif
        if (arg == "--registry" && hasNext) {
            registryUrl = args[++i];
            continue;
        }
        if (arg == "--template") {
            if (!hasNext) { std::cerr << "apex3: --template requires a name\n"; return 1; }
            initTemplate = args[++i];
            continue;
        }
        if (arg == "--name") {
            if (!hasNext) { std::cerr << "apex3: --name requires a value\n"; return 1; }
            initName = args[++i];
            continue;
        }
        if (arg == "--write") { fmtWrite = true; continue; }
        if (arg == "--json") { auditJson = true; continue; }
        if (arg == "-i" || arg == "--install") {
            command = "install";
            if (hasNext && !args[i + 1].empty() && args[i + 1][0] != '-') arg1 = args[++i];
            continue;
        }
        if (arg == "-r" || arg == "--remove") {
            command = "remove";
            if (hasNext && !args[i + 1].empty() && args[i + 1][0] != '-') arg1 = args[++i];
            continue;
        }
        if (arg == "-u" || arg == "--update") {
            command = "update";
            if (hasNext && !args[i + 1].empty() && args[i + 1][0] != '-') arg1 = args[++i];
            continue;
        }
        if (arg == "-ls" || arg == "--list") { command = "list"; continue; }

        if (!arg.empty() && arg[0] == '-' && command.empty()) {
            std::cerr << "apex3: unknown option '" << arg << "'\n";
            return 1;
        }

        if (command.empty()) {
            command = arg;
        } else if (arg1.empty()) {
            arg1 = arg;
        } else if (arg2.empty()) {
            arg2 = arg;
        } else {
            extraArgs.push_back(arg);
        }
    }

    // Shorthand: `apex3 version` behaves like `--version`.
    if (command == "version") return cmdVersion();
    if (command == "help" || command.empty()) return cmdHelp(arg1);
    if (command == "examples") return cmdExamples(arg1);
    if (command == "selfinstall") {
        std::vector<std::string> sargs;
        if (!arg1.empty()) sargs.push_back(arg1);
        if (!arg2.empty()) sargs.push_back(arg2);
        sargs.insert(sargs.end(), extraArgs.begin(), extraArgs.end());
        return cmdSelfInstall(sargs);
    }

    Config config;
    std::string foundPath;
    std::string configError;
    if (!loadConfig(configPath, configGiven, config, foundPath, configError)) {
        std::cerr << "apex3: " << configError << "\n";
        return 1;
    }
    if (!registryUrl.empty()) {
        config.packages.registries.clear();
        config.packages.registries.push_back(registryUrl);
    }
    if (engineOverride == 1) config.vm.enabled = true;
    else if (engineOverride == 0) config.vm.enabled = false;

    // Commands that don't need the package manager context.
    if (command == "lint") {
        if (arg1.empty()) { std::cerr << "apex3: lint requires a file\n"; return 1; }
        return cmdLint(config, arg1);
    }
    if (command == "parse") {
        if (arg1.empty()) { std::cerr << "apex3: parse requires a file\n"; return 1; }
        return cmdParse(config, arg1);
    }
    if (command == "tokens") {
        if (arg1.empty()) { std::cerr << "apex3: tokens requires a file\n"; return 1; }
        return cmdTokens(config, arg1);
    }
    if (command == "run") {
        if (arg1.empty()) { std::cerr << "apex3: run requires a file\n"; return 1; }
        return cmdRun(config, arg1);
    }
    if (command == "fmt") return cmdFmt(arg1, fmtWrite);
    if (command == "test") return cmdTest(config, arg1);
    if (command == "init" || command == "new") return cmdInit(arg1, initTemplate, initName);
    if (command == "serve" || command == "dev") {
        if (command == "dev") config.server.live = true;
        return cmdServe(config, arg1, tlsCert, tlsKey);
    }
    if (command == "repl") return cmdRepl(config);
    if (command == "audit") return cmdAudit(config, foundPath, auditJson);
    if (command == "db") return cmdDb(config, arg1, arg2);

    // Package manager commands.
    if (command == "install" || command == "i") return cmdInstall(config, global, foundPath, arg1, frozen);
    if (command == "remove" || command == "uninstall" || command == "rm") return cmdRemove(config, global, foundPath, arg1, frozen);
    if (command == "update" || command == "up") return cmdUpdate(config, global, foundPath, arg1, frozen);
    if (command == "list" || command == "ls") return cmdList(config, global, foundPath);
    if (command == "search") return cmdSearch(config, global, foundPath, arg1);
    if (command == "info") return cmdInfo(config, global, foundPath, arg1);
    if (command == "pack") return cmdPack(config, global, foundPath, arg1);

    if (command == "pkg") {
        // apex3 pkg <subcommand> ...
        const std::string sub = arg1;
        const std::string a = arg2;
        if (sub.empty() || sub == "help") { printUsage(std::cout); return 0; }
        if (sub == "install" || sub == "i") return cmdInstall(config, global, foundPath, a, frozen);
        if (sub == "remove" || sub == "rm" || sub == "uninstall") return cmdRemove(config, global, foundPath, a, frozen);
        if (sub == "update" || sub == "up") return cmdUpdate(config, global, foundPath, a, frozen);
        if (sub == "list" || sub == "ls") return cmdList(config, global, foundPath);
        if (sub == "search") return cmdSearch(config, global, foundPath, a);
        if (sub == "info") return cmdInfo(config, global, foundPath, a);
        if (sub == "pack") return cmdPack(config, global, foundPath, a);
        std::cerr << "apex3: unknown pkg command '" << sub << "'\n";
        return 1;
    }

    std::cerr << "apex3: unknown command '" << command << "'\n\n";
    printUsage(std::cerr);
    return 1;
}
