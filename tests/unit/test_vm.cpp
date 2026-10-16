#include "test_framework.h"

#include <cstdio>
#include <sstream>
#include <string>
#include <vector>

#include "common/Diagnostics.h"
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
    checkParity("Write(1 + 2 * 3);");
    checkParity("Write(\"n=\" + 5);");
    checkParity("Write(1 / 2);");
    checkParity("Write(6 / 3);");
    checkParity("Write(7 % 3);");
    checkParity("Write(-3 + 1);");
    checkParity("Write(1 < 2 && 3 >= 3);");
    checkParity("Write(0 || \"fallback\");");
    checkParity("Write(1 && 0);");
    checkParity("Write(1 == \"1\");");
    checkParity("Write(nil == nil);");
    checkParity("Write(\"abc\" < \"abd\");");
    checkParity("Write(1 + 0.5);");
}

APX_TEST(vm_parity_sqlite) {
    // DROP TABLE IF EXISTS keeps both engine runs deterministic: the tree run
    // creates the table, the VM run drops and recreates it.
    checkParity(
        "let db = sqlite.open(\"apex3_sqlite_parity.db\");"
        "sqlite.exec(db, \"DROP TABLE IF EXISTS people\");"
        "sqlite.exec(db, \"CREATE TABLE people (id INTEGER, name TEXT)\");"
        "sqlite.exec(db, \"INSERT INTO people VALUES (1, 'Ada')\");"
        "sqlite.exec(db, \"INSERT INTO people VALUES (2, 'Linus')\");"
        "let rows = sqlite.query(db, \"SELECT id, name FROM people"
        " ORDER BY id\");"
        "Write(len(rows));"
        "Write(\" header=\"); Write(rows[0][0]);"
        "Write(\" r1=\"); Write(rows[1][1]);"
        "Write(\" r2=\"); Write(rows[2][0]);"
        "Write(\" hasVersion=\"); Write(sqlite.version() != \"\");"
        "sqlite.close(db);"
        "Write(\" closed\");");
    std::remove("apex3_sqlite_parity.db");
}

APX_TEST(vm_parity_sqlite_errors) {
    // Error messages must be byte-identical across both engines.
    std::remove("apex3_sqlite_err.db");
    checkParity(
        "let db = sqlite.open(\"apex3_sqlite_err.db\");"
        "sqlite.exec(db, \"SELEC broken\");");
    std::remove("apex3_sqlite_err.db");
    checkParity("sqlite.close(99);");
    checkParity("sqlite.open(123);");
    checkParity("let db = sqlite.open(\"apex3_sqlite_err.db\");"
                "sqlite.exec(db, 5);");
    std::remove("apex3_sqlite_err.db");
}

