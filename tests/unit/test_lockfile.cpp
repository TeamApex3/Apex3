#include "test_framework.h"

#include "Lockfile.h"
#include "PackageManager.h"

using namespace apex3;

APX_TEST(lockfile_roundtrip) {
    Lockfile lock;
    LockEntry entry;
    entry.name = "@Apex3/http";
    entry.version = "1.2.0";
    entry.url = "https://x/http-1.2.0.apackage";
    entry.sha256 = "deadbeef";
    lock.entries.push_back(entry);

    std::string xml = lock.toXml();
    Lockfile parsed;
    std::string error;
    APX_CHECK(Lockfile::parse(xml, parsed, error));
    APX_CHECK_EQ(parsed.entries.size(), static_cast<std::size_t>(1));
    APX_CHECK_EQ(parsed.entries[0].name, std::string("@Apex3/http"));
    APX_CHECK_EQ(parsed.entries[0].sha256, std::string("deadbeef"));
    APX_CHECK(parsed.has("@Apex3/http"));
    APX_CHECK(!parsed.has("json"));
}

APX_TEST(lockfile_wrong_root_fails) {
    Lockfile lock;
    std::string error;
    APX_CHECK(!Lockfile::parse("<nope/>", lock, error));
    APX_CHECK(!error.empty());
}

APX_TEST(lockfile_hash_matching_is_case_insensitive_and_fail_closed) {
    APX_CHECK(PackageManager::sha256Matches("", "anything"));
    APX_CHECK(PackageManager::sha256Matches("DEADBEEF", "deadbeef"));
    APX_CHECK(!PackageManager::sha256Matches("deadbeef", "cafebabe"));
}
