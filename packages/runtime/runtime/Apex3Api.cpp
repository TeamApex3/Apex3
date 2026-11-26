#include "apex3/apex3.h"

#include "common/Diagnostics.h"
#include "common/Source.h"
#include "config/Config.h"
#include "interp/Interpreter.h"
#include "lexer/Lexer.h"
#include "parser/Parser.h"

#include <cstdlib>
#include <cstring>
#include <exception>
#include <new>
#include <sstream>
#include <string>

struct apex3_engine {
    int reserved;
};

namespace {

char* copyString(const std::string& text) {
    if (text.empty()) return NULL;
    char* out = static_cast<char*>(std::malloc(text.size() + 1));
    if (!out) return NULL;
    std::memcpy(out, text.c_str(), text.size() + 1);
    return out;
}

std::string diagnosticText(const apex3::Diagnostics& diagnostics) {
    std::string out;
    const std::vector<apex3::ReportedDiagnostic>& items = diagnostics.items();
    for (std::size_t i = 0; i < items.size(); ++i) {
        if (!out.empty()) out += '\n';
        out += items[i].message;
    }
    return out;
}

} // namespace

extern "C" const char* apex3_version(void) {
    return APEX3_VERSION_STRING;
}

extern "C" apex3_engine* apex3_create(void) {
    apex3_engine* engine = new (std::nothrow) apex3_engine();
    if (engine) engine->reserved = 0;
    return engine;
}

extern "C" void apex3_destroy(apex3_engine* engine) {
    delete engine;
}

extern "C" void apex3_result_init(apex3_result* result) {
    if (!result) return;
    result->ok = 0;
    result->output = NULL;
    result->error = NULL;
}

extern "C" void apex3_result_free(apex3_result* result) {
    if (!result) return;
    std::free(result->output);
    std::free(result->error);
    apex3_result_init(result);
}

extern "C" int apex3_execute(apex3_engine* engine, const char* source,
                             apex3_result* result) {
    if (!result) return 0;
    apex3_result_init(result);
    if (!engine || !source) {
        result->error = copyString("apex3_execute() requires an engine and source");
        return 0;
    }
    try {
        apex3::Source input("embed.apex3", std::string(source));
        apex3::Diagnostics diagnostics;
        std::ostringstream output;
        apex3::Config config = apex3::Config::defaults();
        apex3::Interpreter interpreter(input, diagnostics, output,
                                       apex3::ImportResolver(), NULL, &config);
        apex3::Lexer lexer(input, apex3::Span(0, static_cast<int>(input.size())),
                           diagnostics);
        apex3::Parser parser(input, diagnostics, lexer.tokenize());
        std::vector<apex3::StmtPtr> program = parser.parseProgram();
        for (std::size_t i = 0; i < program.size(); ++i)
            interpreter.executeStatement(program[i].get());

        result->output = copyString(output.str());
        result->error = copyString(diagnosticText(diagnostics));
        result->ok = diagnostics.hasErrors() ? 0 : 1;
        return result->ok;
    } catch (const std::exception& error) {
        result->error = copyString(error.what());
        return 0;
    } catch (...) {
        result->error = copyString("apex3_execute() failed with an unknown error");
        return 0;
    }
}
