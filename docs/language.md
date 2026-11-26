# Apex3 Language Specification

> Status: **Phase 41 (operator extensions)**. Code is read, parsed and executed
> via `apex3 run` / `apex3 serve`; errors are reported, the process stays alive.
> Default engine is bytecode VM; `--tree` switches to the tree walker. Error
> messages are in English; identical on both engines. Feature history and the
> current test count live in `docs/roadmap.md`.

## 1. Overview

Apex3 — **A**dvanced **P**rogramming **E**xtension for **X**ML/HTML —, a
server-side language embedded in HTML. Similar to PHP's `<?php ?>` model;
but the tag syntax is HTML-friendly and the language is object-oriented.

- **File extensions:** `.apex3` (page/program), `.apx3` (fragment/component/include).
- **Configuration:** `config.xml`.
- **Execution mode:** live. Code is checked on every run; if an error is found
  it is reported and the process continues running.

## 2. Template Model

A `.apex3` file contains two types of content:

1. **Literal HTML** — passed through to output as-is.
2. **Apex3 code blocks** — run only on the server, never sent to the client.

```
<h1>Hello</h1>
<apex3>
    let user = new User("Ali");
    io.write(user.greet());
</apex3>
<p>Now: <apex3= clock.now() ></p>
```

| Syntax               | Meaning                                       |
|----------------------|-----------------------------------------------|
| `<apex3> ... </apex3>` | Code block (expression/statement sequence)   |
| `<apex3= expression >` | Short output (prints the expression result) |

**Auto-escape:** Output of `<apex3= expression >` is HTML-escaped by default
(`<`, `>`, `&`, `"`, `'` → corresponding HTML entities). This protects user
input against XSS. For raw (unescaped) output use `io.write()` or explicitly
escape with `html.escape()`:

```apex3
let name = req.query("name") ?? "World";
<apex3= name >        <!-- auto-escaped (safe) -->
io.write(name);          <!-- raw output (unescaped) -->
io.write(html.escape(name));     <!-- explicitly escaped output -->
```

- `io.write()` produces raw output (no escaping).
- `html.escape(value)` HTML-escapes a value and returns it as a string.
- Full HTML pages like `app.info()` are not escaped (page integrity preserved).

**Security rule:** `<apex3>`/`<apex3=>` tags and their contents are not
reproduced in the response. Only generated output goes to the client.

Tags are case-insensitive (`<APEX3>` = `<apex3>`).

## 3. Implemented Syntax

```
fn greet(name = "World") {
    return "Hello, " + name + "!";
}

// Functions are first-class values in both engines: pass them, return them,
// recurse, and close over local state.
fn apply(f, value) { return f(value); }
fn makeAdder(step) {
    fn add(x) { return x + step; }
    return add;
}

class User {
    fn __construct(name) {
        this.name = name;
    }
    fn greet() {
        return "Hello " + this.name;
    }
}

let user = new User("Ali");
if (user.name != nil) {
    io.write(greet(user.name));
}
```

- **Value types:** `nil`, `bool`, `int`, `float`, `string`, `array`, `function`, `object`.
- **Arrays:** PHP-like ordered key-value maps.
- **Scope:** block-based; `let` and `fn` declare.
- **Comments:** `//` and `/* ... */` (in code blocks).
- **Function style:** default parameters (`fn f(a, b = 2)`), recursion,
  closures, `typeof f` → `"function"`, `?:`, and `??` all run identically in
  the tree and bytecode engines.

#### Procedural / functional style

Apex3 is both object-oriented and function-based. No new keyword was needed:
`fn` declarations, recursion, closures and first-class callbacks already exist
in both engines. What was missing has now been wired up:

- **Default parameters** — parsed but previously ignored; `fn f(a, b = 2)`
  now fills missing arguments from the default expression in both engines.
- **`typeof f`** in the tree engine — returns `"function"` for callables,
  matching the bytecode VM.
- **`?:` and `??`** — fixed a parser lookahead bug where optional chaining
  (`?.`) consumed a bare `?`, so ternaries and null-coalescing now work in
  call arguments and variable initializers. `??` is **nil-only**: `false`, `0`
  and `""` are real values and are never replaced.
- **`?.` (optional chaining)** — `obj?.field` returns `nil` when `obj` is nil,
  not an instance, or has no such field/method (the VM's `OP_GET_PROP_OPT`
  semantics; the tree walker takes the same paths). `fn?.()` additionally
  calls a callable only when it is non-nil, returning `nil` otherwise.
- **`??=`** — `x ??= value` desugars to `x = x ?? value`; assignment happens
  only when the current value is `nil`.

`apex3 examples procedural` prints a runnable example.

### Operators

All operators below are implemented in the parser so the tree walker and the
bytecode VM execute identical logic.

Precedence, from tightest to loosest: `**`; leading unary (`!`, `-`, `~`,
`typeof`); `* / %`; `+ -`; `<< >>`; `.. ..<`; `< <= > >= in ~=`;
`== != === !==`; `&`; `^`; `|`; `&&`; `||`; `?:` / `??`; assignments.
`**` is right-associative, and a leading unary operator binds looser than it
(`-2 ** 2` is `-4`, while `2 ** -1` is `0.5`).

| Syntax | Meaning |
|--------|---------|
| `a ** b` | Exponentiation, right-associative (`2 ** 3 ** 2` = `512`). Integer exponents use a shared 64-bit fast path with a float fallback on overflow; negative exponents return a float. |
| `a === b`, `a !== b` | Strict equality/inequality: both the runtime type and the value must match (`2 === 2.0` is `false`). |
| `a in b` | Array membership (by value) or substring test for strings. |
| `a ~= pattern` | Regular-expression match; the left side is stringified and the right side is the pattern. |
| `a..b`, `a..<b` | Integer range producing an array; `..` is inclusive, `..<` excludes the upper bound. Descending ranges work, and generation is capped at 100000 elements. |
| `a & b`, `a | b`, `a ^ b` | Bitwise AND, OR, XOR on 64-bit signed integers. |
| `~a` | Bitwise NOT on a 64-bit signed integer. |
| `a << b`, `a >> b` | Deterministic 64-bit left/right shifts (shared helper in both engines). |
| `a |> f` | Pipeline: desugars to `f(a)`; chains left to right (`x |> f |> g` = `g(f(x))`). |
| `f(...args)` | Spread arguments: expands an array into positional call arguments. |
| `f?.()` | Optional call: calls `f`, or evaluates to `nil` when `f` is `nil`. |
| `x ||= v` | Assign `v` only when `x` is falsy, preserving the original value otherwise (`x ? x : v`). |
| `x &&= v` | Assign `v` only when `x` is truthy, preserving the original value otherwise (`x ? v : x`). |
| `x ?? v`, `x ??= v` | Nil-coalescing: fall back only when `x` is `nil`; `false`, `0` and `""` are kept. |

