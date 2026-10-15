#include "test_framework.h"

#include "common/Fs.h"
#include "packages/PackageArchive.h"
#include "packages/PackageManifest.h"

#if defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#endif
#include "miniz.h"
#if defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

#include <cstring>
#include <string>

using namespace apex3;

namespace {

std::string uniqueDir(const std::string& tag) {
    static int counter = 0;
    ++counter;
    std::string name = "apex3_test_" + tag + "_" + std::to_string(counter);
    return fs::join(fs::currentDir(), name);
}

const char* kManifest =
    "<package name=\"demo\" version=\"1.0.0\">\n"
    "  <description>demo paket</description>\n"
    "  <dependencies><dep name=\"json\" version=\"latest\"/></dependencies>\n"
    "</package>\n";

} // namespace

APX_TEST(archive_pack_read_extract_roundtrip) {
    std::string base = uniqueDir("archive");
    std::string src = fs::join(base, "src");
    std::string fileA = fs::join(fs::join(src, "lib"), "hello.apex3");
    std::string fileB = fs::join(src, "apex3-package.xml");
    APX_CHECK(fs::writeFileBytes(fileA, "Write(\"selam\");\n"));
    APX_CHECK(fs::writeFileBytes(fileB, kManifest));

    std::string archive = fs::join(base, "demo.apackage");
    std::string error;
    APX_CHECK(PackageArchive::create(archive, src, error));
    APX_CHECK(fs::isFile(archive));

    std::string content;
    APX_CHECK(PackageArchive::readEntry(archive, "lib/hello.apex3", content, error));
    APX_CHECK_EQ(content, std::string("Write(\"selam\");\n"));

    PackageManifest manifest;
    APX_CHECK(PackageArchive::readManifest(archive, manifest, error));
    APX_CHECK_EQ(manifest.name, std::string("demo"));
    APX_CHECK_EQ(manifest.version, std::string("1.0.0"));
    APX_CHECK_EQ(manifest.dependencies.size(), static_cast<std::size_t>(1));

    std::string out = fs::join(base, "out");
    APX_CHECK(PackageArchive::extract(archive, out, error));
    std::string extracted;
    APX_CHECK(fs::readFileBytes(fs::join(fs::join(out, "lib"), "hello.apex3"), extracted));
    APX_CHECK_EQ(extracted, std::string("Write(\"selam\");\n"));

    fs::removeDirectoryRecursive(base);
}

APX_TEST(archive_extract_rejects_path_traversal) {
    std::string base = uniqueDir("evil");
    fs::createDirectories(base);
    std::string archive = fs::join(base, "evil.apackage");

    mz_zip_archive zip;
    std::memset(&zip, 0, sizeof(zip));
    APX_CHECK(mz_zip_writer_init_heap(&zip, 0, 0) != 0);
    const char* payload = "pwned";
    APX_CHECK(mz_zip_writer_add_mem(&zip, "../evil.txt", payload, std::strlen(payload),
                                    MZ_DEFAULT_COMPRESSION) != 0);
    void* buffer = 0;
    size_t size = 0;
    APX_CHECK(mz_zip_writer_finalize_heap_archive(&zip, &buffer, &size) != 0);
    fs::writeFileBytes(archive, std::string(static_cast<const char*>(buffer), size));
    mz_free(buffer);
    mz_zip_writer_end(&zip);

    std::string out = fs::join(base, "out");
    std::string error;
    APX_CHECK(!PackageArchive::extract(archive, out, error));
    APX_CHECK(!fs::isFile(fs::join(base, "evil.txt")));

    fs::removeDirectoryRecursive(base);
}
