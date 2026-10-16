#include <cstdlib>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

#include "common/Platform.h"

#include "apex3/apex3.h"
#include "ast/Ast.h"
#include "common/Diagnostics.h"
#include "common/Db.h"
#include "common/Embedded.h"
#include "common/Fs.h"
#include "common/Source.h"
#include "config/Config.h"
#include "interp/ImportResolver.h"
#include "interp/Renderer.h"
#include "lexer/Lexer.h"
#include "packages/PackageManager.h"
#include "packages/SelfExtract.h"
#include "parser/TemplateParser.h"
#include "server/HttpServer.h"
#include "server/Security.h"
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
    out << "  serve [port]        Start the live HTTP server (hot reload)\n";
    out << "  audit               Security audit of config + served tree\n\n";
    out << "Built-in reference (docs and samples compiled into this file):\n";
    out << "  help [topic]        List topics, or print one (language, database,\n";
    out << "                      packages, roadmap, readme, header)\n";
    out << "  examples [name]     List the bundled sample pages, or print one\n";
    out << "  selfinstall         Unpack and install this executable (setup build)\n\n";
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
        std::cerr << "apex3: bilinmeyen konu '" << topic << "'\n\n";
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

// `Apex3-Setup-<surum>-<arch>.exe` dosyasinin kendisi: exe + ekli ZIP.
// Komut verilmediginde (cift tiklaninca) kendini kurar; `--extract-to`
// verilirse yalnizca dosyalari acar.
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
                         "Kurulum dosyasinin paketini acar ve install.ps1'i\n"
                         "calistirir; --extract-to verilirse yalnizca dosyalari\n"
                         "acar. Kendinde paket tasiyan ikili oldugu icin\n"
                         "secenekler dogrudan da verilebilir:\n"
                         "  Apex3-Setup-0.1.0-win64.exe --install-dir D:\\Apex3\n";
#else
                         "Kendinde paket tasiyan ikili oldugunda paketi acip\n"
                         "install.sh'i calistirir. Tar.gz paketinde ikili\n"
                         "paket kokune konulur ve yanindaki install.sh calisir;\n"
                         "--extract-to yalnizca kendi kendine acilan paketlerde\n"
                         "gecerlidir.\n";
#endif
            return 0;
        }
        if (arg == "--quiet" || arg == "-q") { quiet = true; continue; }
        if (arg == "--no-path") { noPath = true; continue; }
        if (arg == "--scope" && hasNext) { scope = args[++i]; continue; }
        if (arg == "--install-dir" && hasNext) { installDir = args[++i]; continue; }
        if (arg == "--extract-to" && hasNext) { extractTo = args[++i]; continue; }
        std::cerr << "apex3: selfinstall: bilinmeyen secenek '" << arg << "'\n";
        return 1;
    }
    if (!scope.empty() && scope != "user" && scope != "machine") {
        std::cerr << "apex3: selfinstall: --scope 'user' veya 'machine' olmali\n";
        return 1;
    }

    std::string selfPath;
    if (!SelfExtract::selfPath(selfPath)) {
        std::cerr << "apex3: calistirilabilir dosyanin yolu belirlenemedi\n";
        return 1;
    }

    std::string error;
    if (!extractTo.empty()) {
        if (!SelfExtract::extract(selfPath, extractTo, error)) {
            std::cerr << "apex3: " << error << "\n";
            return 1;
        }
        std::cout << "Kurulum dosyalari acildi: " << extractTo << "\n";
        return 0;
    }

    if (!SelfExtract::hasPayload(selfPath)) {
#ifndef _WIN32
        // Linux paketi (tar.gz) kendi kendine acilan bir exe degildir; ikili
        // paket kokune koyulur (`<paket>/bin/apex3`) ve `install.sh` orada
        // durur. `apex3 selfinstall` bu duzende betigi calistirir.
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
                std::cerr << "apex3: kurulum betigi calistirilamadi: " << script
                          << "\n";
            }
            return code;
        }
#endif
        std::cerr << "apex3: bu ikilide kurulum paketi yok (" << error << ")\n";