```apex3
io.write(conv.str(2 ** 3 ** 2));        // 512
io.write(2 === 2.0);                    // false
io.write(3 in [1, 2, 3]);               // true
io.write("ell" in "hello");             // true
io.write("cat" ~= "^(cat|dog)$");       // true
io.write(conv.str((1..4)[2]));          // 3
io.write(conv.str(6 & 3));              // 2
fn inc(x) { return x + 1; }
io.write(conv.str(5 |> inc));           // 6
let xs = [1, 2, 3];
io.write(conv.str(sum(...xs)));         // 6 (spread)
let maybe = nil;
io.write(maybe?.() == nil);             // true
let a = 0; a ||= 5; io.write(a);        // 5
```

### for..of and switch

```apex3
let names = ["Ada", "Linus", "Grace"];
for (let name of names) {
    if (name == "Linus") { continue; }
    io.write(name);
}

switch (code) {
    case 1: io.write("one"); break;
    case 2: io.write("two"); break;
    default: io.write("other");
}
```

- `for (let x of expr)` iterates array values. `break` exits the loop and
  `continue` advances to the next element. The iterable must be an array.
- `switch` compares by value (no fall-through) and runs `default` when no case
  matches. `case 1: ...` and the older `case 1 { ... }` both parse.
- Both statements are desugared by the parser into ordinary loops and branches,
  so the tree and bytecode engines execute exactly the same code — including
  `break`/`continue` nesting. See `examples/control-flow.apex3`.

### try / catch / throw

```apex3
try {
    throw "an error occurred";
} catch (e) {
    io.write(e);            // user throw: binds the value directly
}

try {
    let x = nil;
    let y = x.field;     // runtime error
} catch (err) {
    io.write(err.message);  // Error object: .message field
}
```

- `throw <expression>;` throws a value and propagates to the nearest `catch`.
- In a `try` block both user `throw`s and runtime errors are caught.
- In a user `throw`, the `catch (e)` variable binds the thrown value.
- In a runtime error, `e` binds to an `Error` object with a `.message` field.
- `finally { ... }` is optional and runs after the try/catch path (including
  when an error was caught). Like the VM, a `return`/jump that leaves the frame
  before the compiled finally code does not run it.
- Uncaught `throw`s are reported as errors (process stays alive in live runtime mode).

### 3.1 `defer` — frame-exit cleanup

`defer <call>;` schedules a call for when the **function frame** exits. It is
valid only inside `fn` bodies and class methods; a top-level `defer` is a parse
error. The callee and the argument expressions are evaluated immediately at the
`defer` statement (Go-style argument snapshot), and the deferred call's return
value is discarded.

- Deferred calls run **LIFO** (last registered, first executed) on every frame
  exit: normal fall-through, `return`, or unwinding from a `throw`/runtime error.
- A `defer` registered inside a `try` does **not** run when that `try` catches;
  it runs when the enclosing function exits.
- Unlike `finally`, a `return` does **not** skip defers.
- Nested calls and recursion each get their own per-frame defer stack.

```apex3
fn trace(label) {
    defer io.write("exit:" + label);
    io.write("enter:" + label);
    return label;
}
io.write(trace("A"));   // prints: enter:Aexit:AA
```
For ordering, `defer io.write("1"); defer io.write("2"); return "R";` writes `21`
before `R` is returned.

## 4. Live Runtime Rules

- Parse and static checks run before execution.
- Every problem is reported with **line/column** info.
- An error does not terminate the process; server/worker stays alive.
- `<errors mode="throw">` in `config.xml` switches this to strict mode.

### 4.1 Full-Screen Error Page

During `serve`, if an error occurs the response body is **entirely** replaced
with the error page (partial output not preserved). The page shows:

- Error type badge (`RUNTIME ERROR`, `NOT FOUND`, ...)
- Error message in English (HTML-escaped)
- File, line/column and source line + cursor (`^`)
- Engine, request, version info
- **Reload** and **Back** buttons

`errors.mode="report"` + `errors.overlay="true"` (default): page auto-refreshes
every 2 seconds; you can save the source and see the error disappear.
`errors.mode="throw"` or `overlay="false"`: no auto-refresh; page is static.
403/404/405 responses use the same template (no refresh).

### 4.2 `app.info()` — Runtime Info

The `Apex3` namespace is a built-in object provided by the server. `Info()`
works in two forms:

```apex3
<!-- single key: returns plain data -->
<apex3= app.info("version") >        <!-- 0.1.0 -->
<apex3= app.info("engine") >         <!-- vm | tree -->
<apex3= app.info("platform") >       <!-- win64 | win32 | linux | macos | msys | posix -->
<apex3= app.info("uptime") >         <!-- seconds (int) -->
<apex3= app.info("errors") >         <!-- error count in this request -->
<apex3= app.info("request") >        <!-- "GET /path" or "" -->
```

```apex3
<!-- no args: full-screen info page (with Write) -->
io.write(app.info());
```

```apex3
<!-- assignable and indexable -->
let info = app.info();
io.write(info[0][0] + "=" + info[0][1]);   <!-- "version=0.1.0" -->
```

