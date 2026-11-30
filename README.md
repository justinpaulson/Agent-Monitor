# Agent Monitor

A pocket-sized desk display that shows your running Claude Code and Codex
sessions and how much of your plan allowance is left, and glows amber when a
session needs you.

- **Bars at the top:** how much of the week's allowance and the 5-hour
  session allowance is left. Both start full and drain. The 5-hour bar only
  shows on plans that have one.
- **Middle:** the most urgent session state and how many sessions are in it.
  Blue = working, amber with a slow glow = needs you, green = done.
- **Button B (side):** switch between Claude and Codex. The display jumps to
  an agent by itself when it starts waiting on you.
- **Button A (front):** step through that agent's sessions one at a time. Each
  shows time spent working, tokens used (not counting cache reads), files
  changed and tool calls.

With no Mac sending it data for 15 seconds, the display plays a short demo
(marked "DEMO") so it looks alive straight out of the box.

## Hardware

One [M5StickS3](https://shop.m5stack.com/products/m5sticks3-esp32s3-mini-iot-dev-kit)
and a USB-C data cable. It comes in its own case with the screen (135×240),
two buttons and a battery built in, so there is nothing to solder, wire or
print.

## How it works

```
Claude Code / Codex hooks ──► hooks/notify.sh ─────┐
Claude status line ────────► hooks/statusline.sh ──┼─► daemon (localhost:47800) ──► USB serial ──► display
Codex session files (~/.codex/sessions) ───────────┘
```

- `hooks/notify.sh` forwards each hook's JSON payload to the daemon.
- `daemon/` tracks session state and writes one JSON line to the device on
  every change and every 2 seconds, e.g.
  `{"s":[["c","d","my-repo",340,48200,5,23]],"u":{"c":[3,5],"x":[9,-1]}}`.
- Claude's usage percentages only exist in the status line payload, so
  `hooks/statusline.sh` wraps your status line command: it forwards the
  payload, then runs your original command unchanged. They appear for
  Pro/Max subscribers after the first reply in a session.
- Codex's usage percentages are read from its session files once a minute.
- `firmware/` draws it. With no line for 10 seconds it shows "lost connection".

## Setup

Flash the device (once, with it plugged in). If the upload cannot connect,
hold the power button until the green LED blinks, release it, and try again:

```bash
cd firmware && pio run -t upload
```

Install the hooks and start the daemon at login:

```bash
node bin/install.mjs
```

Preview the changes first with `--dry-run`; undo with `--uninstall`.

Give the monitor its own Claude login so the usage rings work even when you
only use the Claude desktop app (the status line only reports usage in
terminal sessions):

```bash
node bin/claude-login.mjs
```

It runs `claude setup-token`, then asks you to paste the token into the macOS
Keychain. Remove it again with `--remove`.

Open http://127.0.0.1:47800 for a simulator of the display, with buttons to
fake sessions. It works without the hardware.

## Giving one away

Flash the device, then print [docs/setup-card.html](docs/setup-card.html): a
two-sided 6 × 4 inch card with setup steps, a guide to the screen and a QR
code to this repo.

## Settings

| Variable | Default | Purpose |
|---|---|---|
| `AGENT_MONITOR_HTTP_PORT` | `47800` | Port the daemon listens on |
| `AGENT_MONITOR_DEVICE` | first `/dev/cu.usbmodem*` | Serial device path |

Daemon log: `~/Library/Logs/agent-monitor.log`.
