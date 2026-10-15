#ifndef APEX3_COMMON_SQLITECONN_H
#define APEX3_COMMON_SQLITECONN_H

#include <string>
#include <vector>
#include <memory>
#include <functional>

struct sqlite3;

namespace apex3 {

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
    std::string getVersion() const;

private:
    sqlite3* db_ = nullptr;
};

} // namespace apex3

#endif // APEX3_COMMON_SQLITECONN_H