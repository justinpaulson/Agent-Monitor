#!/bin/sh
# Agent Monitor one-step installer.
#
# Downloads the software into ~/.agent-monitor/app and sets it up. The USB
# drive the display shows on first plug-in runs this; you can also run:
#
#   curl -fsSL https://raw.githubusercontent.com/justinpaulson/Agent-Monitor/main/install.sh | sh
#
# Running it again updates to the latest version.
set -e

ARCHIVE="https://github.com/justinpaulson/Agent-Monitor/archive/refs/heads/main.tar.gz"
HOME_DIR="$HOME/.agent-monitor"
APP="$HOME_DIR/app"

if [ "$(uname)" != "Darwin" ]; then
  echo "Agent Monitor needs a Mac." >&2
  exit 1
fi
if ! command -v node >/dev/null 2>&1; then
  echo "Agent Monitor needs Node.js, which was not found." >&2
  echo "Install it from https://nodejs.org and run this installer again." >&2
  exit 1
fi

echo "Downloading Agent Monitor..."
mkdir -p "$HOME_DIR"
rm -rf "$APP.new"
mkdir "$APP.new"
curl -fsSL "$ARCHIVE" | tar -xz -C "$APP.new" --strip-components 1
rm -rf "$APP"
mv "$APP.new" "$APP"

node "$APP/bin/install.mjs"

# Claude's usage bars need a one-time sign-in. Ask only when someone is there to answer.
if [ -r /dev/tty ] && command -v claude >/dev/null 2>&1; then
  printf "\nShow your Claude plan usage on the display? This opens a Claude sign-in. [y/N] "
  read -r answer </dev/tty || answer=""
  case "$answer" in
    y|Y|yes|YES) node "$APP/bin/claude-login.mjs" </dev/tty ;;
    *) echo "Skipped. Run this later to turn it on: node $APP/bin/claude-login.mjs" ;;
  esac
fi

echo
echo "Agent Monitor is set up. Leave the display plugged in for a few seconds so it pairs with this Mac."
