#include "common/MysqlConn.h"

#ifdef APEX3_WITH_MARIADB

#include <mysql.h>

#include <cstring>
#include <sstream>

namespace apex3 {

namespace {

const unsigned long kChunk = 8192; // per-column text buffer for result rows

} // namespace

MysqlConn::MysqlConn() {}

MysqlConn::~MysqlConn() { close(); }

bool MysqlConn::open(const DbOptions& options, std::string* errorOut) {
    close();

    MYSQL* handle = mysql_init(NULL);
    if (!handle) {
        if (errorOut) *errorOut = "mysql: cannot allocate a connection handle";
        return false;
    }

    unsigned int timeout = static_cast<unsigned int>(
        options.connectTimeout > 0 ? options.connectTimeout : 5);
    mysql_options(handle, MYSQL_OPT_CONNECT_TIMEOUT, &timeout);
    if (!options.charset.empty()) {
        mysql_options(handle, MYSQL_SET_CHARSET_NAME, options.charset.c_str());
    }

    unsigned int port = static_cast<unsigned int>(
        options.port > 0 ? options.port : 3306);
    // CLIENT_MULTI_STATEMENTS keeps `db.exec()` compatible with the sqlite
    // driver (separated batches); results are drained after each query.
    if (!mysql_real_connect(handle, options.host.c_str(), options.user.c_str(),
                            options.password.c_str(),
                            options.database.empty() ? NULL
                                                     : options.database.c_str(),
                            port, NULL, CLIENT_MULTI_STATEMENTS)) {
        if (errorOut) {
            *errorOut = std::string("mysql: ") + mysql_error(handle);
        }
        mysql_close(handle);
        return false;
    }

    db_ = handle;
    open_ = true;
    lastId_ = 0;
    changes_ = 0;
    return true;
}

bool MysqlConn::close() {
    if (db_) {
        mysql_close(static_cast<MYSQL*>(db_));
        db_ = NULL;
    }
    open_ = false;
    lastId_ = 0;
    changes_ = 0;
    return true;
}

bool MysqlConn::isOpen() const { return open_; }

bool MysqlConn::exec(const std::string& sql, std::string* errorOut) {
    if (!open_ || !db_) {
        if (errorOut) *errorOut = "connection closed";
        return false;
    }
    MYSQL* handle = static_cast<MYSQL*>(db_);
    if (mysql_real_query(handle, sql.c_str(),
                         static_cast<unsigned long>(sql.size())) != 0) {
        if (errorOut) *errorOut = mysql_error(handle);
        return false;
    }
    // Drain every result set (multi-statement batches produce several).
    for (;;) {
        MYSQL_RES* result = mysql_store_result(handle);
        if (result) {
            mysql_free_result(result);
        } else if (mysql_field_count(handle) != 0) {
            if (errorOut) *errorOut = mysql_error(handle);
            return false;
        }
        changes_ = static_cast<long long>(mysql_affected_rows(handle));
        int more = mysql_next_result(handle);
        if (more > 0) {
            if (errorOut) *errorOut = mysql_error(handle);
            return false;
        }
        if (more != 0) break; // -1: no more statements
    }
    lastId_ = static_cast<long long>(mysql_insert_id(handle));
    return true;
}

bool MysqlConn::runPrepared(const std::string& sql,
                            const std::vector<DbParam>& params, DbResult* out,
                            std::string& errorOut) {
    MYSQL* handle = static_cast<MYSQL*>(db_);
    MYSQL_STMT* stmt = mysql_stmt_init(handle);
    if (!stmt) {
        errorOut = std::string("mysql: ") + mysql_error(handle);
        return false;
    }
    if (mysql_stmt_prepare(stmt, sql.c_str(),
                           static_cast<unsigned long>(sql.size())) != 0) {
        errorOut = mysql_stmt_error(stmt);
        mysql_stmt_close(stmt);
        return false;
    }

    // --- bind parameters (server side; no string interpolation) ------------
    std::vector<MYSQL_BIND> binds(params.size());
    std::vector<std::string> text(params.size());
    std::vector<unsigned long> lengths(params.size());
    std::memset(binds.data(), 0, sizeof(MYSQL_BIND) * params.size());
    for (std::size_t i = 0; i < params.size(); ++i) {
        MYSQL_BIND& bind = binds[i];
        const DbParam& param = params[i];
        switch (param.kind) {
        case DbParam::Null:
            bind.buffer_type = MYSQL_TYPE_NULL;
            break;
        case DbParam::Int:
            bind.buffer_type = MYSQL_TYPE_LONGLONG;
            bind.buffer = const_cast<long long*>(&param.i);
            break;
        case DbParam::Float:
            bind.buffer_type = MYSQL_TYPE_DOUBLE;
            bind.buffer = const_cast<double*>(&param.d);
            break;
        default:
            text[i] = param.t;
            lengths[i] = static_cast<unsigned long>(text[i].size());
            bind.buffer_type = MYSQL_TYPE_STRING;
            bind.buffer = const_cast<char*>(text[i].c_str());
            bind.buffer_length = lengths[i];
            bind.length = &lengths[i];
            break;
        }
    }
    if (!binds.empty() &&
        mysql_stmt_bind_param(stmt, binds.data()) != 0) {
        errorOut = mysql_stmt_error(stmt);
        mysql_stmt_close(stmt);
        return false;
    }
    if (mysql_stmt_execute(stmt) != 0) {
        errorOut = mysql_stmt_error(stmt);
        mysql_stmt_close(stmt);
        return false;
    }

    changes_ = static_cast<long long>(mysql_stmt_affected_rows(stmt));
    lastId_ = static_cast<long long>(mysql_insert_id(handle));

    // --- result set (only for queries) --------------------------------------
    if (out) {
        MYSQL_RES* meta = mysql_stmt_result_metadata(stmt);
        if (meta) {
            unsigned int columns = mysql_num_fields(meta);
            MYSQL_FIELD* fields = mysql_fetch_fields(meta);
            for (unsigned int c = 0; c < columns; ++c) {
                out->header.push_back(fields[c].name ? fields[c].name : "");
            }

            std::vector<MYSQL_BIND> resultBinds(columns);
            std::vector<std::string> buffers(columns);
            std::vector<unsigned long> got(columns);
            std::vector<unsigned char> isNull(columns);
            std::memset(resultBinds.data(), 0,
                        sizeof(MYSQL_BIND) * columns);
            for (unsigned int c = 0; c < columns; ++c) {
                buffers[c].resize(kChunk);
                MYSQL_BIND& bind = resultBinds[c];
                bind.buffer_type = MYSQL_TYPE_STRING;
                bind.buffer = &buffers[c][0];
                bind.buffer_length = kChunk;
                bind.length = &got[c];
                bind.is_null = reinterpret_cast<my_bool*>(&isNull[c]);
            }
            if (mysql_stmt_bind_result(stmt, resultBinds.data()) != 0) {
                errorOut = mysql_stmt_error(stmt);
                mysql_free_result(meta);
                mysql_stmt_close(stmt);
                return false;
            }
            int rc;
            while ((rc = mysql_stmt_fetch(stmt)) == 0 ||
                   rc == MYSQL_DATA_TRUNCATED) {
                DbRow row;
                for (unsigned int c = 0; c < columns; ++c) {
                    std::string value;
                    if (!isNull[c]) {
                        unsigned long length =
                            got[c] > kChunk ? kChunk : got[c];
                        value.assign(buffers[c].data(), length);
                        if (got[c] > kChunk) {
                            // Overflow: pull the rest of the column.
                            unsigned long offset = kChunk;
                            while (offset < got[c]) {
                                char chunk[kChunk];
                                MYSQL_BIND overflow;
                                std::memset(&overflow, 0, sizeof(overflow));
                                overflow.buffer_type = MYSQL_TYPE_STRING;
                                overflow.buffer = chunk;
                                overflow.buffer_length = kChunk;
                                overflow.length = &got[c];
                                if (mysql_stmt_fetch_column(
                                        stmt, &overflow, c, offset) != 0) {
                                    break;
                                }
                                unsigned long piece =
                                    got[c] - offset > kChunk
                                        ? kChunk
                                        : got[c] - offset;
                                value.append(chunk, piece);
                                offset += piece;
                            }
                        }
                    } else {
                        value = "null"; // same spelling as the sqlite driver
                    }
                    row.values.push_back(value);
                }
                out->rows.push_back(row);
            }
            mysql_free_result(meta);
            if (rc != 0 && rc != MYSQL_NO_DATA) {
                errorOut = mysql_stmt_error(stmt);
                mysql_stmt_close(stmt);
                return false;
            }
        }
    }

    mysql_stmt_close(stmt);
    return true;
}

bool MysqlConn::execPrepared(const std::string& sql,
                             const std::vector<DbParam>& params,
                             std::string* errorOut) {
    if (!open_ || !db_) {
        if (errorOut) *errorOut = "connection closed";
        return false;
    }
    std::string error;
    if (!runPrepared(sql, params, NULL, error)) {
        if (errorOut) *errorOut = error;
        return false;
    }
    return true;
}

bool MysqlConn::queryPrepared(const std::string& sql,
                              const std::vector<DbParam>& params,
                              DbResult& out, std::string& errorOut, bool typed) {
    (void)typed; // typed result mapping is normalized by higher-level Db API.
    out.header.clear();
    out.rows.clear();
    if (!open_ || !db_) {
        errorOut = "connection closed";
        return false;
    }
    return runPrepared(sql, params, &out, errorOut);
}

long long MysqlConn::lastInsertId() const { return lastId_; }

long long MysqlConn::changes() const { return changes_; }

std::string MysqlConn::version() const {
    if (!open_ || !db_) return mysql_get_client_info();
    return std::string(mysql_get_server_info(static_cast<MYSQL*>(db_)));
}

} // namespace apex3

#endif // APEX3_WITH_MARIADB
