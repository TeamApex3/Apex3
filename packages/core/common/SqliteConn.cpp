#include "common/SqliteConn.h"
#include <cstddef>
#include <sstream>
#include <vector>
#include "sqlite3.h"

namespace apex3 {

namespace {

// True when anything but whitespace/comments follows the first prepared
// statement — parameterized SQL must stay a single statement so a trailing
// INSERT can never be silently dropped.
bool hasTrailingSql(const char* tail) {
    if (!tail) return false;
    while (*tail) {
        char c = *tail;
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == ';') {
            ++tail;
            continue;
        }
        if (c == '-' && tail[1] == '-') { // line comment
            while (*tail && *tail != '\n') ++tail;
            continue;
        }
        if (c == '/' && tail[1] == '*') { // block comment
            tail += 2;
            while (*tail && !(tail[0] == '*' && tail[1] == '/')) ++tail;
            if (*tail) tail += 2;
            continue;
        }
        return true;
    }
    return false;
}

// Binds params positionally to ?/named placeholders; a count mismatch is an
// error so a missing value can never bind as NULL by accident.
bool bindParams(sqlite3_stmt* stmt, const std::vector<DbParam>& params,
                std::string& errorOut) {
    int count = sqlite3_bind_parameter_count(stmt);
    if (static_cast<int>(params.size()) != count) {
        errorOut = "expects " + std::to_string(count) + " parameter(s), got " +
                   std::to_string(params.size());
        return false;
    }
    for (int i = 0; i < count; ++i) {
        int idx = i + 1;
        const DbParam& p = params[static_cast<std::size_t>(i)];
        int rc = SQLITE_OK;
        switch (p.kind) {
        case DbParam::Null:
            rc = sqlite3_bind_null(stmt, idx);
            break;
        case DbParam::Int:
            rc = sqlite3_bind_int64(stmt, idx, p.i);
            break;
        case DbParam::Float:
            rc = sqlite3_bind_double(stmt, idx, p.d);
            break;
        case DbParam::Text:
            rc = sqlite3_bind_text(stmt, idx, p.t.c_str(),
                                   static_cast<int>(p.t.size()),
                                   SQLITE_TRANSIENT);
            break;
        }
        if (rc != SQLITE_OK) {
            errorOut = "failed to bind parameter " + std::to_string(idx);
            return false;
        }
    }
    return true;
}

} // namespace

SqliteConn::SqliteConn() : db_(nullptr) {}

SqliteConn::SqliteConn(const std::string& path) : db_(nullptr) {
    open(path);
}

SqliteConn::~SqliteConn() {
    close();
}

