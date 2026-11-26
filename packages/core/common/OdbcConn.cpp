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

#include <algorithm>
#include <cstddef>
#include <cstdlib>
#include <cwchar>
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

bool isIntegerSqlType(SQLSMALLINT type) {
    switch (type) {
    case SQL_INTEGER:
    case SQL_SMALLINT:
    case SQL_TINYINT:
    case SQL_BIGINT:
    case SQL_BIT:
        return true;
    default:
        return false;
    }
}

bool isFloatSqlType(SQLSMALLINT type) {
    switch (type) {
    case SQL_REAL:
    case SQL_FLOAT:
    case SQL_DOUBLE:
    case SQL_NUMERIC:
    case SQL_DECIMAL:
        return true;
    default:
        return false;
    }
}

bool isBinarySqlType(SQLSMALLINT type) {
    switch (type) {
    case SQL_BINARY:
    case SQL_VARBINARY:
    case SQL_LONGVARBINARY:
        return true;
    default:
        return false;
    }
}

// A value inside a { } pair: a literal '}' must be doubled.
std::string braceBody(const std::string& raw) {
    std::string out;
    out.reserve(raw.size());
    for (std::size_t i = 0; i < raw.size(); ++i) {
        out += raw[i];
        if (raw[i] == '}') out += '}';
    }
    return out;
}

// ODBC connection-string values containing a separator, braces or surrounding
// whitespace must be wrapped in { ... }. Without this, a password like "p;a"
// would silently become two attributes — an injection into the connection
// string. Raw `odbc:` strings are intentionally left untouched.
std::string odbcValue(const std::string& raw) {
    bool needsBraces = raw.empty();
    for (std::size_t i = 0; i < raw.size(); ++i) {
        const unsigned char c = static_cast<unsigned char>(raw[i]);
        if (c == ';' || c == '=' || c == '{' || c == '}' || c == ' ' ||
            c == '\t' || c == '\r' || c == '\n') {
            needsBraces = true;
            break;
        }
    }
    if (!needsBraces) return raw;
    return "{" + braceBody(raw) + "}";
}

#ifdef _WIN32
// SQLGetDiagRecW / SQLDriverConnectW speak UTF-16; the rest of Apex3 uses
// UTF-8. Convert at the boundary so Turkish (and any other non-ASCII) text is
// not mangled by the system's ANSI code page.
std::wstring utf8ToWide(const std::string& value) {
    if (value.empty()) return std::wstring();
    const int size = MultiByteToWideChar(CP_UTF8, 0, value.data(),
                                         static_cast<int>(value.size()),
                                         NULL, 0);
    if (size <= 0) return std::wstring();
    std::wstring out(static_cast<std::size_t>(size), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, value.data(),
                        static_cast<int>(value.size()), &out[0], size);
    return out;
}

std::string wideToUtf8(const std::wstring& value) {
    if (value.empty()) return std::string();
    const int size = WideCharToMultiByte(CP_UTF8, 0, value.data(),
                                         static_cast<int>(value.size()), NULL,
                                         0, NULL, NULL);
    if (size <= 0) return std::string();
    std::string out(static_cast<std::size_t>(size), '\0');
    WideCharToMultiByte(CP_UTF8, 0, value.data(),
                        static_cast<int>(value.size()), &out[0], size, NULL,
                        NULL);
    return out;
}
#endif

