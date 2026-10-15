#include <cstdlib>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

#include "apex3/apex3.h"
#include "ast/Ast.h"
#include "common/Diagnostics.h"
#include "common/Fs.h"
#include "common/Source.h"
#include "config/Config.h"
#include "interp/ImportResolver.h"
#include "interp/Renderer.h"
#include "lexer/Lexer.h"
#include "packages/PackageManager.h"
#include "parser/TemplateParser.h"
#include "server/HttpServer.h"
#include "template/TemplateScanner.h"

using namespace apex3;

namespace {

bool readFile(const std::string& path, std::string& out, std::string& error) {
    if (!fs::readFileBytes(path, out)) {
        error = "cannot open file: " + path;
        return false;
    }
    return true;
}

void printUsage(std::ostream& out) {
    out << "Apex3 " << APEX3_VERSION_STRING << " - web + server-side language runtime\n\n";
    out << "Usage: apex3 <command> [options]\n\n";
    out << "Language:\n";
    out << "  run <file>          Execute and render an .apex3/.apx3 template\n";
    out << "  lint <file>         Check a template for structural problems\n";
    out << "  parse <file>        Lex and parse server-side code, print the AST\n";
    out << "  tokens <file>       Print the token stream of server-side code\n";
    out << "  serve [port]        Start the live HTTP server (hot reload)\n\n";
    out << "Packages (node-like):\n";
    out << "  -i [name|url|file]  Install (no arg: install from config.xml)\n";
    out << "  -r <name>           Remove a package\n";
    out << "  -u [name]           Update one or all packages\n";
    out << "  -ls                 List installed packages\n";
    out << "  search <term>       Search configured registries\n";
    out << "  info <name>         Show package details\n";
    out << "  pack [out.apackage] Pack the project into a .apackage\n\n";
    out << "Global options:\n";
    out << "  -g, --global        Operate on the global package store\n";
    out << "  --config <path>     Use a specific config.xml\n";
    out << "  --vm                Force the bytecode VM engine\n";
    out << "  --tree              Force the tree-walking interpreter\n";
    out << "  version | help\n";
}

int cmdVersion() {
    std::cout << "Apex3 " << APEX3_VERSION_STRING << "\n";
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
                      config.vm.enabled ? Engine::Bytecode : Engine::Tree);
    renderer.render(segments);

    diagnostics.print(std::cerr);
    if (diagnostics.hasErrors()) {
        std::cerr << "apex3: " << diagnostics.errorCount() << " error(s) found\n";
        return 1;
    }
    return 0;
}

int cmdServe(const Config& config, const std::string& portArg) {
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
    if (!httpServer.start(config.server.host, port, error)) {
        std::cerr << "apex3: " << error << "\n";
        return 1;
    }

    std::cout << "apex3: serving " << fs::absolute(root) << " at http://"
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
    std::cout << "apex3: kaldirildi: " << name << "\n";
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
    std::cout << "apex3: guncellendi\n";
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

} // namespace

int main(int argc, char** argv) {
    std::string configPath;
    bool configGiven = false;
    bool global = false;
    std::string command;
    std::string arg1;
    int engineOverride = -1;

    std::vector<std::string> args(argv + 1, argv + argc);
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
        if (arg == "--config") {
            if (!hasNext) {
                std::cerr << "apex3: --config requires a path\n";
                return 1;
            }
            configPath = args[++i];
            configGiven = true;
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

        if (command.empty()) {
            command = arg;
        } else if (arg1.empty()) {
            arg1 = arg;
        } else {
            std::cerr << "apex3: unexpected argument '" << arg << "'\n";
            return 1;
        }
    }

    if (command.empty()) {
        printUsage(std::cout);
        return 0;
    }
    if (command == "version") return cmdVersion();
    if (command == "help") {
        printUsage(std::cout);
        return 0;
    }

    Config config;
    std::string foundPath;
    std::string configError;
    if (!loadConfig(configPath, configGiven, config, foundPath, configError)) {
        if (configGiven) {
            std::cerr << "apex3: " << configError << "\n";
            return 1;
        }
        std::cerr << "apex3: uyari: " << configError << " (varsayilanlar kullaniliyor)\n";
        foundPath.clear();
    }

    if (engineOverride == 1) config.vm.enabled = true;
    if (engineOverride == 0) config.vm.enabled = false;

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
    if (command == "serve") return cmdServe(config, arg1);
    if (command == "install") return cmdInstall(config, global, foundPath, arg1);
    if (command == "remove") return cmdRemove(config, global, foundPath, arg1);
    if (command == "update") return cmdUpdate(config, global, foundPath, arg1);
    if (command == "list") return cmdList(config, global, foundPath);
    if (command == "search") return cmdSearch(config, global, foundPath, arg1);
    if (command == "info") return cmdInfo(config, global, foundPath, arg1);
    if (command == "pack") return cmdPack(config, global, foundPath, arg1);

    std::cerr << "apex3: unknown command '" << command << "'\n";
    printUsage(std::cerr);
    return 1;
}
