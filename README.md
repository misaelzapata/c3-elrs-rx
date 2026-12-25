# c3-elrs-rx

![chip: ESP32-C3](https://img.shields.io/badge/chip-ESP32--C3-111111)
![input: ExpressLRS 3.x, 2.4 GHz](https://img.shields.io/badge/input-ELRS%203.x%202.4%20GHz-6f42c1)
![outputs: servo, PWM, on/off, CRSF](https://img.shields.io/badge/outputs-servo%20%7C%20PWM%20%7C%20on%2Foff%20%7C%20CRSF-orange)
![license: GPL-3.0](https://img.shields.io/badge/license-GPL--3.0-blue)

**An ExpressLRS 2.4 GHz receiver on an ESP32-C3 with no radio chip.** It pairs with a radio by
listening to it, from the board's own BOOT button and without the binding phrase. A web page sets
what each pin does.

## Two servos on one ESP32-C3

[![A BETAFPV LiteRadio 3 controlling two blue servos on one ESP32-C3](docs/IMG_7111.webp)](https://github.com/misaelzapata/c3-elrs-rx/raw/refs/heads/main/docs/IMG_7111.mp4)

**[Download the full video with sound (MP4, 27 s)](https://github.com/misaelzapata/c3-elrs-rx/raw/refs/heads/main/docs/IMG_7111.mp4)** · [Switch and pin settings](#two-servo-setup)

Each three-position switch on the LiteRadio 3 moves a different servo. In the full recording,
watch the white arm on the left at **0:16** and the servo on the right at **0:21**.

## How it works

ExpressLRS receivers normally pair a microcontroller with a dedicated LoRa radio chip. This one has
none: the ESP32-C3 records raw samples with its own 2.4 GHz Wi-Fi receiver, demodulates the LoRa
packets in software and follows the transmitter's frequency hopping.

- Pairs by listening, from the BOOT button or a serial command, without the binding phrase
- Starts receiving by itself at power-up, no computer needed
- Up to 8 outputs on any of the 12 channels: servo, PWM or on/off
- CRSF for a flight controller, a status LED and a pairing button, each on the pin you choose
- Failsafe and a watchdog built in
- Only listens: it sends no telemetry, so it does not affect the radio or a drone bound to it

**Transmitter settings:** ExpressLRS 3.x, 2.4 GHz, 250 Hz packet rate, Wide switch mode.

```mermaid
flowchart LR
    radio["ExpressLRS radio"] -- 2.4 GHz LoRa --> c3["ESP32-C3<br/>Wi-Fi receiver as a radio"]
    c3 --> decode["Decode, check<br/>and follow the hops"]
    decode --> outputs["Servo, PWM<br/>and on/off pins"]
    decode --> crsf["CRSF to a<br/>flight controller"]
    decode --> led["Status LED"]
```

<details>
<summary>See the packets decoded from a LiteRadio 3 recording</summary>

[![An ESP32-C3 receiving a LiteRadio 3](docs/demo.webp)](docs/how-it-works.md)

*Packets that an ESP32-C3 records from a BETAFPV LiteRadio 3, drawn on a computer.
[How it works](docs/how-it-works.md).*

</details>

## Two-servo setup

Hold the LiteRadio 3 with the sticks facing you. The two long switches closest to the sticks
each have three positions. The [bench test](#two-servos-on-one-esp32-c3) used these assignments.

| Switch | Channel | Signal pin | Output |
| --- | --- | --- | --- |
| Left · SB | AUX2 · CH6 | GPIO 0 | Servo, 50 Hz |
| Right · SC | AUX3 · CH7 | GPIO 1 | Servo, 50 Hz |

On the [pin page](#choose-the-pins), replace the default servo rows with these two and select
**Save and restart**. Power the servos from a separate supply rated for both and connect its
ground to the ESP32-C3 ground.

## Default pins

| Pin | Function | On a LiteRadio 3 |
| --- | --- | --- |
| GPIO 2 | Servo, channel 1 | Roll |
| GPIO 3 | Servo, channel 2 | Pitch |
| GPIO 4 | Servo, channel 3 | Throttle |
| GPIO 5 | Servo, channel 4 | Yaw |
| GPIO 6 | Servo, channel 5 | SA |
| GPIO 7 | Servo, channel 6 | SB |
| GPIO 8 | Status LED, lit when low | |
| GPIO 9 | Pairing button: BOOT | |
| GPIO 10 | CRSF, 420000 baud | All, for a flight controller |

Servo outputs run at 50 Hz. These pins match the Seeed Studio XIAO ESP32C3, and many small C3 boards
have their blue LED on GPIO 8.

For two servos on the LiteRadio switches, use the [bench settings](#two-servo-setup) above.

## Choose the pins

![The pin page, connected to a board](docs/pins-page.png)

The page in [web/](web/) talks to the board over its USB cable, from Chrome or Edge on a computer.
Start it from this folder and open <http://localhost:8000>:

```sh
python3 -m http.server --directory web 8000
```

Press **Connect**, pick the board, change the pins and press **Save and restart**. The page checks the
assignment before it sends it, and the board checks it again before storing it:

- GPIO 0 to 10 are available. The others hold the flash, the USB port and a serial port.
- Up to 8 outputs, with at most 6 servo or PWM outputs and 4 different frequencies among them.
- No pin can do two things.

While the page is connected the board stops receiving, and its outputs go to their failsafe values
until it restarts or its USB port has been quiet for ten seconds. Change the pins with the propellers
off.

The board keeps the assignment in flash and uses it from its next start. Flashing the application
keeps it, and flashing the full image goes back to the defaults. The page does not use Wi-Fi: the
receiver needs the Wi-Fi radio to listen to the transmitter.

GPIO 2, 8 and 9 decide how the chip starts. A circuit that pulls one of them low at power-up can keep
the board from starting.

## Flash the board

Use an ESP32-C3 with native USB and at least 2 MB of flash. Install esptool with
`pip install -r requirements.txt`, then flash the full image to a blank board (use your own port):

```sh
python -m esptool --chip esp32c3 --port /dev/ttyACM0 write-flash 0x0 release/c3-elrs-rx-full.bin
```

The full image clears the pairing and the pins stored on the board. To update later and keep them,
flash only the application:

```sh
python -m esptool --chip esp32c3 --port /dev/ttyACM0 write-flash 0x10000 release/c3-elrs-rx-app.bin
```

Do not use the full image on a board with secure boot, encrypted flash or a custom partition layout.
[SHA-256 sums](firmware/SHA256SUMS).

## Pair with your radio

Pair once, with the radio on:

1. Turn the radio on and wait for its sticks to settle.
2. Press the board's **BOOT** button, or send `ELRSPAIR 3600` over a serial terminal.
3. The board replies `PAIR` and searches. It learns part of the radio's UID from a sync packet, then
   follows the hops until only one UID is left. [How pairing works](docs/how-it-works.md#pairing-by-listening).
4. When it succeeds it replies `PAIRED`, stores the UID in flash and starts receiving.

![The BOOT button on an ESP32-C3 board](docs/board.jpg)

From then on the board looks for that radio whenever it has power. While a program uses its USB port, it
waits until the port has been quiet for ten seconds. If you know the radio's binding phrase, you can
store it instead with `ELRSPHRASE <phrase>`.

| Status LED | Meaning |
| --- | --- |
| Slow blink | No radio paired yet: press the button |
| Fast blink | Pairing |
| On | Packets arriving |
| Off | Looking for the paired radio |

## Serial commands

Open a serial terminal on the board's port with newline line endings.

| Command | What it does |
| --- | --- |
| `ELRSPAIR <seconds>` | Learn and store the UID of the radio that is on, then follow it |
| `ELRSRX <seconds>` | Follow the radio whose UID is stored |
| `ELRSPHRASE <phrase>` | Store the UID of a binding phrase, not the phrase itself |
| `ELRSUID?` | Report whether a UID is stored, never the UID itself |
| `ELRSUID CLEAR` | Forget the stored UID |
| `PINS?` | List the stored pins, one `PINS` line each, then `PINS END` |
| `PINS <line>` | Edit a draft, for example `PINS ADD 2 1 servo 50`. See [pin_map.h](firmware/src/pin_map.h) |
| `PINS SAVE` | Check the draft and store it |
| `RESTART` | Restart the board, which then uses the stored pins |

While it receives, the board prints one line per packet:
`P <time us> <counter> <hop> <roll> <pitch> <throttle> <yaw> <AUX1> ... <AUX5> <data>`.

## Results

Measured following a paired BETAFPV LiteRadio 3 at 250 Hz:

| Measurement | Result |
| --- | --- |
| Readings per second | 78 to 82 |
| Requested packets received | 99% |
| Time to find the radio | Usually 1 to 5 seconds |

Both servos responded independently to SB and SC on a single receiver.
[See the bench test](#two-servos-on-one-esp32-c3).

The automated tests cover BOOT pairing with a simulated radio, the pin page with a simulated
board in Chrome, and the pin commands and output signals on a computer. CRSF has only been
tested in software. All hardware tests were on the bench.

## Build it yourself

Install [ESP-IDF 6.2](https://docs.espressif.com/projects/esp-idf/en/latest/esp32c3/get-started/), then
run from an ESP-IDF shell:

```sh
tools/build.sh
```

The script builds a pinned [ESP-SDR](https://github.com/ESPARGOS/esp-sdr) revision
(`firmware/upstream-commit.txt`) with `firmware/esp-sdr.patch` applied and the receiver in
`firmware/src/` added, inside `build/`. Set `ESP_SDR` to use an existing checkout. It writes the
application and the full image to `build/esp-sdr/build/`.

## Tests

```sh
python3 -m unittest -v
```

No board is needed. The tests compile the receiver's own code and run it against a simulated radio,
with lost packets, a pause in the signal, late packets and pairing from the button. They check the pin
commands and output signals, require the web page to apply the same rules as the board, and drive the
page against a simulated board. They need a C compiler, and Node.js and Chrome for the page; without
those, the page tests are skipped.

## Repository

| Folder | Contents |
| --- | --- |
| [firmware/src/](firmware/src/) | The receiver: channel filter, LoRa decoder, hopping, pairing, pins and outputs |
| [firmware/](firmware/) | ESP-SDR patch, pinned revision and image checksums |
| [release/](release/) | Ready-to-flash images |
| [web/](web/) | The page that chooses the pins |
| [tools/](tools/) | Build script |
| [tests/](tests/) | Tests that run on a computer |
| [docs/](docs/) | [How it works](docs/how-it-works.md), pictures and recordings |

## Credits

Built on [ESP-SDR](https://espargos.net/espsdr/) by ESPARGOS, which turns the ESP32's Wi-Fi receiver
into a software-defined radio. Adapted from the ESP32-C3 port in
[ChiplessLRS](https://github.com/misaelzapata/ChiplessLRS) and the original
[XIAO ESP32-S3 receiver](https://github.com/HoarderSam/ChiplessLRS). The protocol follows the
[ExpressLRS](https://github.com/ExpressLRS/ExpressLRS) source. Not affiliated with the ExpressLRS project.

Check the radio rules where you use it.

## License

GPL-3.0, see [LICENSE](LICENSE). ESP-SDR is licensed under the GPL-3.0, and this receiver is a modified
version of it under the same license.
