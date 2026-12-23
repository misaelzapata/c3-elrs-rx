# c3-elrs-rx

**An ExpressLRS 2.4 GHz receiver on an ESP32-C3 with no radio chip.** It pairs with a radio by
listening to it, started from the board's own BOOT button, with no binding phrase.

ExpressLRS receivers normally pair a microcontroller with a dedicated LoRa radio chip. This one has
none: the ESP32-C3 records raw samples with its own 2.4 GHz Wi-Fi receiver, demodulates the LoRa
packets in software and follows the transmitter's frequency hopping. It drives six servo outputs and
a CRSF output for a flight controller.

- Pairs by listening, from the BOOT button or a serial command, without the binding phrase
- Starts receiving by itself at power-up, no computer needed
- Channels 1 to 6 as servo PWM, and all channels as CRSF
- Failsafe and a watchdog built in
- Only listens: it sends no telemetry, so it does not affect the radio or a drone bound to it

**Transmitter settings:** ExpressLRS 3.x, 2.4 GHz, 250 Hz packet rate, Wide switch mode.

![The BOOT button on an ESP32-C3 board, used to start pairing](docs/board.jpg)

## Wiring

| Pin | Output | On a LiteRadio 3 |
| --- | --- | --- |
| GPIO 2 | Servo, channel 1 | Roll |
| GPIO 3 | Servo, channel 2 | Pitch |
| GPIO 4 | Servo, channel 3 | Throttle |
| GPIO 5 | Servo, channel 4 | Yaw |
| GPIO 6 | Servo, channel 5 | SA |
| GPIO 7 | Servo, channel 6 | SB |
| GPIO 10 | CRSF, 420000 baud | All, for a flight controller |

One second after the last packet, the throttle output goes to its minimum and the other servos to the
center, and CRSF stops.

Power servos from their own 5 V supply and connect its ground to the board's. Two small servos on the
board's own supply can pull its voltage low enough that it restarts.

## Flash the board

Use an ESP32-C3 with native USB and at least 2 MB of flash. Install esptool with
`pip install -r requirements.txt`, then flash the full image to a blank board (use your own port):

```sh
python -m esptool --chip esp32c3 --port /dev/ttyACM0 write-flash 0x0 release/c3-elrs-rx-full.bin
```

The full image clears any pairing stored on the board. To update later and keep the pairing, flash only
the application:

```sh
python -m esptool --chip esp32c3 --port /dev/ttyACM0 write-flash 0x10000 release/c3-elrs-rx-app.bin
```

Do not use the full image on a board with secure boot, encrypted flash or a custom partition layout.
[SHA-256 sums](firmware/SHA256SUMS).

## Pair with your radio

Pair once, with the radio on:

1. Turn the radio on and wait for its sticks to settle.
2. Press the board's **BOOT** button, or send `ELRSPAIR 3600` over a serial terminal.
3. The board replies `PAIR` and searches. It waits on the radio's sync channel, learns part of the
   radio's UID from a sync packet, and follows the hop sequence until only one UID is left.
4. When it succeeds it replies `PAIRED`, stores the UID in flash and starts receiving.

From then on the board looks for that radio whenever it has power. While a program uses its USB port, it
waits until the port has been quiet for ten seconds.

If you know the radio's binding phrase, you can store it instead with `ELRSPHRASE <phrase>`.

## Serial commands

Open a serial terminal on the board's port with newline line endings.

| Command | What it does |
| --- | --- |
| `ELRSPAIR <seconds>` | Learn and store the UID of the radio that is on, then follow it |
| `ELRSRX <seconds>` | Follow the radio whose UID is stored |
| `ELRSPHRASE <phrase>` | Store the UID of a binding phrase, not the phrase itself |
| `ELRSUID?` | Report whether a UID is stored, never the UID itself |
| `ELRSUID CLEAR` | Forget the stored UID |

While it receives, the board prints one line per packet:
`P <time us> <counter> <hop> <roll> <pitch> <throttle> <yaw> <AUX1> ... <AUX5> <data>`.

## Results

Measured following a paired BETAFPV LiteRadio 3 at 250 Hz:

| Measurement | Result |
| --- | --- |
| Readings per second | 78 to 82 |
| Requested packets received | 99% |
| Time to find the radio | Usually 1 to 5 seconds |

The board reads about one packet in three, because its single core records, decodes and retunes in about
10 ms. Servo outputs were tried with one servo. CRSF has only been checked in software, and nothing here
has been flown.

**Pairing** is tested against a simulated radio with a randomly chosen UID, with and without lost
packets: it always learns the correct UID and outputs no wrong value. A pairing from the BOOT button
with a real radio has not yet been confirmed on the board.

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

The tests need a C compiler and no board. They compile the receiver's own code for the computer and run
it against a simulated radio (`tests/firmware/`), including lost packets, a pause in the signal, packets
that come late, and pairing from the button.

## Repository

| Folder | Contents |
| --- | --- |
| [firmware/src/](firmware/src/) | The receiver: channel filter, LoRa decoder, hopping, pairing, servos and CRSF |
| [firmware/](firmware/) | ESP-SDR patch, pinned revision and image checksums |
| [release/](release/) | Ready-to-flash images |
| [tools/](tools/) | Build script |
| [tests/](tests/) | Tests that run on a computer against a simulated radio |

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
