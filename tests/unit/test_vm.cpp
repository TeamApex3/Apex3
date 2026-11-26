#include "test_framework.h"

#include <cstdio>
#include <sstream>
#include <string>
#include <vector>

#include "common/ApiNames.h"
#include "common/Db.h"
#include "common/Diagnostics.h"
#include "common/Fs.h"
#include "common/Source.h"
#include "config/Config.h"
#include "interp/Interpreter.h"
#include "interp/Renderer.h"
#include "lexer/Lexer.h"
#include "parser/Parser.h"
#include "template/TemplateScanner.h"
#include "vm/Vm.h"

using namespace apex3;

namespace {

void runProgram(Interpreter* interpreter, Vm* vm, const Source& source,
                Diagnostics& diagnostics) {
    Lexer lexer(source, Span(0, static_cast<int>(source.size())), diagnostics);
    Parser parser(source, diagnostics, lexer.tokenize());
    std::vector<StmtPtr> program = parser.parseProgram();
    for (std::size_t i = 0; i < program.size(); ++i) {
        if (interpreter) interpreter->executeStatement(program[i].get());
        else vm->executeStatement(program[i].get());
    }
}

std::string runTree(const std::string& code, Diagnostics& diagnostics,
                    const ImportResolver& resolver = ImportResolver()) {
    Source source("mem.apex3", code);
    std::ostringstream out;
    Interpreter interpreter(source, diagnostics, out, resolver);
    runProgram(&interpreter, NULL, source, diagnostics);
    return out.str();
}

std::string runVm(const std::string& code, Diagnostics& diagnostics,
                  const ImportResolver& resolver = ImportResolver()) {
    Source source("mem.apex3", code);
    std::ostringstream out;
    Vm vm(source, diagnostics, out, resolver);
    runProgram(NULL, &vm, source, diagnostics);
    return out.str();
}

std::string runTreeWithRequest(const std::string& code,
                               const RequestData& request) {
    Source source("mem.apex3", code);
    Diagnostics diagnostics;
    std::ostringstream out;
    Interpreter interpreter(source, diagnostics, out, ImportResolver(), &request);
    runProgram(&interpreter, NULL, source, diagnostics);
    return out.str();
}

std::string runVmWithRequest(const std::string& code,
                             const RequestData& request) {
    Source source("mem.apex3", code);
    Diagnostics diagnostics;
    std::ostringstream out;
    Vm vm(source, diagnostics, out, ImportResolver(), &request);
    runProgram(NULL, &vm, source, diagnostics);
    return out.str();
}

void checkProgramWithRequest(const std::string& code,
                             const std::string& expected,
                             const RequestData& request) {
    std::string treeOut = runTreeWithRequest(code, request);
    std::string vmOut = runVmWithRequest(code, request);
    if (treeOut != expected) {
        apxtest::fail("tree output: expected='" + expected + "' got='" +
                          treeOut + "' code=" + code,
                      __FILE__, __LINE__);
    }
    if (vmOut != expected) {
        apxtest::fail("vm output: expected='" + expected + "' got='" + vmOut +
                          "' code=" + code,
                      __FILE__, __LINE__);
    }
}

// Both engines must produce the exact expected text with no diagnostics.
void checkProgram(const std::string& code, const std::string& expected) {
    Diagnostics treeDiag;
    Diagnostics vmDiag;
    std::string treeOut = runTree(code, treeDiag);
    std::string vmOut = runVm(code, vmDiag);
    if (treeOut != expected) {
        apxtest::fail("tree output: expected='" + expected + "' got='" +
                          treeOut + "' code=" + code,
                      __FILE__, __LINE__);
    }
    if (vmOut != expected) {
        apxtest::fail("vm output: expected='" + expected + "' got='" + vmOut +
                          "' code=" + code,
                      __FILE__, __LINE__);
    }
    if (treeDiag.count() != 0 || vmDiag.count() != 0) {
        apxtest::fail("unexpected diagnostics for code=" + code, __FILE__,
                      __LINE__);
    }
}

void checkParity(const std::string& code,
                 const ImportResolver& resolver = ImportResolver(),
                 const std::string& resetFile = std::string()) {
    Diagnostics treeDiag;
    Diagnostics vmDiag;
    // Tests that touch the filesystem (database files, imported modules) start
    // from the same state for each engine so the comparison is meaningful.
    if (!resetFile.empty()) std::remove(resetFile.c_str());
    std::string treeOut = runTree(code, treeDiag, resolver);
    if (!resetFile.empty()) std::remove(resetFile.c_str());
    std::string vmOut = runVm(code, vmDiag, resolver);
    if (treeOut != vmOut) {
        apxtest::fail("parity output: tree='" + treeOut + "' vm='" + vmOut +
                          "' code=" + code,
                      __FILE__, __LINE__);
    }
    if (treeDiag.count() != vmDiag.count()) {
        apxtest::fail(
            "parity diagnostic count: tree=" + std::to_string(treeDiag.count()) +
                " vm=" + std::to_string(vmDiag.count()) + " code=" + code,
            __FILE__, __LINE__);
    }
    for (std::size_t i = 0; i < treeDiag.count() && i < vmDiag.count(); ++i) {
        if (treeDiag.items()[i].message != vmDiag.items()[i].message) {
            apxtest::fail("parity message: tree='" + treeDiag.items()[i].message +
                              "' vm='" + vmDiag.items()[i].message +
                              "' code=" + code,
                          __FILE__, __LINE__);
        }
    }
}

} // namespace

APX_TEST(vm_parity_basics) {
    checkParity("io.write(1 + 2 * 3);");
    checkParity("io.write(\"n=\" + 5);");
    checkParity("io.write(1 / 2);");
    checkParity("io.write(6 / 3);");
    checkParity("io.write(7 % 3);");
    checkParity("io.write(-3 + 1);");
    checkParity("io.write(1 < 2 && 3 >= 3);");
    checkParity("io.write(0 || \"fallback\");");
    checkParity("io.write(1 && 0);");
    checkParity("io.write(1 == \"1\");");
    checkParity("io.write(nil == nil);");
    checkParity("io.write(\"abc\" < \"abd\");");
    checkParity("io.write(1 + 0.5);");
}

APX_TEST(vm_parity_sqlite) {
    // DROP TABLE IF EXISTS keeps both engine runs deterministic: the tree run
    // creates the table, the VM run drops and recreates it.
    checkParity(
        "let db = sql.open(\"apex3_sqlite_parity.db\");"
        "sql.exec(db, \"DROP TABLE IF EXISTS people\");"
        "sql.exec(db, \"CREATE TABLE people (id INTEGER, name TEXT)\");"
        "sql.exec(db, \"INSERT INTO people VALUES (1, 'Ada')\");"
        "sql.exec(db, \"INSERT INTO people VALUES (2, 'Linus')\");"
        "let rows = sql.query(db, \"SELECT id, name FROM people"
        " ORDER BY id\");"
        "io.write(conv.len(rows));"
        "io.write(\" header=\"); io.write(rows[0][0]);"
        "io.write(\" r1=\"); io.write(rows[1][1]);"
        "io.write(\" r2=\"); io.write(rows[2][0]);"
        "io.write(\" hasVersion=\"); io.write(sql.version() != \"\");"
        "sql.close(db);"
        "io.write(\" closed\");");
    std::remove("apex3_sqlite_parity.db");
}

APX_TEST(vm_parity_sqlite_errors) {
    // Error messages must be byte-identical across both engines.
    std::remove("apex3_sqlite_err.db");
    checkParity(
        "let db = sql.open(\"apex3_sqlite_err.db\");"
        "sql.exec(db, \"SELEC broken\");");
    std::remove("apex3_sqlite_err.db");
    checkParity("sql.close(99);");
    checkParity("sql.open(123);");
    checkParity("let db = sql.open(\"apex3_sqlite_err.db\");"
                "sql.exec(db, 5);");
    std::remove("apex3_sqlite_err.db");
}

APX_TEST(vm_parity_sqlite_params) {
    // Parameterized exec/query, lastId/changes and transactions. DROP TABLE
    // keeps both engine runs deterministic on the shared database file.
    const char* code =
        "let db = sql.open(\"apex3_sqlite_params.db\");"
        "sql.exec(db, \"DROP TABLE IF EXISTS t\");"
        "sql.exec(db, \"CREATE TABLE t (id INTEGER PRIMARY KEY,"
        " name TEXT, score REAL)\");"
        "sql.exec(db, \"INSERT INTO t (name, score) VALUES (?, ?)\","
        " [\"Ada\", 9.5]);"
        "sql.exec(db, \"INSERT INTO t (name, score) VALUES (?, ?)\","
        " [\"Linus\", 7.25]);"
        "let rows = sql.query(db,"
        " \"SELECT name, score FROM t WHERE id = ?\", [1]);"
        "io.write(conv.len(rows)); io.write(\"|\"); io.write(rows[1][0]);"
        " io.write(\"|\"); io.write(rows[1][1]);"
        "io.write(\"|\"); io.write(sql.lastId(db));"
        "sql.exec(db, \"DELETE FROM t WHERE name = ?\", [\"Linus\"]);"
        "io.write(\"|\"); io.write(sql.changes(db));"
        "let p = sql.query(db, \"SELECT ?, ?, ?, ?\","
        " [42, 3.5, \"txt\", nil]);"
        "io.write(\"|\"); io.write(p[1][0]); io.write(\"|\"); io.write(p[1][1]);"
        " io.write(\"|\"); io.write(p[1][2]); io.write(\"|\"); io.write(p[1][3]);"
        "let b = sql.query(db, \"SELECT ?\", [true]);"
        "io.write(\"|\"); io.write(b[1][0]);"
        "sqlite.begin(db);"
        "sql.exec(db, \"INSERT INTO t (name) VALUES (?)\", [\"Tx\"]);"
        "sqlite.rollback(db);"
        "let r1 = sql.query(db,"
        " \"SELECT COUNT(*) FROM t WHERE name = 'Tx'\");"
        "io.write(\"|\"); io.write(r1[1][0]);"
        "sqlite.begin(db);"
        "sql.exec(db, \"INSERT INTO t (name) VALUES (?)\", [\"Tx\"]);"
        "sqlite.commit(db);"
        "let r2 = sql.query(db,"
        " \"SELECT COUNT(*) FROM t WHERE name = 'Tx'\");"
        "io.write(\"|\"); io.write(r2[1][0]);"
        "sql.close(db);"
        "io.write(\"|done\");";
    Diagnostics diag;
    APX_CHECK_EQ(runTree(code, diag),
                 std::string("2|Ada|9.5|2|1|42|3.5|txt|null|1|0|1|done"));
    APX_CHECK_EQ(diag.count(), static_cast<std::size_t>(0));
    checkParity(code);
    std::remove("apex3_sqlite_params.db");
}

APX_TEST(vm_parity_sqlite_param_errors) {
    // Error messages must be byte-identical across both engines.
    std::remove("apex3_sqlite_perr.db");
    const std::string open =
        "let db = sql.open(\"apex3_sqlite_perr.db\");";
    // placeholder / parameter count mismatch
    checkParity(open + "sql.exec(db, \"SELECT ?\", []);");
    checkParity(open + "sql.exec(db, \"SELECT ?, ?\", [7]);");
    // parameterized SQL must stay a single statement (trailing INSERT would
    // otherwise be silently dropped)
    checkParity(open + "sql.exec(db, \"SELECT 1; SELECT 2\", [1]);");
    // params must be an array of scalar values
    checkParity(open + "sql.exec(db, \"SELECT 1\", \"x\");");
    checkParity(open + "sql.exec(db, \"SELECT ?\", [[1]]);");
    checkParity(open + "sql.query(db, \"SELECT 1\", 5);");
    // a placeholder without a params argument is a count error, not NULL
    checkParity(open + "sql.query(db, \"SELECT ?\");");
    // arity
    checkParity("sql.exec(1);");
    checkParity("sql.query(1, \"x\", [], []);");
    // handle errors on the new members
    checkParity("sql.lastId(99);");
    checkParity("sql.changes(\"x\");");
    checkParity("sqlite.begin(99);");
    checkParity("sqlite.commit(99);");
    checkParity("sqlite.rollback(99);");
    // nested transaction reported by SQLite itself (shared by both engines)
    checkParity(open + "sqlite.begin(db); sqlite.begin(db);");
    std::remove("apex3_sqlite_perr.db");
}

