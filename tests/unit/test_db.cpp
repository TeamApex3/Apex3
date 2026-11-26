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

// Same as openMemory but owned by a shared_ptr, for pool tests.
std::shared_ptr<DbConn> openMemoryShared(std::string& error) {
    std::unique_ptr<DbConn> conn = openMemory(error);
    return std::shared_ptr<DbConn>(conn.release());
}

} // namespace

APX_TEST(db_usable_drivers_reflect_installed_drivers) {
    std::vector<std::string> usable = usableDbDrivers();
    std::vector<std::string> known = availableDbDrivers();
    APX_CHECK(!usable.empty());
    APX_CHECK_EQ(usable[0], std::string("sqlite")); // always present

    for (std::size_t i = 0; i < usable.size(); ++i) {
        bool listed = false;
        for (std::size_t j = 0; j < known.size(); ++j) {
            if (known[j] == usable[i]) listed = true;
        }
        APX_CHECK(listed); // never invent a driver name
        for (std::size_t j = 0; j < i; ++j) {
            APX_CHECK(usable[j] != usable[i]); // no duplicates
        }
    }
}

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
    std::unique_ptr<DbConn> conn = createDbConn("bogusdb", error);
    APX_CHECK(conn.get() == NULL);
    APX_CHECK(!error.empty());
    APX_CHECK(error.find("unknown database driver") != std::string::npos);
    APX_CHECK(error.find("bogusdb") != std::string::npos);
    APX_CHECK(error.find("sqlite") != std::string::npos); // hints the fix
    APX_CHECK(!isDbDriverAvailable("bogusdb"));
}

APX_TEST(db_factory_optional_mysql_driver) {
    // The native MariaDB driver is optional; without it the machine's ODBC
    // driver manager is used instead. If neither exists, the error explains it.
    std::string error;
    std::unique_ptr<DbConn> mysql = createDbConn("mysql", error);
    if (!isDbDriverAvailable("mysql")) {
        APX_CHECK(mysql.get() == NULL);
        APX_CHECK(error.find("mysql") != std::string::npos);
        APX_CHECK(error.find("ODBC") != std::string::npos);
        return;
    }
    APX_CHECK(mysql.get() != NULL);
    std::string name(mysql->driver());
    APX_CHECK(name == "mysql" || name == "odbc");
}

APX_TEST(db_factory_resolves_pdo_aliases_to_system_drivers) {
    APX_CHECK_EQ(resolveDbDriver("SQLite3"), std::string("sqlite"));
    APX_CHECK_EQ(resolveDbDriver("PostgreSql"), std::string("odbc"));
    APX_CHECK_EQ(resolveDbDriver("SQLSRV"), std::string("odbc"));
    APX_CHECK(resolveDbDriver("bogusdb").empty());

    std::string error;
    const bool odbc = isDbDriverAvailable("odbc");
    const char* aliases[] = {"postgres", "pgsql", "postgresql", "sqlsrv",
                             "mssql",    "oracle", "ora",        "db2",
                             "oledb",    "access", "firebird"};
    for (std::size_t i = 0; i < sizeof(aliases) / sizeof(aliases[0]); ++i) {
        APX_CHECK_EQ(isDbDriverAvailable(aliases[i]), odbc);
        std::unique_ptr<DbConn> conn = createDbConn(aliases[i], error);
        if (odbc) {
            APX_CHECK(conn.get() != NULL);
            APX_CHECK_EQ(std::string(conn->driver()), std::string("odbc"));
        } else {
            APX_CHECK(conn.get() == NULL);
            APX_CHECK(error.find("ODBC") != std::string::npos);
        }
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
        "connect_timeout=9",
        options, error));
    APX_CHECK_EQ(options.driver, std::string("mysql"));
    APX_CHECK_EQ(options.host, std::string("db.internal"));
    APX_CHECK_EQ(options.port, 3307);
    APX_CHECK_EQ(options.database, std::string("reports"));
    APX_CHECK_EQ(options.charset, std::string("utf8"));
    APX_CHECK_EQ(options.connectTimeout, 9);
    // No fields leak into the ODBC connection string from a script DSN.
    APX_CHECK(options.dsn.empty());

    // Unknown keys are rejected: a dynamic DSN must not inject ODBC-only
    // attributes such as FILEDSN or Provider.
    DbOptions injected;
    APX_CHECK(!parseDbDsn(
        "mysql:host=h;FILEDSN=evil;Provider=Other", injected, error));
    APX_CHECK(error.find("unknown DSN key 'filedsn'") != std::string::npos);
    APX_CHECK(injected.dsn.empty());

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

