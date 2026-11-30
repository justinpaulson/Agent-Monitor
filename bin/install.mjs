#!/usr/bin/env node
// Installs (or removes) the agent-monitor hooks and background daemon.
//
//   node bin/install.mjs              add hooks + start the daemon at login
//   node bin/install.mjs --dry-run    show what would change, write nothing
//   node bin/install.mjs --uninstall  remove hooks + stop the daemon
//
// Existing hooks are left untouched; each config file is backed up before the
// first change (<file>.agent-monitor.bak).

import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import { execFileSync } from 'node:child_process';
import { fileURLToPath } from 'node:url';

const ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..');
const NOTIFY = path.join(ROOT, 'hooks', 'notify.sh');
const STATUSLINE = path.join(ROOT, 'hooks', 'statusline.sh');
const SERVER = path.join(ROOT, 'daemon', 'server.mjs');
const LABEL = 'com.agent-monitor.daemon';
const LAUNCH_AGENTS = path.join(os.homedir(), 'Library', 'LaunchAgents');
const BLE_LABEL = 'com.agent-monitor.ble';
const BLE_BINARY = path.join(ROOT, 'ble', 'build', 'AgentMonitorBLE.app', 'Contents', 'MacOS', 'AgentMonitorBLE');
const BLE_LOG = path.join(os.homedir(), 'Library', 'Logs', 'agent-monitor-ble.log');
const LOG = path.join(os.homedir(), 'Library', 'Logs', 'agent-monitor.log');

const args = new Set(process.argv.slice(2));
const dryRun = args.has('--dry-run');
const uninstall = args.has('--uninstall');

const TARGETS = [
  {
    agent: 'claude',
    file: path.join(os.homedir(), '.claude', 'settings.json'),
    events: ['SessionStart', 'UserPromptSubmit', 'PreToolUse', 'PostToolUse', 'PermissionRequest', 'Notification', 'Stop', 'SessionEnd'],
  },
  {
    agent: 'codex',
    file: path.join(os.homedir(), '.codex', 'hooks.json'),
    events: ['SessionStart', 'UserPromptSubmit', 'PreToolUse', 'PostToolUse', 'PermissionRequest', 'Stop', 'Interrupt', 'SessionEnd'],
  },
];

// Claude's usage percentages only arrive in the status line payload, so the
// status line command is wrapped: ours forwards the payload, then runs the
// original command unchanged.
const shellQuote = (s) => `'${s.replace(/'/g, `'\\''`)}'`;
const shellUnquote = (s) => s.slice(1, -1).replace(/'\\''/g, `'`);

function updateStatusLine(config, touched) {
  const current = config.statusLine?.command;
  const wrapped = typeof current === 'string' && current.startsWith(STATUSLINE);
  if (uninstall) {
    if (!wrapped) return;
    const original = current.slice(STATUSLINE.length).trim();
    if (original) config.statusLine.command = shellUnquote(original);
    else delete config.statusLine;
    touched.push('statusLine');
  } else if (!wrapped) {
    config.statusLine = current
      ? { ...config.statusLine, command: `${STATUSLINE} ${shellQuote(current)}` }
      : { type: 'command', command: STATUSLINE };
    touched.push('statusLine');
  }
}

// One hook: run the forwarder, and give up after 3 seconds.
// Codex lists new hooks for approval (/hooks) and shows this label there and
// while the hook runs, so people can see what it is for. Claude Code would
// show it as a status line on every tool call, so it is left off there.
function hookEntry(agent) {
  const entry = { type: 'command', command: `${NOTIFY} ${agent}`, timeout: 3 };
  if (agent === 'codex') entry.statusMessage = 'Agent Monitor';
  return entry;
}

const isOurs = (group) => (group.hooks || []).some((h) => typeof h.command === 'string' && h.command.includes(NOTIFY));

