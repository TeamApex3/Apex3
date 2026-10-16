#!/bin/sh
# Apex3 Linux/POSIX paketi uretir (Faz 18).
#
#   installer/build-linux.sh [-BuildDir buildmsys] [-Arch linux-x64]
#
# Cikti:
#   dist/apex3-<surum>-linux-x64.tar.gz
#
# Windows karsiligi `build-installer.ps1`'dir; orada oldugu gibi paket once
# klasore yayilir, sonra tar.gz olarak sikistirilir ve BIR KERE de olsa
# asilim + `apex3 version` ile dogrulanir.
set -e

BUILD_DIR="buildmsys"
ARCH="linux-x64"

while [ $# -gt 0 ]; do
    case "$1" in
        -BuildDir) [ $# -gt 1 ] || { echo "build-linux: -BuildDir bir yol ister" >&2; exit 1; }; BUILD_DIR="$2"; shift 2 ;;
        -Arch)     [ $# -gt 1 ] || { echo "build-linux: -Arch bir ad ister" >&2; exit 1; }; ARCH="$2"; shift 2 ;;
        -h|--help)
            echo "kullanim: installer/build-linux.sh [-BuildDir buildmsys] [-Arch linux-x64]"
            exit 0 ;;
        *) echo "build-linux: bilinmeyen secenek '$1'" >&2; exit 1 ;;
    esac
done

ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
BIN="$ROOT/$BUILD_DIR/bin/apex3"

if [ ! -x "$BIN" ] && [ ! -f "$BIN" ]; then
    echo "build-linux: $BIN yok once derleyin: cmake -S . -B $BUILD_DIR && cmake --build $BUILD_DIR" >&2
    exit 1
fi

VERSION_LINE=$("$BIN" version 2>&1) || {
    echo "build-linux: ikili calismadi: $BIN" >&2
    exit 1
}
VERSION=$(printf '%s\n' "$VERSION_LINE" | sed -n 's/^Apex3[[:space:]]*\([^[:space:]]*\).*/\1/p')
[ -n "$VERSION" ] || VERSION="0.1.0"

NAME="apex3-$VERSION-$ARCH"
DIST="$ROOT/dist"
STAGE="$DIST/$NAME"

echo "Apex3 $VERSION ($ARCH) paketleniyor..."
rm -rf "$STAGE"
mkdir -p "$STAGE/bin"

cp -f "$BIN" "$STAGE/bin/apex3"
chmod 0755 "$STAGE/bin/apex3"

for item in docs examples include; do
    if [ -d "$ROOT/$item" ]; then
        cp -R "$ROOT/$item" "$STAGE/$item"
    fi
done
cp -f "$ROOT/README.md" "$STAGE/README.md"
cp -f "$ROOT/installer/install.sh" "$STAGE/install.sh"
cp -f "$ROOT/installer/uninstall.sh" "$STAGE/uninstall.sh"
chmod 0755 "$STAGE/install.sh" "$STAGE/uninstall.sh"

printf '%s\n' "$VERSION" > "$STAGE/VERSION"
printf '%s\n' "$ARCH" > "$STAGE/ARCH"

# Paket kabuk tarafindan calistirilacagi icin `.sh` dosyalari LF ZORUNLUDUR
# (CRLF'de `sh` "command not found" gibi aciklamasiz hatalar verir); diger
# metin dosyalari da gomme kuraliyla ayni LF standardina getirilir (Faz 18).
CR=$(printf '\r')
find "$STAGE" -type f \( -name '*.sh' -o -name '*.md' -o -name '*.apex3' \
    -o -name '*.apx3' -o -name '*.h' -o -name 'VERSION' -o -name 'ARCH' \) \
    | while IFS= read -r f; do
        if grep -q "$CR" "$f" 2>/dev/null; then
            echo "build-linux: CRLF iceren dosya LF yapiliyor: ${f#"$STAGE"/}"
            sed -i 's/\r$//' "$f"
        fi
    done

VERIFY=$("$STAGE/bin/apex3" version 2>&1) || {
    echo "build-linux: yerlesik ikili calismadi" >&2
    exit 1
}
echo "Yerlesik ikili dogrulandi: $VERIFY"

TARBALL="$DIST/$NAME.tar.gz"
rm -f "$TARBALL"
tar -czf "$TARBALL" -C "$DIST" "$NAME"

# --- dogrulama: arsiv asilinir ve gerekli girdiler + ikili kontrol edilir ---
CHECK_DIR=$(mktemp -d "${TMPDIR:-/tmp}/apex3-pkgcheck.XXXXXX")
trap 'rm -rf "$CHECK_DIR"' EXIT
tar -xzf "$TARBALL" -C "$CHECK_DIR"

for required in "bin/apex3" "install.sh" "uninstall.sh" "README.md" "VERSION" \
                "ARCH" "docs/language.md" "examples/hello.apex3" \
                "include/apex3/apex3.h"; do
    if [ ! -e "$CHECK_DIR/$NAME/$required" ]; then
        echo "build-linux: arsivde eksik girdi '$required'" >&2
        exit 1
    fi
done

PROBE=$("$CHECK_DIR/$NAME/bin/apex3" version 2>&1) || {
    echo "build-linux: arsivdeki ikili calismadi" >&2
    exit 1
}
case "$PROBE" in
    Apex3*) ;;
    *) echo "build-linux: arsivdeki ikili beklenmedik cikti verdi: $PROBE" >&2; exit 1 ;;
esac

rm -rf "$STAGE"
SIZE=$(wc -c < "$TARBALL" | tr -d ' ')
echo "Paket: $TARBALL ($SIZE bayt)"
echo "Kurulum: tar -xzf $(basename "$TARBALL") && sh $NAME/install.sh"
exit 0
