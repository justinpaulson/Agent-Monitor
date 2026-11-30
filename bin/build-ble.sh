#!/bin/sh
# Builds the Bluetooth helper app (ble/build/AgentMonitorBLE.app).
# Needs the Swift compiler: install Xcode or run `xcode-select --install`.
set -e
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
APP="$ROOT/ble/build/AgentMonitorBLE.app"

if ! command -v swiftc >/dev/null 2>&1; then
  echo "swiftc not found; install the Xcode command line tools to use Bluetooth" >&2
  exit 1
fi

rm -rf "$APP"
mkdir -p "$APP/Contents/MacOS"
cat > "$APP/Contents/Info.plist" <<'PLIST'
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
  <key>CFBundleIdentifier</key><string>com.agent-monitor.ble</string>
  <key>CFBundleName</key><string>Agent Monitor Bluetooth</string>
  <key>CFBundleExecutable</key><string>AgentMonitorBLE</string>
  <key>CFBundlePackageType</key><string>APPL</string>
  <key>CFBundleShortVersionString</key><string>1.0</string>
  <key>LSUIElement</key><true/>
  <key>NSBluetoothAlwaysUsageDescription</key>
  <string>Agent Monitor sends your agent status to your desk display over Bluetooth.</string>
</dict>
</plist>
PLIST
swiftc -O "$ROOT/ble/AgentMonitorBLE.swift" -o "$APP/Contents/MacOS/AgentMonitorBLE"
# Ad-hoc signature so macOS can remember the Bluetooth permission for this app.
codesign --force --sign - "$APP" >/dev/null 2>&1
echo "$APP"
