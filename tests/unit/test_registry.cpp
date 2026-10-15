#include "test_framework.h"

#include "packages/Registry.h"

using namespace apex3;

APX_TEST(registry_parse_and_resolve) {
    const char* doc =
        "<registry>\n"
        "  <package name=\"json\" latest=\"1.1.0\">\n"
        "    <description>JSON</description>\n"
        "    <version value=\"1.0.0\" url=\"https://x/json-1.0.0.apackage\" sha256=\"aaa\"/>\n"
        "    <version value=\"1.1.0\" url=\"https://x/json-1.1.0.apackage\" sha256=\"bbb\"/>\n"
        "  </package>\n"
        "  <package name=\"@Apex3/http\" latest=\"2.0.0\">\n"
        "    <version value=\"2.0.0\" url=\"https://x/http-2.0.0.apackage\"/>\n"
        "  </package>\n"
        "</registry>\n";
    RegistryIndex index;
    std::string error;
    APX_CHECK(RegistryIndex::parse(doc, index, error));
    APX_CHECK_EQ(index.packages.size(), static_cast<std::size_t>(2));

    const RegistryVersion* latest = index.resolve("json", "latest");
    APX_CHECK(latest != 0);
    APX_CHECK_EQ(latest->version, std::string("1.1.0"));
    APX_CHECK_EQ(latest->sha256, std::string("bbb"));

    const RegistryVersion* exact = index.resolve("json", "1.0.0");
    APX_CHECK(exact != 0);
    APX_CHECK_EQ(exact->url, std::string("https://x/json-1.0.0.apackage"));

    APX_CHECK(index.find("@Apex3/http") != 0);
    APX_CHECK(index.resolve("json", "9.9.9") == 0);
    APX_CHECK(index.resolve("missing", "latest") == 0);
}
