#!/usr/bin/env bash
# Install Not Powerful Translator AppImage or portable tarball for the current Linux user,
# register desktop menu actions, and pre-configure KDE Plasma 6 global shortcuts (Alt+Q / Alt+D).
#
# Usage:
#   ./apps/cpp/packaging/install_linux_desktop.sh /path/to/not-powerful-translator-vX.Y.Z-linux-x86_64.AppImage
#   ./apps/cpp/packaging/install_linux_desktop.sh /path/to/not-powerful-translator-vX.Y.Z-linux-x86_64.tar.gz
set -euo pipefail

if [ "$#" -lt 1 ]; then
    echo "Usage: $0 <AppImage-or-tar.gz>" >&2
    exit 1
fi

SRC_PATH="$(readlink -f "$1")"
if [ ! -f "$SRC_PATH" ]; then
    echo "ERROR: File not found: $1" >&2
    exit 1
fi

APP_DIR="$HOME/.local/share/not-powerful-translator"
ICON_DIR="$HOME/.local/share/icons/hicolor/256x256/apps"
DESKTOP_DIR="$HOME/.local/share/applications"
BIN_DIR="$HOME/.local/bin"
DESKTOP_FILE="$DESKTOP_DIR/not-powerful-translator.desktop"

mkdir -p "$APP_DIR" "$ICON_DIR" "$DESKTOP_DIR" "$BIN_DIR"

TMPDIR="$(mktemp -d)"
trap 'rm -rf "$TMPDIR"' EXIT

EXEC_TARGET=""
ICON_SRC=""

