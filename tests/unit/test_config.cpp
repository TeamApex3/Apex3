#include "test_framework.h"

#include "config/Config.h"

using namespace apex3;

APX_TEST(config_defaults) {
    Config config = Config::defaults();
    APX_CHECK_EQ(config.server.port, 8080);
    APX_CHECK_EQ(config.server.host, std::string("127.0.0.1"));
    APX_CHECK_EQ(config.errors.mode, std::string("report"));
    APX_CHECK_EQ(config.extensions.size(), static_cast<std::size_t>(2));
    APX_CHECK_EQ(config.packages.installDir, std::string("apex3_packages"));
    APX_CHECK(config.isApex3File("index.apex3"));
    APX_CHECK(config.isApex3File("part.apx3"));
    APX_CHECK(!config.isApex3File("index.php"));
    APX_CHECK_EQ(std::string(Config::defaultFileName()), std::string("config.xml"));
}

APX_TEST(config_load) {
    const char* doc =
        "<config>\n"
        "  <server host=\"0.0.0.0\" port=\"9000\" root=\"./www\"/>\n"
        "  <errors mode=\"throw\" overlay=\"false\"/>\n"
        "  <extensions list=\".apex3,.apx3,.ax\"/>\n"
        "  <dependencies>\n"
        "    <package name=\"@Apex3/http\" version=\"1.2.0\"/>\n"
        "    <package name=\"json\" version=\"latest\"/>\n"
        "  </dependencies>\n"
        "  <packages>\n"
        "    <registry url=\"https://example.com/index.xml\"/>\n"
        "    <install-dir>vendor</install-dir>\n"
        "  </packages>\n"
        "</config>\n";
    Config config = Config::defaults();
    std::string error;
    APX_CHECK(config.loadString(doc, error));
    APX_CHECK_EQ(config.server.host, std::string("0.0.0.0"));
    APX_CHECK_EQ(config.server.port, 9000);
    APX_CHECK_EQ(config.server.root, std::string("./www"));
    APX_CHECK_EQ(config.errors.mode, std::string("throw"));
    APX_CHECK_EQ(config.errors.overlay, false);
    APX_CHECK_EQ(config.extensions.size(), static_cast<std::size_t>(3));
    APX_CHECK(config.isApex3File("x.ax"));
    APX_CHECK_EQ(config.dependencies.size(), static_cast<std::size_t>(2));
    APX_CHECK_EQ(config.dependencies[0].name, std::string("@Apex3/http"));
    APX_CHECK_EQ(config.dependencies[0].version, std::string("1.2.0"));
    APX_CHECK_EQ(config.packages.registries.size(), static_cast<std::size_t>(1));
    APX_CHECK_EQ(config.packages.installDir, std::string("vendor"));
}

APX_TEST(config_wrong_root_fails) {
    Config config = Config::defaults();
    std::string error;
    APX_CHECK(!config.loadString("<notconfig></notconfig>", error));
    APX_CHECK(!error.empty());
}

APX_TEST(config_accepts_legacy_apex3_root) {
    Config config = Config::defaults();
    std::string error;
    APX_CHECK(config.loadString("<apex3><server port=\"7000\"/></apex3>", error));
    APX_CHECK_EQ(config.server.port, 7000);
}
