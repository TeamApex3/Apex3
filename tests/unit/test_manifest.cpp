#include "test_framework.h"

#include "packages/PackageManifest.h"

using namespace apex3;

APX_TEST(manifest_parse) {
    const char* doc =
        "<package name=\"@Apex3/http-router\" version=\"1.2.0\">\n"
        "  <description>router</description>\n"
        "  <author>apex3 team</author>\n"
        "  <dependencies>\n"
        "    <dep name=\"json\" version=\">=1.0.0\"/>\n"
        "  </dependencies>\n"
        "</package>\n";
    PackageManifest manifest;
    std::string error;
    APX_CHECK(PackageManifest::parse(doc, manifest, error));
    APX_CHECK_EQ(manifest.name, std::string("@Apex3/http-router"));
    APX_CHECK_EQ(manifest.version, std::string("1.2.0"));
    APX_CHECK_EQ(manifest.description, std::string("router"));
    APX_CHECK_EQ(manifest.dependencies.size(), static_cast<std::size_t>(1));
    APX_CHECK_EQ(manifest.dependencies[0].name, std::string("json"));
}

APX_TEST(manifest_requires_name_and_version) {
    PackageManifest manifest;
    std::string error;
    APX_CHECK(!PackageManifest::parse("<package version=\"1.0.0\"/>", manifest, error));
    APX_CHECK(!PackageManifest::parse("<package name=\"x\"/>", manifest, error));
}

APX_TEST(manifest_name_validation) {
    APX_CHECK(isValidPackageName("json"));
    APX_CHECK(isValidPackageName("@Apex3/http-router"));
    APX_CHECK(!isValidPackageName("@Apex3"));
    APX_CHECK(!isValidPackageName("../evil"));
    APX_CHECK(!isValidPackageName("a b"));
    APX_CHECK(isReservedApex3Scope("@Apex3/http"));
    APX_CHECK(!isReservedApex3Scope("@other/http"));
}

APX_TEST(manifest_toxml_roundtrip) {
    PackageManifest manifest;
    manifest.name = "demo";
    manifest.version = "0.1.0";
    manifest.description = "ornek";
    Dependency dep;
    dep.name = "json";
    dep.version = "latest";
    manifest.dependencies.push_back(dep);

    std::string xml = manifest.toXml();
    PackageManifest parsed;
    std::string error;
    APX_CHECK(PackageManifest::parse(xml, parsed, error));
    APX_CHECK_EQ(parsed.name, std::string("demo"));
    APX_CHECK_EQ(parsed.version, std::string("0.1.0"));
    APX_CHECK_EQ(parsed.dependencies.size(), static_cast<std::size_t>(1));
}
