#include "test_framework.h"

#include "common/Fs.h"
#include "PackageArchive.h"
#include "SelfExtract.h"

#include <cstdint>
#include <string>

using namespace apex3;

namespace {

std::string uniqueDir(const std::string& tag) {
    static int counter = 0;
    ++counter;
    std::string name = "apex3_test_" + tag + "_" + std::to_string(counter);
    return fs::join(fs::currentDir(), name);
}

void appendU32(std::string& out, std::uint32_t value) {
    out.push_back(static_cast<char>(value & 0xFF));
    out.push_back(static_cast<char>((value >> 8) & 0xFF));
    out.push_back(static_cast<char>((value >> 16) & 0xFF));
    out.push_back(static_cast<char>((value >> 24) & 0xFF));
}

} // namespace

APX_TEST(selfextract_payload_roundtrip) {
    std::string base = uniqueDir("selfextract");
    std::string src = fs::join(base, "src");
    APX_CHECK(fs::writeFileBytes(fs::join(src, "README.md"), "merhaba\n"));
    APX_CHECK(fs::writeFileBytes(fs::join(fs::join(src, "docs"), "language.md"),
                                 "# Dil\n"));
    APX_CHECK(fs::writeFileBytes(fs::join(fs::join(src, "examples"), "hello.apex3"),
                                 "<html>\n"));

    std::string zipPath = fs::join(base, "payload.zip");
    std::string error;
    APX_CHECK(PackageArchive::create(zipPath, src, error));
    std::string zipBytes;
    APX_CHECK(fs::readFileBytes(zipPath, zipBytes));
    APX_CHECK(zipBytes.size() > 4);

    // Kendi ikilimizi sahte kurulum dosyasi olarak kullaniyoruz.
    std::string self;
    APX_CHECK(SelfExtract::selfPath(self));
    std::string exeBytes;
    APX_CHECK(fs::readFileBytes(self, exeBytes));
    APX_CHECK(exeBytes.size() > 1024);

    std::string setup = fs::join(base, "Apex3-Setup-test.exe");
    APX_CHECK(SelfExtract::buildPayload(exeBytes, zipBytes, setup, error));

    APX_CHECK(SelfExtract::hasPayload(setup));
    std::string readExe;
    std::string readZip;
    APX_CHECK(SelfExtract::readPayload(setup, readExe, readZip, error));
    APX_CHECK_EQ(readExe, exeBytes);
    APX_CHECK_EQ(readZip, zipBytes);

    std::string dest = fs::join(base, "out");
    APX_CHECK(SelfExtract::extract(setup, dest, error));

    // exe bolgesi birebir `bin/apex3.exe` olur, arsiv yanina acilir.
    std::string installed;
    APX_CHECK(fs::readFileBytes(fs::join(fs::join(dest, "bin"), "apex3.exe"),
                                installed));
    APX_CHECK_EQ(installed, exeBytes);

    std::string readme;
    APX_CHECK(fs::readFileBytes(fs::join(dest, "README.md"), readme));
    APX_CHECK_EQ(readme, std::string("merhaba\n"));
    APX_CHECK(fs::isFile(fs::join(fs::join(dest, "docs"), "language.md")));
    APX_CHECK(fs::isFile(fs::join(fs::join(dest, "examples"), "hello.apex3")));

    fs::removeDirectoryRecursive(base);
}

APX_TEST(selfextract_rejects_plain_and_broken_files) {
    std::string base = uniqueDir("selfextract_bad");
    std::string error;
    std::string exe;
    std::string zip;

    // A plain executable has no payload.
    std::string self;
    APX_CHECK(SelfExtract::selfPath(self));
    APX_CHECK(!SelfExtract::hasPayload(self));
    APX_CHECK(!SelfExtract::readPayload(self, exe, zip, error));
    APX_CHECK(!error.empty());

    // A file shorter than the trailer length.
    std::string truncated = fs::join(base, "truncated.exe");
    APX_CHECK(fs::writeFileBytes(truncated, std::string(32, 'x')));
    APX_CHECK(!SelfExtract::hasPayload(truncated));

    // A valid signature, but size verification fails.
    std::string fake = fs::join(base, "fake.exe");
    std::string fakeData(64, 'a');
    fakeData.append(SelfExtract::kMagic, 8);
    appendU32(fakeData, 1000);
    appendU32(fakeData, 1000);
    APX_CHECK(fs::writeFileBytes(fake, fakeData));
    APX_CHECK(!SelfExtract::hasPayload(fake));
    APX_CHECK(!SelfExtract::readPayload(fake, exe, zip, error));
    APX_CHECK(error.find("corrupt") != std::string::npos);

    // A valid signature, but the file is smaller than expected.
    std::string shortFile = fs::join(base, "short.exe");
    std::string shortData(32, 'b');
    shortData.append(SelfExtract::kMagic, 8);
    appendU32(shortData, 100000);
    appendU32(shortData, ~static_cast<std::uint32_t>(100000));
    APX_CHECK(fs::writeFileBytes(shortFile, shortData));
    APX_CHECK(!SelfExtract::hasPayload(shortFile));

    // A corrupt archive payload does not extract.
    std::string badZip = fs::join(base, "badzip.exe");
    std::string badZipData(16, 'c');
    badZipData.append("not-a-zip-payload", 17);
    APX_CHECK(SelfExtract::buildPayload(std::string(8, 'e'), badZipData, badZip, error));
    std::string dest = fs::join(base, "out");
    APX_CHECK(!SelfExtract::extract(badZip, dest, error));
    APX_CHECK(!error.empty());

    fs::removeDirectoryRecursive(base);
}
