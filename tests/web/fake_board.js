/* A simulated board behind navigator.serial, for tests/test_web_page.py. It answers the pin commands as
 * the firmware does (firmware/src/pin_config.h), mixes in the packet lines that a running receiver prints,
 * and goes away after RESTART. Loads after pin_map.js and before the page's own scripts. */
'use strict';
Object.defineProperty(navigator, 'language', { value: 'en-US' });

window.fakeBoard = { saved: PinMap.copy(PinMap.DEFAULT), written: [], closed: 0 };

class FakePort {
  async open() {
    const encoder = new TextEncoder();
    const decoder = new TextDecoder();
    this.draft = PinMap.copy(fakeBoard.saved);
    this.readable = new ReadableStream({
      start: (controller) => {
        this.controller = controller;
        this.noise = setInterval(() => controller.enqueue(encoder.encode(
          'P 1 -1 0 1500 1500 988 1500 1000 1000 1000 1000 1000 aabbcc\nLOCK 12\n')), 20);
      },
      cancel: () => clearInterval(this.noise),
    });
    let buffer = '';
    this.writable = new WritableStream({
      write: (chunk) => {
        buffer += decoder.decode(chunk);
        let end;
        while ((end = buffer.indexOf('\n')) >= 0) {
          const line = buffer.slice(0, end);
          buffer = buffer.slice(end + 1);
          this.handle(line);
        }
      },
    });
  }

  send(text) {
    setTimeout(() => this.controller.enqueue(new TextEncoder().encode(text)), 3);
  }

  handle(line) {
    fakeBoard.written.push(line);
    if (line === '') return this.send('ERR unknown command\n');
    if (line === 'PINS?') {
      this.draft = PinMap.copy(fakeBoard.saved);
      for (const text of PinMap.lines(fakeBoard.saved)) this.send(`PINS ${text}\n`);
      return this.send('PINS END\n');
    }
    if (line === 'PINS SAVE') {
      const error = PinMap.check(this.draft);
      if (!error) fakeBoard.saved = PinMap.copy(this.draft);
      return this.send(error ? `ERR ${error}\n` : 'OK\n');
    }
    if (line.startsWith('PINS ')) {
      const error = PinMap.apply(this.draft, line.slice(5));
      return this.send(error ? `ERR ${error}\n` : 'OK\n');
    }
    if (line === 'RESTART') {
      this.send('OK\n');
      setTimeout(() => {
        clearInterval(this.noise);
        this.controller.error(new Error('device lost'));
      }, 20);
    }
    return undefined;
  }

  async close() {
    fakeBoard.closed++;
  }
}

Object.defineProperty(navigator, 'serial', { value: { requestPort: async () => new FakePort() } });
