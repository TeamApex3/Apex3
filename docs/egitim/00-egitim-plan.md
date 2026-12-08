# Apex3 Learning Plan

This folder contains lessons that teach Apex3 **in order**. Each lesson builds on the previous one; in the final lesson you write a small app. Use [api-reference.md](../api-reference.md) and [language.md](../language.md) as reference; the lesson files answer "which address, when, and why".

## How to use

1. Read the lesson end to end.
2. Copy the example into an `<apex3>...</apex3>` block and run it with `apex3 run file.apex3`.
3. **Write the exercise yourself**, then check the solution.
4. If you get stuck, use `apex3 help api` (401 addresses) and `apex3 lint file.apex3` (canonical hints).

These lessons are **plain `.md` files under `docs/egitim/` only**; they are not included in `apex3 help` and are not embedded into the CLI. Normal help stays unchanged.

## Lessons

| # | Lesson | Namespaces | Addresses |
|---:|---|---|---:|
| 01 | [Getting started and first output](01-egitim-baslangic.md) | `io`, `conv`, `err` + grammar | 7 |
| 02 | [Arrays and testing](02-egitim-dizi.md) | `arr`, `test` | 36 |
| 03 | [Text and HTML](03-egitim-metin.md) | `text`, `html` | 26 |
| 04 | [Numbers](04-egitim-sayi.md) | `math` | 24 |
| 05 | [JSON, CSV, XML](05-egitim-veri.md) | `json`, `csv`, `xml` | 19 |
| 06 | [Files and paths](06-egitim-dosya.md) | `fs`, `path`, `upload` | 24 |
| 07 | [Time, scheduler, cache](07-egitim-zaman.md) | `clock`, `cron`, `cache` | 29 |
| 08 | [Network and URL](08-egitim-ag.md) | `net`, `url`, `qs`, `enc` | 19 |
| 09 | [Security and validation](09-egitim-guvenlik.md) | `crypto`, `check`, `csrf` | 24 |
| 10 | [Web: request, response, routing, session](10-egitim-web.md) | `req`, `res`, `route`, `sessions` | 45 |
| 11 | [Live system: WebSocket, log, rate limit](11-egitim-canli.md) | `ws`, `log`, `rate` | 23 |
| 12 | [System and helpers](12-egitim-sistem.md) | `sys`, `app`, `vm`, `mail`, `i18n`, `tpl` | 22 |
| | **Total** | **39 namespaces** | **321** |

> **Phase 42 addendum:** 38 new canonical addresses (`regex.*`, AES-GCM/PBKDF2, URL/path/JSON helpers, safe file writes, DB upsert/count/exists, and request/response helpers) were not added to these 13 lessons; for signatures and examples see the [API reference](../api-reference.md) and [language reference §5.8](../language.md#58-extended-konueylem-helpers).
> **Phase 44 addendum:** 42 more canonical addresses were added (no legacy names); the current runtime list is 40 namespaces / 401 addresses.

## Three golden rules

1. **Every callable is `subject.action`**: `io.write`, `conv.len`, `req.query`.
2. **Grammar is not API**: `if`, `for`, `return`, `defer`, `try/catch` are keywords.
3. **Legacy names are for compatibility**: `Write`, `str`, `len` still work, but new code should be canonical. `apex3 lint` reminds you.

## Two-engine rule

Apex3 has a tree (AST) engine and a VM (bytecode) engine. When you add or change an API, **both must produce the same output and the same error text**. Tests already enforce this (**348 tests, 0 errors**).
