/* The form that shows a pin assignment and edits it in place. It holds the map being edited. */
(function (root) {
  'use strict';

  const PinMap = root.PinMap;
  const MODES = ['servo', 'pwm', 'switch'];
  const MODE_TEXT = { servo: 'modeServo', pwm: 'modePwm', switch: 'modeSwitch' };
  const START_HZ = { servo: 50, pwm: 1000, switch: 0 };

  function choice(value, text) {
    const option = document.createElement('option');
    option.value = value;
    option.textContent = text;
    return option;
  }

  function fill(select, choices, current) {
    select.replaceChildren(...choices.map(([value, text]) => choice(value, text)));
    select.value = current;
  }

  function picker(choices, current, onPick) {
    const select = document.createElement('select');
    fill(select, choices, current);
    select.addEventListener('change', () => onPick(select.value));
    return select;
  }

  function key(gpio) {
    return gpio === PinMap.NONE ? '-' : String(gpio);
  }

  function gpio(value) {
    return value === '-' ? PinMap.NONE : Number(value);
  }

  class PinForm {
    /* elements: outputs (table), add (button), crsf, led, ledPolarity, button (selects). */
    constructor(elements, t, onChange) {
      this.el = elements;
      this.t = t;
      this.onChange = onChange;
      this.map = PinMap.copy(PinMap.DEFAULT);
      elements.add.addEventListener('click', () => this.addOutput());
      for (const name of ['crsf', 'led', 'button'])
        elements[name].addEventListener('change', () => this.edit(() => (this.map[name] = gpio(elements[name].value))));
      elements.ledPolarity.addEventListener('change', () =>
        this.edit(() => (this.map.ledActiveLow = elements.ledPolarity.value === 'low')));
    }

    show(map) {
      this.map = PinMap.copy(map);
      this.render();
      this.onChange(this.map);
    }

    edit(change, again = false) {
      change();
      if (again) this.render();
      this.onChange(this.map);
    }

    pins(unused) {
      const choices = unused ? [['-', this.t('unused')]] : [];
      for (let n = 0; n <= PinMap.LAST_USABLE; n++) choices.push([String(n), `GPIO ${n}`]);
      return choices;
    }

    addOutput() {
      const map = this.map;
      if (map.outputs.length >= PinMap.OUTPUTS) return;
      const taken = new Set([...map.outputs.map((o) => o.gpio), map.crsf, map.led, map.button]);
      let free = 0;
      while (free < PinMap.LAST_USABLE && taken.has(free)) free++;
      const channel = Math.min(map.outputs.length + 1, PinMap.CHANNELS);
      this.edit(() => map.outputs.push({ gpio: free, channel, mode: 'servo', hz: START_HZ.servo }), true);
    }

    row(output, index) {
      const t = this.t;
      const row = document.createElement('tr');
      const cell = (...content) => row.insertCell().append(...content);
      cell(picker(this.pins(false), key(output.gpio), (v) => this.edit(() => (output.gpio = Number(v)))));
      const channels = t('channelNames').map((name, i) => [String(i + 1), `${i + 1} · ${name}`]);
      cell(picker(channels, String(output.channel), (v) => this.edit(() => (output.channel = Number(v)))));
      const modes = MODES.map((mode) => [mode, t(MODE_TEXT[mode])]);
      cell(picker(modes, output.mode, (mode) => this.edit(() => {
        output.mode = mode;
        output.hz = START_HZ[mode];
      }, true)));
      if (output.mode === 'switch') cell();
      else {
        const range = PinMap.RANGES[output.mode];
        const rate = Object.assign(document.createElement('input'), {
          type: 'number', min: range.low, max: range.high, step: 1, value: output.hz, required: true,
        });
        rate.addEventListener('input', () => this.edit(() => (output.hz = rate.value === '' ? NaN : Number(rate.value))));
        cell(rate);
      }
      const remove = Object.assign(document.createElement('button'), { type: 'button', textContent: t('remove') });
      remove.addEventListener('click', () => this.edit(() => this.map.outputs.splice(index, 1), true));
      cell(remove);
      return row;
    }

    render() {
      const { el, map, t } = this;
      el.outputs.tBodies[0].replaceChildren(...map.outputs.map((output, i) => this.row(output, i)));
      el.add.disabled = map.outputs.length >= PinMap.OUTPUTS;
      fill(el.crsf, this.pins(true), key(map.crsf));
      fill(el.led, this.pins(true), key(map.led));
      fill(el.button, this.pins(true), key(map.button));
      fill(el.ledPolarity, [['low', t('low')], ['high', t('high')]], map.ledActiveLow ? 'low' : 'high');
    }
  }

  root.PinForm = PinForm;
})(window);
