/* A simulated 250 Hz ExpressLRS radio in Wide mode, with telemetry 1:64. Times are in microseconds. */
#pragma once
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "elrs_link.h"

#define PACKET_US        4000.0
#define HOP_PACKETS      4
#define TELEMETRY_RATIO  64
#define SYNC_PACKETS     625 /* 2.5 s */
#define SYNC_CHANNEL     41
#define SYMBOL_US        (64 / .8125)
#define SYMBOLS          42.25
#define DATA_SYMBOLS_TX  22
#define SAMPLES_PER_US   16
#define AMPLITUDE        25
#define GHOST_CHANNELS   8
#define TWO_PI           6.283185307179586

static uint8_t link_uid[4] = {0x12, 0x34, 0x56, 0x79}; /* invented */
static const uint8_t radio_switches[7] = {0, 127, 64, 0, 0, 0, 0};
static const unsigned radio_sticks[4] = {512, 700, 0, 300};

typedef struct {
    uint8_t sequence[ELRS_HOPS];
    double origin_us, clock_rate;
    double quiet_from_us, quiet_to_us;
    double loss;  /* share of packets that never arrive */
    double ghost; /* share of packets also heard half the sampling rate, 8 channels, away */
    int64_t sent, sync_packet;
    unsigned sync_slot;
} radio_t;

/* Repeatable pseudo-random share for a packet, independent for each salt. */
static double packet_share(int64_t n, double salt) {
    return fmod((double)n * salt, 1);
}

static uint16_t checksum(const uint8_t d[8], unsigned slot) {
    unsigned crc = ((unsigned)link_uid[2] << 8 | link_uid[3]) ^ 3;
    for (unsigned i = 0; i < 7; i++) {
        crc ^= (i ? d[i] : (d[0] & 3u) | slot << 2) << 6;
        for (int bit = 0; bit < 8; bit++) crc = crc & 0x2000 ? crc << 1 ^ 0x2e57 : crc << 1;
        crc &= 0x3fff;
    }
    return (uint16_t)crc;
}

static bool finish_packet(uint8_t d[8], unsigned slot) {
    const uint16_t crc = checksum(d, slot);
    d[0] |= (uint8_t)(crc >> 8 << 2);
    d[7] = (uint8_t)crc;
    return true;
}

/* Packets must be made in order, because the time of a sync packet depends on the last one. */
static bool make_packet(radio_t *radio, int64_t n, uint8_t d[8]) {
    const unsigned nonce = (unsigned)(n & 255), slot = nonce % HOP_PACKETS;
    const unsigned index = (unsigned)(n / HOP_PACKETS % ELRS_HOPS);
    if (nonce % TELEMETRY_RATIO == 0) return false;
    memset(d, 0, 8);
    /* Like tx_main.cpp: on the sync channel, twice in each place of the hop. */
    if (n > radio->sync_packet + SYNC_PACKETS && radio->sequence[index] == SYNC_CHANNEL && radio->sync_slot / 2 <= slot) {
        radio->sync_packet = n;
        radio->sync_slot = (radio->sync_slot + 1) % (2 * HOP_PACKETS);
    }
    if (n == radio->sync_packet) {
        const uint8_t sync[6] = {2, (uint8_t)index, (uint8_t)nonce, 2 << 1, link_uid[1], link_uid[2]};
        memcpy(d, sync, sizeof(sync));
        return finish_packet(d, 0);
    }
    uint64_t bits = 0;
    for (int i = 0; i < 4; i++) bits |= (uint64_t)radio_sticks[i] << 10 * i;
    for (int i = 0; i < 5; i++) d[1 + i] = (uint8_t)(bits >> 8 * i);
    const unsigned turn = ((nonce & 7) + (nonce >> 3 & 1)) % 8;
    d[6] = (uint8_t)(0x80 | (turn < 7 ? radio_switches[turn] : 0));
    return finish_packet(d, slot + 1);
}