#ifdef _WIN32
        std::cerr << "apex3: kendini kuran dosya 'Apex3-Setup-<surum>-<arch>.exe' "
                     "olarak adlandirilir;\n"
                  << "       belgeler ve ornekler yine de 'apex3 help' ile icinde.\n";
#else
        std::cerr << "apex3: Linux paketi 'apex3-<surum>-linux-x64.tar.gz' olarak "
                     "dagitilir;\n"
                  << "       arsivi acip 'sh install.sh' ile kurun. Belgeler ve "
                     "ornekler yine de\n"
                  << "       'apex3 help' ile ikilinin icindedir.\n";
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
        std::cerr << "apex3: kurulum paketi 'install.ps1' icermiyor: " << selfPath << "\n";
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
    // POSIX paketinde kurulum betigi `install.sh` olur (Faz 18 / Linux).
    const std::string script = fs::join(stage, "install.sh");
    if (!fs::isFile(script)) {
        std::cerr << "apex3: kurulum paketi 'install.sh' icermiyor: " << selfPath << "\n";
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

    if (!quiet) std::cout << "Apex3 kuruluyor...\n\n";
    int code = SelfExtract::run(commandLine);
    if (code < 0) {
        std::cerr << "apex3: kurulum betigi calistirilamadi: " << runner << "\n";
    }

    // Gecici acma dizini; betik dosyalari kopyaladiktan sonra silinebilir.
    for (int attempt = 0; attempt < 10 && fs::exists(stage); ++attempt) {
        fs::removeDirectoryRecursive(stage);
        if (fs::exists(stage)) platform::sleepMs(200);
    }

    if (!quiet && code == 0) {
        std::cout << "\nApex3 kuruldu. Yeni bir terminalde 'apex3 version' deneyin.\n";
    }
    // "Taze konsol" sezgisi yerine deterministik kural: hic secenek verilmemis
    // (yani kullanici dosyaya cift tiklamis) ve stdin bir konsolsa pencere
    // acik birakilir; kabuktan/CI'dan cagrilan surec stdin'i konsol bulamaz
    // ya da secenek tasir, boylece otomasyon beklemez.
    if (args.empty() && SelfExtract::looksInteractive()) {
        std::cout << "\nKapatmak icin bir tusa basin...";
        std::cin.get();
    }
    return code;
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
                      config.vm.enabled ? Engine::Bytecode : Engine::Tree,
                      &config);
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