// Collects the first diagnostic record of a handle into a readable message.
std::string diagMessage(SQLHANDLE handle, SQLSMALLINT type,
                        const std::string& context) {
    SQLINTEGER native = 0;
    SQLSMALLINT length = 0;
    std::string state;
    std::string message;
#ifdef _WIN32
    SQLWCHAR wideState[6];
    SQLWCHAR wideMessage[1024];
    if (SQLGetDiagRecW(type, handle, 1, wideState, &native, wideMessage,
                       1024, &length) != SQL_SUCCESS) {
        return context + " failed";
    }
    state = wideToUtf8(std::wstring(wideState, 5));
    const std::size_t count = length > 0
        ? std::min<SQLSMALLINT>(length, 1023)
        : static_cast<SQLSMALLINT>(std::wcslen(wideMessage));
    message = wideToUtf8(std::wstring(wideMessage, count));
#else
    SQLCHAR narrowState[6];
    SQLCHAR narrowMessage[1024];
    if (SQLGetDiagRecA(type, handle, 1, narrowState, &native, narrowMessage,
                       static_cast<SQLSMALLINT>(sizeof(narrowMessage)),
                       &length) != SQL_SUCCESS) {
        return context + " failed";
    }
    state = reinterpret_cast<char*>(narrowState);
    message = reinterpret_cast<char*>(narrowMessage);
#endif
    return context + " [" + state + "]: " + message;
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

    std::string connStr = options.dsn;
    if (connStr.empty()) {
        std::ostringstream builder;
        if (!options.host.empty()) {
            builder << "Server=" << odbcValue(options.host) << ";";
        }
        if (options.port > 0) builder << "Port=" << options.port << ";";
        if (!options.database.empty()) {
            builder << "Database=" << odbcValue(options.database) << ";";
        }
        if (!options.charset.empty()) {
            builder << "CharSet=" << odbcValue(options.charset) << ";";
        }
        connStr = builder.str();
    }
    // A PDO-style prefix names a server family, not one fixed driver. Build
    // the common part once, then try each candidate driver below. A raw
    // `odbc:` string already carries Driver=/DSN= and is used verbatim.
    const std::string lowered = lowerCopy(connStr);
    if (lowered.find("timeout") == std::string::npos) {
        connStr += "Connection Timeout=" +
                   std::to_string(options.connectTimeout > 0
                                      ? options.connectTimeout
                                      : 5) +
                   ";";
    }
    if (!options.user.empty() && lowered.find("uid=") == std::string::npos &&
        lowered.find("trusted_connection") == std::string::npos) {
        connStr += "Uid=" + odbcValue(options.user) + ";";
    }
    if (!options.password.empty() && lowered.find("pwd=") == std::string::npos) {
        connStr += "Pwd=" + odbcValue(options.password) + ";";
    }
    if (connStr.empty()) {
        SQLFreeHandle(SQL_HANDLE_ENV, env);
        if (errorOut) *errorOut = "odbc: empty connection string";
        return false;
    }
    const std::string suffix = connStr;

    // Explicit `odbc_driver=` / `odbc-driver` wins; otherwise built-in names
    // are followed by matching drivers discovered on this machine.
    std::vector<std::string> candidates;
    if (lowered.find("driver=") != std::string::npos ||
        lowered.find("dsn=") != std::string::npos) {
        candidates.push_back(std::string()); // raw string, no injection
    } else {
        const std::string explicitName =
            options.odbcDriverExplicit ? options.odbcDriver : std::string();
        candidates = odbcDriverCandidates(options.driver, explicitName);
        if (candidates.empty() && !options.odbcDriver.empty()) {
            candidates.push_back(options.odbcDriver);
        }
        if (candidates.empty()) candidates.push_back(std::string());
    }

    SQLHDBC dbc = NULL;
    std::string lastError;
    bool connected = false;
    for (std::size_t i = 0; i < candidates.size(); ++i) {
        if (!SQL_SUCCEEDED(SQLAllocHandle(SQL_HANDLE_DBC, env, &dbc))) {
            lastError = "odbc: cannot allocate a connection handle";
            dbc = NULL;
            break;
        }
        std::string attempt = suffix;
        if (!candidates[i].empty()) {
            attempt = "Driver={" + braceBody(candidates[i]) + "};" + attempt;
        }
        SQLSMALLINT outputLength = 0;
        SQLRETURN rc;
#ifdef _WIN32
        SQLWCHAR output[2048];
        const std::wstring wideConnStr = utf8ToWide(attempt);
        rc = SQLDriverConnectW(
            dbc, NULL,
            reinterpret_cast<SQLWCHAR*>(
                const_cast<wchar_t*>(wideConnStr.c_str())),
            SQL_NTS, output, 2048, &outputLength, SQL_DRIVER_NOPROMPT);
#else
        SQLCHAR output[2048];
        rc = SQLDriverConnectA(
            dbc, NULL,
            reinterpret_cast<SQLCHAR*>(const_cast<char*>(attempt.c_str())),
            SQL_NTS, output, static_cast<SQLSMALLINT>(sizeof(output)),
            &outputLength, SQL_DRIVER_NOPROMPT);
#endif
        if (SQL_SUCCEEDED(rc)) {
            connected = true;
            break;
        }
        lastError = diagMessage(dbc, SQL_HANDLE_DBC, "odbc: connect");
        SQLFreeHandle(SQL_HANDLE_DBC, dbc);
        dbc = NULL;
    }

    if (!connected) {
        if (errorOut) {
            *errorOut = lastError.empty() ? std::string("odbc: connect failed")
                                          : lastError;
            if (!candidates.empty() && !candidates[0].empty()) {
                *errorOut += " (tried ODBC drivers: ";
                for (std::size_t i = 0; i < candidates.size(); ++i) {
                    if (i) *errorOut += ", ";
                    *errorOut += "'" + candidates[i] + "'";
                }
                *errorOut += "; install one of them on this machine or "
                             "override it with odbc_driver=... / "
                             "odbc-driver=...)";
            }
        }
        if (dbc) SQLFreeHandle(SQL_HANDLE_DBC, dbc);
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
#ifdef _WIN32
    const std::wstring wideSql = utf8ToWide(sql);
    const bool prepared = SQL_SUCCEEDED(SQLPrepareW(
        stmt,
        reinterpret_cast<SQLWCHAR*>(const_cast<wchar_t*>(wideSql.c_str())),
        SQL_NTS));
#else
    const bool prepared = SQL_SUCCEEDED(SQLPrepareA(
        stmt, reinterpret_cast<SQLCHAR*>(const_cast<char*>(sql.c_str())),
        SQL_NTS));
#endif
    if (!prepared) {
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
#ifdef _WIN32
            rc = SQLBindParameter(stmt, index, SQL_PARAM_INPUT, SQL_C_WCHAR,
                                  SQL_WVARCHAR, 0, 0, NULL, 0, NULL);
#else
            rc = SQLBindParameter(stmt, index, SQL_PARAM_INPUT, SQL_C_CHAR,
                                  SQL_VARCHAR, 0, 0, NULL, 0, NULL);
#endif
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
#ifdef _WIN32
            bindStorage_.push_back(utf8ToWide(text));
            BindString& slot = bindStorage_.back();
            rc = SQLBindParameter(
                stmt, index, SQL_PARAM_INPUT, SQL_C_WCHAR, SQL_WVARCHAR,
                static_cast<SQLULEN>(slot.size()), 0,
                const_cast<wchar_t*>(slot.c_str()),
                static_cast<SQLLEN>((slot.size() + 1) * sizeof(wchar_t)),
                NULL);
#else
            bindStorage_.push_back(text);
            BindString& slot = bindStorage_.back();
            rc = SQLBindParameter(
                stmt, index, SQL_PARAM_INPUT, SQL_C_CHAR, SQL_VARCHAR,
                static_cast<SQLULEN>(slot.size() + 1), 0,
                const_cast<char*>(slot.c_str()), 0, NULL);
#endif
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
#ifdef _WIN32
    const std::wstring wideSql = utf8ToWide(sql);
    SQLRETURN rc = SQLExecDirectW(
        stmt,
        reinterpret_cast<SQLWCHAR*>(const_cast<wchar_t*>(wideSql.c_str())),
        SQL_NTS);
#else
    SQLRETURN rc = SQLExecDirectA(
        stmt, reinterpret_cast<SQLCHAR*>(const_cast<char*>(sql.c_str())),
        SQL_NTS);
#endif
    if (!SQL_SUCCEEDED(rc)) {
        if (errorOut) *errorOut = diagMessage(stmt, SQL_HANDLE_STMT, "odbc: exec");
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
        if (errorOut) *errorOut = diagMessage(stmt, SQL_HANDLE_STMT,
                                              "odbc: execute");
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
                             DbResult& out, std::string& errorOut,
                             bool typed) {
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
#ifdef _WIN32
        SQLWCHAR name[256];
        SQLSMALLINT nameLength = 0;
        SQLColAttributeW(stmt, i, SQL_DESC_NAME, name, sizeof(name),
                         &nameLength, NULL);
        (void)nameLength; // drivers report bytes or chars; scan the buffer
        std::size_t count = 0;
        while (count < 255 && name[count] != 0) ++count;
        out.header.push_back(wideToUtf8(std::wstring(name, count)));
#else
        SQLCHAR name[256];
        SQLSMALLINT nameLength = 0;
        SQLColAttribute(stmt, i, SQL_DESC_NAME, name, sizeof(name),
                        &nameLength, NULL);
        out.header.push_back(reinterpret_cast<char*>(name));
#endif
    }

    // Typed results need the declared SQL type to distinguish a number from a
    // numeric-looking TEXT cell. The legacy all-strings path never asks.
    std::vector<SQLSMALLINT> sqlTypes;
    if (typed) {
        sqlTypes.resize(static_cast<std::size_t>(columns));
        for (SQLSMALLINT i = 1; i <= columns; ++i) {
            SQLCHAR columnName[256];
            SQLSMALLINT nameLength = 0;
            SQLSMALLINT dataType = SQL_VARCHAR;
            SQLUINTEGER columnSize = 0;
            SQLSMALLINT decimalDigits = 0;
            SQLSMALLINT nullable = 0;
            SQLDescribeColA(stmt, i, columnName, sizeof(columnName),
                            &nameLength, &dataType, &columnSize,
                            &decimalDigits, &nullable);
            sqlTypes[static_cast<std::size_t>(i - 1)] = dataType;
        }
    }

    const SQLLEN kChunk = 4096;
    SQLRETURN fetch;
    while ((fetch = SQLFetch(stmt)) == SQL_SUCCESS ||
           fetch == SQL_SUCCESS_WITH_INFO) {
        DbRow row;
        for (SQLSMALLINT i = 1; i <= columns; ++i) {
            std::string value;
            bool isNull = false;
            SQLLEN indicator = 0;
            const SQLSMALLINT sqlType =
                typed ? sqlTypes[static_cast<std::size_t>(i - 1)]
                      : static_cast<SQLSMALLINT>(SQL_VARCHAR);
            const bool binary = typed && isBinarySqlType(sqlType);
#ifdef _WIN32
            if (binary) {
                SQLCHAR bytes[kChunk];
                for (;;) {
                    SQLRETURN got = SQLGetData(stmt, i, SQL_C_BINARY, bytes,
                                               kChunk, &indicator);
                    if (indicator == SQL_NULL_DATA) { isNull = true; break; }
                    if (got == SQL_SUCCESS || got == SQL_SUCCESS_WITH_INFO) {
                        SQLLEN count = indicator > kChunk ? kChunk : indicator;
                        if (count > 0) {
                            value.append(reinterpret_cast<char*>(bytes),
                                         static_cast<std::size_t>(count));
                        }
                    }
                    if (got != SQL_SUCCESS_WITH_INFO) break;
                }
            } else {
                SQLWCHAR buffer[kChunk];
                for (;;) {
                    SQLRETURN got = SQLGetData(stmt, i, SQL_C_WCHAR, buffer,
                                               sizeof(buffer), &indicator);
                    if (indicator == SQL_NULL_DATA) { isNull = true; break; }
                    if (got == SQL_SUCCESS || got == SQL_SUCCESS_WITH_INFO) {
                        // `indicator` is a byte count whose meaning differs
                        // between drivers; the terminator is the boundary.
                        std::size_t count = 0;
                        while (count < static_cast<std::size_t>(kChunk - 1) &&
                               buffer[count] != 0) {
                            ++count;
                        }
                        value += wideToUtf8(std::wstring(buffer, count));
                    }
                    if (got != SQL_SUCCESS_WITH_INFO) break;
                }
            }
#else
            if (binary) {
                SQLCHAR bytes[kChunk];
                for (;;) {
                    SQLRETURN got = SQLGetData(stmt, i, SQL_C_BINARY, bytes,
                                               kChunk, &indicator);
                    if (indicator == SQL_NULL_DATA) { isNull = true; break; }
                    if (got == SQL_SUCCESS || got == SQL_SUCCESS_WITH_INFO) {
                        SQLLEN count = indicator > kChunk ? kChunk : indicator;
                        if (count > 0) {
                            value.append(reinterpret_cast<char*>(bytes),
                                         static_cast<std::size_t>(count));
                        }
                    }
                    if (got != SQL_SUCCESS_WITH_INFO) break;
                }
            } else {
                SQLCHAR buffer[kChunk];
                for (;;) {
                    SQLRETURN got = SQLGetData(stmt, i, SQL_C_CHAR, buffer,
                                               kChunk, &indicator);
                    if (indicator == SQL_NULL_DATA) { isNull = true; break; }
                    if (got == SQL_SUCCESS || got == SQL_SUCCESS_WITH_INFO) {
                        value += reinterpret_cast<char*>(buffer);
                    }
                    if (got != SQL_SUCCESS_WITH_INFO) break;
                }
            }
#endif
            DbValue cell;
            if (typed) {
                if (isNull) {
                    cell = DbValue::makeNull();
                } else if (isIntegerSqlType(sqlType)) {
                    cell = DbValue::makeInt(
                        std::strtoll(value.c_str(), NULL, 10));
                } else if (isFloatSqlType(sqlType)) {
                    cell = DbValue::makeFloat(std::strtod(value.c_str(), NULL));
                } else if (binary) {
                    cell = DbValue::makeBlob(value);
                } else {
                    cell = DbValue::makeText(value);
                }
            }
            if (isNull && !typed) value = "null"; // same spelling as SQLite
            row.values.push_back(value);
            if (typed) row.typed.push_back(cell);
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
    SQLSMALLINT length = 0;
#ifdef _WIN32
    SQLWCHAR version[128];
    if (SQLGetInfoW(static_cast<SQLHDBC>(dbc_), SQL_DBMS_VER, version,
                    sizeof(version), &length) == SQL_SUCCESS) {
        return wideToUtf8(std::wstring(version));
    }
#else
    SQLCHAR version[128];
    if (SQLGetInfoA(static_cast<SQLHDBC>(dbc_), SQL_DBMS_VER, version,
                    sizeof(version), &length) == SQL_SUCCESS) {
        return std::string(reinterpret_cast<char*>(version));
    }
#endif
    return "odbc";
}

} // namespace apex3

#endif // APEX3_NO_ODBC