APX_TEST(db_error_masks_password) {
    APX_CHECK_EQ(maskDbSecret("connect failed for Pwd=s3cr3t;", "s3cr3t"),
                 std::string("connect failed for Pwd=***;"));
    APX_CHECK_EQ(maskDbSecret("nothing secret here", "s3cr3t"),
                 std::string("nothing secret here"));
}

APX_TEST(db_odbc_driver_candidate_discovery) {
    // Built-in names come first, installed drivers are appended as fallbacks.
    std::vector<std::string> pg = odbcDriverCandidates("postgres", "");
    APX_CHECK(!pg.empty());
    APX_CHECK_EQ(pg[0], std::string("PostgreSQL Unicode"));

    // An explicit override is authoritative: exactly one attempt.
    std::vector<std::string> chosen =
        odbcDriverCandidates("postgres", "My Custom Driver");
    APX_CHECK_EQ(chosen.size(), static_cast<std::size_t>(1));
    APX_CHECK_EQ(chosen[0], std::string("My Custom Driver"));

    // Any SQL Server driver actually installed must appear among candidates,
    // even when its version differs from the built-in guesses (vacuously true
    // on machines without ODBC drivers).
    std::vector<std::string> installed = installedOdbcDrivers();
    for (std::size_t i = 0; i < installed.size(); ++i) {
        std::string lower = installed[i];
        for (std::size_t k = 0; k < lower.size(); ++k) {
            if (lower[k] >= 'A' && lower[k] <= 'Z') {
                lower[k] = static_cast<char>(lower[k] + 32);
            }
        }
        if (lower.find("sql server") == std::string::npos) continue;
        bool found = false;
        std::vector<std::string> ms = odbcDriverCandidates("sqlsrv", "");
        for (std::size_t j = 0; j < ms.size(); ++j) {
            if (ms[j] == installed[i]) found = true;
        }
        APX_CHECK(found);
    }
}

APX_TEST(db_dsn_braced_values_keep_semicolons) {
    std::string error;
    DbOptions options;
    // Braces are ODBC's quoting mechanism: ';' stays inside the value instead
    // of being read as another DSN attribute.
    APX_CHECK(parseDbDsn(
        "mysql:host=h;pwd={p;a};dbname=d;odbc_driver={My; Driver}",
        options, error));
    APX_CHECK_EQ(options.password, std::string("p;a"));
    APX_CHECK_EQ(options.database, std::string("d"));
    APX_CHECK_EQ(options.odbcDriver, std::string("My; Driver"));

    DbOptions escaped;
    APX_CHECK(parseDbDsn("mysql:host=h;pwd={a}}b}", escaped, error));
    APX_CHECK_EQ(escaped.password, std::string("a}b"));
}

