#ifndef APEX3_CONFIG_CONFIG_H
#define APEX3_CONFIG_CONFIG_H

#include <string>
#include <vector>

namespace apex3 {

struct Dependency {
    std::string name;
    std::string version; // empty or "latest" means the latest available
};

struct ServerSettings {
    std::string host = "127.0.0.1";
    int port = 8080;
    std::string root = ".";
    // true  => Server / X-Powered-By headers + the `window.Apex3` console
    //          script are sent (default: the runtime is proud of itself and
    //          a curious visitor may look it up).
    // false => the server stays anonymous (headers + script omitted).
    bool identity = true;
};

struct ErrorSettings {
    // "report" : collect and display diagnostics, keep running (live default)
    // "throw"  : treat the first error as fatal
    std::string mode = "report";
    bool overlay = true;
    // "always" : show file/line/source detail to every client
    // "local"  : show detail only to loopback/unknown clients (default),
    //            remote clients get a generic page without paths/sources
    // "never"  : generic page for everyone
    std::string detail = "local";
};

struct VmSettings {
    bool enabled = true;
};

struct PackageSettings {
    std::vector<std::string> registries; // index.xml URLs
    std::string installDir = "apex3_packages";
    std::string cacheDir; // empty => default location
};

// Static-file deny rules. The built-in defaults (config.xml, dotfiles,
// backups, *.sql/*.log/*.lock, ...) always apply; `extraPatterns` comes from
// <security><deny patterns="..."/> and only adds to them.
struct SecuritySettings {
    std::vector<std::string> extraPatterns;
    bool denyHidden = true; // any "." prefixed segment

    // Response hardening headers (all optional; empty => not sent).
    bool nosniff = true;
    std::string frameOptions = "SAMEORIGIN";
    std::string referrerPolicy = "strict-origin-when-cross-origin";
    std::string contentSecurityPolicy; // empty => not sent
    bool hsts = false;

    // Host header allowlist (DNS-rebinding protection). Empty entries in the
    // list mean "use the defaults" (localhost, 127.0.0.1, ::1, *.localhost
    // and the configured server.host). "*" disables the check entirely.
    std::vector<std::string> hosts;

    // Simple per-client rate limiting (token bucket). limit <= 0 disables it.
    int rateLimit = 300;   // requests per window
    int rateWindow = 60;   // seconds
    int rateBan = 15;      // seconds to ban an abusive client
};

// Session cookie: signed with HMAC-SHA256 when a secret is configured so a
// visitor cannot forge session contents. The secret can come from config.xml
// (discouraged) or from the environment via `secret-env` (recommended).
struct SessionSettings {
    bool enabled = true;
    bool configured = false; // an explicit <session> element was present
    std::string secret;
    std::string secretEnv;
    std::string secretFile; // first line of a file (kept out of config.xml)
    std::string cookieName = "apex3_session";
    std::string sameSite = "Lax"; // Lax | Strict | None
    bool secure = false;          // add the Secure attribute
    int maxAge = 86400;           // seconds; < 0 => session cookie
};

struct LogSettings {
    bool enabled = false;
    std::string file;   // empty => stdout only
    std::string format; // "common" (default) or "combined"
};

// One named database connection (<database><connection .../>), PDO-style.
struct DatabaseConnection {
    std::string name;
    std::string driver; // "sqlite" | "mysql" | "odbc"
    std::string host = "127.0.0.1";
    int port = 0;
    std::string database;
    std::string user;
    std::string password;     // resolved (from password / password-env / -file)
    std::string charset = "utf8mb4";
    std::string path;         // sqlite
    std::string dsn;          // odbc connection string / extra options
    int connectTimeout = 5;   // seconds
    bool hasPasswordText = false; // password came as plaintext in config.xml
};

struct DatabaseSettings {
    std::string defaultName; // <database default="..."/>
    std::vector<DatabaseConnection> connections;
};

// Project configuration, loaded from `config.xml`. Supports the `.htaccess`
// idea: a config applies to its directory and, when merged, to subdirectories.
// Only a safe subset of keys may be inherited from a sub-directory config
// (see Router::nearestConfig) — <server>, <database>, <session> and <log>
// always come from the project-root config so a config.xml dropped into the
// web root cannot change the server behaviour or read credentials.
struct Config {
    ServerSettings server;
    ErrorSettings errors;
    VmSettings vm;
    std::vector<std::string> extensions; // e.g. ".apex3", ".apx3"
    std::vector<Dependency> dependencies;
    PackageSettings packages;
    SecuritySettings security;
    SessionSettings session;
    LogSettings log;
    DatabaseSettings database;

    static Config defaults();
    static const char* defaultFileName(); // "config.xml"

    // Merges the given document onto the current values.
    bool loadFile(const std::string& path, std::string& error);
    bool loadString(const std::string& text, std::string& error);

    bool isApex3File(const std::string& path) const;

    // Finds a named connection ("" => the default one). Returns NULL when the
    // name is unknown.
    const DatabaseConnection* findConnection(const std::string& name) const;

    // Resolves the session signing secret (config value, else the
    // environment variable named by `secret-env`). Empty when unset.
    std::string sessionSecret() const;
};

} // namespace apex3

#endif // APEX3_CONFIG_CONFIG_H
