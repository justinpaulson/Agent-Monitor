# Agent Monitor

A pocket-sized desk display that shows your running Claude Code and Codex
sessions and how much of your plan allowance is left, and glows amber when a
session needs you.

- **Bars at the top:** how much of the week's allowance and the 5-hour
  session allowance is left. Both start full and drain. The 5-hour bar only
  shows on plans that have one.
- **Middle:** the most urgent session state and how many sessions are in it.
  Blue = working, amber with a slow glow = needs you, green = done.
- **Overview (first page):** for Claude and for Codex, how many sessions are
  working, waiting on you and done, with both usage bars.
- **Button B (side):** step through the overview, the Claude page, the Codex
  page and a status page. From an agent's page, the display jumps to another
  agent by itself when it starts waiting
  on you.
- **Status page:** battery level, voltage and power, whether the Mac is sending data and by
  which route (USB or Bluetooth), the pairing code, whether each agent's hooks
  and usage are arriving, and the firmware version.
- **Button A (front):** step through that agent's sessions one at a time. Each
  shows time spent working, tokens used (not counting cache reads), files
  changed and tool calls.

Until it has been set up, the display plays a short demo (marked "DEMO"),
opening with how to set it up, so it looks alive straight out of the box. Once
paired, it plays the demo after 15 seconds with no Mac.

## Battery

The battery is small (250 mAh), so the device looks after it:

- On battery the screen dims after a minute with no change and sleeps after
  five. A session changing state, a button press or moving the device wakes
  it; a session that needs you keeps it awake.
- Once set up, it stays on with the screen asleep, listening for its Mac, and
  only switches itself off when the battery is nearly empty.
- Before it has been set up, it switches itself off after five minutes on
  battery, so it does not run flat in its box. The power button on the side
  turns it back on.
- Plugged in, it stays on.

## Turning it

A motion sensor tells the device which way up it is. On its side it switches
to a wide layout (the overview shows Claude and Codex side by side), and
upside down it flips the right way up. Lying flat, it keeps its last layout.

## Hardware

One [M5StickS3](https://shop.m5stack.com/products/m5sticks3-esp32s3-mini-iot-dev-kit)
and a USB-C data cable. It comes in its own case with the screen (135×240),
two buttons and a battery built in, so there is nothing to solder, wire or
print.

## How it works

```
Claude Code / Codex hooks ──► hooks/notify.sh ─────┐                              ┌─► USB serial ───────────────┐
Claude status line ────────► hooks/statusline.sh ──┼─► daemon (localhost:47800) ──┤                             ├─► display
Codex session files (~/.codex/sessions) ───────────┘                              └─► Bluetooth helper (ble/) ──┘
```

- `hooks/notify.sh` forwards each hook's JSON payload to the daemon.
- `daemon/` tracks session state and writes one JSON line to the device on
  every change and every 2 seconds, e.g.
  `{"s":[["c","d","my-repo",340,48200,5,23]],"u":{"c":[3,5],"x":[9,-1]}}`.
- Claude's usage percentages come from two places. The daemon asks Anthropic
  using the login Claude Code keeps in the Keychain, at most every few
  minutes. And `hooks/statusline.sh` wraps your status line command, since
  terminal sessions report usage there: it forwards the payload, then runs
  your original command unchanged. If Claude Code has not run for a while its
  login expires and the bars show the last reading until it runs again.
- Codex's usage percentages are read from its session files once a minute.
- `firmware/` draws it. With no line for 10 seconds it shows "lost connection".

## Setup

### On a display that is already flashed

1. Plug it into your Mac. A drive called **AGENTMON** appears.
2. Open it and double-click **Install Agent Monitor**. It downloads this
   repo into `~/.agent-monitor/app`, adds the hooks, starts the daemon and
   builds the Bluetooth helper.
3. Allow Bluetooth when macOS asks.
4. If you use Codex, run `/hooks` in it once and approve the Agent Monitor
   entries. Codex does not run new hooks until you do.

The same installer can be run directly:

```bash
curl -fsSL https://raw.githubusercontent.com/justinpaulson/Agent-Monitor/main/install.sh | sh
```

It needs Node.js, and Apple's command line tools (`xcode-select --install`)
for Bluetooth. Without those tools the display still works over USB.

### From a checkout

Flash the device (once, with it plugged in). On a factory-fresh stick, first
hold the power button until the green LED blinks:

```bash
cd firmware && pio run -t upload
```

Install the hooks, daemon and Bluetooth helper:

```bash
node bin/install.mjs
```

Preview the changes first with `--dry-run`; undo with `--uninstall`.

A simulator of the display, with buttons to fake sessions, is at
http://127.0.0.1:47800. It works without the hardware.

## Pairing and Bluetooth

Plugging a display into a Mac running the daemon pairs them: the daemon sends
a pairing code over USB, and the display then advertises over Bluetooth under
a name carrying that code. The Bluetooth helper only connects to that name, so
a display never shows someone else's sessions. After pairing it works with or
without the cable; a blue dot beside the battery icon means Bluetooth is
connected.

Once paired, the AGENTMON drive stops appearing. To forget the pairing and
bring the drive back, hold the front button while plugging in, or run
`node bin/unpair.mjs` with the display plugged in.

## Giving one away

Flash the device, run `node bin/unpair.mjs` so it forgets your Mac, then print
[docs/setup-card.html](docs/setup-card.html): a
two-sided 6 × 4 inch card with setup steps, a guide to the screen and a QR
code to the guide at https://agentmon.justinpaulson.com (built from
[docs/index.html](docs/index.html)). Print-ready files are in
[docs/print](docs/print).

## Settings

| Variable | Default | Purpose |
|---|---|---|
| `AGENT_MONITOR_HTTP_PORT` | `47800` | Port the daemon listens on |
| `AGENT_MONITOR_DEVICE` | first `/dev/cu.usbmodem*` | Serial device path |

Daemon log: `~/Library/Logs/agent-monitor.log`.