| Key | Type | Description |
|-----|------|-------------|
| `version` | string | `APEX3_VERSION_STRING` (e.g. `0.1.0`) |
| `engine` | string | `vm` or `tree` |
| `platform` | string | `win64`, `win32`, `linux`, `macos`, `msys` or `posix` |
| `uptime` | int | Seconds since static start |
| `request` | string | `METHOD path` or empty |
| `errors` | int | Error count reported in this request |

`io.write(app.info())` or `<apex3= app.info() >` output is the full-screen
"Apex3 Runtime Info" page (HTML). `Info("key")` always returns plain text/int
— never HTML. `io.write()` treats it as a specially-tagged array and prints it
as an HTML page; if it's not a normal array you get plain text with `conv.str()`.

The info page is generated by `collectInfoRows()`; `Info("none")` → `nil`.
Unexpected argument count: `Info() expects zero or one argument`.

## 5. `config.xml`

Found in the project root; behaves like `.htaccess` (applies to its directory
and subdirectories).

```xml
<config>
  <server host="127.0.0.1" port="8080" root="./examples" identity="on"/>
  <errors mode="report" overlay="true" detail="local"/>
  <security deny="*.inc" hidden="true" rate="300" window="60" ban="15"
            csrf="on" csrf-param="csrf_token" csp="nonce" cors="https://example.com"
            max-body="1m" max-header="16k" max-url="8k" read-timeout="5000"
            ws-origin="self" ws-token="on"
            env="clean" kill-tree="on" exec-log="on">
    <headers nosniff="true" frame="SAMEORIGIN" referrer="strict-origin-when-cross-origin"
             hsts="false"/>
    <deny patterns="private/*"/>
  </security>
  <session secret-env="APEX3_SESSION_SECRET" cookie="apex3_session"
           samesite="Lax" secure="false" maxage="0"/>
  <log file="access.log" format="common"/>
  <vm enabled="true"/>
  <extensions list=".apex3,.apx3"/>
  <dependencies>
    <package name="@Apex3/http-router" version="1.2.0"/>
  </dependencies>
  <packages>
    <registry url="https://example.com/apex3/index.xml"/>
    <install-dir>apex3_packages</install-dir>
  </packages>
</config>
```

| Field | Default | Description |
|-------|---------|-------------|
| `server.host` | `127.0.0.1` | Address to listen on |
| `server.port` | `8080` | Port to listen on |
| `server.root` | `.` | Publish root directory |
| `server.identity` | `on` | `Server`/`X-Powered-By` headers + `window.Apex3` console script (`off` for fully anonymous) |
| `server.live` | `off` | WebSocket live reload (`apex3 dev` turns it on) |
| `errors.mode` | `report` | `report` (live) or `throw` (strict) |
| `errors.overlay` | `true` | In report mode, auto-refresh error page every 2s |
| `errors.detail` | `local` | Source detail: `local` (loopback only), `always` (everyone), `never` (nobody) |
| `vm.enabled` | `true` | Bytecode VM (true) / tree walker (false) |
| `extensions` | `.apex3,.apx3` | Recognized file extensions |
| `dependencies` | — | Package dependencies |
| `packages.registry` | — | `index.xml` registry URLs (also settable via `APEX3_REGISTRY_URL` / `APEX3_REGISTRY_URLS`) |
| `packages.cache-dir` | `~/.apex3/cache` | Download cache (`${ENV:NAME}` expansion supported) |
| `packages.install-dir` | `apex3_packages` | Install directory (`${ENV:NAME}` expansion supported) |
| `security.deny` | — | Extra deny-list globs (comma-separated) |
| `security.hidden` | `on` | Deny hidden files/dirs (`.git`, `.env`...) |
| `security.hosts` | *(built-in)* | `Host:` allowlist; `*` disables |
| `security.cors` | — | `Access-Control-Allow-Origin` for cross-origin responses (`*` or an origin); empty disables CORS. `OPTIONS` returns `204` with `Allow`/`Allow-Methods`/`Allow-Headers` |
| `security.rate` / `window` / `ban` | `300`/`60`/`15` | Request limit per IP (seconds) and ban time; `rate="0"` disables |
| `security.headers` | `nosniff=on`, `frame=SAMEORIGIN`, `referrer=strict-origin-when-cross-origin` | Security headers; `csp`/`hsts` optional (`csp="nonce"` generates per-response nonces) |
| `security.max-body` / `max-header` / `max-url` | `1m` / `16k` / `8k` | Request size caps (`413` / `431` / `414`) |
| `security.read-timeout` | `5000` | Total request read deadline in ms (`408`) |
| `security.csrf` / `csrf-param` | `off` / `csrf_token` | Enables `csrf.token()` / `csrf.verify()` and sets the form field name |
| `security.ws-origin` / `ws-token` | `self` / `on` | Live-socket origin policy and HMAC upgrade token |
| `security.env` / `kill-tree` / `exec-log` | `inherit` / `on` / `off` | Child environment cleaning, group/job termination and secret-free exec audit |
| `security.exec` | `off` in `serve`/`dev`, `argv` for `run`/`repl` | `off` denies processes, `argv` allows program+args without shell, `shell` opts into shell commands |
| `security.allow` | — | Comma-separated program allowlist (basename match) |
| `security.exec-timeout` / `exec-max-output` | `5000` / `1048576` | Per-process timeout (ms) and stdout/stderr capture cap (bytes) |
| `session` | *(key closed)* | `secret\|secret-env\|secret-file`, `cookie`, `samesite`, `secure`, `maxage` — see §9.1 |
| `log.file` / `format` | — | Access log (writing `file` enables logging); `common`/`combined` |
| `database.default` / `connection` | — | Named DB connections — [database.md](database.md) |

Subdirectory `config.xml` inherits only the above **whitelist** fields
(`<errors>`, `<vm>`, extensions, security headers); server, database, session
and log settings are read only from root `config.xml` (`.htaccess` logic).

### 5.1 Security: deny list and `apex3 audit`

The server never serves these paths (existence not verified → 404):
`config.xml`, `.env*`, hidden directories (starting with `.`), `*.sql`,
`*.db`/`*.sqlite*`, `*.log`, `*.lock`, `*.key`/`*.pem`, `*.bak`/`*.old`/`*~`
backups, `apex3_packages/` and those added by `<security deny>`.
If `..` is in the path, the response is 403.

