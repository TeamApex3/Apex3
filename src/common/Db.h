#ifndef APEX3_COMMON_DB_H
#define APEX3_COMMON_DB_H

#include <memory>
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

struct DbRow {
    std::vector<std::string> values;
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
    std::string driver;    // "sqlite" | "mysql" | "odbc"
    std::string path;      // sqlite database file
    std::string host = "127.0.0.1";
    int port = 0;
    std::string database;
    std::string user;
    std::string password;
    std::string charset = "utf8mb4";
    std::string dsn;       // raw ODBC connection string / extra options
    int connectTimeout = 5; // seconds
};

// PDO-style driver interface: one implementation per SQL server family.
// Every driver supports `?` placeholders with real prepared statements so
// user input can never be interpolated into SQL.
class DbConn {
public:
    virtual ~DbConn();

    // "sqlite", "mysql", "odbc", ...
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
    virtual bool queryPrepared(const std::string& sql,
                               const std::vector<DbParam>& params,
                               DbResult& out, std::string& errorOut) = 0;

    virtual long long lastInsertId() const = 0;
    virtual long long changes() const = 0;
    virtual std::string version() const = 0;
};

// Creates a connection object for `driver` ("sqlite" | "mysql" | "odbc").
// Returns NULL and explains the problem in `errorOut` for an unknown driver
// (or one that was not compiled in).
std::unique_ptr<DbConn> createDbConn(const std::string& driver,
                                     std::string& errorOut);

// True when a driver is available in this build (used by `apex3 audit`).
bool isDbDriverAvailable(const std::string& driver);

// Lists the available driver names.
std::vector<std::string> availableDbDrivers();

// Parses a PDO-style DSN into `options`:
//   sqlite:./data/app.db
//   mysql:host=localhost;port=3306;dbname=app;charset=utf8mb4
//   odbc:Driver={MariaDB ODBC 3.1 Driver};Server=localhost;Database=app;
// Unknown keys are kept in `dsn` so ODBC-only options survive the trip.
bool parseDbDsn(const std::string& dsn, DbOptions& options,
                std::string& errorOut);

} // namespace apex3

#endif // APEX3_COMMON_DB_H