APX_TEST(vm_parity_sqlite_params) {
    // Parameterized exec/query, lastId/changes and transactions. DROP TABLE
    // keeps both engine runs deterministic on the shared database file.
    const char* code =
        "let db = sqlite.open(\"apex3_sqlite_params.db\");"
        "sqlite.exec(db, \"DROP TABLE IF EXISTS t\");"
        "sqlite.exec(db, \"CREATE TABLE t (id INTEGER PRIMARY KEY,"
        " name TEXT, score REAL)\");"
        "sqlite.exec(db, \"INSERT INTO t (name, score) VALUES (?, ?)\","
        " [\"Ada\", 9.5]);"
        "sqlite.exec(db, \"INSERT INTO t (name, score) VALUES (?, ?)\","
        " [\"Linus\", 7.25]);"
        "let rows = sqlite.query(db,"
        " \"SELECT name, score FROM t WHERE id = ?\", [1]);"
        "Write(len(rows)); Write(\"|\"); Write(rows[1][0]);"
        " Write(\"|\"); Write(rows[1][1]);"
        "Write(\"|\"); Write(sqlite.lastId(db));"
        "sqlite.exec(db, \"DELETE FROM t WHERE name = ?\", [\"Linus\"]);"
        "Write(\"|\"); Write(sqlite.changes(db));"
        "let p = sqlite.query(db, \"SELECT ?, ?, ?, ?\","
        " [42, 3.5, \"txt\", nil]);"
        "Write(\"|\"); Write(p[1][0]); Write(\"|\"); Write(p[1][1]);"
        " Write(\"|\"); Write(p[1][2]); Write(\"|\"); Write(p[1][3]);"
        "let b = sqlite.query(db, \"SELECT ?\", [true]);"
        "Write(\"|\"); Write(b[1][0]);"
        "sqlite.begin(db);"
        "sqlite.exec(db, \"INSERT INTO t (name) VALUES (?)\", [\"Tx\"]);"
        "sqlite.rollback(db);"
        "let r1 = sqlite.query(db,"
        " \"SELECT COUNT(*) FROM t WHERE name = 'Tx'\");"
        "Write(\"|\"); Write(r1[1][0]);"
        "sqlite.begin(db);"
        "sqlite.exec(db, \"INSERT INTO t (name) VALUES (?)\", [\"Tx\"]);"
        "sqlite.commit(db);"
        "let r2 = sqlite.query(db,"
        " \"SELECT COUNT(*) FROM t WHERE name = 'Tx'\");"
        "Write(\"|\"); Write(r2[1][0]);"
        "sqlite.close(db);"
        "Write(\"|done\");";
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
        "let db = sqlite.open(\"apex3_sqlite_perr.db\");";
    // placeholder / parameter count mismatch
    checkParity(open + "sqlite.exec(db, \"SELECT ?\", []);");
    checkParity(open + "sqlite.exec(db, \"SELECT ?, ?\", [7]);");
    // parameterized SQL must stay a single statement (trailing INSERT would
    // otherwise be silently dropped)
    checkParity(open + "sqlite.exec(db, \"SELECT 1; SELECT 2\", [1]);");
    // params must be an array of scalar values
    checkParity(open + "sqlite.exec(db, \"SELECT 1\", \"x\");");
    checkParity(open + "sqlite.exec(db, \"SELECT ?\", [[1]]);");
    checkParity(open + "sqlite.query(db, \"SELECT 1\", 5);");
    // a placeholder without a params argument is a count error, not NULL
    checkParity(open + "sqlite.query(db, \"SELECT ?\");");
    // arity
    checkParity("sqlite.exec(1);");
    checkParity("sqlite.query(1, \"x\", [], []);");
    // handle errors on the new members
    checkParity("sqlite.lastId(99);");
    checkParity("sqlite.changes(\"x\");");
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
           "Write(len(rows) + \"|\" + rows[0][1] + \"|\" + rows[1][1] +"
           " \"|\" + db.lastId(c) + \"|\" + db.changes(c) +"
           " \"|\" + db.driver(c) + \"|\" + (len(db.version(c)) > 0));");
    // transactions
    parity(open +
           "db.begin(c); db.exec(c, \"INSERT INTO t (name) VALUES (?)\","
           " [\"z\"]); db.rollback(c);"
           "Write(len(db.query(c, \"SELECT id FROM t\")));"
           "db.begin(c); db.commit(c);");
    // driver inventory
    parity("Write(len(db.drivers()) > 0);");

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
    // unknown driver in the DSN
    parity("db.open(\"oracle:host=db\");");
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
    parity(open + "db.begin(c); db.begin(c);");
    // a closed handle stops working instead of crashing
    parity(open + "db.close(c); db.close(c); db.query(c, \"SELECT 1\");");

    std::remove(file.c_str());
}

APX_TEST(vm_parity_control_flow) {
    checkParity(
        "let x = 10; if (x > 5) { Write(\"big\"); } else { Write(\"small\"); }");
    checkParity("let i = 0; while (i < 3) { Write(i); i = i + 1; }");
    checkParity("for (let i = 0; i < 3; i = i + 1) { Write(i); }");
    checkParity("let x = 1; { let x = 2; Write(x); } Write(x);");
}

