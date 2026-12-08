#include "cli_common.h"

namespace apex3cli {

std::string gSelf;

using namespace apex3;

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
    out << "  test [dir|file]     Run *.test.apex3/*.test.apx3 files (test.eq/ok/no/fail assertions)\n";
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
    out << "  audit [--json]      Security audit (machine-readable with --json)\n\n";
    out << "Built-in reference (docs and samples compiled into this file):\n";
    out << "  help [topic]        List topics, or print one (language, security,\n";
    out << "                      packages, roadmap, readme, header, api)\n";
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
    out << "  --frozen, --locked  CI install: require sha256 pins, never change apex3.lock\n";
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

// List embedded docs and examples. If none are embedded (for example a
// source-tree build without embedded assets), print the usage guide.
void printTopics(std::ostream& out) {
    std::vector<std::string> docs = embedded::docs();
    std::vector<std::string> examples = embedded::examples();

    out << "Apex3 " << APEX3_VERSION_STRING << " - embedded docs and examples\n\n";
    if (docs.empty()) {
        out << "This build does not include embedded docs; documentation is available\n"
               "in the docs/ directory of the source tree.\n\n";
        printUsage(out);
        return;
    }

    out << "Docs (apex3 help <topic>):\n";
    for (std::size_t i = 0; i < docs.size(); ++i) {
        const std::string topic = embedded::topicName(docs[i]);
        std::string text;
        embedded::readDoc(topic, text);
        out << "  " << topic << "  -  " << firstLineOf(text) << "\n";
    }

    out << "\nExamples (apex3 examples <name>):\n";
    for (std::size_t i = 0; i < examples.size(); ++i) {
        out << "  " << embedded::topicName(examples[i]) << "\n";
    }
}

void writeFile(const std::string& path, const std::string& content) {
    apex3::fs::writeFileBytes(path, content);
}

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
                           const std::string& foundPath, bool frozen) {
    (void)frozen; // locked/frozen mode is handled by CLI flags; manager API is stable.
    PackageManager manager(config, fs::currentDir(), foundPath, global);
    return manager;
}

} // namespace apex3cli
