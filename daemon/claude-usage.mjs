// Live Claude plan usage, fetched from Anthropic with the login Claude Code
// already has on this machine.
//
// The status line only reports usage in terminal sessions, so sessions run from
// the Claude desktop app would otherwise show nothing. This asks the same
// endpoint Claude Code's own /usage screen uses. The endpoint is not publicly
// documented and may change; every failure here is non-fatal and just leaves
// the usage rings empty.
//
// It uses the login Claude Code keeps in the macOS Keychain. That login is
// short-lived and renewed by Claude Code itself, so the numbers go quiet when
// Claude Code has not run for a while and return when it next does; the status
// line (hooks/statusline.sh) covers terminal sessions in the meantime.
//
// A token made with `claude setup-token` does not work here: Anthropic answers
// 403, because that kind of token may run Claude but not read usage. An earlier
// version saved one; bin/install.mjs now removes it.
//
// The login is read fresh for each request, held only in memory, sent only to
// api.anthropic.com, and never logged. It is never refreshed here, so this
// cannot sign you out.

import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import { execFile } from 'node:child_process';

const USAGE_URL = 'https://api.anthropic.com/api/oauth/usage';
const CLAUDE_CODE_KEYCHAIN_SERVICE = 'Claude Code-credentials';
const CREDENTIALS_FILE = path.join(os.homedir(), '.claude', '.credentials.json');
const REQUEST_TIMEOUT_MS = 8000;

// Resolves to { week, session } (each { pct, resetsAt } or null), or throws an
// Error whose message is safe to log.
export async function fetchClaudeUsage() {
  return requestUsage(await readAccessToken());
}

async function requestUsage(token) {
  let response;
  try {
    response = await fetch(USAGE_URL, {
      headers: {
        Authorization: `Bearer ${token}`,
        'anthropic-beta': 'oauth-2025-04-20',
        'Content-Type': 'application/json',
      },
      signal: AbortSignal.timeout(REQUEST_TIMEOUT_MS),
    });
  } catch (err) {
    throw new Error(`request failed (${err.name})`);
  }
  if (!response.ok) {
    const error = new Error(`Anthropic answered ${response.status}`);
    error.status = response.status;
    // How long Anthropic asks us to wait, when it says.
    const wait = Number(response.headers.get('retry-after'));
    if (Number.isFinite(wait) && wait > 0) error.retryAfterMs = wait * 1000;
    throw error;
  }
  return parseUsage(await response.json());
}

export function parseUsage(body) {
  const read = (w) => {
    const pct = w?.utilization ?? w?.used_percentage;
    if (!Number.isFinite(pct)) return null;
    return { pct, resetsAt: toEpochSeconds(w.resets_at) };
  };
  return { week: read(body?.seven_day), session: read(body?.five_hour) };
}

function toEpochSeconds(value) {
  if (Number.isFinite(value)) return value > 1e11 ? Math.round(value / 1000) : value;
  const ms = Date.parse(value);
  return Number.isFinite(ms) ? Math.round(ms / 1000) : 0;
}

async function readAccessToken() {
  const raw = (await readKeychain(CLAUDE_CODE_KEYCHAIN_SERVICE)) ?? readCredentialsFile();
  if (!raw) throw new Error('Claude Code is not signed in on this Mac');
  let oauth;
  try {
    oauth = JSON.parse(raw).claudeAiOauth;
  } catch {
    throw new Error('Claude Code login could not be read');
  }
  if (!oauth?.accessToken) throw new Error('Claude Code is not signed in with a subscription');
  if (oauth.expiresAt && oauth.expiresAt < Date.now()) {
    throw new Error('Claude Code login has expired; it renews the next time Claude Code runs');
  }
  return oauth.accessToken;
}

function readKeychain(service) {
  if (process.platform !== 'darwin') return Promise.resolve(null);
  return new Promise((resolve) => {
    execFile(
      'security',
      ['find-generic-password', '-s', service, '-w'],
      { timeout: 5000 },
      (err, stdout) => resolve(err ? null : stdout.trim() || null),
    );
  });
}

function readCredentialsFile() {
  try {
    return fs.readFileSync(CREDENTIALS_FILE, 'utf8');
  } catch {
    return null;
  }
}
