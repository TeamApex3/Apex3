#!/bin/sh
# Apex3 POSIX kurulum betigi (Faz 18).
#
#   sh install.sh [-InstallDir yol] [-Scope user|machine] [-NoPath] [-Quiet]
#
# Bu betik paketle `apex3 selfinstall` tarafindan da cagirilir; oradan gelen
# secenek adlariyla birebir aynidir. Windows karsiligi `install.ps1`'dir.
set -e

INSTALL_DIR=""
SCOPE="user"
NO_PATH=0
QUIET=0

say() {
    if [ "$QUIET" -eq 0 ]; then
        echo "apex3-setup: $*"
    fi
}

fail() {
    echo "apex3-setup: $*" >&2
    exit 1
}

while [ $# -gt 0 ]; do
    case "$1" in
        -InstallDir|--install-dir)
            [ $# -gt 1 ] || fail "-InstallDir bir yol ister"; INSTALL_DIR="$2"; shift 2 ;;
        -Scope|--scope)
            [ $# -gt 1 ] || fail "-Scope 'user' veya 'machine' olmali"; SCOPE="$2"; shift 2 ;;
        -NoPath|--no-path) NO_PATH=1; shift ;;
        -Quiet|--quiet)    QUIET=1; shift ;;
        -h|--help)
            echo "kullanim: sh install.sh [-InstallDir|--install-dir yol]"
            echo "          [-Scope|--scope user|machine] [-NoPath] [-Quiet]"
            exit 0 ;;
        *) fail "bilinmeyen secenek '$1'" ;;
    esac
done

if [ "$SCOPE" != "user" ] && [ "$SCOPE" != "machine" ]; then
    fail "--scope 'user' veya 'machine' olmali"
fi

SELF_DIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
SOURCE="$SELF_DIR/bin/apex3"
[ -x "$SOURCE" ] || [ -f "$SOURCE" ] || fail "paket 'bin/apex3' icermiyor: $SELF_DIR"

if [ -z "$INSTALL_DIR" ]; then
    if [ "$SCOPE" = "machine" ]; then
        INSTALL_DIR="/opt/apex3"
    else
        INSTALL_DIR="$HOME/.local/opt/apex3"
    fi
fi

if [ "$SCOPE" = "machine" ] && [ "$(id -u)" -ne 0 ]; then
    fail "machine kapsami root ister; 'sudo' ile deneyin veya -Scope user kullanin"
fi

say "Kurulum basliyor"
say "  Hedef : $INSTALL_DIR"
say "  Kapsam: $SCOPE"

mkdir -p "$INSTALL_DIR/bin"

# Once calisir ikili kopyalanir; diger dosyalar kurulum sonunda yazilir ki,
# yarim kalirsa bile komut satindan calisilabilir kalsin.
cp -f "$SOURCE" "$INSTALL_DIR/bin/apex3"
chmod 0755 "$INSTALL_DIR/bin/apex3"

for item in docs examples include README.md VERSION ARCH; do
    if [ -e "$SELF_DIR/$item" ]; then
        rm -rf "$INSTALL_DIR/$item"
        cp -R "$SELF_DIR/$item" "$INSTALL_DIR/$item"
    fi
done
for script in install.sh uninstall.sh; do
    if [ -f "$SELF_DIR/$script" ]; then
        cp -f "$SELF_DIR/$script" "$INSTALL_DIR/$script"
    fi
done

if [ "$NO_PATH" -eq 0 ]; then
    if [ "$SCOPE" = "machine" ]; then
        PROFILE_D="/etc/profile.d/apex3.sh"
        if [ -d /etc/profile.d ]; then
            printf '%s\n' "case \":\$PATH:\" in *\":$INSTALL_DIR/bin:\"*) ;; *) PATH=\"\$PATH:$INSTALL_DIR/bin\";; esac" \
                > "$PROFILE_D"
            chmod 0644 "$PROFILE_D"
            say "PATH tanimi yazildi: $PROFILE_D"
        else
            say "UYARI: /etc/profile.d yok; PATH'i elle ekleyin: $INSTALL_DIR/bin"
        fi
    else
        PROFILE="$HOME/.profile"
        MARK="# apex3 PATH (added by install.sh)"
        LINE="$MARK
case \":\$PATH:\" in *\":$INSTALL_DIR/bin:\"*) ;; *) PATH=\"\$PATH:$INSTALL_DIR/bin\";; esac
export PATH"
        touch "$PROFILE" 2>/dev/null || true
        if [ -f "$PROFILE" ] && grep -q "$MARK" "$PROFILE" 2>/dev/null; then
            say ".profile zaten PATH tanimiyor iceriyor"
        else
            printf '\n%s\n' "$LINE" >> "$PROFILE"
            say "PATH tanimi eklendi: $PROFILE"
        fi
    fi
fi

VERIFY=$("$INSTALL_DIR/bin/apex3" version 2>&1) || fail "kurulan ikili calismadi: $INSTALL_DIR/bin/apex3"
say "Dogrulandi: $VERIFY"
say "Kurulum tamam. Yeni oturumda 'apex3 help' yazarak baslayabilirsiniz."
exit 0
