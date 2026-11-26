#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

#include "common/Platform.h"

#include "apex3/apex3.h"
#include "ast/Ast.h"
#include "common/ApiNames.h"
#include "common/Diagnostics.h"
#include "common/Db.h"
#include "common/Embedded.h"
#include "common/Fs.h"
#include "common/Source.h"
#include "config/Config.h"
#include "interp/ImportResolver.h"
#include "interp/Renderer.h"
#include "lexer/Lexer.h"
#include "PackageManager.h"
#include "SelfExtract.h"
#include "parser/TemplateParser.h"
#include "server/HttpServer.h"
#include "server/Security.h"
#include "template/TemplateScanner.h"

using namespace apex3;

std::string gSelf;

namespace {

bool readFile(const std::string& path, std::string& out, std::string& error) {
    if (!fs::readFileBytes(path, out)) {
        error = "cannot open file: " + path;
        return false;
    }
    return true;
}

// Naming hints must only come from real code. Literal HTML, string contents
// and comments often quote a legacy spelling on purpose (docs, examples),
// which used to produce false `apex3 lint` warnings.
std::string stripStringsAndComments(const std::string& source) {
    std::string out = source;
    for (std::size_t i = 0; i < out.size(); ++i) {
        char c = out[i];
        if (c == '"' || c == '\'') {
            const char quote = c;
            out[i] = ' ';
            ++i;
            while (i < out.size()) {
                if (out[i] == '\\' && i + 1 < out.size()) {
                    if (out[i + 1] != '\n' && out[i + 1] != '\r') out[i] = ' ';
                    ++i;
                    out[i] = ' ';
                } else if (out[i] == quote) {
                    out[i] = ' ';
                    break;
                } else {
                    if (out[i] != '\n' && out[i] != '\r') out[i] = ' ';
                }
                ++i;
            }
            continue;
        }
        if (c == '/' && i + 1 < out.size() && out[i + 1] == '/') {
            out[i] = out[i + 1] = ' ';
            i += 2;
            while (i < out.size() && out[i] != '\n' && out[i] != '\r') out[i++] = ' ';
            continue;
        }
        if (c == '/' && i + 1 < out.size() && out[i + 1] == '*') {
            out[i] = out[i + 1] = ' ';
            i += 2;
            while (i + 1 < out.size() &&
                   !(out[i] == '*' && out[i + 1] == '/')) {
                if (out[i] != '\n' && out[i] != '\r') out[i] = ' ';
                ++i;
            }
            if (i + 1 < out.size()) {
                out[i] = out[i + 1] = ' ';
                ++i;
            }
        }
    }
    return out;
}

bool isIdentifierChar(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
           (c >= '0' && c <= '9') || c == '_';
}

bool containsIdentifier(const std::string& code, const std::string& name) {
    std::size_t from = 0;
    for (;;) {
        std::size_t pos = code.find(name, from);
        if (pos == std::string::npos) return false;
        const bool before = pos > 0 && isIdentifierChar(code[pos - 1]);
        const std::size_t end = pos + name.size();
        const bool after = end < code.size() && (isIdentifierChar(code[end]) ||
                                                 code[end] == '.');
        if (!before && !after) return true;
        from = pos + 1;
    }
}

void printUsage(std::ostream& out) {
    out << "Apex3 " << APEX3_VERSION_STRING << " - web + server-side language runtime\n\n";
    out << "Usage: apex3 <command> [options]\n\n";
    out << "Language:\n";
    out << "  run <file>          Execute and render an .apex3/.apx3 template\n";
    out << "  lint <file>         Check a template for structural problems\n";
    out << "  test [dir|file]     Run *.test.apex3 files (test.eq/ok/no/fail assertions)\n";
    out << "  parse <file>        Lex and parse server-side code, print the AST\n";
    out << "  tokens <file>       Print the token stream of server-side code\n";
    out << "  serve [port]        Start the live HTTP server (hot reload)\n";
    out << "  dev [port]          serve + WebSocket live reload (REPL-friendly)\n";
#ifdef APEX3_WITH_TLS
    out << "  --tls-cert <file>   PEM certificate for `serve --tls-cert ... --tls-key ...`\n";
    out << "  --tls-key <file>    PEM private key (enables HTTPS when both are given)\n";
#endif
    out << "  repl                Interactive read-eval-print loop\n";
    out << "  init|new [dir]      Create a project skeleton (--template, --name)\n";
    out << "  fmt <file>          Check formatting (--write to apply in place)\n";
    out << "  audit [--json]      Security audit (machine-readable with --json)\n";
    out << "  db drivers          List installed ODBC drivers and usable DB aliases\n";
    out << "  db check <name>     Probe a named connection (password masked)\n\n";
    out << "Built-in reference (docs and samples compiled into this file):\n";
    out << "  help [topic]        List topics, or print one (language, security,\n";
    out << "                      database, packages, roadmap, readme, header, api)\n";
    out << "  examples [name]     List the bundled sample pages, or print one\n";
    out << "  selfinstall         Unpack and install this executable (setup build)\n\n";
    out << "Packages (node-like):\n";
    out << "  pkg <sub>           install|remove|update|list|search|info|pack\n";
    out << "  -i [name|url|file]  Install (no arg: install from config.xml)\n";
    out << "  -r <name>           Remove a package\n";
    out << "  -u [name]           Update one or all packages\n";
    out << "  -ls                 List installed packages\n";
    out << "  search <term>       Search configured registries\n";
    out << "  info <name>         Show package details\n";
    out << "  pack [out.apackage] Pack the project into a .apackage\n\n";
    out << "Global options:\n";
    out << "  -g, --global        Operate on the global package store\n";
    out << "  -c, --config <path> Use a specific config.xml\n";
    out << "  --registry <url>    Use this index.xml instead of configured registries\n";
    out << "  --vm                Force the bytecode VM engine\n";
    out << "  --tree              Force the tree-walking interpreter\n";
    out << "  --json              JSON output for `audit`\n";
    out << "  --template <name>   Skeleton template for `init`\n";
    out << "  --name <value>      Project name for `init`\n";
    out << "  --write             Apply `fmt` changes to the file\n";
    out << "  -h, --help          Print this help\n";
    out << "  -v, --version       Print version; `version` also works\n";
}

int cmdVersion() {
    std::cout << "Apex3 " << APEX3_VERSION_STRING << "\n";
    return 0;
}

// `apex3 db drivers` / `apex3 db check <name>`: inspect the system drivers and
// probe a named connection without running any script. Passwords are masked.
int cmdDb(const Config& config, const std::string& sub,
          const std::string& name) {
    if (sub == "drivers") {
        const std::vector<std::string> installed = installedOdbcDrivers();
        std::cout << "Installed ODBC drivers (" << installed.size() << "):\n";
        for (std::size_t i = 0; i < installed.size(); ++i) {
            std::cout << "  - " << installed[i] << "\n";
        }

        const std::vector<std::string> usable = usableDbDrivers();
        std::cout << "Usable DB drivers: ";
        for (std::size_t i = 0; i < usable.size(); ++i) {
            if (i) std::cout << ", ";
            std::cout << usable[i];
        }
        std::cout << "\n";

        const std::vector<std::string> known = availableDbDrivers();
        std::cout << "Known but not installed here: ";
        bool any = false;
        for (std::size_t i = 0; i < known.size(); ++i) {
            bool found = false;
            for (std::size_t j = 0; j < usable.size(); ++j) {
                if (known[i] == usable[j]) found = true;
            }
            if (found) continue;
            if (any) std::cout << ", ";
            std::cout << known[i];
            any = true;
        }
        if (!any) std::cout << "(none)";
        std::cout << "\n";
        return 0;
    }

    if (sub == "check") {
        const DatabaseConnection* conn = config.findConnection(name);
        if (!conn) {
            const std::string wanted = name.empty()
                ? config.database.defaultName : name;
            std::cerr << "apex3: connection '" << wanted
                      << "' is not defined in config.xml\n";
            return 1;
        }
        DbOptions options;
        options.driver = conn->driver;
        options.path = conn->path;
        options.host = conn->host;
        options.port = conn->port;
        options.database = conn->database;
        options.user = conn->user;
        options.password = conn->password;
        options.charset = conn->charset;
        options.dsn = conn->dsn;
        options.odbcDriver = conn->odbcDriver;
        options.odbcDriverExplicit = !conn->odbcDriver.empty();
        options.connectTimeout = conn->connectTimeout;

        std::string error;
        std::unique_ptr<DbConn> db = createDbConn(options.driver, error);
        if (!db) {
            std::cerr << "apex3: connection '" << conn->name
                      << "' failed: " << maskDbSecret(error, options.password)
                      << "\n";
            return 1;
        }
        if (!db->open(options, &error)) {
            std::cerr << "apex3: connection '" << conn->name
                      << "' failed: " << maskDbSecret(error, options.password)
                      << "\n";
            return 1;
        }
        std::cout << "connection '" << conn->name << "': OK (driver="
                  << db->driver() << ", version=" << db->version() << ")\n";
        db->close();
        return 0;
    }

    std::cerr << "apex3: usage: apex3 db drivers | apex3 db check <name>\n";
    return 1;
}

// Konu listesinde kisa aciklama olarak kullanilir (ilk satir).
std::string firstLineOf(const std::string& text) {
    std::size_t end = text.find('\n');
    std::string line = (end == std::string::npos) ? text : text.substr(0, end);
    if (line.size() >= 3 && static_cast<unsigned char>(line[0]) == 0xEF &&
        static_cast<unsigned char>(line[1]) == 0xBB &&
        static_cast<unsigned char>(line[2]) == 0xBF) {
        line = line.substr(3);
    }
    while (!line.empty() &&
           (line[line.size() - 1] == '\r' || line[line.size() - 1] == ' ')) {
        line.erase(line.size() - 1);
    }
    return line;
}

// Gomulu dokuman ve orneklerin listesi. Hicbiri yoksa (ornegin kaynak
// agacindan derlenmis, kaynak eklenmemis bir ikili) kullanim kilavuzu basar.
void printTopics(std::ostream& out) {
    std::vector<std::string> docs = embedded::docs();
    std::vector<std::string> examples = embedded::examples();

    out << "Apex3 " << APEX3_VERSION_STRING << " - gomulu dokuman ve ornekler\n\n";
    if (docs.empty()) {
        out << "Bu derleme gomulu dokuman icermiyor; dokumanlar kaynak agacinda\n"
               "docs/ klasorundedir.\n\n";
        printUsage(out);
        return;
    }

    out << "Dokumanlar (apex3 help <konu>):\n";
    for (std::size_t i = 0; i < docs.size(); ++i) {
        const std::string topic = embedded::topicName(docs[i]);
        std::string text;
        embedded::readDoc(topic, text);
        out << "  " << topic << "  -  " << firstLineOf(text) << "\n";
    }

    out << "\nOrnek sayfalar (apex3 examples <ad>):\n";
    for (std::size_t i = 0; i < examples.size(); ++i) {
        out << "  " << embedded::topicName(examples[i]) << "\n";
    }
}

int cmdHelp(const std::string& topic) {
    if (topic.empty()) {
        printTopics(std::cout);
        return 0;
    }

    std::string text;
    if (!embedded::readDoc(topic, text)) {
        std::cerr << "apex3: unknown topic '" << topic << "'\n\n";
        printTopics(std::cerr);
        return 1;
    }
    std::cout << text;
    if (text.empty() || text[text.size() - 1] != '\n') std::cout << "\n";
    return 0;
}

int cmdExamples(const std::string& name) {
    if (name.empty()) {
        std::vector<std::string> examples = embedded::examples();
        if (examples.empty()) {
            std::cout << "Bu derleme gomulu ornek sayfa icermiyor.\n";
            return 0;
        }
        std::cout << "Ornek sayfalar ('apex3 examples <ad>' bir tanesini basar):\n";
        for (std::size_t i = 0; i < examples.size(); ++i) {
            const std::string topic = embedded::topicName(examples[i]);
            std::string text;
            embedded::readExample(topic, text);
            std::cout << "  " << topic << "  (" << text.size() << " bayt)\n";
        }
        return 0;
    }

    std::string text;
    if (!embedded::readExample(name, text)) {
        std::cerr << "apex3: gomulu ornek yok: '" << name << "'\n\n";
        cmdExamples(std::string());
        return 1;
    }
    std::cout << text;
    if (text.empty() || text[text.size() - 1] != '\n') std::cout << "\n";
    return 0;
}

// The `Apex3-Setup-<version>-<arch>.exe` file itself: exe + embedded ZIP.
// When run with no arguments (double-clicked), it self-installs; `--extract-to`
// only unpacks the files.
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
            std::string commandLine = "sh \"" + script + "\"";
            if (!installDir.empty()) {
                commandLine += " -InstallDir \"" + installDir + "\"";
            }
            if (scope == "machine") commandLine += " -Scope machine";
            else if (scope == "user") commandLine += " -Scope user";
            if (noPath) commandLine += " -NoPath";
            if (quiet) commandLine += " -Quiet";
            int code = SelfExtract::run(commandLine);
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
#else
    // POSIX package installs via `install.sh` (Phase 18 / Linux).
    const std::string script = fs::join(stage, "install.sh");
    if (!fs::isFile(script)) {
        std::cerr << "apex3: installer package does not contain 'install.sh': " << selfPath << "\n";
        fs::removeDirectoryRecursive(stage);
        return 1;
    }
    std::string runner = "sh";
    std::string commandLine = "sh \"" + script + "\"";
#endif
    if (!installDir.empty()) commandLine += " -InstallDir \"" + installDir + "\"";
    if (scope == "machine") commandLine += " -Scope machine";
    else if (scope == "user") commandLine += " -Scope user";
    if (noPath) commandLine += " -NoPath";
    if (quiet) commandLine += " -Quiet";

