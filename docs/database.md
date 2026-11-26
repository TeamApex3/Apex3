# Database — `db` namespace

Apex3 provides a PDO-like, driver-based database layer that can connect to
**any SQL server**. With a single API:

| DSN prefix | Uses | Purpose |
|------------|------|---------|
| `sqlite:` | embedded SQLite (no dependency) | local/single file, test, small sites |
| `mysql:` / `mariadb:` | native libmariadb when compiled, otherwise the system ODBC driver | MySQL/MariaDB |
| `odbc:` | system ODBC driver manager | any server with an installed ODBC driver |
| `postgres:` / `pgsql:` / `postgresql:` | system ODBC driver | PostgreSQL (`PostgreSQL Unicode` by default) |
| `sqlsrv:` / `mssql:` | system ODBC driver | SQL Server (`ODBC Driver 17 for SQL Server` by default) |
| `oracle:` / `db2:` / `firebird:` / `access:` / `oledb:` | system ODBC driver | any other server family |

**Rule: always use the driver already on the machine.** Apex3 does not bundle
remote database clients. SQLite is the only embedded database (compiled from
`third_party/sqlite3.c`, no `libsqlite3` dependency). Every PDO-style prefix is
resolved to an implementation that exists on the host: embedded SQLite, the
optional native libmariadb, or the system ODBC driver manager. Windows ships
`odbc32.dll` with the OS; on POSIX, install unixODBC (and the target driver)
and rebuild. `apex3 audit` lists the drivers available in the current build.
When no suitable driver exists, `db.open()` fails with a message that says
exactly what to install — never with a silent fallback.

For PDO-style prefixes without an explicit `Driver=...`, Apex3 tries a list of
candidate driver names: well-known names first (`PostgreSQL Unicode`,
`ODBC Driver 18/17 for SQL Server`, ...), followed by any matching driver found
on the machine through the driver manager. Version and architecture differences
therefore need no configuration. An explicit `odbc_driver=` DSN key or
`odbc-driver` attribute is authoritative and limits the attempt to that one
driver. Diagnostics list every name that was tried.

### Linux / POSIX setup

There are two layers: the **ODBC driver manager** (needed both to build and to
run) and the **target database's ODBC driver** (needed only at runtime).
SQLite needs neither — it is embedded in `apex3_core`.

**1. Build time.** If unixODBC is missing, CMake defines `APEX3_NO_ODBC` and
prints `unixODBC not found - odbc driver disabled`. Install the development
package, then re-run CMake so it is detected:

| Distro | Build package |
|--------|---------------|
| Debian / Ubuntu | `unixodbc unixodbc-dev` |
| Fedora / RHEL | `unixODBC unixODBC-devel` |
| Arch | `unixodbc` |
| MSYS2 (POSIX build) | `pacman -S unixodbc` |

```sh
sudo apt install unixodbc unixodbc-dev        # Debian / Ubuntu
cmake -S . -B build-posix && cmake --build build-posix -j8
```

**2. Runtime.** Install the ODBC driver for the server you actually use:

| Server | Package (Debian / Ubuntu) | Typical ODBC driver name | Built-in candidates |
|--------|---------------------------|--------------------------|---------------------|
| PostgreSQL | `odbc-postgresql` (psqlODBC) | `PostgreSQL Unicode` | ✅ tried |
| MariaDB | `odbc-mariadb` | `MariaDB ODBC 3.1 Driver` | ✅ tried |
| MySQL | `mysql-connector-odbc` | `MySQL ODBC 8.0 Unicode Driver` | ✅ tried |
| SQL Server | `msodbcsql18` (Microsoft repo) | `ODBC Driver 18 for SQL Server` | ✅ (17 and older also tried) |
| Oracle | Oracle Instant Client ODBC | `Oracle ODBC Driver` | ✅ tried |

Fedora equivalents: `postgresql-odbc`, `mariadb-connector-odbc`, `msodbcsql18`.
Arch equivalents: `psqlodbc`, `mariadb-connector-odbc`.

Apex3 tries each candidate in turn, so a different version or architecture
normally needs no configuration. Only when your driver has an unusual name that
cannot be discovered automatically, set it explicitly:

```apex3
let c = db.open("sqlsrv:host=sql.local;dbname=app;"
                + "odbc_driver=My Custom SQL Driver", "u", "p");
```

or in `config.xml`: `odbc-driver="My Custom SQL Driver"`. An explicit name is
authoritative — no other candidates are attempted.

Verify what the machine actually has:

