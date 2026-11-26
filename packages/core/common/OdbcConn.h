#ifndef APEX3_COMMON_ODBCCONN_H
#define APEX3_COMMON_ODBCCONN_H

#ifndef APEX3_NO_ODBC

#include <string>
#include <vector>

#include "common/Db.h"

namespace apex3 {

// ODBC driver: reaches any SQL server that has an ODBC driver installed
// (MariaDB, PostgreSQL, Microsoft SQL Server, Oracle, Access, ...). Uses the
// Windows ODBC driver manager (odbc32), which ships with the OS, so the build
// has no extra dependency — only the target database's driver is needed on
// the machine.
//
// Connection string either comes raw (`odbc:Driver={...};Server=...`) or is
// built from the DSN fields (host/port/database/user/password/charset).
class OdbcConn : public DbConn {
public:
    OdbcConn();
    ~OdbcConn();

    const char* driver() const override { return "odbc"; }
    bool open(const DbOptions& options, std::string* errorOut = NULL) override;
    bool close() override;
    bool isOpen() const override;

    bool exec(const std::string& sql, std::string* errorOut = NULL) override;
    bool execPrepared(const std::string& sql,
                      const std::vector<DbParam>& params,
                      std::string* errorOut = NULL) override;
    bool queryPrepared(const std::string& sql,
                       const std::vector<DbParam>& params, DbResult& out,
                       std::string& errorOut, bool typed = false) override;

    // ODBC has no portable "last insert id": drivers may implement it via
    // SELECT @@IDENTITY, but the value is driver specific, so 0 is returned
    // and scripts should rely on changes(). (SQLite/MySQL return real ids.)
    long long lastInsertId() const override { return 0; }
    long long changes() const override { return changes_; }
    std::string version() const override;

private:
    bool prepareAndBind(const std::string& sql, const std::vector<DbParam>& params,
                        void** statementOut, std::string& errorOut,
                        bool requireParams);
    bool describeError(const char* context, std::string& errorOut);

    void* env_ = nullptr;  // SQLHENV
    void* dbc_ = nullptr;  // SQLHDBC
    bool open_ = false;
    long long changes_ = 0;
    // Text buffers backing SQLBindParameter calls (must outlive SQLExecute).
    // Windows binds UTF-16 (SQL_C_WCHAR); POSIX uses UTF-8 (SQL_C_CHAR).
#ifdef _WIN32
    using BindString = std::wstring;
#else
    using BindString = std::string;
#endif
    std::vector<BindString> bindStorage_;
};

} // namespace apex3

#endif // APEX3_NO_ODBC

#endif // APEX3_COMMON_ODBCCONN_H
