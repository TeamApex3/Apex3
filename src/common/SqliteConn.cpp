#include "common/SqliteConn.h"
#include <cstddef>
#include <sstream>
#include <vector>
#include "sqlite3.h"

namespace apex3 {

SqliteConn::SqliteConn() : db_(nullptr) {}

SqliteConn::SqliteConn(const std::string& path) : db_(nullptr) {
    open(path);
}

SqliteConn::~SqliteConn() {
    close();
}

bool SqliteConn::open(const std::string& path, std::string* errorOut) {
    close();
    int rc = sqlite3_open(path.c_str(), &db_);
    if (rc != SQLITE_OK) {
        if (errorOut) *errorOut = db_ ? sqlite3_errmsg(db_) : "out of memory";
        if (db_) {
            sqlite3_close(db_);
            db_ = nullptr;
        }
        return false;
    }
    return true;
}

bool SqliteConn::close() {
    if (db_) {
        sqlite3_close(db_);
        db_ = nullptr;
    }
    return true;
}

bool SqliteConn::isOpen() const {
    return db_ != nullptr;
}

bool SqliteConn::exec(const std::string& sql, std::string* errorOut) const {
    if (!db_) {
        if (errorOut) *errorOut = "connection closed";
        return false;
    }
    char* err = nullptr;
    int rc = sqlite3_exec(db_, sql.c_str(), nullptr, nullptr, &err);
    if (rc != SQLITE_OK && errorOut) {
        *errorOut = err ? err : "unknown error";
    }
    if (err) {
        sqlite3_free(err);
    }
    return rc == SQLITE_OK;
}

std::vector<std::string> SqliteConn::queryHeader(const std::string& sql, std::string& errorOut) const {
    std::vector<std::string> header;
    errorOut.clear();
    if (!db_) {
        errorOut = "connection closed";
        return header;
    }
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, sql.c_str(), -1, &stmt, nullptr) != SQLITE_OK) {
        errorOut = sqlite3_errmsg(db_);
        return header;
    }
    int cols = sqlite3_column_count(stmt);
    for (int i = 0; i < cols; ++i) {
        const char* name = sqlite3_column_name(stmt, i);
        header.push_back(name ? name : "");
    }
    sqlite3_finalize(stmt);
    return header;
}

std::vector<SqliteConn::Row> SqliteConn::queryRows(const std::string& sql, std::string& errorOut) const {
    std::vector<Row> rows;
    errorOut.clear();
    if (!db_) {
        errorOut = "connection closed";
        return rows;
    }
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, sql.c_str(), -1, &stmt, nullptr) != SQLITE_OK) {
        errorOut = sqlite3_errmsg(db_);
        return rows;
    }
    int cols = sqlite3_column_count(stmt);
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        Row r;
        r.values.resize(cols);
        for (int i = 0; i < cols; ++i) {
            const char* text = reinterpret_cast<const char*>(sqlite3_column_text(stmt, i));
            if (text) r.values[i] = text;
            else r.values[i] = "null";
        }
        rows.push_back(std::move(r));
    }
    sqlite3_finalize(stmt);
    return rows;
}

std::string SqliteConn::getVersion() const {
    return sqlite3_libversion();
}

} // namespace apex3