```sh
apex3 db drivers        # installed ODBC drivers + usable Apex3 aliases
apex3 db check <name>   # probe a connection from config.xml (password masked)
odbcinst -q -d          # installed ODBC drivers (system view)
odbcinst -j             # odbc.ini / odbcinst.ini locations
```

When no candidate works, `db.open()` reports every name it tried, e.g.
`tried ODBC drivers: 'PostgreSQL Unicode', 'PostgreSQL Unicode(x64)',
'psqlODBC'; install one of them on this machine or override it with
odbc_driver=... / odbc-driver=...`.

## 1. `config.xml` — named connections

```xml
<config>
  <database default="app"
            pool="true" pool-max="4" pool-idle-timeout="60"
            pool-health-check="true">
    <!-- easiest: embedded SQLite -->
    <connection name="app" driver="sqlite" path="./data/app.db"/>

    <!-- MySQL/MariaDB, password from environment variable -->
    <connection name="reports" driver="mysql"
                host="db.internal" port="3307" dbname="reports"
                user="reader" password-env="REPORTS_PW"
                charset="utf8mb4" connect-timeout="9"/>

    <!-- any server: full ODBC connection string -->
    <connection name="warehouse" driver="odbc"
                dsn="Driver={MariaDB ODBC 3.1 Driver};Server=wh;Database=stock;Uid=ro;"/>

    <!-- PDO-style prefixes use the system ODBC driver -->
    <connection name="pg" driver="postgres" host="db.local" dbname="app"
                user="ro" password-env="PG_PW" odbc-driver="PostgreSQL Unicode"/>
    <connection name="sql" driver="sqlsrv" host="sql.local" dbname="app"/>

    <!-- if driver omitted, extracted from path -->
    <connection name="legacy" path="./old.db"/>
  </database>
</config>
```