APX_TEST(vm_parity_db_namespace) {
    // The PDO-style `db` namespace must behave — and fail — identically in
    // both engines. Every engine run starts from a fresh database file.
    const std::string file = "apex3_db_parity.db";
    const std::string open = "let c = db.open(\"sqlite:" + file + "\");";
    auto parity = [&](const std::string& code) {
        checkParity(code, ImportResolver(), file);
    };

    // happy path: exec, prepared params, query shape, metadata
    parity(open +
           "db.exec(c, \"CREATE TABLE t (id INTEGER PRIMARY KEY, name TEXT)\");"
           "db.exec(c, \"INSERT INTO t (name) VALUES (?)\", [\"x\"]);"
           "db.exec(c, \"INSERT INTO t (name) VALUES (?)\", [\"y\"]);"
           "let rows = db.query(c, \"SELECT id, name FROM t ORDER BY id\");"
           "io.write(conv.len(rows) + \"|\" + rows[0][1] + \"|\" + rows[1][1] +"
           " \"|\" + db.lastId(c) + \"|\" + db.changes(c) +"
           " \"|\" + db.driver(c) + \"|\" + (conv.len(db.version(c)) > 0));");
    // transactions
    parity(open +
           "db.begin(c); db.exec(c, \"INSERT INTO t (name) VALUES (?)\","
           " [\"z\"]); db.rollback(c);"
           "io.write(conv.len(db.query(c, \"SELECT id FROM t\")));"
           "db.begin(c); db.commit(c);");
    // driver inventory
    parity("io.write(conv.len(db.drivers()) > 0);");
    // The exact list is engine-neutral: only drivers installed on this machine.
    parity("let ds = db.drivers(); io.write(conv.len(ds)); "
           "for (let i = 0; i < conv.len(ds); i = i + 1) io.write(ds[i]);");

    // --- errors: messages must be byte-identical -----------------------------
    // arity
    parity("db.exec(1, \"x\", [], []);");
    parity("db.query();");
    parity("db.close();");
    // argument types
    parity("db.open(123);");
    parity("db.open(\"x\", 5);");
    parity("db.open(\"x\", \"u\", 7);");
    parity("db.driver(\"x\");");
    parity("db.version(\"x\");");
    parity("db.lastId(\"x\");");
    parity(open + "db.exec(c, 1);");
    parity("db.query(1, \"x\", [], []);");
    // unknown driver in the DSN (PDO-style prefixes resolve to system ODBC)
    parity("db.open(\"bogusdb:host=db\");");
    parity("db.open(\"postgres:host=127.0.0.1;dbname=x;connect_timeout=1\", "
           "\"u\", \"p\");");
    // DSN allow-list rejects ODBC-only attributes; passwords are masked.
    parity("db.open(\"mysql:host=h;FILEDSN=evil\");");
    parity("db.open(\"mysql:host=127.0.0.1;dbname=x;pwd=s3cr3t\", "
           "\"u\", \"p\");");
    // missing named connection (nothing declared in config.xml)
    parity("db.open();");
    parity("db.open(\"no_such_named_connection\");");
    // invalid handles
    parity("db.exec(99, \"SELECT 1\");");
    parity("db.query(99, \"SELECT 1\");");
    parity("db.driver(99);");
    parity("db.version(99);");
    parity("db.close(99);");
    parity("db.lastId(99);");
    parity("db.changes(99);");
    parity("db.begin(99);");
    parity("db.commit(99);");
    parity("db.rollback(99);");
    // parameterised SQL safety (shared by both engines)
    parity(open + "db.exec(c, \"SELECT ?\", []);");
    parity(open + "db.exec(c, \"SELECT ?, ?\", [7]);");
    parity(open + "db.exec(c, \"SELECT 1; SELECT 2\", [1]);");
    parity(open + "db.exec(c, \"SELECT 1\", \"x\");");
    parity(open + "db.exec(c, \"SELECT ?\", [[1]]);");
    parity(open + "db.query(c, \"SELECT 1\", 5);");
    parity(open + "db.query(c, \"SELECT ?\");");
    // typed opt-in: shorthand string and invalid option types
    parity(open + "db.query(c, \"SELECT 1\", [], \"typed\");");
    parity(open + "db.query(c, \"SELECT 1\", [], 5);");
    parity(open + "db.begin(c); db.begin(c);");
    // a closed handle stops working instead of crashing
    parity(open + "db.close(c); db.close(c); db.query(c, \"SELECT 1\");");

    std::remove(file.c_str());
}

APX_TEST(vm_typed_query_results_exact) {
    const std::string file = "apex3_db_typed.db";
    const std::string code =
        "let c = db.open(\"sqlite:" + file + "\");"
        "db.exec(c, \"DROP TABLE IF EXISTS t\");"
        "db.exec(c, \"CREATE TABLE t (a INTEGER, b REAL, c TEXT, d TEXT, e BLOB)\");"
        "db.exec(c, \"INSERT INTO t VALUES (42, 1.5, 'null', NULL, X'4142')\");"
        "let r = db.query(c, \"SELECT a,b,c,d,e FROM t\", [], \"typed\");"
        "io.write(typeof r[1][0] + \"|\" + typeof r[1][1] + \"|\" +"
        " typeof r[1][2] + \"|\" + typeof r[1][3] + \"|\" + typeof r[1][4]);"
        "io.write(r[1][2] + \"|\" + (r[1][3] == nil));"
        "let old = db.query(c, \"SELECT a,b,c,d FROM t\");"
        "io.write(typeof old[1][0] + \"|\" + old[1][1] + \"|\" + old[1][3]);";
    const std::string expected =
        "int|float|string|nil|stringnull|truestring|1.5|null";

    std::remove(file.c_str());
    Diagnostics treeDiag;
    std::string treeOut = runTree(code, treeDiag);
    std::remove(file.c_str());
    Diagnostics vmDiag;
    std::string vmOut = runVm(code, vmDiag);
    if (treeOut != expected) {
        apxtest::fail("tree typed output: expected='" + expected + "' got='" +
                          treeOut + "'",
                      __FILE__, __LINE__);
    }
    if (vmOut != expected) {
        apxtest::fail("vm typed output: expected='" + expected + "' got='" +
                          vmOut + "'",
                      __FILE__, __LINE__);
    }
    if (treeDiag.count() != 0 || vmDiag.count() != 0) {
        apxtest::fail("unexpected diagnostics for typed query", __FILE__,
                      __LINE__);
    }
    std::remove(file.c_str());
}

APX_TEST(vm_named_connection_pool_reuse) {
    const std::string file = "apex3_db_pool.db";
    std::remove(file.c_str());

    Config config = Config::defaults();
    config.database.defaultName = "main";
    DatabaseConnection connection;
    connection.name = "main";
    connection.driver = "sqlite";
    connection.path = file;
    config.database.connections.push_back(connection);
    config.database.poolEnabled = true;
    config.database.poolHealthCheck = true;
    config.database.poolMaxIdle = 2;
    config.database.poolIdleTimeoutSeconds = 60;
    DbPool::instance().clear();

    // Tree engine: open the named connection, create a connection-scoped TEMP
    // table, then close it. The physical connection returns to the pool.
    {
        Source source("mem.apex3",
            "let c = db.open();"
            "db.exec(c, \"CREATE TEMP TABLE probe(x)\");"
            "db.exec(c, \"INSERT INTO probe VALUES (7)\");"
            "db.close(c);");
        Diagnostics diag;
        std::ostringstream out;
        Interpreter interp(source, diag, out, ImportResolver(), NULL, &config);
        runProgram(&interp, NULL, source, diag);
        APX_CHECK_EQ(diag.count(), static_cast<std::size_t>(0));
    }
    APX_CHECK(DbPool::instance().idleCount() >= 1);

    auto runReader = [&](bool useVm) {
        Source source("mem.apex3",
            "let c = db.open();"
            "let r = db.query(c, \"SELECT x FROM probe\");"
            "io.write(r[1][0]);"
            "db.close(c);");
        Diagnostics diag;
        std::ostringstream out;
        if (useVm) {
            Vm vm(source, diag, out, ImportResolver(), NULL, &config);
            runProgram(NULL, &vm, source, diag);
        } else {
            Interpreter interp(source, diag, out, ImportResolver(), NULL, &config);
            runProgram(&interp, NULL, source, diag);
        }
        APX_CHECK_EQ(diag.count(), static_cast<std::size_t>(0));
        return out.str();
    };

    // A TEMP table lives only as long as its physical connection. Finding it
    // from a fresh engine proves the pooled connection was reused, and both
    // engines must see the same thing.
    APX_CHECK_EQ(runReader(false), std::string("7"));
    APX_CHECK_EQ(runReader(true), std::string("7"));

    DbPool::instance().clear();
    std::remove(file.c_str());

    // Direct DSN opens must NOT be pooled — they stay fresh and deterministic.
    DbPool::instance().clear();
    {
        Source source("mem.apex3",
            "let c = db.open(\"sqlite:" + file + "\"); db.close(c);");
        Diagnostics diag;
        std::ostringstream out;
        Vm vm(source, diag, out, ImportResolver(), NULL, &config);
        runProgram(NULL, &vm, source, diag);
        APX_CHECK_EQ(diag.count(), static_cast<std::size_t>(0));
    }
    APX_CHECK_EQ(DbPool::instance().idleCount(), static_cast<std::size_t>(0));
}

APX_TEST(vm_db_first_scalar_savepoint_parity) {
    const std::string file = "apex3_db_first.db";
    const std::string code =
        "let c = db.open(\"sqlite:" + file + "\");"
        "db.exec(c, \"CREATE TABLE t (a INTEGER, b TEXT)\");"
        "db.exec(c, \"INSERT INTO t VALUES (1,'x')\");"
        "db.exec(c, \"INSERT INTO t VALUES (2,'y')\");"
        "let row = db.first(c, \"SELECT a,b FROM t ORDER BY a DESC\");"
        "io.write(row[0] + \"|\" + row[1]);"
        "io.write(db.scalar(c, \"SELECT COUNT(*) FROM t\"));"
        "io.write(db.first(c, \"SELECT a FROM t WHERE a=99\") == nil);"
        "io.write(db.scalar(c, \"SELECT b FROM t WHERE a=99\") == nil);"
        "let typed = db.first(c, \"SELECT a FROM t\", [], \"typed\");"
        "io.write(typeof typed[0]);"
        "db.savepoint(c, \"sp\");"
        "db.exec(c, \"INSERT INTO t VALUES (3,'z')\");"
        "db.rollbackTo(c, \"sp\");"
        "db.release(c, \"sp\");"
        "io.write(db.scalar(c, \"SELECT COUNT(*) FROM t\"));"
        "let s = db.poolStats();"
        "io.write(typeof s[0] + \",\" + typeof s[1] + \",\" + typeof s[2] + \",\" + typeof s[3]);"
        "db.close(c);";
    const std::string expected = "2|y2truetrueint2int,int,int,int";

    std::remove(file.c_str());
    Diagnostics treeDiag;
    std::string treeOut = runTree(code, treeDiag);
    std::remove(file.c_str());
    Diagnostics vmDiag;
    std::string vmOut = runVm(code, vmDiag);
    if (treeOut != expected) {
        apxtest::fail("tree first/scalar/savepoint output: expected='" +
                          expected + "' got='" + treeOut + "'",
                      __FILE__, __LINE__);
    }
    if (vmOut != expected) {
        apxtest::fail("vm first/scalar/savepoint output: expected='" +
                          expected + "' got='" + vmOut + "'",
                      __FILE__, __LINE__);
    }
    if (treeDiag.count() != 0 || vmDiag.count() != 0) {
        apxtest::fail("unexpected diagnostics for first/scalar/savepoint",
                      __FILE__, __LINE__);
    }
    std::remove(file.c_str());
}

APX_TEST(vm_parity_control_flow) {
    checkParity(
        "let x = 10; if (x > 5) { io.write(\"big\"); } else { io.write(\"small\"); }");
    checkParity("let i = 0; while (i < 3) { io.write(i); i = i + 1; }");
    checkParity("for (let i = 0; i < 3; i = i + 1) { io.write(i); }");
    checkParity("let x = 1; { let x = 2; io.write(x); } io.write(x);");
}

APX_TEST(vm_parity_functions) {
    checkParity("fn add(a, b) { return a + b; } io.write(add(2, 3));");
    checkParity(
        "fn makeN() { let n = 7; fn get() { return n; } return get; } "
        "io.write(makeN()());");
    checkParity(
        "fn make() { let i = 0; fn bump() { i = i + 1; return i; } "
        "return bump; } let c = make(); io.write(c()); io.write(c());");
    checkParity("fn fact(n) { if (n <= 1) { return 1; } "
                "return n * fact(n - 1); } io.write(fact(5));");
    checkParity("fn f() { return; } io.write(f());");
    checkParity(
        "fn outer() { fn inner() { return \"ok\"; } return inner; } "
        "io.write(outer()());");
}

APX_TEST(vm_parity_try_catch_throw) {
    checkParity("try { throw \"boom\"; } catch (e) { io.write(e); }");
    checkParity("try { io.write(\"ok\"); } catch (e) { io.write(\"no\"); }");
    checkParity("try { let x = nil; let y = x.f; } catch (e) { io.write(\"err\"); }");
    checkParity("try { throw 42; } catch (e) { io.write(e + 1); }");
    checkParity(
        "fn f() { try { throw \"inner\"; } catch (e) { return e; } } "
        "io.write(f());");
    checkParity(
        "try { throw \"a\"; } catch (e) { io.write(e); } "
        "try { throw \"b\"; } catch (e) { io.write(e); }");
}

APX_TEST(vm_parity_escape) {
    checkParity("io.write(html.escape(\"<b>\"));");
    checkParity("io.write(html.escape(\"&\"));");
    checkParity("io.write(html.escape(\"\\\"\"));");
    checkParity("io.write(html.escape(\"a<b>c&d\"));");
    checkParity("let s = \"<i>\"; io.write(html.escape(s));");
    checkParity("io.write(html.escape(42));");
}

