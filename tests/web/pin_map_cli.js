/* The JavaScript counterpart of `pins map` (tests/firmware/pins.c): applies the lines on standard input
 * to a default map, then prints the same OK, ERR, CHECK and LIST lines. */
'use strict';
const fs = require('fs');
const path = require('path');
const PinMap = require(path.join(__dirname, '..', '..', 'web', 'pin_map.js'));

const map = PinMap.copy(PinMap.DEFAULT);
const input = fs.readFileSync(0, 'utf8');
const lines = input.length ? input.replace(/\n$/, '').split('\n') : [];
const out = [];
for (const line of lines) {
  const error = PinMap.apply(map, line.replace(/\r$/, ''));
  out.push(error ? `ERR ${error}` : 'OK');
}
out.push(`CHECK ${PinMap.check(map) || 'OK'}`);
for (const line of PinMap.lines(map)) out.push(`LIST ${line}`);
process.stdout.write(out.join('\n') + '\n');
