#ifndef APEX3_COMMON_DB_H
#define APEX3_COMMON_DB_H

#include <chrono>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace apex3 {

// One value bound to a prepared-statement placeholder (a tagged struct:
// C++14 has no std::variant and the project avoids extra dependencies).
// Booleans bind as 1/0, nil as NULL — identical in every driver.
struct DbParam {
    enum Kind { Null, Int, Float, Text };
    Kind kind;
    long long i;
    double d;
    std::string t;

    DbParam() : kind(Null), i(0), d(0.0) {}

    static DbParam makeNull() { return DbParam(); }
    static DbParam makeInt(long long v) {
        DbParam p;
        p.kind = Int;
        p.i = v;
        return p;
    }
    static DbParam makeFloat(double v) {
        DbParam p;
        p.kind = Float;
        p.d = v;
        return p;
    }
    static DbParam makeText(const std::string& v) {
        DbParam p;
        p.kind = Text;
        p.t = v;
        return p;
    }
};

// A typed column value. Drivers fill this only when the caller opts in; the
// classic all-strings shape stays the default so no script changes silently.
struct DbValue {
    enum Kind { Null, Int, Float, Text, Blob };
    Kind kind = Null;
    long long i = 0;
    double d = 0.0;
    std::string text; // UTF-8 text or raw blob bytes

    static DbValue makeNull() { return DbValue(); }
    static DbValue makeInt(long long v) {
        DbValue x; x.kind = Int; x.i = v; return x;
    }
    static DbValue makeFloat(double v) {
        DbValue x; x.kind = Float; x.d = v; return x;
    }
    static DbValue makeText(const std::string& v) {
        DbValue x; x.kind = Text; x.text = v; return x;
    }
    static DbValue makeBlob(const std::string& v) {
        DbValue x; x.kind = Blob; x.text = v; return x;
    }

    // Classic spelling used by the legacy all-strings result shape.
    std::string legacyText() const;
};

struct DbRow {
    std::vector<std::string> values; // legacy: always text, NULL => "null"
    std::vector<DbValue> typed;      // filled only when typed results requested
};

// Result of a query: the first row is the column header, the rest are data
// rows (the same shape the `sqlite` namespace has always returned).
struct DbResult {
    std::vector<std::string> header;
    std::vector<DbRow> rows;
};

// Everything a driver needs to open a connection. Built from either a DSN
// (`db.open("mysql:host=...;dbname=...")`) or a <connection> element.
struct DbOptions {
    std::string driver;    // DSN prefix or config driver: "sqlite" | "mysql" | "odbc" | "postgres" | ...
    std::string path;      // sqlite database file
    std::string host = "127.0.0.1";
    int port = 0;
    std::string database;
    std::string user;
    std::string password;
    std::string charset = "utf8mb4";
    std::string dsn;       // raw ODBC connection string / extra options
    // Preferred ODBC driver name injected as `Driver={...}` when a PDO-style
    // prefix (postgres:, sqlsrv:, oracle: ...) is used without an explicit one.
    // Override with `odbc_driver=...` in the DSN or `odbc-driver` in config.xml.
    std::string odbcDriver;
    // True when odbcDriver came from the user (not a built-in guess). Only an
    // explicit name is authoritative — guesses are tried as candidates.
    bool odbcDriverExplicit = false;
    int connectTimeout = 5; // seconds
};

// PDO-style driver interface: one implementation per SQL server family.
// Every driver supports `?` placeholders with real prepared statements so
// user input can never be interpolated into SQL.
class DbConn {
public:
    virtual ~DbConn();

    // Concrete implementation name: "sqlite", "mysql", "odbc".
    virtual const char* driver() const = 0;

    virtual bool open(const DbOptions& options, std::string* errorOut) = 0;
    virtual bool close() = 0;
    virtual bool isOpen() const = 0;

    // Runs one or more ';'-separated statements (drivers that cannot execute
    // several statements in one call reject the request instead of silently
    // running only the first one).
    virtual bool exec(const std::string& sql, std::string* errorOut) = 0;

    // Parameterized form: `sql` must be a SINGLE statement using `?`
    // placeholders; trailing statements are rejected.
    virtual bool execPrepared(const std::string& sql,
                              const std::vector<DbParam>& params,
                              std::string* errorOut) = 0;
    // `typed` fills DbRow::typed with native SQL types. Default false keeps
    // the historic all-strings result (including NULL => "null").
    virtual bool queryPrepared(const std::string& sql,
                               const std::vector<DbParam>& params,
                               DbResult& out, std::string& errorOut,
                               bool typed = false) = 0;

    virtual long long lastInsertId() const = 0;
    virtual long long changes() const = 0;
    virtual std::string version() const = 0;

    // Nested transactions. Implemented generically on top of exec() using the
    // standard SAVEPOINT syntax, so every driver that supports it gets this for
    // free. Savepoint names are restricted to [A-Za-z0-9_] to prevent SQL
    // injection. Drivers without SAVEPOINT support report the driver error.
    virtual bool savepoint(const std::string& name,
                           std::string* errorOut = NULL);
    virtual bool releaseSavepoint(const std::string& name,
                                  std::string* errorOut = NULL);
    virtual bool rollbackTo(const std::string& name,
                            std::string* errorOut = NULL);
};