APX_TEST(vm_parity_functions) {
    checkParity("fn add(a, b) { return a + b; } Write(add(2, 3));");
    checkParity(
        "fn makeN() { let n = 7; fn get() { return n; } return get; } "
        "Write(makeN()());");
    checkParity(
        "fn make() { let i = 0; fn bump() { i = i + 1; return i; } "
        "return bump; } let c = make(); Write(c()); Write(c());");
    checkParity("fn fact(n) { if (n <= 1) { return 1; } "
                "return n * fact(n - 1); } Write(fact(5));");
    checkParity("fn f() { return; } Write(f());");
    checkParity(
        "fn outer() { fn inner() { return \"ok\"; } return inner; } "
        "Write(outer()());");
}

APX_TEST(vm_parity_try_catch_throw) {
    checkParity("try { throw \"boom\"; } catch (e) { Write(e); }");
    checkParity("try { Write(\"ok\"); } catch (e) { Write(\"no\"); }");
    checkParity("try { let x = nil; let y = x.f; } catch (e) { Write(\"err\"); }");
    checkParity("try { throw 42; } catch (e) { Write(e + 1); }");
    checkParity(
        "fn f() { try { throw \"inner\"; } catch (e) { return e; } } "
        "Write(f());");
    checkParity(
        "try { throw \"a\"; } catch (e) { Write(e); } "
        "try { throw \"b\"; } catch (e) { Write(e); }");
}

APX_TEST(vm_parity_escape) {
    checkParity("Write(esc(\"<b>\"));");
    checkParity("Write(esc(\"&\"));");
    checkParity("Write(esc(\"\\\"\"));");
    checkParity("Write(esc(\"a<b>c&d\"));");
    checkParity("let s = \"<i>\"; Write(esc(s));");
    checkParity("Write(esc(42));");
}

APX_TEST(vm_parity_cookie_session) {
    checkParity("Write(cookie(\"missing\"));");
    checkParity("Write(session(\"missing\"));");
    checkParity("setCookie(\"a\", \"1\"); Write(\"ok\");");
    checkParity("setSession(\"k\", \"v\"); Write(session(\"k\"));");
    checkParity("destroySession(); Write(\"ok\");");
}

APX_TEST(vm_parity_arrays_and_strings) {
    checkParity("let a = [1, 2, 3]; a[1] = 9; Write(a[0] + a[1]);");
    checkParity("let a = [1, 2]; Write(len(a));");
    checkParity("let a = [[1, 2]]; let inner = a[0]; Write(inner[1]);");
    checkParity("Write(len(\"abc\"));");
    checkParity("Write(str(42) + \"!\");");
    checkParity("Write(int(\"42\") + 1);");
    checkParity("Write(\"a\" + 1 + true);");
}

APX_TEST(vm_parity_classes) {
    checkParity(
        "class P { fn __construct(x) { this.x = x; } fn get() { return this.x; } } "
        "let p = new P(5); Write(p.get());");
    checkParity(
        "class A { fn hi() { return \"A\"; } } "
        "class B extends A { fn extra() { return \"!\"; } } "
        "Write(new B().hi() + new B().extra());");
    checkParity(
        "class C { fn n() { return 2; } } let c = new C(); "
        "let f = c.n; Write(f());");
    checkParity(
        "class Point { fn __construct(x, y) { this.x = x; this.y = y; } "
        "fn sum() { return this.x + this.y; } } "
        "let p = new Point(1, 2); p.x = 10; Write(p.sum());");
    checkParity(
        "class NoCtor { fn val() { return 3; } } "
        "Write(new NoCtor().val());");
    checkParity(
        "class A { fn who() { return \"A\"; } } "
        "class B extends A { } Write(new B().who());");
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
    checkParity("import \"greeter.apx3\"; Write(hello());", resolver);
}

