#!/usr/bin/env python3
"""Regression checks for `apex3 audit --json` findings.

Run from the repository root with an explicit binary, or let the script find
one of the standard build directories:

    python tests/check_audit.py --exe build/bin/apex3
"""
import argparse
import json
import pathlib
import subprocess
import sys
import tempfile

BASE_CONFIG = """<?xml version="1.0" encoding="UTF-8"?>
<config>
  <server host="127.0.0.1" port="8080" root="."/>
  <security csrf="on" csp="nonce" {security}/>
{deps}{session}</config>
"""

DEPS = ("  <dependencies>\n"
        '    <package name="demo" version="1.0.0"/>\n'
        "  </dependencies>\n")

LOCK_PINNED = (
    '<?xml version="1.0" encoding="UTF-8"?>\n'
    "<lock>\n"
    '  <package name="demo" version="1.0.0" sha256="%s"/>\n' % ("a" * 64)
    + "</lock>\n"
)

LOCK_UNPINNED = """<?xml version="1.0" encoding="UTF-8"?>
<lock>
  <package name="demo" version="1.0.0"/>
</lock>
"""


def find_exe():
    candidates = [
        "build/bin/apex3",
        "build/bin/apex3.exe",
        "build64/bin/apex3.exe",
        "build32/bin/apex3.exe",
    ]
    for candidate in candidates:
        if pathlib.Path(candidate).is_file():
            return candidate
    return None


def run_audit(exe, security="", deps="", session="", lock=None):
    with tempfile.TemporaryDirectory() as tmp:
        root = pathlib.Path(tmp)
        (root / "config.xml").write_text(
            BASE_CONFIG.format(security=security, deps=deps, session=session),
            encoding="utf-8")
        if lock is not None:
            (root / "apex3.lock").write_text(lock, encoding="utf-8")
        proc = subprocess.run(
            [exe, "audit", "--json", "-c", "config.xml"],
            cwd=str(root), stdout=subprocess.PIPE, stderr=subprocess.PIPE,
            universal_newlines=True, encoding="utf-8", errors="replace")
        if proc.returncode not in (0, 1, 2):
            raise AssertionError(
                "audit failed (%d): %s" % (proc.returncode, proc.stderr))
        return json.loads(proc.stdout)


def expect(report, needle, present=True):
    found = any(needle in item["message"] for item in report["findings"])
    if found != present:
        raise AssertionError(
            "expected %r %s in audit output: %s" %
            (needle, "present" if present else "absent",
             "\n".join(item["message"] for item in report["findings"])))


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--exe", default=None)
    args = parser.parse_args()
    exe = args.exe or find_exe()
    if not exe or not pathlib.Path(exe).is_file():
        print("check_audit: no apex3 executable found (use --exe)")
        return 2

    # Missing lock file while dependencies are declared.
    report = run_audit(exe, deps=DEPS)
    expect(report, "apex3.lock is missing")
    if report["summary"]["warning"] < 1:
        raise AssertionError("missing lock did not produce a warning")

    # Lock exists but a package is not pinned with sha256.
    report = run_audit(exe, deps=DEPS, lock=LOCK_UNPINNED)
    expect(report, "unpinned package(s)")
    expect(report, "apex3.lock is missing", False)

    # Fully pinned lock is reported as clean.
    report = run_audit(exe, deps=DEPS, lock=LOCK_PINNED)
    expect(report, "pins 1 package(s) with sha256")
    expect(report, "unpinned package(s)", False)

    # exec allowlist entries must be program names, not paths/patterns.
    report = run_audit(exe, security='allow="../bin/sh"')
    expect(report, "not a program name")

    # WebSocket origin allowlist must carry a browser origin scheme.
    report = run_audit(exe, security='ws-origin="javascript://evil"')
    expect(report, "unexpected origin scheme")

    # Plaintext / short session secrets and SameSite=None need Secure.
    report = run_audit(
        exe, session='  <session secret="short" samesite="None"/>\n')
    expect(report, "plaintext in config.xml")
    expect(report, "shorter than 16 characters")
    expect(report, "SameSite=None requires Secure")

    # TLS posture: default is safe, weak/relaxed settings are reported.
    report = run_audit(exe)
    expect(report, "minimum TLS version: 1.2")
    expect(report, "TLS certificate chain and hostname verification enabled")
    report = run_audit(
        exe, security='tls-min="1.0" tls-verify="off" tls-hostname="off"')
    expect(report, "minimum TLS version is 1.0")
    expect(report, "TLS verification is relaxed")

    print("check_audit: audit findings consistent")
    return 0


if __name__ == "__main__":
    sys.exit(main())
