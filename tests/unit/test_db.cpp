#include "test_framework.h"

#include <memory>
#include <string>
#include <vector>

#include "common/Db.h"
#include "common/SqliteConn.h"
#include "common/Fs.h"

using namespace apex3;

namespace {

// Opens an in-memory SQLite connection through the driver factory.
std::unique_ptr<DbConn> openMemory(std::string& error) {
    std::unique_ptr<DbConn> conn = createDbConn("sqlite", error);
    if (!conn) return conn;
    DbOptions options;
    options.driver = "sqlite";
    options.path = ":memory:";
    if (!conn->open(options, &error)) return std::unique_ptr<DbConn>();
    return conn;
}

} // namespace

// ------------------------------------------------------------------- factory

APX_TEST(db_factory_creates_known_drivers) {
    std::string error;
    std::unique_ptr<DbConn> sqlite = createDbConn("sqlite", error);
    APX_CHECK(sqlite.get() != NULL);
    APX_CHECK_EQ(std::string(sqlite->driver()), std::string("sqlite"));
    APX_CHECK(!sqlite->isOpen());

    // Aliases accepted.
    APX_CHECK(createDbConn("sqlite3", error).get() != NULL);
    APX_CHECK(createDbConn("SQLITE", error).get() != NULL);
    APX_CHECK_EQ(std::string(createDbConn("SQLITE", error)->driver()),
                 std::string("sqlite"));

    APX_CHECK(isDbDriverAvailable("sqlite"));
    std::vector<std::string> drivers = availableDbDrivers();
    APX_CHECK(!drivers.empty());
    APX_CHECK_EQ(drivers[0], std::string("sqlite"));
}

APX_TEST(db_factory_unknown_driver_reports_available_list) {
    std::string error;
    std::unique_ptr<DbConn> conn = createDbConn("oracle", error);
    APX_CHECK(conn.get() == NULL);
    APX_CHECK(!error.empty());
    APX_CHECK(error.find("unknown database driver") != std::string::npos);
    APX_CHECK(error.find("oracle") != std::string::npos);
    APX_CHECK(error.find("sqlite") != std::string::npos); // hints the fix
    APX_CHECK(!isDbDriverAvailable("oracle"));
}

APX_TEST(db_factory_optional_mysql_driver) {
    // The native MariaDB driver is optional. Whatever the build contains, the
    // factory must answer consistently with isDbDriverAvailable().
    std::string error;
    std::unique_ptr<DbConn> mysql = createDbConn("mysql", error);
    if (isDbDriverAvailable("mysql")) {
        APX_CHECK(mysql.get() != NULL);
        APX_CHECK_EQ(std::string(mysql->driver()), std::string("mysql"));
    } else {
        APX_CHECK(mysql.get() == NULL);
        APX_CHECK(error.find("mysql") != std::string::npos);
        APX_CHECK(error.find("odbc") != std::string::npos); // suggests a way
    }
}

// ---------------------------------------------------------------------- DSN

APX_TEST(db_dsn_sqlite_paths) {
    DbOptions options;
    std::string error;

    APX_CHECK(parseDbDsn("sqlite:./data/app.db", options, error));
    APX_CHECK_EQ(options.driver, std::string("sqlite"));
    APX_CHECK_EQ(options.path, std::string("./data/app.db"));

    // A bare path is the common local shorthand.
    DbOptions bare;
    APX_CHECK(parseDbDsn("./app.db", bare, error));
    APX_CHECK_EQ(bare.driver, std::string("sqlite"));
    APX_CHECK_EQ(bare.path, std::string("./app.db"));

    // Nothing after the prefix => in-memory database.
    DbOptions memory;
    APX_CHECK(parseDbDsn("sqlite:", memory, error));
    APX_CHECK_EQ(memory.path, std::string(":memory:"));

    APX_CHECK(!parseDbDsn("", options, error));
    APX_CHECK(!error.empty());
}

APX_TEST(db_dsn_mysql_key_value_pairs) {
    DbOptions options;
    std::string error;
    APX_CHECK(parseDbDsn(
        "mysql:host=db.internal;port=3307;dbname=reports;charset=utf8;"
        "connect_timeout=9;custom=x",
        options, error));
    APX_CHECK_EQ(options.driver, std::string("mysql"));
    APX_CHECK_EQ(options.host, std::string("db.internal"));
    APX_CHECK_EQ(options.port, 3307);
    APX_CHECK_EQ(options.database, std::string("reports"));
    APX_CHECK_EQ(options.charset, std::string("utf8"));
    APX_CHECK_EQ(options.connectTimeout, 9);
    // Unknown keys survive for the driver to use.
    APX_CHECK_EQ(options.dsn, std::string("custom=x"));

    // Case-insensitive keys and MARIADB alias.
    DbOptions upper;
    APX_CHECK(parseDbDsn("MariaDB:Host=H;DBNAME=d", upper, error));
    APX_CHECK_EQ(upper.driver, std::string("mariadb"));
    APX_CHECK_EQ(upper.host, std::string("H"));
    APX_CHECK_EQ(upper.database, std::string("d"));

    // Defaults for a bare server name.
    DbOptions plain;
    APX_CHECK(parseDbDsn("mysql:host=localhost", plain, error));
    APX_CHECK_EQ(plain.port, 0);          // driver default (3306)
    APX_CHECK_EQ(plain.charset, std::string("utf8mb4"));
}