APX_TEST(vm_parity_cookie_session) {
    checkParity("io.write(req.cookie(\"missing\"));");
    checkParity("io.write(sessions.get(\"missing\"));");
    checkParity("res.cookie(\"a\", \"1\"); io.write(\"ok\");");
    checkParity("sessions.set(\"k\", \"v\"); io.write(sessions.get(\"k\"));");
    checkParity("sessions.clear(); io.write(\"ok\");");
}

APX_TEST(vm_parity_arrays_and_strings) {
    checkParity("let a = [1, 2, 3]; a[1] = 9; io.write(a[0] + a[1]);");
    checkParity("let a = [1, 2]; io.write(conv.len(a));");
    checkParity("let a = [[1, 2]]; let inner = a[0]; io.write(inner[1]);");
    checkParity("io.write(conv.len(\"abc\"));");
    checkParity("io.write(conv.str(42) + \"!\");");
    checkParity("io.write(conv.int(\"42\") + 1);");
    checkParity("io.write(\"a\" + 1 + true);");
}

APX_TEST(vm_parity_functional_array) {
    const std::string code =
        "let a = [1, 2, 3, 4];"
        "fn twice(x) { return x * 2; }"
        "fn small(x) { return x < 3; }"
        "fn big(x) { return x > 2; }"
        "fn huge(x) { return x > 9; }"
        "fn add(acc, x) { return acc + x; }"
        "let m = arr.map(a, twice);"
        "io.write(conv.str(m[0]) + \",\" + conv.str(m[3]));"
        "let f = arr.filter(a, small);"
        "io.write(conv.str(conv.len(f)) + \":\" + conv.str(f[0]) + \":\" + conv.str(f[1]));"
        "io.write(conv.str(arr.reduce(a, add)) + \"|\" + conv.str(arr.reduce(a, add, 10)));"
        "io.write(conv.str(arr.find(a, big)));"
        "io.write(arr.some(a, small));"
        "io.write(arr.every(a, small));"
        "io.write(arr.find(a, huge) == nil);"
        "io.write(arr.every([], big));"
        "io.write(arr.some([], big));"
        "let m2 = arr.map(a, twice);"
        "io.write(conv.str(m2[0]) + \",\" + conv.str(m2[3]));";
    checkProgram(code, "2,82:1:210|203truefalsetruetruefalse2,8");

    // Error paths must be byte-identical in both engines.
    checkParity("arr.map([1], 2);");
    checkParity("arr.filter([1], 2);");
    checkParity("arr.reduce([1], 2);");
    checkParity("arr.find([1], 2);");
    checkParity("arr.some([1], 2);");
    checkParity("arr.every([1], 2);");
    checkParity("arr.map(1, fn f(x) { return x; });");
    checkParity("arr.reduce([], fn add(acc, x) { return acc + x; });");
}

APX_TEST(vm_parity_for_of_and_switch) {
    checkProgram("let s = \"\"; for (let x of [1, 2, 3]) { s = s + conv.str(x); } "
                 "io.write(s);", "123");
    checkProgram("for (let x of [\"a\", \"b\"]) { io.write(x); }", "ab");
    checkProgram("let s = \"\"; "
                 "for (let x of [1, 2, 3, 4]) { "
                 "if (x == 2) { continue; } if (x == 4) { break; } "
                 "s = s + conv.str(x); } io.write(s);", "13");
    checkProgram("for (let x of []) { io.write(\"never\"); } io.write(\"done\");",
                 "done");
    checkProgram("switch (2) { case 1: io.write(\"a\"); case 2: io.write(\"b\"); "
                 "default: io.write(\"c\"); }", "b");
    checkProgram("switch (9) { case 1: io.write(\"a\"); default: io.write(\"d\"); }",
                 "d");
    checkProgram("for (let i = 0; i < 3; i = i + 1) { "
                 "switch (i) { case 1: break; default: io.write(conv.str(i)); } }",
                 "02");
    checkProgram("for (let i = 0; i < 3; i = i + 1) { "
                 "switch (i) { case 1: continue; default: io.write(conv.str(i)); } } "
                 "io.write(\"|done\");", "02|done");
    // Exact error text parity outside a loop.
    checkParity("break;");
    checkParity("continue;");
}

APX_TEST(vm_parity_test_assertions) {
    checkProgram("test.eq(1, 1); test.ok(true); test.no(false); io.write(\"ok\");",
                 "ok");
    // Failure text must be byte-identical in both engines.
    checkParity("test.eq(1, 2);");
    checkParity("test.eq(\"a\", \"b\");");
    checkParity("test.ok(false);");
    checkParity("test.ok(0);");
    checkParity("test.no(true);");
    checkParity("test.fail(\"boom\");");
}

APX_TEST(vm_parity_classes) {
    checkParity(
        "class P { fn __construct(x) { this.x = x; } fn get() { return this.x; } } "
        "let p = new P(5); io.write(p.get());");
    checkParity(
        "class A { fn hi() { return \"A\"; } } "
        "class B extends A { fn extra() { return \"!\"; } } "
        "io.write(new B().hi() + new B().extra());");
    checkParity(
        "class C { fn n() { return 2; } } let c = new C(); "
        "let f = c.n; io.write(f());");
    checkParity(
        "class Point { fn __construct(x, y) { this.x = x; this.y = y; } "
        "fn sum() { return this.x + this.y; } } "
        "let p = new Point(1, 2); p.x = 10; io.write(p.sum());");
    checkParity(
        "class NoCtor { fn val() { return 3; } } "
        "io.write(new NoCtor().val());");
    checkParity(
        "class A { fn who() { return \"A\"; } } "
        "class B extends A { } io.write(new B().who());");
}

APX_TEST(vm_parity_import) {
    ImportResolver resolver = [](const std::string& path, std::string& content,
                                 std::string& resolved,
                                 std::string& msg) -> bool {
        if (path == "greeter.apx3") {
            content = "fn hello() { return \"hi\"; }";
            resolved = "greeter.apx3";
            return true;
        }
        msg = "module not found";
        return false;
    };
    checkParity("import \"greeter.apx3\"; io.write(hello());", resolver);
}

APX_TEST(vm_runtime_error_recovers_per_statement) {
    Diagnostics diagnostics;
    std::string out =
        runVm("io.write(undefinedVar); io.write(1);", diagnostics);
    APX_CHECK_EQ(out, std::string("1"));
    APX_CHECK(diagnostics.hasErrors());
    APX_CHECK_EQ(diagnostics.items()[0].message,
                 std::string("[E101] undefined variable 'undefinedVar'"));
    checkParity("io.write(undefinedVar); io.write(1);");
}

APX_TEST(vm_compile_error_reports_without_crash) {
    Diagnostics diagnostics;
    std::string out = runVm("1 = 2;", diagnostics);
    APX_CHECK_EQ(out, std::string(""));
    APX_CHECK(diagnostics.hasErrors());
    checkParity("1 = 2;");
}

APX_TEST(vm_parity_runtime_messages) {
    checkParity("io.write(nil + 1);");
    checkParity("io.write(\"a\" - 1);");
    checkParity("io.write(1 / 0);");
    checkParity("io.write(nope());");
}

APX_TEST(vm_import_runs_module_once) {
    ImportResolver resolver = [](const std::string& path, std::string& content,
                                 std::string& resolved,
                                 std::string& msg) -> bool {
        if (path == "side.apx3") {
            content = "io.write(\"load\"); fn ping() { return 1; }";
            resolved = "side.apx3";
            return true;
        }
        msg = "module not found";
        return false;
    };
    checkParity("import \"side.apx3\"; import \"side.apx3\"; "
                "io.write(ping());",
                resolver);
}

APX_TEST(vm_gc_auto_keeps_heap_bounded) {
    std::string code =
        "let i = 0; while (i < 3000) { let s = \"item\" + i; i = i + 1; }";
    Source source("mem.apex3", code);
    Diagnostics diagnostics;
    std::ostringstream out;
    Vm vm(source, diagnostics, out);
    runProgram(NULL, &vm, source, diagnostics);
    APX_CHECK_EQ(diagnostics.count(), static_cast<std::size_t>(0));
    APX_CHECK(vm.heapObjectCount() < 1500);
}

APX_TEST(vm_gc_manual_reclaims_garbage) {
    std::string code =
        "let i = 0; while (i < 300) { let s = \"item\" + i; i = i + 1; }";
    Source source("mem.apex3", code);
    Diagnostics diagnostics;
    std::ostringstream out;
    Vm vm(source, diagnostics, out);
    runProgram(NULL, &vm, source, diagnostics);
    APX_CHECK_EQ(diagnostics.count(), static_cast<std::size_t>(0));
    std::size_t peak = vm.heapObjectCount();
    std::size_t freed = vm.collectGarbage();
    APX_CHECK(peak > 350);
    APX_CHECK(freed > 100);
    APX_CHECK_EQ(vm.heapObjectCount(), peak - freed);
}

APX_TEST(vm_gc_keeps_globals_and_closures_alive) {
    std::string defCode =
        "fn add(a, b) { return a + b; } "
        "fn makeN() { let n = 7; fn get() { return n; } return get; } "
        "let g = makeN();";
    Source defSource("def.apex3", defCode);
    Diagnostics diagnostics;
    std::ostringstream out;
    Vm vm(defSource, diagnostics, out);
    runProgram(NULL, &vm, defSource, diagnostics);
    APX_CHECK_EQ(diagnostics.count(), static_cast<std::size_t>(0));
    vm.collectGarbage();
    vm.collectGarbage();
    Source useSource("use.apex3", "io.write(add(2, 3)); io.write(g());");
    runProgram(NULL, &vm, useSource, diagnostics);
    APX_CHECK_EQ(out.str(), std::string("57"));
    APX_CHECK_EQ(diagnostics.count(), static_cast<std::size_t>(0));
}

APX_TEST(vm_gc_native_reports_freed_count) {
    Diagnostics diagnostics;
    std::string out =
        runVm("let i = 0; while (i < 200) { let s = \"t\" + i; i = i + 1; } "
              "io.write(vm.gc() >= 0);",
              diagnostics);
    APX_CHECK_EQ(out, std::string("true"));
    APX_CHECK_EQ(diagnostics.count(), static_cast<std::size_t>(0));
}

APX_TEST(vm_stdlib_string) {
    Diagnostics diagnostics;
    APX_CHECK_EQ(runVm("io.write(text.upper(\"ab\"));", diagnostics),
                 std::string("AB"));
    APX_CHECK_EQ(runVm("io.write(text.lower(\"AB\"));", diagnostics),
                 std::string("ab"));
    APX_CHECK_EQ(runVm("io.write(text.trim(\"  hi  \"));", diagnostics),
                 std::string("hi"));
    APX_CHECK_EQ(runVm("io.write(text.replace(\"a-b\", \"-\", \"+\"));",
                       diagnostics),
                 std::string("a+b"));
    APX_CHECK_EQ(
        runVm("io.write(text.join(text.split(\"a,b,c\", \",\"), \"|\"));",
              diagnostics),
        std::string("a|b|c"));
    APX_CHECK_EQ(runVm("io.write(text.slice(\"hello\", 1, 2));", diagnostics),
                 std::string("el"));
    APX_CHECK_EQ(runVm("io.write(text.pos(\"hello\", \"ll\"));", diagnostics),
                 std::string("2"));
    APX_CHECK_EQ(diagnostics.count(), static_cast<std::size_t>(0));
}

APX_TEST(vm_stdlib_array) {
    Diagnostics diagnostics;
    APX_CHECK_EQ(
        runVm("let a = [3, 1, 2]; arr.sort(a); "
              "io.write(a[0] + a[1] + a[2]);",
              diagnostics),
        std::string("6"));
    APX_CHECK_EQ(runVm("let a = []; arr.add(a, 7); arr.add(a, 8); "
                       "io.write(a[0] + \",\" + a[1]);",
                       diagnostics),
                 std::string("7,8"));
    APX_CHECK_EQ(runVm("let a = [1, 2]; io.write(arr.pop(a));", diagnostics),
                 std::string("2"));
    APX_CHECK_EQ(runVm("io.write(arr.pos([4, 5], 5));", diagnostics),
                 std::string("1"));
    APX_CHECK_EQ(diagnostics.count(), static_cast<std::size_t>(0));
}

APX_TEST(vm_stdlib_math) {
    Diagnostics diagnostics;
    APX_CHECK_EQ(runVm("io.write(math.floor(2.7));", diagnostics),
                 std::string("2"));
    APX_CHECK_EQ(runVm("io.write(math.round(2.5));", diagnostics),
                 std::string("3"));
    APX_CHECK_EQ(runVm("io.write(math.min(3, 1, 2));", diagnostics),
                 std::string("1"));
    APX_CHECK_EQ(runVm("io.write(math.max(3, 9, 4));", diagnostics),
                 std::string("9"));
    APX_CHECK_EQ(runVm("io.write(math.pow(2, 10));", diagnostics),
                 std::string("1024"));
    APX_CHECK_EQ(runVm("io.write(math.abs(-4));", diagnostics),
                 std::string("4"));
    APX_CHECK_EQ(diagnostics.count(), static_cast<std::size_t>(0));
}