```powershell
apex3 audit              # config + served tree audit
apex3 audit --json       # machine-readable report
apex3 test [dir|file]    # run *.test.apex3 assertion tests
apex3 serve 8443 --tls-cert server.pem --tls-key server.key   # HTTPS
```

HTTPS/TLS is available when Apex3 is built with `APEX3_WITH_TLS=ON` (default;
requires OpenSSL at build time). `Http::get/request/downloadToFile` and
`net.get(url)` accept `https://`; the server enables TLS when both
`--tls-cert` and `--tls-key` (PEM) are supplied. Without TLS support,
HTTPS URLs fail with `TLS support is disabled in this build`. The packaged
binary ships the OpenSSL runtime DLLs alongside the executables.

Exit codes: `0` clean, `1` warning, `2` critical. The report covers CSP/CSRF,
request bounds, WebSocket policy, process hardening and plaintext credentials.
Full details: [security.md](security.md).

### 5.2 Memorable API names (`konu.eylem`)

Every canonical address has exactly one dot: a short subject and a short verb.
Old names keep working; `apex3 help api` prints the full legacy → canonical
table, and `apex3 lint` suggests the canonical address.

| Group | Canonical examples |
|-------|--------------------|
| Text / data | `text.upper(s)`, `text.pos(s,x)`, `text.words(s)`, `text.lines(s)`, `text.camel(s)`, `text.snake(s)`, `text.reverse(s)`, `text.format(pat,...)`, `text.title(s)`, `text.count(s,needle)`, `text.match(s,regex)`, `math.num(x)`, `json.write(v)`, `json.read(s)`, `json.get(o,k[,def])`, `json.has(o,k)`, `json.set(o,k,v)`, `json.del(o,k)` |
| Collections | `arr.add(a,v)`, `arr.map(a,fn)`, `arr.filter(a,fn)`, `arr.reduce(a,fn[,init])`, `arr.find(a,fn)`, `arr.some(a,fn)`, `arr.every(a,fn)`, `arr.unique(a)`, `arr.first(a)`, `arr.last(a)`, `arr.flatten(a)`, `arr.chunk(a,n)`, `arr.zip(a,b)`, `arr.groupBy(a,fn)`, `arr.flatMap(a,fn)`, `arr.count(a,fn)`, `arr.partition(a,fn)`, `arr.union(a,b)`, `arr.intersect(a,b)`, `arr.diff(a,b)`, `arr.range(lo,hi)`, `arr.shuffle(a[,seed])` (seeded, deterministic). Callbacks take `(item)` (or `(acc,item)` for reduce); the `array.*` spellings also work |
| Numbers | `math.abs/floor/ceil/round/trunc/sign/min/max/pow/sqrt/clamp/lerp`, `math.rand()`, `math.randInt(lo,hi)`, `math.sum(a)`, `math.avg(a)`, `math.median(a)`, `math.stddev(a)`, `math.variance(a)`, `math.percentile(a,p)`, `math.gcd(a,b)`, `math.lcm(a,b)`, `math.roundTo(x,digits)` (aggregate helpers take an array of numbers) |
| World | `fs.read(p)`, `fs.write(p,data)`, `fs.append(p,data)`, `fs.readLines(p)`, `fs.writeLines(p,lines)`, `fs.move(from,to)`, `path.dir(p)`, `path.join(a,b)`, `path.ext(p)`, `net.get(url)`, `net.post(url,body)`, `net.patch(url,body)`, `net.head(url)`, `net.json(url[,body[,headers]])`, `net.download(url,path)`, `db.exec(h,sql)`, `db.drivers()` |
| System | `log.print(...)`, `log.audit(msg)`, `log.time(label)`, `log.timeEnd(label)`, `sys.env("HOME")`, `sys.run(argv,opts)`, `sys.shell(cmd,opts)`, `sys.spawn(argv,opts)`, `sys.wait(handle)`, `sys.kill(handle)`, `clock.sleep(ms)`, `clock.now()`, `clock.today()`, `clock.fmt(...)`, `clock.diff(a,b)`, `clock.add(t,n,unit)`, `clock.weekday(t)`, `clock.iso(t)`, `clock.fromEpoch(t)`, `vm.gc()`, `vm.memory()`, `app.info()`, `app.config()`, `xml.read(s)`, `xml.name/text/attr/children/get(n,...)` |
| Web | `req.header(k)`, `req.query(name)`, `req.body()`, `req.method()`, `req.path()`, `req.protocol()`, `req.host()`, `req.secure()`, `req.url()`, `req.json()`, `req.form(k)`, `req.file(k)`, `req.files()`, `req.cookie(k)`, `req.ip()`, `req.userAgent()`, `res.json(v[,status])`, `res.status(code)`, `res.header(k,v)`, `res.send(v[,status])`, `res.redirect(url[,status])`, `res.cookie(k,v)`, `res.type(mime)`, `sessions.get(k)`, `sessions.get(k)` / `sessions.set(k,v)` / `sessions.has(k)` / `sessions.id()` / `sessions.del(k)` / `sessions.clear()`, `sessions.regenerate()`, `check.email(v)`, `csrf.token()`, `csrf.verify(v)`, `csrf.field()` |
| Query / URL | `qs.parse(s)`, `qs.stringify(pairs)`, `url.parse(s)`, `url.build(pairs)` — `s` is a raw query/URL string; pairs use `[key,value]` rows so `json.get/write` work directly |
| Crypto / encoding | `crypto.sha256(s)`, `crypto.hmac(k,m)`, `crypto.random(n)`, `crypto.eq(a,b)`, `crypto.hash(pw)`, `crypto.verify(pw,h)`, `crypto.uuid()`, `crypto.sign(key,msg)`, `crypto.check(key,msg,sig)`, `enc.b64(s)`, `enc.unb64(s)`, `enc.hex(s)`, `enc.unhex(s)`, `enc.url(s)`, `enc.unurl(s)` |
| Files / data | `fs.read(p)`, `fs.write(p,data)`, `fs.append(p,data)`, `fs.readJson(p)`, `fs.writeJson(p,v)`, `fs.list(p)`, `fs.stat(p)`, `fs.find(pat)`, `fs.copy(from,to)`, `fs.remove(p)`, `csv.parse(s)`, `csv.stringify(rows)`, `csv.objects(s)`, `csv.fromObjects(objs)`, `json.merge(a,b)`, `json.keys(o)`, `json.values(o)`, `html.escape(s)`, `text.slug(s)`, `check.email(v)` |
| Database | `db.open(dsn)`, `db.exec(h,sql,params)`, `db.query(h,sql,params[,options])`, `db.first(...)`, `db.scalar(...)`, `db.transaction(h, fn)` (BEGIN/COMMIT, automatic rollback on error), `db.savepoint(h,name)` / `db.release(h,name)` / `db.rollbackTo(h,name)`, `db.poolStats()`. PDO-style DSN prefixes (`sqlite:`, `mysql:`, `postgres:`, `sqlsrv:`, `oracle:`, `odbc:`, ...) resolve to the driver on the machine — SQLite is embedded, remote servers use system ODBC |
| Server | `route.get(path, fn)`, `route.post(path, fn)`, `route.any(path, fn)`, `route.fallback(fn)`, `route.param(name)` — register handlers in `<root>/routes.apex3`; `res.status(code)`, `res.header(k,v)` work inside them |
| Output / conversion / errors | `io.write(v)`, `conv.str(v)`, `conv.int(v)`, `conv.len(v)`, `err.make(msg)`, `err.type(msg)`, `err.range(msg)` — canonical homes for the classic globals (`Write`, `str`, `int`, `len`, `Error`, `TypeError`, `RangeError`), which keep working unchanged |
| Diagnostics | `log.print/info/warn/error/debug/table/clear(...)`, `console.*` (legacy spellings still work) |
| Rate limiting | `rate.limit(key, limit, windowSeconds)` → bool, `rate.count(key, windowSeconds)` → int, `rate.peek(key, windowSeconds)` → int, `rate.clear(key)` → bool (process-wide, script-keyed) |
| WebSockets | `ws.clients()` → opaque handle array, `ws.send(handle, text)` → bool, `ws.broadcast(text)` → delivered count, `ws.room(name)` → member handles, `ws.join(handle, name)` / `ws.leave(handle, name)` → bool |
| WebSocket events | `ws.on("message", fn)` registers a `(handle, text)` callback (engine-scoped), `ws.emit("message", handle, text)` fires callbacks in registration order and returns the count, `ws.off("message")` clears them. In the live server, a `ws.apex3` file in the served root is run per text frame so handlers actually receive messages |
| Server sessions | `sessions.storeSet(k,v)`, `sessions.storeGet(k)`, `sessions.storeDel(k)`, `sessions.storeClear()` — private values keyed by the session `_sid`; `sessions.get/set/has/id` address the signed cookie session; `sessions.touch()` updates the activity stamp and `sessions.flashSet(k,v)` / `sessions.flashGet(k)` store one-shot messages |
| Templates / i18n / mail | `tpl.partial(name[,data])`, `tpl.layout(name,content[,data])`, `i18n.t(key[,vars])`, `mail.send(options)` |
| Scheduling | `cron.every("5s" \| 5000, fn)` → timer id, `cron.cancel(id)` → bool; uses the shared event loop (`clock.repeat` semantics) |
| Cache | `cache.set(k,v,ttlSeconds)`, `cache.get(k)`, `cache.has(k)`, `cache.del(k)`, `cache.clear()`, `cache.keys()`, `cache.size()`, `cache.ttl(k)` (`-1` = no expiry, `0` = expired/absent), `cache.incr(k[,delta])`, `cache.expire(k,ttlSeconds)` — process-wide string store with TTL; `incr` is atomic and preserves TTL |

