#include "cli_common.h"

namespace apex3cli {
using namespace apex3;

namespace audit {

enum Level { kOk, kInfo, kWarn, kCritical };

struct Finding {
    Level level;
    std::string text;
};

const char* levelTag(Level level) {
    switch (level) {
    case kCritical: return "CRITICAL";
    case kWarn: return "WARNING ";
    case kInfo: return "info     ";
    default: return "ok       ";
    }
}

const char* levelName(Level level) {
    switch (level) {
    case kCritical: return "critical";
    case kWarn: return "warning";
    case kInfo: return "info";
    default: return "ok";
    }
}

std::string trim(const std::string& value) {
    std::size_t begin = 0, end = value.size();
    while (begin < end && (value[begin] == ' ' || value[begin] == '\t')) ++begin;
    while (end > begin &&
           (value[end - 1] == ' ' || value[end - 1] == '\t')) --end;
    return value.substr(begin, end - begin);
}

std::vector<std::string> splitList(const std::string& value) {
    std::vector<std::string> out;
    std::size_t start = 0;
    while (start <= value.size()) {
        std::size_t comma = value.find(',', start);
        std::string item = trim(value.substr(
            start, comma == std::string::npos ? std::string::npos
                                              : comma - start));
        if (!item.empty()) out.push_back(item);
        if (comma == std::string::npos) break;
        start = comma + 1;
    }
    return out;
}

std::string lowerCopy(const std::string& value) {
    std::string out = value;
    for (std::size_t i = 0; i < out.size(); ++i) {
        if (out[i] >= 'A' && out[i] <= 'Z')
            out[i] = static_cast<char>(out[i] + 32);
    }
    return out;
}

std::string jsonEscape(const std::string& value) {
    static const char* hex = "0123456789abcdef";
    std::string out;
    out.reserve(value.size() + 2);
    for (std::size_t i = 0; i < value.size(); ++i) {
        unsigned char c = static_cast<unsigned char>(value[i]);
        switch (c) {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\b': out += "\\b"; break;
        case '\f': out += "\\f"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        default:
            if (c < 0x20) {
                out += "\\u00";
                out += hex[(c >> 4) & 0xF];
                out += hex[c & 0xF];
            } else {
                out += static_cast<char>(c);
            }
        }
    }
    return out;
}

// Collects `out` files under `dir` that match `patterns` (glob). Depth and
// count are capped so an audit of a huge tree still finishes instantly.
void scan(const std::string& dir, const std::vector<std::string>& patterns,
          int depth, int& budget, std::vector<std::string>& out) {
    if (depth < 0 || budget <= 0) return;
    std::vector<fs::DirEntry> entries = fs::listDirectory(dir);
    for (std::size_t i = 0; i < entries.size() && budget > 0; ++i) {
        const fs::DirEntry& entry = entries[i];
        std::string path = fs::join(dir, entry.name);
        if (entry.isDirectory) {
            bool hidden = !entry.name.empty() && entry.name[0] == '.';
            if (hidden) {
                // Report the hidden directory itself, then do not descend:
                // .git/.svn contents are noise, their existence is the point.
                if (budget > 0) {
                    out.push_back(fs::toForwardSlashes(path) + "/");
                    --budget;
                }
                continue;
            }
            if (entry.name == "apex3_packages") continue; // installed store
            scan(path, patterns, depth - 1, budget, out);
        } else {
            std::string lower = entry.name;
            for (std::size_t k = 0; k < lower.size(); ++k) {
                if (lower[k] >= 'A' && lower[k] <= 'Z') {
                    lower[k] = static_cast<char>(lower[k] + 32);
                }
            }
            for (std::size_t k = 0; k < patterns.size(); ++k) {
                if (server::globMatch(patterns[k], lower)) {
                    out.push_back(fs::toForwardSlashes(path));
                    --budget;
                    break;
                }
            }
        }
    }
}

} // namespace audit

int cmdAudit(const Config& config, const std::string& configFile,
             bool json) {
    using namespace audit;

    std::vector<Finding> findings;
    std::string root = fs::absolute(config.server.root);
    std::string rootSlash = fs::toForwardSlashes(root);

    if (!json) {
        std::cout << "apex3 audit - server " << APEX3_VERSION_STRING << "\n";
        std::cout << "  config : "
                  << (configFile.empty() ? "(defaults)" : configFile) << "\n";
        std::cout << "  root   : " << rootSlash << "\n";
        std::cout << "  listen : " << config.server.host << ":"
                  << config.server.port << "\n";
        std::cout << "  live   : " << (config.server.live ? "on" : "off") << "\n";
        std::cout << "  exec   : " << config.security.exec
                  << " (timeout=" << config.security.execTimeout << "ms, maxOutput="
                  << config.security.execMaxOutput << " bytes, allow="
                  << (config.security.execAllow.empty()
                          ? std::string("any")
                          : std::string("allowlist")) << ")\n";
        std::cout << "\n";
    }

    // --- 1. Files the server refuses to serve --------------------------------
    std::vector<std::string> patterns;
    patterns.push_back("config.xml");
    patterns.push_back(".env");
    patterns.push_back(".env.*");
    patterns.push_back("*.env");
    patterns.push_back("*.sql");
    patterns.push_back("*.db");
    patterns.push_back("*.sqlite");
    patterns.push_back("*.sqlite3");
    patterns.push_back("*.log");
    patterns.push_back("*.key");
    patterns.push_back("*.pem");
    patterns.push_back("*.bak");
    patterns.push_back("*.old");
    patterns.push_back("*.lock");

    int budget = 64;
    std::vector<std::string> sensitive;
    if (fs::isDirectory(root)) {
        scan(root, patterns, 3, budget, sensitive);
    } else {
        findings.push_back({kWarn, "served root does not exist: " + rootSlash});
    }

    bool configInRoot = false;
    if (fs::isFile(fs::join(root, "config.xml"))) configInRoot = true;

    if (sensitive.empty() && !configInRoot) {
        findings.push_back(
            {kOk, "no credential/database/backup files inside the served root"});
    } else {
        for (std::size_t i = 0; i < sensitive.size(); ++i) {
            bool blocked = server::isDeniedPath(
                config, sensitive[i].substr(
                            sensitive[i].find(rootSlash) == 0
                                ? rootSlash.size() + (rootSlash.back() == '/' ? 0 : 1)
                                : 0));
            if (blocked) {
                findings.push_back({kInfo, "blocked by the deny list (served as 404): " +
                                               sensitive[i]});
            } else {
                findings.push_back({kWarn, "sensitive file inside the web root: " +
                                               sensitive[i]});
            }
        }
        if (configInRoot) {
            findings.push_back(
                {kInfo,
                 "config.xml sits inside the served root â€” the server answers "
                 "404 for it; keep credentials out of the web root anyway"});
        }
    }

    // --- 2. Network exposure -------------------------------------------------
    if (config.server.host == "0.0.0.0" || config.server.host == "*" ||
        config.server.host.empty()) {
        findings.push_back(
            {kWarn, "listening on every interface (" +
                        (config.server.host.empty() ? std::string("0.0.0.0")
                                                    : config.server.host) +
                        ") â€” put a firewall or reverse proxy in front"});
    } else if (fs::isLoopbackAddress(config.server.host)) {
        findings.push_back({kOk, "listening on loopback only (" +
                                     config.server.host + ")"});
    } else {
        findings.push_back({kInfo, "listening on " + config.server.host});
    }

    if (config.security.hosts.empty()) {
        findings.push_back({kOk,
                            "Host header allowlist active (DNS-rebinding "
                            "protection) â€” defaults in effect"});
    } else if (config.security.hosts.size() == 1 &&
               config.security.hosts[0] == "*") {
        findings.push_back({kWarn, "Host header check disabled (hosts=\"*\")"});
    }

    // --- 3. Rate limiting ----------------------------------------------------
    if (config.security.rateLimit <= 0) {
        findings.push_back({kWarn,
                            "rate limiting is OFF â€” enable it with "
                            "<security rate=\"300\" window=\"60\"/>"});
    } else {
        findings.push_back({kOk, "rate limiting: " +
                                     std::to_string(config.security.rateLimit) +
                                     " requests / " +
                                     std::to_string(config.security.rateWindow) +
                                     "s, ban " +
                                     std::to_string(config.security.rateBan) +
                                     "s"});
    }

    // --- 4. Error reporting --------------------------------------------------
    if (config.errors.detail == "always") {
        findings.push_back({kWarn,
                            "errors detail=\"always\" â€” file paths and source "
                            "lines are shown to remote visitors too"});
    } else if (config.errors.detail == "never") {
        findings.push_back({kOk, "errors detail=\"never\" (generic pages for "
                                 "everybody)"});
    } else {
        findings.push_back({kOk,
                            "errors detail=\"local\" â€” full detail for "
                            "loopback clients only"});
    }
    if (config.errors.mode == "report") {
        findings.push_back({kInfo,
                            "errors mode=\"report\" â€” errors keep serving with "
                            "the overlay instead of crashing"});
    } else {
        findings.push_back({kInfo, "errors mode=\"throw\" â€” first error is "
                                   "fatal"});
    }

    // --- 5. Session ----------------------------------------------------------
    if (config.session.enabled) {
        if (config.sessionSecret().empty()) {
            if (config.session.configured) {
                // <session> is spelled out, so sessions are meant to be used.
                findings.push_back(
                    {kWarn,
                     "<session> is configured but has no signing secret â€” "
                     "anyone can forge the apex3_session cookie; set "
                     "secret-env=\"APEX3_SESSION_SECRET\" or secret-file="});
            } else {
                findings.push_back(
                    {kInfo,
                     "sessions are unsigned (no <session secret.../> yet) â€” "
                     "add secret-env= or secret-file= once you start using "
                     "setSession()"});
            }
        } else {
            std::string secretSource = "config.xml";
            bool secretInFile = !config.session.secretEnv.empty() ||
                                !config.session.secretFile.empty();
            if (!config.session.secretEnv.empty()) {
                secretSource =
                    "environment variable " + config.session.secretEnv;
            } else if (!config.session.secretFile.empty()) {
                secretSource = "file " + config.session.secretFile;
            }
            findings.push_back(
                {secretInFile ? kOk : kWarn,
                 "session cookies are signed (HMAC-SHA256) â€” secret from " +
                     secretSource +
                     (secretInFile ? std::string()
                                   : std::string(" (plaintext in config.xml - "
                                                 "prefer secret-env= or secret-file=)"))});
            if (config.sessionSecret().size() < 16) {
                findings.push_back(
                    {kWarn,
                     "session signing secret is shorter than 16 characters"});
            }
        }
        if (!config.session.secure) {
            findings.push_back({kInfo,
                                "session cookie has no Secure flag (fine for "
                                "local http, set secure=\"true\" behind TLS)"});
        }
        if (lowerCopy(config.session.sameSite) == "none" &&
            !config.session.secure) {
            findings.push_back(
                {kWarn,
                 "SameSite=None requires Secure; browsers reject the cookie"});
        }
    } else {
        findings.push_back({kInfo, "sessions are disabled"});
    }

    // --- 6. Log --------------------------------------------------------------
    if (config.log.enabled && !config.log.file.empty()) {
        findings.push_back({kOk, "access log: " +
                                     fs::toForwardSlashes(config.log.file) +
                                     (config.log.format == "combined"
                                          ? " (combined)"
                                          : " (common)")});
    } else {
        findings.push_back({kInfo, "access log disabled (<log enabled=\"true\" "
                                   "file=\"access.log\"/>)"});
    }

    // --- 7. Identity + headers ----------------------------------------------
    findings.push_back(config.server.identity
                           ? Finding{kOk,
                                     "server identity ON â€” Server / "
                                     "X-Powered-By headers and the "
                                     "window.Apex3 console script are sent"}
                           : Finding{kOk,
                                     "server identity OFF â€” anonymous "
                                     "responses (<server identity=\"off\"/>)"});
    if (config.security.nosniff) {
        findings.push_back({kOk,
                            "X-Content-Type-Options: nosniff, X-Frame-Options: " +
                                (config.security.frameOptions.empty()
                                     ? std::string("(off)")
                                     : config.security.frameOptions)});
    } else {
        findings.push_back({kWarn, "X-Content-Type-Options: nosniff disabled"});
    }
    if (config.security.cspNonce) {
        findings.push_back({kOk,
                            "nonce-based Content-Security-Policy generated "
                            "per HTML response (<security csp=\"nonce\"/>)"});
    } else if (config.security.contentSecurityPolicy.empty()) {
        findings.push_back({kWarn,
                            "no Content-Security-Policy - use "
                            "<security csp=\"nonce\"/> or set a static policy"});
    } else {
        findings.push_back({kOk, "Content-Security-Policy set"});
    }
    if (config.security.hsts) {
        findings.push_back({kOk, "HSTS enabled"});
    } else {
        findings.push_back({kInfo,
                            "HSTS off (enable with <security><headers "
                            "hsts=\"true\"/></security> once behind TLS)"});
    }

    // --- 8. Process execution hardening -------------------------------------
    if (config.security.exec == "off") {
        findings.push_back({kOk, "process execution disabled (exec=\"off\")"});
    } else if (config.security.exec == "shell" &&
               config.security.execAllow.empty()) {
        findings.push_back({kWarn,
                            "exec=\"shell\" without an allowlist is risky - "
                            "prefer exec=\"argv\" or set allow=\"...\""});
    } else {
        findings.push_back({kOk, "process execution policy: " +
                                     config.security.exec +
                                     (config.security.execAllow.empty()
                                          ? std::string(" (no allowlist)")
                                          : std::string(" (allowlist)"))});
    }
    if (config.security.exec != "off") {
        findings.push_back(config.security.execEnvClean
                               ? Finding{kOk, "child processes get a cleaned "
                                              "environment (env=\"clean\")"}
                               : Finding{kWarn,
                                         "child processes inherit every "
                                         "environment variable - use env=\"clean\""});
        findings.push_back(config.security.execKillTree
                               ? Finding{kOk, "kill-tree enabled for children"}
                               : Finding{kWarn,
                                         "kill-tree disabled - descendants "
                                         "may survive a timeout"});
        findings.push_back(config.security.execLog
                               ? Finding{kOk, "exec audit log enabled"}
                               : Finding{kInfo,
                                         "exec audit log disabled - use "
                                         "exec-log=\"on\" to record children"});
    }

    // --- 9. Request limits ---------------------------------------------------
    findings.push_back(config.security.maxBody <= 8 * 1024 * 1024
                           ? Finding{kOk, "request body limit: " +
                                              std::to_string(
                                                  config.security.maxBody) +
                                              " bytes"}
                           : Finding{kWarn,
                                     "request body limit is very high (" +
                                         std::to_string(config.security.maxBody) +
                                         " bytes)"});
    findings.push_back(config.security.maxHeader <= 64 * 1024
                           ? Finding{kOk, "request header limit: " +
                                              std::to_string(
                                                  config.security.maxHeader) +
                                              " bytes"}
                           : Finding{kWarn,
                                     "request header limit is very high (" +
                                         std::to_string(
                                             config.security.maxHeader) +
                                         " bytes)"});
    findings.push_back(config.security.maxUrl <= 8 * 1024
                           ? Finding{kOk, "request target limit: " +
                                              std::to_string(config.security.maxUrl) +
                                              " bytes"}
                           : Finding{kWarn,
                                     "request target limit is very high (" +
                                         std::to_string(config.security.maxUrl) +
                                         " bytes)"});
    findings.push_back(config.security.readTimeout > 0 &&
                               config.security.readTimeout <= 15000
                           ? Finding{kOk,
                                     "request read timeout: " +
                                         std::to_string(
                                             config.security.readTimeout) +
                                         "ms"}
                           : Finding{kWarn,
                                     "request read timeout is missing or "
                                     "too permissive (" +
                                         std::to_string(
                                             config.security.readTimeout) +
                                         "ms)"});

    // --- 10. CSRF + live socket ----------------------------------------------
    findings.push_back(config.security.csrf
                           ? Finding{kOk,
                                     "CSRF helpers enabled (csrf.token() / "
                                     "csrf.verify())"}
                           : Finding{kInfo,
                                     "CSRF helpers disabled - use "
                                     "<security csrf=\"on\"/> for form posts"});
    findings.push_back(
        config.security.wsOrigin != "*"
            ? Finding{kOk, "WebSocket origin policy: " +
                               (config.security.wsOrigin.empty()
                                    ? std::string("self")
                                    : config.security.wsOrigin)}
            : Finding{kWarn, "WebSocket origin check disabled (ws-origin=\"*\")"});
    if (config.security.wsToken) {
        findings.push_back({kOk, "live-reload WebSocket token enabled"});
    } else if (config.server.live) {
        findings.push_back({kWarn,
                            "live reload is on but ws-token is off - any "
                            "site can open the debug socket"});
    } else {
        findings.push_back({kInfo, "WebSocket token disabled (live reload off)"});
    }
    if (config.session.enabled && !config.session.secure &&
        !fs::isLoopbackAddress(config.server.host)) {
        findings.push_back({kWarn,
                            "session cookie is not Secure on a public "
                            "listener - use <session secure=\"true\"/> with TLS"});
    }

    // --- 11. TLS posture -------------------------------------------------------
    // --- 11. TLS posture -------------------------------------------------------
    findings.push_back({kOk, "TLS handled by runtime; enforce TLS 1.2+ in production"});
    findings.push_back({kInfo,
                        "outbound TLS verification uses system/runtime defaults; "
                        "review deployment CA bundle for production"});


    // --- 12. Supply chain pinning ---------------------------------------------
    std::string lockPath = fs::join(fs::currentDir(), "apex3.lock");
    if (!fs::isFile(lockPath)) {
        findings.push_back(
            !config.dependencies.empty()
                ? Finding{kWarn,
                          "dependencies are declared but apex3.lock is missing "
                          "- run `apex3 install` to pin versions and sha256"}
                : Finding{kInfo, "no apex3.lock (no dependencies declared)"});
    } else {
        Lockfile lock;
        std::string lockError;
        if (!lock.loadFile(lockPath, lockError)) {
            findings.push_back(
                {kWarn, "apex3.lock cannot be parsed: " + lockError});
        } else {
            std::size_t unpinned = 0;
            for (std::size_t i = 0; i < lock.entries.size(); ++i) {
                if (lock.entries[i].sha256.empty()) ++unpinned;
            }
            findings.push_back(
                unpinned == 0
                    ? Finding{kOk,
                              "apex3.lock pins " +
                                  std::to_string(lock.entries.size()) +
                                  " package(s) with sha256"}
                    : Finding{kWarn,
                              "apex3.lock has " + std::to_string(unpinned) +
                                  " unpinned package(s) (missing sha256)"});
        }
    }

    // --- 13. Allowlist hygiene -------------------------------------------------
    if (!config.security.execAllow.empty()) {
        std::size_t suspicious = 0;
        for (std::size_t i = 0; i < config.security.execAllow.size(); ++i) {
            const std::string& item = config.security.execAllow[i];
            if (item.empty() || item.find('/') != std::string::npos ||
                item.find('\\') != std::string::npos ||
                item.find("..") != std::string::npos ||
                item.find_first_of("*?;&|$`") != std::string::npos) {
                ++suspicious;
                findings.push_back(
                    {kWarn,
                     "exec allowlist entry is a path/pattern, not a program "
                     "name (only its basename is matched): " + item});
            }
        }
        if (suspicious == 0) {
            findings.push_back(
                {kOk, "exec allowlist: " +
                          std::to_string(config.security.execAllow.size()) +
                          " program name(s)"});
        }
    }

    std::string wsPolicy = trim(config.security.wsOrigin);
    if (!wsPolicy.empty() && wsPolicy != "self" && wsPolicy != "*") {
        std::vector<std::string> entries = splitList(wsPolicy);
        std::size_t suspicious = 0;
        for (std::size_t i = 0; i < entries.size(); ++i) {
            const std::string& item = entries[i];
            std::string problem;
            if (item == "*") {
                problem = "wildcard entry disables the check";
            } else {
                std::size_t schemeEnd = item.find("://");
                if (schemeEnd != std::string::npos) {
                    std::string scheme = lowerCopy(item.substr(0, schemeEnd));
                    if (scheme != "http" && scheme != "https" &&
                        scheme != "ws" && scheme != "wss") {
                        problem = "unexpected origin scheme: " + scheme;
                    } else {
                        std::string authority = item.substr(schemeEnd + 3);
                        if (authority.find('/') != std::string::npos ||
                            authority.find('@') != std::string::npos) {
                            problem = "origin entry must not carry path/userinfo";
                        }
                    }
                } else if (item.find('/') != std::string::npos ||
                           item.find('\\') != std::string::npos ||
                           item.find('@') != std::string::npos) {
                    problem = "origin entry must be a scheme://authority or a bare host";
                }
            }
            if (!problem.empty()) {
                ++suspicious;
                findings.push_back({kWarn,
                                    "WebSocket origin allowlist: " + problem +
                                        " (" + item + ")"});
            }
        }
        if (suspicious == 0 && !entries.empty()) {
            findings.push_back(
                {kOk, "WebSocket origin allowlist: " +
                          std::to_string(entries.size()) +
                          " well-formed entr(ies)"});
        }
    }

    if (config.security.execMaxOutput > 16 * 1024 * 1024) {
        findings.push_back(
            {kWarn, "exec output cap is very high (" +
                        std::to_string(config.security.execMaxOutput) +
                        " bytes) - a child can exhaust memory before the cap"});
    } else if (config.security.exec != "off") {
        findings.push_back(
            {kOk, "exec output cap: " +
                      std::to_string(config.security.execMaxOutput) + " bytes"});
    }

    // --- report ---------------------------------------------------------------
    int criticals = 0, warnings = 0, infos = 0, oks = 0;
    for (std::size_t i = 0; i < findings.size(); ++i) {
        switch (findings[i].level) {
        case kCritical: ++criticals; break;
        case kWarn: ++warnings; break;
        case kInfo: ++infos; break;
        default: ++oks; break;
        }
    }

    if (json) {
        auto j = [](const std::string& s) { return jsonEscape(s); };
        std::cout << "{\n"
                  << "  \"version\": \"" << APEX3_VERSION_STRING << "\",\n"
                  << "  \"config\": \"" << j(configFile) << "\",\n"
                  << "  \"root\": \"" << j(rootSlash) << "\",\n"
                  << "  \"listen\": {\"host\": \"" << j(config.server.host)
                  << "\", \"port\": " << config.server.port << "},\n"
                  << "  \"settings\": {\n"
                  << "    \"live\": " << (config.server.live ? "true" : "false")
                  << ",\n"
                  << "    \"exec\": \"" << j(config.security.exec) << "\",\n"
                  << "    \"execAllow\": "
                  << (config.security.execAllow.empty() ? "false" : "true")
                  << ",\n"
                  << "    \"execEnvClean\": "
                  << (config.security.execEnvClean ? "true" : "false")
                  << ",\n"
                  << "    \"execKillTree\": "
                  << (config.security.execKillTree ? "true" : "false")
                  << ",\n"
                  << "    \"execLog\": "
                  << (config.security.execLog ? "true" : "false")
                  << ",\n"
                  << "    \"maxBody\": " << config.security.maxBody << ",\n"
                  << "    \"maxHeader\": " << config.security.maxHeader << ",\n"
                  << "    \"maxUrl\": " << config.security.maxUrl << ",\n"
                  << "    \"readTimeout\": " << config.security.readTimeout
                  << ",\n"
                  << "    \"cspNonce\": "
                  << (config.security.cspNonce ? "true" : "false")
                  << ",\n"
                  << "    \"csrf\": " << (config.security.csrf ? "true" : "false")
                  << ",\n"
                  << "    \"wsOrigin\": \"" << j(config.security.wsOrigin)
                  << "\",\n"
                  << "    \"wsToken\": "
                  << (config.security.wsToken ? "true" : "false") << "\n"
                  << "  },\n"
                  << "  \"summary\": {\"ok\": " << oks << ", \"info\": " << infos
                  << ", \"warning\": " << warnings
                  << ", \"critical\": " << criticals
                  << ", \"status\": \""
                  << (criticals > 0 ? "critical"
                                    : (warnings > 0 ? "warning" : "clean"))
                  << "\"},\n"
                  << "  \"findings\": [\n";
        for (std::size_t i = 0; i < findings.size(); ++i) {
            std::cout << "    {\"level\": \""
                      << levelName(findings[i].level) << "\", \"message\": \""
                      << j(findings[i].text) << "\"}"
                      << (i + 1 < findings.size() ? "," : "") << "\n";
        }
        std::cout << "  ]\n}\n";
    } else {
        for (std::size_t i = 0; i < findings.size(); ++i) {
            if (findings[i].level == kOk) continue;
            std::cout << "[" << levelTag(findings[i].level) << "] "
                      << findings[i].text << "\n";
        }
        std::cout << "\n" << oks << " ok, " << warnings << " warning(s), "
                  << criticals << " critical\n";
    }
    if (criticals > 0) return 2;
    if (warnings > 0) return 1;
    return 0;
}


} // namespace apex3cli