APX_TEST(vm_stdlib_json) {
    Diagnostics diagnostics;
    APX_CHECK_EQ(runVm("io.write(json.write([1, \"x\", true, nil]));",
                       diagnostics),
                 std::string("[1,\"x\",true,null]"));
    APX_CHECK_EQ(
        runVm("io.write(json.write(json.read(\"{\\\"a\\\":1}\")));",
              diagnostics),
        std::string("[[\"a\",1]]"));
    APX_CHECK_EQ(diagnostics.count(), static_cast<std::size_t>(0));
}

APX_TEST(vm_stdlib_time_roundtrip) {
    Diagnostics diagnostics;
    APX_CHECK_EQ(
        runVm("io.write(clock.fmt(clock.parse(\"2021-02-15 10:00:00\"), "
              "\"%Y-%m-%d %H:%M:%S\"));",
              diagnostics),
        std::string("2021-02-15 10:00:00"));
    APX_CHECK_EQ(diagnostics.count(), static_cast<std::size_t>(0));
}

APX_TEST(vm_http_get_failure_reports_error) {
    Diagnostics diagnostics;
    std::string out =
        runVm("io.write(net.get(\"not-a-url\"));", diagnostics);
    APX_CHECK_EQ(out, std::string(""));
    APX_CHECK(diagnostics.hasErrors());
}

APX_TEST(vm_parity_http_verbs) {
    // Signature/type errors are parity-checked without touching the network;
    // the connect-refused case uses loopback port 1 (instant, no DNS lookup).
    checkParity("net.get(123);");
    checkParity("net.get(\"u\", \"x\");");
    checkParity("net.post();");
    checkParity("net.post(\"u\", 5);");
    checkParity("net.put(\"u\", \"b\", \"h\");");
    checkParity("net.del(1);");
    checkParity("net.request(\"POST\");");
    checkParity("net.request(1, \"http://x\");");
    checkParity("net.request(\"POST\", \"http://x\", [\"A: b\"]);");
    checkParity("net.post(\"u\", \"b\", [1]);");
    checkParity("net.post(\"http://127.0.0.1:1/\", \"x\");");
    checkParity("net.request(\"GET\", \"file:///c:/x\");");
}

APX_TEST(vm_parity_compound_assignment) {
    // `x op= v` parses as `x = x + v`, so both engines share one AST path;
    // runTree's exact-output check pins the real semantics.
    const char* code =
        "let x = 5; x += 3;"
        "let s = \"n=\"; s += x;"
        "let a = [1, 2]; a[0] *= 10;"
        "class C { } let c = new C(); c.n = 2; c.n += 5;"
        "io.write(s); io.write(\"|\"); io.write(a[0]); io.write(\"|\"); io.write(c.n);"
        " io.write(\"|\"); io.write(x % 7); io.write(\"|\"); x -= 3; io.write(x);";
    Diagnostics diag;
    APX_CHECK_EQ(runTree(code, diag), std::string("n=8|10|7|1|5"));
    APX_CHECK_EQ(diag.count(), static_cast<std::size_t>(0));
    checkParity(code);
    checkParity("let x = 8; x /= 2; io.write(x);");
    checkParity("let x = 7; x %= 4; io.write(x);");
    checkParity("let i = 0; i += 1 + 2 * 3; io.write(i);");
    checkParity("1 += 2;"); // parse error parity (invalid assignment target)
}

APX_TEST(vm_parity_string_interpolation) {
    const char* code =
        "let name = \"Ada\"; let n = 7;"
        "io.write(\"Hi ${name}, n=${n}!\");"
        "io.write(\"|\"); io.write(\"${1 + 2}\");"
        "let flag = true; io.write(\"|\"); io.write(\"${flag}\");";
    Diagnostics diag;
    APX_CHECK_EQ(runTree(code, diag),
                 std::string("Hi Ada, n=7!|3|true"));
    APX_CHECK_EQ(diag.count(), static_cast<std::size_t>(0));
    checkParity(code);
    // nested string inside an interpolation, comparison, array interpolation
    checkParity("let x = \"a\"; io.write(\"v=${x == \"a\"}\");");
    checkParity("let a = [1, 2]; io.write(\"arr=${a}\");");
    checkParity("io.write(\"ok ${\");");   // unterminated interpolation (lexer)
    checkParity("io.write(\"${ }\");");    // empty interpolation (parser)
}

APX_TEST(vm_apex3_info_simple_data) {
    Diagnostics vmDiag;
    APX_CHECK_EQ(runVm("io.write(app.info(\"version\"));", vmDiag),
                 std::string("0.1.0"));
    APX_CHECK_EQ(vmDiag.count(), static_cast<std::size_t>(0));
    Diagnostics treeDiag;
    APX_CHECK_EQ(runTree("io.write(app.info(\"version\"));", treeDiag),
                 std::string("0.1.0"));
    APX_CHECK_EQ(treeDiag.count(), static_cast<std::size_t>(0));
}

APX_TEST(vm_apex3_info_parity) {
    checkParity("io.write(app.info(\"version\"));");
    checkParity("io.write(app.info(\"platform\"));");
    checkParity("io.write(app.info(\"errors\"));");
    checkParity("io.write(app.info(\"uptime\") >= 0);");
    checkParity("io.write(app.info(\"missing\") == nil);");
    checkParity("io.write(app.info(\"a\", \"b\"));");
    checkParity(
        "let info = app.info(); io.write(info[0][0] + \"=\" + info[0][1]);");
}

APX_TEST(vm_apex3_info_html_page) {
    Diagnostics vmDiag;
    std::string vmOut = runVm("io.write(app.info());", vmDiag);
    APX_CHECK(vmOut.find("<!DOCTYPE html>") != std::string::npos);
    APX_CHECK(vmOut.find("Apex3 Runtime Info") != std::string::npos);
    APX_CHECK(vmOut.find("0.1.0") != std::string::npos);
    APX_CHECK(vmOut.find("vm") != std::string::npos);
    APX_CHECK_EQ(vmDiag.count(), static_cast<std::size_t>(0));
    Diagnostics treeDiag;
    std::string treeOut = runTree("io.write(app.info());", treeDiag);
    APX_CHECK(treeOut.find("Apex3 Runtime Info") != std::string::npos);
    APX_CHECK(treeOut.find("0.1.0") != std::string::npos);
    APX_CHECK(treeOut.find("tree") != std::string::npos);
    APX_CHECK_EQ(treeDiag.count(), static_cast<std::size_t>(0));
}

APX_TEST(vm_apex3_info_echo_html) {
    Diagnostics diagnostics;
    std::ostringstream out;
    Source source("info.apex3", "<apex3= app.info() >");
    TemplateScanner scanner(source, diagnostics);
    std::vector<TemplateSegment> segments = scanner.scan();
    Renderer renderer(source, diagnostics, out, ImportResolver(), NULL,
                      Engine::Bytecode);
    renderer.render(segments);
    APX_CHECK(out.str().find("Apex3 Runtime Info") != std::string::npos);
    APX_CHECK(out.str().find("0.1.0") != std::string::npos);
    APX_CHECK_EQ(diagnostics.count(), static_cast<std::size_t>(0));
}

APX_TEST(vm_config_engine_flag) {
    Config config = Config::defaults();
    APX_CHECK(config.vm.enabled);

    Config loaded;
    std::string error;
    APX_CHECK(loaded.loadString(
        "<config><vm enabled=\"false\"/></config>", error));
    APX_CHECK(!loaded.vm.enabled);

    Config forced;
    APX_CHECK(forced.loadString("<config><vm enabled=\"true\"/></config>",
                                error));
    APX_CHECK(forced.vm.enabled);
}

APX_TEST(vm_renderer_engine_bytecode) {
    std::string text = "Hello <apex3= 1 + 1 > <apex3>io.write(\"!\");</apex3>";
    Source source("mem.apex3", text);
    Diagnostics diagnostics;
    std::ostringstream out;
    TemplateScanner scanner(source, diagnostics);
    std::vector<TemplateSegment> segments = scanner.scan();
    Renderer renderer(source, diagnostics, out, ImportResolver(), NULL,
                      Engine::Bytecode);
    renderer.render(segments);
    APX_CHECK_EQ(out.str(), std::string("Hello 2 !"));
    APX_CHECK_EQ(diagnostics.count(), static_cast<std::size_t>(0));
}

APX_TEST(vm_renderer_engine_tree_still_works) {
    std::string text = "Hi <apex3= 2 * 4 >";
    Source source("mem.apex3", text);
    Diagnostics diagnostics;
    std::ostringstream out;
    TemplateScanner scanner(source, diagnostics);
    std::vector<TemplateSegment> segments = scanner.scan();
    Renderer renderer(source, diagnostics, out, ImportResolver(), NULL,
                      Engine::Tree);
    renderer.render(segments);
    APX_CHECK_EQ(out.str(), std::string("Hi 8"));
    APX_CHECK_EQ(diagnostics.count(), static_cast<std::size_t>(0));
}

APX_TEST(vm_renderer_engine_error_overlay) {
    std::string text = "A<apex3>io.write(undefinedVar);</apex3>B";
    Source source("mem.apex3", text);
    Diagnostics diagnostics;
    std::ostringstream out;
    TemplateScanner scanner(source, diagnostics);
    std::vector<TemplateSegment> segments = scanner.scan();
    Renderer renderer(source, diagnostics, out, ImportResolver(), NULL,
                      Engine::Bytecode);
    renderer.render(segments);
    APX_CHECK_EQ(out.str(), std::string("AB"));
    APX_CHECK(diagnostics.hasErrors());
}

APX_TEST(vm_parity_db_transaction_commit_and_rollback) {
    const std::string file = "apex3_db_transaction_parity.db";
    const std::string open = "let c = db.open(\"sqlite:" + file + "\");"
        "db.exec(c, \"CREATE TABLE t (id INTEGER PRIMARY KEY, name TEXT)\");";
    const std::string commitCode = open +
        "fn addOk() { db.exec(c, \"INSERT INTO t (name) VALUES ('ok')\"); }"
        "db.transaction(c, addOk);"
        "io.write(conv.len(db.query(c, \"SELECT id FROM t\")));";
    const std::string rollbackCode = open +
        "fn addBad() { db.exec(c, \"INSERT INTO t (name) VALUES ('bad')\");"
        " let x = nil; io.write(x.missing); }"
        "try { db.transaction(c, addBad); } catch (e) { io.write(\"caught\"); }"
        "io.write(conv.len(db.query(c, \"SELECT id FROM t\")));";

    auto expect = [&](const std::string& code, const std::string& expected) {
        std::remove(file.c_str());
        Diagnostics treeDiag;
        APX_CHECK_EQ(runTree(code, treeDiag), expected);
        APX_CHECK_EQ(treeDiag.count(), static_cast<std::size_t>(0));
        std::remove(file.c_str());
        Diagnostics vmDiag;
        APX_CHECK_EQ(runVm(code, vmDiag), expected);
        APX_CHECK_EQ(vmDiag.count(), static_cast<std::size_t>(0));
    };
    // db.query() returns a header row plus data rows.
    expect(commitCode, std::string("2"));
    expect(rollbackCode, std::string("caught1"));
    checkParity(commitCode, ImportResolver(), file);
    checkParity(rollbackCode, ImportResolver(), file);
    std::remove(file.c_str());
}
APX_TEST(vm_parity_csv_namespace) {
    checkParity(
        "let rows = csv.parse(\"a,b\\r\\n\\\"x,y\\\",z\");"
        "io.write(conv.len(rows));"
        "io.write(rows[0][1]);"
        "io.write(rows[1][0]);"
        "io.write(csv.stringify(rows));");
}
APX_TEST(vm_parity_fs_namespace) {
    const std::string file = "apex3_fs_parity.txt";
    const std::string copy = "apex3_fs_parity_copy.txt";
    std::remove(copy.c_str());
    const std::string code =
        "fs.write(\"apex3_fs_parity.txt\", \"a\");"
        "fs.append(\"apex3_fs_parity.txt\", \"b\");"
        "io.write(fs.read(\"apex3_fs_parity.txt\"));"
        "let info = fs.stat(\"apex3_fs_parity.txt\");"
        "io.write(info.exists);"
        "io.write(info.size > 0);"
        "io.write(info.isDirectory);"
        "io.write(conv.len(fs.list(\".\")) > 0);"
        "io.write(conv.len(fs.find(\"apex3_fs_parity.txt\")));"
        "fs.copy(\"apex3_fs_parity.txt\", \"apex3_fs_parity_copy.txt\");"
        "io.write(fs.read(\"apex3_fs_parity_copy.txt\"));"
        "fs.remove(\"apex3_fs_parity_copy.txt\");"
        "io.write(fs.has(\"apex3_fs_parity_copy.txt\"));";
    checkParity(code, ImportResolver(), file);
    std::remove(file.c_str());
    std::remove(copy.c_str());
}
APX_TEST(vm_parity_log_namespace) {
    checkParity(
        "log.print(\"a\");"
        "log.info(\"hello\", 42);"
        "log.warn(\"w\");"
        "log.error(\"e\");"
        "log.debug(\"d\");");
}
APX_TEST(vm_parity_functional_expressions) {
    // Exact output assertion: parity alone would hide a shared parser failure.
    checkProgram(
        "fn twice(f, x) { return f(f(x)); }"
        "fn inc(x) { return x + 1; }"
        "io.write(twice(inc, 1));"
        "io.write(typeof inc);"
        "io.write(typeof twice);"
        "io.write(typeof 1);"
        "io.write(typeof \"x\");"
        "let a = nil; io.write(a ?? \"fallback\");"
        "let b = false; io.write(b ?? \"fallback\");"
        "io.write(true ? \"yes\" : \"no\");"
        "io.write(false ? \"yes\" : \"no\");",
        "3functionfunctionintstringfallbackfalseyesno");
}
APX_TEST(vm_parity_default_parameters) {
    checkProgram(
        "fn base(n) { return n * 2; }"
        "fn greet(name = \"World\", punct = \"!\") {"
        " return \"Hi \" + name + punct; }"
        "io.write(greet());"
        "io.write(greet(\"Apex\"));"
        "io.write(greet(\"Apex\", \"?\"));"
        "fn calc(a, b = base(3)) { return a + b; }"
        "io.write(calc(1));"
        "io.write(calc(1, 5));",
        "Hi World!Hi Apex!Hi Apex?76");
}

