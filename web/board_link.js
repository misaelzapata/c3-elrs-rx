/* The board's serial commands over Web Serial: one command at a time, each waiting for its reply.
 * The receiver also prints packet lines while it runs; they are passed to onLine and otherwise ignored. */
(function (root) {
  'use strict';

  const ESPRESSIF_VENDOR = 0x303a;
  const BAUD = 115200;
  const REPLY_MS = 2000;
  const SETTLE_MS = 400; /* after the first newline, which ends a receiver run */

  class BoardTimeout extends Error {}

  class BoardLink {
    constructor() {
      this.port = null;
      this.waiter = null;
      this.closing = false;
      this.onLine = () => {};
      /* Called once the port is gone. `asked` is true after close(), false if the board went away. */
      this.onClose = () => {};
    }

    static supported() {
      return 'serial' in navigator;
    }

    async connect() {
      this.port = await navigator.serial.requestPort({ filters: [{ usbVendorId: ESPRESSIF_VENDOR }] });
      await this.port.open({ baudRate: BAUD });
      this.closing = false;
      const encoder = new TextEncoderStream();
      this.writePipe = encoder.readable.pipeTo(this.port.writable).catch(() => {});
      this.writer = encoder.writable.getWriter();
      const decoder = new TextDecoderStream();
      this.readPipe = this.port.readable.pipeTo(decoder.writable).catch(() => {});
      this.reader = decoder.readable.getReader();
      this.reading = this.readLoop();
      await this.writer.write('\n');
      await new Promise((resolve) => setTimeout(resolve, SETTLE_MS));
    }

    async readLoop() {
      let buffer = '';
      try {
        for (;;) {
          const { value, done } = await this.reader.read();
          if (done) break;
          buffer += value;
          let end;
          while ((end = buffer.indexOf('\n')) >= 0) {
            const line = buffer.slice(0, end).replace(/\r$/, '');
            buffer = buffer.slice(end + 1);
            this.onLine(line);
            if (this.waiter) this.waiter.take(line);
          }
        }
      } catch (error) {
        /* The board restarted or the cable was pulled. */
      }
      if (!this.closing) {
        await this.shutDown();
        this.onClose(false);
      }
    }

    /* Sends a command and resolves with the reply lines. `until(line)` tells when the reply is complete,
     * `accepts(line)` which lines belong to it. */
    command(text, { until, accepts = until } = {}) {
      return new Promise((resolve, reject) => {
        const lines = [];
        const timer = setTimeout(() => {
          this.waiter = null;
          reject(new BoardTimeout(text));
        }, REPLY_MS);
        this.waiter = {
          take: (line) => {
            if (!accepts(line)) return;
            lines.push(line);
            if (!until(line)) return;
            clearTimeout(timer);
            this.waiter = null;
            resolve(lines);
          },
        };
        this.writer.write(`${text}\n`).catch((error) => {
          clearTimeout(timer);
          this.waiter = null;
          reject(error);
        });
      });
    }

    /* A command answered with OK or ERR <reason>. Resolves with null or the reason. */
    async simple(text) {
      const isReply = (line) => line === 'OK' || line.startsWith('ERR ');
      const [line] = await this.command(text, { until: isReply });
      return line === 'OK' ? null : line.slice(4);
    }

    /* Both pipes must finish before the port can close. */
    async shutDown() {
      const port = this.port;
      this.port = null;
      this.waiter = null;
      await this.reader?.cancel().catch(() => {});
      await this.readPipe;
      await this.writer?.close().catch(() => {});
      await this.writePipe;
      await port?.close().catch(() => {});
    }

    async close() {
      if (!this.port) return;
      this.closing = true;
      await this.shutDown();
      await this.reading;
      this.onClose(true);
    }
  }

  root.BoardLink = BoardLink;
  root.BoardTimeout = BoardTimeout;
})(window);
