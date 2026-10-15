#ifndef APEX3_TESTS_TEST_FRAMEWORK_H
#define APEX3_TESTS_TEST_FRAMEWORK_H

#include <functional>
#include <string>
#include <vector>

namespace apxtest {

struct TestCase {
    std::string name;
    std::function<void()> fn;
};

std::vector<TestCase>& registry();

struct Registrar {
    Registrar(const std::string& name, std::function<void()> fn);
};

// Records a failed assertion. Called by APX_CHECK / APX_CHECK_EQ.
void fail(const std::string& message, const std::string& file, int line);

int runAll();

} // namespace apxtest

#define APX_TEST(testName)                                                    \
    static void testName();                                                   \
    static apxtest::Registrar apx_reg_##testName(#testName, testName);        \
    static void testName()

#define APX_CHECK(cond)                                                       \
    do {                                                                      \
        if (!(cond)) {                                                        \
            apxtest::fail("check failed: " #cond, __FILE__, __LINE__);        \
        }                                                                     \
    } while (0)

#define APX_CHECK_EQ(a, b)                                                    \
    do {                                                                      \
        if (!((a) == (b))) {                                                  \
            apxtest::fail(std::string("check failed: " #a " == " #b),         \
                          __FILE__, __LINE__);                                \
        }                                                                     \
    } while (0)

#endif // APEX3_TESTS_TEST_FRAMEWORK_H
