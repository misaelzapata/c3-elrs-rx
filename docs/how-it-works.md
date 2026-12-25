# How it works

An ExpressLRS receiver normally has a LoRa radio chip that listens for the transmitter. The ESP32-C3 has
none. Its Wi-Fi receiver can record raw samples of the 2.4 GHz band, and everything after that is
software: finding the LoRa packets, decoding them, following the frequency hopping and driving outputs.

[![An ESP32-C3 receiving a LiteRadio 3](demo.webp)](https://github.com/misaelzapata/ChiplessLRS/blob/main/esp32c3-reader/docs/demo.mp4)

*An ESP32-C3 records a BETAFPV LiteRadio 3 over the air. Here a computer decodes the recordings with the
[ChiplessLRS reader](https://github.com/misaelzapata/ChiplessLRS/tree/main/esp32c3-reader), which
draws the signal, the packets and the switches. This receiver does the same decoding on the board
itself, about 80 times a second. Dots hide what identifies the radio's link.*

## The signal path

```mermaid
flowchart LR
    radio["ExpressLRS radio<br/>2.4 GHz LoRa, 250 Hz"] -- over the air --> record["Record<br/>Wi-Fi receiver, raw I/Q"]
    record --> filter["Channel filter<br/>down to 2 MS/s"]
    filter --> decode["LoRa decoder<br/>SF6, 812.5 kHz"]
    decode --> check["Packet check<br/>checksum keyed to the radio"]
    check --> follow["Hop follower<br/>next channel and time"]
    follow -- retune --> record
    check --> outputs["Outputs<br/>servo, PWM, on/off"]
    check --> crsf["CRSF<br/>flight controller"]
    check --> led["Status LED"]
```

1. **Record.** The board tunes its Wi-Fi receiver at an exact time and records about 2 ms: either 16 MHz
   of the band, or one channel at 2 MS/s.
2. **Decode.** A C decoder finds the LoRa packets in the recording. ExpressLRS at 250 Hz uses spreading
   factor 6 and a bandwidth of 812.5 kHz.
3. **Check.** Every packet carries a checksum mixed with the radio's UID and with the packet's place in
   the hop. Only packets from the paired radio pass.
4. **Follow.** The radio changes channel every four packets and returns to its sync channel every
   1.28 seconds. The board has one core, so recording, decoding and retuning take about 10 ms: it
   receives the next packet it can still reach, about one in three, and corrects the drift between the
   two clocks with every one.
5. **Output.** Each packet updates the outputs, the CRSF stream and the status LED.

## What a packet contains

At 250 Hz, ExpressLRS sends 8 bytes in Wide switch mode:

| Bits | Contents |
| --- | --- |
| 2 | Packet type: sticks, sync or data |
| 6 + 8 | 14-bit checksum, mixed with the link's ID and the packet's place in the hop |
| 4 × 10 | Roll, pitch, throttle and yaw |
| 7 | One of the other switches, in turns |
| 1 | SA (AUX1), in every packet |

![Bits and bytes of each packet](packets.webp)

*Each color is one field of a packet, most significant bit first.*

Each switch after SA arrives twice in a cycle of 16 packets. The board starts its outputs once it has
heard AUX2 to AUX5, so none of them starts from a guess.

![SA, SB, SC and SD changing](switches.webp)

## Pairing by listening

The board does not need the binding phrase. It learns the radio's UID from the radio's own packets:

```mermaid
flowchart TD
    press["BOOT pressed, or ELRSPAIR"] --> wait["Wait on the sync channel<br/>until any packet is heard"]
    wait --> visit["Record every packet of the next visits<br/>to that channel, until one is a sync packet"]
    visit --> part["The sync packet gives part of the UID"]
    part --> narrow["Follow the hops where the remaining<br/>candidates go to different channels"]
    narrow -- more than one left --> narrow
    narrow -- one left --> store["Store the UID and start receiving"]
    visit -- nothing heard --> wait
```

The direction of the chirps is not known before pairing, so the board tries both. The tests run this
against a simulated radio with a random UID, with and without lost packets, and require the right UID
every time with no wrong output along the way.

## Outputs and failsafe

Each output follows one of the 12 channels:

| Type | Output |
| --- | --- |
| Servo | A pulse as long as the channel value, 988 to 2012 µs, at 50 to 400 Hz |
| PWM | A duty from 0% at 988 µs to 100% at 2012 µs, at 10 to 40,000 Hz |
| On/off | High while the channel is above the middle, 1600 µs |

Servo and PWM outputs come from the chip's LEDC peripheral, which keeps running while the receiver
masks interrupts to record. It has 6 channels and 4 timers, so up to 6 servo and PWM outputs with up to
4 different frequencies. On/off outputs have no such limit.

Outputs stay low until the first packet. One second after the last packet, outputs that follow the
throttle go to 988 µs, other servo and PWM outputs to the middle, on/off outputs turn off, and CRSF stops so the flight
controller applies its own failsafe.

In the [two-servo bench test](../README.md#two-servos-on-one-esp32-c3), the left three-position
switch on the LiteRadio 3 (SB, CH6) controlled GPIO 0. The right switch (SC, CH7) controlled
GPIO 1. Both outputs ran at 50 Hz, and each servo moved independently.
See the [pin assignments](../README.md#two-servo-setup).

## Limits

- Only 250 Hz links in Wide switch mode.
- The board receives about one packet in three and sends no telemetry back to the radio.
- CRSF has only been tested in software. Hardware tests were limited to the bench.
