# Security hardening

Apex3 ships with secure defaults for the local development server and exposes
explicit switches when a deployment needs something different. This document
describes the controls added in Phase 27. The general language reference is in
[language.md](language.md).

## 1. Recommended configuration

```xml
<config>
  <server host="127.0.0.1" port="8080" root="./examples"
          ws-origin="self" ws-token="on"/>
  <security csrf="on" csrf-param="csrf_token" csp="nonce"
            max-body="1m" max-header="16k" max-url="8k" read-timeout="5000"
            env="clean" kill-tree="on" exec-log="on">
    <headers nosniff="true" frame="SAMEORIGIN"
             referrer="strict-origin-when-cross-origin"/>
  </security>
  <session secret-env="APEX3_SESSION_SECRET" samesite="Lax"/>
</config>
```

All keys are optional; the values above are the recommended hardened values.
The same settings may be split across `<headers>`, `<limits>`, `<csrf>`, `<ws>`
and `<process>` children. `<server ws-origin="..." ws-token="..."/>` is also
accepted for older projects.

| Setting | Default | Effect |
|---------|---------|--------|
| `csrf` | `off` | Enables `csrf.token()` / `csrf.verify()` |
| `csrf-param` | `csrf_token` | Form/query field checked by the request helper |
| `csp` | *(static policy when set)* | `nonce` generates a fresh nonce per HTML response |
| `max-body` | `1m` | Request body cap; excess returns `413` |
| `max-header` | `16k` | Request header cap; excess returns `431` |
| `max-url` | `8k` | Request-target cap; excess returns `414` |
| `read-timeout` | `5000` | Total request read deadline (ms); returns `408` |
| `ws-origin` | `self` | Live-socket origin check; `*` disables it |
| `ws-token` | `on` | Requires an HMAC token on the live-socket upgrade |
| `env` | `inherit` | `clean` strips secret-like variables from children |
| `kill-tree` | `on` | Kills the whole process group/job on timeout or cancel |
| `exec-log` | `off` | Writes one secret-free audit line per child process |

## 2. Request bounds and malformed requests

`readRequest()` enforces all limits before routing:

- `Content-Length` must be a well-formed, non-negative decimal number. Missing
  or conflicting framing yields `400`.
- A body larger than `max-body` yields `413` without being buffered.
- Headers larger than `max-header` yield `431`.
- A request target larger than `max-url` yields `414`.
- A client that stalls past `read-timeout` yields `408`.

Successful and rejected requests are both written to the access log, including
the failure status and elapsed milliseconds. Header values injected into
responses are stripped of CR, LF and NUL to prevent response splitting.

## 3. Content-Security-Policy nonce

`<security csp="nonce"/>` generates a new nonce for every HTML response. The
value is used in the response header and only on `<script>` tags emitted by
Apex3 itself (identity console, error-page action handler, live reload):

```
Content-Security-Policy: default-src 'self'; script-src 'self' 'nonce-n...';
  style-src 'self' 'unsafe-inline'; img-src 'self' data:; connect-src 'self' ws: wss:;
  object-src 'none'; base-uri 'self'; frame-ancestors 'self'
```

Application inline scripts are deliberately **not** whitelisted: move them to
a local file or give them your own nonce. A static policy can still be supplied
with `<security headers csp="..."/>`. Error pages use a `data-apex3-action`
script instead of `javascript:` URLs, so they work under the strict policy too.

## 4. CSRF

Enable the helpers with `<security csrf="on"/>`. They are available in both
engines (VM and tree walker) and in the canonical `konu.eylem` form:

```apex3
<apex3>
  let token = csrf.token();
  let supplied = req.form("csrf_token");
  let message = "Submit the form.";
  if (supplied != "") {  // empty on GET, filled on POST
      message = csrf.verify(supplied)
          ? "Token verified."
          : "Invalid CSRF token.";
  }
</apex3>
<h1><apex3= message ></h1>
<form method="post">
  <input type="hidden" name="csrf_token" value="<apex3= token >">
  <button type="submit">Send</button>
</form>
```

- `csrf.token()` creates and stores a random token in the signed session
  (`_csrf`); repeated calls in one session return the same value.
- `csrf.field()` renders the hidden `<input name="csrf_token" value="...">`
  directly, so templates do not have to interpolate the token themselves.
- `csrf.verify(token)` uses a constant-time comparison against the session value.
- `sessions.regenerate()` clears the session and creates a fresh `_sid` plus a
  new `_csrf` token. Call it immediately after authentication to prevent
  session fixation. The short global `sessions.get(key)` remains a function, so the
  canonical namespace is plural (`sessions.*`).
- `sessions.storeSet(k,v)`, `storeGet(k)`, `storeDel(k)` and `storeClear()` keep
  private values in a process-wide server-side store keyed by the signed
  session's `_sid`. `sessions.regenerate()` drops the old id's stored values,
  so a rotated session cannot read the previous owner's data.
- `rate.limit(key, limit, windowSeconds)` and `rate.count(key, windowSeconds)`
  provide a thread-safe, script-keyed fixed-window limiter. Use a user/token id
  as the key; the server's `<security rate/window/ban>` limiter remains the
  per-IP HTTP gate.
