/* Decodes simulated packets with random contents. Usage: decoder <noise>. Prints how many of the packets
 * were received when expected, how many were found without knowing when, and how many were wrong. */
#include <stdio.h>
#include "transmitter.h"
#include "lora_track.h"

#define PACKETS   40
#define RECORDING 32700
#define FROM_ALIGNMENT_US 1359 /* where the receiver starts to record a packet that it expects */

static uint32_t words[RECORDING];
static iq16_t channel[RECORDING / CHANNEL_DECIMATION];

static double gauss(void) {
    return sqrt(-2 * log(1 - drand48())) * cos(TWO_PI * drand48());
}
static unsigned record(const uint8_t d[8], double start_us, double noise, unsigned *peak) {
    static double re[RECORDING], im[RECORDING];
    memset(re, 0, sizeof(re));
    memset(im, 0, sizeof(im));
    add_packet(re, im, RECORDING, start_us, d);
    for (unsigned i = 0; i < RECORDING; i++) {
        const int a = (int)lrint(re[i] + noise * gauss()), b = (int)lrint(-(im[i] + noise * gauss()));
        words[i] = ((uint32_t)a & 1023) | ((uint32_t)b & 1023) << 10;
    }
    const iq_piece_t piece = {words, RECORDING};
    return channel_filter(&piece, 1, !(link_uid[3] & 1), channel, peak);
}

int main(int argc, char **argv) {
    if (argc != 2) return 1;
    unsigned received = 0, found = 0, wrong = 0;
    lora_track_init();
    for (unsigned k = 0; k < PACKETS; k++) {
        uint8_t d[8];
        for (unsigned i = 0; i < 8; i++) d[i] = (uint8_t)(256 * drand48());
        unsigned peak;
        lora_frame_t frame;
        unsigned count = record(d, -FROM_ALIGNMENT_US, atof(argv[1]), &peak);
        int32_t start = (int32_t)((-FROM_ALIGNMENT_US + 40 * drand48() - 20) * 2 * LORA_TIME_ONE);
        if (lora_receive(channel, count, peak, &start, &frame) && !frame.failed) {
            const bool right = !memcmp(frame.data, d, sizeof(d));
            received += right;
            wrong += !right;
        }
        const double at = -600 * drand48();
        count = record(d, at, atof(argv[1]), &peak);
        if (lora_find(channel, count, peak, &start)) {
            /* The 20 kHz frequency offset looks like 2 us of time. */
            const bool right = fabs(start / 2.0 / LORA_TIME_ONE - at) < 5;
            found += right;
            wrong += !right;
        }
    }
    printf("%u %u %u\n", received, found, wrong);
}
