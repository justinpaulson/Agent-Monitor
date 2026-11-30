#!/usr/bin/env node
// Makes the plugged-in display forget this Mac, ready to give to someone else.
// It restarts unpaired: Bluetooth off, and the AGENTMON setup drive showing.
//
// The daemon is paused while this runs, because otherwise it would pair the
// display again straight away. Unplug the display before it starts back up
// (you get 15 seconds), or it will simply re-pair.

import fs from 'node:fs';
import { execFileSync } from 'node:child_process';

const LABEL = 'com.agent-monitor.daemon';
const domain = `gui/${process.getuid()}`;
const plist = `${process.env.HOME}/Library/LaunchAgents/${LABEL}.plist`;
const launchctl = (...args) => {
  try {
    execFileSync('launchctl', args, { stdio: 'ignore' });
  } catch {}
};

const port = fs.readdirSync('/dev').find((f) => /^cu\.usbmodem/.test(f));
if (!port) {
  console.error('No display found. Plug it in and try again.');
  process.exit(1);
}

launchctl('bootout', `${domain}/${LABEL}`);
await new Promise((r) => setTimeout(r, 1000));
fs.writeFileSync(`/dev/${port}`, '{"unpair":true}\n');
console.log('Unpaired. Unplug the display now; the daemon restarts in 15 seconds.');
await new Promise((r) => setTimeout(r, 15000));
launchctl('bootstrap', domain, plist);