function updateHooks({ agent, file, events }) {
  const dirExists = fs.existsSync(path.dirname(file));
  if (!dirExists) {
    console.log(`- ${agent}: ${path.dirname(file)} not found, skipping`);
    return;
  }
  const original = fs.existsSync(file) ? fs.readFileSync(file, 'utf8') : '{}';
  const config = JSON.parse(original);
  const hadHooks = 'hooks' in config;
  config.hooks ||= {};
  const touched = [];

  for (const event of Object.keys(config.hooks)) {
    const kept = config.hooks[event].filter((g) => !isOurs(g));
    if (kept.length !== config.hooks[event].length) {
      if (uninstall) touched.push(event);
      if (kept.length) config.hooks[event] = kept;
      else delete config.hooks[event];
    }
  }
  if (!uninstall) {
    for (const event of events) {
      (config.hooks[event] ||= []).push({ hooks: [hookEntry(agent)] });
      touched.push(event);
    }
  }

  if (agent === 'claude') updateStatusLine(config, touched);
  if (!hadHooks && !Object.keys(config.hooks).length) delete config.hooks;

  const updated = JSON.stringify(config, null, 2) + '\n';
  const verb = uninstall ? 'remove hooks from' : 'add hooks to';
  if (JSON.stringify(JSON.parse(original)) === JSON.stringify(config)) {
    console.log(`- ${agent}: ${file} already up to date`);
    return;
  }
  console.log(`- ${agent}: ${verb} ${file} (${touched.join(', ') || 'none'})`);
  if (dryRun) return;
  const backup = `${file}.agent-monitor.bak`;
  if (fs.existsSync(file) && !fs.existsSync(backup)) fs.copyFileSync(file, backup);
  fs.writeFileSync(file, updated);
}

// A launchd job that starts at login and is kept running.
function plist(label, args, logFile) {
  return `<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
  <key>Label</key><string>${label}</string>
  <key>ProgramArguments</key>
  <array>${args.map((a) => `<string>${a}</string>`).join('')}</array>
  <key>RunAtLoad</key><true/>
  <key>KeepAlive</key><true/>
  <key>ThrottleInterval</key><integer>10</integer>
  <key>StandardOutPath</key><string>${logFile}</string>
  <key>StandardErrorPath</key><string>${logFile}</string>
</dict>
</plist>
`;
}

function launchctl(...cmd) {
  try {
    execFileSync('launchctl', cmd, { stdio: 'ignore' });
  } catch {
    // bootout fails when the job is not loaded; that is fine.
  }
}

// Installs or removes one launchd job. `args` is null when there is nothing to run.
function updateJob(name, label, args, logFile) {
  const file = path.join(LAUNCH_AGENTS, `${label}.plist`);
  const domain = `gui/${process.getuid()}`;
  console.log(`- ${name}: ${uninstall ? 'remove' : 'install'} ${file}`);
  if (dryRun) return;
  launchctl('bootout', `${domain}/${label}`);
  if (uninstall || !args) {
    fs.rmSync(file, { force: true });
    return;
  }
  fs.mkdirSync(LAUNCH_AGENTS, { recursive: true });
  fs.writeFileSync(file, plist(label, args, logFile));
  launchctl('bootstrap', domain, file);
}

// The Bluetooth helper is a small Swift app, built here because macOS only
// grants Bluetooth to an app bundle. Without the Swift compiler the display
// still works over USB.
function buildBluetoothHelper() {
  if (uninstall) return BLE_BINARY;
  if (dryRun) return fs.existsSync(BLE_BINARY) ? BLE_BINARY : '(would be built)';
  try {
    execFileSync(path.join(ROOT, 'bin', 'build-ble.sh'), { stdio: 'ignore' });
    return BLE_BINARY;
  } catch {
    console.log('- bluetooth: skipped. To use Bluetooth, run "xcode-select --install" and then install again.');
    return null;
  }
}

// Earlier versions saved a Claude token that turned out not to be usable for
// reading usage. Remove it so it is not left lying in the Keychain.
function removeOldClaudeToken() {
  if (dryRun || process.platform !== 'darwin') return;
  try {
    execFileSync('security', ['delete-generic-password', '-s', 'agent-monitor-claude-token'], { stdio: 'ignore' });
    console.log('- removed an unused Claude token saved by an earlier version');
  } catch {
    // Nothing to remove.
  }
}

function updateJobs() {
  if (process.platform !== 'darwin') {
    console.log(`- daemon: auto-start is macOS only; run "node ${SERVER}" yourself`);
    return;
  }
  updateJob('daemon', LABEL, [process.execPath, SERVER], LOG);
  const helper = buildBluetoothHelper();
  updateJob('bluetooth', BLE_LABEL, helper ? [helper] : null, BLE_LOG);
}

console.log(`${dryRun ? '[dry run] ' : ''}${uninstall ? 'Uninstalling' : 'Installing'} agent-monitor`);
if (!dryRun) [NOTIFY, STATUSLINE].forEach((f) => fs.chmodSync(f, 0o755));
TARGETS.forEach(updateHooks);
updateJobs();
removeOldClaudeToken();
if (!uninstall) {
  console.log('\nDone. New Claude Code and Codex sessions will appear on the display.');
  console.log('If macOS asks to let "Agent Monitor Bluetooth" use Bluetooth, allow it.');
  console.log('Codex asks before running new hooks: in Codex, run /hooks and approve the Agent Monitor entries.');
  console.log('A preview of the display is at http://127.0.0.1:47800');
}
