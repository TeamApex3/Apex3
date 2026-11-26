# Apex3 Roadmap

## Phase 0 — Skeleton  ✅
- CMake (C++14, MinGW), folder layout, `git`
- `common/Source` + `common/Diagnostics` (line/column error infrastructure)
- `common/Xml` + `config/Config`
- `template/TemplateScanner` (HTML ↔ `<apex3>` split)
- CLI: `apex3 run | lint | serve | version`

## Phase 1 — Package Manager (infrastructure)  ✅
- `common/Fs` (Win32), `common/Sha256`, `common/Http` (WinINet)
- `third_party/miniz` (embedded ZIP) → `.apackage` read/write
- `packages/PackageManifest`, `Registry`, `Lockfile`, `PackageArchive`, `PackageManager`
- `config.xml` new schema: `<config>`, `<dependencies>`, `<packages>`
- CLI: `apex3 -i/-r/-u/-ls/search/info/pack`, `-g`
- Node.js-style `apex3_packages/`, npm-style `@Apex3/...` scopes
- Path-traversal protection, sha256 verification, `apex3.lock`

## Phase 2 — Lexer & Parser  ✅
- `lexer/Token` + `lexer/Lexer` (code tokenizer, comment/skip, error reporting)
- `ast/Ast` (expression + statement nodes, S-expression output)
- `parser/Parser` (recursive descent, precedence, error recovery)
- `parser/TemplateParser` (template blocks → single `Program`)
- CLI: `apex3 parse <file>` (AST) and `apex3 tokens <file>` (token stream)

## Phase 3 — Interpreter + Live Error Management  ✅
- `interp/Value` (value model, callable/class/instance/env)
- `interp/Interpreter` (tree-walking evaluator; arithmetic, short-circuit, call, `this`,
  `new`/`__construct`, inheritance, `for`/`while`, closures)
- `interp/Renderer` (segmented sequential execution; keeps AST alive, state shared across blocks)
- Built-ins: `Write`, `str`, `len`, `int`, `now`
- Catch errors, report them, keep process alive (live runtime)
- `apex3 run` now executes expressions/statements and prints to HTML

## Phase 4 — OOP & Modules  ✅
- `class`, `new`, `this`, methods/inheritance, closures (tree engine)
- `import "path"` → runtime load from `apex3_packages/`, `.apx3` fragments
- UTF-8 BOM protection, single load per module (`import-once`)
- CLI: `apex3 run examples\modules.apex3`

## Phase 5 — HTTP Server + Live Reload  ✅
- `src/server/`: `HttpRequest` (parse/urlDecode), `Router` (405/403/404, directory
  index, extensionless, static content-type, `nearestConfig`, error overlay),
  `HttpServer` (WinSock, `select`, access log)
- `request` / `response` + `setHeader`/`redirect` built-ins, `io.write()` buffer
- Per-directory `config.xml` (`.htaccess` logic), hot reload (stat-based)
- CLI: `apex3 serve [port]`; Registry E2E + `apex pack` verified

## Phase 6 — Bytecode VM + GC + Standard Library  ✅
- `src/vm/`: AST → bytecode compiler (backjumps, upvalues, classes),
  stack VM (per-statement recovery), mark-sweep GC (`vm.gc()`, threshold 1024 alloc,
  roots: stack/globals/classes/frames/chunk constants/pin)
- **Default engine is VM**; `--tree`/`--vm` flags + `<vm enabled="..."/>`
  to fall back to tree walker (`Renderer` engine selection)
- VM error messages are byte-parity with tree (most of 127 tests are dual-engine
  parity tests)
- Standard library: `string/array/math/time/json/http` namespaces +
  core built-ins (`Write/str/len/int/now/header/query/body/status/setHeader/
  redirect/gc`)

## Phase 7 — Live Error Page + `app.info()`  ✅
- Error messages translated to English (~120 strings); byte-parity maintained
  on both engines (parity tests extended)
- CLI errors written as plain text to stderr (`error: ... --> file:line:col`
  + caret); process exit code 1
- `src/server/ErrorPage.{h,cpp}`: full-screen error/info page template
  (`htmlEscape`, `collectInfoRows`, `renderInfoPage`, `renderErrorPage`)
- Router: 403/404/405/500 + render error now returns full-screen page;
  report+overlay 2s auto-refresh; no refresh in throw mode;
  old `apex3-errors` overlay removed (body entirely replaced)
- `Value::Namespace` (tree) + VM namespace infrastructure via `app.info()`
  works on both engines: `Info("key")` → plain data; `Info()` → full-screen
  HTML info page (`io.write()`/echo recognizes specially-tagged array)
- `ArrayObj.pageData` flag lets `Write`, `Info()` print array as HTML page
- `test_errorpage.cpp` + extended parity/serve tests (135 tests)

## Phase 8 — Tree Stdlib Parity  ✅
- Tree engine got `string`, `array`, `math`, `time`, `json`, `http` namespaces
  added; identical member names, arities, and error messages as VM
- `vm.gc()` returns 0 on tree (no ref-counting); VM returns collected object count
- Remaining Turkish error strings in VM translated to English (time.parse, json
  depth, array insert/remove) — parity + consistency
- `json.parse` returns objects as `[[k,v],...]` pair array (not Instance) on
  both engines — parity fixed
- Comprehensive parity test: all namespace members validated on both engines
  with one template (same output)

## Phase 9 — try / catch / throw  ✅
- Lexer: `try`, `catch`, `throw` keywords
- AST: `ThrowStmt`, `TryStmt` (S-expression printing included)
- Parser: `throw <expression>;` and `try { } catch (variable) { }` syntax
- Tree engine: `UserThrow` signal (like ReturnSignal); `try` block catches both
  `UserThrow` and `RuntimeError` — on runtime error an `Error` object with `.message`
  field is bound; uncaught throw reported as error
- VM: `OP_THROW`, `OP_PUSH_HANDLER`, `OP_POP_HANDLER` opcodes; handler stack
  (catchIp, stackSize, frameCount); `run()` loop redirects RuntimeError to catch
  if handler exists (otherwise propagates up)
- Compiler: TryStmt/ThrowStmt compilation; handler operand emitted after opcode
  (emitJump pattern)
- Parity tests: `vm_parity_try_catch_throw` (6 scenarios); win64+win32
  tests passed

## Phase 10 — Auto-escape + `html.escape()`  ✅
- `<apex3= expression >` echo output is HTML-escaped by default
  (`<`, `>`, `&`, `"`, `'`); XSS protection
- `io.write()` produces raw output (no escaping)
- `html.escape(value)` added on both engines: HTML-escapes value, returns string
- `app.info()` full HTML pages not escaped (pageData flag preserved)
- Renderer `evaluateToOutput` via echo; escape applied on both engines
- Parity tests: `vm_parity_escape` (6 scenarios)

## Phase 11 — `sqlite` Namespace (Embedded SQLite)  ✅
- `third_party/sqlite3.{c,h}` (SQLite 3.53.4 amalgamation; compiled with `-w`,
  embedded like miniz) + `common/SqliteConn` wrapper (error-producing
  open/exec, prepared-statement-based queryHeader/queryRows)
- `sqlite` namespace byte-parity on both engines: `sql.version()`,
  `sql.open(path)` → 1-based integer handle (throws if cannot open),
  `sql.close(h)`, `sql.exec(h, sql)` (multi-statement separated by semicolons
  supported), `sql.query(h, sql)` → first row header + data rows
  (array-of-arrays, `json.parse` logic)
- Connection records are engine-specific (Interpreter/Vm member, not global) — parity
  tests have identical handle identities on both engines