static void lora_symbols(const uint8_t d[8], unsigned symbols[DATA_SYMBOLS_TX]) {
    static const uint8_t codewords[16] = {0x00, 0xd1, 0x72, 0xa3, 0xb4, 0x65, 0xc6, 0x17,
                                          0xe8, 0x39, 0x9a, 0x4b, 0x5c, 0x8d, 0x2e, 0xff};
    static const uint8_t whitening[8] = {0xff, 0xfe, 0xfc, 0xf8, 0xf0, 0xe1, 0xc2, 0x85};
    uint8_t bits[6 * DATA_SYMBOLS_TX] = {0};
    for (unsigned k = 0; k < 16; k++) {
        const unsigned word = codewords[(d[k / 2] ^ whitening[k / 2]) >> (k & 1 ? 4 : 0) & 15];
        for (unsigned j = 0; j < 8; j++) bits[k + 16 * j] = word >> j & 1;
    }
    for (unsigned i = 0; i < DATA_SYMBOLS_TX; i++) {
        unsigned gray = 0;
        for (unsigned b = 0; b < 6; b++) gray |= (unsigned)bits[6 * i + b] << b;
        unsigned value = gray;
        while (gray >>= 1) value ^= gray;
        symbols[i] = (value + 1) % 64;
    }
}

/* Frequency of a packet `t` symbols after its start, from -0.5 to 0.5 of the bandwidth. */
static double chirp(double t, const unsigned symbols[DATA_SYMBOLS_TX]) {
    if (t >= 16 && t < 18.25) return .5 - (t - floor(t));
    const double u = t < 16 ? t : t - .25; /* the last downchirp is a quarter long */
    const unsigned s = (unsigned)u;
    const unsigned value = s < 14 ? 0 : s == 14 ? 8 : s == 15 ? 16 : s < 20 ? 1 : symbols[s - 20];
    return fmod(u - s + value / 64.0, 1) - .5;
}

/* Add a packet that starts at_us after the recording does, 4 MHz above its center and 20 kHz off. */
static void add_packet(double *re, double *im, unsigned count, double at_us, const uint8_t d[8]) {
    unsigned symbols[DATA_SYMBOLS_TX];
    lora_symbols(d, symbols);
    double phase = TWO_PI * drand48();
    for (unsigned i = 0; i < count; i++) {
        const double us = (double)i / SAMPLES_PER_US, t = (us - at_us) / SYMBOL_US;
        if (t < 0 || t >= SYMBOLS) continue;
        phase += TWO_PI * chirp(t, symbols) * .8125 / SAMPLES_PER_US;
        const double angle = (link_uid[3] & 1 ? phase : -phase) + TWO_PI * 4.02 * us;
        re[i] += AMPLITUDE * cos(angle);
        im[i] += AMPLITUDE * sin(angle);
    }
}

static bool is_heard(const radio_t *radio, int64_t n, double at_us, int tuned_channel) {
    const int distance = abs(radio->sequence[n / HOP_PACKETS % ELRS_HOPS] - tuned_channel);
    if (at_us > radio->quiet_from_us && at_us < radio->quiet_to_us) return false;
    if (packet_share(n, .6180339887) < radio->loss) return false;
    return !distance || (distance == GHOST_CHANNELS && packet_share(n, .7548776662) < radio->ghost);
}

/* A LiteRadio 3 sends the first packet after its telemetry slot 31 to 37 us late, and later when it is busy. */
static double lateness_us(int64_t n) {
    return n % TELEMETRY_RATIO == 1 ? 31 + 9 * packet_share(n, .3819660113) : 0;
}

/* Add what the radio sends on a channel to a recording. */
static void transmit(radio_t *radio, double begin_us, unsigned count, int tuned_channel, double *re, double *im) {
    const double period = PACKET_US * radio->clock_rate, end_us = begin_us + (double)count / SAMPLES_PER_US;
    uint8_t d[8];
    int64_t n = (int64_t)floor((begin_us - SYMBOLS * SYMBOL_US - 100 - radio->origin_us) / period);
    for (; radio->sent < n; radio->sent++) make_packet(radio, radio->sent, d);
    for (double at; (at = radio->origin_us + (double)n * period + lateness_us(n)) < end_us; n++)
        if (is_heard(radio, n, at, tuned_channel) && make_packet(radio, n, d))
            add_packet(re, im, count, at - begin_us, d);
}
