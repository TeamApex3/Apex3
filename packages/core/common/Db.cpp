#include "common/Db.h"

#include <algorithm>
#include <cstdlib>
#include <iomanip>
#include <sstream>

#include "common/Sha256.h"
#include "common/SqliteConn.h"

#ifdef APEX3_WITH_MARIADB
#include "common/MysqlConn.h"
#endif

#ifndef APEX3_NO_ODBC
#include "common/OdbcConn.h"
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifdef _WIN32
#include <windows.h>
#endif
#include <sql.h>
#include <sqlext.h>
#endif

namespace apex3 {

DbConn::~DbConn() {}

std::string DbValue::legacyText() const {
    switch (kind) {
    case Null:
        return "null";
    case Int:
        return std::to_string(i);
    case Float: {
        // SQLite prints REALs with 15 significant digits; match that spelling
        // so typed and untyped results agree for a plain number.
        std::ostringstream out;
        out << std::setprecision(15) << d;
        return out.str();
    }
    case Text:
    case Blob:
        return text;
    }
    return "null";
}

namespace {

std::string trimCopy(const std::string& value) {
    std::size_t begin = 0;
    while (begin < value.size() &&
           (value[begin] == ' ' || value[begin] == '\t')) {
        ++begin;
    }
    std::size_t end = value.size();
    while (end > begin &&
           (value[end - 1] == ' ' || value[end - 1] == '\t')) {
        --end;
    }
    return value.substr(begin, end - begin);
}

std::string lowerCopy(const std::string& value) {
    std::string out = value;
    for (std::size_t i = 0; i < out.size(); ++i) {
        if (out[i] >= 'A' && out[i] <= 'Z') {
            out[i] = static_cast<char>(out[i] + 32);
        }
    }
    return out;
}

bool nativeMysqlAvailable() {
#ifdef APEX3_WITH_MARIADB
    return true;
#else
    return false;
#endif
}

bool odbcAvailable() {
#ifdef APEX3_NO_ODBC
    return false;
#else
    return true;
#endif
}

// PDO-style prefix -> ODBC driver name to try when the caller did not supply
// an explicit one. Users can always override with `odbc_driver=` / `odbc-driver`.
const char* defaultOdbcDriver(const std::string& prefix) {
    if (prefix == "postgres" || prefix == "pgsql" ||
        prefix == "postgresql") {
        return "PostgreSQL Unicode";
    }
    if (prefix == "sqlsrv" || prefix == "mssql" || prefix == "microsoft") {
        return "ODBC Driver 17 for SQL Server";
    }
    if (prefix == "mysql" || prefix == "mariadb") {
        return "MariaDB ODBC 3.1 Driver";
    }
    if (prefix == "oracle" || prefix == "ora") {
        return "Oracle ODBC Driver";
    }
    if (prefix == "db2") {
        return "IBM DB2 ODBC DRIVER";
    }
    if (prefix == "firebird") {
        return "Firebird/InterBase(r) driver";
    }
    if (prefix == "access") {
        return "Microsoft Access Driver (*.mdb, *.accdb)";
    }
    return "";
}

// Splits a PDO DSN body on ';' but treats { ... } as a quoted value, so a
// password or driver name may legally contain a semicolon. A doubled '}}'
// inside braces is a literal '}'.
std::vector<std::string> splitDsnPairs(const std::string& body) {
    std::vector<std::string> pairs;
    std::size_t pos = 0;
    while (pos < body.size()) {
        std::size_t end = pos;
        int braces = 0;
        while (end < body.size()) {
            const char c = body[end];
            if (c == '{') {
                ++braces;
            } else if (c == '}') {
                if (end + 1 < body.size() && body[end + 1] == '}') {
                    ++end; // escaped brace, not the end of the quoted value
                } else if (braces > 0) {
                    --braces;
                }
            } else if (c == ';' && braces == 0) {
                break;
            }
            ++end;
        }
        pairs.push_back(body.substr(pos, end - pos));
        pos = end + 1;
    }
    return pairs;
}

// Removes the braces added by ODBC-style quoting and un-doubles '}}'.
std::string unbraceValue(const std::string& value) {
    if (value.size() < 2 || value[0] != '{' ||
        value[value.size() - 1] != '}') {
        return value;
    }
    std::string out;
    const std::size_t last = value.size() - 1;
    for (std::size_t i = 1; i < last; ++i) {
        if (value[i] == '}' && i + 1 < last && value[i + 1] == '}') {
            out += '}';
            ++i;
        } else {
            out += value[i];
        }
    }
    return out;
}

bool containsName(const std::vector<std::string>& names,
                  const std::string& candidate) {
    for (std::size_t i = 0; i < names.size(); ++i) {
        if (lowerCopy(names[i]) == lowerCopy(candidate)) return true;
    }
    return false;
}

// Well-known driver names per family, most common first. Installed drivers
// with a matching keyword are appended after these.
std::vector<std::string> builtinOdbcNames(const std::string& prefix) {
    std::vector<std::string> out;
    if (prefix == "postgres" || prefix == "pgsql" ||
        prefix == "postgresql") {
        out.push_back("PostgreSQL Unicode");
        out.push_back("PostgreSQL Unicode(x64)");
        out.push_back("psqlODBC");
    } else if (prefix == "sqlsrv" || prefix == "mssql" ||
               prefix == "microsoft" || prefix == "oledb") {
        out.push_back("ODBC Driver 18 for SQL Server");
        out.push_back("ODBC Driver 17 for SQL Server");
        out.push_back("SQL Server Native Client 11.0");
        out.push_back("SQL Server");
    } else if (prefix == "mysql" || prefix == "mariadb") {
        out.push_back("MariaDB ODBC 3.1 Driver");
        out.push_back("MySQL ODBC 8.0 Unicode Driver");
        out.push_back("MySQL ODBC 8.0 Driver");
    } else if (prefix == "oracle" || prefix == "ora") {
        out.push_back("Oracle ODBC Driver");
    } else if (prefix == "db2") {
        out.push_back("IBM DB2 ODBC DRIVER");
    } else if (prefix == "firebird") {
        out.push_back("Firebird/InterBase(r) driver");
    } else if (prefix == "access") {
        out.push_back("Microsoft Access Driver (*.mdb, *.accdb)");
    }
    return out;
}

// Case-insensitive keywords used both for candidate discovery and for
// deciding whether a family is usable on this machine.
std::vector<std::string> familyKeywords(const std::string& prefix) {
    std::vector<std::string> out;
    if (prefix == "postgres" || prefix == "pgsql" ||
        prefix == "postgresql") {
        out.push_back("postgres");
    } else if (prefix == "sqlsrv" || prefix == "mssql" ||
               prefix == "microsoft" || prefix == "oledb") {
        out.push_back("sql server");
    } else if (prefix == "mysql" || prefix == "mariadb") {
        out.push_back("mysql");
        out.push_back("maria");
    } else if (prefix == "oracle" || prefix == "ora") {
        out.push_back("oracle");
    } else if (prefix == "db2") {
        out.push_back("db2");
    } else if (prefix == "firebird") {
        out.push_back("firebird");
    } else if (prefix == "access") {
        out.push_back("access");
    }
    return out;
}

bool odbcFamilyInstalled(const std::vector<std::string>& installed,
                         const std::string& prefix) {
    const std::vector<std::string> keywords = familyKeywords(prefix);
    for (std::size_t k = 0; k < keywords.size(); ++k) {
        for (std::size_t i = 0; i < installed.size(); ++i) {
            if (lowerCopy(installed[i]).find(keywords[k]) !=
                std::string::npos) {
                return true;
            }
        }
    }
    return false;
}

} // namespace

std::string resolveDbDriver(const std::string& name) {
    std::string prefix = lowerCopy(trimCopy(name));
    if (prefix == "sqlite" || prefix == "sqlite3") return "sqlite";
    if (prefix == "mysql" || prefix == "mariadb") return "mysql";
    // Everything else is delegated to the system ODBC driver manager. The
    // concrete server driver (PostgreSQL, SQL Server, Oracle, ...) lives on
    // the machine — Apex3 never bundles it.
    if (prefix == "odbc" || prefix == "oledb" || prefix == "postgres" ||
        prefix == "pgsql" || prefix == "postgresql" || prefix == "sqlsrv" ||
        prefix == "mssql" || prefix == "microsoft" || prefix == "oracle" ||
        prefix == "ora" || prefix == "db2" || prefix == "firebird" ||
        prefix == "access" || prefix == "sqliteodbc") {
        return "odbc";
    }
    return std::string();
}

bool parseDbDsn(const std::string& dsn, DbOptions& options,
                std::string& errorOut) {
    std::string text = trimCopy(dsn);
    if (text.empty()) {
        errorOut = "empty DSN";
        return false;
    }

    std::size_t colon = text.find(':');
    if (colon == std::string::npos) {
        // Bare path: treated as a SQLite file (the common local case).
        options.driver = "sqlite";
        options.path = text;
        return true;
    }

    std::string driver = lowerCopy(trimCopy(text.substr(0, colon)));
    std::string rest = text.substr(colon + 1);
    options.driver = driver;

    if (driver == "sqlite" || driver == "sqlite3") {
        options.path = rest.empty() ? ":memory:" : rest;
        return true;
    }

    if (driver == "odbc" || driver == "oledb") {
        // The rest is an ODBC connection string; keep it verbatim.
        options.dsn = rest;
        return true;
    }

    // mysql / postgres / sqlsrv / oracle ... : key=value pairs. Values may be
    // ODBC-braced to keep semicolons (e.g. pwd={p;a}).
    std::vector<std::string> pairs = splitDsnPairs(rest);
    for (std::size_t i = 0; i < pairs.size(); ++i) {
        const std::string& pair = pairs[i];
        std::size_t eq = pair.find('=');
        if (eq == std::string::npos) continue;
        std::string key = lowerCopy(trimCopy(pair.substr(0, eq)));
        std::string value = unbraceValue(trimCopy(pair.substr(eq + 1)));
        if (key == "host" || key == "server" || key == "addr") {
            options.host = value;
        } else if (key == "port") {
            options.port = std::atoi(value.c_str());
        } else if (key == "dbname" || key == "database" || key == "db") {
            options.database = value;
        } else if (key == "charset") {
            options.charset = value;
        } else if (key == "user" || key == "uid") {
            options.user = value;
        } else if (key == "password" || key == "pwd") {
            options.password = value;
        } else if (key == "timeout" || key == "connect_timeout") {
            options.connectTimeout = std::atoi(value.c_str());
        } else if (key == "odbc_driver" || key == "odbcdriver" ||
                   key == "driver") {
            options.odbcDriver = value;
            options.odbcDriverExplicit = true;
        } else {
            // A script-built DSN must not be able to inject ODBC attributes
            // such as Driver=... or FILEDSN=... . ODBC-specific settings are
            // admin-controlled and belong in config.xml's dsn="..." field.
            errorOut = "unknown DSN key '" + key +
                       "' (allowed: host, port, dbname, user, password, "
                       "charset, timeout, odbc_driver; put ODBC-specific "
                       "attributes in config.xml dsn=...)";
            return false;
        }
    }
    if (options.odbcDriver.empty()) {
        const char* fallback = defaultOdbcDriver(driver);
        if (fallback) options.odbcDriver = fallback;
    }
    return true;
}

bool isDbDriverAvailable(const std::string& driver) {
    std::string resolved = resolveDbDriver(driver);
    if (resolved == "sqlite") return true;
    if (resolved == "mysql") return nativeMysqlAvailable() || odbcAvailable();
    if (resolved == "odbc") return odbcAvailable();
    return false;
}

std::vector<std::string> availableDbDrivers() {
    std::vector<std::string> out;
    out.push_back("sqlite");
    if (nativeMysqlAvailable() || odbcAvailable()) {
        out.push_back("mysql");
        out.push_back("mariadb");
    }
    if (odbcAvailable()) {
        out.push_back("odbc");
        out.push_back("postgres");
        out.push_back("sqlsrv");
        out.push_back("oracle");
        out.push_back("oledb");
        // Keep this list in sync with usableDbDrivers(): those families can be
        // reported as installed/usable when a matching system ODBC driver
        // exists, so they must also be known driver names.
        out.push_back("db2");
        out.push_back("firebird");
        out.push_back("access");
    }
    return out;
}

std::vector<std::string> usableDbDrivers() {
    std::vector<std::string> out;
    out.push_back("sqlite");

    bool mysqlListed = false;
    if (nativeMysqlAvailable()) {
        out.push_back("mysql");
        out.push_back("mariadb");
        mysqlListed = true;
    }
    if (!odbcAvailable()) return out;

    // A raw `odbc:` connection string can name any installed driver, so the
    // manager itself is always usable. Aliases are listed only when a driver
    // of the matching family is actually installed on the machine.
    out.push_back("odbc");
    const std::vector<std::string> installed = installedOdbcDrivers();
    if (installed.empty()) return out;

    if (odbcFamilyInstalled(installed, "postgres")) out.push_back("postgres");
    if (odbcFamilyInstalled(installed, "sqlsrv")) {
        out.push_back("sqlsrv");
        out.push_back("oledb");
    }
    if (!mysqlListed && odbcFamilyInstalled(installed, "mysql")) {
        out.push_back("mysql");
        out.push_back("mariadb");
    }
    if (odbcFamilyInstalled(installed, "oracle")) out.push_back("oracle");
    if (odbcFamilyInstalled(installed, "db2")) out.push_back("db2");
    if (odbcFamilyInstalled(installed, "firebird")) out.push_back("firebird");
    if (odbcFamilyInstalled(installed, "access")) out.push_back("access");
    return out;
}

std::vector<std::string> installedOdbcDrivers() {
    std::vector<std::string> names;
#ifdef APEX3_NO_ODBC
    return names;
#else
    SQLHENV env = SQL_NULL_HANDLE;
    if (!SQL_SUCCEEDED(
            SQLAllocHandle(SQL_HANDLE_ENV, SQL_NULL_HANDLE, &env))) {
        return names;
    }
    SQLSetEnvAttr(env, SQL_ATTR_ODBC_VERSION,
                  reinterpret_cast<SQLPOINTER>(SQL_OV_ODBC3), 0);

    SQLCHAR name[512];
    SQLCHAR attributes[512];
    SQLSMALLINT nameLength = 0;
    SQLSMALLINT attributeLength = 0;
    SQLUSMALLINT direction = SQL_FETCH_FIRST;
    while (SQL_SUCCEEDED(SQLDriversA(env, direction, name, sizeof(name),
                                     &nameLength, attributes,
                                     sizeof(attributes), &attributeLength))) {
        const std::size_t count = static_cast<std::size_t>(
            std::min<SQLSMALLINT>(nameLength,
                                  static_cast<SQLSMALLINT>(sizeof(name) - 1)));
        names.push_back(std::string(reinterpret_cast<char*>(name), count));
        direction = SQL_FETCH_NEXT;
    }
    SQLFreeHandle(SQL_HANDLE_ENV, env);
    return names;
#endif
}

std::vector<std::string> odbcDriverCandidates(
    const std::string& prefix, const std::string& explicitName) {
    if (!explicitName.empty()) {
        return std::vector<std::string>(1, explicitName);
    }
    std::vector<std::string> out = builtinOdbcNames(prefix);
    const std::vector<std::string> installed = installedOdbcDrivers();
    const std::vector<std::string> keywords = familyKeywords(prefix);
    for (std::size_t k = 0; k < keywords.size(); ++k) {
        for (std::size_t i = 0; i < installed.size(); ++i) {
            if (lowerCopy(installed[i]).find(keywords[k]) !=
                    std::string::npos &&
                !containsName(out, installed[i])) {
                out.push_back(installed[i]);
            }
        }
    }
    return out;
}

std::string maskDbSecret(const std::string& text,
                         const std::string& password) {
    if (password.empty()) return text;
    std::string out = text;
    const std::string masked = "***";
    std::size_t pos = 0;
    while ((pos = out.find(password, pos)) != std::string::npos) {
        out.replace(pos, password.size(), masked);
        pos += masked.size();
    }
    return out;
}

std::unique_ptr<DbConn> createDbConn(const std::string& driver,
                                     std::string& errorOut) {
    std::string resolved = resolveDbDriver(driver);

    if (resolved == "sqlite") {
        return std::unique_ptr<DbConn>(new SqliteConn());
    }

    if (resolved == "mysql") {
#ifdef APEX3_WITH_MARIADB
        return std::unique_ptr<DbConn>(new MysqlConn());
#else
#ifdef APEX3_NO_ODBC
        errorOut = "driver '" + driver +
                   "' is not available: no native libmariadb in this build "
                   "and no ODBC driver manager on this machine (install "
                   "unixODBC or rebuild with APEX3_WITH_MARIADB)";
        return std::unique_ptr<DbConn>();
#else
        // No native client, but the machine's ODBC driver manager can still
        // reach MySQL/MariaDB through an installed driver.
        return std::unique_ptr<DbConn>(new OdbcConn());
#endif
#endif
    }

    if (resolved == "odbc") {
#ifdef APEX3_NO_ODBC
        errorOut = "driver '" + driver +
                   "' needs an ODBC driver manager, which is not available "
                   "in this build (POSIX: install unixODBC and rebuild)";
        return std::unique_ptr<DbConn>();
#else
        return std::unique_ptr<DbConn>(new OdbcConn());
#endif
    }

    errorOut = "unknown database driver '" + driver + "' (available:";
    std::vector<std::string> names = availableDbDrivers();
    for (std::size_t i = 0; i < names.size(); ++i) {
        errorOut += " " + names[i];
    }
    errorOut += ")";
    return std::unique_ptr<DbConn>();
}

// ---------------------------------------------------------------------------
// Nested transactions (savepoints) — generic over exec().
// ---------------------------------------------------------------------------

namespace {

bool validSavepointName(const std::string& name) {
    if (name.empty() || name.size() > 64) return false;
    for (std::size_t i = 0; i < name.size(); ++i) {
        const char c = name[i];
        const bool letter = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
        const bool digit = c >= '0' && c <= '9';
        if (!letter && !digit && c != '_') return false;
    }
    return true;
}

bool savepointSql(DbConn& conn, const char* verb, const std::string& name,
                  std::string* errorOut) {
    if (!validSavepointName(name)) {
        if (errorOut) {
            *errorOut = "invalid savepoint name '" + name +
                        "' (use letters, digits and '_', max 64 characters)";
        }
        return false;
    }
    return conn.exec(std::string(verb) + " " + name, errorOut);
}

} // namespace

bool DbConn::savepoint(const std::string& name, std::string* errorOut) {
    return savepointSql(*this, "SAVEPOINT", name, errorOut);
}

bool DbConn::releaseSavepoint(const std::string& name, std::string* errorOut) {
    return savepointSql(*this, "RELEASE", name, errorOut);
}

bool DbConn::rollbackTo(const std::string& name, std::string* errorOut) {
    return savepointSql(*this, "ROLLBACK TO", name, errorOut);
}

// ---------------------------------------------------------------------------
// Named-connection pool.
//
// A fresh Interpreter/Vm is built per HTTP request, so checking a physical
// connection out of the engine and closing it there would defeat reuse. The
// singleton below keeps idle connections alive across engines, keyed by the
// resolved connection settings. It never opens a connection itself (that stays
// in the engine, so driver errors and password masking have one owner).
// ---------------------------------------------------------------------------

namespace {

std::string appendField(std::string& out, const std::string& value) {
    out += value;
    out += '\x1f';
    return out;
}

} // namespace

std::string dbPoolKey(const std::string& name, const DbOptions& options) {
    std::string raw;
    appendField(raw, name);
    appendField(raw, options.driver);
    appendField(raw, options.path);
    appendField(raw, options.host);
    appendField(raw, std::to_string(options.port));
    appendField(raw, options.database);
    appendField(raw, options.user);
    appendField(raw, options.password); // hashed below, never stored in the clear
    appendField(raw, options.charset);
    appendField(raw, options.dsn);
    appendField(raw, options.odbcDriver);
    appendField(raw, options.odbcDriverExplicit ? "1" : "0");
    appendField(raw, std::to_string(options.connectTimeout));
    // SHA-256 keeps credentials out of the key and out of any diagnostic.
    return sha256Hex(raw);
}

DbPool& DbPool::instance() {
    static DbPool pool;
    return pool;
}

void DbPool::configure(const Settings& settings) {
    std::lock_guard<std::mutex> guard(mutex_);
    settings_ = settings;
}

DbPool::Settings DbPool::settings() const {
    std::lock_guard<std::mutex> guard(mutex_);
    return settings_;
}

bool DbPool::healthy(const std::shared_ptr<DbConn>& conn, bool ping) const {
    if (!conn || !conn->isOpen()) return false;
    if (!ping) return true;
    // A cheap, portable liveness probe. Drivers that reject `SELECT 1` (e.g.
    // Oracle, which needs FROM DUAL) simply lose the reuse optimisation: the
    // caller opens a fresh connection instead of receiving a broken one.
    DbResult probe;
    std::string error;
    return conn->queryPrepared("SELECT 1", {}, probe, error);
}

void DbPool::reap(std::vector<IdleConn>& idle) {
    if (settings_.idleTimeoutSeconds <= 0) return;
    const std::chrono::steady_clock::time_point now =
        std::chrono::steady_clock::now();
    for (std::size_t i = 0; i < idle.size();) {
        const long long ageMs =
            std::chrono::duration_cast<std::chrono::milliseconds>(
                now - idle[i].since).count();
        if (ageMs >= static_cast<long long>(settings_.idleTimeoutSeconds) * 1000) {
            if (idle[i].conn) idle[i].conn->close();
            ++reaped_;
            idle.erase(idle.begin() + static_cast<std::ptrdiff_t>(i));
        } else {
            ++i;
        }
    }
}

std::shared_ptr<DbConn> DbPool::acquire(const std::string& key) {
    if (key.empty()) return std::shared_ptr<DbConn>();
    std::vector<IdleConn> candidates;
    bool ping = false;
    {
        std::lock_guard<std::mutex> guard(mutex_);
        if (!settings_.enabled) return std::shared_ptr<DbConn>();
        ping = settings_.healthCheck;
        std::map<std::string, std::vector<IdleConn> >::iterator it =
            idle_.find(key);
        if (it == idle_.end() || it->second.empty()) {
            return std::shared_ptr<DbConn>();
        }
        candidates.swap(it->second);
        idle_.erase(it);
    }
    // Health checks touch the driver, so they run outside the lock. Whatever
    // survives is handed out; the rest are closed and dropped.
    for (std::size_t i = 0; i < candidates.size(); ++i) {
        if (healthy(candidates[i].conn, ping)) {
            std::lock_guard<std::mutex> guard(mutex_);
            ++reused_;
            return candidates[i].conn;
        }
        if (candidates[i].conn) candidates[i].conn->close();
        std::lock_guard<std::mutex> guard(mutex_);
        ++reaped_;
    }
    return std::shared_ptr<DbConn>();
}

void DbPool::release(const std::string& key,
                     const std::shared_ptr<DbConn>& conn) {
    if (key.empty() || !conn || !conn->isOpen()) return;
    std::lock_guard<std::mutex> guard(mutex_);
    if (!settings_.enabled) {
        conn->close();
        return;
    }
    std::vector<IdleConn>& idle = idle_[key];
    reap(idle);
    const int maxIdle = settings_.maxIdle < 0 ? 0 : settings_.maxIdle;
    if (static_cast<int>(idle.size()) >= maxIdle) {
        conn->close();
        ++reaped_;
        return;
    }
    IdleConn entry;
    entry.conn = conn;
    entry.since = std::chrono::steady_clock::now();
    idle.push_back(entry);
}

DbPool::Stats DbPool::stats() const {
    std::lock_guard<std::mutex> guard(mutex_);
    Stats out;
    out.idle = 0;
    for (std::map<std::string, std::vector<IdleConn> >::const_iterator it =
             idle_.begin(); it != idle_.end(); ++it) {
        out.idle += it->second.size();
    }
    out.opened = opened_;
    out.reused = reused_;
    out.reaped = reaped_;
    return out;
}

void DbPool::noteOpened() {
    std::lock_guard<std::mutex> guard(mutex_);
    ++opened_;
}

std::size_t DbPool::idleCount() const {
    return stats().idle;
}

void DbPool::clear() {
    std::lock_guard<std::mutex> guard(mutex_);
    for (std::map<std::string, std::vector<IdleConn> >::iterator it =
             idle_.begin(); it != idle_.end(); ++it) {
        for (std::size_t i = 0; i < it->second.size(); ++i) {
            if (it->second[i].conn) it->second[i].conn->close();
        }
        reaped_ += it->second.size();
    }
    idle_.clear();
}

} // namespace apex3
