#ifndef APEX3_COMMON_SQLITECONN_H
#define APEX3_COMMON_SQLITECONN_H

#include <string>
#include <vector>
#include <memory>
#include <functional>

struct sqlite3;
struct sqlite3_stmt;

namespace apex3 {

// One value bound to a prepared-statement placeholder (a tagged struct:
// C++14 has no std::variant and the project avoids extra dependencies).
struct SqliteParam {
    enum Kind { Null, Int, Float, Text };
    Kind kind;
    long long i;
    double d;
    std::string t;

    SqliteParam() : kind(Null), i(0), d(0.0) {}

    static SqliteParam makeNull() { return SqliteParam(); }
    static SqliteParam makeInt(long long v) {
        SqliteParam p;
        p.kind = Int;
        p.i = v;
        return p;
    }
    static SqliteParam makeFloat(double v) {
        SqliteParam p;
        p.kind = Float;
        p.d = v;
        return p;
    }
    static SqliteParam makeText(const std::string& v) {
        SqliteParam p;
        p.kind = Text;
        p.t = v;
        return p;
    }
};

struct SqliteConn {
    SqliteConn();
    explicit SqliteConn(const std::string& path);
    ~SqliteConn();

    // On failure fills errorOut (when provided) with the SQLite error message.
    bool open(const std::string& path, std::string* errorOut = NULL);
    bool close();
    bool isOpen() const;
    sqlite3* handle() const { return db_; }

    // Runs one or more ';'-separated statements. On failure fills errorOut
    // (when provided) with the SQLite error message.
    bool exec(const std::string& sql, std::string* errorOut = NULL) const;

    struct Row {
        std::vector<std::string> values;
    };

    std::vector<std::string> queryHeader(const std::string& sql, std::string& errorOut) const;
    std::vector<Row> queryRows(const std::string& sql, std::string& errorOut) const;

    // Prepared-statement (parameterized) form: `sql` must be a SINGLE
    // statement using `?` placeholders; trailing statements are rejected
    // instead of being silently ignored. The placeholder count must match
    // `params.size()` exactly. execPrepared() consumes all result rows
    // (supports RETURNING clauses); queryPrepared() fills header+rows in one
    // prepare pass. On failure both fill errorOut with the SQLite message.
    struct QueryResult {
        std::vector<std::string> header;
        std::vector<Row> rows;
    };
    bool execPrepared(const std::string& sql, const std::vector<SqliteParam>& params,
                      std::string* errorOut = NULL) const;
    bool queryPrepared(const std::string& sql, const std::vector<SqliteParam>& params,
                       QueryResult& out, std::string& errorOut) const;

    // Rowid of the most recent successful INSERT / rows changed by the most
    // recent UPDATE or DELETE on this connection (0 when no database is open).
    long long lastInsertId() const;
    long long changes() const;

    std::string getVersion() const;

private:
    // Prepares sql, rejects trailing statements (only whitespace/comments may
    // follow) and binds params. On success *stmtOut holds the statement —
    // NULL when sql contains no statement (empty/comment-only input), which
    // callers treat as a successful no-op.
    bool prepareBound(const std::string& sql, const std::vector<SqliteParam>& params,
                      sqlite3_stmt** stmtOut, std::string& errorOut) const;

    sqlite3* db_ = nullptr;
};

} // namespace apex3

#endif // APEX3_COMMON_SQLITECONN_H