APX_TEST(vm_runtime_error_recovers_per_statement) {
    Diagnostics diagnostics;
    std::string out =
        runVm("Write(undefinedVar); Write(1);", diagnostics);
    APX_CHECK_EQ(out, std::string("1"));
    APX_CHECK(diagnostics.hasErrors());
    APX_CHECK_EQ(diagnostics.items()[0].message,
                 std::string("undefined variable 'undefinedVar'"));
    checkParity("Write(undefinedVar); Write(1);");
}

APX_TEST(vm_compile_error_reports_without_crash) {
    Diagnostics diagnostics;
    std::string out = runVm("1 = 2;", diagnostics);
    APX_CHECK_EQ(out, std::string(""));
    APX_CHECK(diagnostics.hasErrors());
    checkParity("1 = 2;");
}

APX_TEST(vm_parity_runtime_messages) {
    checkParity("Write(nil + 1);");
    checkParity("Write(\"a\" - 1);");
    checkParity("Write(1 / 0);");
    checkParity("Write(nope());");
}

APX_TEST(vm_import_runs_module_once) {
    ImportResolver resolver = [](const std::string& path, std::string& content,
                                 std::string& resolved,
                                 std::string& msg) -> bool {
        if (path == "side.apx3") {
            content = "Write(\"load\"); fn ping() { return 1; }";
            resolved = "side.apx3";
            return true;
        }
        msg = "module not found";
        return false;
    };
    checkParity("import \"side.apx3\"; import \"side.apx3\"; "
                "Write(ping());",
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
    Source useSource("use.apex3", "Write(add(2, 3)); Write(g());");
    runProgram(NULL, &vm, useSource, diagnostics);
    APX_CHECK_EQ(out.str(), std::string("57"));
    APX_CHECK_EQ(diagnostics.count(), static_cast<std::size_t>(0));
}

APX_TEST(vm_gc_native_reports_freed_count) {
    Diagnostics diagnostics;
    std::string out =
        runVm("let i = 0; while (i < 200) { let s = \"t\" + i; i = i + 1; } "
              "Write(gc() >= 0);",
              diagnostics);
    APX_CHECK_EQ(out, std::string("true"));
    APX_CHECK_EQ(diagnostics.count(), static_cast<std::size_t>(0));
}

APX_TEST(vm_stdlib_string) {
    Diagnostics diagnostics;
    APX_CHECK_EQ(runVm("Write(string.upper(\"ab\"));", diagnostics),
                 std::string("AB"));
    APX_CHECK_EQ(runVm("Write(string.lower(\"AB\"));", diagnostics),
                 std::string("ab"));
    APX_CHECK_EQ(runVm("Write(string.trim(\"  hi  \"));", diagnostics),
                 std::string("hi"));
    APX_CHECK_EQ(runVm("Write(string.replace(\"a-b\", \"-\", \"+\"));",
                       diagnostics),
                 std::string("a+b"));
    APX_CHECK_EQ(
        runVm("Write(string.join(string.split(\"a,b,c\", \",\"), \"|\"));",
              diagnostics),
        std::string("a|b|c"));
    APX_CHECK_EQ(runVm("Write(string.slice(\"hello\", 1, 2));", diagnostics),
                 std::string("el"));
    APX_CHECK_EQ(runVm("Write(string.indexOf(\"hello\", \"ll\"));", diagnostics),
                 std::string("2"));
    APX_CHECK_EQ(diagnostics.count(), static_cast<std::size_t>(0));
}

APX_TEST(vm_stdlib_array) {
    Diagnostics diagnostics;
    APX_CHECK_EQ(
        runVm("let a = [3, 1, 2]; array.sort(a); "
              "Write(a[0] + a[1] + a[2]);",
              diagnostics),
        std::string("6"));
    APX_CHECK_EQ(runVm("let a = []; array.push(a, 7); array.push(a, 8); "
                       "Write(a[0] + \",\" + a[1]);",
                       diagnostics),
                 std::string("7,8"));
    APX_CHECK_EQ(runVm("let a = [1, 2]; Write(array.pop(a));", diagnostics),
                 std::string("2"));
    APX_CHECK_EQ(runVm("Write(array.indexOf([4, 5], 5));", diagnostics),
                 std::string("1"));
    APX_CHECK_EQ(diagnostics.count(), static_cast<std::size_t>(0));
}

APX_TEST(vm_stdlib_math) {
    Diagnostics diagnostics;
    APX_CHECK_EQ(runVm("Write(math.floor(2.7));", diagnostics),
                 std::string("2"));
    APX_CHECK_EQ(runVm("Write(math.round(2.5));", diagnostics),
                 std::string("3"));
    APX_CHECK_EQ(runVm("Write(math.min(3, 1, 2));", diagnostics),
                 std::string("1"));
    APX_CHECK_EQ(runVm("Write(math.max(3, 9, 4));", diagnostics),
                 std::string("9"));
    APX_CHECK_EQ(runVm("Write(math.pow(2, 10));", diagnostics),
                 std::string("1024"));
    APX_CHECK_EQ(runVm("Write(math.abs(-4));", diagnostics),
                 std::string("4"));
    APX_CHECK_EQ(diagnostics.count(), static_cast<std::size_t>(0));
}

APX_TEST(vm_stdlib_json) {
    Diagnostics diagnostics;
    APX_CHECK_EQ(runVm("Write(json.stringify([1, \"x\", true, nil]));",
                       diagnostics),
                 std::string("[1,\"x\",true,null]"));
    APX_CHECK_EQ(
        runVm("Write(json.stringify(json.parse(\"{\\\"a\\\":1}\")));",
              diagnostics),
        std::string("[[\"a\",1]]"));
    APX_CHECK_EQ(diagnostics.count(), static_cast<std::size_t>(0));
}

APX_TEST(vm_stdlib_time_roundtrip) {
    Diagnostics diagnostics;
    APX_CHECK_EQ(
        runVm("Write(time.format(time.parse(\"2021-02-15 10:00:00\"), "
              "\"%Y-%m-%d %H:%M:%S\"));",
              diagnostics),
        std::string("2021-02-15 10:00:00"));
    APX_CHECK_EQ(diagnostics.count(), static_cast<std::size_t>(0));
}

APX_TEST(vm_http_get_failure_reports_error) {
    Diagnostics diagnostics;
    std::string out =
        runVm("Write(http.get(\"not-a-url\"));", diagnostics);
    APX_CHECK_EQ(out, std::string(""));
    APX_CHECK(diagnostics.hasErrors());
}

APX_TEST(vm_parity_http_verbs) {
    // Signature/type errors are parity-checked without touching the network;
    // the connect-refused case uses loopback port 1 (instant, no DNS lookup).
    checkParity("http.get(123);");
    checkParity("http.get(\"u\", \"x\");");
    checkParity("http.post();");
    checkParity("http.post(\"u\", 5);");
    checkParity("http.put(\"u\", \"b\", \"h\");");
    checkParity("http.delete(1);");
    checkParity("http.request(\"POST\");");
    checkParity("http.request(1, \"http://x\");");
    checkParity("http.request(\"POST\", \"http://x\", [\"A: b\"]);");
    checkParity("http.post(\"u\", \"b\", [1]);");
    checkParity("http.post(\"http://127.0.0.1:1/\", \"x\");");
    checkParity("http.request(\"GET\", \"file:///c:/x\");");
}

APX_TEST(vm_parity_compound_assignment) {
    // `x op= v` parses as `x = x + v`, so both engines share one AST path;
    // runTree's exact-output check pins the real semantics.
    const char* code =
        "let x = 5; x += 3;"
        "let s = \"n=\"; s += x;"
        "let a = [1, 2]; a[0] *= 10;"
        "class C { } let c = new C(); c.n = 2; c.n += 5;"
        "Write(s); Write(\"|\"); Write(a[0]); Write(\"|\"); Write(c.n);"
        " Write(\"|\"); Write(x % 7); Write(\"|\"); x -= 3; Write(x);";
    Diagnostics diag;
    APX_CHECK_EQ(runTree(code, diag), std::string("n=8|10|7|1|5"));
    APX_CHECK_EQ(diag.count(), static_cast<std::size_t>(0));
    checkParity(code);
    checkParity("let x = 8; x /= 2; Write(x);");
    checkParity("let x = 7; x %= 4; Write(x);");
    checkParity("let i = 0; i += 1 + 2 * 3; Write(i);");
    checkParity("1 += 2;"); // parse error parity (invalid assignment target)
}

APX_TEST(vm_parity_string_interpolation) {
    const char* code =
        "let name = \"Ada\"; let n = 7;"
        "Write(\"Hi ${name}, n=${n}!\");"
        "Write(\"|\"); Write(\"${1 + 2}\");"
        "let flag = true; Write(\"|\"); Write(\"${flag}\");";
    Diagnostics diag;
    APX_CHECK_EQ(runTree(code, diag),
                 std::string("Hi Ada, n=7!|3|true"));
    APX_CHECK_EQ(diag.count(), static_cast<std::size_t>(0));
    checkParity(code);
    // nested string inside an interpolation, comparison, array interpolation
    checkParity("let x = \"a\"; Write(\"v=${x == \"a\"}\");");
    checkParity("let a = [1, 2]; Write(\"arr=${a}\");");
    checkParity("Write(\"ok ${\");");   // unterminated interpolation (lexer)
    checkParity("Write(\"${ }\");");    // empty interpolation (parser)
}

APX_TEST(vm_apex3_info_simple_data) {
    Diagnostics vmDiag;
    APX_CHECK_EQ(runVm("Write(Apex3.Info(\"version\"));", vmDiag),
                 std::string("0.1.0"));
    APX_CHECK_EQ(vmDiag.count(), static_cast<std::size_t>(0));
    Diagnostics treeDiag;
    APX_CHECK_EQ(runTree("Write(Apex3.Info(\"version\"));", treeDiag),
                 std::string("0.1.0"));
    APX_CHECK_EQ(treeDiag.count(), static_cast<std::size_t>(0));
}

APX_TEST(vm_apex3_info_parity) {
    checkParity("Write(Apex3.Info(\"version\"));");
    checkParity("Write(Apex3.Info(\"platform\"));");
    checkParity("Write(Apex3.Info(\"errors\"));");
    checkParity("Write(Apex3.Info(\"uptime\") >= 0);");
    checkParity("Write(Apex3.Info(\"missing\") == nil);");
    checkParity("Write(Apex3.Info(\"a\", \"b\"));");
    checkParity(
        "let info = Apex3.Info(); Write(info[0][0] + \"=\" + info[0][1]);");
}

APX_TEST(vm_apex3_info_html_page) {
    Diagnostics vmDiag;
    std::string vmOut = runVm("Write(Apex3.Info());", vmDiag);
    APX_CHECK(vmOut.find("<!DOCTYPE html>") != std::string::npos);
    APX_CHECK(vmOut.find("Apex3 Runtime Info") != std::string::npos);
    APX_CHECK(vmOut.find("0.1.0") != std::string::npos);
    APX_CHECK(vmOut.find("vm") != std::string::npos);
    APX_CHECK_EQ(vmDiag.count(), static_cast<std::size_t>(0));
    Diagnostics treeDiag;
    std::string treeOut = runTree("Write(Apex3.Info());", treeDiag);
    APX_CHECK(treeOut.find("Apex3 Runtime Info") != std::string::npos);
    APX_CHECK(treeOut.find("0.1.0") != std::string::npos);
    APX_CHECK(treeOut.find("tree") != std::string::npos);
    APX_CHECK_EQ(treeDiag.count(), static_cast<std::size_t>(0));
}

APX_TEST(vm_apex3_info_echo_html) {
    Diagnostics diagnostics;
    std::ostringstream out;
    Source source("info.apex3", "<apex3= Apex3.Info() >");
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
    std::string text = "Hello <apex3= 1 + 1 > <apex3>Write(\"!\");</apex3>";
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
    std::string text = "A<apex3>Write(undefinedVar);</apex3>B";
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
