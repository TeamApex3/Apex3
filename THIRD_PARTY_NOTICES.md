# Third-Party Notices

Apex3 includes third-party components. Each component remains licensed under
its own license. The Apex3 license applies to Apex3's own code and assets, not
to third-party components.

## SQLite (amalgamation)
- Files: `third_party/sqlite3.c`, `third_party/sqlite3.h`, `third_party/sqlite3ext.h`
- License: Public domain (SQLite dedication)
- Source: https://www.sqlite.org/

## miniz
- Files: `third_party/miniz/*`
- License: MIT
- Copyright: Rich Geldreich / RAD Game Tools / Valve Software (see `third_party/miniz/LICENSE`)

## MariaDB Connector/C (vendored)
- Files: `third_party/mariadb-connector-c/*`
- License: LGPL-2.1-or-later (see `third_party/mariadb-connector-c/COPYING.LIB`)
- Source: https://mariadb.com/downloads/connectors/
- Note: Apex3 builds the vendored connector as a static library for the
  single-binary distribution. The connector's own license and notices remain in
  `third_party/mariadb-connector-c/`.

## OpenSSL (runtime dependency, when TLS enabled)
- Used via the system/toolchain OpenSSL libraries when `APEX3_WITH_TLS=ON`.
- License: Apache-2.0 (OpenSSL 3.x) per the installed OpenSSL distribution.
- Apex3 does not relicense OpenSSL.

## WiX Toolset extensions (packaging only, not distributed in runtime)
- Files: `.wix/extensions/*` (local packaging tooling)
- License: MS-RL / WiX Toolset license terms as provided by the extension packages.