APX_TEST(db_dsn_pdo_prefixes_select_system_odbc_driver) {
    std::string error;

    DbOptions pg;
    APX_CHECK(parseDbDsn("postgres:host=h;dbname=d;user=u", pg, error));
    APX_CHECK_EQ(pg.driver, std::string("postgres"));
    APX_CHECK_EQ(pg.odbcDriver, std::string("PostgreSQL Unicode"));
    APX_CHECK_EQ(pg.host, std::string("h"));
    APX_CHECK_EQ(pg.database, std::string("d"));
    APX_CHECK_EQ(pg.user, std::string("u"));

    // Explicit override wins over the built-in default.
    DbOptions ms;
    APX_CHECK(parseDbDsn(
        "sqlsrv:server=s;dbname=d;odbc_driver=ODBC Driver 18 for SQL Server",
        ms, error));
    APX_CHECK_EQ(ms.odbcDriver, std::string("ODBC Driver 18 for SQL Server"));
    APX_CHECK(ms.dsn.find("odbc_driver") == std::string::npos);

    // A raw odbc: connection string stays verbatim and needs no hint.
    DbOptions raw;
    APX_CHECK(parseDbDsn("odbc:Driver={X};Server=s", raw, error));
    APX_CHECK(raw.odbcDriver.empty());
    APX_CHECK_EQ(raw.dsn, std::string("Driver={X};Server=s"));

    // MySQL gets a hint too, for the case where native libmariadb is absent.
    DbOptions my;
    APX_CHECK(parseDbDsn("mysql:host=h;dbname=d", my, error));
    APX_CHECK_EQ(my.odbcDriver, std::string("MariaDB ODBC 3.1 Driver"));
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

APX_TEST(db_typed_results_distinguish_null_and_text) {
    std::string error;
    std::unique_ptr<DbConn> conn = createDbConn("sqlite", error);
    APX_CHECK(conn.get() != NULL);
    DbOptions options;
    options.driver = "sqlite";
    APX_CHECK(conn->open(options, &error));
    APX_CHECK(conn->exec(
        "CREATE TABLE t (a INTEGER, b REAL, c TEXT, d TEXT, e BLOB)", &error));
    APX_CHECK(conn->exec("INSERT INTO t VALUES (42, 1.5, 'null', NULL, X'4142')",
                         &error));

    // Default shape is untouched: everything is text, SQL NULL spells "null".
    DbResult legacy;
    APX_CHECK(conn->queryPrepared("SELECT a,b,c,d FROM t", {}, legacy, error));
    APX_CHECK(legacy.rows.size() == 1);
    APX_CHECK(legacy.rows[0].typed.empty());
    APX_CHECK_EQ(legacy.rows[0].values[0], std::string("42"));
    APX_CHECK_EQ(legacy.rows[0].values[2], std::string("null"));
    APX_CHECK_EQ(legacy.rows[0].values[3], std::string("null"));

    // Opt-in shape keeps the tag: NULL is not the text "null".
    DbResult typed;
    APX_CHECK(conn->queryPrepared("SELECT a,b,c,d,e FROM t", {}, typed, error,
                                  true));
    APX_CHECK(typed.rows.size() == 1);
    APX_CHECK_EQ(typed.rows[0].typed.size(), static_cast<std::size_t>(5));
    APX_CHECK(typed.rows[0].typed[0].kind == DbValue::Int);
    APX_CHECK_EQ(typed.rows[0].typed[0].i, 42);
    APX_CHECK(typed.rows[0].typed[1].kind == DbValue::Float);
    APX_CHECK(typed.rows[0].typed[2].kind == DbValue::Text);
    APX_CHECK_EQ(typed.rows[0].typed[2].text, std::string("null"));
    APX_CHECK(typed.rows[0].typed[3].kind == DbValue::Null);
    APX_CHECK(typed.rows[0].typed[4].kind == DbValue::Blob);
    APX_CHECK_EQ(typed.rows[0].typed[4].text, std::string("AB"));
}

APX_TEST(db_pool_key_is_stable_and_secret_free) {
    DbOptions options;
    options.driver = "sqlite";
    options.path = "apex3_pool_key.db";
    options.password = "s3cr3t";

    const std::string key1 = dbPoolKey("main", options);
    const std::string key2 = dbPoolKey("main", options);
    APX_CHECK_EQ(key1, key2);
    APX_CHECK(key1.find("s3cr3t") == std::string::npos);
    APX_CHECK(key1.find("main") == std::string::npos); // hashed, not the name
    APX_CHECK(key1.size() == 64); // sha256 hex

    options.password = "different";
    APX_CHECK(dbPoolKey("main", options) != key1);
    options.password = "s3cr3t";
    options.path = "other.db";
    APX_CHECK(dbPoolKey("main", options) != key1);
}

APX_TEST(db_pool_max_idle_and_clear) {
    DbPool& pool = DbPool::instance();
    pool.clear();

    DbPool::Settings settings;
    settings.enabled = true;
    settings.maxIdle = 1;
    settings.healthCheck = false;
    pool.configure(settings);

    std::string error;
    std::shared_ptr<DbConn> a = openMemoryShared(error);
    std::shared_ptr<DbConn> b = openMemoryShared(error);
    APX_CHECK(a.get() != NULL);
    APX_CHECK(b.get() != NULL);

    const std::string key = dbPoolKey("pool-test", DbOptions());
    pool.release(key, a);
    pool.release(key, b);
    // maxIdle=1: the second connection is closed instead of retained.
    APX_CHECK_EQ(pool.idleCount(), static_cast<std::size_t>(1));

    pool.clear();
    APX_CHECK_EQ(pool.idleCount(), static_cast<std::size_t>(0));

    // Restore defaults so this test does not affect later ones.
    DbPool::Settings defaults;
    pool.configure(defaults);
}

APX_TEST(db_sqlite_savepoints_nested_and_rollback) {
    std::string error;
    std::unique_ptr<DbConn> conn = openMemory(error);
    APX_CHECK(conn.get() != NULL);
    APX_CHECK(conn->exec("CREATE TABLE t (v INTEGER)", &error));
    APX_CHECK(conn->exec("INSERT INTO t VALUES (1)", &error));

    APX_CHECK(conn->savepoint("outer", &error));
    APX_CHECK(conn->exec("INSERT INTO t VALUES (2)", &error));
    APX_CHECK(conn->savepoint("inner", &error));
    APX_CHECK(conn->exec("INSERT INTO t VALUES (3)", &error));

    // Rolling back to `inner` discards row 3 but keeps row 2.
    APX_CHECK(conn->rollbackTo("inner", &error));
    APX_CHECK(conn->releaseSavepoint("inner", &error));
    DbResult r;
    APX_CHECK(conn->queryPrepared("SELECT COUNT(*) FROM t", {}, r, error));
    APX_CHECK_EQ(r.rows[0].values[0], std::string("2"));

    // Releasing `outer` commits row 2.
    APX_CHECK(conn->releaseSavepoint("outer", &error));
    APX_CHECK(conn->queryPrepared("SELECT COUNT(*) FROM t", {}, r, error));
    APX_CHECK_EQ(r.rows[0].values[0], std::string("2"));

    // Injection attempt is rejected before any SQL runs.
    std::string bad = "x; DROP TABLE t";
    APX_CHECK(!conn->savepoint(bad, &error));
    APX_CHECK(error.find("invalid savepoint name") != std::string::npos);
    APX_CHECK(conn->queryPrepared("SELECT COUNT(*) FROM t", {}, r, error));
    APX_CHECK_EQ(r.rows[0].values[0], std::string("2"));
}

APX_TEST(db_pool_stats_counters) {
    DbPool& pool = DbPool::instance();
    DbPool::Settings defaults;
    pool.configure(defaults);
    pool.clear();

    DbPool::Stats before = pool.stats();
    std::string error;
    std::shared_ptr<DbConn> conn = openMemoryShared(error);
    APX_CHECK(conn.get() != NULL);
    // The shared helper opens directly (not via pool), so noteOpened is called
    // explicitly here to emulate a pooled checkout.
    pool.noteOpened();
    DbPool::Stats afterOpen = pool.stats();
    APX_CHECK(afterOpen.opened == before.opened + 1);

    const std::string key = dbPoolKey("stats-test", DbOptions());
    pool.release(key, conn);
    DbPool::Stats afterRelease = pool.stats();
    APX_CHECK(afterRelease.idle == before.idle + 1);

    std::shared_ptr<DbConn> acquired = pool.acquire(key);
    APX_CHECK(acquired.get() != NULL);
    DbPool::Stats afterReuse = pool.stats();
    APX_CHECK(afterReuse.reused == before.reused + 1);
    APX_CHECK(afterReuse.idle == before.idle);

    pool.release(key, acquired);
    pool.clear();
    pool.configure(defaults);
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
