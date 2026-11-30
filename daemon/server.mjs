#!/usr/bin/env node
// Agent Monitor daemon.
//
// Agent hooks POST their JSON payload to /event?agent=claude|codex, and the
// Claude status line wrapper POSTs its payload to /usage. The daemon keeps a
// list of sessions plus plan usage and pushes both to the device over USB
// serial as one JSON line:
//
//   {"s":[["c","d","my-repo",340,48200,5,23]],"u":{"c":[3,5],"x":[9,-1]}}
//
//   s: sessions, each [agent, state, name, workSeconds, tokens, filesChanged, toolCalls]
//   u: usage percent per agent as [week, 5-hour session]; -1 = not available
//   h: whether each agent's hooks have reported in recently, as [claude, codex]
//
//   GET  /        on-screen simulator of the device
//   GET  /state   current state as JSON
//   GET  /stream  the same lines the device gets, live (used by the Bluetooth helper)
//   POST /event   hook payload (see hooks/notify.sh)
//   POST /usage   status line payload (see hooks/statusline.sh)

import http from 'node:http';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
import { SessionStore } from './state.mjs';
import { UsageStore, fromClaudeStatusline, readCodexUsage } from './usage.mjs';
import { fetchClaudeUsage } from './claude-usage.mjs';
import { readTokens } from './tokens.mjs';
import { SerialLink } from './serial.mjs';
import { pairCode, BLE_NAME_PREFIX } from './pairing.mjs';

const PORT = Number(process.env.AGENT_MONITOR_HTTP_PORT || 47800);
const HEARTBEAT_MS = 2000;
const CODEX_USAGE_POLL_MS = 60 * 1000;
// Anthropic's usage service refuses callers that ask often. Its limit is not
// published; from our own logs it allowed roughly 20 requests and then refused
// everything for about 40 minutes, and asking during a refusal seemed to
// extend it. So ask at most 6 times an hour, and after a refusal wait 30
// minutes, doubling up to 2 hours if it is refused again.
const CLAUDE_USAGE_POLL_MS = 10 * 60 * 1000;
const CLAUDE_USAGE_MIN_GAP_MS = 9 * 60 * 1000;
const CLAUDE_USAGE_BACKOFF_MS = 30 * 60 * 1000;
const CLAUDE_USAGE_MAX_BACKOFF_MS = 2 * 60 * 60 * 1000;
const MAX_BODY_BYTES = 1024 * 1024;
const SIM_PAGE = fileURLToPath(new URL('./sim.html', import.meta.url));

const log = (msg) => console.log(`${new Date().toISOString()} ${msg}`);
const sessions = new SessionStore();
const usage = new UsageStore();

// The last Claude usage reading is kept on disk, so a restart shows it straight
// away without asking Anthropic again.
const USAGE_CACHE = path.join(os.homedir(), '.agent-monitor', 'claude-usage.json');
// "retryAt" is when Anthropic may next be asked after it refused a request. It
// is saved too, so that restarting or reinstalling during a wait does not ask
// again and restart the clock.
let claudeUsageSaved = { fetchedAt: 0, retryAt: 0, windows: null };
try {
  claudeUsageSaved = { ...claudeUsageSaved, ...JSON.parse(fs.readFileSync(USAGE_CACHE, 'utf8')) };
  usage.set('claude', claudeUsageSaved.windows);
} catch {
  // No saved reading yet.
}
function saveClaudeUsage(changes) {
  claudeUsageSaved = { ...claudeUsageSaved, ...changes };
  try {
    fs.mkdirSync(path.dirname(USAGE_CACHE), { recursive: true });
    fs.writeFileSync(USAGE_CACHE, JSON.stringify(claudeUsageSaved));
  } catch {
    // Not being able to save only costs one extra request after a restart.
  }
}
const serial = new SerialLink({ log });

const PAIR_CODE = pairCode();
const streams = new Set(); // open GET /stream responses (the Bluetooth helper)

