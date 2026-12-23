/* Runs the receiver's own code against a simulated radio. A paired board runs for 20 seconds, and the
 * radio is off the air from second 9 to 12.
 * Usage: simulation <seed> <loss> <ghost> <paired>. A board that is not paired with the radio has another UID
 * stored, and its button is pressed after a second. The last line is
 * SIM <outputs> <first output s> <wrong values> <whether the stored UID is the radio's>. */
#include "board.h"
#include "lora_track.h"

static unsigned timed_filter(const iq_piece_t *pieces, unsigned count, bool mirror, iq16_t *out, unsigned *peak) {
    for (unsigned i = 0; i < count; i++) now_us += pieces[i].count * FILTER_US;
    return channel_filter(pieces, count, mirror, out, peak);
}
static bool timed_receive(const iq16_t *x, unsigned count, unsigned peak, int32_t *start, lora_frame_t *frame) {
    now_us += count > WHOLE_SAMPLES ? DECODE_US : DECODE_PART_US;
    return lora_receive(x, count, peak, start, frame);
}
static bool timed_find(const iq16_t *x, unsigned count, unsigned peak, int32_t *start) {
    now_us += FIND_US;
    return lora_find(x, count, peak, start);
}
#define channel_filter timed_filter
#define lora_receive   timed_receive
#define lora_find      timed_find
#include "receiver_under_test.h"

int main(int argc, char **argv) {
    if (argc != 5) return 1;
    const bool paired = atoi(argv[4]);
    srand48(atoi(argv[1]) * 7919L);
    for (int i = 0; i < 50; i++) drand48();
    noise = 6;
    for (unsigned i = 0; i < 4; i++) link_uid[i] = (uint8_t)(256 * drand48());
    for (unsigned i = 0; i < 4; i++) stored_uid[i] = paired ? link_uid[i] : (uint8_t)(256 * drand48());
    if (!paired) press_button_us = 1e6;
    radio = (radio_t){.origin_us = -1.7e6 - 4e6 * drand48(), .clock_rate = 1 - 40e-6, .quiet_from_us = paired ? 9e6 : INFINITY,
                      .quiet_to_us = 12e6, .loss = atof(argv[2]), .ghost = atof(argv[3]),
                      .sync_packet = -1000, .sync_slot = (unsigned)(8 * drand48())};
    elrs_hop_sequence(link_uid, radio.sequence);

    radio_t rehearsal = radio;
    uint8_t d[8];
    for (int64_t n = 0; n < 256; n++)
        if (make_packet(&rehearsal, n, d) && (d[0] & 3) == 0)
            elrs_channels(d, (uint8_t)n, TELEMETRY_RATIO, false, expected_channels);

    const char *error = rx_run(stored_uid, paired ? 20 : 60);
    if (error) puts(error);
    /* The highest bit of the UID cannot be learned, and has no effect. */
    const bool learned = !((stored_uid[0] ^ link_uid[0]) & 0x7f) && !memcmp(stored_uid + 1, link_uid + 1, 3);
    printf("SIM %u %.1f %u %d\n", outputs, first_output_us / 1e6, wrong_values, learned);
}
