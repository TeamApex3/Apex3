#include "common/OdbcConn.h"

#ifndef APEX3_NO_ODBC

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <sql.h>
#include <sqlext.h>

#include <cstddef>
#include <sstream>

namespace apex3 {

namespace {

std::string lowerCopy(const std::string& value) {
    std::string out = value;
    for (std::size_t i = 0; i < out.size(); ++i) {
        if (out[i] >= 'A' && out[i] <= 'Z') {
            out[i] = static_cast<char>(out[i] + 32);
        }
    }
    return out;
}

// Collects the first diagnostic record of a handle into a readable message.
std::string diagMessage(SQLHANDLE handle, SQLSMALLINT type,
                        const std::string& context) {
    SQLCHAR state[6];
    SQLINTEGER native = 0;
    SQLCHAR message[1024];
    SQLSMALLINT length = 0;
    if (SQLGetDiagRecA(type, handle, 1, state, &native, message,
                       static_cast<SQLSMALLINT>(sizeof(message)),
                       &length) != SQL_SUCCESS) {
        return context + " failed";
    }
    std::string out = context;
    out += " [";
    out += reinterpret_cast<char*>(state);
    out += "]: ";
    out += reinterpret_cast<char*>(message);
    return out;
}

} // namespace

OdbcConn::OdbcConn() {}

OdbcConn::~OdbcConn() { close(); }

bool OdbcConn::open(const DbOptions& options, std::string* errorOut) {
    close();

    SQLHENV env = NULL;
    if (SQLAllocHandle(SQL_HANDLE_ENV, SQL_NULL_HANDLE, &env) != SQL_SUCCESS) {
        if (errorOut) *errorOut = "odbc: cannot allocate an environment handle";
        return false;
    }
    SQLSetEnvAttr(env, SQL_ATTR_ODBC_VERSION,
                  reinterpret_cast<SQLPOINTER>(SQL_OV_ODBC3), 0);

    SQLHDBC dbc = NULL;
    if (SQLAllocHandle(SQL_HANDLE_DBC, env, &dbc) != SQL_SUCCESS) {
        SQLFreeHandle(SQL_HANDLE_ENV, env);
        if (errorOut) *errorOut = "odbc: cannot allocate a connection handle";
        return false;
    }

    std::string connStr = options.dsn;
    if (connStr.empty()) {
        std::ostringstream builder;
        if (!options.host.empty()) builder << "Server=" << options.host << ";";
        if (options.port > 0) builder << "Port=" << options.port << ";";
        if (!options.database.empty()) {
            builder << "Database=" << options.database << ";";
        }
        if (!options.charset.empty()) {
            builder << "CharSet=" << options.charset << ";";
        }
        connStr = builder.str();
    }
    std::string lowered = lowerCopy(connStr);
    if (lowered.find("timeout") == std::string::npos) {
        connStr += "Connection Timeout=" +
                   std::to_string(options.connectTimeout > 0
                                      ? options.connectTimeout
                                      : 5) +
                   ";";
    }
    if (!options.user.empty() && lowered.find("uid=") == std::string::npos &&
        lowered.find("trusted_connection") == std::string::npos) {
        connStr += "Uid=" + options.user + ";";
    }
    if (!options.password.empty() && lowered.find("pwd=") == std::string::npos) {
        connStr += "Pwd=" + options.password + ";";
    }
    if (connStr.empty()) {
        SQLFreeHandle(SQL_HANDLE_DBC, dbc);
        SQLFreeHandle(SQL_HANDLE_ENV, env);
        if (errorOut) *errorOut = "odbc: empty connection string";
        return false;
    }

    SQLCHAR output[2048];
    SQLSMALLINT outputLength = 0;
    SQLRETURN rc = SQLDriverConnectA(
        dbc, NULL,
        reinterpret_cast<SQLCHAR*>(const_cast<char*>(connStr.c_str())),
        SQL_NTS, output, static_cast<SQLSMALLINT>(sizeof(output)),
        &outputLength, SQL_DRIVER_NOPROMPT);
    if (!SQL_SUCCEEDED(rc)) {
        if (errorOut) *errorOut = diagMessage(dbc, SQL_HANDLE_DBC, "odbc: connect");
        SQLFreeHandle(SQL_HANDLE_DBC, dbc);
        SQLFreeHandle(SQL_HANDLE_ENV, env);
        return false;
    }

    env_ = env;
    dbc_ = dbc;
    open_ = true;
    changes_ = 0;
    return true;
}

bool OdbcConn::close() {
    bindStorage_.clear();
    if (dbc_) {
        SQLDisconnect(static_cast<SQLHDBC>(dbc_));
        SQLFreeHandle(SQL_HANDLE_DBC, static_cast<SQLHDBC>(dbc_));
        dbc_ = NULL;
    }
    if (env_) {
        SQLFreeHandle(SQL_HANDLE_ENV, static_cast<SQLHENV>(env_));
        env_ = NULL;
    }
    open_ = false;
    changes_ = 0;
    return true;
}

bool OdbcConn::isOpen() const { return open_; }

bool OdbcConn::describeError(const char* context, std::string& errorOut) {
    SQLHANDLE handle = dbc_ ? static_cast<SQLHANDLE>(dbc_)
                            : static_cast<SQLHANDLE>(env_);
    errorOut = diagMessage(handle, dbc_ ? SQL_HANDLE_DBC : SQL_HANDLE_ENV,
                           context);
    return false;
}

// Prepares `sql`, binds `params` positionally (every value travels as text —
// ODBC drivers convert it to the declared parameter type) and leaves a
// ready-to-execute statement in *statementOut.
bool OdbcConn::prepareAndBind(const std::string& sql,
                              const std::vector<DbParam>& params,
                              void** statementOut, std::string& errorOut,
                              bool requireParams) {
    *statementOut = NULL;
    if (!open_ || !dbc_) {
        errorOut = "connection closed";
        return false;
    }

    SQLHSTMT stmt = NULL;
    if (SQLAllocHandle(SQL_HANDLE_STMT, static_cast<SQLHDBC>(dbc_), &stmt) !=
        SQL_SUCCESS) {
        errorOut = "odbc: cannot allocate a statement handle";
        return false;
    }
    if (!SQL_SUCCEEDED(SQLPrepareA(stmt,
                                   reinterpret_cast<SQLCHAR*>(
                                       const_cast<char*>(sql.c_str())),
                                   SQL_NTS))) {
        errorOut = diagMessage(stmt, SQL_HANDLE_STMT, "odbc: prepare");
        SQLFreeHandle(SQL_HANDLE_STMT, stmt);
        return false;
    }

    bindStorage_.clear();
    bindStorage_.reserve(params.size());
    for (std::size_t i = 0; i < params.size(); ++i) {
        const DbParam& param = params[i];
        SQLUSMALLINT index = static_cast<SQLUSMALLINT>(i + 1);
        SQLRETURN rc;
        if (param.kind == DbParam::Null) {
            rc = SQLBindParameter(stmt, index, SQL_PARAM_INPUT, SQL_C_CHAR,
                                  SQL_VARCHAR, 0, 0, NULL, 0, NULL);
        } else {
            std::string text;
            switch (param.kind) {
            case DbParam::Int:
                text = std::to_string(param.i);
                break;
            case DbParam::Float: {
                std::ostringstream builder;
                builder.precision(17);
                builder << param.d;
                text = builder.str();
                break;
            }
            default:
                text = param.t;
                break;
            }
            bindStorage_.push_back(text);
            std::string& slot = bindStorage_.back();
            rc = SQLBindParameter(
                stmt, index, SQL_PARAM_INPUT, SQL_C_CHAR, SQL_VARCHAR,
                static_cast<SQLULEN>(slot.size() + 1), 0,
                const_cast<char*>(slot.c_str()), 0, NULL);
        }
        if (!SQL_SUCCEEDED(rc)) {
            errorOut = diagMessage(stmt, SQL_HANDLE_STMT,
                                   "odbc: bind parameter " +
                                       std::to_string(i + 1));
            SQLFreeHandle(SQL_HANDLE_STMT, stmt);
            return false;
        }
    }
    if (requireParams && params.empty()) {
        // Nothing to bind: the caller decides whether that is an error.
    }

    *statementOut = stmt;
    return true;
}

bool OdbcConn::exec(const std::string& sql, std::string* errorOut) {
    if (!open_ || !dbc_) {
        if (errorOut) *errorOut = "connection closed";
        return false;
    }
    SQLHSTMT stmt = NULL;
    if (SQLAllocHandle(SQL_HANDLE_STMT, static_cast<SQLHDBC>(dbc_), &stmt) !=
        SQL_SUCCESS) {
        if (errorOut) *errorOut = "odbc: cannot allocate a statement handle";
        return false;
    }
    SQLRETURN rc = SQLExecDirectA(
        stmt, reinterpret_cast<SQLCHAR*>(const_cast<char*>(sql.c_str())),
        SQL_NTS);
    if (!SQL_SUCCEEDED(rc)) {
        if (errorOut) diagMessage(stmt, SQL_HANDLE_STMT, "odbc: exec");
        SQLFreeHandle(SQL_HANDLE_STMT, stmt);
        return false;
    }
    // Consume trailing result sets so multi-statement batches complete.
    do {
        SQLLEN count = -1;
        if (SQLRowCount(stmt, &count) == SQL_SUCCESS && count >= 0) {
            changes_ = static_cast<long long>(count);
        }
    } while (SQLMoreResults(stmt) == SQL_SUCCESS);
    SQLFreeHandle(SQL_HANDLE_STMT, stmt);
    return true;
}

bool OdbcConn::execPrepared(const std::string& sql,
                            const std::vector<DbParam>& params,
                            std::string* errorOut) {
    void* raw = NULL;
    std::string error;
    if (!prepareAndBind(sql, params, &raw, error, true)) {
        if (errorOut) *errorOut = error;
        return false;
    }
    SQLHSTMT stmt = static_cast<SQLHSTMT>(raw);
    SQLRETURN rc = SQLExecute(stmt);
    if (!SQL_SUCCEEDED(rc)) {
        if (errorOut) diagMessage(stmt, SQL_HANDLE_STMT, "odbc: execute");
        SQLFreeHandle(SQL_HANDLE_STMT, stmt);
        bindStorage_.clear();
        return false;
    }
    do {
        SQLLEN count = -1;
        if (SQLRowCount(stmt, &count) == SQL_SUCCESS && count >= 0) {
            changes_ = static_cast<long long>(count);
        }
    } while (SQLMoreResults(stmt) == SQL_SUCCESS);
    SQLFreeHandle(SQL_HANDLE_STMT, stmt);
    bindStorage_.clear();
    return true;
}

bool OdbcConn::queryPrepared(const std::string& sql,
                             const std::vector<DbParam>& params,
                             DbResult& out, std::string& errorOut) {
    out.header.clear();
    out.rows.clear();

    void* raw = NULL;
    if (!prepareAndBind(sql, params, &raw, errorOut, true)) return false;
    SQLHSTMT stmt = static_cast<SQLHSTMT>(raw);

    if (!SQL_SUCCEEDED(SQLExecute(stmt))) {
        errorOut = diagMessage(stmt, SQL_HANDLE_STMT, "odbc: execute");
        SQLFreeHandle(SQL_HANDLE_STMT, stmt);
        bindStorage_.clear();
        return false;
    }

    SQLSMALLINT columns = 0;
    SQLNumResultCols(stmt, &columns);
    for (SQLSMALLINT i = 1; i <= columns; ++i) {
        SQLCHAR name[256];
        SQLSMALLINT nameLength = 0;
        SQLColAttribute(stmt, i, SQL_DESC_NAME, name, sizeof(name),
                        &nameLength, NULL);
        out.header.push_back(reinterpret_cast<char*>(name));
    }

    const SQLLEN kChunk = 4096;
    SQLRETURN fetch;
    while ((fetch = SQLFetch(stmt)) == SQL_SUCCESS ||
           fetch == SQL_SUCCESS_WITH_INFO) {
        DbRow row;
        for (SQLSMALLINT i = 1; i <= columns; ++i) {
            std::string value;
            SQLLEN indicator = 0;
            SQLCHAR buffer[kChunk];
            for (;;) {
                SQLRETURN got = SQLGetData(stmt, i, SQL_C_CHAR, buffer,
                                           kChunk, &indicator);
                if (indicator == SQL_NULL_DATA) {
                    value = "null"; // same spelling as the sqlite driver
                    break;
                }
                if (got == SQL_SUCCESS || got == SQL_SUCCESS_WITH_INFO) {
                    value += reinterpret_cast<char*>(buffer);
                }
                if (got != SQL_SUCCESS_WITH_INFO) break;
            }
            row.values.push_back(value);
        }
        out.rows.push_back(row);
    }

    SQLFreeHandle(SQL_HANDLE_STMT, stmt);
    bindStorage_.clear();

    if (fetch != SQL_NO_DATA && fetch != SQL_SUCCESS) {
        errorOut = diagMessage(static_cast<SQLHANDLE>(dbc_), SQL_HANDLE_DBC,
                               "odbc: fetch");
        return false;
    }
    return true;
}

std::string OdbcConn::version() const {
    if (!open_ || !dbc_) return "odbc";
    SQLCHAR version[128];
    SQLSMALLINT length = 0;
    if (SQLGetInfoA(static_cast<SQLHDBC>(dbc_), SQL_DBMS_VER, version,
                    sizeof(version), &length) == SQL_SUCCESS) {
        return std::string(reinterpret_cast<char*>(version));
    }
    return "odbc";
}

} // namespace apex3

#endif // APEX3_NO_ODBC
