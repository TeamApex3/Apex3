#ifndef APEX3_COMMON_SQLITECONN_H
#define APEX3_COMMON_SQLITECONN_H

#include <string>
#include <vector>
#include <memory>
#include <functional>

#include "common/Db.h"

struct sqlite3;
struct sqlite3_stmt;

namespace apex3 {

// Backwards-compatible names (the `sqlite` namespace used these before the
// driver abstraction existed).
typedef DbParam SqliteParam;

// SQLite driver: the embedded database that is always available. Implements
// the PDO-style DbConn interface so scripts can reach it through `db.open()`
// as well as through the classic `sqlite` namespace.
struct SqliteConn : public DbConn {
    SqliteConn();
    explicit SqliteConn(const std::string& path);
    ~SqliteConn();

    // --- DbConn interface ---------------------------------------------------
    const char* driver() const override { return "sqlite"; }
    bool open(const DbOptions& options, std::string* errorOut = NULL) override;
    bool exec(const std::string& sql, std::string* errorOut = NULL) override;
    bool execPrepared(const std::string& sql,
                      const std::vector<DbParam>& params,
                      std::string* errorOut = NULL) override;
    bool queryPrepared(const std::string& sql,
                       const std::vector<DbParam>& params, DbResult& out,
                       std::string& errorOut, bool typed = false) override;
    bool close() override;

    // --- classic SQLite API -------------------------------------------------
    // On failure fills errorOut (when provided) with the SQLite error message.
    bool open(const std::string& path, std::string* errorOut = NULL);
    bool isOpen() const override;
    sqlite3* handle() const { return db_; }

    // Runs one or more ';'-separated statements. On failure fills errorOut
    // (when provided) with the SQLite error message.
    struct Row : DbRow {};
    typedef DbResult QueryResult;

    std::vector<std::string> queryHeader(const std::string& sql, std::string& errorOut);
    std::vector<Row> queryRows(const std::string& sql, std::string& errorOut);

    // Prepared-statement (parameterized) form: `sql` must be a SINGLE
    // statement using `?` placeholders; trailing statements are rejected
    // instead of being silently ignored. The placeholder count must match
    // `params.size()` exactly. execPrepared() consumes all result rows
    // (supports RETURNING clauses); queryPrepared() fills header+rows in one
    // prepare pass. On failure both fill errorOut with the SQLite message.
    // Rowid of the most recent successful INSERT / rows changed by the most
    // recent UPDATE or DELETE on this connection (0 when no database is open).
    long long lastInsertId() const override;
    long long changes() const override;

    std::string getVersion() const;
    std::string version() const override;

private:
    // Prepares sql, rejects trailing statements (only whitespace/comments may
    // follow) and binds params. On success *stmtOut holds the statement —
    // NULL when sql contains no statement (empty/comment-only input), which
    // callers treat as a successful no-op.
    bool prepareBound(const std::string& sql, const std::vector<DbParam>& params,
                      sqlite3_stmt** stmtOut, std::string& errorOut);

    sqlite3* db_ = nullptr;
};

} // namespace apex3

#endif // APEX3_COMMON_SQLITECONN_H