### 5.3 Live request helpers

`qs.*` and `url.*` turn raw strings into the same `[key,value]` pair arrays used
by `json.*`. Proxy headers are honoured by `req.protocol/host/secure`; labels
passed to `log.time` are process-wide and removed by `log.timeEnd`.

```apex3
<apex3>
    let params = qs.parse(request.query);
    let page = json.get(params, "page", "1");
    let target = url.parse(req.url());

    cache.incr("hits:" + req.ip(), 1);
    cache.expire("hits:" + req.ip(), 60);

    log.time("render");
    // ... build the page ...
    let ms = log.timeEnd("render");   // integer ms; -1 if label was not running

    res.header("X-Request-Url", target[3][1] + "?" + target[4][1]);
    io.write(qs.stringify([["page", page], ["elapsed", conv.str(ms)]]));
</apex3>
```

`net.json(url[,body[,headers]])` sends `GET` without a body or `POST` with one
(a string is sent verbatim, any other value is JSON-serialised), then parses the
response as JSON with the same shape as `json.parse`.

Optional root `config.xml` sections for the extended APIs:

```xml
<template dir="views"/>
<i18n dir="i18n" locale="tr" fallback="en"/>
<mail host="smtp.example.com" port="25" from="apex3@localhost"/>
<!-- development spool when no SMTP host is configured -->
<mail file="mail.log" from="apex3@localhost"/>
```

All new APIs work with no extra OS packages or drivers. `mail.send()` returns
`false` with a clear runtime error when neither `host` nor `file` is configured.
See `examples/extended-api.apex3`.

### 5.4 Safe process execution

```apex3
let r = sys.run(["git", "--version"]);
// r = [exitCode, stdout, stderr]
```

- No shell is used by default: `sys.run()` takes an argv array.
- `sys.shell("dir")` is only available when `<security exec="shell"/>`.
- `<security allow="git,python3"/>` restricts the program name.
- `exec-timeout` and `exec-max-output` bound CPU time and captured output.
- `popen()` is no longer used; Win32 pipes and POSIX `fork/execvp` share one
  implementation in `common/Process.cpp`, used by both engines.
- Per-call overrides are a class instance (not a JSON literal):