APX_TEST(parser_ternary_and_coalesce_in_call_arguments) {
    checkProgram(
        "io.write(nil ?? \"fallback\");"
        "io.write(nil ?? \"fallback\" + \"!\");"
        "io.write(true ? \"a\" : \"b\");"
        "io.write(false ? \"a\" : \"b\" + \"!\");"
        "let x = true ? \"yes\" : \"no\"; io.write(x);",
        "fallbackfallback!ab!yes");
}

APX_TEST(vm_parity_optional_chaining) {
    // OP_GET_PROP_OPT returns nil for a nil/non-instance receiver and for a
    // missing member; the tree evaluator now takes the same paths.
    checkProgram(
        "class Box { fn __construct(v) { this.v = v; } }"
        "let b = new Box(7);"
        "io.write(\"[\"); io.write(b?.v); io.write(\"]\");"
        "io.write(\"[\"); io.write(b?.missing); io.write(\"]\");"
        "io.write(\"[\"); io.write(b?.method); io.write(\"]\");"
        "let n = nil;"
        "io.write(\"[\"); io.write(n?.v); io.write(\"]\");"
        "io.write(\"[\"); io.write(\"text\"?.v); io.write(\"]\");",
        "[7][][][][]");
}

APX_TEST(vm_parity_null_coalescing_assignment) {
    checkProgram(
        "let x = nil;"
        "x ?" "?= \"filled\"; io.write(x);"
        "x ?" "?= \"other\"; io.write(x);"
        "let y = 0; y ?" "?= 9; io.write(y);",
        "filledfilled0");
}
APX_TEST(vm_parity_null_coalescing_is_nil_only) {
    checkProgram(
        "io.write(nil ?? \"fallback\");"
        "io.write(false ?? \"fallback\");"
        "io.write(0 ?? \"fallback\");"
        "io.write(\"\" ?? \"fallback\");"
        "let b = false; b ?" "?= true; io.write(b);"
        "let s = \"\"; s ?" "?= \"set\"; io.write(s);",
        "fallbackfalse0false");
}
APX_TEST(vm_parity_operator_extensions) {
    checkProgram(
        "io.write(conv.str(2 ** 10));"
        "io.write(conv.str(2 ** 3 ** 2));"
        "io.write(conv.str(2 ** -1));"
        "io.write(2 === 2);"
        "io.write(2 === 2.0);"
        "io.write(2 !== 2.0);"
        "io.write(3 in [1, 2, 3]);"
        "io.write(\"ell\" in \"hello\");"
        "io.write(\"cat\" ~= \"^(cat|dog)$\");",
        "10245120.5truefalsetruetruetruetrue");
}
APX_TEST(vm_parity_range_and_bitwise_operators) {
    checkProgram(
        "io.write(conv.len(1..4));"
        "io.write(conv.str((1..4)[0]));"
        "io.write(conv.len(1..<4));"
        "io.write(conv.str((4..1)[2]));"
        "io.write(conv.str(6 & 3));"
        "io.write(conv.str(6 | 3));"
        "io.write(conv.str(6 ^ 3));"
        "io.write(conv.str(~6));"
        "io.write(conv.str(1 << 4));"
        "io.write(conv.str(-16 >> 2));",
        "4132275-716-4");
}
APX_TEST(vm_parity_pipeline_spread_optional_and_logical_assign) {
    checkProgram(
        "fn inc(x) { return x + 1; }"
        "fn sum3(a, b, c) { return a + b + c; }"
        "io.write(conv.str(5 |> inc));"
        "io.write(conv.str(5 |> inc |> inc));"
        "let xs = [1, 2, 3];"
        "io.write(conv.str(sum3(...xs)));"
        "let missing = nil;"
        "io.write(missing?.() == nil);"
        "io.write(conv.str(inc?.(9)));"
        "let a = 0; a ||= 5; io.write(conv.str(a));"
        "let b = 3; b ||= 5; io.write(conv.str(b));"
        "let c = 0; c &&= 5; io.write(conv.str(c));"
        "let d = 3; d &&= 5; io.write(conv.str(d));",
        "676true105305");
}
APX_TEST(vm_parity_operator_regressions) {
    checkProgram(
        "io.write(conv.str(true ? (1) : 2));"
        "io.write(conv.str(-2 ** 2));"
        "io.write(conv.str(2 ** -1));"
        "io.write(conv.str(1 ** 1000000000000));"
        "io.write(conv.str(0 ** 1000000000000));"
        "io.write(conv.str((-1) ** 1000000000001));"
        "io.write(conv.str((-2) ** 63));"
        "let f = nil; io.write(f?.(...5) == nil);"
        "fn g(a, b) { return a; }"
        "fn mark() { io.write(\"M\"); return 1; }"
        "try { g(...5, mark()); } catch (e) { io.write(\"E\"); }",
        "1-40.510-1-9223372036854775808trueME");
}

APX_TEST(vm_parity_error_factories_and_net_namespace) {
    // The tree engine installs the same JS-style error objects and `net`
    // namespace shape as the VM; only vm.gc() differs by design (tree = 0).
    checkProgram(
        "let e = err.make(\"bad\");"
        "io.write(e.name); io.write(e.message); io.write(conv.str(e));"
        "let t = err.type(5);"
        "io.write(t.name); io.write(t.message); io.write(conv.str(t));"
        "let r = err.range(\"nope\");"
        "io.write(r.name); io.write(r.message); io.write(conv.str(r));"
        "io.write(conv.str(typeof net.get)); io.write(conv.str(typeof net.post));"
        "io.write(conv.str(typeof net.download));",
        "ErrorbadError objectTypeError5TypeError objectRangeErrornopeRangeError "
        "objectfunctionfunctionfunction");
}

APX_TEST(vm_parity_finally_paths) {
    // Both engines run `finally` on normal and caught paths, and skip it when
    // a return leaves the frame before the compiled finally code (VM parity).
    checkProgram(
        "fn f() { try { return \"R\"; } catch (e) { io.write(\"C\"); }"
        "          finally { io.write(\"F\"); } }"
        "io.write(f());"
        "fn g() { try { throw \"boom\"; } catch (e) { io.write(\"caught:\"); io.write(e); }"
        "          finally { io.write(\"cleanup\"); } }"
        "g();",
        "Rcaught:boomcleanup");
}

APX_TEST(vm_parity_defer_frame_exit) {
    // Defers run LIFO when the function frame exits, with arguments captured
    // at the defer site (Go-style), on both normal and returned paths.
    checkProgram(
        "fn f() {"
        "  defer io.write(\"1\");"
        "  defer io.write(\"2\");"
        "  io.write(\"B\");"
        "  return \"R\";"
        "}"
        "io.write(f());"
        "fn g() { let x = 1; defer io.write(x); x = 2; io.write(\"G\"); }"
        "g();",
        "B21RG1");
}

APX_TEST(vm_parity_defer_error_unwind) {
    // A defer registered inside a try belongs to the frame, not the try block:
    // it does not run when the try catches, but runs before the caller's catch
    // when the error leaves the frame.
    checkProgram(
        "fn boom() { defer io.write(\"D\"); throw \"x\"; }"
        "fn outer() { try { boom(); } catch (e) { io.write(\"C\"); } }"
        "outer();"
        "fn local() {"
        "  try { defer io.write(\"X\"); throw \"y\"; } catch (e) { io.write(\"C\"); }"
        "  io.write(\"E\");"
        "}"
        "local();",
        "DCCEX");
}

APX_TEST(vm_parity_defer_nested_and_finally) {
    checkProgram(
        "fn inner() { defer io.write(\"i\"); }"
        "fn outer() { defer io.write(\"o1\"); inner(); defer io.write(\"o2\"); }"
        "outer();"
        "fn fin() {"
        "  try { defer io.write(\"D\"); return \"R\"; }"
        "  catch (e) { io.write(\"C\"); } finally { io.write(\"F\"); }"
        "}"
        "io.write(fin());",
        "io2o1DR");
}

APX_TEST(vm_parity_defer_parse_errors) {
    checkParity("defer io.write(\"x\");");
    checkParity("fn f() { defer 1; }");
}

APX_TEST(vm_parity_ws_message_events) {
    checkProgram(
        "let seen = '';"
        "fn cb(h, t) { seen = seen + conv.str(h) + ':' + t + ';'; }"
        "ws.on('message', cb);"
        "io.write(conv.str(ws.emit('message', 7, 'hi')));"
        "io.write(seen);"
        "io.write(conv.str(ws.off('message')));"
        "io.write(conv.str(ws.off('message')));"
        "fn cbA(h, t) { io.write('A' + t); }"
        "fn cbB(h, t) { io.write('B' + conv.str(h)); }"
        "ws.on('message', cbA);"
        "ws.on('message', cbB);"
        "ws.emit('message', 3, 'x');",
        "17:hi;truefalseAxB3");
    checkParity("ws.on('click', Write);");
    checkParity("ws.on('message', 1);");
    checkParity("ws.emit('nope', 1, 'x');");
    checkParity("ws.off('nope');");
}

// Every name advertised by `apex3 help api` must actually resolve in both
// engines. This catches stale registry entries (e.g. a canonical name with no
// implementation) and engine-only APIs.
APX_TEST(api_all_canonical_names_resolve_in_both_engines) {
    std::vector<std::string> names = apinames::allCanonicalNames();
    std::vector<std::pair<std::string, std::string> > mappings =
        apinames::allMappings();
    for (std::size_t i = 0; i < mappings.size(); ++i)
        names.push_back(mappings[i].second);
    std::string code;
    std::string expected;
    for (std::size_t i = 0; i < names.size(); ++i) {
        code += "io.write(conv.str(typeof " + names[i] + "));";
        expected += "function";
    }
    checkProgram(code, expected);

    // These 55 addresses had no dedicated example test. Keep them named here
    // so a future registry/engine regression cannot hide behind the generic
    // loop above. Referencing a native function has no side effects: only
    // calling it does, so unsafe APIs (sys.exit, test.fail, cron.every, ...)
    // are covered safely.
    static const char* const kPreviouslyUntested[] = {
        "arr.clear", "arr.del", "arr.has", "arr.join", "arr.put",
        "arr.reverse", "arr.slice", "clock.add", "clock.repeat", "clock.sleep",
        "clock.stopAfter", "clock.stopRepeat", "crypto.random", "enc.unurl",
        "enc.url", "fs.glob", "fs.make", "log.clear", "log.table",
        "math.ceil", "math.clamp", "math.lerp", "math.num", "math.rand",
        "math.randInt", "math.sign", "math.sqrt", "math.trunc", "path.base",
        "path.dir", "path.ext", "path.norm", "res.send", "route.delete",
        "route.patch", "route.post", "route.put", "sessions.storeClear",
        "sys.arch", "sys.env", "sys.exit", "sys.home", "sys.kill", "sys.pid",
        "sys.platform", "sys.tmp", "sys.uptime", "sys.version", "sys.wait",
        "text.ends", "text.has", "text.pad", "text.repeat", "text.starts",
        "vm.memory"
    };
    for (std::size_t i = 0;
         i < sizeof(kPreviouslyUntested) / sizeof(kPreviouslyUntested[0]); ++i) {
        checkProgram("io.write(conv.str(typeof " +
                         std::string(kPreviouslyUntested[i]) + "));",
                     "function");
    }
}

APX_TEST(vm_parity_canonical_io_conv_err) {
    checkProgram(
        "io.write(conv.str(7));"
        "io.write('|');"
        "io.write(conv.str([1,2]));"
        "io.write('|');"
        "io.write(conv.len('abc'));"
        "io.write(conv.len([1,2,3]));"
        "io.write('|');"
        "io.write(conv.int('42'));"
        "io.write(conv.int(3.9));"
        "io.write(conv.int(true));"
        "io.write('|');"
        "io.write(err.make('boom').name + ':' + err.make('boom').message);"
        "io.write(err.make('x').name + ':' + err.make('x').message);"
        "io.write(err.type('y').name);"
        "io.write(err.range('z').name);",
        "7|Array|33|4231|Error:boomError:xTypeErrorRangeError");
    checkParity("io.write(conv.len(1));");
    checkParity("io.write(conv.int(nil));");
    checkParity("io.write(conv.len('a'), 2);");
}

