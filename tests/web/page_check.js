/* Drives the page like a person would, for tests/test_web_page.py, and writes what it saw as JSON into
 * <pre id="result">. Loads after the page's own scripts. */
'use strict';
(async () => {
  const result = { errors: [], steps: {} };
  window.addEventListener('error', (event) => result.errors.push(String(event.message)));
  window.addEventListener('unhandledrejection', (event) => result.errors.push(String(event.reason)));
  const wait = (ms) => new Promise((resolve) => setTimeout(resolve, ms));
  const $ = (id) => document.getElementById(id);
  const rows = () => $('outputs').tBodies[0].rows;
  const pick = (select, value) => {
    select.value = value;
    select.dispatchEvent(new Event('change'));
  };
  const type = (input, value) => {
    input.value = value;
    input.dispatchEvent(new Event('input'));
  };
  const look = (name) => {
    result.steps[name] = {
      rows: rows().length, problem: $('problem').textContent, status: $('status').textContent,
      connect: $('connect').textContent, save: !$('save').disabled,
    };
  };

  await wait(100);
  look('start');
  $('add').click();
  look('sevenServos');
  pick(rows()[6].cells[2].firstChild, 'switch');
  look('sixServosAndASwitch');
  pick($('crsf'), '2');
  look('crsfOnAServoPin');
  pick($('crsf'), '10');
  type(rows()[0].cells[3].firstChild, '500');
  look('servoTooFast');
  type(rows()[0].cells[3].firstChild, '50');
  [100, 150, 200, 250].forEach((hz, i) => type(rows()[i + 1].cells[3].firstChild, String(hz)));
  look('fiveRates');
  $('defaults').click();
  look('defaults');

  $('connect').click();
  await wait(1500);
  look('connected');
  pick(rows()[0].cells[2].firstChild, 'pwm');
  pick($('ledPolarity'), 'high');
  pick($('crsf'), '-');
  $('save').click();
  await wait(1500);
  look('saved');
  result.stored = PinMap.lines(fakeBoard.saved);
  result.sent = fakeBoard.written.filter((line) => line);
  fakeBoard.written = [];
  $('connect').click();
  await wait(1500);
  look('reconnected');
  result.firstRow = [...rows()[0].cells].slice(0, 4).map((cell) => (cell.firstChild ? cell.firstChild.value : ''));
  $('connect').click();
  await wait(500);
  look('disconnected');
  result.closed = fakeBoard.closed;
  $('result').textContent = JSON.stringify(result);
})();