- `vm_parity_sqlite` + `vm_parity_sqlite_errors` (bad SQL, invalid handle,
  type errors included in error parity); `examples/sqlite.apex3` verified end-to-end
- 140 tests, 0 errors

## Server Identity Visibility (interim)  ✅
- Every HTTP response has `Server: Apex3 0.1.0` + `X-Powered-By: Apex3 0.1.0`
  headers (visible in devtools Network tab)
- HTML bodies get `window.Apex3` global injected before `</body>`: JS console
  `Apex3` → `{name, version, server}` (`Object.freeze`); CSS/JSON non-HTML
  responses untouched, `Content-Length` computed after injection
- `server_identity_headers` + `server_console_script_injection` unit tests;
  verified with live server smoke test (142 tests, 0 errors)

## Phase 12 — sqlite Parameterized Queries + Transaction API  ✅
- `SqliteParam` (Null/Int/Float/Text tagged struct — C++14, no `std::variant`;
  bool → integer 1/0, nil → NULL) + `SqliteConn` prepared statement layer:
  `execPrepared`/`queryPrepared` work with single prepare pass;
  parameterized SQL must be a **single statement** (trailing INSERT no longer
  silently swallowed — except `--`/`/* */` comments), placeholder/parameter
  count must match exactly, step errors reported
- `common/SqliteConn.h` wrapper adds `lastInsertId()`/`changes()`
  (`sqlite3_last_insert_rowid` / `sqlite3_changes`) — returns `0` without
  connection (engine layer already raises `invalid handle` error)
- API (byte-parity on both engines): `sql.exec(db, sql [, params])` —
  if 3rd arg present uses prepared path (`?` placeholders; bool → 1/0, nil → NULL),
  2-arg form stays multi-statement `sqlite3_exec`;
  `sql.query(db, sql [, params])` — both forms produce header+rows
  in single prepare pass; `sql.lastId(db)`, `sql.changes(db)`,
  `sqlite.begin(db)` / `sqlite.commit(db)` / `sqlite.rollback(db)`
- New error messages identical on both engines: signature (`... has an invalid
  signature`), `expects an array of parameters`, `parameters must be scalar
  values`, `expects N parameter(s), got M`, `SQL must be a single statement`,
  `sqlite.begin() failed: ...`
- `vm_parity_sqlite_params` (full output assertions: parameterized CRUD, type
  conversions, lastId/changes, rollback/commit) + `vm_parity_sqlite_param_errors`
  (15 error scenarios); `examples/sqlite.apex3` moved to parameterized INSERT
  and verified end-to-end with `apex3 run`
- 144 tests, 0 errors

## Phase 13 — http POST/PUT/DELETE + `http.request`  ✅
- `common/Http.cpp` gets `Http::request(method, url, body, headerLines)`:
  URL parsing with `InternetCrackUrlA` (only http/https scheme accepted),
  `InternetConnectA` + `HttpOpenRequestA` + `HttpSendRequestA` flow —
  single path for every HTTP method; if body present and caller didn't set
  Content-Type, `application/x-www-form-urlencoded` added automatically
- API (byte-parity on both engines; single `httpCall` helper in tree+VM):
  `net.post(url [, body [, headers]])`, `net.put(...)` and `net.del(...)`
  same signature, `net.request(method, url [, body [, headers]])` low-level —
  all return `[status, body]`; headers are `"Name: value"` string array
- Parity fix: VM `http.get` type message aligned with tree
  (`net.get() expects a string URL`); Turkish interim messages in `Http.cpp`
  translated to English (`HTTP status N`, `InternetOpen failed`)
- `vm_parity_http_verbs` (12 signature/type/schema/connection scenarios — no
  network access, connection refused via `127.0.0.1:1`); E2E with own server:
  POST → 200 + body echo, PUT/DELETE methods confirmed with 405 from server,
  `http.request` + custom header echo verified
- `docs/language.md` table: `http` row expanded + forgotten `sqlite` row added
- Note: Router only accepts GET/HEAD/POST — server-side PUT/DELETE
  (for REST) is Phase 15 scope
- 145 tests, 0 errors

## Phase 14 — Security Layer + Server Hardening  ✅

`config.xml` was served openly from web root; runtime now defaults to defense.

- **Deny list** (`server/Security.{h,cpp}` → `isDeniedPath`): `config.xml`
  (holds secrets), `.env*`, hidden directories (`.git`, `.svn`, `.htaccess`),
  `*.sql *.db *.sqlite* *.log *.lock *.key *.pem *.bak *.old *~` backups and
  `apex3_packages/` store — all answered with **404** (existence itself not
  verified). Project can extend with `<security deny="*.inc, private/*"/>`,
  `hidden="false"` can drop the hidden-file rule
  (`config.xml` rule still applies). If request path contains `..` or `%2e%2e`,
  response is 403. Denied paths → **404**, traversal → **403** (intentional
  distinction: traversal is a violation, not a missing file).
- **Per-directory config**: `Router::nearestConfig` with `.htaccess`
  logic — nearest ancestor `config.xml` applies only **whitelist**
  fields (`<errors>`, `<vm>`, extensions, security headers) to subdirectories.
  Root settings like `<server> <database> <session> <log> <packages>` are not
  inherited from subdirectory.
- **Host header allowlist** (DNS-rebinding protection): `localhost`, `127.0.0.1`,
  `[::1]`, `*.localhost` and `server.host` always accepted; project can define
  list with `<security hosts="shop.example.com, 10.0.0.5"/>`,
  `hosts="*"` disables. Unauthorized `Host:` → **403**.
- **Security headers** on every response: `X-Content-Type-Options: nosniff`,
  `X-Frame-Options` (default `SAMEORIGIN`), `Referrer-Policy:
  strict-origin-when-cross-origin`; optional `Content-Security-Policy`
  and `Strict-Transport-Security` (`<security><headers .../></security>`).
  Header values stripped of CRLF/NUL (`sanitizeHeaderValue`) —
  response header injection impossible.
- **Rate limiting**: default 300 requests / 60s per IP, 15s ban after excess
  (`<security rate window ban/>`, `rate="0"` disables). Excess → **429**
  + `Retry-After`; deny-listed requests count as `404` (limit
  must not be a leakage vector); traversal counts as `403`.
- **Identity visibility (default ON)**: `Server: Apex3 <version>`,
  `X-Powered-By: Apex3 <version>` headers and injected
  `window.Apex3` console script — if someone looks, they see "what server/lang
  is this". `<server identity="off"/>` disables entirely (headers deleted
  including the `Server` header the script adds). Previously the console script
  was silently added to every response; now it's keyed.
- **gzip + ETag/304**: miniz `mz_deflateInit2(-15)` raw deflate + manually
  wrapped gzip container (CRC32 + ISIZE tail verified); only compressible
  types (`text/*`, `application/json`, JS, SVG...), if `Accept-Encoding: gzip`
  present and not declined with `gzip;q=0`; `Vary: Accept-Encoding` added.
  ETag generated only on **200 + no Set-Cookie** responses; `If-None-Match`
  match yields **304**. Personalized response gets `Cache-Control: private, no-store`.
- **Access log**: `<log file="access.log" format="common|combined"/>` —
  writing `file` enables logging automatically (`enabled="false"` restores);
  log file automatically lands on deny list.
- **`errors detail="local|always|never"`**: source/location detail shown only to
  loopback (or `always`) clients; remote client gets "Internal
  Server Error", no file name/line leaks. `routeRequest` treats unknown client
  address as local (CLI/offline behavior unchanged).