APX_TEST(vm_parity_clock_aliases) {
    checkProgram(
        "io.write(clock.epoch() > 0);"
        "io.write(conv.len(clock.today()) == 10);"
        "io.write(conv.len(clock.now()) == 19);",
        "truetruetrue");
}

APX_TEST(vm_parity_csv_objects_and_fs_json) {
    const std::string file = "apex3_csv_objects.json";
    std::remove(file.c_str());
    checkProgram(
        "let objs = csv.objects('name,age\\nAda,30\\nBob,25');"
        "io.write(conv.len(objs));"
        "io.write(json.write(objs[0]));"
        "io.write(csv.fromObjects(objs));"
        "fs.writeJson(\"" + file + "\", objs[0]);"
        "io.write(json.write(fs.readJson(\"" + file + "\")));",
        "2[[\"name\",\"Ada\"],[\"age\",\"30\"]]name,age\r\nAda,30\r\nBob,25"
        "[[\"name\",\"Ada\"],[\"age\",\"30\"]]");
    std::remove(file.c_str());
}

APX_TEST(vm_parity_json_helpers) {
    checkProgram(
        "let a = json.read('{\"x\":1,\"y\":2}');"
        "let b = json.read('{\"y\":9,\"z\":3}');"
        "io.write(json.write(json.keys(a)));"
        "io.write(json.write(json.values(a)));"
        "io.write(json.write(json.merge(a, b)));"
        "io.write(json.write(json.keys(a)));",
        "[\"x\",\"y\"][1,2][[\"x\",1],[\"y\",9],[\"z\",3]][\"x\",\"y\"]");
}

APX_TEST(vm_parity_math_aggregate_helpers) {
    checkProgram(
        "io.write(math.sum([1, 2, 3]));"
        "io.write(math.avg([1, 2, 3, 4]));"
        "io.write(math.median([3, 1, 2]));"
        "io.write(math.median([1, 2, 3, 4]));"
        "io.write(math.sum([]));"
        "io.write(math.avg([]));"
        "io.write(math.median([]));",
        "62.522.5000");
}

APX_TEST(vm_parity_arr_helpers) {
    checkProgram(
        "let a = [1, 2, 2, 3, 1];"
        "io.write(json.write(arr.unique(a)));"
        "io.write(conv.str(arr.first(a)) + ':' + conv.str(arr.last(a)));"
        "io.write(json.write(arr.flatten([1, [2, 3], 4])));"
        "io.write(json.write(arr.chunk([1, 2, 3, 4, 5], 2)));"
        "io.write(json.write(arr.zip([1, 2], ['a', 'b', 'c'])));"
        "io.write(arr.first([]) == nil);"
        "io.write(arr.last([]) == nil);",
        "[1,2,3]1:1[1,2,3,4][[1,2],[3,4],[5]][[1,\"a\"],[2,\"b\"]]truetrue");
}

APX_TEST(vm_parity_text_helpers) {
    checkProgram(
        "io.write(text.camel(\"hello world\"));"
        "io.write(text.camel(\"Hello-WORLD foo\"));"
        "io.write(text.snake(\"HelloWorld foo_bar\"));"
        "io.write(text.reverse(\"abcde\"));"
        "io.write(text.format(\"{}-{}!\", \"a\", 2));"
        "let w = text.words(\"a b,c\"); io.write(conv.len(w)); io.write(w[0]); io.write(w[2]);"
        "let l = text.lines(\"a\\r\\nb\\nc\"); io.write(conv.len(l)); io.write(l[1]);",
        "helloWorldhelloWorldFoohello_world_foo_baredcbaa-2!3ac3b");
    checkParity("text.format(\"{}\");");
    checkParity("text.camel(1);");
}

APX_TEST(vm_parity_path_join_and_fs_append_alias) {
    const std::string file = "apex3_fs_append_alias.txt";
    std::remove(file.c_str());
    checkProgram(
        "fs.write(\"" + file + "\", \"a\");"
        "fs.append(\"" + file + "\", \"b\");"
        "io.write(fs.read(\"" + file + "\"));"
        "io.write(path.join(\"a\", \"b\"));"
        "io.write(path.join(\"a/\", \"/b\"));",
        "aba/ba//b");
    std::remove(file.c_str());
}

APX_TEST(vm_parity_cache_namespace) {
    checkProgram(
        "cache.clear();"
        "cache.set('k', 'v', 0);"
        "io.write(cache.get('k'));"
        "io.write(conv.str(cache.has('k')));"
        "io.write(conv.str(cache.del('k')));"
        "io.write(conv.str(cache.get('k') == nil));"
        "io.write(conv.str(cache.del('k')));",
        "vtruetruetruefalse");
}

APX_TEST(vm_parity_session_shortcuts) {
    checkProgram(
        "sessions.set('k', 'v');"
        "io.write(sessions.get('k'));"
        "io.write(conv.str(sessions.has('k')));"
        "io.write(conv.str(sessions.id() == ''));",
        "vtruetrue");
}

APX_TEST(vm_parity_crypto_uuid_sign_check) {
    checkProgram(
        "let sig = crypto.sign('key', 'msg');"
        "io.write(conv.str(conv.len(sig) == 64));"
        "io.write(conv.str(crypto.check('key', 'msg', sig)));"
        "io.write(conv.str(crypto.check('key', 'msg2', sig)));"
        "io.write(conv.str(conv.len(crypto.uuid()) == 36));",
        "truetruefalsetrue");
}

APX_TEST(vm_parity_cron_cancel_and_ws_rooms) {
    checkProgram(
        "io.write(conv.str(cron.cancel(999999)));"
        "io.write(conv.str(conv.len(ws.room('x')) == 0));"
        "io.write(conv.str(ws.join(999999, 'x')));"
        "io.write(conv.str(ws.leave(999999, 'x')));",
        "falsetruefalsefalse");
}

APX_TEST(vm_parity_arr_derived_helpers) {
    checkProgram(
        "fn keyOf(x) { return conv.str(x); }"
        "fn identity(x) { return x; }"
        "fn overOne(x) { return x > 1; }"
        "let a = [3, 1, 2, 1];"
        "io.write(json.write(arr.groupBy(a, keyOf)));"
        "io.write(json.write(arr.flatMap([[1, 2], [3]], identity)));"
        "io.write(conv.str(arr.count(a, overOne)));"
        "io.write(json.write(arr.partition(a, overOne)));"
        "io.write(json.write(arr.union([1, 2], [2, 3])));"
        "io.write(json.write(arr.intersect([1, 2], [2, 3])));"
        "io.write(json.write(arr.diff([1, 2], [2, 3])));"
        "io.write(json.write(arr.range(2, 5)));"
        "io.write(conv.str(conv.len(arr.shuffle([1, 2, 3], 1)) == 3));"
        "io.write(conv.str(json.write(arr.shuffle([1, 2, 3], 1)) == "
                  "json.write(arr.shuffle([1, 2, 3], 1))));",
        "[[\"3\",[3]],[\"1\",[1,1]],[\"2\",[2]]][1,2,3]2[[3,2],[1,1]]"
        "[1,2,3][2][1][2,3,4]truetrue");
    checkParity("fn keyOf(x) { return conv.str(x); } arr.groupBy([1], keyOf);");
    checkParity("arr.groupBy([1], 1);");
}

APX_TEST(vm_parity_math_derived_helpers) {
    checkProgram(
        "io.write(math.variance([1, 2, 3, 4]));"
        "io.write(math.roundTo(math.stddev([1, 2, 3, 4]), 3));"
        "io.write(math.percentile([1, 2, 3, 4], 50));"
        "io.write(conv.str(math.gcd(12, 18)));"
        "io.write(conv.str(math.lcm(4, 6)));"
        "io.write(math.roundTo(1.23456, 2));",
        "1.251.1182.56121.23");
    checkParity("math.gcd(1.5, 2);");
}

APX_TEST(vm_parity_text_and_clock_helpers) {
    checkProgram(
        "io.write(text.title('hello world'));"
        "io.write(conv.str(text.count('banana', 'na')));"
        "io.write(json.write(text.match('a1 b2', '[0-9]+')));"
        "io.write(conv.str(clock.diff(0, 3600)));"
        "io.write(clock.iso(0));",
        "Hello World2[\"1\",\"2\"]36001970-01-01T00:00:00Z");
    checkParity("io.write(conv.str(clock.weekday(0)));");
    checkParity("io.write(clock.fromEpoch(0));");
    checkParity("text.match('abc', '[');");
}

APX_TEST(vm_parity_json_field_helpers) {
    checkProgram(
        "let o = json.read('{\"a\":1}');"
        "io.write(conv.str(json.has(o, 'a')));"
        "io.write(conv.str(json.get(o, 'a')));"
        "io.write(conv.str(json.get(o, 'b', 9)));"
        "json.set(o, 'b', 2);"
        "io.write(json.write(o));"
        "io.write(conv.str(json.del(o, 'a')));"
        "io.write(json.write(o));",
        "true19[[\"a\",1],[\"b\",2]]true[[\"b\",2]]");
}

APX_TEST(vm_parity_fs_lines_and_move) {
    const std::string file = "apex3_lines_test.txt";
    const std::string moved = "apex3_lines_moved.txt";
    std::remove(file.c_str());
    std::remove(moved.c_str());
    checkProgram(
        "fs.writeLines('" + file + "', ['a', 'b']);"
        "io.write(json.write(fs.readLines('" + file + "')));"
        "io.write(conv.str(fs.move('" + file + "', '" + moved + "')));"
        "io.write(conv.str(fs.has('" + moved + "')));",
        "[\"a\",\"b\"]truetrue");
    std::remove(file.c_str());
    std::remove(moved.c_str());
}

APX_TEST(vm_parity_cache_rate_sessions_introspection) {
    checkProgram(
        "cache.clear();"
        "cache.set('x', '1', 0);"
        "io.write(conv.str(conv.len(cache.keys()) == 1));"
        "io.write(conv.str(cache.size() == 1));"
        "io.write(conv.str(cache.ttl('x') == -1));"
        "io.write(conv.str(cache.ttl('none') == 0));"
        "rate.clear('r');"
        "io.write(conv.str(rate.limit('r', 1, 60)));"
        "io.write(conv.str(rate.peek('r', 60)));"
        "io.write(conv.str(rate.clear('r')));"
        "io.write(conv.str(rate.peek('r', 60)));"
        "sessions.set('k', 'v');"
        "io.write(conv.str(sessions.del('k')));"
        "io.write(conv.str(sessions.del('k')));"
        "sessions.set('a', '1');"
        "io.write(conv.str(sessions.clear()));",
        "truetruetruetruetrue1true0truefalsetrue");
}

APX_TEST(vm_parity_req_res_and_xml_accessors) {
    checkProgram(
        "io.write(conv.str(req.form('none') == ''));"
        "io.write(conv.str(req.file('none') == nil));"
        "io.write(conv.str(req.cookie('none') == ''));"
        "io.write(conv.str(req.ip() == ''));"
        "io.write(conv.str(req.userAgent() == ''));"
        "io.write(conv.str(typeof(res.redirect) == 'function'));"
        "io.write(conv.str(typeof(res.cookie) == 'function'));"
        "io.write(conv.str(typeof(res.type) == 'function'));"
        "let n = xml.read('<root a=\"1\"><child>hi</child></root>');"
        "io.write(xml.name(n));"
        "io.write(xml.attr(n, 'a'));"
        "io.write(xml.text(xml.get(n, 'child')));"
        "io.write(conv.str(conv.len(xml.children(n)) == 1));",
        "truetruetruetruetruetruetruetrueroot1hitrue");
    checkParity("xml.read('not xml');");
    checkParity("net.patch(1);");
    checkParity("net.head(1);");
}

APX_TEST(vm_parity_app_config_and_request_accessors) {
    checkProgram(
        "io.write(conv.str(conv.len(app.config()) == 11));"
        "io.write(req.header('X-None') == '');"
        "io.write(req.query('none') == '');"
        "io.write(req.body() == '');"
        "io.write(req.method() == '');"
        "io.write(req.path() == '');"
        "io.write(conv.str(log.audit('test')));",
        "truetruetruetruetruetrue[AUDIT] test\ntrue");
}

APX_TEST(vm_parity_qs_and_url_live_helpers) {
    checkProgram(
        "io.write(json.write(qs.parse('a=1&b=hello+world&a=2&bad=%ZZ&empty')));"
        "io.write(qs.stringify([['a', 'x y'], ['b', 'z']]));"
        "io.write('|');"
        "io.write(json.write(url.parse('HTTPS://user:secret@Example.COM:8443/a/b?x=1&y=two#top')));"
        "io.write(url.build(json.read('[[\"scheme\",\"https\"],[\"host\",\"example.com\"],"
        "[\"port\",\"8443\"],[\"path\",\"/a\"],[\"query\",\"x=1\"],[\"fragment\",\"top\"]]')));",
        "[[\"a\",\"1\"],[\"b\",\"hello world\"],[\"a\",\"2\"],[\"bad\",\"%ZZ\"],[\"empty\",\"\"]]"
        "a=x+y&b=z|"
        "[[\"scheme\",\"https\"],[\"host\",\"example.com\"],[\"port\",\"8443\"],"
        "[\"path\",\"/a/b\"],[\"query\",\"x=1&y=two\"],[\"fragment\",\"top\"]]"
        "https://example.com:8443/a?x=1#top");
    checkParity("qs.stringify([['a']]);");
    checkParity("url.build([['unknown', 'x']]);");
}

