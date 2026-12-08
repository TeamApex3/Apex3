#include "cli_common.h"

namespace apex3cli {
using namespace apex3;

int cmdSelfInstall(const std::vector<std::string>& args) {
    std::string scope;
    std::string installDir;
    std::string extractTo;
    bool quiet = false;
    bool noPath = false;

    for (std::size_t i = 0; i < args.size(); ++i) {
        const std::string& arg = args[i];
        bool hasNext = i + 1 < args.size();
        if (arg == "-h" || arg == "--help") {
            std::cout << "Usage: apex3 selfinstall [--scope user|machine] "
                         "[--install-dir <path>]\n"
                         "                         [--no-path] [--quiet] "
                         "[--extract-to <dir>]\n\n"
#ifdef _WIN32
                         "Extracts the bundled ZIP and runs install.ps1.\n"
                         "--extract-to only unpacks the files without installing.\n"
                         "The setup binary carries the payload, so options can be\n"
                         "passed directly:\n"
                         "  Apex3-Setup-0.1.0-win64.exe --install-dir D:\\Apex3\n";
#else
                         "A self-extracting binary unpacks the package and runs\n"
                         "install.sh. In the tar.gz package the binary lives in\n"
                         "bin/apex3 next to install.sh; run 'sh install.sh' there.\n"
                         "--extract-to only applies to self-extracting packages.\n";
#endif
            return 0;
        }
        if (arg == "--quiet" || arg == "-q") { quiet = true; continue; }
        if (arg == "--no-path") { noPath = true; continue; }
        if (arg == "--scope" && hasNext) { scope = args[++i]; continue; }
        if (arg == "--install-dir" && hasNext) { installDir = args[++i]; continue; }
        if (arg == "--extract-to" && hasNext) { extractTo = args[++i]; continue; }
        std::cerr << "apex3: selfinstall: unknown option '" << arg << "'\n";
        return 1;
    }
    if (!scope.empty() && scope != "user" && scope != "machine") {
        std::cerr << "apex3: selfinstall: --scope must be 'user' or 'machine'\n";
        return 1;
    }

    std::string selfPath;
    if (!SelfExtract::selfPath(selfPath)) {
        std::cerr << "apex3: could not determine the executable path\n";
        return 1;
    }

    std::string error;
    if (!extractTo.empty()) {
        if (!SelfExtract::extract(selfPath, extractTo, error)) {
            std::cerr << "apex3: " << error << "\n";
            return 1;
        }
        std::cout << "Extracted installation files to: " << extractTo << "\n";
        return 0;
    }

    if (!SelfExtract::hasPayload(selfPath)) {
#ifndef _WIN32
        // Linux package (tar.gz) is not a self-extracting exe; the binary is
        // placed at the package root (`<package>/bin/apex3`) with `install.sh`
        // next to it. `apex3 selfinstall` runs that script here.
        std::string script =
            fs::join(fs::parent(fs::parent(selfPath)), "install.sh");
        if (fs::isFile(script)) {
            // No shell: untrusted paths cannot close a quote and inject commands.
            std::vector<std::string> args;
            args.push_back("sh");
            args.push_back(script);
            if (!installDir.empty()) {
                args.push_back("-InstallDir");
                args.push_back(installDir);
            }
            if (scope == "machine") {
                args.push_back("-Scope");
                args.push_back("machine");
            } else if (scope == "user") {
                args.push_back("-Scope");
                args.push_back("user");
            }
            if (noPath) args.push_back("-NoPath");
            if (quiet) args.push_back("-Quiet");
            int code = SelfExtract::runArgv(args);
            if (code < 0) {
                std::cerr << "apex3: could not run install script: " << script
                          << "\n";
            }
            return code;
        }
#endif
        std::cerr << "apex3: this binary does not contain an installer payload (" << error << ")\n";
#ifdef _WIN32
        std::cerr << "apex3: name the file 'Apex3-Setup-<version>-<arch>.exe';\n"
                  << "       docs and examples are still inside via 'apex3 help'.\n";
#else
        std::cerr << "apex3: Linux package is distributed as "
                     "'apex3-<version>-linux-x64.tar.gz';\n"
                  << "       extract it and run 'sh install.sh'. Docs and examples\n"
                  << "       are still inside via 'apex3 help'.\n";
#endif
        return 1;
    }

#ifdef _WIN32
    const std::string tempRoot = fs::getEnv("TEMP", fs::currentDir());
#else
    const std::string tempRoot = fs::getEnv("TMPDIR", fs::currentDir());
#endif
    const std::string stage =
        fs::join(tempRoot, "apex3-setup-" + std::to_string(platform::processId()));

    if (!SelfExtract::extract(selfPath, stage, error)) {
        std::cerr << "apex3: " << error << "\n";
        return 1;
    }
#ifdef _WIN32
    const std::string script = fs::join(stage, "install.ps1");
    if (!fs::isFile(script)) {
        std::cerr << "apex3: installer package does not contain 'install.ps1': " << selfPath << "\n";
        fs::removeDirectoryRecursive(stage);
        return 1;
    }

    std::string runner = fs::join(
        fs::join(fs::getEnv("SystemRoot", "C:\\Windows"), "System32"),
        "WindowsPowerShell\\v1.0\\powershell.exe");
    if (!fs::isFile(runner)) runner = "powershell";

    std::string commandLine = "\"" + runner +
                              "\" -NoProfile -ExecutionPolicy Bypass -File \"" +
                              script + "\"";
    if (!installDir.empty()) commandLine += " -InstallDir \"" + installDir + "\"";
    if (scope == "machine") commandLine += " -Scope machine";
    else if (scope == "user") commandLine += " -Scope user";
    if (noPath) commandLine += " -NoPath";
    if (quiet) commandLine += " -Quiet";
#else
    // POSIX package installs via `install.sh` (Phase 18 / Linux).
    const std::string script = fs::join(stage, "install.sh");
    if (!fs::isFile(script)) {
        std::cerr << "apex3: installer package does not contain 'install.sh': " << selfPath << "\n";
        fs::removeDirectoryRecursive(stage);
        return 1;
    }
    std::string runner = "sh";
    std::vector<std::string> installArgs;
    installArgs.push_back("sh");
    installArgs.push_back(script);
    if (!installDir.empty()) {
        installArgs.push_back("-InstallDir");
        installArgs.push_back(installDir);
    }
    if (scope == "machine") {
        installArgs.push_back("-Scope");
        installArgs.push_back("machine");
    } else if (scope == "user") {
        installArgs.push_back("-Scope");
        installArgs.push_back("user");
    }
    if (noPath) installArgs.push_back("-NoPath");
    if (quiet) installArgs.push_back("-Quiet");
#endif

    if (!quiet) std::cout << "Installing Apex3...\n\n";
#ifdef _WIN32
    int code = SelfExtract::run(commandLine);
#else
    int code = SelfExtract::runArgv(installArgs);
#endif
    if (code < 0) {
        std::cerr << "apex3: could not run install script: " << runner << "\n";
    }

    // Temporary extraction directory; scripts are copied so it can be removed.
    for (int attempt = 0; attempt < 10 && fs::exists(stage); ++attempt) {
        fs::removeDirectoryRecursive(stage);
        if (fs::exists(stage)) platform::sleepMs(200);
    }

    if (!quiet && code == 0) {
        std::cout << "\nApex3 installed. Open a new terminal and run 'apex3 version'.\n";
    }
    // Deterministic rule instead of the "fresh console" heuristic: if no
    // options were given (user double-clicked the file) and stdin is a
    // console, keep the window open; shells/CI pass stdin or options, so
    // automation doesn't block.
    if (args.empty() && SelfExtract::looksInteractive()) {
        std::cout << "\nPress any key to close...";
        std::cin.get();
    }
    return code;
}


int cmdFmt(const std::string& fileArg, bool writeInPlace) {
    if (fileArg.empty()) {
        std::cerr << "apex3: fmt requires a file\n";
        return 1;
    }
    std::string text;
    if (!fs::readFileBytes(fileArg, text)) {
        std::cerr << "apex3: cannot read file: " << fileArg << "\n";
        return 1;
    }

    // Format template files: only <apex3>...</apex3> and <apex3=...> blocks
    // are formatted; HTML is preserved as-is.
    std::string out;
    std::size_t pos = 0;
    while (pos < text.size()) {
        // <apex3= expression > (short output)
        std::size_t tag = text.find("<apex3=", pos);
        std::size_t tag2 = text.find("<apex3", pos);
        // which comes first
        std::size_t nextTag = std::string::npos;
        bool isShort = false;
        if (tag != std::string::npos && (tag2 == std::string::npos || tag <= tag2)) {
            nextTag = tag; isShort = true;
        } else if (tag2 != std::string::npos) {
            nextTag = tag2; isShort = false;
        }
        if (nextTag == std::string::npos) {
            out += text.substr(pos);
            break;
        }
        out += text.substr(pos, nextTag - pos);
        if (isShort) {
            std::size_t close = text.find('>', nextTag);
            if (close == std::string::npos) { out += text.substr(nextTag); pos = text.size(); break; }
            std::string inner = text.substr(nextTag + 7, close - (nextTag + 7));
            out += "<apex3= " + formatCode(inner, fileArg) + " >";
            pos = close + 1;
        } else {
            // <apex3> ... </apex3>
            std::size_t openEnd = text.find('>', nextTag);
            if (openEnd == std::string::npos) { out += text.substr(nextTag); pos = text.size(); break; }
            std::size_t closeTag = text.find("</apex3>", openEnd);
            if (closeTag == std::string::npos) { out += text.substr(nextTag); pos = text.size(); break; }
            std::string inner = text.substr(openEnd + 1, closeTag - (openEnd + 1));
            out += "<apex3>\n" + formatCode(inner, fileArg) + "\n</apex3>";
            pos = closeTag + 9;
        }
    }

    if (writeInPlace) {
        if (!fs::writeFileBytes(fileArg, out)) {
            std::cerr << "apex3: cannot write file: " << fileArg << "\n";
            return 1;
        }
        std::cout << "apex3: formatted " << fileArg << "\n";
    } else {
        std::cout << out;
    }
    return 0;
}


int cmdTest(const Config& config, const std::string& pathArg) {
    std::string path = pathArg.empty() ? std::string("tests") : pathArg;
    std::vector<std::string> testFiles;
    if (fs::isDirectory(path)) {
        collectTestFiles(path, testFiles);
    } else if (fs::isFile(path)) {
        testFiles.push_back(path);
    } else {
        std::cerr << "apex3: test path not found: " << path << "\n";
        return 1;
    }
    std::sort(testFiles.begin(), testFiles.end());
    if (testFiles.empty()) {
        std::cout << "apex3 test: no *.test.apex3 files in " << path << "\n";
        return 0;
    }

    int passed = 0, failed = 0;
    for (std::size_t i = 0; i < testFiles.size(); ++i) {
        const std::string& file = testFiles[i];
        std::string text, readError;
        if (!readFile(file, text, readError)) {
            std::cout << "  FAIL  " << fs::filename(file) << " (" << readError
                      << ")\n";
            ++failed;
            continue;
        }
        Source source(file, text);
        Diagnostics diagnostics;
        TemplateScanner scanner(source, diagnostics);
        std::vector<TemplateSegment> segments = scanner.scan();
        std::ostringstream out;
        Renderer renderer(source, diagnostics, out,
                          makeImportResolver(config, file), NULL,
                          config.vm.enabled ? Engine::Bytecode : Engine::Tree,
                          &config);
        renderer.render(segments);
        renderer.runTimers();
        if (diagnostics.hasErrors()) {
            std::string firstError;
            for (std::size_t d = 0; d < diagnostics.items().size(); ++d) {
                if (diagnostics.items()[d].severity == Severity::Error) {
                    firstError = diagnostics.items()[d].message;
                    break;
                }
            }
            std::cout << "  FAIL  " << fs::filename(file) << " ("
                      << (firstError.empty() ? "error" : firstError) << ")\n";
            ++failed;
        } else {
            std::cout << "  PASS  " << fs::filename(file) << "\n";
            ++passed;
        }
    }
    std::cout << "\napex3 test: " << passed << " passed, " << failed << " failed\n";
    return failed == 0 ? 0 : 1;
}

int cmdInit(const std::string& dirArg, const std::string& tmpl, const std::string& name) {
    std::string dir = dirArg.empty() ? std::string(".") : dirArg;
    if (!apex3::fs::exists(dir)) {
        if (!apex3::fs::createDirectories(dir)) {
            std::cerr << "apex3: cannot create directory: " << dir << "\n";
            return 1;
        }
    }
    if (!apex3::fs::isDirectory(dir)) {
        std::cerr << "apex3: not a directory: " << dir << "\n";
        return 1;
    }

    std::string projectName = name.empty() ? "Apex3 Project" : name;
    std::string root = apex3::fs::absolute(dir);

    // config.xml
    std::string configXml =
        "<config>\n"
        "  <server host=\"127.0.0.1\" port=\"8080\" root=\".\" identity=\"on\"/>\n"
        "  <errors mode=\"report\" overlay=\"true\" detail=\"local\"/>\n"
        "  <vm enabled=\"true\"/>\n"
        "  <extensions list=\".apex3,.apx3\"/>\n"
        "</config>\n";
    writeFile(apex3::fs::join(dir, "config.xml"), configXml);

    // index.apex3
    std::string indexPage =
        "<!DOCTYPE html>\n"
        "<html>\n"
        "<head><title>" + projectName + "</title></head>\n"
        "<body>\n"
        "  <h1>Hello, Apex3!</h1>\n"
        "  <p>Server: <apex3= Apex3.Info(\"version\") ></p>\n"
        "  <p>Time: <apex3= now() ></p>\n"
        "  <apex3>\n"
        "      let user = \"World\";\n"
        "      Write(\"<p>Hello, \" + user + \"!</p>\");\n"
        "  </apex3>\n"
        "</body>\n"
        "</html>\n";
    writeFile(apex3::fs::join(dir, "index.apex3"), indexPage);

    // .gitignore
    std::string gitignore =
        "build/\n"
        "*.db\n"
        "*.log\n"
        "apex3_packages/\n"
        "*.apackage\n";
    writeFile(apex3::fs::join(dir, ".gitignore"), gitignore);

    // README.md
    std::string readme =
        "# " + projectName + "\n\n"
        "Apex3 project.\n\n"
        "## Usage\n\n"
        "```powershell\n"
        "apex3 serve\n"
        "```\n\n"
        "Open http://127.0.0.1:8080 in your browser.\n";
    writeFile(apex3::fs::join(dir, "README.md"), readme);

    // data klasÃ¶rÃ¼
    apex3::fs::createDirectories(apex3::fs::join(dir, "data"));

    if (tmpl == "web" || tmpl == "api") {
        // parts directory + greeter fragment
        apex3::fs::createDirectories(apex3::fs::join(dir, "parts"));
        std::string greeter =
            "<apex3>\n"
            "    fn greet(name) {\n"
            "        return \"Hello, \" + name + \"!\";\n"
            "    }\n"
            "</apex3>\n";
        writeFile(apex3::fs::join(dir, "parts/greeter.apx3"), greeter);

        std::string layout =
            "<!DOCTYPE html>\n"
            "<html>\n"
            "<head><title>" + projectName + "</title></head>\n"
            "<body>\n"
            "  <header><h1>" + projectName + "</h1></header>\n"
            "  <main>\n"
            "    <apex3= greet(\"Ziyaretci\") >\n"
            "  </main>\n"
            "</body>\n"
            "</html>\n";
        writeFile(apex3::fs::join(dir, "layout.apex3"), layout);
    }

    if (tmpl == "api") {
        apex3::fs::createDirectories(apex3::fs::join(dir, "api"));
        std::string usersApi =
            "<apex3>\n"
            "    status(200);\n"
            "    setHeader(\"Content-Type\", \"application/json\");\n"
            "    Write(\"[{\\\"id\\\":1,\\\"name\\\":\\\"Ali\\\"}]\");\n"
            "</apex3>\n";
        writeFile(apex3::fs::join(dir, "api/users.apex3"), usersApi);
    }

    std::cout << "apex3: project created: " << root << "\n";
    std::cout << "  template: " << tmpl << "\n";
    std::cout << "  run it with: cd " << dir << " && apex3 serve\n";
    return 0;
}


int cmdServe(const Config& config, const std::string& portArg,
             const std::string& tlsCert, const std::string& tlsKey) {
    int port = config.server.port;
    if (!portArg.empty()) port = std::atoi(portArg.c_str());
    if (port <= 0 || port > 65535) {
        std::cerr << "apex3: invalid port: " << portArg << "\n";
        return 1;
    }

    std::string root = config.server.root.empty() ? "." : config.server.root;
    if (!fs::isDirectory(root)) {
        std::cerr << "apex3: root directory not found: " << root << "\n";
        return 1;
    }

    server::HttpServer httpServer;
    std::string error;
    bool useTls = !tlsCert.empty() && !tlsKey.empty();
    if (useTls) {
        if (!httpServer.startTls(config.server.host, port, tlsCert, tlsKey, error)) {
            std::cerr << "apex3: " << error << "\n";
            return 1;
        }
    } else {
        if (!httpServer.start(config.server.host, port, error)) {
            std::cerr << "apex3: " << error << "\n";
            return 1;
        }
    }

    std::cout << "apex3: serving " << fs::absolute(root) << " at "
              << (useTls ? "https" : "http") << "://"
              << config.server.host << ":" << httpServer.port()
              << " (hot reload, errors=" << config.errors.mode << ")\n"
              << std::flush;

    if (!httpServer.serve(root, config, error)) {
        std::cerr << "apex3: " << error << "\n";
        return 1;
    }
    return 0;
}


int cmdRepl(const Config& config) {
    std::cout << "Apex3 " << APEX3_VERSION_STRING
              << " REPL. Type 'exit' to quit, 'api' for canonical names.\n";
    std::string line;
    while (true) {
        std::cout << "apex3> " << std::flush;
        if (!std::getline(std::cin, line)) break;
        if (line == "exit" || line == "quit") break;
        if (line == "api") { cmdHelpApi(); continue; }
        if (line == "help") { printUsage(std::cout); continue; }
        if (line.empty()) continue;
        std::string src = "<apex3>\n" + line + "\n</apex3>\n";
        Source source("<repl>", src);
        Diagnostics diagnostics;
        TemplateScanner scanner(source, diagnostics);
        std::vector<TemplateSegment> segments = scanner.scan();
        Renderer renderer(source, diagnostics, std::cout,
                          makeImportResolver(config, "<repl>"), NULL,
                          config.vm.enabled ? Engine::Bytecode : Engine::Tree,
                          &config);
        renderer.render(segments);
        renderer.runTimers();
        diagnostics.print(std::cerr);
        std::cout << "\n" << std::flush;
    }
    return 0;
}

int cmdDb(const Config& config, const std::string& sub, const std::string& name) {
    if (sub == "drivers") {
        std::vector<std::string> drivers = availableDbDrivers();
        std::vector<std::string> usable = usableDbDrivers();
        std::cout << "DB drivers (available in this build):\n";
        for (std::size_t i = 0; i < drivers.size(); ++i) std::cout << "  - " << drivers[i] << "\n";
        std::cout << "DB drivers (usable on this machine):\n";
        for (std::size_t i = 0; i < usable.size(); ++i) std::cout << "  - " << usable[i] << "\n";
        return 0;
    }
    if (sub == "check") {
        if (name.empty()) { std::cerr << "apex3: db check requires a connection name\n"; return 1; }
        const apex3::DatabaseConnection* found = NULL;
        for (std::size_t i = 0; i < config.database.connections.size(); ++i) {
            if (config.database.connections[i].name == name) { found = &config.database.connections[i]; break; }
        }
        if (!found) { std::cerr << "apex3: db connection not found: " << name << "\n"; return 1; }
        DbOptions opt;
        opt.driver = found->driver; opt.path = found->path; opt.host = found->host; opt.port = found->port;
        opt.database = found->database; opt.user = found->user; opt.password = found->password;
        opt.charset = found->charset; opt.dsn = found->dsn; opt.odbcDriver = found->odbcDriver;
        opt.odbcDriverExplicit = !found->odbcDriver.empty(); opt.connectTimeout = found->connectTimeout;
        std::string driver = resolveDbDriver(opt.driver.empty() ? "sqlite" : opt.driver);
        std::string err;
        std::unique_ptr<DbConn> conn = createDbConn(driver, err);
        if (!conn) { std::cerr << "apex3: " << err << "\n"; return 1; }
        if (!conn->open(opt, &err)) { std::cerr << "apex3: db check failed: " << maskDbSecret(err, opt.password) << "\n"; return 1; }
        std::cout << "ok  " << name << " (" << conn->driver() << ") version=" << conn->version() << "\n";
        conn->close();
        return 0;
    }
    std::cerr << "apex3: db expects 'drivers' or 'check <name>'\n";
    return 1;
}


} // namespace apex3cli