| Attribute | Description |
|-----------|-------------|
| `name` | Name used with `db.open("<name>")` |
| `driver` | `sqlite` \| `mysql` \| `mariadb` \| `odbc` \| `postgres` / `pgsql` \| `sqlsrv` / `mssql` \| `oracle` \| `db2` \| `firebird` \| `access` \| `oledb` (if omitted, extracted from `path`) |
| `path` | SQLite database file (`:memory:` supported) |
| `host`, `port`, `dbname`, `user` | MySQL/ODBC server info (port defaults to driver's default if omitted) |
| `dsn` | raw ODBC connection string (keys preserved as-is) |
| `odbc-driver` | ODBC driver name injected as `Driver={...}` for PDO-style prefixes (overrides the built-in default) |
| `charset` | default `utf8mb4` |
| `connect-timeout` | seconds, default `5` |

`<database>` also accepts pool settings (all optional, safe defaults shown above):

| Attribute | Default | Description |
|-----------|---------|-------------|
| `pool` | `true` | Reuse physical connections for named connections across requests |
| `pool-max` | `4` | Max idle physical connections kept per connection |
| `pool-idle-timeout` | `60` | Reap idle connections older than this many seconds |
| `pool-health-check` | `true` | Ping a pooled connection before handing it out; a dead one is replaced |

DSN values containing `;` must be braced, e.g. `pwd={p;a}`. Braced values are
unescaped by the parser and re-quoted when the ODBC connection string is built,
so a password can never inject extra connection attributes. On Windows all
ODBC diagnostics and connection strings are UTF-8 ↔ UTF-16 converted, so
non-ASCII text in errors and credentials is preserved.

### Keep secrets outside config.xml

| Method | What it does |
|--------|--------------|
| `password-env="VAR"` | Reads the password from an environment variable (recommended) |
| `password-file="path"` | Reads the **first line** of the file |
| `password="plain text"` | Works but **`apex3 audit` warns** (`hasPasswordText`) |

The same three options apply to `<session>` (`secret` / `secret-env` / `secret-file`).

### Named-connection pool

The HTTP server builds a fresh engine for every request. Without a pool, a
script that calls `db.open("app")` (or `db.open()` for the default connection)
would open a brand-new physical connection each time. Named connections are
therefore checked out of a **process-wide, mutex-protected pool**:

- `db.close(h)` returns the physical connection to the pool instead of dropping
  it, so the next request can reuse it. The handle itself is invalidated as
  usual (`db.query(h, ...)` after close still raises `invalid handle`).
- Idle connections are reaped after `pool-idle-timeout` seconds; at most
  `pool-max` are kept per connection.
- Before reuse, a cheap `SELECT 1` health check detects a dead connection. A
  driver that rejects this probe (e.g. Oracle, which expects `FROM DUAL`) simply
  loses the reuse optimisation — a fresh connection is opened, correctness is
  never affected.
- The pool is keyed by the resolved connection settings (name, driver, host,
  path, credentials, …), hashed with SHA-256 so no secret is stored in the key.
  Editing the config yields a different key, so stale connections are never
  reused.

Direct DSN opens — `db.open("sqlite:...")`, `db.open("odbc:...")`, etc. — are
**not pooled** and always start fresh; this keeps ad-hoc and test opens
deterministic. The DB API remains synchronous.

## 2. Usage (language)

```apex3
<apex3>
    // Do not name the handle `db` — it shadows the namespace. Use "conn" etc.
    let conn = db.open("app");                  // connection from config.xml
    // or one-off DSN:
    // let conn = db.open("sqlite:./data/blog.db");
    // let conn = db.open("mysql:host=127.0.0.1;dbname=app", "root", "pw");
    // let conn = db.open("postgres:host=127.0.0.1;dbname=app", "ro", "pw");
    // let conn = db.open("sqlsrv:server=sql.local;dbname=app;odbc_driver=ODBC Driver 18 for SQL Server");
    // A password containing ';' is braced (ODBC quoting) — it stays one value:
    // let conn = db.open("mysql:host=h;dbname=app;pwd={p;a}", "u");

    db.exec(conn, "CREATE TABLE IF NOT EXISTS post (" +
                  "id INTEGER PRIMARY KEY, title TEXT NOT NULL)");

    db.exec(conn, "INSERT INTO post (title) VALUES (?)", [req.query("title")]);

    let rows = db.query(conn, "SELECT id, title FROM post ORDER BY id");
    // rows = [ [headers], [row], [row], ... ]

    db.close(conn);
</apex3>
```

### API

| Call | Return | Description |
|------|--------|-------------|
| `db.open([name \| dsn [, user [, password]]])` | handle (int) | Connection name from config if no `:`, otherwise DSN. On failure **runtime error** |
| `db.open()` | handle | `<database default=.../>` connection |
| `db.drivers()` | `[name, ...]` | Drivers **usable on this machine**: SQLite plus only those remote families whose ODBC driver is actually installed (identical in both engines) |
| `db.driver(h)` | `"sqlite"` etc. | Connection's driver |
| `db.version(h)` | text | Driver/server version (SQLite: `"3.x.y"`) |
| `db.exec(h, sql [, params])` | — | Without params, multiple statements separated by `;` can run |
| `db.query(h, sql [, params [, options]])` | array | `[header_array, row_array, ...]`; with `options` = `"typed"` (or a class instance whose `typed` field is `true`), data cells become native types (see below) |
| `db.first(h, sql [, params [, options]])` | array or `nil` | First row only (no header); `nil` if there are no rows. Same `params`/`options` as `db.query` |
| `db.scalar(h, sql [, params [, options]])` | value or `nil` | First cell of the first row; `nil` if there is no row/cell. Same `params`/`options` as `db.query` |
| `db.close(h)` | — | Handle closes; reuse gives `invalid handle` error |
| `db.lastId(h)` | int | Last inserted ID (not portable over ODBC → `0`) |
| `db.changes(h)` | int | Rows affected by the last statement |
| `db.begin(h)` / `db.commit(h)` / `db.rollback(h)` | — | Transaction management (error if driver is transactionless) |
| `db.savepoint(h, name)` / `db.release(h, name)` / `db.rollbackTo(h, name)` | — | Nested transactions via SQL SAVEPOINT; `name` must match `[A-Za-z0-9_]` (max 64 chars) |
| `db.poolStats()` | `[idle, opened, reused, reaped]` | Process-wide pool counters (int values); useful for diagnostics and tests |

### Parameter binding (against SQL injection)

`?` placeholders are bound with **real prepared statements**; user input is never
added to SQL text:

```apex3
db.exec(conn, "INSERT INTO post (title) VALUES (?)", [request.query.title]);
```

Rules (same on both engines, identical errors):

1. Parameterized SQL must be a **single statement** —
   `"SELECT 1; INSERT ..."` is rejected (`SQL must be a single statement`),
   a hidden trailing INSERT must not silently execute.
2. The number of `?` must **exactly** match —
   `expects 2 parameter(s), got 1`. Missing values are not silently bound as `NULL`.
3. `params` must be an **array**; passing `string`/`int` causes a type error.
4. Arrays cannot be bound as objects (`SELECT ?` + `[[1]]` → error).

### Value types

| Apex3 | SQL |
|-------|-----|
| number (int) | integer |
| number (float) | real |
| text | text |
| `nil` | `NULL` |
| `true` / `false` | `1` / `0` |

### Typed results (opt-in)

By default every result cell is a **string**, and SQL `NULL` is spelled
`"null"` — indistinguishable from a TEXT column containing that word. Pass
`"typed"` as the fourth argument (or a class instance with `typed = true`) to
get native Apex3 values instead:

```apex3
let rows = db.query(conn, "SELECT id, name, deleted_at FROM post", [], "typed");
// rows[1] == [42, "hello", nil]   (header is still rows[0])
```

| SQL value | Typed cell | Default (legacy) cell |
|-----------|-----------|-----------------------|
| `NULL` | `nil` | `"null"` |
| integer | number (int) | text |
| real | number (float) | text |
| text | text | text |
| blob | text (raw bytes) | text |

The header row stays a string array in both modes. The default shape never
changes, so existing scripts keep working byte-for-byte.

### Shortcuts and nested transactions

`db.first` and `db.scalar` take the same arguments as `db.query` but return only
the first row (without a header) or its first cell. Both return `nil` when the
query yields nothing, and both understand the `"typed"` option:

```apex3
let user = db.first(conn, "SELECT id, name FROM user WHERE id=?", [id], "typed");
let count = db.scalar(conn, "SELECT COUNT(*) FROM post");  // legacy: text
```

Nested transactions use standard SQL savepoints. Names are restricted to
letters, digits and `_` (max 64 chars); an invalid name raises a runtime error
before any SQL is sent:

```apex3
db.begin(conn);
db.savepoint(conn, "step1");
db.exec(conn, "INSERT INTO t VALUES (1)");
db.rollbackTo(conn, "step1");   // discard since the savepoint
db.release(conn, "step1");      // commit the savepoint
db.commit(conn);
```

`db.poolStats()` returns `[idle, opened, reused, reaped]` as four integers:
connections idle right now, physical connections opened, successful pool
checkouts, and connections dropped by timeout/health check/max-idle.

## 3. DSN format (single argument)

```text
sqlite:./data/app.db                         # file
sqlite:                                        # in-memory (:memory:)
mysql:host=db.internal;port=3307;dbname=reports;charset=utf8mb4;connect_timeout=9
mariadb:host=...;dbname=...
odbc:Driver={MariaDB ODBC 3.1 Driver};Server=wh;Database=stock;
oledb:Provider=SQLOLEDB;Data Source=...
```

- A single argument without `:` is a **connection name** (like the
  `<connection name="app"/>` above); if undefined, an error is raised —
  `connection 'app' is not defined in config.xml`.
- Key names are case-insensitive. Script-built DSNs accept only
  `host/port/dbname/user/password/charset/connect_timeout/odbc_driver`; an
  unknown key is rejected, so a dynamic DSN cannot inject `Driver=...` or
  `FILEDSN=...`. ODBC-specific attributes belong in the admin-controlled
  `dsn="..."` of a `<connection>` in `config.xml`, which is preserved as-is.
- Missing `driver` tag errors: `unknown database driver 'x'
  (available: sqlite, odbc)`.

## 4. Driver notes

**sqlite** — embedded; `sqlite.*` namespace uses the same implementation and
the same 1-based handle registry (`db.open` and `sqlite.open` share handles).
The named-connection pool above is separate from that registry: it manages the
lifetime of the physical connection behind a handle. `lastId()` returns the real
value.

**odbc** — works via the ODBC driver manager (`odbc32.dll` on Windows,
`libodbc` / unixODBC on POSIX). `apex3 db drivers` lists what is installed;
`apex3 audit` lists drivers available in this build. The `Driver={...}` name in
a raw `odbc:` DSN must be installed on the system. SQL text, parameters and
result data use the Unicode ODBC API on Windows (`SQL_C_WCHAR` /
`SQL_WVARCHAR`, UTF-8 ↔ UTF-16 conversion) and UTF-8 `SQL_C_CHAR` on POSIX.
Passwords are masked in every diagnostic before it reaches a script or the
console. `lastId()` returns **0** — ODBC has no
portable equivalent; use driver-specific solutions like
`OUTPUT IDENT_VALUE` / `SCOPE_IDENTITY()`.

**mysql** — native connection via libmariadb. If the library is missing, the
build is **not broken**: a connection attempt raises
`mysql driver is not available in this build (build with APEX3_WITH_MARIADB, or use driver="odbc")`
and `apex3 audit` flags it as **critical**.

## 5. Examples

- `examples/db-sqlite.apex3` — list + form on SQLite
- `examples/db-config.apex3` — named connection + transaction
