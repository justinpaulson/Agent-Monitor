// Bluetooth pairing code.
//
// The code is made once per Mac and sent to the device in every line that
// goes over USB. The device saves it and advertises as "AgentMon-<code>", and
// the Bluetooth helper only connects to that name. So plugging a device into
// this Mac once is what pairs it, and it will not show anyone else's sessions.

import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import crypto from 'node:crypto';

const FILE = path.join(os.homedir(), '.agent-monitor', 'pair-code');
export const BLE_NAME_PREFIX = 'AgentMon-';

export function pairCode() {
  try {
    const saved = fs.readFileSync(FILE, 'utf8').trim();
    if (/^[0-9a-f]{8}$/.test(saved)) return saved;
  } catch {}
  const code = crypto.randomBytes(4).toString('hex');
  fs.mkdirSync(path.dirname(FILE), { recursive: true });
  fs.writeFileSync(FILE, code + '\n', { mode: 0o600 });
  return code;
}
