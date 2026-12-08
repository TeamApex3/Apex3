#include "cli_common.h"

namespace apex3cli {
using namespace apex3;

int cmdVersion() {
    std::cout << "Apex3 " << APEX3_VERSION_STRING << "\n";
    return 0;
}

// First line is used as a short description in the topic list.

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
            std::cout << "This build does not include embedded example pages.\n";
            return 0;
        }
        std::cout << "Example pages ('apex3 examples <name>' prints one):\n";
        for (std::size_t i = 0; i < examples.size(); ++i) {
            const std::string topic = embedded::topicName(examples[i]);
            std::string text;
            embedded::readExample(topic, text);
            std::cout << "  " << topic << "  (" << text.size() << " bytes)\n";
        }
        return 0;
    }

    std::string text;
    if (!embedded::readExample(name, text)) {
        std::cerr << "apex3: no embedded example named '" << name << "'\n\n";
        cmdExamples(std::string());
        return 1;
    }
    std::cout << text;
    if (text.empty() || text[text.size() - 1] != '\n') std::cout << "\n";
    return 0;
}

// The `Apex3-Setup-<version>-<arch>.exe` file itself: exe + embedded ZIP.
// When run with no arguments (double-clicked), it self-installs; `--extract-to`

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

} // namespace apex3cli