bool SqliteConn::open(const DbOptions& options, std::string* errorOut) {
    return open(options.path.empty() ? std::string(":memory:") : options.path,
                errorOut);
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

bool SqliteConn::exec(const std::string& sql, std::string* errorOut) {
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

std::vector<std::string> SqliteConn::queryHeader(const std::string& sql, std::string& errorOut) {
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

std::vector<SqliteConn::Row> SqliteConn::queryRows(const std::string& sql, std::string& errorOut) {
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

bool SqliteConn::prepareBound(const std::string& sql,
                              const std::vector<DbParam>& params,
                              sqlite3_stmt** stmtOut,
                              std::string& errorOut) {
    *stmtOut = nullptr;
    if (!db_) {
        errorOut = "connection closed";
        return false;
    }
    sqlite3_stmt* stmt = nullptr;
    const char* tail = nullptr;
    if (sqlite3_prepare_v2(db_, sql.c_str(), -1, &stmt, &tail) != SQLITE_OK) {
        errorOut = sqlite3_errmsg(db_);
        if (stmt) sqlite3_finalize(stmt);
        return false;
    }
    if (hasTrailingSql(tail)) {
        errorOut = "SQL must be a single statement";
        if (stmt) sqlite3_finalize(stmt);
        return false;
    }
    if (!stmt) { // empty / comment-only SQL: nothing to prepare or bind
        if (!params.empty()) {
            errorOut = "expects 0 parameter(s), got " +
                       std::to_string(params.size());
            return false;
        }
        return true;
    }
    if (!bindParams(stmt, params, errorOut)) {
        sqlite3_finalize(stmt);
        return false;
    }
    *stmtOut = stmt;
    return true;
}

bool SqliteConn::execPrepared(const std::string& sql,
                              const std::vector<DbParam>& params,
                              std::string* errorOut) {
    if (!db_) {
        if (errorOut) *errorOut = "connection closed";
        return false;
    }
    sqlite3_stmt* stmt = nullptr;
    std::string error;
    if (!prepareBound(sql, params, &stmt, error)) {
        if (errorOut) *errorOut = error;
        return false;
    }
    if (!stmt) return true; // empty SQL: successful no-op
    int rc;
    do {
        rc = sqlite3_step(stmt); // consume rows (e.g. RETURNING clauses)
    } while (rc == SQLITE_ROW);
    bool ok = (rc == SQLITE_DONE);
    if (!ok && errorOut) *errorOut = sqlite3_errmsg(db_);
    sqlite3_finalize(stmt);
    return ok;
}

bool SqliteConn::queryPrepared(const std::string& sql,
                               const std::vector<DbParam>& params,
                               DbResult& out, std::string& errorOut,
                               bool typed) {
    out.header.clear();
    out.rows.clear();
    errorOut.clear();
    if (!db_) {
        errorOut = "connection closed";
        return false;
    }
    sqlite3_stmt* stmt = nullptr;
    if (!prepareBound(sql, params, &stmt, errorOut)) return false;
    if (!stmt) return true; // empty SQL: empty header and rows
    int cols = sqlite3_column_count(stmt);
    for (int i = 0; i < cols; ++i) {
        const char* name = sqlite3_column_name(stmt, i);
        out.header.push_back(name ? name : "");
    }
    int rc;
    while ((rc = sqlite3_step(stmt)) == SQLITE_ROW) {
        DbRow r;
        r.values.resize(static_cast<std::size_t>(cols));
        if (typed) r.typed.resize(static_cast<std::size_t>(cols));
        for (int i = 0; i < cols; ++i) {
            const std::size_t c = static_cast<std::size_t>(i);
            if (!typed) {
                const char* text =
                    reinterpret_cast<const char*>(sqlite3_column_text(stmt, i));
                r.values[c] = text ? text : "null";
                continue;
            }
            DbValue value;
            switch (sqlite3_column_type(stmt, i)) {
            case SQLITE_NULL:
                value = DbValue::makeNull();
                break;
            case SQLITE_INTEGER:
                value = DbValue::makeInt(sqlite3_column_int64(stmt, i));
                break;
            case SQLITE_FLOAT:
                value = DbValue::makeFloat(sqlite3_column_double(stmt, i));
                break;
            case SQLITE_BLOB: {
                const void* blob = sqlite3_column_blob(stmt, i);
                const int bytes = sqlite3_column_bytes(stmt, i);
                value = DbValue::makeBlob(
                    blob ? std::string(static_cast<const char*>(blob),
                                       static_cast<std::size_t>(bytes))
                         : std::string());
                break;
            }
            default: {
                const char* text =
                    reinterpret_cast<const char*>(sqlite3_column_text(stmt, i));
                value = DbValue::makeText(text ? text : "");
                break;
            }
            }
            r.typed[c] = value;
            r.values[c] = value.legacyText();
        }
        out.rows.push_back(std::move(r));
    }
    bool ok = (rc == SQLITE_DONE);
    if (!ok) errorOut = sqlite3_errmsg(db_); // step errors are not silent
    sqlite3_finalize(stmt);
    return ok;
}

long long SqliteConn::lastInsertId() const {
    return db_ ? static_cast<long long>(sqlite3_last_insert_rowid(db_)) : 0;
}

long long SqliteConn::changes() const {
    return db_ ? static_cast<long long>(sqlite3_changes(db_)) : 0;
}

std::string SqliteConn::getVersion() const {
    return sqlite3_libversion();
}

std::string SqliteConn::version() const {
    return sqlite3_libversion();
}

} // namespace apex3