APX_TEST(db_dsn_odbc_keeps_raw_string) {
    DbOptions options;
    std::string error;
    std::string dsn =
        "odbc:Driver={MariaDB ODBC 3.1 Driver};Server=wh;Database=stock;";
    APX_CHECK(parseDbDsn(dsn, options, error));
    APX_CHECK_EQ(options.driver, std::string("odbc"));
    APX_CHECK_EQ(options.dsn,
                 std::string("Driver={MariaDB ODBC 3.1 Driver};Server=wh;Database=stock;"));

    DbOptions oledb;
    APX_CHECK(parseDbDsn("oledb:Provider=SQLOLEDB;", oledb, error));
    APX_CHECK_EQ(oledb.driver, std::string("oledb"));
}

// ------------------------------------------------------------ sqlite driver

APX_TEST(db_sqlite_exec_and_query) {
    std::string error;
    std::unique_ptr<DbConn> conn = openMemory(error);
    APX_CHECK(conn.get() != NULL);
    APX_CHECK(conn->isOpen());

    APX_CHECK(conn->exec("CREATE TABLE t (id INTEGER PRIMARY KEY, name TEXT)",
                         &error));
    APX_CHECK(conn->exec("INSERT INTO t (name) VALUES ('a'),('b')", &error));
    APX_CHECK_EQ(conn->changes(), 2);

    DbResult result;
    APX_CHECK(conn->queryPrepared("SELECT id, name FROM t ORDER BY id", {},
                                  result, error));
    APX_CHECK_EQ(result.header.size(), static_cast<std::size_t>(2));
    APX_CHECK_EQ(result.header[0], std::string("id"));
    APX_CHECK_EQ(result.header[1], std::string("name"));
    APX_CHECK_EQ(result.rows.size(), static_cast<std::size_t>(2));
    APX_CHECK_EQ(result.rows[0].values[1], std::string("a"));
    APX_CHECK_EQ(result.rows[1].values[1], std::string("b"));

    // Empty query set: header only, still a success.
    DbResult none;
    APX_CHECK(conn->queryPrepared("SELECT id FROM t WHERE 0 = 1", {}, none,
                                  error));
    APX_CHECK_EQ(none.header.size(), static_cast<std::size_t>(1));
    APX_CHECK_EQ(none.rows.size(), static_cast<std::size_t>(0));

    // Syntax errors surface the SQLite message.
    DbResult bad;
    APX_CHECK(!conn->queryPrepared("SELECT FROM", {}, bad, error));
    APX_CHECK(!error.empty());

    APX_CHECK(conn->close());
    APX_CHECK(!conn->isOpen());
    // Everything after close() fails loudly instead of crashing.
    APX_CHECK(!conn->exec("SELECT 1", &error));
    APX_CHECK_EQ(error, std::string("connection closed"));
}

APX_TEST(db_sqlite_prepared_parameters) {
    std::string error;
    std::unique_ptr<DbConn> conn = openMemory(error);
    APX_CHECK(conn.get() != NULL);
    APX_CHECK(conn->exec("CREATE TABLE t (i INTEGER, f REAL, s TEXT, n)",
                         &error));

    std::vector<DbParam> params;
    params.push_back(DbParam::makeInt(7));
    params.push_back(DbParam::makeFloat(1.5));
    params.push_back(DbParam::makeText("txt"));
    params.push_back(DbParam::makeNull());
    APX_CHECK(conn->execPrepared(
        "INSERT INTO t (i, f, s, n) VALUES (?, ?, ?, ?)", params, &error));

    DbResult result;
    APX_CHECK(conn->queryPrepared(
        "SELECT i, f, s, n FROM t WHERE i = ?", {DbParam::makeInt(7)},
        result, error));
    APX_CHECK_EQ(result.rows.size(), static_cast<std::size_t>(1));
    APX_CHECK_EQ(result.rows[0].values[0], std::string("7"));
    APX_CHECK_EQ(result.rows[0].values[1], std::string("1.5"));
    APX_CHECK_EQ(result.rows[0].values[2], std::string("txt"));
    APX_CHECK_EQ(result.rows[0].values[3], std::string("null"));

    // SQL injection through a parameter is just data, never code.
    std::string evil = "x'); DROP TABLE t; --";
    std::vector<DbParam> injected;
    injected.push_back(DbParam::makeText(evil));
    APX_CHECK(conn->execPrepared("INSERT INTO t (s) VALUES (?)", injected,
                                 &error));
    DbResult stillThere;
    APX_CHECK(conn->queryPrepared("SELECT s FROM t WHERE s = ?",
                                  {DbParam::makeText(evil)}, stillThere,
                                  error));
    APX_CHECK_EQ(stillThere.rows.size(), static_cast<std::size_t>(1));
    APX_CHECK_EQ(stillThere.rows[0].values[0], evil);
    // The table survived.
    DbResult tables;
    APX_CHECK(conn->queryPrepared(
        "SELECT name FROM sqlite_master WHERE type = 'table' AND name = 't'",
        {}, tables, error));
    APX_CHECK_EQ(tables.rows.size(), static_cast<std::size_t>(1));
}

