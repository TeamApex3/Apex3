# Apex3

> **A**dvanced **P**rogramming **E**xtension for **X**ML/HTML

A server-side and **live** programming language and runtime embedded in HTML. Similar to PHP's template model, object-oriented language; package system inspired by Node.js; XML-based configuration.

```
<h1>Hello, Apex3!</h1>
<apex3>
    let user = new User("Ali");
    io.write(user.greet());
</apex3>
```

`<apex3> ... </apex3>` and `<apex3= expression >` blocks run **only on the server**; raw source is never sent to the client.

## Status

- **Phase 0 — Skeleton:** ✅ template scanning, configuration, error reporting
- **Phase 1 — Package Manager:** ✅ `apex3 -i/-r/-u/-ls/search/info/pack`
- **Phase 2 — Lexer & Parser:** ✅ `apex3 parse` / `apex3 tokens` (AST generation)
- **Phase 3 — Interpreter:** ✅ `apex3 run` executes code, reports errors
- **Phase 4 — Modules:** ✅ `import`, `.apx3` fragments, import-once
- **Phase 5 — HTTP Server:** ✅ `apex3 serve`, `request`/`response`, hot reload
- **Phase 6 — Bytecode VM:** ✅ Default engine bytecode VM + GC + stdlib; `--tree` tree-walking interpreter (`<vm enabled>`)
- **Phase 7 — Live Error Page + Info():** ✅ English error messages, full-screen error/info page, `app.info()` (parity across both engines)
- **Phase 8–10 — Stdlib parity, try/catch, auto-escape:** ✅
- **Phase 11–12 — `sqlite` namespace + parameterized queries:** ✅
- **Phase 13 — `http.post/put/delete` + `http.request`:** ✅
- **Phase 14 — Security layer + server hardening:** ✅ deny list (404), host allowlist, security headers, rate limit (429), gzip + ETag/304, access log, `errors detail`, secret key, `apex3 audit`
- **Phase 15 — `db` namespace + signed session:** ✅ PDO-style DSN prefixes (`sqlite:`, `mysql:`, `postgres:`, `sqlsrv:`, `oracle:`, `odbc:`) resolve to the driver on the machine; SQLite embedded, remote via system ODBC, HMAC-SHA256 signed cookie
- **Phase 16–17 — Single-file binary + self-installing installer:** ✅ `Apex3-Setup-<version>-<arch>.exe` package self-extracts; docs and examples inside the binary (`apex3 help` / `apex3 examples`)
- **Phase 18 — Shared system/socket layer + Linux (POSIX):** ✅ same core built for win32/win64/**POSIX**; `platform`, `net` abstractions, POSIX `Fs`/`Http`/`SelfExtract` branches, C++ array embedding, Linux package (`installer/build-linux.sh`)
- **Phase 19 — Memorable `konu.eylem` API + parity:** ✅ canonical names in one table (`apinames`), legacy aliases kept, both engines register from the same source; `apex3 help api` / lint hints
- **Phase 20 — Safe process execution:** ✅ `sys.run(argv, opts)` / `sys.shell(cmd, opts)` + async `sys.spawn/wait/kill`, Win32 pipes + POSIX `fork/execvp`, config policy/allowlist/timeout/output cap; no `popen()`
- **Phase 21 — Live reload:** ✅ `apex3 dev`, `<server live="on"/>`, WebSocket reload broadcast, auto-reconnect client script
- **Phase 22 — TLS/WebSocket hardening:** ✅ independent SHA-1 handshake, keep-alive header consistency, synchronized log/rate-limit state
- **Phase 23 — Callback event loop:** ✅ `setTimeout`/`setInterval`/`clear*`, `clock.sleep`, drained per render and in the REPL, both engines
- **Phase 24 — Keep-alive + worker pool:** ✅ fixed thread pool, HTTP/1.1 keep-alive, thread-safe log/rate limiting
- **Phase 27 — Security hardening:** ✅ request size/timeout caps (413/414/431/408), nonce CSP, `csrf.token()`/`csrf.verify()` in both engines, protected live WebSocket, cleaned child env + kill-tree + exec audit, `apex3 audit --json` — [docs/security.md](docs/security.md)
- **Phase 28 — Form/API helpers:** ✅ `req.json()`, `res.json(v[,status])`, `csrf.field()`, `sessions.regenerate()`, full `crypto.*`/`enc.*` parity in both engines — `examples/modern-api.apex3`
- **Phase 29–31 — Routing, DB, DX:** ✅ named-function script routes, vendored dependency-free SQLite, `db.transaction()`, default parameters and functional-expression parity
- **Phase 32–34 — Extended server APIs:** ✅ `rate.limit`, server-side `sessions.store*`, `ws.send/broadcast`, `tpl.partial/layout`, `i18n.t`, `mail.send`, `cron.every`, `csv.*` and FS parity in both engines — `examples/extended-api.apex3`
- **Phase 25 — Shared TLS (OpenSSL):** ✅ `APEX3_WITH_TLS` (default ON) gives POSIX HTTPS via the shared `net::` layer, Windows HTTPS via WinINet `INTERNET_FLAG_SECURE`, `apex3 serve --tls-cert/--tls-key`, OpenSSL DLLs in the package, TLS smoke tests
- **DB continuation:** ✅ `db.first/scalar/poolStats`, savepoints (`db.savepoint/release/rollbackTo`), typed opt-in results, pooled connections, CLI `db drivers` / `db check`
- **Functional arrays:** ✅ `arr.map/filter/reduce/find/some/every` (and `array.*` aliases) with byte-identical VM/tree parity
- **`apex3 test`:** ✅ in-process runner for `*.test.apex3` files with `test.eq/ok/no/fail` assertions (both engines, no `std::system`) — `tests/apex3/`
- **Language control flow:** ✅ `for (let x of arr)` and `switch`/`case`/`default` with `break`/`continue`, desugared in the parser so both engines stay identical — `examples/control-flow.apex3`
- **Phase 35–38 — Canonical + live essentials:** ✅ 321 canonical `konu.eylem` addresses across 39 namespaces (legacy aliases and classic globals still work; every global now has a canonical address), `defer` frame-exit cleanup, `ws.on/emit/off` message events with a live `ws.apex3` frame hook, file-backed `cache.save/load`, live-system helpers (`qs.*`, `url.*`, `req.*` proxy metadata, `log.time*`, `net.json`, `cache.incr/expire`) — full reference: [docs/api-reference.md](docs/api-reference.md)
- **Phase 40 — Ordered tutorial set:** ✅ 13 lessons + plan (`docs/egitim/`), teaches the first **321 canonical addresses** in order with exercises; plain `.md` files only, not included in `apex3 help` — [docs/egitim/00-egitim-plan.md](docs/egitim/00-egitim-plan.md)
- **Phase 42 — Operators + `konu.eylem` expansion:** ✅ 359 canonical addresses across 40 namespaces, including `regex.*`, AES-GCM/PBKDF2, URL/path/JSON helpers, safe file writes, DB upsert/count/exists and request/response utilities; both engines register and test every address — [docs/api-reference.md](docs/api-reference.md)
- **Phase 44 — Canonical API expansion:** ✅ 42 canonical-only `konu.eylem` addresses added (401 total across 40 namespaces), registered and tested in both engines with dual-engine parity — [docs/api-reference.md](docs/api-reference.md)

**348 unit tests, 0 errors** (win64, win32 **and POSIX/MSYS2 verified**; Linux + Windows CI via GitHub Actions); engine parity (VM ≡ tree) included.

Details: [docs/roadmap.md](docs/roadmap.md), [docs/language.md](docs/language.md), [docs/database.md](docs/database.md), [docs/packages.md](docs/packages.md).

## License

Apex3 is source-available under the [Apex3 License](LICENSE):

- ✅ Anyone (individuals and companies) can use, run, modify, and share Apex3.
- ✅ You can build products/services with Apex3.
- ❌ You may **not** sell, rebrand, or distribute Apex3 (or a modified version) as a different/competing product.
- ✅ You **must** clearly state that it is Apex3 (or based on/includes Apex3).

Third-party components keep their own licenses. See [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) and the notices under `third_party/`.

## Requirements

- Windows 10+ (for win64 package; win32 package also works on older Windows)
  or Linux (POSIX) — same source, only the compiler defines `_WIN32`
- Build with MSYS2 (UCRT64 + i686 mingw-w64 toolchain) and CMake 3.10+;
  POSIX build with MSYS2 `usr` environment (`pacman -S msys2-devel make cmake`)
  or real Linux with gcc + make + cmake
- PowerShell recommended (Windows scripts only)

## Build

Toolchain via MSYS2; for both architectures:

```powershell
# win64 (default)
cmake -S . -B build64 -G Ninja -DCMAKE_BUILD_TYPE=Release `
  -DCMAKE_C_COMPILER=D:/Tools/msys64/ucrt64/bin/gcc.exe `
  -DCMAKE_CXX_COMPILER=D:/Tools/msys64/ucrt64/bin/g++.exe `
  -DCMAKE_MAKE_PROGRAM=D:/Tools/msys64/ucrt64/bin/ninja.exe
cmake --build build64

# win32
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release `
  -DCMAKE_C_COMPILER=D:/Tools/msys64/mingw32/bin/gcc.exe `
  -DCMAKE_CXX_COMPILER=D:/Tools/msys64/mingw32/bin/g++.exe `
  -DCMAKE_MAKE_PROGRAM=D:/Tools/msys64/ucrt64/bin/ninja.exe
cmake --build build
```

Required MSYS2 packages: `mingw-w64-ucrt-x86_64-{gcc,cmake,ninja}`, `mingw-w64-i686-gcc`.

> **When both MSYS2 environments are present**, for win32 builds
> `mingw32\bin` must come **before** `ucrt64\bin` in PATH: otherwise 32-bit
> `cc1plus.exe` loads 64-bit `libstdc++-6.dll` and exits with code `1` without
> any error message (`STATUS_INVALID_IMAGE_FORMAT`, `0xC000007B`).
>
> ```powershell
> $env:PATH = "D:\PROJELER\tools\msys64\mingw32\bin;" + $env:PATH
> cmake --build build
> ```

In MinGW builds, `APEX3_STATIC_EXE` (default **on**) statically links `libgcc`,
`libstdc++` and `libwinpthread` at link time: output is **only `apex3.exe`**,
no DLLs shipped, unaffected by old/incompatible `libstdc++-6.dll` on PATH.
The only DLLs the file imports are Windows' own (`KERNEL32`, `WS2_32`,
`WININET`, `ODBC32`, UCRT/msvcrt) — present on every machine. With
`APEX3_STATIC_EXE=OFF` the old behavior returns and CMake copies runtime DLLs
to the output directory.

### Linux / POSIX build

Target platform is determined by whether the compiler defines `_WIN32`; no
extra CMake option needed:

```sh
cmake -S . -B build-linux -DCMAKE_BUILD_TYPE=Release
cmake --build build-linux -j"$(nproc)"
./build-linux/bin/apex3_tests        # 348 tests, 0 errors
./build-linux/bin/apex3 help
```

- If `unixODBC` is not installed, the ODBC driver is disabled (`APEX3_NO_ODBC`);
  sqlite and mysql (if MariaDB connector present) are unaffected.
- Packaging: `sh installer/build-linux.sh -BuildDir build-linux`
  → `dist/apex3-<version>-linux-x64.tar.gz` (archs per `uname -m`;
  `-Arch linux-aarch64` etc. can be passed).
- Like Windows, docs and examples are embedded in the binary
  (POSIX: C++ array, not `.rc`).

## Usage

```powershell
build\bin\apex3.exe version
build\bin\apex3.exe lint examples\hello.apex3
build\bin\apex3.exe parse examples\hello.apex3   # AST dump
build\bin\apex3.exe tokens examples\hello.apex3  # token stream
build\bin\apex3.exe run  examples\hello.apex3    # bytecode VM
build\bin\apex3.exe run  examples\hello.apex3 --tree  # tree-walking interpreter
build\bin\apex3.exe serve 8080                  # live HTTP server
build\bin\apex3.exe dev 8080                    # server + WebSocket live reload
build\bin\apex3.exe help api                    # canonical konu.eylem names
build\bin\apex3.exe help                       # embedded docs list
build\bin\apex3.exe help language              # embedded language spec
build\bin\apex3.exe help database              # embedded database guide
build\bin\apex3.exe examples hello             # prints embedded example page
```

After the global install (new terminal, `apex3` is on PATH):

```powershell
apex3 version
apex3 help api                  # canonical konu.eylem names
apex3 run examples\process.apex3
apex3 dev 8080                  # live reload while editing files
```

`docs/` and `examples/` folders are **embedded into the binary itself** at
build time (Win32 RCDATA resource). Even if the user only gets `apex3.exe`,
`apex3 help` accesses documentation, `apex3 examples` prints sample pages;
`apex3 help header` prints `include/apex3/apex3.h` for everyone.

Live runtime info (`serve` or `run`):

```apex3
<!-- single key: plain value -->
<apex3= app.info("version") >

<!-- no args: full-screen "Apex3 Runtime Info" page -->
<apex3> io.write(app.info()); </apex3>
```

Errors are shown full-screen (source line + cursor + Reload); in `report` mode
auto-refreshes every 2s.

```powershell
build\bin\apex3.exe -i .\demo.apackage     # local install
build\bin\apex3.exe -i demo                # install from registry
build\bin\apex3.exe -ls                    # installed packages
build\bin\apex3.exe -r demo                # remove
build\bin\apex3.exe pack proje.apackage    # package
```

Package layout and format: [docs/packages.md](docs/packages.md).

### Database + session

```powershell
build\bin\apex3.exe audit           # security audit (0 clean / 1 warning / 2 critical)
build\bin\apex3.exe audit --json    # machine-readable report for CI
```

```apex3
<apex3>
    let conn = db.open();                                  // config.xml connection
    // let conn = db.open("mysql:host=127.0.0.1;dbname=app", "root", "pw");
    db.exec(conn, "INSERT INTO post (title) VALUES (?)", [req.query("title")]);
    let rows = db.query(conn, "SELECT id, title FROM post");
    // let typed = db.query(conn, "SELECT id FROM post", [], "typed"); // native types
    sessions.set("lastView", conv.str(clock.now()));                    // signed session
</apex3>
```

`db.open()` uses the pooled named connection from `config.xml` (max-idle, idle
timeout, health check); direct DSN opens stay unpooled. `db.query(..., "typed")`
is opt-in: SQL `NULL` becomes `nil`, distinct from the text `"null"`.
`db.first` / `db.scalar` are single-row/value shortcuts, `db.savepoint` /
`db.release` / `db.rollbackTo` give nested transactions, and `db.poolStats()`
exposes pool counters.

Details: [docs/database.md](docs/database.md) (sqlite/odbc/mysql DSNs,
secret management, pool + typed results), [docs/language.md](docs/language.md) §9.1 (signed cookie).

### Security (default on)

- `config.xml`, `.env*`, `*.sql`, `*.db`, `*.log`, `*.key`, `.git` and
  backups are **never** served (404); `..` in path → 403
- `Host:` header allowlist (DNS-rebinding); `X-Content-Type-Options`,
  `X-Frame-Options`, `Referrer-Policy` added to every response
- 300 requests / 60s per IP → `429 + Retry-After`
- gzip + `ETag`/`304` (personalized responses not cached)
- `<server identity="off"/>` disables `Server`/`X-Powered-By`/console script
  entirely (default: on — server identifies itself)
- `<errors detail="local"/>` source detail only to loopback
- `<session secret-env="APEX3_SESSION_SECRET"/>` → HMAC-SHA256 signed cookie
- `<log file="access.log"/>` → access log (log file itself on deny list)

## Installation

To build the installer package (Release binary + docs):

```powershell
cmake --build build                     # win32 (apex3 + apackage)
cmake --build build64                   # win64 (if available)
powershell -ExecutionPolicy Bypass -File installer\build-installer.ps1
# single arch: -Arch win32  or  -Arch win64
```

Outputs under `dist/`:

- `Apex3-Setup-<version>-<arch>.exe` — **single-file installer**: double-click
  to self-install (`%LOCALAPPDATA%\Programs\Apex3`, optional PATH entry).
  Can also be invoked with options like
  `Apex3-Setup-*.exe --install-dir D:\Apex3 --scope machine --no-path --quiet`,
  or `--extract-to <folder>` to only unpack files.
- `Apex3-<version>-win32.zip` / `Apex3-<version>-win64.zip` — portable archive;
  extract and run `install.ps1`
- If Inno Setup 6 is installed, additionally
  `Apex3-Setup-<version>-<arch>-InnoSetup.exe` (GUI) is produced

For production releases, push a `v*` tag: `.github/workflows/release.yml`
builds/tests all three targets, generates `index.xml` and `SHA256SUMS`, and
publishes the assets to **GitHub Releases**. No package server is needed —
set `APEX3_REGISTRY_URL` to the release's `index.xml` URL (or pass
`--registry <url>`) and install by package name. See
[docs/packages.md](docs/packages.md).

The installer file consists of the exe with an appended ZIP and 16-byte tail
(`[exe][zip][signature + size]`); it self-extracts: while the exe runs, the
ZIP unpacks the whole package (including `bin`) alongside. So the downloaded
**single file** is enough to install — whether double-clicked or extracted with
7-Zip and `Install.cmd` run. ZIP remains an alternative inside the package.

The installer adds `Apex3` (command line), `Apex3 Docs` and `Uninstall Apex3`
shortcuts to the Start menu; all three use the project logo (`Apex3_logo.ico`).
The logo is also embedded in the EXE: Explorer, console window, and the
self-extracting installer all show the same icon.

The `bin\` folder in the archive contains **`apex3.exe` + `apackage.exe`** (and
no runtime DLLs in the default static build); everything else is inside the
file: SQLite, gzip, signed session, rate limit, audit. The default database is
the embedded SQLite — no OS library or driver is needed. For remote servers,
Apex3 always uses the driver on the machine: on Windows `ODBC32.dll` ships with
the OS, while Linux/POSIX needs `unixodbc` (build + run) and the server's ODBC
driver (e.g. `odbc-postgresql`). PDO-style DSNs (`postgres:`, `sqlsrv:`,
`mysql:`, ...) try a list of candidate driver names and fall back to matching
drivers installed on the machine, so version differences need no configuration.
Run `apex3 db drivers` to inspect the system and `apex3 db check <name>` to test
a connection from `config.xml`. See [docs/database.md](docs/database.md) for the
full Linux package list and `odbc_driver=` / `odbc-driver` overrides. A native
MySQL/MariaDB driver can optionally be built with `libmariadb`; it is not
required.

Common user path (ZIP):

```powershell
Expand-Archive Apex3-0.1.0-win64.zip -DestinationPath .
powershell -ExecutionPolicy Bypass -File Apex3-0.1.0-win64\install.ps1 -Scope User
apex3 version    # new terminal window
```

Global scope (run the `install.ps1` **from the extracted package or `dist` stage**,
not from the source root):

```powershell
# user-wide, no administrator rights (default)
powershell -ExecutionPolicy Bypass -File dist\Apex3-0.1.0-win64\install.ps1 -Scope User

# machine-wide: requires an elevated PowerShell
powershell -ExecutionPolicy Bypass -File dist\Apex3-0.1.0-win64\install.ps1 -Scope Machine
```

Both write the `bin` folder to the matching `Path` environment variable, create
Start menu shortcuts and an uninstall registry entry. Optional flags:
`-InstallDir "D:\Apex3"`, `-NoPath`, `-Quiet`.
`apex3 version` in a **new** terminal confirms the PATH entry.

Uninstall:

```powershell
powershell -ExecutionPolicy Bypass -File "$env:LOCALAPPDATA\Programs\Apex3\uninstall.ps1"
```

Installation copies files to the target directory, adds `bin` to PATH (User or
Machine), creates Start menu shortcuts and registry uninstall entry.

### Linux package

```sh
tar -xzf apex3-0.1.0-linux-x64.tar.gz
sh apex3-0.1.0-linux-x64/install.sh            # --install-dir /opt/apex3 --scope machine etc.
apex3 version      # new session (PATH written to ~/.profile)
```

Uninstall: `sh ~/.local/opt/apex3/uninstall.sh` (user scope) or
`sudo sh /opt/apex3/uninstall.sh` (machine scope). `install.sh`/`uninstall.sh`
accept `-InstallDir`, `-Scope user|machine`, `-NoPath` and `-Quiet` flags with
the same names as `install.ps1`.

## Tests

```powershell
cmake --build build
build\bin\apex3_tests.exe
ctest --test-dir build --output-on-failure
```

Same test binary on POSIX:

```sh
cmake --build build-linux && ./build-linux/bin/apex3_tests
```

## Project Structure

```
packages/
  core/     Language engine (common, ast, lexer, parser, vm, interp, config, server, net, template)
  pkg/      Package manager (manifest, registry, lock, archive, manager)
  runtime/  Public C API (include/apex3/apex3.h)
  cli/      CLI entry point (main.cpp)
third_party/miniz/   Embedded ZIP
tests/unit/     Unit tests
docs/           Roadmap, language, security, database, packages
examples/       Example .apex3 files
```
