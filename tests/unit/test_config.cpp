#include "test_framework.h"

#include "common/Fs.h"
#include "config/Config.h"

#include <cstdlib>

using namespace apex3;

namespace {

// Ortam degiskeni ayarlama: Windows'ta `_putenv_s(name, "")` degiskeni siler,
// POSIX'te karsiligi unsetendir. Testler her iki platformda da ayni davranisi
// bekler (Faz 18).
void setTestEnv(const char* name, const char* value) {
#ifdef _WIN32
    _putenv_s(name, value);
#else
    if (value == NULL || value[0] == '\0') {
        ::unsetenv(name);
    } else {
        ::setenv(name, value, 1);
    }
#endif
}

} // namespace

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

APX_TEST(config_registry_from_environment) {
    const char* registryVar = "APEX3_REGISTRY_URL";
    const char* previous = std::getenv(registryVar);
    const std::string saved = previous == NULL ? std::string() : std::string(previous);

    setTestEnv(registryVar,
               "https://github.com/acme/apex3/releases/latest/download/index.xml");
    Config config = Config::defaults();
    APX_CHECK_EQ(config.packages.registries.size(), static_cast<std::size_t>(1));
    APX_CHECK_EQ(config.packages.registries[0],
                 std::string("https://github.com/acme/apex3/releases/latest/download/index.xml"));

    std::string error;
    Config loaded = Config::defaults();
    APX_CHECK(loaded.loadString(
        "<config><packages>"
        "<registry url=\"https://example.com/index.xml\"/>"
        "</packages></config>", error));
    APX_CHECK_EQ(loaded.packages.registries.size(), static_cast<std::size_t>(2));
    APX_CHECK_EQ(loaded.packages.registries[0],
                 std::string("https://example.com/index.xml"));
    APX_CHECK_EQ(loaded.packages.registries[1],
                 std::string("https://github.com/acme/apex3/releases/latest/download/index.xml"));

    setTestEnv("APEX3_TEST_CACHE", "cache-root");
    Config paths = Config::defaults();
    APX_CHECK(paths.loadString(
        "<config><packages>"
        "<cache-dir>${ENV:APEX3_TEST_CACHE}/cache</cache-dir>"
        "</packages></config>", error));
    APX_CHECK_EQ(paths.packages.cacheDir, std::string("cache-root/cache"));

    Config broken = Config::defaults();
    APX_CHECK(!broken.loadString("<not-config/>", error));
    APX_CHECK_EQ(broken.packages.registries.size(), static_cast<std::size_t>(1));

    setTestEnv("APEX3_TEST_CACHE", "");
    if (saved.empty()) setTestEnv(registryVar, "");
    else setTestEnv(registryVar, saved.c_str());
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

// ------------------------------------------------------------- new sections

APX_TEST(config_server_identity_defaults_on) {
    // The runtime is proud of itself by default: Server / X-Powered-By and the
    // console script are sent unless the project opts out.
    Config config = Config::defaults();
    APX_CHECK(config.server.identity);

    std::string error;
    APX_CHECK(config.loadString("<config><server identity=\"off\"/></config>",
                                error));
    APX_CHECK(!config.server.identity);

    Config again = Config::defaults();
    APX_CHECK(again.loadString("<config><server identity=\"true\"/></config>",
                               error));
    APX_CHECK(again.server.identity);
}

APX_TEST(config_errors_detail) {
    Config config = Config::defaults();
    APX_CHECK_EQ(config.errors.detail, std::string("local")); // loopback only
    std::string error;
    APX_CHECK(config.loadString(
        "<config><errors detail=\"never\"/></config>", error));
    APX_CHECK_EQ(config.errors.detail, std::string("never"));
}

APX_TEST(config_security_section) {
    Config config = Config::defaults();
    std::string error;
    const char* doc =
        "<config>\n"
        "  <security deny=\"*.inc,*.dat\" hidden=\"true\" hosts=\"*.example.com, api.local\"\n"
        "           rate=\"120\" window=\"30\" ban=\"60\" cors=\"https://example.com\">\n"
        "    <headers nosniff=\"false\" frame=\"DENY\" referrer=\"no-referrer\"\n"
        "             csp=\"default-src 'self'\" hsts=\"true\"/>\n"
        "    <deny patterns=\"private/*\"/>\n"
        "  </security>\n"
        "</config>\n";
    APX_CHECK(config.loadString(doc, error));
    APX_CHECK_EQ(config.security.extraPatterns.size(), static_cast<std::size_t>(3));
    APX_CHECK_EQ(config.security.extraPatterns[0], std::string("*.inc"));
    APX_CHECK_EQ(config.security.extraPatterns[2], std::string("private/*"));
    APX_CHECK(config.security.denyHidden);
    APX_CHECK_EQ(config.security.hosts.size(), static_cast<std::size_t>(2));
    APX_CHECK_EQ(config.security.rateLimit, 120);
    APX_CHECK_EQ(config.security.rateWindow, 30);
    APX_CHECK_EQ(config.security.rateBan, 60);
    APX_CHECK(!config.security.nosniff);
    APX_CHECK_EQ(config.security.frameOptions, std::string("DENY"));
    APX_CHECK_EQ(config.security.referrerPolicy, std::string("no-referrer"));
    APX_CHECK_EQ(config.security.contentSecurityPolicy,
                 std::string("default-src 'self'"));
    APX_CHECK(config.security.hsts);
    APX_CHECK_EQ(config.security.corsOrigin, std::string("https://example.com"));
}

APX_TEST(config_security_defaults) {
    Config config = Config::defaults();
    APX_CHECK(config.security.denyHidden);
    APX_CHECK(config.security.nosniff);
    APX_CHECK_EQ(config.security.frameOptions, std::string("SAMEORIGIN"));
    APX_CHECK(config.security.rateLimit > 0);   // on by default, generously
    APX_CHECK(config.security.extraPatterns.empty());
    APX_CHECK(config.security.hosts.empty());   // => built-in allowlist
    APX_CHECK(!config.security.hsts);
}

APX_TEST(config_session_section) {
    Config config = Config::defaults();
    APX_CHECK(!config.session.configured); // no <session> element at all
    std::string error;
    const char* doc =
        "<config>\n"
        "  <session secret-env=\"APEX3_SECRET\" cookie=\"sid\"\n"
        "           samesite=\"strict\" secure=\"true\" maxage=\"60\"/>\n"
        "</config>\n";
    APX_CHECK(config.loadString(doc, error));
    APX_CHECK(config.session.enabled);
    APX_CHECK(config.session.configured); // explicit <session> element
    APX_CHECK_EQ(config.session.secretEnv, std::string("APEX3_SECRET"));
    APX_CHECK_EQ(config.session.cookieName, std::string("sid"));
    APX_CHECK_EQ(config.session.sameSite, std::string("strict"));
    APX_CHECK(config.session.secure);
    APX_CHECK_EQ(config.session.maxAge, 60);
    // Unset secret -> no signing key (development mode, documented).
    APX_CHECK(config.sessionSecret().empty());
}

APX_TEST(config_session_secret_sources) {
    std::string error;

    // Inline secret (simplest, but it lives in config.xml).
    Config inlineCfg = Config::defaults();
    APX_CHECK(inlineCfg.loadString(
        "<config><session secret=\"inline-secret\"/></config>", error));
    APX_CHECK_EQ(inlineCfg.sessionSecret(), std::string("inline-secret"));

    // secret-file: first line of a file, so the key stays out of config.xml
    // (same trick as <connection password-file=.../>).
    std::string dir = "apex3_test_session_secret_dir";
    fs::createDirectories(dir);
    std::string secretPath = fs::join(dir, "session.key");
    fs::writeFileBytes(secretPath, "  file-secret  \nsecond line\n");

    Config fromFile = Config::defaults();
    APX_CHECK(fromFile.loadString(
        "<config><session secret-file=\"" +
            fs::toForwardSlashes(secretPath) + "\"/></config>",
        error));
    APX_CHECK_EQ(fromFile.sessionSecret(), std::string("file-secret"));

    // An unset environment variable falls through to the file.
    setTestEnv("APEX3_TEST_SESSION_MISSING", "");
    Config envThenFile = Config::defaults();
    APX_CHECK(envThenFile.loadString(
        "<config><session secret-env=\"APEX3_TEST_SESSION_MISSING\" secret-file=\"" +
            fs::toForwardSlashes(secretPath) + "\"/></config>",
        error));
    APX_CHECK_EQ(envThenFile.sessionSecret(), std::string("file-secret"));

    // A set environment variable wins over the file.
    setTestEnv("APEX3_TEST_SESSION_SET", "from-env");
    Config fromEnv = Config::defaults();
    APX_CHECK(fromEnv.loadString(
        "<config><session secret-env=\"APEX3_TEST_SESSION_SET\" secret-file=\"" +
            fs::toForwardSlashes(secretPath) + "\"/></config>",
        error));
    APX_CHECK_EQ(fromEnv.sessionSecret(), std::string("from-env"));

    // Disabling sessions hides the secret entirely.
    inlineCfg.session.enabled = false;
    APX_CHECK(inlineCfg.sessionSecret().empty());

    fs::removeDirectoryRecursive(dir);
}

APX_TEST(config_log_section) {
    Config config = Config::defaults();
    APX_CHECK(!config.log.enabled); // off by default
    std::string error;

    // Naming a file turns logging on without repeating `enabled="true"`.
    APX_CHECK(config.loadString("<config><log file=\"access.log\"/></config>",
                                error));
    APX_CHECK(config.log.enabled);
    APX_CHECK_EQ(config.log.file, std::string("access.log"));

    // An explicit `enabled` attribute always wins.
    Config off = Config::defaults();
    APX_CHECK(off.loadString(
        "<config><log enabled=\"false\" file=\"access.log\"/></config>", error));
    APX_CHECK(!off.log.enabled);

    Config combined = Config::defaults();
    APX_CHECK(combined.loadString(
        "<config><log file=\"a.log\" format=\"combined\"/></config>", error));
    APX_CHECK_EQ(combined.log.format, std::string("combined"));
}

APX_TEST(config_extended_api_sections) {
    Config config = Config::defaults();
    std::string error;
    const char* doc =
        "<config>\n"
        "  <template dir=\"views2\"/>\n"
        "  <i18n dir=\"lang\" locale=\"tr\" fallback=\"en\"/>\n"
        "  <mail host=\"smtp.local\" port=\"2525\" from=\"bot@example.com\"\n"
        "        file=\"mail.log\" timeout=\"9000\" user=\"bot\"\n"
        "        password=\"secret\" tls=\"starttls\"/>\n"
        "</config>\n";
    APX_CHECK(config.loadString(doc, error));
    APX_CHECK_EQ(config.templates.dir, std::string("views2"));
    APX_CHECK_EQ(config.i18n.dir, std::string("lang"));
    APX_CHECK_EQ(config.i18n.locale, std::string("tr"));
    APX_CHECK_EQ(config.i18n.fallback, std::string("en"));
    APX_CHECK_EQ(config.mail.host, std::string("smtp.local"));
    APX_CHECK_EQ(config.mail.port, 2525);
    APX_CHECK_EQ(config.mail.from, std::string("bot@example.com"));
    APX_CHECK_EQ(config.mail.file, std::string("mail.log"));
    APX_CHECK_EQ(config.mail.timeout, 9000);
    APX_CHECK_EQ(config.mail.user, std::string("bot"));
    APX_CHECK_EQ(config.mail.password, std::string("secret"));
    APX_CHECK(config.mail.hasPasswordText);
    APX_CHECK_EQ(config.mail.tls, std::string("starttls"));
}

APX_TEST(config_checked_byte_limits) {
    const Config defaults = Config::defaults();
    Config config = defaults;
    std::string error;
    // A sign hidden behind whitespace used to wrap strtoull() to ULLONG_MAX,
    // turning max-body into an effectively unlimited body size.
    const char* doc =
        "<config><security max-body=\"\n-1\" max-header=\"-1\""
        " exec-max-output=\"99999999999999999999999999\"/></config>";
    APX_CHECK(config.loadString(doc, error));
    APX_CHECK_EQ(config.security.maxBody, defaults.security.maxBody);
    APX_CHECK_EQ(config.security.maxHeader, defaults.security.maxHeader);
    APX_CHECK_EQ(config.security.execMaxOutput, defaults.security.execMaxOutput);

    Config valid = defaults;
    APX_CHECK(valid.loadString(
        "<config><security max-body=\"16k\" exec-max-output=\"2m\"/></config>",
        error));
    APX_CHECK_EQ(valid.security.maxBody, static_cast<std::size_t>(16 * 1024));
    APX_CHECK_EQ(valid.security.execMaxOutput,
                 static_cast<std::size_t>(2 * 1024 * 1024));
}