// When each agent's hooks last reported in, kept on disk so a restart does not
// make the display's status page claim the hooks are missing.
const HOOKS_SEEN_FILE = path.join(os.homedir(), '.agent-monitor', 'hooks-seen.json');
const HOOKS_RECENT_MS = 7 * 24 * 60 * 60 * 1000;
let hooksSeen = { claude: 0, codex: 0 };
let hooksSeenSavedAt = 0;
try {
  hooksSeen = { ...hooksSeen, ...JSON.parse(fs.readFileSync(HOOKS_SEEN_FILE, 'utf8')) };
} catch {
  // Nothing recorded yet.
}
function noteHookEvent(agent) {
  hooksSeen[agent] = Date.now();
  if (Date.now() - hooksSeenSavedAt < 60 * 1000) return;
  hooksSeenSavedAt = Date.now();
  try {
    fs.mkdirSync(path.dirname(HOOKS_SEEN_FILE), { recursive: true });
    fs.writeFileSync(HOOKS_SEEN_FILE, JSON.stringify(hooksSeen));
  } catch {
    // Only affects what the status page says after a restart.
  }
}
const hooksRecent = (agent) => (Date.now() - hooksSeen[agent] < HOOKS_RECENT_MS ? 1 : 0);

// h: whether each agent's hooks have reported in recently, as [claude, codex].
const wire = () => ({ s: sessions.wire(), u: usage.wire(), h: [hooksRecent('claude'), hooksRecent('codex')] });
// "k" is the Bluetooth pairing code; the device only accepts it over USB.
const wireLine = () => JSON.stringify({ ...wire(), k: PAIR_CODE }) + '\n';
const push = () => {
  const line = wireLine();
  serial.write(line);
  for (const res of streams) res.write(line);
};

let codexUsagePinned = false;
function refreshCodexUsage() {
  if (codexUsagePinned) return;
  if (usage.set('codex', readCodexUsage())) {
    log(`codex usage -> ${JSON.stringify(usage.wire().x)}`);
    push();
  }
}

// Token totals come from the agent's transcript, which is only settled once a
// turn ends, so they are refreshed then (and once when a session first appears).
const TOKEN_EVENTS = new Set(['Stop', 'Interrupt', 'agent-turn-complete']);
async function refreshTokens(key) {
  const session = sessions.get(key);
  if (!session) return;
  const tokens = await readTokens(session);
  if (tokens !== null && sessions.setTokens(key, tokens)) push();
}

// Claude usage is asked from Anthropic on a timer only. Terminal sessions also
// report it through the status line, which costs nothing and is up to date.
// AGENT_MONITOR_CLAUDE_USAGE=off disables it (the status line still works).
const claudeUsageEnabled = process.env.AGENT_MONITOR_CLAUDE_USAGE !== 'off';
let claudeUsagePinned = false;
// A reading saved recently enough counts, so restarts do not each cost a request.
let claudeUsageNextAt = Math.max(claudeUsageSaved.fetchedAt + CLAUDE_USAGE_MIN_GAP_MS, claudeUsageSaved.retryAt);
let claudeUsageLastError = null;
let claudeUsageRefusals = 0; // refusals in a row, for the doubling wait
async function refreshClaudeUsage() {
  if (!claudeUsageEnabled || claudeUsagePinned || Date.now() < claudeUsageNextAt) return;
  claudeUsageNextAt = Date.now() + CLAUDE_USAGE_MIN_GAP_MS;
  try {
    const windows = await fetchClaudeUsage();
    if (claudeUsageLastError) log('claude usage: working again');
    claudeUsageLastError = null;
    claudeUsageRefusals = 0;
    saveClaudeUsage({ fetchedAt: Date.now(), retryAt: 0, windows });
    if (usage.set('claude', windows)) {
      log(`claude usage -> ${JSON.stringify(usage.wire().c)}`);
      push();
    }
  } catch (err) {
    // Log each distinct problem once, and ease off when Anthropic says no. The
    // last reading stays on the display in the meantime.
    if (err.message !== claudeUsageLastError) log(`claude usage unavailable: ${err.message}`);
    claudeUsageLastError = err.message;
    if (err.status === 401 || err.status === 403 || err.status === 429) {
      const wait = Math.min(CLAUDE_USAGE_BACKOFF_MS * 2 ** claudeUsageRefusals++, CLAUDE_USAGE_MAX_BACKOFF_MS);
      claudeUsageNextAt = Date.now() + Math.max(err.retryAfterMs || 0, wait);
      saveClaudeUsage({ retryAt: claudeUsageNextAt });
    }
  }
}

