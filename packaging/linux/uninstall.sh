#!/bin/sh
# Uninstalls MoH Demo Replay for the current user (keeps your saved settings).
set -eu

DATA_HOME=${XDG_DATA_HOME:-"$HOME/.local/share"}
INSTALL_DIR="$DATA_HOME/mohdemo-replay"
BIN_LINK="$HOME/.local/bin/mohdemo-replay"
DESKTOP_FILE="$DATA_HOME/applications/mohdemo-replay.desktop"
ICON_FILE="$DATA_HOME/icons/hicolor/128x128/apps/mohdemo-replay.png"

rm -f "$BIN_LINK" "$DESKTOP_FILE" "$ICON_FILE"
rm -rf "$INSTALL_DIR"

if command -v update-desktop-database >/dev/null 2>&1; then
    update-desktop-database "$DATA_HOME/applications" >/dev/null 2>&1 || true
fi

echo "MoH Demo Replay has been removed."
echo "Your settings in ${XDG_CONFIG_HOME:-$HOME/.config}/mohreplay were kept (delete that folder to reset them)."
