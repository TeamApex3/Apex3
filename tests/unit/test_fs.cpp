#include "test_framework.h"

#include "common/Fs.h"

using namespace apex3;

APX_TEST(fs_path_helpers) {
#ifdef _WIN32
    APX_CHECK_EQ(fs::join("a", "b"), std::string("a\\b"));
    APX_CHECK_EQ(fs::toNativeSlashes("a/b/c"), std::string("a\\b\\c"));
#else
    // POSIX: yerel ayraç '/', dolayısıyla "native" beklentisi de ona göredir.
    APX_CHECK_EQ(fs::join("a", "b"), std::string("a/b"));
    APX_CHECK_EQ(fs::toNativeSlashes("a\\b/c"), std::string("a/b/c"));
#endif
    APX_CHECK_EQ(fs::filename("a\\b\\c.apex3"), std::string("c.apex3"));
    APX_CHECK_EQ(fs::extension("c.apex3"), std::string(".apex3"));
    APX_CHECK_EQ(fs::toForwardSlashes("a\\b\\c"), std::string("a/b/c"));
}

APX_TEST(fs_safe_relative_path) {
    APX_CHECK(fs::isSafeRelativePath("src/x.apex3"));
    APX_CHECK(fs::isSafeRelativePath("a/b/c"));
    APX_CHECK(!fs::isSafeRelativePath("../x"));
    APX_CHECK(!fs::isSafeRelativePath("a/../b"));
    APX_CHECK(!fs::isSafeRelativePath("/abs"));
    APX_CHECK(!fs::isSafeRelativePath("C:\\x"));
    APX_CHECK(!fs::isSafeRelativePath(""));
}

APX_TEST(fs_package_name_to_path) {
    std::string out;
    APX_CHECK(fs::packageNameToPath("json", out));
    APX_CHECK_EQ(out, std::string("json"));
    APX_CHECK(fs::packageNameToPath("@Apex3/http-router", out));
    APX_CHECK_EQ(out, std::string("@Apex3/http-router"));
    APX_CHECK(!fs::packageNameToPath("../evil", out));
    APX_CHECK(!fs::packageNameToPath("a b", out));
}