// Resolves a DSN prefix / config driver name to the implementation that can
// serve it using drivers already present on the machine:
//   sqlite/sqlite3  -> "sqlite" (embedded)
//   mysql/mariadb   -> "mysql"  (native libmariadb when compiled, else ODBC)
//   odbc/oledb/postgres/pgsql/sqlsrv/mssql/oracle/db2/... -> "odbc"
// Returns an empty string for unknown prefixes.
std::string resolveDbDriver(const std::string& name);

// Creates a connection object for `driver`. Returns NULL and explains the
// problem in `errorOut` when no suitable system driver is available.
std::unique_ptr<DbConn> createDbConn(const std::string& driver,
                                     std::string& errorOut);

// True when a driver (or an alias resolving to it) is available in this build.
bool isDbDriverAvailable(const std::string& driver);

// Lists the known driver names and PDO-style aliases (manager-level: an alias
// is listed whenever an ODBC driver manager exists, even if the target server
// driver is not installed yet).
std::vector<std::string> availableDbDrivers();

// Lists the drivers that can actually connect on THIS machine. SQLite is
// always present; remote aliases appear only when the matching ODBC driver
// family is installed (queried from the driver manager). Used by db.drivers().
std::vector<std::string> usableDbDrivers();

// Names of the ODBC drivers installed on this machine (empty when the driver
// manager is unavailable). Used by diagnostics and candidate discovery.
std::vector<std::string> installedOdbcDrivers();

// Driver names to try for a PDO-style prefix, in priority order: an explicit
// override wins; otherwise built-in names are followed by any matching
// installed driver names, so version/variant differences need no configuration.
std::vector<std::string> odbcDriverCandidates(
    const std::string& prefix, const std::string& explicitName);

// Replaces occurrences of a secret with "***" in a diagnostic string. Callers
// use this before showing a driver error to a script or to the console.
std::string maskDbSecret(const std::string& text, const std::string& password);

// Parses a PDO-style DSN into `options`:
//   sqlite:./data/app.db
//   mysql:host=localhost;port=3306;dbname=app;charset=utf8mb4
//   postgres:host=localhost;dbname=app;odbc_driver=PostgreSQL Unicode
//   odbc:Driver={MariaDB ODBC 3.1 Driver};Server=localhost;Database=app;
// Unknown keys are rejected so a dynamic DSN cannot inject ODBC attributes;
// admin-controlled ODBC strings belong in config.xml's dsn="..." field.
bool parseDbDsn(const std::string& dsn, DbOptions& options,
                std::string& errorOut);

// Process-wide pool for NAMED connections only. The server builds a fresh
// engine per request, so the physical connection has to outlive the engine that
// checked it out. Direct DSN opens (`db.open("sqlite:...")`) are deliberately
// NOT pooled — they stay fresh and deterministic. All state is mutex-protected
// because the HTTP worker pool may run several requests concurrently.
class DbPool {
public:
    struct Settings {
        bool enabled = true;
        int maxIdle = 4;              // idle physical connections kept per key
        int idleTimeoutSeconds = 60;  // reap connections idle longer than this
        bool healthCheck = true;      // ping a pooled connection before reuse
    };

    static DbPool& instance();

    void configure(const Settings& settings);
    Settings settings() const;

    // Takes a healthy idle connection for `key`, or returns an empty pointer
    // when the pool has none (caller opens a fresh one). Never opens itself.
    std::shared_ptr<DbConn> acquire(const std::string& key);

    // Returns a connection to the idle pool. Connections beyond maxIdle, or
    // beyond the idle timeout, are closed instead of retained.
    void release(const std::string& key, const std::shared_ptr<DbConn>& conn);

    // Diagnostics / tests. The counters are process-wide since startup.
    struct Stats {
        std::size_t idle;     // idle right now
        std::size_t opened;   // fresh physical connections opened
        std::size_t reused;   // successful pool checkouts
        std::size_t reaped;   // dropped by timeout, health check or max-idle
    };
    Stats stats() const;
    void noteOpened();
    std::size_t idleCount() const; // total across all keys
    void clear();                  // close and forget every idle connection

private:
    struct IdleConn {
        std::shared_ptr<DbConn> conn;
        std::chrono::steady_clock::time_point since;
    };

    DbPool() {}

    bool healthy(const std::shared_ptr<DbConn>& conn, bool ping) const;
    void reap(std::vector<IdleConn>& idle);

    mutable std::mutex mutex_;
    Settings settings_;
    std::map<std::string, std::vector<IdleConn> > idle_;
    std::size_t opened_ = 0;
    std::size_t reused_ = 0;
    std::size_t reaped_ = 0;
};

// Stable, secret-free key for a named connection. A config edit that changes
// the target yields a different key, so stale connections are never reused.
std::string dbPoolKey(const std::string& name, const DbOptions& options);

} // namespace apex3

#endif // APEX3_COMMON_DB_H
