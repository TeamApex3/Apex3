#!/bin/sh
# Apex3 POSIX kaldirma betigi (Faz 18). Windows karsiligi `uninstall.ps1`dir.
#
#   sh uninstall.sh [-InstallDir yol] [-Quiet]
set -e

INSTALL_DIR=""
QUIET=0

say() {
    if [ "$QUIET" -eq 0 ]; then
        echo "apex3-uninstall: $*"
    fi
}

fail() {
    echo "apex3-uninstall: $*" >&2
    exit 1
}

while [ $# -gt 0 ]; do
    case "$1" in
        -InstallDir|--install-dir)
            [ $# -gt 1 ] || fail "-InstallDir bir yol ister"; INSTALL_DIR="$2"; shift 2 ;;
        -Quiet|--quiet) QUIET=1; shift ;;
        -h|--help)
            echo "kullanim: sh uninstall.sh [-InstallDir|--install-dir yol] [-Quiet]"
            exit 0 ;;
        *) fail "bilinmeyen secenek '$1'" ;;
    esac
done

if [ -z "$INSTALL_DIR" ]; then
    SELF_DIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
    INSTALL_DIR="$SELF_DIR"
fi

if [ ! -d "$INSTALL_DIR" ]; then
    fail "kurulum dizini bulunamadi: $INSTALL_DIR"
fi

say "Kaldiriliyor: $INSTALL_DIR"
rm -rf "$INSTALL_DIR"

# PATH tanimlarini temizle; dosya bizim ekledigimiz formattaysa silinir,
# kullanici kendi satirini kendisi yazdiysa dokunulmaz.
PROFILE="$HOME/.profile"
if [ -f "$PROFILE" ] && grep -q "# apex3 PATH (added by install.sh)" "$PROFILE" 2>/dev/null; then
    TMPFILE="$PROFILE.apex3tmp"
    # Mark ve onu izleyen iki satiri siler (install.sh 3 satir yazar).
    awk 'BEGIN{skip=0} /# apex3 PATH \(added by install.sh\)/{skip=3; next} skip>0{skip--; next} {print}' \
        "$PROFILE" > "$TMPFILE" && mv "$TMPFILE" "$PROFILE"
    say "PATH tanimi temizlendi: $PROFILE"
fi
if [ -f "/etc/profile.d/apex3.sh" ]; then
    if [ "$(id -u)" -eq 0 ]; then
        rm -f "/etc/profile.d/apex3.sh"
        say "PATH tanimi silindi: /etc/profile.d/apex3.sh"
    else
        say "UYARI: /etc/profile.d/apex3.sh root yetkisi ister; elle silin"
    fi
fi

say "Kaldirma tamam."
exit 0