```apex3
class RunOptions {
    fn __construct(cwd, timeout) {
        this.cwd = cwd;
        this.timeout = timeout;
    }
}
let r2 = sys.run(["git", "--version"], new RunOptions(".", 5000));
```

- Async form (same policy/allowlist/limits):

```apex3
let h = sys.spawn(["git", "--version"]); // integer handle
let r = sys.wait(h);                    // [code, stdout, stderr]
let stopped = sys.kill(h);              // request termination
```

`sys.wait()` consumes the handle; `sys.kill()` returns `false` for an unknown
or already-waited handle. A killed child reports exit code `137`.

### 5.5 Callback event loop

Timers work in both engines and are drained after rendering (`apex3 run`,
`apex3 dev`, server requests):

```apex3
fn tick() { io.write("tick\n"); }
let id = clock.after(tick, 100);       // one-shot
let every = clock.repeat(tick, 1000);  // repeating (use sparingly in requests)
clock.stopAfter(id);
clock.stopRepeat(every);
clock.sleep(50);                       // blocking sleep in milliseconds
```

`setTimeout` / `setInterval` / `clearTimeout` / `clearInterval` exist both as
globals and under `time.*`. Server mode caps timer work per request. The REPL
also drains timers after each line and accepts `api` / `help` as commands.

### 5.6 Live reload / `apex3 dev`

`<server live="on"/>` (or `apex3 dev [port]`) injects a small WebSocket client
into HTML responses. The server fingerprints the published tree every 500 ms;
on a change it broadcasts `{"type":"reload"}` and the browser reloads. The
upgrade endpoint is `/__apex3_live`; no extra port is opened.

