#!/bin/sh
# Installs MoH Demo Replay for the current user (no sudo required).
set -eu

SRC=$(cd "$(dirname "$0")" && pwd)
DATA_HOME=${XDG_DATA_HOME:-"$HOME/.local/share"}
INSTALL_DIR="$DATA_HOME/mohdemo-replay"
BIN_DIR="$HOME/.local/bin"
APPS_DIR="$DATA_HOME/applications"
ICON_DIR="$DATA_HOME/icons/hicolor/128x128/apps"

if [ ! -x "$SRC/MoH-Demo-Replay" ]; then
    echo "Error: run install.sh from the extracted MoH-Demo-Replay folder." >&2
    exit 1
fi

echo "Installing MoH Demo Replay to $INSTALL_DIR ..."
mkdir -p "$DATA_HOME" "$BIN_DIR" "$APPS_DIR" "$ICON_DIR"

if [ "$SRC" != "$INSTALL_DIR" ]; then
    rm -rf "$INSTALL_DIR"
    cp -a "$SRC" "$INSTALL_DIR"
fi

if [ -f "$INSTALL_DIR/mohdemo-replay.png" ]; then
    cp -f "$INSTALL_DIR/mohdemo-replay.png" "$ICON_DIR/mohdemo-replay.png"
fi

ln -sfn "$INSTALL_DIR/MoH-Demo-Replay" "$BIN_DIR/mohdemo-replay"

cat > "$APPS_DIR/mohdemo-replay.desktop" <<EOF
[Desktop Entry]
Type=Application
Name=MoH Demo Replay
Comment=Browse Allied Assault demos and record frag videos
Exec="$INSTALL_DIR/MoH-Demo-Replay" %f
Icon=mohdemo-replay
Terminal=false
Categories=Game;AudioVideo;Video;
StartupWMClass=mohreplay
EOF

if command -v update-desktop-database >/dev/null 2>&1; then
    update-desktop-database "$APPS_DIR" >/dev/null 2>&1 || true
fi
if command -v gtk-update-icon-cache >/dev/null 2>&1; then
    gtk-update-icon-cache -f -t "$DATA_HOME/icons/hicolor" >/dev/null 2>&1 || true
fi

echo ""
echo "Done! You can now open 'MoH Demo Replay' from your applications menu,"
echo "or run: $BIN_DIR/mohdemo-replay"
echo "To uninstall later, run: $INSTALL_DIR/uninstall.sh"
