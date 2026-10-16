#include "common/Db.h"

#include "common/Db.h"

#include <cstdlib>
#include <sstream>

#include "common/SqliteConn.h"

#ifdef APEX3_WITH_MARIADB
#include "common/MysqlConn.h"
#endif

#ifndef APEX3_NO_ODBC
#include "common/OdbcConn.h"
#endif

namespace apex3 {

DbConn::~DbConn() {}

namespace {

std::string trimCopy(const std::string& value) {
    std::size_t begin = 0;
    while (begin < value.size() &&
           (value[begin] == ' ' || value[begin] == '\t')) {
        ++begin;
    }
    std::size_t end = value.size();
    while (end > begin &&
           (value[end - 1] == ' ' || value[end - 1] == '\t')) {
        --end;
    }
    return value.substr(begin, end - begin);
}

} // namespace

bool parseDbDsn(const std::string& dsn, DbOptions& options,
                std::string& errorOut) {
    std::string text = trimCopy(dsn);
    if (text.empty()) {
        errorOut = "empty DSN";
        return false;
    }

    std::size_t colon = text.find(':');
    if (colon == std::string::npos) {
        // Bare path: treated as a SQLite file (the common local case).
        options.driver = "sqlite";
        options.path = text;
        return true;
    }

    std::string driver = text.substr(0, colon);
    for (std::size_t i = 0; i < driver.size(); ++i) {
        if (driver[i] >= 'A' && driver[i] <= 'Z') {
            driver[i] = static_cast<char>(driver[i] + 32);
        }
    }
    std::string rest = text.substr(colon + 1);
    options.driver = driver;

    if (driver == "sqlite") {
        options.path = rest.empty() ? ":memory:" : rest;
        return true;
    }

    if (driver == "odbc" || driver == "oledb") {
        // The rest is an ODBC connection string; keep it verbatim.
        options.dsn = rest;
        return true;
    }

    // mysql / mariadb / pgsql / sqlsrv ... : key=value pairs.
    std::istringstream stream(rest);
    std::string pair;
    while (std::getline(stream, pair, ';')) {
        std::size_t eq = pair.find('=');
        if (eq == std::string::npos) continue;
        std::string key = trimCopy(pair.substr(0, eq));
        std::string value = trimCopy(pair.substr(eq + 1));
        for (std::size_t i = 0; i < key.size(); ++i) {
            if (key[i] >= 'A' && key[i] <= 'Z') {
                key[i] = static_cast<char>(key[i] + 32);
            }
        }
        if (key == "host" || key == "server" || key == "addr") {
            options.host = value;
        } else if (key == "port") {
            options.port = std::atoi(value.c_str());
        } else if (key == "dbname" || key == "database" || key == "db") {
            options.database = value;
        } else if (key == "charset") {
            options.charset = value;
        } else if (key == "user" || key == "uid") {
            options.user = value;
        } else if (key == "password" || key == "pwd") {
            options.password = value;
        } else if (key == "timeout" || key == "connect_timeout") {
            options.connectTimeout = std::atoi(value.c_str());
        } else {
            if (!options.dsn.empty()) options.dsn += ";";
            options.dsn += key + "=" + value;
        }
    }
    return true;
}

bool isDbDriverAvailable(const std::string& driver) {
    std::string name = driver;
    for (std::size_t i = 0; i < name.size(); ++i) {
        if (name[i] >= 'A' && name[i] <= 'Z') {
            name[i] = static_cast<char>(name[i] + 32);
        }
    }
    if (name == "sqlite") return true;
#ifdef APEX3_WITH_MARIADB
    if (name == "mysql" || name == "mariadb") return true;
#endif
#ifndef APEX3_NO_ODBC
    if (name == "odbc") return true;
#endif
    return false;
}

std::vector<std::string> availableDbDrivers() {
    std::vector<std::string> out;
    out.push_back("sqlite");
#ifdef APEX3_WITH_MARIADB
    out.push_back("mysql");
#endif
#ifndef APEX3_NO_ODBC
    out.push_back("odbc");
#endif
    return out;
}

std::unique_ptr<DbConn> createDbConn(const std::string& driver,
                                     std::string& errorOut) {
    std::string name = driver;
    for (std::size_t i = 0; i < name.size(); ++i) {
        if (name[i] >= 'A' && name[i] <= 'Z') {
            name[i] = static_cast<char>(name[i] + 32);
        }
    }

    if (name.empty() || name == "sqlite" || name == "sqlite3") {
        return std::unique_ptr<DbConn>(new SqliteConn());
    }
    if (name == "mysql" || name == "mariadb") {
#ifdef APEX3_WITH_MARIADB
        return std::unique_ptr<DbConn>(new MysqlConn());
#else
        errorOut =
            "driver 'mysql' is not available in this build "
            "(rebuild with APEX3_WITH_MARIADB, or use driver=\"odbc\")";
        return std::unique_ptr<DbConn>();
#endif
    }
    if (name == "odbc") {
#ifndef APEX3_NO_ODBC
        return std::unique_ptr<DbConn>(new OdbcConn());
#else
        errorOut = "driver 'odbc' is not available in this build";
        return std::unique_ptr<DbConn>();
#endif
    }

    errorOut = "unknown database driver '" + driver + "' (available:";
    std::vector<std::string> names = availableDbDrivers();
    for (std::size_t i = 0; i < names.size(); ++i) {
        errorOut += " " + names[i];
    }
    errorOut += ")";
    return std::unique_ptr<DbConn>();
}

} // namespace apex3
