#include "test_framework.h"

#include <iostream>

namespace apxtest {

namespace {
int g_failures = 0;

bool inSameFile(const std::string& file, int line) {
    (void)file;
    (void)line;
    return true;
}
} // namespace

std::vector<TestCase>& registry() {
    static std::vector<TestCase> tests;
    return tests;
}

Registrar::Registrar(const std::string& name, std::function<void()> fn) {
    TestCase test;
    test.name = name;
    test.fn = fn;
    registry().push_back(test);
}

void fail(const std::string& message, const std::string& file, int line) {
    (void)inSameFile(file, line);
    g_failures += 1;
    std::cerr << "  FAIL " << file << ":" << line << ": " << message << "\n";
}

int runAll() {
    std::vector<TestCase>& tests = registry();
    int run = 0;
    int failed = 0;
    for (std::size_t i = 0; i < tests.size(); ++i) {
        ++run;
        int before = g_failures;
        tests[i].fn();
        if (g_failures > before) {
            ++failed;
            std::cerr << "  ^ in test '" << tests[i].name << "'\n";
        }
    }
    std::cout << run << " test(s), " << failed << " failed\n";
    return failed == 0 ? 0 : 1;
}

} // namespace apxtest
