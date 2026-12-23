/* The pin assignment, read and checked as the board does it (firmware/src/pin_map.c).
 * tests/test_pins.py runs the same cases through both and requires the same results.
 * Loads as a classic script in the page (window.PinMap) and as a module in Node. */
(function (root) {
  'use strict';

  const OUTPUTS = 8;
  const CHANNELS = 12;
  const PULSES = 6;
  const RATES = 4;
  const LAST_USABLE = 10;
  const NONE = null;
  const RANGES = { servo: { low: 50, high: 400, digits: 3 }, pwm: { low: 10, high: 40000, digits: 5 } };

  const DEFAULT = Object.freeze({
    outputs: [1, 2, 3, 4, 5, 6].map((channel) => ({ gpio: channel + 1, channel, mode: 'servo', hz: 50 })),
    crsf: 10,
    led: 8,
    ledActiveLow: true,
    button: 9,
  });

  function copy(map) {
    return { ...map, outputs: map.outputs.map((output) => ({ ...output })) };
  }

  function empty() {
    return { outputs: [], crsf: NONE, led: NONE, ledActiveLow: true, button: NONE };
  }

  function usable(gpio) {
    return Number.isInteger(gpio) && gpio >= 0 && gpio <= LAST_USABLE;
  }

  /* At most `digits` decimal digits, without a sign or leading zeros. */
  function number(token, digits) {
    if (!/^[0-9]+$/.test(token) || token.length > digits || (token.length > 1 && token[0] === '0')) return null;
    return Number(token);
  }

  function pin(token) {
    if (token === '-') return { value: NONE };
    const value = number(token, 2);
    return value === null ? null : { value };
  }

  function add(map, tokens) {
    const gpio = tokens.length ? pin(tokens[0]) : null;
    if (!gpio || gpio.value === NONE) return 'args';
    const channel = tokens.length > 1 ? number(tokens[1], 2) : null;
    if (!channel || channel > CHANNELS) return 'args';
    const mode = tokens[2];
    let hz = 0;
    if (mode === 'servo' || mode === 'pwm') {
      const range = RANGES[mode];
      hz = tokens.length > 3 ? number(tokens[3], range.digits) : null;
      if (hz === null || hz < range.low || hz > range.high || tokens.length !== 4) return 'args';
    } else if (mode !== 'switch' || tokens.length !== 3) {
      return 'args';
    }
    if (map.outputs.length === OUTPUTS) return 'full';
    map.outputs.push({ gpio: gpio.value, channel, mode, hz });
    return null;
  }

  /* Applies one line to `map`. Returns null, 'args' or 'full'. */
  function apply(map, line) {
    if (!line || line[0] === ' ' || line.endsWith(' ') || line.includes('  ')) return 'args';
    const [word, ...tokens] = line.split(' ');
    if (word === 'CLEAR' && !tokens.length) return Object.assign(map, empty()), null;
    if (word === 'DEFAULTS' && !tokens.length) return Object.assign(map, copy(DEFAULT)), null;
    if (word === 'ADD') return add(map, tokens);
    if (word === 'CRSF' || word === 'BUTTON') {
      const gpio = tokens.length === 1 ? pin(tokens[0]) : null;
      if (!gpio) return 'args';
      map[word === 'CRSF' ? 'crsf' : 'button'] = gpio.value;
      return null;
    }
    if (word === 'LED') {
      const gpio = tokens.length === 2 ? pin(tokens[0]) : null;
      if (!gpio || (tokens[1] !== 'low' && tokens[1] !== 'high')) return 'args';
      map.led = gpio.value;
      map.ledActiveLow = tokens[1] === 'low';
      return null;
    }
    return 'args';
  }

  /* null if the board can use the map, otherwise 'unusable', 'duplicate', 'pulses' or 'rates'. */
  function check(map) {
    if (map.outputs.length > OUTPUTS) return 'args';
    const pins = [];
    const rates = [];
    let pulses = 0;
    for (const output of map.outputs) {
      pins.push(output.gpio);
      if (output.mode === 'switch') continue;
      pulses++;
      if (!rates.includes(output.hz)) {
        if (rates.length === RATES) return 'rates';
        rates.push(output.hz);
      }
    }
    if (pulses > PULSES) return 'pulses';
    pins.push(map.crsf, map.led, map.button);
    const used = new Set();
    for (const gpio of pins) {
      if (gpio === NONE) continue;
      if (!usable(gpio)) return 'unusable';
      if (used.has(gpio)) return 'duplicate';
      used.add(gpio);
    }
    return null;
  }

  function text(gpio) {
    return gpio === NONE ? '-' : String(gpio);
  }

  /* The lines that rebuild the map on the board, in the board's order. */
  function lines(map) {
    return [
      'CLEAR',
      ...map.outputs.map((o) => `ADD ${o.gpio} ${o.channel} ${o.mode}${o.mode === 'switch' ? '' : ` ${o.hz}`}`),
      `CRSF ${text(map.crsf)}`,
      `LED ${text(map.led)} ${map.ledActiveLow ? 'low' : 'high'}`,
      `BUTTON ${text(map.button)}`,
    ];
  }

  const api = {
    OUTPUTS, CHANNELS, PULSES, RATES, LAST_USABLE, NONE, RANGES, DEFAULT,
    copy, empty, usable, apply, check, lines,
  };
  if (typeof module === 'object' && module.exports) module.exports = api;
  else root.PinMap = api;
})(typeof window === 'object' ? window : globalThis);
