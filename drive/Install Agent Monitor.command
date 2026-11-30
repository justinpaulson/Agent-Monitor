#!/bin/sh
# Agent Monitor installer. Double-click to run.
# Downloads the Agent Monitor software from GitHub and sets it up on this Mac.
clear
echo "Installing Agent Monitor..."
echo
SCRIPT="$(mktemp -t agent-monitor-install)" || exit 1
if curl -fsSL "https://raw.githubusercontent.com/justinpaulson/Agent-Monitor/main/install.sh" -o "$SCRIPT"; then
  sh "$SCRIPT"
else
  echo "Could not download the installer. Check your internet connection and try again."
fi
rm -f "$SCRIPT"
echo
echo "You can close this window."