    if (!quiet) std::cout << "Installing Apex3...\n\n";
    int code = SelfExtract::run(commandLine);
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

int cmdHelpApi() {
    std::cout << "Apex3 canonical API — konu.eylem\n\n";
    std::cout << "Legacy name                 -> canonical name\n";
    std::vector<std::pair<std::string, std::string> > mappings =
        apinames::allMappings();
    for (std::size_t i = 0; i < mappings.size(); ++i) {
        std::cout << "  " << mappings[i].first << " -> " << mappings[i].second << "\n";
    }
    std::cout << "\nCanonical-only APIs (registered directly in both engines):\n";
    std::vector<std::string> canonical = apinames::allCanonicalNames();
    for (std::size_t i = 0; i < canonical.size(); ++i) {
        std::cout << "  " << canonical[i] << "\n";
    }
    std::cout << "\nNew code: log.print, sys.run, fs.read, text.upper, net.get, "
                 "json.write, clock.now, check.email, io.write, conv.str, "
                 "conv.int, conv.len, err.make, err.type, err.range\n";
    std::cout << "Config: <security exec=\"off|argv|shell\" allow=\"...\" "
                 "exec-timeout=\"5000\"/>; <server live=\"on\"/>\n";
    return 0;
}

int cmdLint(const Config& config, const std::string& file) {
    (void)config;
    std::string text;
    std::string error;
    if (!readFile(file, text, error)) {
        std::cerr << "apex3: " << error << "\n";
        return 1;
    }

    Source source(file, text);
    Diagnostics diagnostics;
    TemplateScanner scanner(source, diagnostics);
    std::vector<TemplateSegment> segments = scanner.scan();

    // Naming hints: legacy names keep working, but point to the memorable
    // canonical `konu.eylem` address. Only server-side code counts, and
    // string/comment text is ignored so documentation pages stay quiet.
    std::string code;
    for (std::size_t i = 0; i < segments.size(); ++i) {
        if (segments[i].kind == SegmentKind::Text) continue;
        code += segments[i].content;
        code += '\n';
    }
    code = stripStringsAndComments(code);
    std::vector<std::pair<std::string, std::string> > mappings =
        apinames::allMappings();
    for (std::size_t i = 0; i < mappings.size(); ++i) {
        if (mappings[i].first == mappings[i].second) continue; // self-map
        if (containsIdentifier(code, mappings[i].first)) {
            std::cout << "apex3: hint: use " << mappings[i].second
                      << " instead of " << mappings[i].first << "\n";
        }
    }

    diagnostics.print(std::cout);

    if (diagnostics.hasErrors()) {
        std::cout << "apex3: " << diagnostics.errorCount() << " error(s) found\n";
        return 1;
    }

    std::size_t codeBlocks = 0;
    std::size_t echoBlocks = 0;
    for (std::size_t i = 0; i < segments.size(); ++i) {
        if (segments[i].kind == SegmentKind::Code) ++codeBlocks;
        if (segments[i].kind == SegmentKind::Echo) ++echoBlocks;
    }
    std::cout << "apex3: " << file << " is clean (" << segments.size()
              << " segment(s), " << codeBlocks << " code block(s), "
              << echoBlocks << " echo block(s))\n";
    return 0;
}

int cmdParse(const Config& config, const std::string& file) {
    (void)config;
    std::string text;
    std::string error;
    if (!readFile(file, text, error)) {
        std::cerr << "apex3: " << error << "\n";
        return 1;
    }

    Source source(file, text);
    Diagnostics diagnostics;
    TemplateScanner scanner(source, diagnostics);
    std::vector<TemplateSegment> segments = scanner.scan();

    TemplateParser parser(source, diagnostics);
    std::vector<StmtPtr> program = parser.parse(segments);

    diagnostics.print(std::cout);
    if (diagnostics.hasErrors()) {
        std::cout << "apex3: " << diagnostics.errorCount() << " error(s) found\n";
        return 1;
    }

    for (std::size_t i = 0; i < program.size(); ++i) {
        program[i]->print(std::cout);
        std::cout << "\n";
    }
    std::cout << "apex3: parsed " << program.size() << " statement(s)\n";
    return 0;
}

int cmdTokens(const Config& config, const std::string& file) {
    (void)config;
    std::string text;
    std::string error;
    if (!readFile(file, text, error)) {
        std::cerr << "apex3: " << error << "\n";
        return 1;
    }

    Source source(file, text);
    Diagnostics diagnostics;
    TemplateScanner scanner(source, diagnostics);
    std::vector<TemplateSegment> segments = scanner.scan();

    for (std::size_t i = 0; i < segments.size(); ++i) {
        const TemplateSegment& segment = segments[i];
        if (segment.kind == SegmentKind::Text) continue;
        Lexer lexer(source, segment.span, diagnostics);
        std::vector<Token> tokens = lexer.tokenize();
        for (std::size_t j = 0; j < tokens.size(); ++j) {
            if (tokens[j].type == TokenType::EndOfFile) continue;
            Position pos = source.positionAt(tokens[j].span.start);
            std::cout << pos.line << ":" << pos.column << " "
                      << tokenTypeName(tokens[j].type) << " '" << tokens[j].lexeme
                      << "'\n";
        }
    }

    diagnostics.print(std::cerr);
    if (diagnostics.hasErrors()) {
        std::cerr << "apex3: " << diagnostics.errorCount() << " error(s) found\n";
        return 1;
    }
    return 0;
}

int cmdRun(const Config& config, const std::string& file) {
    std::string text;
    std::string error;
    if (!readFile(file, text, error)) {
        std::cerr << "apex3: " << error << "\n";
        return 1;
    }

    Source source(file, text);
    Diagnostics diagnostics;
    TemplateScanner scanner(source, diagnostics);
    std::vector<TemplateSegment> segments = scanner.scan();

    Renderer renderer(source, diagnostics, std::cout,
                      makeImportResolver(config, file), NULL,
                      config.vm.enabled ? Engine::Bytecode : Engine::Tree,
                      &config);
    renderer.render(segments);
    renderer.runTimers();

    diagnostics.print(std::cerr);
    if (diagnostics.hasErrors()) {
        std::cerr << "apex3: " << diagnostics.errorCount() << " error(s) found\n";
        return 1;
    }
    return 0;
}

namespace {
void writeFile(const std::string& path, const std::string& content) {
    apex3::fs::writeFileBytes(path, content);
}
} // namespace

// Kod parÃ§asÄ±nÄ± biÃ§imlendirir (token tabanlÄ±).
std::string formatCode(const std::string& code, const std::string& fileName) {
    Source source(fileName, code);
    Diagnostics diagnostics;
    Lexer lexer(source, Span(0, static_cast<int>(code.size())), diagnostics);
    std::vector<Token> tokens = lexer.tokenize();
    std::ostringstream out;
    int depth = 0;
    auto indent = [&]() { for (int i = 0; i < depth; ++i) out << "    "; };
    bool atLineStart = true;
    for (std::size_t i = 0; i < tokens.size(); ++i) {
        Token t = tokens[i];
        if (t.type == TokenType::EndOfFile) break;
        std::string lex = t.lexeme;
        if (t.type == TokenType::RightBrace) {
            if (!atLineStart) out << "\n";
            --depth; if (depth < 0) depth = 0;
            indent();
            atLineStart = false;
        }
        if (atLineStart) indent();
        out << lex;
        atLineStart = false;
        Token next = (i + 1 < tokens.size()) ? tokens[i + 1] : Token();
        bool isOp = (t.type == TokenType::Plus || t.type == TokenType::Minus ||
                     t.type == TokenType::Star || t.type == TokenType::Slash ||
                     t.type == TokenType::Percent || t.type == TokenType::Assign ||
                     t.type == TokenType::EqualEqual || t.type == TokenType::BangEqual ||
                     t.type == TokenType::Less || t.type == TokenType::LessEqual ||
                     t.type == TokenType::Greater || t.type == TokenType::GreaterEqual ||
                     t.type == TokenType::AndAnd || t.type == TokenType::OrOr ||
                     t.type == TokenType::Power || t.type == TokenType::StrictEqual ||
                     t.type == TokenType::StrictBangEqual || t.type == TokenType::MatchOp ||
                     t.type == TokenType::Pipe || t.type == TokenType::RangeInclusive ||
                     t.type == TokenType::RangeExclusive || t.type == TokenType::BitAnd ||
                     t.type == TokenType::BitOr || t.type == TokenType::BitXor ||
                     t.type == TokenType::ShiftLeft || t.type == TokenType::ShiftRight ||
                     t.type == TokenType::AndAndAssign || t.type == TokenType::OrOrAssign);
        if (t.type == TokenType::LeftBrace) {
            out << "\n";
            ++depth;
            atLineStart = true;
        } else if (t.type == TokenType::Semicolon) {
            out << "\n";
            atLineStart = true;
        } else if (t.type == TokenType::RightBrace) {
            out << "\n";
            atLineStart = true;
        } else if (t.type == TokenType::Comma) {
            out << " ";
            atLineStart = false;
        } else if (isOp) {
            out << " ";
            atLineStart = false;
        } else if (t.type == TokenType::Dot) {
            atLineStart = false;
        } else {
            if (t.type != TokenType::LeftParen && t.type != TokenType::LeftBracket &&
                next.type != TokenType::Semicolon && next.type != TokenType::Comma &&
                next.type != TokenType::RightParen && next.type != TokenType::RightBracket &&
                next.type != TokenType::RightBrace && next.type != TokenType::Dot &&
                next.type != TokenType::EndOfFile && next.type != TokenType::LeftParen &&
                next.type != TokenType::LeftBracket) {
                out << " ";
            }
            atLineStart = false;
        }
    }
    return out.str();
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

namespace {
void collectTestFiles(const std::string& dir, std::vector<std::string>& out) {
    std::vector<fs::DirEntry> entries = fs::listDirectory(dir);
    for (std::size_t i = 0; i < entries.size(); ++i) {
        const std::string full = fs::join(dir, entries[i].name);
        if (entries[i].isDirectory) {
            collectTestFiles(full, out);
            continue;
        }
        const std::string ext = fs::extension(entries[i].name);
        if ((ext == ".apex3" || ext == ".apx3") &&
            entries[i].name.find(".test.") != std::string::npos) {
            out.push_back(full);
        }
    }
}
} // namespace

// Runs *.test.apex3 files in-process (no std::system, no hardcoded exe path).
// A test passes when it renders without errors; `test.eq/ok/no/fail` raise a
// runtime error on failure, which the diagnostics then report.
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
    std::cout << "  sablon: " << tmpl << "\n";
    std::cout << "  calistirmak icin: cd " << dir << " && apex3 serve\n";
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

bool findProjectConfig(std::string& path) {
    if (fs::isFile(Config::defaultFileName())) {
        path = Config::defaultFileName();
        return true;
    }
    return false;
}

bool loadConfig(const std::string& explicitPath, bool explicitGiven,
                Config& config, std::string& foundPath, std::string& error) {
    config = Config::defaults();
    if (explicitGiven) {
        foundPath = explicitPath;
        return config.loadFile(explicitPath, error);
    }
    if (!findProjectConfig(foundPath)) {
        return true; // no config file: defaults apply
    }
    return config.loadFile(foundPath, error);
}

PackageManager makeManager(const Config& config, bool global,
                           const std::string& foundPath) {
    return PackageManager(config, fs::currentDir(), foundPath, global);
}

int cmdInstall(const Config& config, bool global, const std::string& foundPath,
               const std::string& spec) {
    PackageManager manager = makeManager(config, global, foundPath);
    std::string error;
    bool ok;
    if (spec.empty()) {
        ok = manager.installFromConfig(error);
    } else {
        ok = manager.installSpec(spec, true, error);
    }
    if (!ok) {
        std::cerr << "apex3: " << error << "\n";
        return 1;
    }
    std::cout << "apex3: installed (" << (global ? "global" : "local") << ")\n";
    return 0;
}

int cmdRemove(const Config& config, bool global, const std::string& foundPath,
              const std::string& name) {
    if (name.empty()) {
        std::cerr << "apex3: -r requires a package name\n";
        return 1;
    }
    PackageManager manager = makeManager(config, global, foundPath);
    std::string error;
    if (!manager.remove(name, error)) {
        std::cerr << "apex3: " << error << "\n";
        return 1;
    }
    std::cout << "apex3: removed: " << name << "\n";
    return 0;
}

int cmdUpdate(const Config& config, bool global, const std::string& foundPath,
              const std::string& name) {
    PackageManager manager = makeManager(config, global, foundPath);
    std::string error;
    if (!manager.update(name, error)) {
        std::cerr << "apex3: " << error << "\n";
        return 1;
    }
    std::cout << "apex3: updated\n";
    return 0;
}

int cmdList(const Config& config, bool global, const std::string& foundPath) {
    PackageManager manager = makeManager(config, global, foundPath);
    std::vector<InstalledPackage> list = manager.installed();
    if (list.empty()) {
        std::cout << "apex3: no installed packages (" << manager.installDir() << ")\n";
        return 0;
    }
    std::cout << "apex3: " << manager.installDir() << "\n";
    for (std::size_t i = 0; i < list.size(); ++i) {
        std::cout << "  " << list[i].name << " " << list[i].version << "\n";
    }
    return 0;
}

int cmdSearch(const Config& config, bool global, const std::string& foundPath,
              const std::string& term) {
    PackageManager manager = makeManager(config, global, foundPath);
    std::string error;
    if (!manager.search(term, std::cout, error)) {
        std::cerr << "apex3: " << error << "\n";
        return 1;
    }
    return 0;
}

int cmdInfo(const Config& config, bool global, const std::string& foundPath,
            const std::string& name) {
    PackageManager manager = makeManager(config, global, foundPath);
    std::string error;
    if (!manager.info(name, std::cout, error)) {
        std::cerr << "apex3: " << error << "\n";
        return 1;
    }
    return 0;
}

int cmdPack(const Config& config, bool global, const std::string& foundPath,
            const std::string& outFile) {
    PackageManager manager = makeManager(config, global, foundPath);
    std::string output = outFile;
    if (output.empty()) output = "package.apackage";
    std::string error;
    if (!manager.pack(output, error)) {
        std::cerr << "apex3: " << error << "\n";
        return 1;
    }
    std::cout << "apex3: created: " << output << "\n";
    return 0;
}

// --- apex3 audit -------------------------------------------------------------
// Walks the configuration + the served tree and reports anything that would
// expose the deployment: files the server refuses to serve, credentials in
// plaintext, weak error/reporting settings, disabled rate limiting, an
// anonymous-vs-identified server, the available database drivers...
//
// Exit code: 0 = clean, 1 = warnings, 2 = critical findings (CI friendly).

namespace audit {

enum Level { kOk, kInfo, kWarn, kCritical };

struct Finding {
    Level level;
    std::string text;
};

const char* levelTag(Level level) {
    switch (level) {
    case kCritical: return "CRITICAL";
    case kWarn: return "WARNING ";
    case kInfo: return "info     ";
    default: return "ok       ";
    }
}

const char* levelName(Level level) {
    switch (level) {
    case kCritical: return "critical";
    case kWarn: return "warning";
    case kInfo: return "info";
    default: return "ok";
    }
}

std::string jsonEscape(const std::string& value) {
    static const char* hex = "0123456789abcdef";
    std::string out;
    out.reserve(value.size() + 2);
    for (std::size_t i = 0; i < value.size(); ++i) {
        unsigned char c = static_cast<unsigned char>(value[i]);
        switch (c) {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\b': out += "\\b"; break;
        case '\f': out += "\\f"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        default:
            if (c < 0x20) {
                out += "\\u00";
                out += hex[(c >> 4) & 0xF];
                out += hex[c & 0xF];
            } else {
                out += static_cast<char>(c);
            }
        }
    }
    return out;
}

// Collects `out` files under `dir` that match `patterns` (glob). Depth and
// count are capped so an audit of a huge tree still finishes instantly.
void scan(const std::string& dir, const std::vector<std::string>& patterns,
          int depth, int& budget, std::vector<std::string>& out) {
    if (depth < 0 || budget <= 0) return;
    std::vector<fs::DirEntry> entries = fs::listDirectory(dir);
    for (std::size_t i = 0; i < entries.size() && budget > 0; ++i) {
        const fs::DirEntry& entry = entries[i];
        std::string path = fs::join(dir, entry.name);
        if (entry.isDirectory) {
            bool hidden = !entry.name.empty() && entry.name[0] == '.';
            if (hidden) {
                // Report the hidden directory itself, then do not descend:
                // .git/.svn contents are noise, their existence is the point.
                if (budget > 0) {
                    out.push_back(fs::toForwardSlashes(path) + "/");
                    --budget;
                }
                continue;
            }
            if (entry.name == "apex3_packages") continue; // installed store
            scan(path, patterns, depth - 1, budget, out);
        } else {
            std::string lower = entry.name;
            for (std::size_t k = 0; k < lower.size(); ++k) {
                if (lower[k] >= 'A' && lower[k] <= 'Z') {
                    lower[k] = static_cast<char>(lower[k] + 32);
                }
            }
            for (std::size_t k = 0; k < patterns.size(); ++k) {
                if (server::globMatch(patterns[k], lower)) {
                    out.push_back(fs::toForwardSlashes(path));
                    --budget;
                    break;
                }
            }
        }
    }
}

} // namespace audit

int cmdAudit(const Config& config, const std::string& configFile,
             bool json = false) {
    using namespace audit;

    std::vector<Finding> findings;
    std::string root = fs::absolute(config.server.root);
    std::string rootSlash = fs::toForwardSlashes(root);

    if (!json) {
        std::cout << "apex3 audit - server " << APEX3_VERSION_STRING << "\n";
        std::cout << "  config : "
                  << (configFile.empty() ? "(defaults)" : configFile) << "\n";
        std::cout << "  root   : " << rootSlash << "\n";
        std::cout << "  listen : " << config.server.host << ":"
                  << config.server.port << "\n";
        std::cout << "  live   : " << (config.server.live ? "on" : "off") << "\n";
        std::cout << "  exec   : " << config.security.exec
                  << " (timeout=" << config.security.execTimeout << "ms, maxOutput="
                  << config.security.execMaxOutput << " bytes, allow="
                  << (config.security.execAllow.empty()
                          ? std::string("any")
                          : std::string("allowlist")) << ")\n";
        std::cout << "\n";
    }

    // --- 1. Files the server refuses to serve --------------------------------
    std::vector<std::string> patterns;
    patterns.push_back("config.xml");
    patterns.push_back(".env");
    patterns.push_back(".env.*");
    patterns.push_back("*.env");
    patterns.push_back("*.sql");
    patterns.push_back("*.db");
    patterns.push_back("*.sqlite");
    patterns.push_back("*.sqlite3");
    patterns.push_back("*.log");
    patterns.push_back("*.key");
    patterns.push_back("*.pem");
    patterns.push_back("*.bak");
    patterns.push_back("*.old");
    patterns.push_back("*.lock");

    int budget = 64;
    std::vector<std::string> sensitive;
    if (fs::isDirectory(root)) {
        scan(root, patterns, 3, budget, sensitive);
    } else {
        findings.push_back({kWarn, "served root does not exist: " + rootSlash});
    }

    bool configInRoot = false;
    if (fs::isFile(fs::join(root, "config.xml"))) configInRoot = true;

    if (sensitive.empty() && !configInRoot) {
        findings.push_back(
            {kOk, "no credential/database/backup files inside the served root"});
    } else {
        for (std::size_t i = 0; i < sensitive.size(); ++i) {
            bool blocked = server::isDeniedPath(
                config, sensitive[i].substr(
                            sensitive[i].find(rootSlash) == 0
                                ? rootSlash.size() + (rootSlash.back() == '/' ? 0 : 1)
                                : 0));
            if (blocked) {
                findings.push_back({kInfo, "blocked by the deny list (served as 404): " +
                                               sensitive[i]});
            } else {
                findings.push_back({kWarn, "sensitive file inside the web root: " +
                                               sensitive[i]});
            }
        }
        if (configInRoot) {
            findings.push_back(
                {kInfo,
                 "config.xml sits inside the served root â€” the server answers "
                 "404 for it; keep credentials out of the web root anyway"});
        }
    }

    // --- 2. Network exposure -------------------------------------------------
    if (config.server.host == "0.0.0.0" || config.server.host == "*" ||
        config.server.host.empty()) {
        findings.push_back(
            {kWarn, "listening on every interface (" +
                        (config.server.host.empty() ? std::string("0.0.0.0")
                                                    : config.server.host) +
                        ") â€” put a firewall or reverse proxy in front"});
    } else if (fs::isLoopbackAddress(config.server.host)) {
        findings.push_back({kOk, "listening on loopback only (" +
                                     config.server.host + ")"});
    } else {
        findings.push_back({kInfo, "listening on " + config.server.host});
    }

    if (config.security.hosts.empty()) {
        findings.push_back({kOk,
                            "Host header allowlist active (DNS-rebinding "
                            "protection) â€” defaults in effect"});
    } else if (config.security.hosts.size() == 1 &&
               config.security.hosts[0] == "*") {
        findings.push_back({kWarn, "Host header check disabled (hosts=\"*\")"});
    }

    // --- 3. Rate limiting ----------------------------------------------------
    if (config.security.rateLimit <= 0) {
        findings.push_back({kWarn,
                            "rate limiting is OFF â€” enable it with "
                            "<security rate=\"300\" window=\"60\"/>"});
    } else {
        findings.push_back({kOk, "rate limiting: " +
                                     std::to_string(config.security.rateLimit) +
                                     " requests / " +
                                     std::to_string(config.security.rateWindow) +
                                     "s, ban " +
                                     std::to_string(config.security.rateBan) +
                                     "s"});
    }

    // --- 4. Error reporting --------------------------------------------------
    if (config.errors.detail == "always") {
        findings.push_back({kWarn,
                            "errors detail=\"always\" â€” file paths and source "
                            "lines are shown to remote visitors too"});
    } else if (config.errors.detail == "never") {
        findings.push_back({kOk, "errors detail=\"never\" (generic pages for "
                                 "everybody)"});
    } else {
        findings.push_back({kOk,
                            "errors detail=\"local\" â€” full detail for "
                            "loopback clients only"});
    }
    if (config.errors.mode == "report") {
        findings.push_back({kInfo,
                            "errors mode=\"report\" â€” errors keep serving with "
                            "the overlay instead of crashing"});
    } else {
        findings.push_back({kInfo, "errors mode=\"throw\" â€” first error is "
                                   "fatal"});
    }

    // --- 5. Session ----------------------------------------------------------
    if (config.session.enabled) {
        if (config.sessionSecret().empty()) {
            if (config.session.configured) {
                // <session> is spelled out, so sessions are meant to be used.
                findings.push_back(
                    {kWarn,
                     "<session> is configured but has no signing secret â€” "
                     "anyone can forge the apex3_session cookie; set "
                     "secret-env=\"APEX3_SESSION_SECRET\" or secret-file="});
            } else {
                findings.push_back(
                    {kInfo,
                     "sessions are unsigned (no <session secret.../> yet) â€” "
                     "add secret-env= or secret-file= once you start using "
                     "setSession()"});
            }
        } else {
            std::string secretSource = "config.xml";
            if (!config.session.secretEnv.empty()) {
                secretSource =
                    "environment variable " + config.session.secretEnv;
            } else if (!config.session.secretFile.empty()) {
                secretSource = "file " + config.session.secretFile;
            }
            findings.push_back(
                {kOk, "session cookies are signed (HMAC-SHA256) â€” secret from " +
                          secretSource});
        }
        if (!config.session.secure) {
            findings.push_back({kInfo,
                                "session cookie has no Secure flag (fine for "
                                "local http, set secure=\"true\" behind TLS)"});
        }
    } else {
        findings.push_back({kInfo, "sessions are disabled"});
    }

    // --- 6. Credentials in the config ---------------------------------------
    bool plaintext = false;
    for (std::size_t i = 0; i < config.database.connections.size(); ++i) {
        if (config.database.connections[i].hasPasswordText) {
            plaintext = true;
            findings.push_back(
                {kWarn, "connection '" + config.database.connections[i].name +
                            "' stores its password in plaintext in config.xml â€” "
                            "use password-env= or password-file="});
        }
    }
    if (!plaintext && !config.database.connections.empty()) {
        findings.push_back({kOk, std::to_string(config.database.connections.size()) +
                                     " database connection(s), none with a "
                                     "plaintext password"});
    }

    // --- 7. Log --------------------------------------------------------------
    if (config.log.enabled && !config.log.file.empty()) {
        findings.push_back({kOk, "access log: " +
                                     fs::toForwardSlashes(config.log.file) +
                                     (config.log.format == "combined"
                                          ? " (combined)"
                                          : " (common)")});
    } else {
        findings.push_back({kInfo, "access log disabled (<log enabled=\"true\" "
                                   "file=\"access.log\"/>)"});
    }

    // --- 8. Identity + headers ----------------------------------------------
    findings.push_back(config.server.identity
                           ? Finding{kOk,
                                     "server identity ON â€” Server / "
                                     "X-Powered-By headers and the "
                                     "window.Apex3 console script are sent"}
                           : Finding{kOk,
                                     "server identity OFF â€” anonymous "
                                     "responses (<server identity=\"off\"/>)"});
    if (config.security.nosniff) {
        findings.push_back({kOk,
                            "X-Content-Type-Options: nosniff, X-Frame-Options: " +
                                (config.security.frameOptions.empty()
                                     ? std::string("(off)")
                                     : config.security.frameOptions)});
    } else {
        findings.push_back({kWarn, "X-Content-Type-Options: nosniff disabled"});
    }
    if (config.security.cspNonce) {
        findings.push_back({kOk,
                            "nonce-based Content-Security-Policy generated "
                            "per HTML response (<security csp=\"nonce\"/>)"});
    } else if (config.security.contentSecurityPolicy.empty()) {
        findings.push_back({kWarn,
                            "no Content-Security-Policy - use "
                            "<security csp=\"nonce\"/> or set a static policy"});
    } else {
        findings.push_back({kOk, "Content-Security-Policy set"});
    }
    if (config.security.hsts) {
        findings.push_back({kOk, "HSTS enabled"});
    } else {
        findings.push_back({kInfo,
                            "HSTS off (enable with <security><headers "
                            "hsts=\"true\"/></security> once behind TLS)"});
    }

    // --- 9. Database drivers -------------------------------------------------
    std::vector<std::string> drivers = availableDbDrivers();
    std::string driverList;
    for (std::size_t i = 0; i < drivers.size(); ++i) {
        if (i) driverList += ", ";
        driverList += drivers[i];
    }
    findings.push_back({kInfo, "database drivers in this build: " + driverList});
    if (!isDbDriverAvailable("mysql") &&
        config.database.defaultName.empty() == false) {
        for (std::size_t i = 0; i < config.database.connections.size(); ++i) {
            std::string d = config.database.connections[i].driver;
            if ((d == "mysql" || d == "mariadb") && !isDbDriverAvailable(d)) {
                findings.push_back({kCritical,
                                    "connection '" +
                                        config.database.connections[i].name +
                                        "' needs the mysql driver, which is "
                                        "not compiled in (build with "
                                        "APEX3_WITH_MARIADB, or use "
                                        "driver=\"odbc\")"});
            }
        }
    }

    // --- 10. Process execution hardening -------------------------------------
    if (config.security.exec == "off") {
        findings.push_back({kOk, "process execution disabled (exec=\"off\")"});
    } else if (config.security.exec == "shell" &&
               config.security.execAllow.empty()) {
        findings.push_back({kWarn,
                            "exec=\"shell\" without an allowlist is risky - "
                            "prefer exec=\"argv\" or set allow=\"...\""});
    } else {
        findings.push_back({kOk, "process execution policy: " +
                                     config.security.exec +
                                     (config.security.execAllow.empty()
                                          ? std::string(" (no allowlist)")
                                          : std::string(" (allowlist)"))});
    }
    if (config.security.exec != "off") {
        findings.push_back(config.security.execEnvClean
                               ? Finding{kOk, "child processes get a cleaned "
                                              "environment (env=\"clean\")"}
                               : Finding{kWarn,
                                         "child processes inherit every "
                                         "environment variable - use env=\"clean\""});
        findings.push_back(config.security.execKillTree
                               ? Finding{kOk, "kill-tree enabled for children"}
                               : Finding{kWarn,
                                         "kill-tree disabled - descendants "
                                         "may survive a timeout"});
        findings.push_back(config.security.execLog
                               ? Finding{kOk, "exec audit log enabled"}
                               : Finding{kInfo,
                                         "exec audit log disabled - use "
                                         "exec-log=\"on\" to record children"});
    }

    // --- 11. Request limits ---------------------------------------------------
    findings.push_back(config.security.maxBody <= 8 * 1024 * 1024
                           ? Finding{kOk, "request body limit: " +
                                              std::to_string(
                                                  config.security.maxBody) +
                                              " bytes"}
                           : Finding{kWarn,
                                     "request body limit is very high (" +
                                         std::to_string(config.security.maxBody) +
                                         " bytes)"});
    findings.push_back(config.security.maxHeader <= 64 * 1024
                           ? Finding{kOk, "request header limit: " +
                                              std::to_string(
                                                  config.security.maxHeader) +
                                              " bytes"}
                           : Finding{kWarn,
                                     "request header limit is very high (" +
                                         std::to_string(
                                             config.security.maxHeader) +
                                         " bytes)"});
    findings.push_back(config.security.maxUrl <= 8 * 1024
                           ? Finding{kOk, "request target limit: " +
                                              std::to_string(config.security.maxUrl) +
                                              " bytes"}
                           : Finding{kWarn,
                                     "request target limit is very high (" +
                                         std::to_string(config.security.maxUrl) +
                                         " bytes)"});
    findings.push_back(config.security.readTimeout > 0 &&
                               config.security.readTimeout <= 15000
                           ? Finding{kOk,
                                     "request read timeout: " +
                                         std::to_string(
                                             config.security.readTimeout) +
                                         "ms"}
                           : Finding{kWarn,
                                     "request read timeout is missing or "
                                     "too permissive (" +
                                         std::to_string(
                                             config.security.readTimeout) +
                                         "ms)"});

    // --- 12. CSRF + live socket ----------------------------------------------
    findings.push_back(config.security.csrf
                           ? Finding{kOk,
                                     "CSRF helpers enabled (csrf.token() / "
                                     "csrf.verify())"}
                           : Finding{kInfo,
                                     "CSRF helpers disabled - use "
                                     "<security csrf=\"on\"/> for form posts"});
    findings.push_back(
        config.security.wsOrigin != "*"
            ? Finding{kOk, "WebSocket origin policy: " +
                               (config.security.wsOrigin.empty()
                                    ? std::string("self")
                                    : config.security.wsOrigin)}
            : Finding{kWarn, "WebSocket origin check disabled (ws-origin=\"*\")"});
    if (config.security.wsToken) {
        findings.push_back({kOk, "live-reload WebSocket token enabled"});
    } else if (config.server.live) {
        findings.push_back({kWarn,
                            "live reload is on but ws-token is off - any "
                            "site can open the debug socket"});
    } else {
        findings.push_back({kInfo, "WebSocket token disabled (live reload off)"});
    }
    if (config.session.enabled && !config.session.secure &&
        !fs::isLoopbackAddress(config.server.host)) {
        findings.push_back({kWarn,
                            "session cookie is not Secure on a public "
                            "listener - use <session secure=\"true\"/> with TLS"});
    }

    // --- report ---------------------------------------------------------------
    int criticals = 0, warnings = 0, infos = 0, oks = 0;
    for (std::size_t i = 0; i < findings.size(); ++i) {
        switch (findings[i].level) {
        case kCritical: ++criticals; break;
        case kWarn: ++warnings; break;
        case kInfo: ++infos; break;
        default: ++oks; break;
        }
    }

    if (json) {
        auto j = [](const std::string& s) { return jsonEscape(s); };
        std::cout << "{\n"
                  << "  \"version\": \"" << APEX3_VERSION_STRING << "\",\n"
                  << "  \"config\": \"" << j(configFile) << "\",\n"
                  << "  \"root\": \"" << j(rootSlash) << "\",\n"
                  << "  \"listen\": {\"host\": \"" << j(config.server.host)
                  << "\", \"port\": " << config.server.port << "},\n"
                  << "  \"settings\": {\n"
                  << "    \"live\": " << (config.server.live ? "true" : "false")
                  << ",\n"
                  << "    \"exec\": \"" << j(config.security.exec) << "\",\n"
                  << "    \"execAllow\": "
                  << (config.security.execAllow.empty() ? "false" : "true")
                  << ",\n"
                  << "    \"execEnvClean\": "
                  << (config.security.execEnvClean ? "true" : "false")
                  << ",\n"
                  << "    \"execKillTree\": "
                  << (config.security.execKillTree ? "true" : "false")
                  << ",\n"
                  << "    \"execLog\": "
                  << (config.security.execLog ? "true" : "false")
                  << ",\n"
                  << "    \"maxBody\": " << config.security.maxBody << ",\n"
                  << "    \"maxHeader\": " << config.security.maxHeader << ",\n"
                  << "    \"maxUrl\": " << config.security.maxUrl << ",\n"
                  << "    \"readTimeout\": " << config.security.readTimeout
                  << ",\n"
                  << "    \"cspNonce\": "
                  << (config.security.cspNonce ? "true" : "false")
                  << ",\n"
                  << "    \"csrf\": " << (config.security.csrf ? "true" : "false")
                  << ",\n"
                  << "    \"wsOrigin\": \"" << j(config.security.wsOrigin)
                  << "\",\n"
                  << "    \"wsToken\": "
                  << (config.security.wsToken ? "true" : "false") << "\n"
                  << "  },\n"
                  << "  \"summary\": {\"ok\": " << oks << ", \"info\": " << infos
                  << ", \"warning\": " << warnings
                  << ", \"critical\": " << criticals
                  << ", \"status\": \""
                  << (criticals > 0 ? "critical"
                                    : (warnings > 0 ? "warning" : "clean"))
                  << "\"},\n"
                  << "  \"findings\": [\n";
        for (std::size_t i = 0; i < findings.size(); ++i) {
            std::cout << "    {\"level\": \""
                      << levelName(findings[i].level) << "\", \"message\": \""
                      << j(findings[i].text) << "\"}"
                      << (i + 1 < findings.size() ? "," : "") << "\n";
        }
        std::cout << "  ]\n}\n";
    } else {
        for (std::size_t i = 0; i < findings.size(); ++i) {
            if (findings[i].level == kOk) continue;
            std::cout << "[" << levelTag(findings[i].level) << "] "
                      << findings[i].text << "\n";
        }
        std::cout << "\n" << oks << " ok, " << warnings << " warning(s), "
                  << criticals << " critical\n";
    }
    if (criticals > 0) return 2;
    if (warnings > 0) return 1;
    return 0;
}

} // namespace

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

int main(int argc, char** argv) {
    if (argc > 0 && argv[0]) gSelf = argv[0];
    std::string configPath;
    bool configGiven = false;
    bool global = false;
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

    // The self-extracting installer binary (Apex3-Setup-*.exe) carries its
    // own package; if the first argument is an option, all arguments belong
    // to installer mode:
    //   Apex3-Setup-0.1.0-win64.exe --install-dir D:\Apex3 --quiet
    if (!args.empty() && !args[0].empty() && args[0][0] == '-') {
        std::string selfPath;
        if (SelfExtract::selfPath(selfPath) && SelfExtract::hasPayload(selfPath)) {
            return cmdSelfInstall(args);
        }
    }

    for (std::size_t i = 0; i < args.size(); ++i) {
        const std::string& arg = args[i];
        bool hasNext = i + 1 < args.size();

        if (arg == "-h" || arg == "--help") {
            printUsage(std::cout);
            return 0;
        }
        if (arg == "-v" || arg == "--version") {
            return cmdVersion();
        }
        if (arg == "-g" || arg == "--global") {
            global = true;
            continue;
        }
        if (arg == "--vm") {
            engineOverride = 1;
            continue;
        }
        if (arg == "--tree") {
            engineOverride = 0;
            continue;
        }
        if (arg == "--config" || arg == "-c") {
            if (!hasNext) {
                std::cerr << "apex3: --config requires a path\n";
                return 1;
            }
            configPath = args[++i];
            configGiven = true;
            continue;
        }
        if (arg == "--registry") {
            if (!hasNext) {
                std::cerr << "apex3: --registry requires a URL\n";
                return 1;
            }
            registryUrl = args[++i];
            continue;
        }
        if (arg == "--tls-cert") {
            if (!hasNext) { std::cerr << "apex3: --tls-cert requires a path\n"; return 1; }
            tlsCert = args[++i];
            continue;
        }
        if (arg == "--tls-key") {
            if (!hasNext) { std::cerr << "apex3: --tls-key requires a path\n"; return 1; }
            tlsKey = args[++i];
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
        if (arg == "--write") {
            fmtWrite = true;
            continue;
        }
        if (arg == "--json") {
            auditJson = true;
            continue;
        }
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
        if (arg == "-ls" || arg == "--list") {
            command = "list";
            continue;
        }

        if (command.empty() && arg == "selfinstall") {
            // Installer options (--scope, --install-dir, --extract-to, ...)
            // are passed through as-is.
            command = "selfinstall";
            extraArgs.assign(args.begin() + static_cast<long>(i) + 1, args.end());
            break;
        }

        if (command.empty()) {
            command = arg;
        } else if (arg1.empty()) {
            arg1 = arg;
        } else if (arg2.empty()) {
            arg2 = arg;
        } else {
            std::cerr << "apex3: unexpected argument '" << arg << "'\n";
            return 1;
        }
    }

    if (command.empty()) {
        // No command given and the file carries its own package: it's the
        // installer (Apex3-Setup-*.exe); double-clicking self-installs.
        std::string selfPath;
        if (SelfExtract::selfPath(selfPath) && SelfExtract::hasPayload(selfPath)) {
            return cmdSelfInstall(extraArgs);
        }
        printUsage(std::cout);
        return 0;
    }
    if (command == "version") return cmdVersion();
    if (command == "help") {
        if (arg1 == "api") return cmdHelpApi();
        return cmdHelp(arg1);
    }
    if (command == "examples") return cmdExamples(arg1);
    if (command == "selfinstall") return cmdSelfInstall(extraArgs);

    Config config;
    std::string foundPath;
    std::string configError;
    if (!loadConfig(configPath, configGiven, config, foundPath, configError)) {
        if (configGiven) {
            std::cerr << "apex3: " << configError << "\n";
            return 1;
        }
        std::cerr << "apex3: warning: " << configError << " (using defaults)\n";
        foundPath.clear();
    }
    if (!registryUrl.empty()) {
        // An explicit registry replaces config/env entries: production can pin
        // a single signed release index without touching config.xml.
        config.packages.registries.assign(1, registryUrl);
    }

    if (command == "db") return cmdDb(config, arg1, arg2);

    if (engineOverride == 1) config.vm.enabled = true;
    if (engineOverride == 0) config.vm.enabled = false;

    // Sensible defaults: servers never spawn processes; local commands may
    // run argv programs. An explicit <security exec="..."/> always wins.
    if (!config.security.execSet) {
        config.security.exec = (command == "serve" || command == "dev")
                                   ? "off" : "argv";
    }

    if (command == "run") {
        if (arg1.empty()) { std::cerr << "apex3: run requires a file\n"; return 1; }
        return cmdRun(config, arg1);
    }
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
    if (command == "serve") return cmdServe(config, arg1, tlsCert, tlsKey);
    if (command == "dev") {
        config.server.live = true;
        return cmdServe(config, arg1, tlsCert, tlsKey);
    }
    if (command == "init" || command == "new") return cmdInit(arg1, initTemplate, initName);
    if (command == "fmt") return cmdFmt(arg1, fmtWrite);
    if (command == "test") return cmdTest(config, arg1);
    if (command == "audit") {
        // `foundPath` is where the config was actually discovered from when
        // no -c was given; empty means "pure defaults".
        return cmdAudit(config, configPath.empty() ? foundPath : configPath,
                        auditJson);
    }
    if (command == "install") return cmdInstall(config, global, foundPath, arg1);
    if (command == "remove") return cmdRemove(config, global, foundPath, arg1);
    if (command == "update") return cmdUpdate(config, global, foundPath, arg1);
    if (command == "list") return cmdList(config, global, foundPath);
    if (command == "search") return cmdSearch(config, global, foundPath, arg1);
    if (command == "info") return cmdInfo(config, global, foundPath, arg1);
    if (command == "pack") return cmdPack(config, global, foundPath, arg1);
    if (command == "repl") return cmdRepl(config);

    if (command == "pkg") {
        std::string sub = arg1;
        std::string name = arg2;
        if (sub.empty() || sub == "list" || sub == "ls") return cmdList(config, global, foundPath);
        if (sub == "install" || sub == "i") return cmdInstall(config, global, foundPath, name);
        if (sub == "remove" || sub == "r") return cmdRemove(config, global, foundPath, name);
        if (sub == "update" || sub == "u") return cmdUpdate(config, global, foundPath, name);
        if (sub == "search") return cmdSearch(config, global, foundPath, name);
        if (sub == "info") return cmdInfo(config, global, foundPath, name);
        if (sub == "pack") return cmdPack(config, global, foundPath, name.empty() ? std::string() : name);
        std::cerr << "apex3: unknown pkg subcommand '" << sub << "'\n";
        return 1;
    }

    std::cerr << "apex3: unknown command '" << command << "'\n";
    printUsage(std::cerr);
    return 1;
}