- **`apex3 audit`**: scans config + served tree (config at root?, sensitive file
  present?, `0.0.0.0` listening, session secret missing, plaintext DB password,
  rate limit off, `detail="always"`, identity status, drivers available in
  this build...). Exit code: `0` clean, `1` warning, `2` critical (for CI).
- `docs/database.md` + `docs/language.md` §5/§9 updated.

**Test:** `test_server.cpp` (deny list, globMatch, header CRLF, security
headers, rate limiter, host allowlist, ETag/304, gzip roundtrip + CRC,
identity on/off end-to-end, `detail` switch), `test_config.cpp` (new sections).
- 204 tests, 0 errors (win32 + win64)

## Phase 15 — `db` Namespace (PDO-like) + Signed Session  ✅

- **`common/Db.{h,cpp}`**: abstract `DbConn` interface (`open/close/exec/query/
  execPrepared/queryPrepared/lastInsertId/changes/version/isOpen/driver`),
  `DbParam`/`DbRow`/`DbResult` carriers and `createDbConn(driver, error)`
  factory. Three drivers:
  - `sqlite` — existing embedded SQLite (`SqliteConn` now inherits `DbConn`,
    `sqlite.*` namespace uses same implementation)
  - `odbc` — Windows `odbc32.dll` (driver manager ready) → connects to **any
    SQL server** via ODBC driver; text parameters bound with
    `SQL_C_CHAR`/`SQL_VARCHAR`
  - `mysql`/`mariadb` — libmariadb (optional, `APEX3_WITH_MARIADB`; if not found,
    build doesn't break, just "mysql not available" error)
  - `lastInsertId()` not portable over ODBC → `0`; MySQL/SQLite return real value
- **DSN parsing** (`parseDbDsn`): `sqlite:./data/app.db`, `mysql:host=...;
  port=...; dbname=...; charset=...; connect_timeout=...`,
  `odbc:Driver={...};Server=...;` (left raw), `oledb:...`; single argument without
  `:` is a **connection name** (config's `<connection name=.../>`).
- **`<database>` config**: `<database default="app">` with
  `<connection name driver host port dbname user password[-env|-file]
  charset timeout path dsn/>`; driver omitted → extracted from `path`.
  Secrets via `password-env="VAR"` and `password-file="path"` (first line);
  plaintext `password` accepted but flagged `hasPasswordText` and
  `apex3 audit` warns.
- **API (byte-parity on both engines)**: `db.open([name\|dsn [, user [, password]]])`,
  `db.drivers()`, `db.driver(h)`, `db.version(h)`, `db.exec(h, sql [, params])`,
  `db.query(h, sql [, params [, options]])` → `[header_array, row_array, ...]`,
  `db.close(h)`, `db.lastId(h)`, `db.changes(h)`,
  `db.begin(h)`/`db.commit(h)`/`db.rollback(h)`.
  `?` placeholders bound with `params` array (against SQL injection);
  parameterized SQL must be a **single statement** (no hidden trailing INSERT);
  placeholder count must match exactly (missing values not silently bound as NULL).
  `options` is opt-in: a `"typed"` string (or a class instance whose `typed`
  field is `true`) switches data cells to native types — `nil` for SQL NULL, integer, float,
  string, blob — distinct from the TEXT value `"null"`. With no `options` the
  historic all-strings shape (NULL → `"null"`) is unchanged, so no script breaks.
  Handles share the same registry as `sqlite.*` (1-based); use after `db.close`
  raises "invalid handle".
- **Signed session** (`interp/Session.{h,cpp}`): `<session secret|secret-env|
  secret-file cookie samesite secure maxage/>` — cookie value is
  `<hmac-sha256-hex>.<percentEncodedPayload>`; visitors **cannot forge**
  content. Signing/tampering/wrong secret → session reset. Signing can be given
  inside `<session>`, recommended `secret-env="APEX3_SESSION_SECRET"`.
  Projects without a secret (dev mode) keep working with unsigned classic cookie
  — existing behavior unchanged. Cookie `Path/HttpOnly/SameSite/Secure/Max-Age`
  settings come from `<session>`; `sessions.set(k,v)` / `sessions.get(k)` /
  `sessions.clear()` same on both engines.
  Payload `;`/`=`/CR/LF percent-encoded → `Set-Cookie` header cannot be
  split/new pair leaked.
- **`common/Hmac.{h,cpp}`**: `hmacSha256Hex` verified with RFC 4231 test vectors
  (raw 32-byte digest used for long keys), constant-time comparison, random hex,
  percent-encode.
- New tests: `test_db.cpp`, `test_hmac.cpp`, `test_interp.cpp` (signed
  cookie), `test_vm.cpp` (`vm_parity_db_namespace`).
- Docs: `docs/database.md`, `examples/db-*.apex3`.
- **205 tests, 0 errors** (win32 + win64 builds).

## Phase 16 — Single-File Binary + Distribution Verification

- **`APEX3_STATIC_EXE` (default ON)**: on MinGW,
  `-static -static-libgcc -static-libstdc++` embeds `libgcc`, `libstdc++` and
  `libwinpthread` at link time; `bin\` folder has only `apex3.exe`
  (~5.6 MB), no DLLs shipped. The only DLLs the file imports are system DLLs
  (`KERNEL32`, `WS2_32`, `WININET`, `ODBC32`, UCRT/msvcrt) — present on every
  Windows. DLL copy step disabled in static (so package doesn't bloat);
  `APEX3_STATIC_EXE=OFF` reverts to old behavior.
- Verification: `PATH` restricted to `C:\Windows\system32;C:\Windows`,
  single `apex3.exe` copied to empty directory, `version/lint/run/audit`
  run (all exit 0), HTTP server passed 18/18 smoke tests. So the package runs
  standalone with no extra DLLs.
- **Scripts**: `install.ps1` now verifies requirements not via DLL file list
  but by running `apex3.exe version` from inside the package (truncated archive
  or missing runtime = install error). `build-installer.ps1` applies same
  verification to stage and tolerates zero DLLs.
- **Uninstall fix**: Windows refuses deleting a directory that is any process's
  CWD; when user script runs from install folder, folder was never deleted.
  Phase2 now starts with `-WorkingDirectory %TEMP%`, pulls its own CWD out,
  and retries up to 10 times; `Uninstall.cmd` also does `cd /d "%TEMP%"`
  first (so `cmd` doesn't lock the directory during `pause`). All three
  scenarios (absolute path from outside, from install folder, `Uninstall.cmd`)
  verified; temporary `apex3-uninstall-*.ps1` leaves no residue.
- Package contents: `bin\apex3.exe`, `include\`, `docs\` (4 md), `examples\`
  (db examples included), install/uninstall scripts, README/VERSION/ARCH.
- MySQL/MariaDB native driver optional (built with `libmariadb` and then wants
  `libmariadb.dll`); `apex3 audit` reports missing driver as critical,
  ODBC path needs no extra file.

## Phase 17 — Single-File Installer + Embedded Docs

- **Embedded assets**: `cmake/embed_assets.cmake` produces two things from the
  same asset list — `.rc` at build step (docs, examples, `include/apex3/apex3.h`
  as RCDATA into exe) and `apex3_asset_names.h` at configure step
  (asset names C++ constant list). Both outputs come from the same list so they
  cannot diverge; adding docs/examples requires one line in the CMake list.
- **`apex3 help [topic]` / `apex3 examples [name]`**: docs and examples live
  inside the executable; `help` prints topic list with first-line descriptions,
  single topic prints full document. `examples hello`, `examples hello.apex3`
  and `examples parts/greeter` all go to the same file. `apex3 help header`
  prints the public header.
- `EnumResourceNamesA` returns wrong resource count in this toolchain
  (windres + GNU ld) while `FindResourceA` works correctly; therefore topic
  list comes from generated name list, not resource table, and each step is
  trimmed with existence checks.
- **Self-installing installer**: `Apex3-Setup-<version>-<arch>.exe` =
  `[exe][zip][16-byte tail]`. Tail consists of 8-byte `"APX3PKG\0"` signature,
  uint32 zip size, and complement (random data not mistaken for payload).
  `src/packages/SelfExtract.{h,cpp}` reads/extracts: exe region
  `bin/apex3.exe`, ZIP region unpacked to target as docs/examples/include/
  install.ps1; extraction done by `PackageArchive`, so
  `..` out-of-bounds protection also applies.
- **Install mode**: when no command given or first argument starts with `-`
  (file carries package), `selfinstall` runs; options
  `--scope user|machine`, `--install-dir`, `--no-path`, `--quiet` and
  file-only `--extract-to <dir>`. Install calls `install.ps1` (same script,
  same install/uninstall logic), temp extraction dir cleaned up at end.
- `PackageArchive::extractFromMemory` added; `extract` shares
  `extractEntries` helper collected into one loop.
- **Packaging**: `build-installer.ps1` produces self-extracting installer for
  both architectures and self-verifies with `--extract-to` (input list +
  extracted exe's `version` output). Inno Setup output got `-InnoSetup` suffix
  to avoid name collision.
- New tests: `test_embedded.cpp`, `test_selfextract.cpp` (payload roundtrip,
  corrupt/missing tail rejection, archive errors).
- **Icon**: `Apex3_logo.ico` written into `.rc` as `APEX3_ICON ICON`,
  so exe (and installer with payload appended) carries the same logo in
  Explorer, console window, and shortcut appearance. Logo also goes into
  package; install.ps1 uses it as icon for `Apex3`, `Apex3 Docs` and
  `Uninstall Apex3` shortcuts. Inno Setup side updated `SetupIconFile` +
  `UninstallDisplayIcon` + `[Icons]`.
- **Payload is the full package**: ZIP carries everything including
  `bin\apex3.exe`; file extracted manually with 7-Zip/Rar and `Install.cmd`
  run also installs (previously `bin` was left outside; manual extraction caused
  "missing file 'bin\apex3.exe'" error). When self-extracted, `SelfExtract`
  already writes the same exe so it's harmless; additionally `install.ps1`
  shows a helpful message pointing to the sibling `Apex3-Setup-*.exe` if `bin`
  is missing.
- **`apex3` with no args + fresh console** prints usage info and waits for
  window to close, so Start Menu `Apex3` shortcut double-click keeps output
  readable.
- `levelRank` helper left in `apex3 audit` removed (produced `-Wunused-function`
  warning on every build).
- **210 tests, 0 errors** (win32 + win64); warning-free build.

## Phase 18 — Shared System/Platform/Net Layer + Linux (POSIX)  ✅

Same core code compiled for Windows and POSIX (Linux/macOS); branching
consolidated in only three places: `common/Platform`, `net/NetSocket`, and
file/process wrappers. `src/` generally has `windows.h` only behind
`#ifdef _WIN32`.

- **`common/Platform`**: `processId`, `sleepMs`, `monotonicMilliseconds`,
  `localTime` (`localtime_s` ↔ `localtime_r`) and `name()`
  ("win64"/"win32"/"linux"/"macos"/"msys"/"posix"). Server request duration and
  `Apex3 Info()` page work through this interface; `platformName()`
  moved from `ErrorPage` here — MSYS now reports `msys` (was `unknown`).
- **`net/NetSocket`**: WinSock ↔ BSD sockets under one interface: `initialize`,
  `listenTcp`, `accept`, `connectTcp`, `waitReadable`, `sendAll`, `receive`,
  `setReceiveTimeout`, `peerAddress`, `lastError`, `closeHandle`.
  `HttpServer` works only through this interface; `main.cpp`'s `windows.h`
  dependency completely removed.
- **`common/Http` two branches**: Windows side WinINet (IE proxy settings,
  chunked, redirect); POSIX side shared-socket client (HTTP/1.1,
  `Connection: close`, `Content-Length`, chunked resolution, up to 5
  redirects, relative `Location`). TLS as shared OpenSSL in Phase 19 will
  unify both platforms. `Http.h` interface unchanged.
- **`common/Fs`**: `stat` / `opendir` / `realpath` / `getcwd` / `$HOME` and
  local separator rules (`toNativeSlashes`, `join`, `parent`, `absolute`
  POSIX `/`; `absolute` cleans `.` and `x/..` components).
  `test_fs.cpp` separator expectation made platform-aware.
- **`packages/SelfExtract`**: `readlink("/proc/self/exe")` (macOS uses
  `_NSGetExecutablePath`), `fork` + `execv("/bin/sh", "-c")`,
  `looksInteractive` → `isatty(STDIN_FILENO)`.
- **Embedding two modes**: Windows `.rc` (RCDATA, raw bytes) ↔ POSIX `OUT_CPP`:
  files turned into C++ array literals (`apex3_asset_data.h` +
  `apex3_assets.cpp`) and go **once** into `apex3_core` (no per-target `.rc`).
  Embedding script now asks compiler via `check_cxx_source_compiles` whether
  it defines `_WIN32`; on POSIX `_GNU_SOURCE` is enabled (`-std=c++14` hides
  POSIX interfaces) and `unixODBC` not found → `APEX3_NO_ODBC`.
- **Asset byte parity**: `req.file(READ)` normalizes line endings while `.rc`
  embeds raw bytes — a CRLF asset showed different `apex3 examples` size on
  the two platforms (one CR found in two example files, normalized to LF).
  Script now **aborts the build** and says what to do when an asset contains
  CR/NUL; `.gitattributes` keeps assets LF on checkout.
- **POSIX package**: `installer/build-linux.sh` →
  `dist/apex3-<version>-linux-x64.tar.gz`
  (`bin/`, `include/`, `docs/`, `examples/`, `install.sh`, `uninstall.sh`,
  `README.md`, `VERSION`, `ARCH`); archive extracted and verified against
  entry list **and** binary `version`. `.sh` files must be LF (CRLF causes
  shell ambiguous errors); `machine` scope requires root; `PATH` written via
  `~/.profile` or `/etc/profile.d/apex3.sh`. `apex3 selfinstall` on POSIX
  runs `install.sh` at package root (`-InstallDir`, `-Scope`, `-NoPath`,
  `-Quiet`; `--install-dir` form also accepted).
- **Verification**: win32 + win64 + **POSIX (MSYS2)** — all three **210 tests,
  0 errors**; smoke test (18 checks: 304/403/429/gzip/ETag/access log)
  **18/18** against both Windows and POSIX servers; `help`/`examples`/error
  messages byte-identical (only difference: print line ending, Windows CRLF,
  POSIX LF). Linux verification done via MSYS2 POSIX environment (gcc 15.3,
  `_WIN32` undefined) since WSL/docker not installed. Real Linux build goes
  through the same CMake flow; if `unixODBC` not installed, `db` ODBC driver
  closes with `APEX3_NO_ODBC` (sqlite/mysql unaffected).
  MariaDB native driver not in MSYS2 repo so `APEX3_WITH_MARIADB` is off.
- Embedded assets limited to LF: Windows `.rc` embeds raw bytes while POSIX
  producer reads with `req.file(READ)` and normalizes line endings; a CRLF asset
  would show different size on the two platforms. `.gitattributes` keeps
  checkout LF; `cmake/embed_assets.cmake` explicitly aborts the build on CR/NUL.
- Console output line endings follow platform convention (Windows text mode
  `\r\n`, POSIX `\n`); `help`/`examples`/error messages are **content-wise**
  byte-identical.

## Phase 19 — Memorable `konu.eylem` API + dual-engine parity  ✅

- `common/ApiNames.{h,cpp}` is the single source of truth for legacy → canonical
  names. Both engines install aliases from the same table; legacy names are
  never removed (`text.*` is canonical for strings because `conv.str()` is a global
  function; overwriting that namespace broke tree parity).
- `apex3 help api` prints the full mapping table; `apex3 lint` prints canonical
  name hints without failing the file.
- VM `findGlobal()` / `aliasNamespaceField()` and tree `installCanonicalAliases()`
  keep VM ≡ tree output identical for canonical names.
- Tree engine gained the VM-only `fs`, `path`, `console`, `encoding`, `validation`
  namespaces so canonical aliases resolve in both engines.

## Phase 20 — Safe external process execution  ✅

- `common/Proc.h` + `common/Process.cpp`: one implementation for Win32
  `CreateProcessA` + anonymous pipes and POSIX `fork`/`execvp` + pipes + `poll`.
  Timeout, `cwd`, environment overrides, `stdin`, output cap. **No `popen()`** —
  the legacy global `sys.shell()` was migrated to the same layer.
- API (both engines): `sys.run(argv, opts)` and `sys.shell(cmd, opts)` →
  `[exitCode, stdout, stderr]`. Async: `sys.spawn(...)` → handle,
  `sys.wait(handle)` → result, `sys.kill(handle)` → bool. `process.*` names
  are aliases of `sys.*`.
- Config policy: `<security exec="off|argv|shell" allow="git,python3"
  exec-timeout="5000" exec-max-output="1048576"/>`. `off` is the default for
  `serve`; `argv` for `run`/`repl`/`dev`. `argv` refuses shell commands,
  `shell` is explicit opt-in. Allowlist matches the program basename.
  Errors `E400`–`E412` are byte-identical in both engines.
- `sys.exit()` / `sys.exit()` raise `E412` instead of calling `std::exit()`
  while a server request is being handled.
- `examples/process.apex3`, `test_process.cpp` (policy, allowlist, spawn/wait,
  cancel, parity).

## Phase 21 — WebSocket live reload / `apex3 dev`  ✅

- `<server live="on"/>` or `apex3 dev [port]` injects a small auto-reconnecting
  WebSocket client into HTML responses. The server fingerprints the published
  tree every 500 ms with `fs::stat()`; changes broadcast
  `{"type":"reload"}` on `/__apex3_live` (no second port).
- WebSocket handshake SHA-1 is local (`common/Sha1`), independent of TLS.
  Upgraded sockets are tracked with a mutex and removed on disconnect.

## Phase 22 — TLS / server hardening  ✅

- `SSL_CTX_free()` moved to `HttpServer::~HttpServer()`; `running_` atomic;
  access-log and rate-limit state protected by mutexes; keep-alive header now
  matches the actual loop decision.
- POSIX CMake: `_GNU_SOURCE`, `Threads`, optional unixODBC (`APEX3_NO_ODBC`),
  bundled SQLite header include path, configure-time asset C++ generation.
- `apex3 audit` prints live/exec policy and warns about
  `exec="shell"` without an allowlist.

## Phase 23 — Callback event loop  ✅

- `setTimeout` / `setInterval` / `clearTimeout` / `clearInterval` work as globals
  and under `time.*` in both engines; `clock.sleep(ms)` is the blocking helper.
- Timers are GC roots on the VM; due callbacks are drained after rendering
  (`apex3 run`, `apex3 dev`, server requests) and in the REPL. Server mode caps
  work per request (100 passes).
- `test_process.cpp` parity test `timers_run_callbacks_in_both_engines`.

## Phase 24 — Keep-alive + fixed thread pool  ✅

- HTTP/1.1 keep-alive, accept queue + fixed-size worker pool, per-request timed
  connections; rate limiter and access log hold under multiple connections.

## Phase 25 — Shared TLS (OpenSSL)  ✅

- ✅ `APEX3_WITH_TLS` default ON; `find_package(OpenSSL)` links `libssl` +
  `libcrypto`. If not found, HTTPS fails with a clear
  "TLS support is disabled in this build" error.
- ✅ POSIX client: `Http::request/get/downloadToFile` use the shared `net::`
  socket layer with OpenSSL (peer verification, SNI, redirects, chunked body).
- ✅ Windows client: WinINet now passes `INTERNET_FLAG_SECURE` for `https://`
  in all three entry points (previously scheme-only, which silently allowed
  a downgrade on `HttpOpenRequest`).
- ✅ Server-side TLS: `apex3 serve --tls-cert <pem> --tls-key <pem>` calls
  `HttpServer::startTls` (PEM cert/key, per-connection `SSL_accept`); flagged
  in `apex3 help`. WebSocket upgrade works over the TLS connection.
- ✅ Packaging copies the OpenSSL runtime DLLs next to the exe so a clean
  machine can start it; no Inno Setup required (ZIP + self-extracting exe).
- ✅ `tests/unit/test_tls.cpp` covers URL rejection and a missing-certificate
  error; both engines and both platforms share the exact error text.

## `apex3 test` runner  ✅

- ✅ `apex3 test [dir|file]` runs `*.test.apex3` files recursively **in-process**
  (no `std::system`, no hardcoded exe path, no Windows-only `>NUL`), with a
  PASS/FAIL summary and non-zero exit on failure. Works in both engines
  (`--tree`) and on Windows + POSIX.
- ✅ `test.eq/ok/no/fail` assertion namespace registered in the VM and tree
  engines with byte-identical error text; canonical names in `ApiNames.cpp`.
- ✅ Runnable example tests in `tests/apex3/`; docs in `docs/language.md` §8.9.

## Phase 26 — Language Features  ✅

- New capabilities for template syntax and standard library; every feature
  ships with spec (`docs/language.md`), test, and example.
- Language errors follow "identical error message" rule: Windows and POSIX
  produce the same text.
- ✅ Functional array helpers: `arr.map/filter/reduce/find/some/every` (with
  `array.*` spellings), callbacks `(item)` / `(acc,item)`, exact-output parity
  tests in both engines. `Vm::callExternal` now returns the callback's value so
  native methods can consume it (previously always nil).
- ✅ `for..of` loops and `switch`/`case`/`default`: the parser desugars both to
  ordinary index loops and if/else chains, so the VM and tree engines execute
  identical code — including nested `break`/`continue`. `of` added to the
  lexer keywords; `case`/`default` now accept the idiomatic `:`. Exact-output
  parity tests and `examples/control-flow.apex3`.
- ✅ `??=` and `?.` — `??=` desugars to `x = x ?? v` in the parser; `?.` now
  follows the VM's `OP_GET_PROP_OPT` semantics in the tree engine (nil/non-instance
  receiver or missing member → nil). Both are covered by exact-output parity tests.
- ✅ `defer <call>;` — per-frame LIFO cleanup (Go-style argument snapshot) in
  both engines: new `DeferStmt` AST node, `OP_DEFER` in the VM, and an
  `invokeUser` defer stack in the tree walker. Runs on normal/return/error frame
  exits; a `try` catch alone does not consume it; `finally` still skips returns.

## Phase 27 — Security  ✅

- **Request hardening**: `max-body`, `max-header`, `max-url` and `read-timeout`
  in `<security>` (also `<limits>`). Strict `Content-Length`, `413`/`414`/`431`/
  `408` responses, total read deadline, and access-log entries for failures.
- **CSP nonce**: `<security csp="nonce"/>` produces a fresh nonce per HTML
  response; only Apex3-generated scripts receive it, so no `'unsafe-inline'`
  for scripts. Error pages use `data-apex3-action` instead of `javascript:` URLs.
- **CSRF**: canonical `csrf.token()` / `csrf.verify()` in both engines with
  session-bound random tokens and constant-time verification. HMAC helpers,
  request-field lookup, and legacy `csrf_token()` / `csrf_verify()` /
  `security.csrfToken()` / `security.csrfVerify()` aliases. `examples/security.apex3` and
  `docs/security.md` document the form pattern.
- **Live socket**: Host/rate gates before upgrade; exact `/__apex3_live`,
  WebSocket v13, valid key, `Origin` policy (`self`/list/`*`), HMAC `token`,
  `101` access log with token redaction, and `min(max-body, 64 KiB)` frame/buffer caps.
- **Process hardening**: `env="clean"` strips secret-like variables, Win32 Job
  Objects / POSIX process groups kill the whole tree, timeout/cancel code `137`
  on both platforms, and `exec-log="on"` writes secret-free audit lines.
- **Audit**: `apex3 audit --json` emits a versioned JSON report with settings,
  summary and findings; exit codes `0`/`1`/`2`. Findings cover the new request,
  CSP, CSRF, WebSocket and process controls.
- `test_security.cpp` adds 12 tests; embedded-doc test covers `security.md`
  and the new example. win64 and POSIX/MSYS2 stay byte-compatible.
- **Follow-up hardening**: SMTP headers reject CR/LF and other control bytes,
  bodies are dot-stuffed, STARTTLS + `AUTH PLAIN` use configured credentials
  (env/file/inline) and never send them in cleartext. Cache TTL snapshots no
  longer resurrect expired entries as permanent ones, `min:`/`max:` bounds
  reject negative/malformed arguments, `cron.every` caps intervals at one day,
  POSIX process runs interleave stdin with stdout/stderr draining to avoid pipe
  deadlocks, and server-side sessions have TTL/idle refresh plus a hard entry
  cap. The public `apex3_execute()` C ABI runs a script and returns output/
  diagnostics without exceptions crossing the boundary.

## Phase 28 — Form / AJAX  ✅

- ✅ `req.json()` parses an `application/json` body; `res.json(v[, status])`
  sets status and content type. Both engines share one JSON parser/serializer.
- ✅ `csrf.field()` renders the hidden CSRF input; `sessions.regenerate()`
  rotates the signed session (fresh `_sid` + `_csrf`) for login flows.
- ✅ Full `crypto.*` / `enc.*` parity, including `enc.hex/unhex`, plus
  `html.escape/attr`, `text.slug/truncate`, `check.*`, `upload.*`, and
  canonical aliases registered through `ApiNames` in both engines.
- ✅ `examples/modern-api.apex3` plus `docs/language.md` / `docs/security.md`
  coverage; `apex3 examples modern-api` prints it from the binary.

## Phase 29 — Routing  ✅

- ✅ `route.get/post/put/delete/patch/any` registers named-function handlers;
  `route.param(name)` and `route.fallback(fn)` cover parameters and 404s.
- ✅ `<route method path target/>` config routes work in both engines;
  `examples/routes.apex3` is embedded in the binary.

## Phase 30 — Keep-alive + Thread  ✅

- ✅ HTTP/1.1 keep-alive, per-request timed connection and fixed-size thread
  pool; `net::` layer already ready with `waitReadable`.
- ✅ Rate limiter and access log hold under multiple connections.

## Phase 31 — Database  ✅

- ✅ Prepared queries, named connections and `db.transaction(handle, fn)` with
  automatic rollback in both engines. SQLite 3.53.4 is vendored into `apex3_core`,
  so the default database needs no OS/driver install on Windows or POSIX.
- ✅ Optional `mysql:` / `odbc:` connections remain opt-in; docs explain the
  extra driver requirements without making them a default dependency.
- PDO-style prefixes (`postgres:`, `pgsql:`, `sqlsrv:`, `mssql:`, `oracle:`,
  `db2:`, `firebird:`, `access:`, `oledb:`) now resolve to the system ODBC
  driver manager instead of failing with "unknown driver". `mysql:` falls
  back to ODBC when native libmariadb is absent. An `odbc_driver=` DSN key /
  `odbc-driver` config attribute overrides the built-in driver name. No
  remote client is bundled: the driver installed on the machine is always
  used; embedded/vendored drivers remain a future option.

## Phase 32 — DX (Developer Experience)  ✅

- ✅ Canonical `konu.eylem` names are listed by `apex3 help api`, including
  canonical-only namespaces, and lint hints point legacy names to them.
- ✅ Exact-output parity tests catch identical failures in both engines;
  parser/compiler fixes cover default parameters, `typeof`, `?:` and `??`.

## Phase 33 — Showcase  ✅

- ✅ Runnable examples ship embedded: `modern-api`, `routes`, `procedural`,
  `process`, `security`, `events`, and the extended server API example.

## Phase 34 — Extended server APIs  ✅

- ✅ `rate.limit/count`, server-side `sessions.store*`, `ws.clients/send/broadcast`,
  `tpl.partial/layout`, `i18n.t`, `mail.send`, `cron.every`, `csv.parse/stringify`,
  and the FS parity batch are available in VM and tree engines.
- ✅ Shared C++ helpers keep behavior byte-identical; new config sections are
  optional and dependency-free. Tree engine also exposes the VM's `Error`/
  `TypeError`/`RangeError` factories, `net.*` and `vm.*` (with `vm.gc() = 0`).
  CORS config parsing, `OPTIONS` preflight and PUT/DELETE/PATCH template routes
  were added; 327 unit tests pass on win64, win32 and POSIX/MSYS2.

## Phase 35 — Canonical API infrastructure  ✅

- ✅ Canonical `konu.eylem` registry (`common/ApiNames.cpp`) is the single source
  for `apex3 help api` and the dual-engine invariant test: every advertised
  name resolves to a function in both VM and tree engines. Legacy registrations
  stay intact; derived helpers live in `common/ValueUtils.h`.
- ✅ Derived helpers: `text.words/lines/camel/snake/reverse/format`,
  `arr.unique/first/last/flatten/chunk/zip`, `math.sum/avg/median`,
  `json.merge/keys/values`, `fs.readJson/writeJson`, `csv.objects/fromObjects`.
- ✅ New infrastructure with exact-output parity tests: `cache.*` (process-wide
  TTL string store), `req.header/query/body/method/path`, `res.status/header/send`,
  `sessions.get/set/has/id`, `crypto.uuid/sign/check`, `cron.cancel`,
  `ws.room/join/leave`, `log.audit`, `app.config`.

## Phase 36 — Node-like core completeness  ✅

Algorithms live once in `common/ValueUtils.h` and `common/TimeUtils.h`; both
engines marshal values only, so results are byte-identical.

- ✅ Functional collections: `arr.groupBy/flatMap/count/partition`,
  `arr.union/intersect/diff/range/shuffle` (seeded, deterministic).
- ✅ Statistics and numbers: `math.stddev/variance/percentile/gcd/lcm/roundTo`.
- ✅ Text and time: `text.title/count/match`, `clock.diff/add/weekday/iso/fromEpoch`.
- ✅ Data access: `json.get/has/set/del`, `fs.readLines/writeLines/move`,
  `xml.read/name/text/attr/children/get`.
- ✅ Request/response + introspection: `req.form/file/cookie/ip/userAgent`,
  `res.redirect/cookie/type`, `sessions.del/clear`, `cache.keys/size/ttl`,
  `rate.clear/peek`, `net.patch/head`.
- ✅ 7 new exact-output dual-engine parity tests; all names registered in the
  canonical registry (invariant test verifies both engines).

## Phase 37 — Live-system helpers  ✅

Shared algorithms live in `common/UrlUtils.h`, `common/RequestUtils.h`,
`common/Timer.h` and `common/Cache.h`; both engines only marshal values.

- ✅ Query/URL handling: `qs.parse/stringify`, `url.parse/build`. Repeated query
  keys stay in order; invalid percent escapes are passed through; credentials
  in proxied URLs are dropped; hosts are lower-cased.
- ✅ Proxy-aware request metadata: `req.protocol/host/secure/url` read
  `X-Forwarded-*` before `Host` and never trust a comma list past its first value.
- ✅ Counters and timers: atomic `cache.incr(k[,delta])` preserves TTL,
  `cache.expire(k,ttl)` changes it, `log.time/timeEnd` return elapsed ms
  (`-1` for an unknown/consumed label).
- ✅ Outbound JSON: `net.json(url[,body[,headers]])` sends GET/POST and parses
  the response with each engine's JSON parser.
- ✅ 4 new exact-output dual-engine parity tests; every name is in the canonical
  registry (invariant test verifies both engines); 304 unit tests pass on
  win64 and POSIX/MSYS2.

## Phase 38 — Deferred essentials  ✅

- ✅ `defer` language feature (see Phase 26) with exact-output parity tests for
  LIFO ordering, argument snapshots, return paths, error unwinding, nested
  frames and `finally` interaction. Top-level and non-call defers are parse
  errors with identical diagnostics in both engines.
- ✅ WebSocket message events: `ws.on("message", fn)` registers an engine-scoped
  `(handle, text)` callback; `ws.emit("message", handle, text)` dispatches in
  registration order and returns the callback count; `ws.off("message")` clears.
  Engines are request-scoped, so handlers deliberately stay engine-local instead
  of becoming dangling process-global callbacks. Identical validation and error
  text in both engines. The live server now runs a `ws.apex3` file from the
  served root per incoming text frame (fresh engine, hot reload, escaped frame
  text), so the hooks receive real messages; a server test covers both engines.
- ✅ File-backed cache snapshots: `cache.save(path)` / `cache.load(path)` use a
  deterministic sorted JSON shape (`[["key","value",ttl],...]`, `-1` = no TTL).
  `load` is atomic — a failed read or malformed file returns `false` without
  touching live entries. Implemented once in `common/Cache.h`.
- ✅ New complete API reference `docs/api-reference.md`: every canonical address
  with signature, Turkish purpose and legacy alias. Current registry:
  **321 unique addresses across 39 namespaces** (173 mapping rows, 172 real
  legacy names — including the classic globals, which remain registered unchanged);
  327 unit tests pass.
- ✅ Phase 39 — canonical homes for the remaining globals: `io.write`,
  `conv.str/int/len`, `err.make/type/range`, `req.files`, `sessions.touch`,
  `sessions.flashSet/flashGet` are implemented in both engines with byte-identical
  output and error text; all classic globals are mapped in the registry so
  `help api` and `lint` know their canonical spelling without removing or
  changing the globals themselves.
- ✅ Full canonical migration: every legacy call in `examples/`, `tests/` and
  `docs/` now uses `konu.eylem` addresses (1089 usages across 32 files), while
  the global layer stays byte-for-byte registered for compatibility. Added
  explicit regression coverage that legacy globals still work in both engines.
  Also fixed VM `req.query` to URL-decode values via the shared
  `vmutil::queryLookup`, matching the tree engine and the legacy `query` global.
- ✅ Phase 40 — ordered curriculum (`docs/egitim/`): a plan plus 13 lessons
   (`XX-egitim-<konu>.md`) teach **all 321 canonical addresses** in dependency
   order (io/conv/err → arr/test → text/html → math → json/csv/xml → fs/path/
   upload → clock/cron/cache → net/url/qs/enc → crypto/check/csrf → db/sql →
   req/res/route/sessions → ws/log/rate → sys/app/vm/mail/i18n/tpl), each with
   worked examples and an exercise + solution. Tables are generated from
   `docs/api-reference.md`, so signature/purpose/legacy columns stay in sync.
   The lessons are plain `.md` files only — deliberately **not** embedded and
   not added to `apex3 help`; the CLI's normal topic list stays unchanged.

## Phase 41 — Operator extensions  ✅

- ✅ New parser-level operators execute identically in the tree walker and VM:
  right-associative `**` with a shared integer fast path and float overflow
  fallback, strict `===`/`!==`, `in` (array membership / string substring),
  `~=` (regex match), integer `..` / `..<` ranges (max 100000 elements,
  ascending or descending), deterministic 64-bit bitwise and shift operators,
  `|>` pipelines, spread call arguments, `fn?.()` optional calls, and `||=` /
  `&&=` logical assignments that preserve the original value.
- ✅ `??` / `??=` are now **nil-only**: `false`, `0` and `""` are real values.
  Shared `common/OperatorMath.h` keeps exponent and shift behavior identical
  across win64, win32 and POSIX; exact-output dual-engine parity tests were
  added for every operator group and regression. 332 unit tests pass on all
  three targets.

## Phase 42 — `konu.eylem` API expansion  ✅

- ✅ 38 canonical-only addresses were added; the registry now advertises
  **359 unique addresses across 40 namespaces**. `ApiNames.cpp` remains the
  single source, so `apex3 help api`, lint hints and the dual-engine invariant
  test all see the same names.
- ✅ New helpers: `json.pretty/clone`, `path.abs/isAbs/relative/sep`,
  `url.join/encodeQuery`, `mail.validate`, `cron.once`, `i18n.has/locale`,
  `test.contains/throws`, `regex.test/match/replace/split`, `cache.remember`,
  `res.file/download`, `req.accepts/isJson`, `fs.safeWrite`, `db.count/exists/upsert`,
  `arr.sortBy/uniqueBy/min/max`, `ws.roomClients/disconnect`,
  `crypto.pbkdf2/aesEncrypt/aesDecrypt`, `tpl.render` and `upload.meta`.
- ✅ Shared helpers in `common/ApiExtraUtils.h` and `common/CryptoExtra.h` keep
  both engines byte-identical. `db.upsert` validates SQL identifiers, AES-GCM
  uses a random 12-byte IV plus a 16-byte tag, and `fs.safeWrite` accepts only
  safe relative paths. Callback errors now unwind cleanly in the VM so
  `test.throws()` and similar native callbacks leave the stack consistent.
- ✅ 9 new exact-output dual-engine parity tests; **341 unit tests pass** on
  win64, win32 and POSIX/MSYS2, and both script-level suites pass in VM and
  tree modes.

## Phase 43 — Serverless package distribution

- ✅ `APEX3_REGISTRY_URL` / `APEX3_REGISTRY_URLS` add static registry URLs
  without editing `config.xml`; `--registry <url>` replaces them for one command.
  Package install/cache paths now honor `${ENV:NAME}` expansion.
- ✅ `.github/workflows/release.yml` publishes on `v*` tags: win64, win32 and
  Linux are built/tested, installers are produced, the official
  `@Apex3/hello` smoke-test package is packed, and `index.xml` + `SHA256SUMS`
  are generated from the release assets. No package server or Cloudflare
  bucket is required; GitHub Releases is the only host.
- ✅ `installer/build-release-index.ps1` derives package name/version from each
  `.apackage` manifest and writes registry URLs with the exact release tag and
  SHA-256 checksums.
- ✅ 1 new config/registry test; **342 unit tests pass** on win64, win32 and
  POSIX/MSYS2, and both script-level suites pass in VM and tree modes.

## Phase 44 — Canonical API expansion  ✅

- ✅ 42 new canonical-only `konu.eylem` addresses (no legacy aliases);
  `ApiNames.cpp` now advertises **401 unique addresses across 40 namespaces**,
  with the 173 mapping rows unchanged.
- ✅ Tree and VM engines register every new address; 6 new exact-output parity
  tests in `tests/unit/test_vm.cpp`; **348 unit tests pass** on win64, win32 and
  POSIX/MSYS2.
- ✅ GitHub-only package distribution from Phase 43 is unchanged; no push to a
  remote repository.

## Planned — Database system (decisions)

Direction agreed after the system-driver fix: make driver *selection* smarter
and tighten the contract; do not add more bundled drivers.

### Principles (do not break)
1. **Never vendor a remote driver.** SQLite stays embedded (vendored amalgamation).
   MySQL/PostgreSQL/SQL Server always use the driver installed on the machine.
   Reasons: licensing (GPL/libmysqlclient conflict with LSH-1), binary size,
   update burden. A vendored driver is only thinkable with a permissive license
   and shipped as a separate `.apackage` with its own license notice.
2. **One implementation, two engines.** All `db.*` semantics live in `common/`;
   VM and tree only marshal values. Keep the exact-output parity tests.
3. **Positional `?` parameters and real prepared statements stay.** Driver-specific
   named parameters (`:name`) hurt portability.

### Priority queue
1. ~~**Driver candidate discovery** — done: built-in names plus drivers found
   through `SQLDrivers` are tried per family (e.g. `PostgreSQL Unicode`,
   `PostgreSQL Unicode(x64)`, `psqlODBC...`), so `odbc_driver=` is optional.~~
2. ~~**CLI diagnostics — done: `apex3 db drivers` lists installed ODBC drivers
   and usable aliases; `apex3 db check <name>` probes a named connection with
   the password masked. No script API changes.~~
3. ~~**DSN allow-list / secret hygiene — done: only known keys are accepted in
   a script DSN; ODBC-specific attributes are admin-only in `config.xml`;
   driver errors are masked before reaching a script or console.~~
4. ~~**Typed results** — done: tagged values (`null/int/float/text/blob`) are
   available through an opt-in `db.query(..., options)` flag (`"typed"` string
   or a class instance with `typed = true`). SQL NULL becomes `nil`, distinct from the
   TEXT value `"null"`. The default all-strings shape is untouched.~~
5. ~~**Connection lifecycle** — done: named connections are pooled in a
   process-wide, mutex-protected pool with max-idle, idle timeout and a health
   check, so a fresh per-request engine reuses the physical connection. Direct
   DSN opens stay unpooled; the DB API remains synchronous.~~

6. ~~**Query shortcuts + nested transactions** — done: `db.first` / `db.scalar`
   (same args as `db.query`, `nil` on no rows) and `db.savepoint` /
   `db.release` / `db.rollbackTo` (SQL SAVEPOINT with a validated name). Both
   engines share one implementation; exact-output parity tests added.~~
7. ~~**Pool observability** — done: `db.poolStats()` reports
   `[idle, opened, reused, reaped]` counters.~~

### Explicitly not planned
- Native driver per server instead of the generic ODBC path.
- Making `db.drivers()` optimistic again (it now reports only installed drivers).
- Breaking change to the `[header, rows...]` result shape.
- Async DB API.

### Done in this batch (system-driver hardening)
- PDO-style prefixes resolve to SQLite / native libmariadb / system ODBC.
- Braced DSN values (`pwd={p;a}`) and ODBC value quoting prevent connection
  string injection; doubled `}` is unescaped correctly.
- Windows ODBC diagnostics and connection strings use W APIs with UTF-8
  conversion, so non-ASCII error text is no longer mangled.
- `db.drivers()` lists families whose ODBC driver is actually installed;
  identical output in both engines.
- Driver candidate discovery: version/architecture differences need no
  configuration; an explicit `odbc_driver=` / `odbc-driver` still wins.
- `apex3 db drivers` and `apex3 db check <name>` CLI diagnostics (password
  masked); no script API additions.
- DSN allow-list rejects injected ODBC attributes; all DB errors are masked.
- ODBC text data path uses `SQL_C_WCHAR` / `SQL_WVARCHAR` on Windows (SQL text,
  parameters, column names, results and DBMS version); UTF-8 `SQL_C_CHAR` on
  POSIX.
- Typed query results (opt-in) tag SQL values as null/int/float/text/blob; SQL
  NULL is now distinguishable from the TEXT word `"null"`. Legacy shape kept.
- Named connections use a process-wide pool (max-idle, idle timeout, health
  check) shared across per-request engines; direct DSN opens stay unpooled.
- `db.first` / `db.scalar` shortcuts (with the same typed options as `db.query`),
  SQL SAVEPOINT-based nested transactions (`db.savepoint` / `db.release` /
  `db.rollbackTo`), and `db.poolStats()` counters. All added to both engines with
  exact-output parity tests. Functional array helpers (`arr.map/filter/reduce/
  find/some/every`) and callback return values from native methods (`Vm::callExternal`)
  are added with exact-output parity tests. `apex3 test` + `test.*` assertions
  are covered by parity tests. `for..of` / `switch` add lexer, parser and
  exact-output parity tests; 327 unit tests pass on win64, win32 and POSIX/MSYS2.

## Limitations / Notes
- MinGW GCC 16.2.0 (32-bit): C++14 target, no `std::filesystem`.
- With both MSYS2 environments present, win32 build needs `mingw32\bin`
  **before** `ucrt64\bin` in PATH; otherwise 32-bit `cc1plus.exe` loads
  64-bit `libstdc++-6.dll` and silently returns 1 with
  `STATUS_INVALID_IMAGE_FORMAT (0xC000007B)`.
- miniz compiled with `MINIZ_NO_STDIO` memory-based (MinGW lacks `_wfopen_s`).
- Win32 APIs mostly use ANSI (A) versions; non-ASCII characters in user
  names/folders may cause issues (Unicode migration targeted later). The ODBC
  path is fully Unicode on Windows: diagnostics, connection strings, SQL text,
  parameters, column names and results use W APIs with UTF-8 conversion
  (`SQL_C_WCHAR` / `SQL_WVARCHAR`).
- Registry source must be `http(s)://`; WinINet does not support `file://`.
- **Linux/POSIX (Phase 18)**: verification environment is MSYS2 POSIX layer
  (gcc 15.3, `_WIN32` undefined) — WSL/docker not installed. Real Linux build
  goes through same CMake flow; if `unixODBC` not installed, `db` ODBC driver
  closes with `APEX3_NO_ODBC` (sqlite/mysql unaffected).
  MariaDB native driver not in MSYS2 repo so `APEX3_WITH_MARIADB` is off.
- Embedded assets limited to LF: Windows `.rc` embeds raw bytes while POSIX
  producer reads with `req.file(READ)` and normalizes line endings; a CRLF asset
  would show different size on the two platforms. `.gitattributes` keeps
  checkout LF; `cmake/embed_assets.cmake` explicitly aborts the build on CR/NUL.
- Console output line endings follow platform convention (Windows text mode
  `\r\n`, POSIX `\n`); `help`/`examples`/error messages are **content-wise**
  byte-identical.