int cmdAudit(const Config& config, const std::string& configFile) {
    using namespace audit;

    std::vector<Finding> findings;
    std::string root = fs::absolute(config.server.root);
    std::string rootSlash = fs::toForwardSlashes(root);

    std::cout << "apex3 audit — server " << APEX3_VERSION_STRING << "\n";
    std::cout << "  config : "
              << (configFile.empty() ? "(defaults)" : configFile) << "\n";
    std::cout << "  root   : " << rootSlash << "\n";
    std::cout << "  listen : " << config.server.host << ":"
              << config.server.port << "\n\n";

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
                 "config.xml sits inside the served root — the server answers "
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
                        ") — put a firewall or reverse proxy in front"});
    } else if (fs::isLoopbackAddress(config.server.host)) {
        findings.push_back({kOk, "listening on loopback only (" +
                                     config.server.host + ")"});
    } else {
        findings.push_back({kInfo, "listening on " + config.server.host});
    }

    if (config.security.hosts.empty()) {
        findings.push_back({kOk,
                            "Host header allowlist active (DNS-rebinding "
                            "protection) — defaults in effect"});
    } else if (config.security.hosts.size() == 1 &&
               config.security.hosts[0] == "*") {
        findings.push_back({kWarn, "Host header check disabled (hosts=\"*\")"});
    }

    // --- 3. Rate limiting ----------------------------------------------------
    if (config.security.rateLimit <= 0) {
        findings.push_back({kWarn,
                            "rate limiting is OFF — enable it with "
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
                            "errors detail=\"always\" — file paths and source "
                            "lines are shown to remote visitors too"});
    } else if (config.errors.detail == "never") {
        findings.push_back({kOk, "errors detail=\"never\" (generic pages for "
                                 "everybody)"});
    } else {
        findings.push_back({kOk,
                            "errors detail=\"local\" — full detail for "
                            "loopback clients only"});
    }
    if (config.errors.mode == "report") {
        findings.push_back({kInfo,
                            "errors mode=\"report\" — errors keep serving with "
                            "the overlay instead of crashing"});
    } else {
        findings.push_back({kInfo, "errors mode=\"throw\" — first error is "
                                   "fatal"});
    }

    // --- 5. Session ----------------------------------------------------------
    if (config.session.enabled) {
        if (config.sessionSecret().empty()) {
            if (config.session.configured) {
                // <session> is spelled out, so sessions are meant to be used.
                findings.push_back(
                    {kWarn,
                     "<session> is configured but has no signing secret — "
                     "anyone can forge the apex3_session cookie; set "
                     "secret-env=\"APEX3_SESSION_SECRET\" or secret-file="});
            } else {
                findings.push_back(
                    {kInfo,
                     "sessions are unsigned (no <session secret.../> yet) — "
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
                {kOk, "session cookies are signed (HMAC-SHA256) — secret from " +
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
                            "' stores its password in plaintext in config.xml — "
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
                                     "server identity ON — Server / "
                                     "X-Powered-By headers and the "
                                     "window.Apex3 console script are sent"}
                           : Finding{kOk,
                                     "server identity OFF — anonymous "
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
    if (config.security.contentSecurityPolicy.empty()) {
        findings.push_back({kInfo,
                            "no Content-Security-Policy — add one with "
                            "<security><headers csp=\"default-src 'self'\"/>"
                            "</security>"});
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

    // --- report ---------------------------------------------------------------
    int criticals = 0, warnings = 0;
    for (std::size_t i = 0; i < findings.size(); ++i) {
        if (findings[i].level == kOk) continue;
        std::cout << "[" << levelTag(findings[i].level) << "] "
                  << findings[i].text << "\n";
        if (findings[i].level == kCritical) ++criticals;
        if (findings[i].level == kWarn) ++warnings;
    }
    int oks = 0;
    for (std::size_t i = 0; i < findings.size(); ++i) {
        if (findings[i].level == kOk) ++oks;
    }
    std::cout << "\n" << oks << " ok, " << warnings << " warning(s), "
              << criticals << " critical\n";
    if (criticals > 0) return 2;
    if (warnings > 0) return 1;
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    std::string configPath;
    bool configGiven = false;
    bool global = false;
    std::string command;
    std::string arg1;
    std::vector<std::string> extraArgs;
    int engineOverride = -1;

    std::vector<std::string> args(argv + 1, argv + argc);

    // Kendinde paket tasiyan ikili bir kurulum dosyasidir (Apex3-Setup-*.exe)
    // ve ilk arguman bir secenekse, tum argumanlar kurulum moduna aittir:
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

        if (command.empty() && arg == "selfinstall") {
            // Kurulum dosyasinin kendi secenekleri (--scope, --install-dir,
            // --extract-to ...) burada oldugu gibi birakilir.
            command = "selfinstall";
            extraArgs.assign(args.begin() + static_cast<long>(i) + 1, args.end());
            break;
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
        // Komut verilmemis ve dosya kendinde paket tasiyorsa kurulum
        // dosyasidir (Apex3-Setup-*.exe): cift tiklaninca kendini kurar.
        std::string selfPath;
        if (SelfExtract::selfPath(selfPath) && SelfExtract::hasPayload(selfPath)) {
            return cmdSelfInstall(extraArgs);
        }
        printUsage(std::cout);
        return 0;
    }
    if (command == "version") return cmdVersion();
    if (command == "help") return cmdHelp(arg1);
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
    if (command == "audit") {
        // `foundPath` is where the config was actually discovered from when
        // no -c was given; empty means "pure defaults".
        return cmdAudit(config, configPath.empty() ? foundPath : configPath);
    }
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
