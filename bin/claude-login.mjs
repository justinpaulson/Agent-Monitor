#!/usr/bin/env node
// Gives the monitor its own Claude login so it can show your plan usage even
// when you only use the Claude desktop app.
//
//   node bin/claude-login.mjs            sign in and save the token
//   node bin/claude-login.mjs --remove   forget the saved token
//
// The token is made by Claude Code's own `claude setup-token` command, which
// opens your browser to sign in and then prints the token. This script runs
// that command, picks the token out of what it printed, and saves it in your
// macOS Keychain, so there is nothing to copy or paste. The token is never
// written anywhere else: the recording it is read from is deleted straight
// away, and the screen is cleared afterwards.

import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import { spawnSync } from 'node:child_process';
import { OWN_KEYCHAIN_SERVICE } from '../daemon/claude-usage.mjs';

const LABEL = 'com.agent-monitor.daemon';
const TOKEN_PATTERN = /sk-ant-oat01-[A-Za-z0-9_-]{20,}/g;
const account = os.userInfo().username;
const run = (cmd, args, options = {}) => spawnSync(cmd, args, { stdio: 'inherit', ...options });

// Runs the sign-in and returns the token it printed, or null.
function signIn() {
  // `script` gives the sign-in tool a terminal of its own and records what it
  // prints. The terminal is made very wide so the token is not wrapped across
  // lines, which would make it impossible to pick out reliably.
  const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'agent-monitor-signin-'));
  const recording = path.join(dir, 'output');
  try {
    const result = run('script', ['-q', recording, 'sh', '-c', 'stty cols 250 2>/dev/null; exec claude setup-token']);
    if (result.error) return null;
    const text = fs
      .readFileSync(recording, 'utf8')
      .replace(/\x1b\][^\x07\x1b]*(\x07|\x1b\\)/g, '') // terminal title sequences
      .replace(/\x1b\[[0-9;?]*[ -/]*[@-~]/g, ''); // colours and cursor movement
    const found = text.match(TOKEN_PATTERN);
    return found ? found[found.length - 1] : null;
  } catch {
    return null;
  } finally {
    fs.rmSync(dir, { recursive: true, force: true });
  }
}

// Saves the token without putting it on a command line, where other programs
// on this Mac could see it.
function save(token) {
  const command = `add-generic-password -U -s "${OWN_KEYCHAIN_SERVICE}" -a "${account}" -w "${token}"\n`;
  run('security', ['-i'], { input: command, stdio: ['pipe', 'ignore', 'ignore'] });
  return run('security', ['find-generic-password', '-s', OWN_KEYCHAIN_SERVICE], { stdio: 'ignore' }).status === 0;
}

// The fallback when the token could not be picked out automatically.
function saveByPasting() {
  console.log('\nCopy the token shown above, then paste it at the prompt below (twice).');
  console.log('Nothing appears as you paste; that is normal.\n');
  // With -w last and no value, the Keychain tool asks for the secret itself.
  return run('security', ['add-generic-password', '-U', '-s', OWN_KEYCHAIN_SERVICE, '-a', account, '-w']).status === 0;
}

function clearScreen() {
  // Also wipes the scroll-back, so the token is not left on screen.
  if (process.stdout.isTTY) process.stdout.write('\x1b[2J\x1b[3J\x1b[H');
}

if (process.platform !== 'darwin') {
  console.error('This uses the macOS Keychain and only works on a Mac.');
  process.exit(1);
}

if (process.argv.includes('--remove')) {
  const result = run('security', ['delete-generic-password', '-s', OWN_KEYCHAIN_SERVICE], { stdio: 'ignore' });
  console.log(result.status === 0 ? 'Saved token removed.' : 'No saved token to remove.');
} else {
  if (run('sh', ['-c', 'command -v claude'], { stdio: 'ignore' }).status !== 0) {
    console.error('Claude Code was not found. Install it, then run this again.');
    process.exit(1);
  }
  console.log('Claude Code will open your browser. Sign in there and come back; the rest is automatic.\n');
  const token = signIn();
  let saved;
  if (token) {
    saved = save(token);
    clearScreen();
  } else {
    console.log('\nThe token could not be read automatically.');
    saved = saveByPasting();
  }
  if (!saved) {
    console.error('The token was not saved. Run this again to retry.');
    process.exit(1);
  }
  console.log('Signed in. The Claude usage bars will fill in within a few seconds.');
}

// Restart the daemon so it picks up the change straight away.
run('launchctl', ['kickstart', '-k', `gui/${process.getuid()}/${LABEL}`], { stdio: 'ignore' });