The upgrade is protected by the same Host allowlist and rate limiter as normal
requests, plus an origin check, an HMAC `token` query parameter, a valid RFC
6455 key and a small frame limit. See [security.md](security.md#5-live-reload-websocket).

### 5.7 Request, response, session and crypto helpers

These canonical names work in both engines (tree and VM) with identical
results. Old spellings such as `res.json()`, `csrf.token()` and
`crypto.hmac()` keep working.

```apex3
// JSON bodies and responses (server mode)
let body = req.json();                       // parse application/json body
io.write(res.json(body, 201));                  // sets status + Content-Type

// CSRF-ready forms, gated by <security csrf="on"/>
let field = csrf.field();                    // <input type="hidden" ...>
let ok = csrf.verify(req.form("csrf_token"));

// After a successful login: new id, empty session, fresh CSRF token
let newId = sessions.regenerate();

// Hashing and verification (PBKDF2-HMAC-SHA256)
let stored = crypto.hash("s3cret");          // $apex3$iterations$salt$hash
io.write(crypto.verify("s3cret", stored));
io.write(crypto.eq(crypto.hmac("k", "m"), crypto.hmac("k", "m")));
io.write(enc.b64("Apex3"));                     // base64 encode (enc.unb64 decodes)
```

`res.json(value)` keeps the historical one-argument behavior (status `200`).
`req.json()` raises a runtime error outside server mode. The short global
`sessions.get(key)` and `req.cookie(name)` remain functions for backward compatibility;
the canonical accessors live under the plural `sessions.*` namespace
(`sessions.get/set/has/id`) and the legacy `sessions.set(k,v)` / `res.cookie(k,v)` globals.
`cache.*` stores serialized strings with a TTL; `app.config()` exposes a safe
subset of `config.xml` as `[key,value]` pairs (secrets are omitted).
`log.audit(msg)` writes a `[AUDIT]` line to the script output stream.
`crypto.sign(key,msg)` returns a lowercase HMAC-SHA256 hex digest and
`crypto.check(key,msg,sig)` verifies it in constant time (`crypto.verify` is
already the password-hash verifier). See `examples/modern-api.apex3`.

### 5.8 Extended `konu.eylem` helpers

Phase 42 added 38 canonical-only addresses; Phase 44 added 42 more, for
**401 total across 40 namespaces**. Both engines register and test every address.
The authoritative signatures are in [api-reference.md](api-reference.md).

```apex3
io.write(json.pretty('{"a":1}'));                  // indented JSON text
io.write(json.write(json.clone([1,[2]])));        // deep copy
io.write(path.relative(path.abs('a'), path.abs('a/b')));
io.write(conv.str(path.isAbs('a')) + path.sep());
io.write(url.join('https://example.test/a/', 'b'));
io.write(url.encodeQuery([['a', 'x y'], ['b', 'c+d']]));
io.write(conv.str(mail.validate('a@example.test')));
io.write(i18n.locale() + conv.str(i18n.has('missing')));
io.write(regex.replace('a1b2', '[0-9]', 'X'));
io.write(json.write(regex.split('a,b;c', '[,;]')));
io.write(conv.str(regex.test('abc123', '[0-9]+')));
io.write(conv.str(test.contains('abcdef', 'cd')));
fn boom() { throw 'x'; }
fn make() { return 'value'; }
io.write(conv.str(test.throws(boom)));
io.write(cache.remember('key', 60, make));
io.write(conv.str(arr.min([3,1,2])) + conv.str(arr.max([3,1,2])));
```

`regex.match` returns capture groups (or nil), while `regex.replace` and
`regex.split` return text and an array respectively. `cache.remember` returns
the cached value as a string. Mixed `arr.sortBy` / `arr.min` / `arr.max` keys
use a deterministic type order (numbers, strings, other). `req.accepts`
honors `q=0`. `res.file` and `res.download` accept only safe relative paths
and sanitize the download filename. `fs.safeWrite` accepts only safe relative paths;
`res.file`, `res.download`, `req.accepts`, `req.isJson`, `ws.disconnect`,
`upload.meta` and `db.count/exists/upsert` are server-side helpers.
`crypto.pbkdf2` is always available; `crypto.aesEncrypt` / `crypto.aesDecrypt`
require `APEX3_WITH_TLS` and use a random 12-byte IV with a 16-byte tag.
`cron.once` accepts `ms`, `500ms`, `5s`, `1m` and `1h` intervals.

### 5.9 Security examples

`examples/security.apex3` shows a CSRF-protected form; `apex3 examples security`
prints it from the embedded binary. It requires `<security csrf="on"/>` in
`config.xml`. `apex3 examples modern-api` prints the new API example.

Package system details: [packages.md](packages.md).

## 6. `import` / Modules

```apex3
import "greeter.apx3";      // relative path or package path
io.write(hello());             // module function now accessible
```

- A module is loaded **only once** (repeated `import` in the same request is a no-op).
- A module is compiled/executed from its own source file; errors are reported
  with the **module file** location.
- Modules are resolved via `apex3_packages/` and the project root.

## 7. HTTP Server: `serve`, `request`, `response`

```powershell
apex3 serve            # host/port from config.xml
apex3 serve 9000       # port overridden
```

- Static files served as-is; files with extensions in `config.extensions`
  are rendered (`index.apex3` is the directory default).
- Template pages accept `GET`, `HEAD`, `POST`, `PUT`, `DELETE` and `PATCH`;
  `OPTIONS` is answered as a CORS preflight (`204`) and other methods get
  `405` with an `Allow` header. `request.method` reflects the actual verb.
- The server re-reads the file on every request → **hot reload** (changes
  reflected immediately).
- Per-directory `config.xml`: nearest ancestor config is merged with valid
  fields (`.htaccess` logic).

Built-in request values:

| Name | Meaning |
|------|---------|
| `request.method` | `GET`/`POST`/... |
| `request.path` | Request path |
| `request.query` | Raw query string; use `req.query(name)` to read a value |
| `request.body` | Raw body (text) |
| `request.headers` | Headers as `"Name: value"` strings; use `req.header(name)` to read one |
| `res.status(code)` | Response status code (default 200) |
| `res.header(name, value)` | Adds a response header |
| `res.redirect(url)` | 302 redirect |

## 8. Engine Choice: VM and Tree Walker

| Method | Effect |
|--------|--------|
| (default) | Bytecode VM |
| `apex3 run --tree` | Tree walker for this command |
| `apex3 run --vm` | VM for this command (overrides config) |
| `<vm enabled="false"/>` | Tree walker project-wide |

Both engines share the same language semantics and same error messages;
most tests check **parity** (output + errors) across both engines.

## 9. Standard Library

Core built-ins:

| Name | Meaning |
|------|---------|
| `io.write(value)` | Writes value to output |
| `conv.str(d)` / `conv.int(d)` | Convert to text / integer |
| `conv.len(d)` | Length of text or array |
| `clock.now()` | Local timestamp (`YYYY-MM-DD HH:MM:SS`) |
| `vm.gc()` | Force garbage collection; returns collected object count |
| `html.escape(value)` | HTML-escape a value |

Namespaces:

| Namespace | Members |
|-----------|---------|
| `string` | `upper lower trim split join replace indexOf contains startsWith endsWith slice repeat padLeft padRight toInt toFloat` |
| `array` | `push pop insert remove indexOf contains sort reverse slice concat clear map filter reduce find some every`. The functional helpers take a callback: `(item)` for `map/filter/find/some/every`, `(acc,item)` for `reduce`; both engines behave identically |
| `math` | `abs floor ceil round sign min max pow sqrt random clamp randomInt lerp trunc` |
| `time` | `now today epoch format parse` |
| `json` | `stringify parse` (objects as `[[key,value],...]` pair array) |
| `http` | `get(url)`; `post/put/delete(url [, body [, headers]])`; `request(method, url [, body [, headers]])` → `[status, body]`; network/HTTP error raises runtime error (headers: `"Name: value"` string array) |
| `sqlite` | `version() open(path) close(h) sys.shell(h, sql [, params]) req.query(h, sql [, params]) lastId(h) changes(h) begin(h) commit(h) rollback(h)` — `?` placeholders bound with `params` array (against SQL injection) |
| `db` | `open([name \| dsn [, user [, password]]]) drivers() driver(h) version(h) sys.shell(h, sql [, params]) req.query(h, sql [, params [, options]]) first(...) scalar(...) close(h) lastId(h) changes(h) begin(h) commit(h) rollback(h) savepoint(h,name) release(h,name) rollbackTo(h,name) poolStats()` — any SQL server through the driver installed on the machine; details: [database.md](database.md) |
| `Apex3` | `Info([key])` — runtime info or full-screen info page (see §4.2) |
| `console` | `log(...)`; `warn(...)`; `error(...)`; `info(...)`; `debug(...)`; `table(array)`; `clear()` — print/output to console (server side) |
| `test` | `eq(actual,expected)`; `ok(value)`; `no(value)`; `fail(message)` — assertions for `apex3 test` (§8.9), identical text in both engines |
| `sys` | `env(name)`; `platform()`; `pid()`; `exit(code)`; `version()` — system information and control |
| `process` | alias for `sys` — Node.js compatibility |
| `os` | `homedir()`; `tmpdir()`; `uptime()`; `arch()` — operating system information |
| `vm` | `vm.gc()`; `memoryInfo()` — virtual machine internals |
| `path` | `join(a, b)`; `dirname(path)`; `basename(path)`; `ext(path)`; `normalize(path)` — path manipulation |
| `net` | `get(url)`; `post(url [, body])`; `download(url, path)` — network operations |
| `encoding` | `urlEncode(s)`; `urlDecode(s)`; `hex(s)`; `unhex(s)` — percent/hex encoding (`enc.*` canonical aliases) |
| `Error` / `TypeError` / `RangeError` | constructor functions returning error objects with `.name` and `.message` (usable with `throw`) |
| `fs` | `readFile(path)`; `writeFile(path, content)`; `exists(path)`; `mkdir(path)`; `glob(pattern)` — file system operations |
| `crypto` | `sha256(data)`; `hmacSha256(key, data)`; `randomBytes(n)`; `constantTimeEquals(a, b)`; `base64Encode(data)`; `base64Decode(data)`; `passwordHash(password)`; `passwordVerify(password, hash)` — cryptography |
| `validation` | `required(value)`; `email(value)`; `min(value, n)`; `max(value, n)` — form validation |
| `response` | `json(value)` — set JSON response with Content-Type header |
| `rate` | `limit(key, limit, windowSeconds)`; `count(key, windowSeconds)` — script-keyed fixed-window limiter |
| `ws` | `clients()`; `send(handle, text)`; `broadcast(text)` — process-wide live-socket hub |
| `tpl` | `partial(name[, data])`; `layout(name, content[, data])` — `{{ placeholder }}` substitution from `<template dir>` |
| `i18n` | `t(key[, vars])` — file catalogs from `<i18n dir>/<locale>.txt` with `{name}` interpolation |
| `mail` | `send({to, subject, body[, from]})` — SMTP via `<mail host>` or dev spool via `<mail file>` |
| `cron` | `every(interval, fn)` — `"500ms"`, `"5s"`, `"1m"`, `"1h"` or plain milliseconds; reuses `setInterval` |
| `sessions` | `regenerate()`; `storeSet(k,v)`; `storeGet(k)`; `storeDel(k)`; `storeClear()` |
| `csv` | `parse(text)`; `stringify(rows)` — RFC 4180 style |

Session built-ins (§9.1):

| Name | Meaning |
|------|---------|
| `sessions.get(key)` | Reads value from session (`nil` if absent) |
| `sessions.set(key, value)` | Writes value to session; response gets `Set-Cookie` |
| `sessions.clear()` | Ends session (deleted with `Max-Age=0`) |

### 8.9 The `apex3 test` runner

`apex3 test [dir|file]` (default directory `tests`) finds `*.test.apex3` /
`*.test.apx3` files recursively and runs each in-process in the configured
engine (bytecode by default, tree with `--tree`). No external process or
shell is involved. A file passes when it renders with zero errors; a failing
assertion is reported with the exact assertion message and a non-zero exit
code:

```
  PASS  arrays.test.apex3
  FAIL  basics.test.apex3 (test.eq failed: expected '2' but got '1')

apex3 test: 1 passed, 1 failed
```

Assertions are available as the `test` namespace in both engines (with
byte-identical error text):

| Call | Meaning |
|------|---------|
| `test.eq(actual, expected)` | Equal by value (arrays compared elementwise); error shows both stringified values |
| `test.ok(value)` | Value is truthy |
| `test.no(value)` | Value is falsy |
| `test.fail(message)` | Unconditional failure with `message` |

Runnable examples live in `tests/apex3/`.

### 9.0 Functional array helpers

`arr.map/filter/reduce/find/some/every` do not mutate the input. Callbacks
receive one argument, the item; `reduce` receives `(acc, item)`:

```apex3
let a = [1, 2, 3, 4];
fn twice(x) { return x * 2; }
fn add(acc, x) { return acc + x; }
fn overTwo(x) { return x > 2; }
fn underThree(x) { return x < 3; }
let doubled = arr.map(a, twice);          // [2, 4, 6, 8]
let total = arr.reduce(a, add);           // 10
let withStart = arr.reduce(a, add, 10);   // 20
let firstBig = arr.find(a, overTwo);      // 3
let anySmall = arr.some(a, underThree);   // true
```

`find` returns `nil` when nothing matches. `some`/`every` return a bool and are
vacuously `false`/`true` for an empty array. `reduce` with no initial value errors
on an empty array. A non-function callback raises `... expects a function`;
both engines produce the same error text.

### 9.1 Signed Sessions

When `<session secret-env="APEX3_SESSION_SECRET"/>` is defined, the cookie value
is in `<hmac-sha256-hex>.<percent-encoded-payload>` format:

```xml
<!-- recommended: keep the secret in an environment variable -->
<session secret-env="APEX3_SESSION_SECRET"
         cookie="apex3_session" samesite="Lax"
         secure="true" maxage="3600"/>
```

- `secret`, `secret-env` (environment variable) or `secret-file` (first line of
  file) can be provided; in a project with a secret, unsigned/tampered cookies
  are **ignored** (session starts empty) — visitors cannot tamper content.
- In projects without a secret, the cookie goes as classic unsigned `k=v&k=v`
  (development mode, backward compatible).
- Payload cannot contain `;`, `=` or CR/LF (percent-encoded) → `Set-Cookie`
  header cannot be split.
- `apex3 audit` warns if no secret is defined.

All keys behave the same and produce the same error messages on both engines.

### Core Error Messages (English, parity-tested)

Both engines produce the same messages (`error: <msg>` + location + caret, to
stderr in CLI):

```
error: undefined variable 'x' --> page.apex3:3:12
  <apex3= x >
            ^
```

Common ones: `undefined variable`, `division by zero`, `property '<name>'
not found on '<Class>'`, `module not found`, `Info() expects zero or one argument`.

## 10. CLI Reference (installed binary)

Once installed, `apex3` is on PATH (User or Machine scope). The same commands
work from `build64\bin\apex3.exe` without installing.

| Command | Effect |
|---------|--------|
| `apex3 run <file>` | Render a template (bytecode VM by default; `--tree` / `--vm` override) |
| `apex3 lint <file>` | Structural check + canonical-name hints (`konu.eylem`) |
| `apex3 parse` / `tokens <file>` | AST dump / token stream |
| `apex3 serve [port]` | HTTP server (`exec` policy defaults to `off`) |
| `apex3 dev [port]` | Same server + WebSocket live reload (`<server live="on"/>`) |
| `apex3 repl` | Interactive evaluator; `api` / `help` are built-in commands |
| `apex3 audit` | Config + served-tree security audit (exit 0/1/2) |
| `apex3 help [topic]` | Embedded docs (`language`, `database`, `packages`, `security`, `roadmap`, `readme`, `header`, `api`) |
| `apex3 examples [name]` | Print an embedded example page |

Installation package layout: `bin/apex3.exe`, `bin/apackage.exe`, `docs/`,
`examples/`, `include/`, `install.ps1`, `uninstall.ps1`, `README.md`, `VERSION`.
See [README.md](../README.md#installation) for User/Machine scope commands and
uninstall.
