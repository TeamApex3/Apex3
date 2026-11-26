#include "config/Config.h"

#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <sstream>

#include "common/Fs.h"
#include "common/Xml.h"

namespace apex3 {

namespace {

bool parseBool(const std::string& value, bool fallback) {
    if (value == "true" || value == "1" || value == "yes" || value == "on") return true;
    if (value == "false" || value == "0" || value == "no" || value == "off") return false;
    return fallback;
}

int parseInt(const std::string& value, int fallback) {
    if (value.empty()) return fallback;
    char* end = 0;
    long parsed = std::strtol(value.c_str(), &end, 10);
    if (end == value.c_str() || *end != '\0') return fallback;
    return static_cast<int>(parsed);
}

// Byte sizes in config.xml accept "1048576", "16k", "1m" and "2M".
std::size_t parseSize(const std::string& value, std::size_t fallback) {
    if (value.empty()) return fallback;
    char* end = 0;
    unsigned long long parsed = std::strtoull(value.c_str(), &end, 10);
    if (end == value.c_str()) return fallback;
    std::string suffix;
    while (*end != '\0') {
        char c = *end++;
        if (c == ' ' || c == '\t' || c == 'b' || c == 'B') continue;
        suffix += c;
    }
    if (suffix == "k" || suffix == "K") parsed *= 1024ULL;
    else if (suffix == "m" || suffix == "M") parsed *= 1024ULL * 1024ULL;
    else if (!suffix.empty()) return fallback;
    const unsigned long long sizeMax =
        static_cast<unsigned long long>(static_cast<std::size_t>(-1));
    if (parsed == 0 || parsed > sizeMax) return fallback;
    return static_cast<std::size_t>(parsed);
}

// Splits on ',' or ' ' (both are accepted separators in attribute lists).
std::vector<std::string> splitList(const std::string& value) {
    std::vector<std::string> out;
    std::string current;
    for (std::size_t i = 0; i <= value.size(); ++i) {
        char c = i < value.size() ? value[i] : ',';
        if (c == ',' || c == ' ') {
            if (!current.empty()) {
                out.push_back(current);
                current.clear();
            }
        } else {
            current += c;
        }
    }
    return out;
}

// Package registries can also come from the environment. This keeps production
// deployments free of config.xml edits: point APEX3_REGISTRY_URL (or the
// comma-separated APEX3_REGISTRY_URLS) at a static index.xml, usually a GitHub
// Release asset, and `apex3 -i <name>` works with no project configuration.
void addEnvRegistries(const char* name, Config& config) {
    const char* value = std::getenv(name);
    if (value == NULL || value[0] == '\0') return;
    std::vector<std::string> urls = splitList(value);
    for (std::size_t i = 0; i < urls.size(); ++i) {
        if (std::find(config.packages.registries.begin(),
                      config.packages.registries.end(), urls[i]) ==
            config.packages.registries.end()) {
            config.packages.registries.push_back(urls[i]);
        }
    }
}

void removeEnvRegistries(const char* name, Config& config) {
    const char* value = std::getenv(name);
    if (value == NULL || value[0] == '\0') return;
    std::vector<std::string> urls = splitList(value);
    for (std::size_t i = 0; i < urls.size(); ++i) {
        config.packages.registries.erase(
            std::remove(config.packages.registries.begin(),
                        config.packages.registries.end(), urls[i]),
            config.packages.registries.end());
    }
}

void applyPackageEnvironment(Config& config) {
    config.packages.installDir = fs::expandEnv(config.packages.installDir);
    config.packages.cacheDir = fs::expandEnv(config.packages.cacheDir);
    addEnvRegistries("APEX3_REGISTRY_URL", config);
    addEnvRegistries("APEX3_REGISTRY_URLS", config);
}

// Config::defaults() already applied the environment. Before reading an XML
// config, drop those entries so explicitly configured registries come first.
void resetRegistryEnvironment(Config& config) {
    removeEnvRegistries("APEX3_REGISTRY_URL", config);
    removeEnvRegistries("APEX3_REGISTRY_URLS", config);
}

// Reads the FIRST line of a file (used by password-file). Surrounding
// whitespace is trimmed; anything after the line break is ignored. Empty when
// the file is missing or blank.
std::string readSecretFile(const std::string& path) {
    std::string bytes;
    if (!fs::readFileBytes(path, bytes)) return std::string();
    std::size_t end = bytes.find_first_of("\r\n");
    if (end == std::string::npos) end = bytes.size();
    while (end > 0 && (bytes[end - 1] == ' ' || bytes[end - 1] == '\t')) --end;
    std::size_t begin = 0;
    while (begin < end && (bytes[begin] == ' ' || bytes[begin] == '\t')) ++begin;
    return bytes.substr(begin, end - begin);
}

} // namespace

const char* Config::defaultFileName() {
    return "config.xml";
}

Config Config::defaults() {
    Config config;
    config.extensions.push_back(".apex3");
    config.extensions.push_back(".apx3");
    applyPackageEnvironment(config);
    return config;
}

bool Config::loadString(const std::string& text, std::string& error) {
    resetRegistryEnvironment(*this);
    // Restore env registries on every exit path; a malformed config must not
    // silently disable APEX3_REGISTRY_URL when the CLI falls back to defaults.
    XmlNode root;
    if (!XmlParser::parse(text, root, error)) {
        applyPackageEnvironment(*this);
        return false;
    }

    if (root.name != "config" && root.name != "apex3") {
        error = "config.xml: beklenen kok eleman <config>, bulunan <" + root.name + ">";
        applyPackageEnvironment(*this);
        return false;
    }

    if (const XmlNode* serverNode = root.child("server")) {
        if (serverNode->hasAttr("host")) server.host = fs::expandEnv(serverNode->attr("host"));
        if (serverNode->hasAttr("port")) server.port = parseInt(serverNode->attr("port"), server.port);
        if (serverNode->hasAttr("root")) server.root = fs::expandEnv(serverNode->attr("root"));
        if (serverNode->hasAttr("identity")) {
            server.identity = parseBool(serverNode->attr("identity"), server.identity);
        }
        if (serverNode->hasAttr("live")) {
            server.live = parseBool(serverNode->attr("live"), server.live);
        }
        // Live-reload socket policy can also live on <server> for convenience.
        if (serverNode->hasAttr("ws-origin")) {
            security.wsOrigin = serverNode->attr("ws-origin");
        }
        if (serverNode->hasAttr("ws-token")) {
            security.wsToken = parseBool(serverNode->attr("ws-token"), security.wsToken);
        }
    }

    if (const XmlNode* errorsNode = root.child("errors")) {
        if (errorsNode->hasAttr("mode")) errors.mode = errorsNode->attr("mode");
        if (errorsNode->hasAttr("overlay")) errors.overlay = parseBool(errorsNode->attr("overlay"), errors.overlay);
        if (errorsNode->hasAttr("detail")) errors.detail = errorsNode->attr("detail");
    }

    if (const XmlNode* vmNode = root.child("vm")) {
        if (vmNode->hasAttr("enabled")) vm.enabled = parseBool(vmNode->attr("enabled"), vm.enabled);
    }

    if (const XmlNode* node = root.child("template")) {
        if (node->hasAttr("dir")) templates.dir = fs::expandEnv(node->attr("dir"));
    }
    if (const XmlNode* node = root.child("i18n")) {
        if (node->hasAttr("dir")) i18n.dir = fs::expandEnv(node->attr("dir"));
        if (node->hasAttr("locale")) i18n.locale = node->attr("locale");
        if (node->hasAttr("fallback")) i18n.fallback = node->attr("fallback");
    }
    if (const XmlNode* node = root.child("mail")) {
        if (node->hasAttr("host")) mail.host = node->attr("host");
        if (node->hasAttr("port")) mail.port = parseInt(node->attr("port"), mail.port);
        if (node->hasAttr("from")) mail.from = node->attr("from");
        if (node->hasAttr("file")) mail.file = fs::expandEnv(node->attr("file"));
        if (node->hasAttr("timeout")) mail.timeout = parseInt(node->attr("timeout"), mail.timeout);
        if (node->hasAttr("user")) mail.user = node->attr("user");
        if (node->hasAttr("password-env")) {
            mail.password = fs::getEnv(node->attr("password-env"));
        } else if (node->hasAttr("password-file")) {
            mail.password = readSecretFile(fs::expandEnv(node->attr("password-file")));
        } else if (node->hasAttr("password")) {
            mail.password = node->attr("password");
            mail.hasPasswordText = true;
        }
        if (node->hasAttr("tls")) mail.tls = node->attr("tls");
    }

    if (const XmlNode* exts = root.child("extensions")) {
        std::vector<std::string> parsed;
        if (exts->hasAttr("list")) {
            parsed = splitList(exts->attr("list"));
        }
        for (std::size_t i = 0; i < exts->children.size(); ++i) {
            const XmlNode& child = exts->children[i];
            if (child.name == "ext" && !child.text.empty()) {
                parsed.push_back(child.text);
            }
        }
        if (!parsed.empty()) {
            std::vector<std::string> normalized;
            for (std::size_t i = 0; i < parsed.size(); ++i) {
                std::string ext = parsed[i];
                if (!ext.empty() && ext[0] != '.') ext = "." + ext;
                normalized.push_back(ext);
            }
            extensions = normalized;
        }
    }

    if (const XmlNode* routesNode = root.child("routes")) {
        for (std::size_t i = 0; i < routesNode->children.size(); ++i) {
            const XmlNode& child = routesNode->children[i];
            if (child.name != "route") continue;
            RouteSettings setting;
            setting.method = child.hasAttr("method") ? child.attr("method") : "*";
            setting.path = child.attr("path");
            setting.target = child.attr("target");
            if (!setting.path.empty() && !setting.target.empty())
                routes.push_back(setting);
        }
    }

    if (const XmlNode* deps = root.child("dependencies")) {
        for (std::size_t i = 0; i < deps->children.size(); ++i) {
            const XmlNode& child = deps->children[i];
            if (child.name != "package" && child.name != "dep") continue;
            Dependency dep;
            dep.name = child.attr("name");
            dep.version = child.attr("version");
            if (dep.name.empty() && !child.text.empty()) dep.name = child.text;
            if (!dep.name.empty()) dependencies.push_back(dep);
        }
    }

    if (const XmlNode* pkgs = root.child("packages")) {
        if (pkgs->hasAttr("install-dir")) packages.installDir = pkgs->attr("install-dir");
        if (pkgs->hasAttr("cache-dir")) packages.cacheDir = pkgs->attr("cache-dir");
        if (pkgs->hasAttr("registry")) {
            std::vector<std::string> urls = splitList(pkgs->attr("registry"));
            for (std::size_t i = 0; i < urls.size(); ++i) packages.registries.push_back(urls[i]);
        }
        for (std::size_t i = 0; i < pkgs->children.size(); ++i) {
            const XmlNode& child = pkgs->children[i];
            if (child.name == "registry" && child.hasAttr("url")) {
                packages.registries.push_back(child.attr("url"));
            } else if (child.name == "install-dir" && !child.text.empty()) {
                packages.installDir = child.text;
            } else if (child.name == "cache-dir" && !child.text.empty()) {
                packages.cacheDir = child.text;
            }
        }
    }

    // --- <security deny="..." ...> -------------------------------------------
    if (const XmlNode* sec = root.child("security")) {
        if (sec->hasAttr("deny")) {
            std::vector<std::string> extra = splitList(sec->attr("deny"));
            security.extraPatterns.insert(security.extraPatterns.end(),
                                          extra.begin(), extra.end());
        }
        if (sec->hasAttr("hidden")) {
            security.denyHidden = parseBool(sec->attr("hidden"), security.denyHidden);
        }
        if (sec->hasAttr("hosts")) {
            security.hosts = splitList(sec->attr("hosts"));
        }
        // CORS: `<security cors="https://example.com"/>` (or "*" for a public
        // API). applyResponseHeaders() already emits the header; this was the
        // missing XML side of the setting. Strip CR/LF/NUL to keep response
        // header injection impossible even with a hand-edited config.
        if (sec->hasAttr("cors")) {
            const std::string raw = sec->attr("cors");
            std::string origin;
            for (std::size_t i = 0; i < raw.size(); ++i) {
                const char ch = raw[i];
                if (ch != '\r' && ch != '\n' && ch != '\0') origin += ch;
            }
            security.corsOrigin = origin;
        }
        if (sec->hasAttr("rate")) security.rateLimit = parseInt(sec->attr("rate"), security.rateLimit);
        if (sec->hasAttr("window")) security.rateWindow = parseInt(sec->attr("window"), security.rateWindow);
        if (sec->hasAttr("ban")) security.rateBan = parseInt(sec->attr("ban"), security.rateBan);

        // Request bounds + slow-client protection.
        if (sec->hasAttr("max-body")) {
            security.maxBody = parseSize(sec->attr("max-body"), security.maxBody);
        }
        if (sec->hasAttr("max-header")) {
            security.maxHeader = parseSize(sec->attr("max-header"), security.maxHeader);
        }
        if (sec->hasAttr("max-url")) {
            security.maxUrl = parseSize(sec->attr("max-url"), security.maxUrl);
        }
        if (sec->hasAttr("read-timeout")) {
            security.readTimeout = parseInt(sec->attr("read-timeout"), security.readTimeout);
        }

        // CSRF + CSP nonce.
        if (sec->hasAttr("csrf")) security.csrf = parseBool(sec->attr("csrf"), security.csrf);
        if (sec->hasAttr("csrf-param")) security.csrfParam = sec->attr("csrf-param");
        if (sec->hasAttr("csp")) {
            std::string csp = sec->attr("csp");
            if (csp == "nonce" || csp == "on") security.cspNonce = true;
            else security.contentSecurityPolicy = csp;
        }

        // Live WebSocket origin/token (may also be given on <server>).
        if (sec->hasAttr("ws-origin")) security.wsOrigin = sec->attr("ws-origin");
        if (sec->hasAttr("ws-token")) {
            security.wsToken = parseBool(sec->attr("ws-token"), security.wsToken);
        }

        if (sec->hasAttr("exec")) {
            std::string value = sec->attr("exec");
            for (std::size_t i = 0; i < value.size(); ++i) {
                if (value[i] >= 'A' && value[i] <= 'Z')
                    value[i] = static_cast<char>(value[i] + 32);
            }
            if (value == "off" || value == "argv" || value == "shell") {
                security.exec = value;
                security.execSet = true;
            }
        }
        if (sec->hasAttr("allow")) security.execAllow = splitList(sec->attr("allow"));
        if (sec->hasAttr("exec-timeout")) {
            security.execTimeout = parseInt(sec->attr("exec-timeout"),
                                           security.execTimeout);
        }
        if (sec->hasAttr("exec-max-output")) {
            long long cap = std::strtoll(sec->attr("exec-max-output").c_str(),
                                         NULL, 10);
            if (cap > 0) security.execMaxOutput = static_cast<std::size_t>(cap);
        }
        if (sec->hasAttr("env")) {
            security.execEnvClean = sec->attr("env") == "clean";
        }
        if (sec->hasAttr("kill-tree")) {
            security.execKillTree =
                parseBool(sec->attr("kill-tree"), security.execKillTree);
        }
        if (sec->hasAttr("exec-log")) {
            security.execLog = parseBool(sec->attr("exec-log"), security.execLog);
        }
        if (sec->hasAttr("upload-max")) {
            security.maxUpload =
                parseSize(sec->attr("upload-max"), security.maxUpload);
        }
        if (sec->hasAttr("upload-dir")) {
            security.uploadDir = sec->attr("upload-dir");
        }
        if (sec->hasAttr("upload-ext")) {
            security.uploadExt = sec->attr("upload-ext");
        }

        for (std::size_t i = 0; i < sec->children.size(); ++i) {
            const XmlNode& child = sec->children[i];
            if (child.name == "deny") {
                if (child.hasAttr("patterns")) {
                    std::vector<std::string> extra =
                        splitList(child.attr("patterns"));
                    security.extraPatterns.insert(security.extraPatterns.end(),
                                                  extra.begin(), extra.end());
                }
                security.denyHidden = parseBool(child.attr("hidden"),
                                                security.denyHidden);
            } else if (child.name == "headers") {
                security.nosniff = parseBool(child.attr("nosniff"), security.nosniff);
                if (child.hasAttr("frame")) security.frameOptions = child.attr("frame");
                if (child.hasAttr("referrer")) security.referrerPolicy = child.attr("referrer");
                if (child.hasAttr("csp")) {
                    std::string csp = child.attr("csp");
                    if (csp == "nonce" || csp == "on") security.cspNonce = true;
                    else security.contentSecurityPolicy = csp;
                }
                security.hsts = parseBool(child.attr("hsts"), security.hsts);
            } else if (child.name == "limits") {
                if (child.hasAttr("max-body")) {
                    security.maxBody = parseSize(child.attr("max-body"), security.maxBody);
                }
                if (child.hasAttr("max-header")) {
                    security.maxHeader = parseSize(child.attr("max-header"), security.maxHeader);
                }
                if (child.hasAttr("max-url")) {
                    security.maxUrl = parseSize(child.attr("max-url"), security.maxUrl);
                }
                if (child.hasAttr("read-timeout")) {
                    security.readTimeout =
                        parseInt(child.attr("read-timeout"), security.readTimeout);
                }
            } else if (child.name == "csrf") {
                security.csrf = parseBool(child.attr("enabled"), security.csrf);
                if (child.hasAttr("param")) security.csrfParam = child.attr("param");
            } else if (child.name == "ws") {
                if (child.hasAttr("origin")) security.wsOrigin = child.attr("origin");
                security.wsToken = parseBool(child.attr("token"), security.wsToken);
            } else if (child.name == "process") {
                if (child.hasAttr("env")) {
                    security.execEnvClean = child.attr("env") == "clean";
                }
                if (child.hasAttr("kill-tree")) {
                    security.execKillTree =
                        parseBool(child.attr("kill-tree"), security.execKillTree);
                }
                security.execLog =
                    parseBool(child.attr("log"), security.execLog);
            } else if (child.name == "hosts") {
                if (child.hasAttr("allow")) {
                    security.hosts = splitList(child.attr("allow"));
                }
            } else if (child.name == "rate") {
                security.rateLimit = parseInt(child.attr("limit"), security.rateLimit);
                security.rateWindow = parseInt(child.attr("window"), security.rateWindow);
                security.rateBan = parseInt(child.attr("ban"), security.rateBan);
            } else if (child.name == "upload") {
                if (child.hasAttr("max"))
                    security.maxUpload = parseSize(child.attr("max"), security.maxUpload);
                if (child.hasAttr("dir")) security.uploadDir = child.attr("dir");
                if (child.hasAttr("ext")) security.uploadExt = child.attr("ext");
            }
        }
    }

    // --- <session ...> -------------------------------------------------------
    if (const XmlNode* ses = root.child("session")) {
        session.configured = true;
        session.enabled = parseBool(ses->attr("enabled"), session.enabled);
        if (ses->hasAttr("secret")) session.secret = fs::expandEnv(ses->attr("secret"));
        if (ses->hasAttr("secret-env")) session.secretEnv = ses->attr("secret-env");
        if (ses->hasAttr("secret-file")) {
            session.secretFile = fs::expandEnv(ses->attr("secret-file"));
        }
        if (ses->hasAttr("cookie")) session.cookieName = ses->attr("cookie");
        if (ses->hasAttr("samesite")) session.sameSite = ses->attr("samesite");
        session.secure = parseBool(ses->attr("secure"), session.secure);
        if (ses->hasAttr("maxage")) session.maxAge = parseInt(ses->attr("maxage"), session.maxAge);
    }

    // --- <log ...> -----------------------------------------------------------
    if (const XmlNode* logNode = root.child("log")) {
        bool enabledGiven = logNode->hasAttr("enabled");
        log.enabled = parseBool(logNode->attr("enabled"), log.enabled);
        // Naming a log file implies turning logging on (unless `enabled` is
        // spelled out explicitly, which wins).
        if (logNode->hasAttr("file")) {
            log.file = fs::expandEnv(logNode->attr("file"));
            if (!log.file.empty() && !enabledGiven) log.enabled = true;
        }
        if (logNode->hasAttr("format")) log.format = logNode->attr("format");
        for (std::size_t i = 0; i < logNode->children.size(); ++i) {
            const XmlNode& child = logNode->children[i];
            if (child.name == "file" && !child.text.empty()) {
                log.file = fs::expandEnv(child.text);
                if (!enabledGiven) log.enabled = true;
            }
        }
    }

    // --- <database default="..."><connection .../></database> ----------------
    if (const XmlNode* dbNode = root.child("database")) {
        database.defaultName = dbNode->attr("default");
        if (dbNode->hasAttr("pool"))
            database.poolEnabled =
                parseBool(dbNode->attr("pool"), database.poolEnabled);
        if (dbNode->hasAttr("pool-max"))
            database.poolMaxIdle =
                parseInt(dbNode->attr("pool-max"), database.poolMaxIdle);
        if (dbNode->hasAttr("pool-idle-timeout"))
            database.poolIdleTimeoutSeconds = parseInt(
                dbNode->attr("pool-idle-timeout"),
                database.poolIdleTimeoutSeconds);
        if (dbNode->hasAttr("pool-health-check"))
            database.poolHealthCheck = parseBool(
                dbNode->attr("pool-health-check"), database.poolHealthCheck);
        for (std::size_t i = 0; i < dbNode->children.size(); ++i) {
            const XmlNode& child = dbNode->children[i];
            if (child.name != "connection") continue;
            DatabaseConnection conn;
            conn.name = child.attr("name");
            conn.driver = child.attr("driver");
            conn.host = fs::expandEnv(child.attr("host", conn.host));
            conn.port = parseInt(child.attr("port"), conn.port);
            conn.database = fs::expandEnv(child.attr("database", child.attr("dbname")));
            conn.user = fs::expandEnv(child.attr("user"));
            conn.charset = child.attr("charset", conn.charset);
            conn.path = fs::expandEnv(child.attr("path"));
            conn.dsn = fs::expandEnv(child.attr("dsn"));
            conn.odbcDriver = fs::expandEnv(
                child.attr("odbc-driver", child.attr("odbcdriver")));
            conn.connectTimeout = parseInt(child.attr("timeout"), conn.connectTimeout);

            // Secrets: prefer indirection over plaintext.
            if (child.hasAttr("password-env")) {
                conn.password = fs::getEnv(child.attr("password-env"));
            } else if (child.hasAttr("password-file")) {
                conn.password =
                    readSecretFile(fs::expandEnv(child.attr("password-file")));
            } else if (child.hasAttr("password")) {
                conn.password = fs::expandEnv(child.attr("password"));
                conn.hasPasswordText = true;
            }
            if (conn.driver.empty()) {
                // Infer the driver from the DSN / path when it is not given.
                if (!conn.path.empty()) conn.driver = "sqlite";
                else if (conn.dsn.find("Driver=") == 0) conn.driver = "odbc";
            }
            if (!conn.name.empty()) database.connections.push_back(conn);
        }
    }

    applyPackageEnvironment(*this);
    return true;
}

bool Config::loadFile(const std::string& path, std::string& error) {
    std::ifstream in(path.c_str(), std::ios::binary);
    if (!in) {
        error = "cannot open config file: " + path;
        return false;
    }
    std::ostringstream buffer;
    buffer << in.rdbuf();
    return loadString(buffer.str(), error);
}

bool Config::isApex3File(const std::string& path) const {
    for (std::size_t i = 0; i < extensions.size(); ++i) {
        const std::string& ext = extensions[i];
        if (path.size() >= ext.size() &&
            path.compare(path.size() - ext.size(), ext.size(), ext) == 0) {
            return true;
        }
    }
    return false;
}

const DatabaseConnection* Config::findConnection(const std::string& name) const {
    std::string wanted = name;
    if (wanted.empty()) wanted = database.defaultName;
    if (wanted.empty()) return NULL;
    for (std::size_t i = 0; i < database.connections.size(); ++i) {
        if (database.connections[i].name == wanted) {
            return &database.connections[i];
        }
    }
    return NULL;
}

std::string Config::sessionSecret() const {
    if (!session.enabled) return std::string();
    if (!session.secret.empty()) return session.secret;
    if (!session.secretEnv.empty()) {
        std::string fromEnv = fs::getEnv(session.secretEnv);
        if (!fromEnv.empty()) return fromEnv; // unset variable => try the file
    }
    if (!session.secretFile.empty()) return readSecretFile(session.secretFile);
    return std::string();
}

} // namespace apex3