APX_TEST(db_sqlite_rejects_ambiguous_sql) {
    std::string error;
    std::unique_ptr<DbConn> conn = openMemory(error);
    APX_CHECK(conn.get() != NULL);

    // Parameterized SQL must stay a single statement: a trailing INSERT can
    // never be silently dropped.
    APX_CHECK(!conn->execPrepared("SELECT 1; INSERT INTO t VALUES (1)",
                                  {DbParam::makeInt(1)}, &error));
    APX_CHECK(error.find("single statement") != std::string::npos);

    // Placeholder count must match exactly (a missing value must not bind as
    // NULL by accident).
    APX_CHECK(!conn->execPrepared("SELECT ?, ?", {DbParam::makeInt(1)}, &error));
    APX_CHECK(error.find("expects 2 parameter(s), got 1") != std::string::npos);
    APX_CHECK(!conn->execPrepared("SELECT ?", {}, &error));
    DbResult mismatch;
    APX_CHECK(!conn->queryPrepared("SELECT ?, ?", {DbParam::makeInt(1)},
                                   mismatch, error));

    // Empty / comment-only SQL is a successful no-op only when no params.
    DbResult empty;
    APX_CHECK(conn->queryPrepared("-- nothing here", {}, empty, error));
    APX_CHECK(conn->queryPrepared("", {}, empty, error));
}

APX_TEST(db_sqlite_open_file_and_metadata) {
    std::string dir = "apex3_test_db_meta";
    fs::createDirectories(dir);
    std::string path = fs::join(dir, "meta.db");

    std::string error;
    std::unique_ptr<DbConn> conn = createDbConn("sqlite", error);
    APX_CHECK(conn.get() != NULL);
    DbOptions options;
    options.driver = "sqlite";
    options.path = path;
    APX_CHECK(conn->open(options, &error));
    APX_CHECK(conn->isOpen());
    APX_CHECK(conn->exec("CREATE TABLE t (id INTEGER PRIMARY KEY)", &error));
    APX_CHECK(conn->exec("INSERT INTO t DEFAULT VALUES", &error));
    APX_CHECK_EQ(conn->lastInsertId(), 1);

    // version() reports the embedded SQLite build.
    std::string version = conn->version();
    APX_CHECK(version.size() >= 5);
    APX_CHECK(version[0] >= '0' && version[0] <= '9');

    APX_CHECK(conn->close());
    APX_CHECK(fs::isFile(path));
    fs::removeDirectoryRecursive(dir);
}

APX_TEST(db_sqlite_compatible_with_classic_class) {
    // SqliteConn still works as the classic standalone type (the sqlite
    // namespace and the db namespace share the same implementation).
    SqliteConn conn;
    std::string error;
    APX_CHECK(conn.open(":memory:", &error));
    APX_CHECK(conn.isOpen());
    APX_CHECK(conn.exec("CREATE TABLE t (x)", &error));
    APX_CHECK(conn.exec("INSERT INTO t VALUES (42)", &error));
    APX_CHECK_EQ(conn.changes(), 1);
    APX_CHECK_EQ(conn.lastInsertId(), 1);
    APX_CHECK(!conn.getVersion().empty());

    std::vector<SqliteParam> params;
    params.push_back(SqliteParam::makeInt(42));
    SqliteConn::QueryResult result;
    APX_CHECK(conn.queryPrepared("SELECT x FROM t WHERE x = ?", params, result,
                                 error));
    APX_CHECK_EQ(result.rows.size(), static_cast<std::size_t>(1));

    // The DbConn interface routes to the same implementation.
    DbConn* asInterface = &conn;
    APX_CHECK_EQ(std::string(asInterface->driver()), std::string("sqlite"));
    APX_CHECK(asInterface->isOpen());
}