APX_TEST(vm_parity_cache_counter_and_ttl) {
    checkProgram(
        "cache.clear();"
        "io.write(conv.str(cache.incr('hits') == 1));"
        "io.write(conv.str(cache.incr('hits', 4) == 5));"
        "io.write(conv.str(cache.get('hits') == '5'));"
        "io.write(conv.str(cache.ttl('hits') == -1));"
        "io.write(conv.str(cache.expire('hits', 60)));"
        "io.write(conv.str(cache.ttl('hits') > 0));"
        "io.write(conv.str(cache.expire('none', 60)));"
        "cache.clear();",
        "truetruetruetruetruetruefalse");
    checkParity("cache.set('bad', 'x', 0); cache.incr('bad');");
}

APX_TEST(vm_parity_cache_file_snapshot) {
    const std::string file = "apex3_cache_snapshot.json";
    std::remove(file.c_str());
    checkProgram(
        "cache.clear();"
        "cache.set('b', 'two', 0);"
        "cache.set('a', 'one', 0);"
        "io.write(conv.str(cache.save('" + file + "')));"
        "io.write(fs.read('" + file + "'));"
        "cache.clear();"
        "io.write(conv.str(cache.size() == 0));"
        "io.write(conv.str(cache.load('" + file + "')));"
        "io.write(cache.get('a'));"
        "io.write(cache.get('b'));"
        "io.write(conv.str(cache.ttl('a') == -1));"
        "io.write(conv.str(cache.load('apex3_missing_snapshot.json') == false));"
        "cache.clear();",
        "true[[\"a\",\"one\",-1],[\"b\",\"two\",-1]]truetrue"
        "onetwotruetrue");
    std::remove(file.c_str());
    checkParity("cache.save(1);");
    checkParity("cache.load(1);");
}

APX_TEST(vm_parity_request_globals_include_body) {
    RequestData request;
    request.method = "POST";
    request.path = "/submit";
    request.query = "a=1";
    request.body = "name=ali&surname=veli";
    request.headers.push_back(std::make_pair("Content-Type", "text/plain"));
    checkProgramWithRequest(
        "io.write(request.method); io.write('|');"
        "io.write(request.path); io.write('|');"
        "io.write(request.query); io.write('|');"
        "io.write(request.body); io.write('|');"
        "io.write(request.headers[0]);",
        "POST|/submit|a=1|name=ali&surname=veli|Content-Type: text/plain",
        request);
}

APX_TEST(vm_parity_req_proxy_metadata) {
    RequestData request;
    request.method = "GET";
    request.path = "/products";
    request.query = "a=1";
    request.headers.push_back(std::make_pair("Host", "origin.example:8080"));
    request.headers.push_back(
        std::make_pair("X-Forwarded-Proto", "https, http"));
    request.headers.push_back(
        std::make_pair("X-Forwarded-Host", "proxy.example"));
    checkProgramWithRequest(
        "io.write(req.protocol()); io.write('|');"
        "io.write(req.host()); io.write('|');"
        "io.write(req.secure()); io.write('|');"
        "io.write(req.url());",
        "https|proxy.example|true|/products?a=1",
        request);
}

APX_TEST(vm_parity_req_query_url_decode) {
    RequestData request;
    request.query = "q=hello%20world&x=a%2Bb";
    checkProgramWithRequest(
        "io.write(req.query('q')); io.write('|');"
        "io.write(req.query('x')); io.write('|');"
        "io.write(query('q'));",
        "hello world|a+b|hello world",
        request);
}

APX_TEST(legacy_globals_still_work_in_both_engines) {
    checkProgram(
        "Write(str(len('abc')) + '|' + str(int('42')) + '|' +"
        "Error('x').name + '|' + str(typeof setTimeout));",
        "3|42|Error|function");
}

APX_TEST(vm_parity_req_files_and_session_flash) {
    RequestData request;
    RequestData::FilePart file;
    file.name = "avatar";
    file.filename = "a.txt";
    file.contentType = "text/plain";
    file.data = "DATA";
    request.files.push_back(file);
    checkProgramWithRequest(
        "io.write(json.write(req.files())); io.write('|');"
        "io.write(conv.str(sessions.has('_last_activity')));"
        "sessions.touch();"
        "io.write(conv.str(sessions.has('_last_activity'))); io.write('|');"
        "sessions.flashSet('m', 'hello');"
        "io.write(sessions.flashGet('m')); io.write('|');"
        "io.write(sessions.flashGet('m'));",
        "[\"a.txt\"]|falsetrue|hello|", request);
    checkParity("sessions.flashSet(1, 2);");
    checkParity("sessions.flashGet(1);");
}

APX_TEST(vm_parity_log_timers_and_net_json_registration) {
    checkProgram(
        "io.write(conv.str(log.timeEnd('apex3_missing_timer') == -1));"
        "log.time('apex3_timer_test');"
        "io.write(conv.str(log.timeEnd('apex3_timer_test') >= 0));"
        "io.write(conv.str(log.timeEnd('apex3_timer_test') == -1));"
        "io.write(conv.str(typeof net.json == 'function'));",
        "truetruetruetrue");
    checkParity("net.json();");
    checkParity("net.json(1);");
}

APX_TEST(vm_parity_phase42_json_path_url_mail) {
    checkProgram(
        "io.write(json.pretty('{\"a\":1,\"b\":[1,2]}'));"
        "let a = json.read('[[\"x\",1]]');"
        "io.write(conv.str(json.write(json.clone(a)) == json.write(a)));"
        "io.write(conv.str(path.isAbs('a') == false));"
        "io.write(conv.str(conv.len(path.abs('a')) > 0));"
        "io.write(path.relative('/a/b', '/a/c'));"
        "io.write(conv.str(conv.len(path.sep()) == 1));"
        "io.write(url.join('http://x/a/b', '../c'));"
        "io.write(url.encodeQuery([['a', 'x y'], ['b', '+']]));"
        "io.write(conv.str(mail.validate('a@b.com')));"
        "io.write(conv.str(mail.validate('nope')));",
        "{\n  \"a\": 1,\n  \"b\": [\n    1,\n    2\n  ]\n}"
        "truetruetrue../ctruehttp://x/ca=x+y&b=%2Btruefalse");
}

APX_TEST(vm_parity_phase42_cron_i18n_test_regex_cache) {
    checkProgram(
        "fn noop() { }"
        "fn cached() { return 'cached'; }"
        "io.write(conv.str(cron.once('1h', noop) >= 0));"
        "io.write(i18n.locale());"
        "io.write(conv.str(i18n.has('__missing_phase42__') == false));"
        "io.write(conv.str(test.contains('abcdef', 'cd')));"
        "io.write(conv.str(test.contains([1, 2], 2)));"
        "fn boom() { throw 'x'; }"
        "io.write(conv.str(test.throws(boom)));"
        "fn calm() { return 1; }"
        "io.write(conv.str(test.throws(calm) == false));"
        "io.write(conv.str(regex.test('abc123', '[0-9]+')));"
        "io.write(json.write(regex.match('a1 b2', '[0-9]+')));"
        "io.write(regex.replace('a1b2', '[0-9]', 'X'));"
        "io.write(json.write(regex.split('a,b;c', '[,;]')));"
        "cache.del('phase42');"
        "io.write(cache.remember('phase42', 0, cached));"
        "io.write(cache.get('phase42'));"
        "cache.del('phase42');",
        "trueentruetruetruetruetruetrue"
        "[\"1\"]aXbX[\"a\",\"b\",\"c\"]cachedcached");
}

APX_TEST(vm_parity_phase42_res_req_fs_safe_write) {
    const std::string file = "apex3_phase42_res.txt";
    const std::string safe = "apex3_phase42_safe.txt";
    std::remove(file.c_str());
    std::remove(safe.c_str());
    checkProgram(
        "fs.write('" + file + "', 'DATA');"
        "res.file('" + file + "');"
        "res.download('" + file + "', 'named.txt');"
        "io.write(conv.str(fs.safeWrite('" + safe + "', 'S')));"
        "io.write(fs.read('" + safe + "'));"
        "io.write(conv.str(fs.safeWrite('../phase42_escape.txt', 'X') == false));",
        "DATADATAtrueStrue");
    std::remove(file.c_str());
    std::remove(safe.c_str());

    RequestData request;
    request.headers.push_back(
        std::make_pair("Accept", "application/json, text/plain;q=0.9"));
    request.headers.push_back(
        std::make_pair("Content-Type", "application/json; charset=utf-8"));
    checkProgramWithRequest(
        "io.write(conv.str(req.accepts('application/json')));"
        "io.write(conv.str(req.accepts('text/html')));"
        "io.write(conv.str(req.isJson()));",
        "truefalsetrue", request);
}

APX_TEST(vm_parity_phase42_db_count_exists_upsert) {
    const std::string file = "apex3_phase42_db.db";
    const std::string code =
        "let c = db.open('sqlite:" + file + "');"
        "db.exec(c, 'CREATE TABLE t (id INTEGER PRIMARY KEY, name TEXT)');"
        "io.write(db.upsert(c, 't', [['id', 1], ['name', 'a']]));"
        "io.write(db.count(c, 'SELECT COUNT(*) AS n FROM t'));"
        "io.write(conv.str(db.exists(c, 'SELECT id FROM t WHERE id = ?', [1])));"
        "io.write(db.upsert(c, 't', [['id', 1], ['name', 'b']]));"
        "io.write(db.count(c, 'SELECT COUNT(*) AS n FROM t WHERE name = ?', "
                 "['b']));"
        "io.write(conv.str(db.count(c, 'SELECT name FROM t WHERE id = ?', "
                 "[9]) == 0));";
    auto expect = [&](const std::string& source, const std::string& expected) {
        std::remove(file.c_str());
        Diagnostics treeDiag;
        APX_CHECK_EQ(runTree(source, treeDiag), expected);
        APX_CHECK_EQ(treeDiag.count(), static_cast<std::size_t>(0));
        std::remove(file.c_str());
        Diagnostics vmDiag;
        APX_CHECK_EQ(runVm(source, vmDiag), expected);
        APX_CHECK_EQ(vmDiag.count(), static_cast<std::size_t>(0));
    };
    expect(code, "11true11true");
    checkParity(code, ImportResolver(), file);
    std::remove(file.c_str());
}

APX_TEST(vm_parity_phase42_arr_sort_unique_extremes) {
    checkProgram(
        "fn k(x) { return x; }"
        "io.write(json.write(arr.sortBy([3, 1, 2], k)));"
        "fn bySecond(p) { return p[1]; }"
        "io.write(json.write(arr.uniqueBy([['a', 1], ['b', 1], ['c', 2]], "
                 "bySecond)));"
        "io.write(arr.min([3, 1, 2]));"
        "io.write(arr.max([3, 1, 2]));"
        "fn lenOf(s) { return conv.len(s); }"
        "io.write(arr.min(['aaa', 'b'], lenOf));"
        "io.write(arr.max(['aaa', 'b'], lenOf));"
        "io.write(conv.str(arr.min([]) == nil));"
        "io.write(conv.str(arr.max([]) == nil));",
        "[1,2,3][[\"a\",1],[\"c\",2]]13baaatruetrue");
    checkParity("fn k(x) { return x; } arr.sortBy([1], k);");
    checkParity("arr.sortBy([1], 2);");
    checkParity("arr.min([1], 2);");
}

APX_TEST(vm_parity_phase42_ws_and_crypto_helpers) {
    std::string code =
        "io.write(conv.str(conv.len(ws.roomClients('phase42')) == 0));"
        "io.write(conv.str(ws.join(999999, 'phase42') == false));"
        "io.write(conv.str(conv.len(ws.roomClients('phase42')) == 0));"
        "io.write(conv.str(ws.disconnect(999999) == false));"
        "io.write(conv.str(conv.len(crypto.pbkdf2('pw', 'salt', 10, 16)) == 32));"
        "io.write(conv.str(crypto.pbkdf2('pw', 'salt', 10, 16) == "
        "crypto.pbkdf2('pw', 'salt', 10, 16)));";
    std::string expected = "truetruetruetruetruetrue";
#ifdef APEX3_WITH_TLS
    code += "let p = crypto.aesEncrypt('secret', "
            "'000102030405060708090a0b0c0d0e0f');"
            "io.write(conv.str(crypto.aesDecrypt(p, "
            "'000102030405060708090a0b0c0d0e0f') == 'secret'));";
    expected += "true";
#endif
    checkProgram(code, expected);
    checkParity("crypto.pbkdf2('pw', 'salt', 0, 16);");
    checkParity("crypto.aesEncrypt('x', 'zz');");
}