serial.onConnect = push;
setInterval(() => {
  sessions.sweep();
  push();
}, HEARTBEAT_MS);
setInterval(refreshCodexUsage, CODEX_USAGE_POLL_MS);
refreshCodexUsage();
setInterval(refreshClaudeUsage, CLAUDE_USAGE_POLL_MS);
refreshClaudeUsage();

function readJson(req, res, handle) {
  const chunks = [];
  let size = 0;
  req.on('data', (chunk) => {
    size += chunk.length;
    if (size > MAX_BODY_BYTES) req.destroy();
    else chunks.push(chunk);
  });
  req.on('end', () => {
    let body;
    try {
      body = JSON.parse(Buffer.concat(chunks).toString('utf8'));
    } catch {
      res.writeHead(400).end('invalid JSON\n');
      return;
    }
    handle(body);
    res.writeHead(204).end();
  });
}

const server = http.createServer((req, res) => {
  const url = new URL(req.url, 'http://localhost');
  const agent = url.searchParams.get('agent') === 'codex' ? 'codex' : 'claude';

  if (req.method === 'POST' && url.pathname === '/event') {
    readJson(req, res, (event) => {
      const key = `${agent}:${event.session_id}`;
      const known = Boolean(sessions.get(key));
      const type = event.hook_event_name || event.type;
      noteHookEvent(agent);
      if (sessions.apply(agent, event)) {
        log(`${agent} ${type} -> ${JSON.stringify(sessions.wire())}`);
        push();
      }
      if (TOKEN_EVENTS.has(type) || (!known && sessions.get(key))) refreshTokens(key);
      // Codex writes fresh usage numbers as a turn progresses.
      if (agent === 'codex') refreshCodexUsage();
    });
    return;
  }

  if (req.method === 'POST' && url.pathname === '/usage') {
    readJson(req, res, (payload) => {
      // The simulator's demo button marks its numbers so real ones stop overwriting them.
      if (payload.demo) {
        if (agent === 'codex') codexUsagePinned = true;
        else claudeUsagePinned = true;
      }
      if (usage.set(agent, fromClaudeStatusline(payload))) {
        log(`${agent} usage -> ${JSON.stringify(usage.wire())}`);
        push();
      }
    });
    return;
  }

  // The Bluetooth helper reads its device name here, then follows /stream.
  if (req.method === 'GET' && url.pathname === '/ble-config') {
    res.writeHead(200, { 'Content-Type': 'application/json' });
    res.end(JSON.stringify({ name: BLE_NAME_PREFIX + PAIR_CODE }));
    return;
  }

  // Every line the device should get, as it is produced, until the client hangs up.
  if (req.method === 'GET' && url.pathname === '/stream') {
    res.writeHead(200, { 'Content-Type': 'application/x-ndjson', 'Cache-Control': 'no-store' });
    res.write(wireLine());
    streams.add(res);
    req.on('close', () => streams.delete(res));
    return;
  }

  if (req.method === 'GET' && url.pathname === '/state') {
    res.writeHead(200, { 'Content-Type': 'application/json' });
    res.end(JSON.stringify({ device: serial.path, bluetoothHelper: streams.size > 0, wire: wire(), sessions: sessions.describe(), usage: usage.usage, claudeUsageError: claudeUsageLastError }));
    return;
  }

  if (req.method === 'GET' && url.pathname === '/') {
    res.writeHead(200, { 'Content-Type': 'text/html; charset=utf-8' });
    fs.createReadStream(SIM_PAGE).pipe(res);
    return;
  }

  res.writeHead(404).end('not found\n');
});

server.on('error', (err) => {
  console.error(err.code === 'EADDRINUSE' ? `port ${PORT} is already in use; is the daemon already running?` : err);
  process.exit(1);
});

server.listen(PORT, '127.0.0.1', () => {
  log(`agent-monitor daemon listening on http://127.0.0.1:${PORT}`);
});
