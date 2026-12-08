#!/usr/bin/env python3
"""Static consistency checks for Apex3 docs and embedded assets.

No third-party dependencies. Run from any directory:

    python3 tests/check_docs.py

Checks:
  * every asset listed in CMakeLists.txt exists and is plain LF text
    (the embed step aborts on CRLF/NUL to keep win32/win64/POSIX byte parity);
  * docs/exemplars advertised as embedded stay in APEX3_ASSETS;
  * relative Markdown links point to an existing file and, for `#anchor`
    links, to an existing heading in that file.
"""

from __future__ import annotations

import re
import sys
from pathlib import Path
from urllib.parse import unquote

ROOT = Path(__file__).resolve().parents[1]
errors: list[str] = []


def fail(message: str) -> None:
    errors.append(message)


def slugify(heading: str) -> str:
    text = unquote(heading.strip().lower())
    kept = "".join(ch for ch in text if ch.isalnum() or ch in " -_")
    return re.sub(r"\s+", "-", kept).strip("-")


def headings(path: Path) -> set[str]:
    result: set[str] = set()
    for line in path.read_text(encoding="utf-8", errors="replace").splitlines():
        match = re.match(r"^#{1,6}\s+(.*?)\s*#*\s*$", line)
        if match:
            result.add(slugify(match.group(1)))
    return result


def check_assets() -> None:
    cmake = (ROOT / "CMakeLists.txt").read_text(encoding="utf-8")
    block = re.search(r"set\(APEX3_ASSETS\s*\n(.*?)\)", cmake, re.S)
    if not block:
        fail("CMakeLists.txt: APEX3_ASSETS block not found")
        return

    assets: list[str] = []
    for line in block.group(1).splitlines():
        entry = line.strip().rstrip(")").strip()
        if entry and not entry.startswith("#") and "(" not in entry:
            assets.append(entry)
    if not assets:
        fail("CMakeLists.txt: APEX3_ASSETS is empty")
        return

    for rel in assets:
        path = ROOT / rel
        if not path.is_file():
            fail(f"embedded asset missing: {rel}")
            continue
        data = path.read_bytes()
        if b"\r" in data or b"\0" in data:
            fail(f"embedded asset is not plain LF text: {rel}")

    # README advertises these through `apex3 help` / `apex3 examples`.
    advertised = {
        "README.md",
        "docs/language.md",
        "docs/security.md",
        "docs/packages.md",
        "docs/roadmap.md",
        "docs/api-reference.md",
        "include/apex3/apex3.h",
        "examples/control-flow.apex3",
    }
    for rel in sorted(advertised - set(assets)):
        fail(f"advertised asset is not embedded: {rel}")


def check_links() -> None:
    markdown = [ROOT / "README.md", *sorted((ROOT / "docs").rglob("*.md"))]
    heading_cache: dict[Path, set[str]] = {}

    for source in markdown:
        text = source.read_text(encoding="utf-8", errors="replace")
        for link in re.findall(r"\[[^\]]*\]\(([^)]+)\)", text):
            target = unquote(link.split()[0].strip("<>"))
            if not target or target.startswith(("http://", "https://", "mailto:", "#")):
                continue
            file_part, sep, anchor = target.partition("#")
            if not file_part:
                continue
            destination = (ROOT / file_part) if file_part.startswith("/") else (source.parent / file_part)
            destination = destination.resolve()
            if not destination.is_file():
                fail(f"{source.relative_to(ROOT)}: broken link '{link}'")
                continue
            if not sep or not anchor:
                continue
            if destination not in heading_cache:
                heading_cache[destination] = headings(destination)
            if slugify(anchor) not in heading_cache[destination]:
                fail(f"{source.relative_to(ROOT)}: broken anchor '{link}'")


def main() -> int:
    check_assets()
    check_links()
    if errors:
        for message in errors:
            print(f"check_docs: {message}", file=sys.stderr)
        print(f"check_docs: {len(errors)} problem(s)", file=sys.stderr)
        return 1
    print("check_docs: docs and embedded assets consistent")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
