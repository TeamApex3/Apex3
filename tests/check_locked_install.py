#!/usr/bin/env python3
"""End-to-end checks for `apex3 install --frozen` (CI lock mode).

    python tests/check_locked_install.py --exe build/bin/apex3 \
        --packer build/bin/apackage
"""
import argparse
import pathlib
import re
import subprocess
import sys
import tempfile

MANIFEST = ('<?xml version="1.0"?>\n'
            '<package name="demo" version="1.0.0">'
            '<description>frozen-mode demo</description></package>\n')
CONFIG = '<?xml version="1.0"?><config><server root="."/></config>\n'


def run(cmd, cwd):
    return subprocess.run(cmd, cwd=str(cwd), stdout=subprocess.PIPE,
                          stderr=subprocess.PIPE, universal_newlines=True,
                          encoding="utf-8", errors="replace")


def expect_failure(proc, needle):
    if proc.returncode == 0 or needle not in proc.stderr + proc.stdout:
        raise AssertionError(
            "expected failure containing %r, got code=%d out=%r err=%r" %
            (needle, proc.returncode, proc.stdout, proc.stderr))


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--exe", required=True)
    parser.add_argument("--packer", required=True)
    args = parser.parse_args()
    exe = str(pathlib.Path(args.exe).resolve())
    packer = str(pathlib.Path(args.packer).resolve())
    for path in (exe, packer):
        if not pathlib.Path(path).is_file():
            print("check_locked_install: missing executable: " + path)
            return 2

    with tempfile.TemporaryDirectory() as tmp:
        root = pathlib.Path(tmp)
        pkg = root / "pkg"
        proj = root / "proj"
        pkg.mkdir()
        proj.mkdir()
        (pkg / "apex3-package.xml").write_text(MANIFEST, encoding="utf-8")
        (pkg / "index.apex3").write_text('io.write("demo");\n', encoding="utf-8")
        (proj / "config.xml").write_text(CONFIG, encoding="utf-8")

        archive = root / "demo.apackage"
        packed = run([packer, "pack", str(pkg), str(archive)], root)
        if packed.returncode != 0 or not archive.is_file():
            raise AssertionError("apackage pack failed: " + packed.stderr)

        # First install creates the pin.
        installed = run([exe, "-c", "config.xml", "-i", str(archive)], proj)
        if installed.returncode != 0:
            raise AssertionError("install failed: " + installed.stderr)
        lock = proj / "apex3.lock"
        if not lock.is_file() or 'sha256="' not in lock.read_text(encoding="utf-8"):
            raise AssertionError("install did not write a sha256 pin")

        original = lock.read_bytes()

        # Frozen re-install succeeds and must not rewrite the lock file.
        (proj / "apex3_packages" / "demo").rename(
            proj / "apex3_packages" / "demo-moved")
        frozen = run([exe, "-c", "config.xml", "--frozen", "-i", str(archive)],
                     proj)
        if frozen.returncode != 0:
            raise AssertionError("frozen install failed: " + frozen.stderr)
        if lock.read_bytes() != original:
            raise AssertionError("--frozen rewrote apex3.lock")

        # A tampered pin is rejected.
        lock.write_text(
            re.sub(r'sha256="[0-9a-f]+"', 'sha256="' + "0" * 64 + '"',
                   original.decode("utf-8")), encoding="utf-8")
        expect_failure(
            run([exe, "-c", "config.xml", "--frozen", "-i", str(archive)], proj),
            "sha256 uyusmuyor")

        # A missing pin is rejected too.
        lock.write_text(
            re.sub(r' sha256="[0-9a-f]+"', "", original.decode("utf-8")),
            encoding="utf-8")
        expect_failure(
            run([exe, "-c", "config.xml", "--frozen", "-i", str(archive)], proj),
            "does not pin 'demo' with sha256")

        # Lock-mutating commands are refused in frozen mode.
        expect_failure(
            run([exe, "-c", "config.xml", "update", "--frozen"], proj),
            "cannot update packages with --frozen")
        expect_failure(
            run([exe, "-c", "config.xml", "remove", "demo", "--frozen"], proj),
            "cannot remove packages with --frozen")

    print("check_locked_install: frozen lock mode consistent")
    return 0


if __name__ == "__main__":
    sys.exit(main())
