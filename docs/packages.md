# Apex3 Package Manager

Node.js-inspired, XML-based package system. Packages are distributed as
`.apackage` (ZIP); project dependencies are declared in `config.xml`.

## Concepts

| Concept | Equivalent |
|---------|------------|
| `.apackage` | ZIP archive (manifest + source) |
| `apex3-package.xml` | Package manifest (like `package.json` in Node) |
| `config.xml` | Project configuration + dependencies (`.htaccess`-like) |
| `apex3_packages/` | Installed packages (like `node_modules` in Node) |
| `apex3.lock` | Resolved versions + source + sha256 |
| `index.xml` | Static registry (any URL) |

## Commands

```
apex3 -i [@scope/name | name | url | file]   # install (no arg: from config.xml)
apex3 -r <name>                              # remove
apex3 -u [name]                              # update (empty: all)
apex3 -ls                                    # list installed packages
apex3 search <term>                          # search registry
apex3 info <name>                            # package details
apex3 pack [output.apackage]                 # package project
apex3 -g ...                                 # global operation (backup: -g flag)
```

## Installation source order

1. **Local file** — `apex3 -i .\demo.apackage`
2. **URL** — `apex3 -i https://example.com/demo-1.0.0.apackage`
3. **Registry** — `apex3 -i demo` (or `@Apex3/http-router`)
4. Already installed → skipped.

**No code is executed during installation** (no post-install script).

## Hosting without a server (GitHub Releases)

A static `index.xml` is enough; Apex3 never needs a package API. The easiest
production setup is a GitHub Release:

1. Push a `v*` tag.
2. `.github/workflows/release.yml` builds/tests win64, win32 and Linux, creates
   installers, packs `packages/official/hello` into an `.apackage`, writes
   `index.xml` + `SHA256SUMS`, and uploads everything as release assets.
3. Point the CLI at the immutable `latest` asset URL:

```powershell
$env:APEX3_REGISTRY_URL = "https://github.com/OWNER/REPO/releases/latest/download/index.xml"
apex3 -i @Apex3/hello
```

`APEX3_REGISTRY_URLS` accepts comma-separated mirrors. For a one-off command,
`--registry <url>` replaces config/env registries entirely:

```powershell
apex3 --registry https://github.com/OWNER/REPO/releases/latest/download/index.xml -i @Apex3/hello
```

The workflow derives `OWNER/REPO` from `github.repository`, so no URL is
hard-coded in the source. `index.xml` entries always include a `sha256` from the
uploaded artifact. For another static host (R2 public bucket, Pages, a LAN
folder served over HTTP), run the generator with `-BaseUrl`:

```powershell
pwsh -NoProfile -File installer/build-release-index.ps1 `
  -DistDir dist -Repo owner/repo -Tag v0.1.0 `
  -BaseUrl https://static.example.com/apex3
```

`-Repo`/`-Tag` are still required as metadata; `-BaseUrl` replaces the package
URL prefix while checksums stay identical.

## `config.xml`

```xml
<?xml version="1.0" encoding="UTF-8"?>
<config>
  <server host="127.0.0.1" port="8080" root="."/>
  <errors mode="report" overlay="true"/>

  <dependencies>
    <package name="@Apex3/http-router" version="1.2.0"/>
    <package name="json" version="latest"/>
  </dependencies>

  <packages>
    <registry url="https://example.com/apex3/index.xml"/>
    <install-dir>apex3_packages</install-dir>
    <!-- <cache-dir>${ENV:USERPROFILE}/.apex3/cache</cache-dir> -->
  </packages>
</config>
```

- `apex3 -i` (no arg) → installs what's in `<dependencies>`.
- `apex3 -i demo` → installs and adds to `config.xml` `<dependencies>`.

## `apex3-package.xml` (package manifest)

```xml
<package name="@Apex3/http-router" version="1.2.0">
  <description>Simple HTTP router</description>
  <author>apex3 team</author>
  <license>MIT</license>
  <dependencies>
    <dep name="json" version=">=1.0.0"/>
  </dependencies>
</package>
```

## `index.xml` (registry)

A static file; can be hosted on GitHub raw, release, gist, or any web server.
No central server required.

```xml
<registry>
  <package name="demo" latest="1.0.0">
    <description>Example package</description>
    <version value="0.9.0" url="https://.../demo-0.9.0.apackage"/>
    <version value="1.0.0" url="https://.../demo-1.0.0.apackage" sha256="..."/>
  </package>
</registry>
```

If `sha256` is given, the downloaded archive is verified. Release builds create
this file with `installer/build-release-index.ps1`; the same script writes
`SHA256SUMS` for installers, archives, manifests and packages.

## `apex3.lock`

```xml
<lock>
  <package name="demo" version="1.0.0"
           url="https://.../demo-1.0.0.apackage" sha256="..."/>
</lock>
```

`apex3.lock` provides reproducible installation and is updated on remove/update.

## Layout

```
project/
├─ config.xml
├─ apex3.lock
└─ apex3_packages/
   ├─ demo/
   │  ├─ apex3-package.xml
   │  └─ src/...
   └─ @Apex3/
      └─ http-router/
         ├─ apex3-package.xml
         └─ src/...
```

- Local install: `./apex3_packages/`
- Global install (`-g`): `%USERPROFILE%\.apex3\apex3_packages\`
- Download cache: `%USERPROFILE%\.apex3\cache\`

The `@Apex3` scope is reserved for official/core packages.

## Security

- Path-traversal entries (`..`, absolute paths) are rejected when opening archives.
- `sha256` verification (if provided by registry).
- No code execution at install time.