APX_TEST(vm_parity_phase42_tpl_and_upload_meta) {
    checkProgram(
        "io.write(tpl.render('Hello {{name}}!', [['name', 'Ada']]));"
        "io.write(tpl.render('<{{x}}>', [['x', '<b>']]));",
        "Hello Ada!<&lt;b&gt;>");

    RequestData request;
    RequestData::FilePart file;
    file.name = "avatar";
    file.filename = "a.txt";
    file.contentType = "text/plain";
    file.data = "DATA";
    request.files.push_back(file);
    checkProgramWithRequest(
        "let m = upload.meta('avatar');"
        "io.write(json.write(m));"
        "io.write(conv.str(upload.meta('none') == nil));",
        "[[\"filename\",\"a.txt\"],[\"contentType\",\"text/plain\"],"
        "[\"size\",\"4\"]]true", request);
}

APX_TEST(vm_parity_phase42_argument_validation) {
    checkParity("json.pretty(1);");
    checkParity("path.abs(1);");
    checkParity("path.isAbs(1);");
    checkParity("path.relative('a', 1);");
    checkParity("url.join('a', 1);");
    checkParity("url.encodeQuery(1);");
    checkParity("mail.validate(1);");
    checkParity("cron.once('nope', fn noop() { });");
    checkParity("cron.once('1s', 1);");
    checkParity("i18n.has(1);");
    checkParity("test.contains(1, 2);");
    checkParity("test.throws(1);");
    checkParity("regex.test('x', '[');");
    checkParity("regex.replace('x', '[', 'y');");
    checkParity("regex.split('x', '[');");
    checkParity("cache.remember('k', 0, 1);");
    checkParity("res.file(1);");
    checkParity("res.download();");
    checkParity("req.accepts(1);");
    checkParity("fs.safeWrite(1, 'x');");
    checkParity("db.count(1, 'SELECT 1');");
    checkParity("db.exists('x', 'SELECT 1');");
    checkParity("db.upsert(1, 't', []);");
    checkParity("arr.uniqueBy([1], 2);");
    checkParity("ws.disconnect('x');");
    checkParity("crypto.aesDecrypt('zz', 'zz');");
    checkParity("tpl.render('x', 1);");
    checkParity("upload.meta(1);");
}

APX_TEST(vm_parity_phase42_regressions) {
    checkProgram(
        "fn identity(v) { return v; }"
        "io.write(json.write(arr.sortBy([10,'9',2], identity)));"
        "io.write(json.write(arr.min([10,'9',2], identity)));"
        "io.write(json.write(arr.max([10,'9',2], identity)));"
        "io.write(url.join('http://x/a/b', '/c'));"
        "io.write(conv.str(cron.once('1h', path.sep) >= 0));"
        "io.write(conv.str(test.throws(path.sep)));"
        "cache.del('phase42native');"
        "io.write(conv.str(cache.remember('phase42native', 0, path.sep) == path.sep()));"
        "cache.del('phase42native');"
        "let saved = nil;"
        "fn boom() {"
        "  let kept = 'kept';"
        "  fn inner() { return kept; }"
        "  saved = inner;"
        "  throw 'x';"
        "}"
        "io.write(conv.str(test.throws(boom)));"
        "io.write(saved());",
        "[2,10,\"9\"]2\"9\"http://x/ctruefalsetruetruekept");

    RequestData request;
    request.headers.push_back(
        std::make_pair("Accept", "application/json;q=0, text/plain;q=0.5"));
    request.headers.push_back(
        std::make_pair("Content-Type", "application/jsonp"));
    checkProgramWithRequest(
        "io.write(conv.str(req.accepts('application/json')));"
        "io.write(conv.str(req.accepts('text/plain')));"
        "io.write(conv.str(req.isJson()));",
        "falsetruefalse", request);

    checkParity("let c = db.open(':memory:'); db.count(c, 'SELECT 1', 1);");
    checkParity("let c = db.open(':memory:'); db.exists(c, 'SELECT 1', 1);");
    checkParity("res.file('../outside.txt');");
    checkParity("res.download('../outside.txt', 'a.txt');");
}

APX_TEST(vm_parity_phase44_request_and_response) {
    RequestData request;
    request.method = "POST";
    request.path = "/save";
    request.params.push_back(std::make_pair("a", "1"));
    request.form.push_back(std::make_pair("b", "2"));
    request.form.push_back(std::make_pair("a", "9"));
    request.headers.push_back(std::make_pair("Accept", "text/plain"));
    request.cookies["sid"] = "abc";
    checkProgramWithRequest(
        "io.write(req.input('a'));"
        "io.write(conv.str(req.input('missing') == nil));"
        "io.write(json.write(req.all()));"
        "io.write(json.write(req.headers()));"
        "io.write(json.write(req.cookies()));",
        "9true[[\"a\",\"9\"],[\"b\",\"2\"]][[\"Accept\",\"text/plain\"]]"
        "[[\"sid\",\"abc\"]]", request);
    checkProgram(
        "io.write(conv.str(res.noCache()));"
        "io.write(conv.str(res.securityHeaders()));"
        "io.write(conv.str(res.clearCookie('sid')));"
        "io.write(conv.str(res.render('../outside', []) == false));",
        "truetruetruetrue");
    const std::string viewDir = "views";
    const std::string view = fs::join(viewDir, "apex3_phase44_view.apex3");
    const bool createdViewDir = !fs::exists(viewDir);
    fs::createDirectories(viewDir);
    fs::writeFileBytes(view, "hello={{name}}");
    checkProgram(
        "io.write(conv.str(tpl.exists('apex3_phase44_view')));"
        "io.write(conv.str(res.render('apex3_phase44_view', [['name','Ada']])));",
        "truehello=Adatrue");
    std::remove(view.c_str());
    if (createdViewDir) fs::removeDirectoryRecursive(viewDir);
}

APX_TEST(vm_parity_phase44_app_validation_and_text) {
    checkProgram(
        "io.write(conv.str(json.has(app.health(), 'status')));"
        "io.write(json.get(app.health(), 'status'));"
        "io.write(app.setting('server.host'));"
        "io.write(conv.str(app.setting('missing.key') == nil));"
        "io.write(conv.str(app.debug() == false));"
        "io.write(conv.str(json.has(app.metrics(), 'requests')));"
        "io.write(conv.str(json.has(app.metrics(), 'errors')));",
        "trueok127.0.0.1truetruetruetrue");
    checkProgram(
        "io.write(json.write(check.validate("
        "  [['email','email'],['name','required;min:3']],"
        "  [['email','bad'],['name','ab']])));"
        "io.write(html.sanitize('<b>\"x\"</b>'));"
        "io.write(text.mask('123456789', 4));"
        "io.write(text.normalize('  a   b \\n c '));"
        "io.write(json.path('{\"a\":{\"b\":[1,2]}}', 'a.b.1'));"
        "io.write(conv.str(json.path('{\"a\":1}', 'missing') == nil));"
        "io.write(conv.str(json.path('+', 'a') == nil));"
        "io.write(conv.str(json.path('1.2.3', 'a') == nil));",
        "[[\"email\",\"email\"],[\"name\",\"min:3\"]]"
        "&lt;b&gt;&quot;x&quot;&lt;/b&gt;*****6789a b c2truetruetrue");
    checkProgram(
        "let rows = [[['id','a'],['name','A']],[['id','b'],['name','B']]];"
        "io.write(json.write(arr.pluck(rows, 'id')));"
        "io.write(json.write(arr.indexBy(rows, 'id')));"
        "io.write(conv.str(arr.pluck(rows, 'missing')[0] == nil));",
        "[\"a\",\"b\"]"
        "[[\"a\",[[\"id\",\"a\"],[\"name\",\"A\"]]],"
        "[\"b\",[[\"id\",\"b\"],[\"name\",\"B\"]]]]true");
    // More than one GC threshold's worth of intermediate VM objects; the
    // helper must keep every entry reachable while building the result.
    checkProgram(
        "let rows = [];"
        "for (let i = 0; i < 1100; i = i + 1) {"
        "  arr.put(rows, i, [['id', conv.str(i)]]);"
        "}"
        "let indexed = arr.indexBy(rows, 'id');"
        "io.write(conv.str(conv.len(indexed) == 1100));"
        "io.write(indexed[1099][0]);",
        "true1099");
}

APX_TEST(vm_parity_phase44_database_helpers) {
    checkProgram(
        "let c = db.open('sqlite:');"
        "db.exec(c, 'CREATE TABLE t (id INTEGER, name TEXT)');"
        "io.write(conv.str(db.execMany(c, "
        "  'INSERT INTO t (id, name) VALUES (?, ?)', "
        "  [[1,'a'],[2,'b']]) == 2));"
        "let page = db.paginate(c, 'SELECT id, name FROM t ORDER BY id', 1, 1);"
        "io.write(json.get(page[0], 'total'));"
        "io.write(json.get(page[0], 'pages'));"
        "io.write(conv.str(conv.len(page[1]) == 2));",
        "true22true");
}

APX_TEST(vm_parity_phase44_filesystem_and_crypto) {
    const std::string file = "apex3_phase44_atomic.txt";
    const std::string dir = "apex3_phase44_dir";
    std::remove(file.c_str());
    checkProgram(
        "io.write(conv.str(fs.atomicWrite('" + file + "', 'DATA')));"
        "io.write(fs.read('" + file + "'));"
        "io.write(conv.str(fs.size('" + file + "') == 4));"
        "io.write(conv.str(fs.size('apex3_missing_phase44') == -1));"
        "io.write(conv.str(fs.ensureDir('" + dir + "')));"
        "io.write(conv.str(conv.len(fs.temp('pfx_')) > 0));"
        "io.write(conv.str(text.has(fs.temp('pfx_'), 'pfx_')));",
        "trueDATAtruetruetruetruetrue");
    std::remove(file.c_str());
    fs::removeDirectoryRecursive(dir);

    checkProgram(
        "let token = crypto.jwtSign('{\"sub\":\"a\"}', 'secret');"
        "io.write(conv.str(conv.len(string.split(token, '.')) == 3));"
        "io.write(conv.str(crypto.jwtVerify(token, 'secret')));"
        "io.write(conv.str(crypto.jwtVerify(token, 'wrong') == false));"
        "io.write(conv.str(crypto.jwtVerify('x.y.z', 'secret') == false));"
        "io.write(conv.str(crypto.jwtVerify("
        "  crypto.jwtSign('not-json', 'secret'), 'secret') == false));"
        "let value = crypto.randomInt(1000);"
        "io.write(conv.str(value >= 0 && value < 1000));",
        "truetruetruetruetruetrue");
}

APX_TEST(vm_parity_phase44_runtime_helpers) {
    checkProgram(
        "io.write(conv.str(conv.len(cron.list()) == 0));"
        "io.write(conv.str(cron.status(999999) == false));"
        "io.write(conv.str(sessions.count() >= 0));"
        "io.write(conv.str(conv.len(sessions.keys()) >= 0));"
        "io.write(conv.str(tpl.exists('../outside') == false));"
        "io.write(conv.str(tpl.setGlobal('phase44', 'G')));"
        "io.write(tpl.render('x={{phase44}}', []));"
        "io.write(i18n.formatDate(0, '%Y'));"
        "io.write(i18n.plural('item', 1));"
        "io.write(i18n.plural('item', 2));"
        "log.with([['a','1']], 'hello');",
        "truetruetruetruetruetruex=G1970itemitem[a=1] hello\n");
    checkProgram(
        "io.write(conv.str(mail.queue([['to','a@b.c'],['subject','s'],"
        "  ['body','b']])));"
        "io.write(conv.str(mail.attach([['to','a@b.c'],['subject','s'],"
        "  ['body','b'],['filename','a.txt'],['data','DATA']]) == false));"
        "io.write(conv.str(mail.template('../outside', []) == false));"
        "io.write(conv.str(mail.template('__missing_phase44__', []) == false));",
        "truetruetruetrue");
}

APX_TEST(vm_parity_phase44_argument_validation) {
    checkParity("req.input(1);");
    checkParity("res.render(1, []);");
    checkParity("res.clearCookie('bad name');");
    checkParity("app.setting(1);");
    checkParity("check.validate(1, []);");
    checkParity("html.sanitize(1);");
    checkParity("db.paginate(1, 'SELECT 1', 1, 10);");
    checkParity("db.execMany(1, 'SELECT 1', []);");
    checkParity("log.with(1, 'x');");
    checkParity("arr.pluck([1], 1);");
    checkParity("arr.indexBy(1, 'x');");
    checkParity("json.path(1, 'a');");
    checkParity("i18n.plural('x', 'y');");
    checkParity("i18n.formatDate();");
    checkParity("crypto.jwtSign(1, 'k');");
    checkParity("crypto.jwtVerify('x', 1);");
    checkParity("crypto.randomInt(0);");
    checkParity("mail.queue(1);");
    checkParity("mail.template(1, []);");
    checkParity("mail.attach(1);");
    checkParity("net.retry();");
    checkParity("fs.atomicWrite(1, 'x');");
    checkParity("fs.size(1);");
    checkParity("cron.status('x');");
    checkParity("tpl.exists(1);");
    checkParity("tpl.setGlobal(1, 'x');");
    checkParity("upload.validate(1, 1, 'txt');");
    checkParity("text.mask('x', 'y');");
    checkParity("text.normalize(1);");
}