- The server-side `csrfTokenFromRequest()` helper checks the configured form
  field, then the query string, then `X-CSRF-Token`.
- `newCsrfToken()` / `verifyCsrfToken()` are HMAC-SHA256 helpers for APIs that
  do not use sessions. They fall back to a process-local random secret when no
  session secret is configured, so tokens do not survive a restart.

CSRF verification is opt-in at the call site: Apex3 does not silently reject
mutable methods, because existing applications may use other defenses. Always
call `csrf.verify()` in `POST`/`PUT`/`PATCH`/`DELETE` handlers. Legacy names
`security.csrfToken()`, `security.csrfVerify()`, `csrf_token()` and
`csrf_verify()` remain aliases.

## 5. Outbound mail

`<mail>` supports SMTP delivery with credentials when a host is configured:

```xml
<mail host="smtp.example.com" port="587" user="bot@example.com"
      password-env="APEX3_SMTP_PASSWORD" tls="starttls"/>
```

Use `password-env`, `password-file` (first line of the file) or inline
`password` in that order of precedence. TLS is on by default (`starttls`);
`AUTH PLAIN` is refused on a cleartext connection. Header values are rejected
when they contain CR/LF or other control characters, and message bodies are
dot-stuffed so a line cannot terminate SMTP `DATA` early. With no host,
`mail.send()` writes to the configured spool `file` instead.

## 6. Live-reload WebSocket

`/__apex3_live` is the only WebSocket endpoint. Before sending `101`, the server
requires:

1. live reload enabled (`apex3 dev` or `<server live="on"/>`),
2. the exact path `/__apex3_live`,
3. `Sec-WebSocket-Version: 13` and a valid base64 `Sec-WebSocket-Key`,
4. an allowed `Origin` (`self` compares origin and `Host`, including default
   ports; a comma-separated list is also accepted; `*` disables the check),
5. a valid `token` query parameter when `ws-token="on"`.

The token is an HMAC of `host:port` keyed with the session secret (or a
process-local secret). Host allowlisting and rate limiting run before the
upgrade as well, so a socket cannot bypass those controls. Frames are limited
to `min(max-body, 64 KiB)`; fragmented, unmasked and oversized control frames
are closed. The `101` upgrade is recorded in the access log, with the `token`
query value replaced by `REDACTED` so the HMAC never lands in log files.

## 7. Child processes

Process creation is governed by `<security exec="off|argv|shell" allow="..."
exec-timeout="..." exec-max-output="..."/>`. `off` is the default for
`serve`/`dev`; `argv` is the default for `run`/`repl`. Add:

- `env="clean"` — keeps only runtime variables such as `PATH`, `SystemRoot`,
  `TEMP`, `HOME` and drops secret-like keys (`TOKEN`, `PASSWORD`, `API_KEY`, …).
- `kill-tree="on"` — Win32 Job Object with `KILL_ON_JOB_CLOSE`, or a POSIX
  process group killed with `SIGKILL`. A cancelled/timed-out child reports
  exit code `137` on both platforms.
- `exec-log="on"` — audit line with program basename, execution mode, exit
  code, duration and timeout flag. Shell command text and arguments are never
  written to the log.

`sys.run(argv, opts)` returns `[exitCode, stdout, stderr]`; `sys.spawn()`,
`sys.wait()` and `sys.kill()` use integer handles. `process.*` names are
aliases. See [language.md](language.md#53-safe-process-execution) and
`examples/process.apex3`.

## 8. Audit report

```powershell
apex3 audit              # human-readable report
apex3 audit --json       # machine-readable report
```

Exit codes are `0` (clean), `1` (warning) and `2` (critical). The JSON report
contains `version`, `config`, `root`, `listen`, `settings`, a `summary` and a
`findings` array with `level` and `message` fields. Findings now cover CSP
mode, CSRF, request bounds, read timeout, WebSocket origin/token policy,
session cookie `Secure` flag, process policy/environment/kill-tree/logging and
plaintext database credentials.

## 9. Platform notes

Windows uses Win32 Job Objects and anonymous pipes; POSIX uses process groups,
`fork`/`execvp` and `poll()`. Both platforms share the same parser, policy
checks, status codes, error messages and audit output. The embedded reference
includes this document (`apex3 help security`), `examples/security.apex3`
(`apex3 examples security`) and `examples/modern-api.apex3`
(`apex3 examples modern-api`).

## 10. Crypto helpers available to templates

`crypto.sha256(s)`, `crypto.hmac(k, m)`, `crypto.random(n)`, `crypto.eq(a, b)`,
`enc.b64(s)` and `enc.unb64(s)` expose the primitives used internally for
session signatures and CSRF tokens. Passwords should use `crypto.hash(pw)` and
`crypto.verify(pw, stored)`: the encoded value is
`$apex3$<iterations>$<salt-hex>$<hash-hex>` produced with PBKDF2-HMAC-SHA256,
and verification is constant-time. Both engines implement the same algorithms
and encoded format.
