#ifndef APEX3_COMMON_MYSQLCONN_H
#define APEX3_COMMON_MYSQLCONN_H

#ifdef APEX3_WITH_MARIADB

#include <string>
#include <vector>

#include "common/Db.h"

namespace apex3 {

// MariaDB / MySQL driver built on libmariadb (the C client library). Only
// compiled when APEX3_WITH_MARIADB is set; `db.open("mysql:...")` reports a
// clear error otherwise, and the `odbc` driver remains available for the
// same servers.
class MysqlConn : public DbConn {
public:
    MysqlConn();
    ~MysqlConn();

    const char* driver() const override { return "mysql"; }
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

    long long lastInsertId() const override;
    long long changes() const override;
    std::string version() const override;

private:
    // mysql_stmt handle holder (void* keeps mysql.h out of this header).
    bool runPrepared(const std::string& sql, const std::vector<DbParam>& params,
                     DbResult* out, std::string& errorOut);

    void* db_ = nullptr; // MYSQL*
    bool open_ = false;
    long long lastId_ = 0;
    long long changes_ = 0;
};

} // namespace apex3

#endif // APEX3_WITH_MARIADB

#endif // APEX3_COMMON_MYSQLCONN_H