case "$SRC_PATH" in
    *.AppImage)
        EXEC_TARGET="$APP_DIR/not-powerful-translator.AppImage"
        install -m 0755 "$SRC_PATH" "$EXEC_TARGET"
        (cd "$TMPDIR" && "$EXEC_TARGET" --appimage-extract not-powerful-translator.png >/dev/null 2>&1 || true)
        if [ -f "$TMPDIR/squashfs-root/not-powerful-translator.png" ]; then
            ICON_SRC="$TMPDIR/squashfs-root/not-powerful-translator.png"
        fi
        ;;
    *.tar.gz|*.tgz)
        # 先检查归档路径不含绝对路径或 .. 穿越，再解压到临时隔离目录
        while IFS= read -r member; do
            case "$member" in
                /*|..|../*|*/..|*/../*)
                    echo "ERROR: Unsafe path in archive: $member" >&2
                    exit 1
                    ;;
            esac
        done < <(tar -tzf "$SRC_PATH")

        EXTRACT_DIR="$TMPDIR/extract"
        mkdir -p "$EXTRACT_DIR"
        tar -xzf "$SRC_PATH" --no-same-owner --no-same-permissions --strip-components=1 -C "$EXTRACT_DIR"
        if [ ! -f "$EXTRACT_DIR/not-powerful-translator.sh" ] || [ ! -f "$EXTRACT_DIR/usr/bin/not-powerful-translator" ]; then
            echo "ERROR: Invalid portable archive (missing launcher or binary): $SRC_PATH" >&2
            exit 1
        fi
        # 拒绝越出解压根目录的符号链接（含悬空链接），防止目录穿越覆盖用户文件
        REAL_EXTRACT="$(readlink -f "$EXTRACT_DIR")"
        while IFS= read -r -d '' link; do
            link_target="$(readlink -m "$link" 2>/dev/null || true)"
            case "$link_target" in
                "$REAL_EXTRACT"|"$REAL_EXTRACT"/*) ;;
                *)
                    echo "ERROR: Unsafe symlink in archive: $link -> $link_target" >&2
                    exit 1
                    ;;
            esac
        done < <(find "$EXTRACT_DIR" -type l -print0)

        PORTABLE_DIR="$APP_DIR/portable"
        STAGE_NEW="$APP_DIR/portable.new.$$"
        BACKUP_OLD="$APP_DIR/portable.bak.$$"
        rm -rf "$STAGE_NEW" "$BACKUP_OLD"
        cp -a "$EXTRACT_DIR" "$STAGE_NEW"
        chmod 0755 "$STAGE_NEW/not-powerful-translator.sh" "$STAGE_NEW/usr/bin/not-powerful-translator"
        if [ -d "$PORTABLE_DIR" ]; then
            mv "$PORTABLE_DIR" "$BACKUP_OLD"
        fi
        if mv "$STAGE_NEW" "$PORTABLE_DIR"; then
            rm -rf "$BACKUP_OLD"
        else
            [ -d "$BACKUP_OLD" ] && mv "$BACKUP_OLD" "$PORTABLE_DIR"
            echo "ERROR: Failed to activate portable directory" >&2
            exit 1
        fi
        EXEC_TARGET="$PORTABLE_DIR/not-powerful-translator.sh"
        if [ -f "$PORTABLE_DIR/not-powerful-translator.png" ]; then
            ICON_SRC="$PORTABLE_DIR/not-powerful-translator.png"
        fi
        ;;
    *)
        echo "ERROR: Unsupported package format (expected .AppImage or .tar.gz): $SRC_PATH" >&2
        exit 1
        ;;
esac

if [ -n "$ICON_SRC" ] && [ -f "$ICON_SRC" ]; then
    install -m 0644 "$ICON_SRC" "$ICON_DIR/not-powerful-translator.png"
fi

ln -sf "$EXEC_TARGET" "$BIN_DIR/not-powerful-translator"

# 按 freedesktop Desktop Entry 规范转义 Exec 路径中的特殊字符
EXEC_ESCAPED="${EXEC_TARGET//\\/\\\\}"
EXEC_ESCAPED="${EXEC_ESCAPED//\"/\\\"}"
EXEC_ESCAPED="${EXEC_ESCAPED//\$/\\\$}"
EXEC_ESCAPED="${EXEC_ESCAPED//\`/\\\`}"

cat > "$DESKTOP_FILE" <<EOF
[Desktop Entry]
Type=Application
Name=Not Powerful Translator
Name[zh_CN]=Not Powerful Translator
GenericName=Desktop Translator & Dictionary
GenericName[zh_CN]=桌面划词翻译与查词
Comment=Lightweight Desktop Translator & Dictionary
Comment[zh_CN]=轻量桌面划词翻译与查词工具
Exec="$EXEC_ESCAPED"
Icon=not-powerful-translator
StartupWMClass=not-powerful-translator
StartupNotify=false
Categories=Utility;
Keywords=translate;dictionary;翻译;查词;词典;
Terminal=false
Actions=TranslateSelection;DictSelection;

[Desktop Action TranslateSelection]
Name=Translate Selection
Name[zh_CN]=划词翻译
Exec="$EXEC_ESCAPED" --translate-selection
X-KDE-Shortcuts=Alt+Q

[Desktop Action DictSelection]
Name=Dictionary Lookup
Name[zh_CN]=划词查词 / 查词面板
Exec="$EXEC_ESCAPED" --dict-selection
X-KDE-Shortcuts=Alt+D
EOF
chmod 0644 "$DESKTOP_FILE"

command -v update-desktop-database >/dev/null 2>&1 && update-desktop-database "$DESKTOP_DIR" 2>/dev/null || true
command -v gtk-update-icon-cache >/dev/null 2>&1 && gtk-update-icon-cache -f -t "$HOME/.local/share/icons/hicolor" 2>/dev/null || true
command -v kbuildsycoca6 >/dev/null 2>&1 && kbuildsycoca6 --noincremental 2>/dev/null || true

# Pre-register KDE Plasma 6 global shortcuts (Alt+Q / Alt+D) only when unclaimed and not customized
if command -v python3 >/dev/null 2>&1 && command -v kwriteconfig6 >/dev/null 2>&1 && [ -f "$HOME/.config/kglobalshortcutsrc" ]; then
    python3 - "$HOME/.config/kglobalshortcutsrc" <<'PY'
import pathlib, re, shutil, subprocess, sys

rc_path = pathlib.Path(sys.argv[1])
rc = rc_path.read_text(encoding="utf-8", errors="replace")

own_match = re.search(
    r"(?ms)^\[services\]\[not-powerful-translator\.desktop\]\n(.*?)(?=^\[|\Z)",
    rc,
)
own_section = own_match.group(1) if own_match else ""
rc_other = re.sub(
    r"(?ms)^\[services\]\[not-powerful-translator\.desktop\]\n.*?(?=^\[|\Z)",
    "",
    rc,
)

def active_bindings_from_other() -> set[str]:
    claimed: set[str] = set()
    for line in rc_other.splitlines():
        if not line or line.startswith("[") or line.startswith("#") or "=" not in line:
            continue
        _, val = line.split("=", 1)
        # kglobalshortcutsrc 格式：active,default,description（active 内多键用 \t 分隔）
        active_col = val.split(",", 1)[0].strip()
        for token in active_col.split("\t"):
            tok = token.strip()
            if tok and tok.lower() != "none":
                claimed.add(tok)
    return claimed

def own_existing_binding(action: str) -> str:
    for line in own_section.splitlines():
        if line.startswith(action + "="):
            val = line.split("=", 1)[1]
            active = val.split(",", 1)[0].strip()
            return active
    return ""

busctl = shutil.which("busctl")

def dbus_key_available(qt_key: int) -> bool:
    if not busctl:
        return True
    res = subprocess.run(
        [
            busctl, "--user", "call",
            "org.kde.kglobalaccel", "/kglobalaccel", "org.kde.KGlobalAccel",
            "isGlobalShortcutAvailable", "is", str(qt_key), "not-powerful-translator.desktop",
        ],
        capture_output=True,
        text=True,
        check=False,
    )
    if res.returncode != 0:
        return True
    return res.stdout.strip().endswith("true")

QT_ALT = 0x08000000
claimed_other = active_bindings_from_other()
actions = [
    ("TranslateSelection", "Alt+Q", "划词翻译", QT_ALT | ord("Q")),
    ("DictSelection", "Alt+D", "划词查词 / 查词面板", QT_ALT | ord("D")),
]

for action, key, label, qt_key in actions:
    existing = own_existing_binding(action)
    if existing and existing.lower() != "none":
        print(f"Preserved existing KDE shortcut for {label}: {existing}")
        continue
    if key in claimed_other or not dbus_key_available(qt_key):
        print(f"SKIP KDE shortcut {key} ({label}): already bound by another application")
        continue
    subprocess.run(
        [
            "kwriteconfig6",
            "--file", "kglobalshortcutsrc",
            "--group", "services",
            "--group", "not-powerful-translator.desktop",
            "--key", action,
            key,
        ],
        check=True,
    )
    if busctl:
        action_id = ["not-powerful-translator.desktop", action, "Not Powerful Translator", label]
        subprocess.run(
            [
                busctl, "--user", "call",
                "org.kde.kglobalaccel", "/kglobalaccel", "org.kde.KGlobalAccel",
                "doRegister", "as", "4", *action_id,
            ],
            stdout=subprocess.DEVNULL,
            stderr=subprocess.DEVNULL,
            check=False,
        )
        subprocess.run(
            [
                busctl, "--user", "call",
                "org.kde.kglobalaccel", "/kglobalaccel", "org.kde.KGlobalAccel",
                "setForeignShortcut", "asai", "4", *action_id, "1", str(qt_key),
            ],
            stdout=subprocess.DEVNULL,
            stderr=subprocess.DEVNULL,
            check=False,
        )
    print(f"Configured KDE global shortcut: {key} -> {label}")
PY
fi

echo "Installed: $EXEC_TARGET"
echo "Desktop entry: $DESKTOP_FILE"
echo "CLI command: $BIN_DIR/not-powerful-translator"
