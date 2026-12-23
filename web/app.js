/* Connects the page to the board: reads its pins into the form, checks the form, and saves it. */
(function () {
  'use strict';

  const { PinMap, PinForm, BoardLink, BoardTimeout } = window;
  const LANGUAGE = (navigator.language || '').toLowerCase().startsWith('es') ? 'es' : 'en';
  const STRINGS = window.STRINGS[LANGUAGE];
  const LIMITS = { maxPulses: PinMap.PULSES, maxRates: PinMap.RATES, maxOutputs: PinMap.OUTPUTS };
  const PROBLEMS = {
    unusable: 'errorUnusable', duplicate: 'errorDuplicate', pulses: 'errorPulses', rates: 'errorRates',
    full: 'errorFull', args: 'errorRate', nvs: 'errorNvs',
  };
  const LOG_LINES = 200;

  /* A text by key, with {name} filled from params and the limits. Lists come back as they are. */
  function t(key, params = {}) {
    const value = STRINGS[key];
    if (typeof value !== 'string') return value;
    return value.replace(/\{(\w+)\}/g, (_, name) => String({ ...LIMITS, ...params }[name]));
  }

  const $ = (id) => document.getElementById(id);
  const link = new BoardLink();
  let connected = false;
  let busy = false;
  let restarting = false;
  let problem = null;

  /* The board receives exactly these lines, so the same rules decide here first. */
  function problemWith(map) {
    const rebuilt = PinMap.empty();
    for (const line of PinMap.lines(map)) {
      const error = PinMap.apply(rebuilt, line);
      if (error) return error;
    }
    return PinMap.check(rebuilt);
  }

  function usage(map) {
    const pulses = map.outputs.filter((o) => o.mode !== 'switch');
    const rates = new Set(pulses.map((o) => o.hz)).size;
    return t('usage', { pulses: pulses.length, rates });
  }

  function update(map) {
    problem = problemWith(map);
    $('problem').textContent = problem ? t(PROBLEMS[problem] || 'errorArgs') : '';
    $('usage').textContent = usage(map);
    $('connect').textContent = t(connected ? 'disconnect' : 'connect');
    $('connect').disabled = busy || !BoardLink.supported();
    $('reload').disabled = busy || !connected;
    $('defaults').disabled = busy;
    $('save').disabled = busy || !connected || Boolean(problem);
  }

  const form = new PinForm({
    outputs: $('outputs'), add: $('add'), crsf: $('crsf'), led: $('led'), ledPolarity: $('ledPolarity'),
    button: $('button'),
  }, t, update);

  function status(key, params) {
    $('status').textContent = t(key, params);
  }

  function log(line) {
    const pre = $('log');
    const lines = (pre.textContent ? pre.textContent.split('\n') : []).concat(line);
    pre.textContent = lines.slice(-LOG_LINES).join('\n');
  }

  function failed(error) {
    if (error instanceof BoardTimeout) status('errorTimeout');
    else if (error && error.name === 'NotFoundError') status('statusIdle'); /* no port was chosen */
    else status('errorBoard', { reply: error && error.message ? error.message : String(error) });
  }

  async function task(work) {
    busy = true;
    update(form.map);
    try {
      await work();
    } catch (error) {
      failed(error);
    }
    busy = false;
    update(form.map);
  }

  async function read() {
    status('statusReading');
    const lines = await link.command('PINS?', {
      until: (line) => line === 'PINS END',
      accepts: (line) => line.startsWith('PINS '),
    });
    const map = PinMap.empty();
    for (const line of lines.slice(0, -1)) {
      const error = PinMap.apply(map, line.slice(5));
      if (error) throw new Error(line);
    }
    form.show(map);
    status('statusReady');
  }

  async function connect() {
    if (connected) {
      await link.close();
      return;
    }
    status('statusConnecting');
    restarting = false;
    await link.connect();
    connected = true;
    await read();
  }

  async function save() {
    status('statusSaving');
    for (const line of [...PinMap.lines(form.map).map((l) => `PINS ${l}`), 'PINS SAVE']) {
      const error = await link.simple(line);
      if (error) {
        status(PROBLEMS[error] || 'errorBoard', { reply: `${line}: ERR ${error}` });
        return;
      }
    }
    restarting = true;
    status('statusRestarting');
    await link.simple('RESTART').catch(() => {}); /* the board may restart before the reply leaves */
  }

  link.onLine = log;
  link.onClose = (asked) => {
    connected = false;
    if (!restarting) status(asked ? 'statusIdle' : 'statusLost');
    update(form.map);
  };

  for (const element of document.querySelectorAll('[data-text]')) element.textContent = t(element.dataset.text);
  document.documentElement.lang = LANGUAGE;
  document.title = t('title');
  $('connect').addEventListener('click', () => task(connect));
  $('reload').addEventListener('click', () => task(read));
  $('save').addEventListener('click', () => task(save));
  $('defaults').addEventListener('click', () => {
    form.show(PinMap.DEFAULT);
    status('statusDefaults');
  });
  form.show(PinMap.DEFAULT);
  status(BoardLink.supported() ? 'statusIdle' : 'unsupported');
})();
