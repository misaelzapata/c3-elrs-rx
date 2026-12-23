/* ELRSRX: a standalone ExpressLRS 3.x receiver for 250 Hz links. Included by receiver.c.
 *
 *   ELRSRX <seconds>    follow the transmitter whose UID is stored (elrs_uid.h)
 *   ELRSPAIR <seconds>  learn and store the UID of the transmitter that is on, then follow it (elrs_pair.h)
 *
 * The board has one core, so it records part of a packet, decodes it and moves to the next channel,
 * which takes about 10 ms. It then receives the next packet it can still reach, about one in three.
 *
 * Any packet on the sync channel gives the time and the place within a hop, but three places in the
 * sequence use that channel, so each is tried on the following hops. The packet counter, which tells
 * which switch a packet carries, comes with a sync packet. The outputs start once every switch has
 * been heard. Replies, one line each:
 *   BOOT <esp_reset_reason_t>, at the start of a run
 *   PAIR when pairing begins, also with the BOOT button, and PAIRED when the UID is stored
 *   LOCK <ms since the search began>
 *   P <time us> <counter or -1> <hop index> <roll> <pitch> <throttle> <yaw> <AUX1> ... <AUX5> <data>
 *   RXEND <tried> <received> <recordings failed> <locks> <longest cycle us>
 *
 * It also runs by itself after power-up and whenever USB has been quiet for ten seconds, and without a
 * stored UID it waits for the button. Any input then goes to the command parser and ends the run. */
#include "esp_system.h"
#include "elrs_link.h"
#include "elrs_uid.h"
#include "elrs_identify.h"
#include "lora_track.h"
#include "pin_config.h"
#include "pair_button.h"
#include "channel_output.h"
#include "crsf_output.h"
#include "status_led.h"
#include "esp_heap_caps.h"
#include "hal/wdt_hal.h"
#include "soc/rtc.h"

#define RX_TIME_ONE     512 /* units per microsecond, the same as in lora_track.h */
#define RX_PACKET_TIME  (4000 * RX_TIME_ONE)
#define RX_HOP_PACKETS  4u
#define RX_LISTEN_US    1359 /* from the start of a packet to the recording: 17.25 symbols */
#define RX_SEARCH_US    550  /* from the start of a packet to a recording that holds its preamble and enough data */
/* Two recordings per hop at different phases of the 4 ms packet period. The step must not divide the
 * 1.28 s between visits to the sync channel, or every visit would repeat the same phases. */
#define RX_SEARCH_STEP_US 10300
#define RX_GLIMPSE_US   4000000
#define RX_PREPARE_US   100
#define RX_TUNE_US      950
#define RX_LOST_US      1500000
#define RX_CLOCK_STEP   (4 * RX_TIME_ONE)
#define RX_PACE_STEPS   32
#define RX_PACE_LIMIT   (RX_PACKET_TIME / 10000) /* 100 ppm */
#define RX_PLACE_ROUNDS 4u
#define RX_CONFIRM_TRIES 5u
#define RX_CONFIRM_HITS  3u
/* The ADC also shows a strong signal half its sampling rate away, which is 8 channels. */
#define RX_GHOST        8
#define RX_PLACES       (3 * ELRS_HOPS / 80)
#define RX_POOR_QUALITY (RX_QUALITY_STEP * 255u / 5) /* a wrong place still catches about 5 % of the packets */
#define RX_CENTER_MHZ   2440u
#define RX_FIRST_MHZ    2396u /* channel n is tuned to 2396.4 + n MHz, 4 MHz below its center */
#define RX_HUNG_MS      2000u
#define RX_QUEUE        512u /* a few readings: a longer queue would only make them old */
#define RX_SWITCHES     4u /* AUX2 to AUX5 */
#define RX_SWITCH_US    150000 /* go out of the way to hear a switch again after this long */
#define RX_LOOK_AHEAD   4u
/* Recordings of a sweep: the first 16 of 24 symbols, which can be recorded and filtered in 4 ms. */
#define RX_SWEEP_PAIRS   20480u
#define RX_WHOLE         (2 * LONG_PAIRS)
#define RX_SWEEP_SAMPLES (RX_SWEEP_PAIRS / CHANNEL_DECIMATION)
#define RX_QUALITY_STEP 16u

#define RX_LED_US       300000 /* the status LED stays on this long after a packet */

typedef struct {
    bool pairing;     /* asked for */
    bool pairing_now; /* under way */
    bool mirror, automatic, counter_known, hybrid;
    uint8_t uid[4], sequence[ELRS_HOPS], counter, index;
    int32_t pace; /* what the transmitter's crystal adds to RX_PACKET_TIME */
    unsigned denominator, tried, received, failed, locks, longest_us, quality;
    int tuned;                 /* channel, or -1 */
    int64_t packet;            /* start of the packet with this counter, in RX_TIME_ONE */
    int64_t end_us, search_us, output_us;
    int64_t switch_heard_us[RX_SWITCHES]; /* 0 for never */
    uint16_t channels[ELRS_CHANNELS];
    iq16_t (*sweep)[RX_SWEEP_SAMPLES]; /* one recording for each packet of a hop */
    char queue[RX_QUEUE];
    unsigned head, tail;
    wdt_hal_context_t watchdog;
} elrs_rx_t;

static elrs_rx_t elrs_rx;

static void rx_send(elrs_rx_t *rx, const char *text) {
    const unsigned size = strlen(text);
    if (RX_QUEUE - (rx->head - rx->tail) < size) return; /* the host is not reading */
    for (unsigned i = 0; i < size; i++) rx->queue[rx->head++ % RX_QUEUE] = text[i];
}
static void rx_pump(elrs_rx_t *rx) {
    const unsigned at = rx->tail % RX_QUEUE;
    unsigned size = rx->head - rx->tail;
    if (size > RX_QUEUE - at) size = RX_QUEUE - at;
    if (size > 63) size = 63; /* a full USB packet would need an empty one after it */
    if (size) rx->tail += burst_serial_try_send(rx->queue + at, size);
}

static void rx_watchdog(elrs_rx_t *rx, bool on) {
    wdt_hal_init(&rx->watchdog, WDT_RWDT, 0, false);
    wdt_hal_write_protect_disable(&rx->watchdog);
    if (on) {
        wdt_hal_config_stage(&rx->watchdog, WDT_STAGE0, rtc_clk_slow_freq_get_hz() / 1000 * RX_HUNG_MS,
                             WDT_STAGE_ACTION_RESET_SYSTEM);
        wdt_hal_enable(&rx->watchdog);
    } else
        wdt_hal_disable(&rx->watchdog);
    wdt_hal_write_protect_enable(&rx->watchdog);
}
/* Also tells whether to go on: not when the run is over, nor when pairing is asked for. */
static bool rx_active(elrs_rx_t *rx) {
    wdt_hal_write_protect_disable(&rx->watchdog);
    wdt_hal_feed(&rx->watchdog);
    wdt_hal_write_protect_enable(&rx->watchdog);
    rx_pump(rx);
    if (pair_button_pressed()) rx->pairing = true;
    const int64_t now = esp_timer_get_time();
    status_led_show(rx->pairing_now ? LED_PAIRING : now - rx->output_us < RX_LED_US ? LED_RECEIVING : LED_OFF);
    if (rx->pairing || now >= rx->end_us) return false;
    return !(rx->automatic ? burst_serial_waiting() : burst_serial_stop_requested());
}

static void rx_tune(elrs_rx_t *rx, unsigned channel) {
    if (rx_recalibration_stale() || !rx_ready) {
        frequency_mhz = RX_CENTER_MHZ;
        rx_ready = false;
        prepare_rx();
        rx->tuned = -1;
    }
    if (rx->tuned == (int)channel) return;
    rx->tuned = (int)channel;
    lo_move(RX_FIRST_MHZ + channel, 400);
}

typedef struct {
    const iq16_t *samples;
    unsigned count, peak;
    int64_t start_us;
} rx_record_t;

/* Record a channel at a time in microseconds, or now if that has passed, and keep the first pairs.
 * Without a place for the samples they stay in the recording memory. */
static bool rx_record(elrs_rx_t *rx, unsigned channel, int64_t when_us, unsigned limit, iq16_t *out, rx_record_t *record) {
    long_result_t r;
    /* A reading is longer than one USB packet, so several have to leave in each cycle. */
    rx_pump(rx);
    rx_tune(rx, channel);
    rx_pump(rx);
    const unsigned pairs = hop_record((uint32_t)when_us, &r);
    rx_pump(rx);
    if (!pairs) {
        rx->failed++;
        return false;
    }
    const iq_piece_t pieces[] = {{LONG_LOWER, r.lower_end},
                                 {LONG_UPPER + r.lower_end, LONG_PAIRS - r.lower_end},
                                 {LONG_UPPER, limit - LONG_PAIRS < r.upper_end ? limit - LONG_PAIRS : r.upper_end}};
    if (!out) out = (iq16_t *)LONG_LOWER;
    record->samples = out;
    record->start_us = r.start_us;
    record->count = channel_filter(pieces, 3, rx->mirror, out, &record->peak);
    rx_pump(rx);
    return true;
}

/* Decode the packet expected at *packet and correct that time. Returns what elrs_check does, or -1. */
static int rx_decode(const elrs_rx_t *rx, const rx_record_t *record, int64_t *packet, lora_frame_t *frame) {
    int32_t start = (int32_t)(*packet - record->start_us * RX_TIME_ONE);
    if (!lora_receive(record->samples, record->count, record->peak, &start, frame) || frame->failed) return -1;
    const int slot = elrs_check(frame->data, rx->uid, RX_HOP_PACKETS);
    if (slot >= 0) *packet = record->start_us * RX_TIME_ONE + start;
    return slot;
}
/* The first packet after a telemetry slot comes some 35 us late, and the decoder accepts 39 us. Following it
 * would leave the next ones out of reach, so one packet moves the clock only a little. */
static int64_t rx_clock(elrs_rx_t *rx, int64_t expected, int64_t heard) {
    int64_t change = heard - expected;
    if (change > RX_CLOCK_STEP) change = RX_CLOCK_STEP;
    if (change < -RX_CLOCK_STEP) change = -RX_CLOCK_STEP;
    rx->pace += (int32_t)change / RX_PACE_STEPS;
    if (rx->pace > RX_PACE_LIMIT) rx->pace = RX_PACE_LIMIT;
    if (rx->pace < -RX_PACE_LIMIT) rx->pace = -RX_PACE_LIMIT;
    return expected + change;
}
/* Record and decode the packet expected at rx->packet. */
static int rx_packet(elrs_rx_t *rx, unsigned channel, lora_frame_t *frame) {
    rx_record_t record;
    if (!rx_record(rx, channel, rx->packet / RX_TIME_ONE + RX_LISTEN_US, RX_WHOLE, NULL, &record)) return -1;
    return rx_decode(rx, &record, &rx->packet, frame);
}

static bool rx_reachable(const elrs_rx_t *rx, unsigned channel) {
    const int64_t ready = esp_timer_get_time() + RX_PREPARE_US + (rx->tuned == (int)channel ? 0 : RX_TUNE_US);
    return rx->packet / RX_TIME_ONE + RX_LISTEN_US >= ready;
}
static void rx_advance(elrs_rx_t *rx) {
    rx->packet += RX_PACKET_TIME + rx->pace;
    if (++rx->counter % RX_HOP_PACKETS == 0) rx->index = (rx->index + 1) % ELRS_HOPS;
}

/* The transmitter leaves these packets out for the receiver to answer, which this one never does. */
static bool rx_silent(const elrs_rx_t *rx) {
    return rx->counter_known && rx->denominator > 1 && rx->counter % rx->denominator == 0;
}

/* A sync packet tells the counter, the place in the sequence and how the switches are sent. */
static void rx_adopt(elrs_rx_t *rx, const uint8_t *d) {
    const unsigned ratio = d[3] >> 1 & 7; /* 0 off, 1 is 1:128, 7 is 1:2 */
    rx->denominator = ratio ? 1u << (8 - ratio) : 1;
    rx->hybrid = d[3] & 1;
    rx->index = d[1];
    rx->counter = d[2];
    rx->counter_known = true;
}
/* Only for a valid sync packet of this link. */
static bool rx_sync(elrs_rx_t *rx, const uint8_t *d) {
    if ((d[0] & 3) != 2 || d[4] != rx->uid[1] || d[5] != rx->uid[2] || d[1] >= ELRS_HOPS ||
        rx->sequence[d[1]] != ELRS_SYNC_CHANNEL)
        return false;
    rx_adopt(rx, d);
    return true;
}

/* Wait on the sync channel for a packet that tells its place in the hop. */
static bool rx_find_hop(elrs_rx_t *rx) {
    int64_t next_us = 0, glimpse_us = -RX_GLIMPSE_US, glimpse = 0;
    while (rx_active(rx)) {
        /* Once a packet has been seen, its period tells when to record the next ones. */
        if (esp_timer_get_time() - glimpse_us < RX_GLIMPSE_US) {
            rx->packet = glimpse;
            const int64_t ready = esp_timer_get_time() + RX_PREPARE_US;
            while (rx->packet / RX_TIME_ONE + RX_SEARCH_US < ready) rx->packet += RX_PACKET_TIME;
            next_us = rx->packet / RX_TIME_ONE + RX_SEARCH_US;
        }
        rx_record_t record;
        int32_t start;
        lora_frame_t frame;
        if (!rx_record(rx, ELRS_SYNC_CHANNEL, next_us, RX_WHOLE, NULL, &record)) continue;
        next_us = record.start_us + RX_SEARCH_STEP_US;
        if (!lora_find(record.samples, record.count, record.peak, &start)) continue;
        rx->packet = record.start_us * RX_TIME_ONE + start;
        int slot = rx_decode(rx, &record, &rx->packet, &frame);
        const int64_t seen = glimpse = rx->packet;
        glimpse_us = record.start_us;
        for (unsigned later = 1; slot < 0 && later < RX_HOP_PACKETS; later++) {
            rx->packet = seen + (int64_t)later * RX_PACKET_TIME;
            if (rx_reachable(rx, ELRS_SYNC_CHANNEL)) slot = rx_packet(rx, ELRS_SYNC_CHANNEL, &frame);
        }
        if (slot > 0) {
            rx->counter = (uint8_t)(slot - 1);
            return true;
        }
        if (slot == 0 && rx_sync(rx, frame.data)) return true;
    }
    return false;
}
/* Whether a packet is heard at `slot` of a later hop, if the search began at `place` of the sequence. */
static bool rx_heard_from(elrs_rx_t *rx, unsigned place, unsigned slot) {
    const uint8_t hop = rx->index;
    do rx_advance(rx);
    while (rx->index == hop || rx->counter % RX_HOP_PACKETS != slot ||
           !rx_reachable(rx, rx->sequence[(place + rx->index) % ELRS_HOPS]));
    lora_frame_t frame;
    return rx_packet(rx, rx->sequence[(place + rx->index) % ELRS_HOPS], &frame) - 1 == (int)slot;
}
/* The sync channel, and each of its ghosts, appears several times in the sequence. Try what each place
 * predicts for later hops. One packet is not enough: with a strong signal, a wrong place is right about
 * once in twenty. */
static bool rx_find_place(elrs_rx_t *rx) {
    static const int8_t offsets[] = {0, -RX_GHOST, RX_GHOST};
    uint8_t places[RX_PLACES];
    unsigned count = 0;
    if (rx->counter_known) return true;
    for (unsigned k = 0; k < sizeof(offsets); k++)
        for (unsigned i = 0; i < ELRS_HOPS && count < RX_PLACES; i++)
            if (rx->sequence[i] == ELRS_SYNC_CHANNEL + offsets[k]) places[count++] = (uint8_t)i;
    rx->index = 0; /* hops since the packet that was found */
    for (unsigned tries = 0; tries < RX_PLACE_ROUNDS * count && rx_active(rx); tries++) {
        const unsigned place = places[tries % count], slot = tries / count % RX_HOP_PACKETS;
        if (!rx_heard_from(rx, place, slot)) continue;
        unsigned hits = 0;
        for (unsigned k = 1; k <= RX_CONFIRM_TRIES && hits < RX_CONFIRM_HITS; k++)
            hits += rx_heard_from(rx, place, (slot + k) % RX_HOP_PACKETS);
        if (hits < RX_CONFIRM_HITS) continue;
        rx->index = (uint8_t)((place + rx->index) % ELRS_HOPS);
        return true;
    }
    return false;
}

/* Which switch a packet carries in Wide mode. 0 is AUX2. */
static unsigned rx_turn(uint8_t counter) {
    return ((counter & 7u) + (counter >> 3 & 1u)) % 8;
}
static bool rx_all_heard(const elrs_rx_t *rx) {
    for (unsigned i = 0; i < RX_SWITCHES; i++)
        if (!rx->switch_heard_us[i]) return false;
    return true;
}

static bool rx_on_sync_hop(const elrs_rx_t *rx, unsigned hops_ahead) {
    return rx->sequence[(rx->index + hops_ahead) % ELRS_HOPS] == ELRS_SYNC_CHANNEL;
}
/* While the counter is unknown, leave enough time to be on the sync channel for the whole hop. */
static bool rx_before_sweep(const elrs_rx_t *rx) {
    return !rx->counter_known && rx_on_sync_hop(rx, 1) && rx->counter % RX_HOP_PACKETS >= 2;
}

/* Move to the next packet that can be received. One with a switch that is due may be worth a wait. */
static void rx_next(elrs_rx_t *rx) {
    do rx_advance(rx);
    while (!rx_reachable(rx, rx->sequence[rx->index]) || rx_silent(rx) || rx_before_sweep(rx));
    if (!rx->counter_known || rx->hybrid) return;
    const int64_t packet = rx->packet, due = esp_timer_get_time() - RX_SWITCH_US;
    const uint8_t counter = rx->counter, index = rx->index;
    for (unsigned i = 0; i < RX_LOOK_AHEAD; i++, rx_advance(rx)) {
        const unsigned turn = rx_turn(rx->counter);
        if (turn < RX_SWITCHES && rx->switch_heard_us[turn] < due && !rx_silent(rx)) return;
    }
    rx->packet = packet;
    rx->counter = counter;
    rx->index = index;
}

static void rx_output(elrs_rx_t *rx, const uint8_t *d) {
    uint16_t now[ELRS_CHANNELS];
    memcpy(now, rx->channels, sizeof(now));
    elrs_channels(d, rx->counter, rx->denominator, rx->hybrid, now);
    memcpy(rx->channels, now, (rx->counter_known ? ELRS_CHANNELS : 5) * sizeof(now[0]));
    const unsigned turn = rx->hybrid ? d[6] >> 3 & 7u : rx_turn(rx->counter);
    if (rx->counter_known && turn < RX_SWITCHES) rx->switch_heard_us[turn] = esp_timer_get_time();
    rx->output_us = esp_timer_get_time();
    if (rx_all_heard(rx)) {
        output_packet(rx->channels);
        crsf_packet(rx->channels, rx->quality * 100 / (RX_QUALITY_STEP * 255));
    }
    char line[128];
    int size = snprintf(line, sizeof(line), "P %" PRId64 " %d %u", rx->packet / RX_TIME_ONE,
                        rx->counter_known ? rx->counter : -1, rx->index);
    for (unsigned i = 0; i < 9; i++) size += snprintf(line + size, sizeof(line) - size, " %u", rx->channels[i]);
    size += snprintf(line + size, sizeof(line) - size, " ");
    /* Without the first and last bytes, whose checksum identifies the link. */
    for (unsigned i = 1; i < LORA_BYTES - 1; i++) size += snprintf(line + size, sizeof(line) - size, "%02x", d[i]);
    snprintf(line + size, sizeof(line) - size, "\n");
    rx_send(rx, line);
}

typedef enum { RX_NOTHING, RX_STICKS, RX_SYNC } rx_kind_t;

/* Does a decoded packet belong where it was expected? Then output it or learn from it. */
static rx_kind_t rx_accept(elrs_rx_t *rx, int slot, const uint8_t *d) {
    const unsigned place = rx->counter % RX_HOP_PACKETS;
    if (slot > 0) { /* stick packets are keyed with their place in the hop */
        if ((unsigned)slot - 1 != place) return RX_NOTHING;
        rx_output(rx, d);
        return RX_STICKS;
    }
    if (slot < 0 || (d[0] & 3) != 2 || d[1] != rx->index) return RX_NOTHING;
    if (rx->counter_known ? d[2] != rx->counter : d[2] % RX_HOP_PACKETS != place) return RX_NOTHING;
    return rx_sync(rx, d) ? RX_SYNC : RX_NOTHING;
}

/* Record every packet of a hop on the sync channel before decoding any, so that a sync packet among them
 * is not missed. Returns whether any packet was valid. */
static bool rx_sweep(elrs_rx_t *rx) {
    struct {
        rx_record_t record;
        int64_t packet;
        uint8_t counter;
    } kept[RX_HOP_PACKETS];
    unsigned count = 0;
    bool any = false;
    const uint8_t index = rx->index;
    for (;; rx_advance(rx)) {
        if (rx_reachable(rx, ELRS_SYNC_CHANNEL) &&
            rx_record(rx, ELRS_SYNC_CHANNEL, rx->packet / RX_TIME_ONE + RX_LISTEN_US, RX_SWEEP_PAIRS, rx->sweep[count],
                      &kept[count].record)) {
            kept[count].packet = rx->packet;
            kept[count++].counter = rx->counter;
        }
        if (rx->counter % RX_HOP_PACKETS == RX_HOP_PACKETS - 1) break;
    }
    uint8_t last = rx->counter;
    for (unsigned i = 0; i < count; i++) {
        lora_frame_t frame;
        rx->tried++;
        const int64_t expected = kept[i].packet;
        const int slot = rx_decode(rx, &kept[i].record, &kept[i].packet, &frame);
        kept[i].packet = rx_clock(rx, expected, kept[i].packet);
        const uint8_t behind = (uint8_t)(last - kept[i].counter);
        rx->counter = (uint8_t)(last - behind);
        rx->packet = kept[i].packet;
        rx->index = index;
        const rx_kind_t kind = rx_accept(rx, slot, frame.data);
        if (kind != RX_NOTHING) {
            any = true;
            rx->received++;
        }
        if (kind == RX_SYNC) { /* renumber the packets still to be decoded */
            const uint8_t change = (uint8_t)(rx->counter - kept[i].counter);
            for (unsigned k = i; k < count; k++) kept[k].counter += change;
            last += change;
        }
        rx->packet += (int64_t)behind * (RX_PACKET_TIME + rx->pace);
        rx->counter = last;
    }
    return any;
}

/* Receive until the transmitter is lost. Returns false when the run is over. */
static bool rx_follow(elrs_rx_t *rx) {
    int64_t heard = esp_timer_get_time(), cycle = heard;
    rx->quality = RX_QUALITY_STEP * 255u;
    while (heard + RX_LOST_US > esp_timer_get_time()) {
        if (!rx_active(rx)) return false;
        rx_next(rx);
        bool good;
        if (!rx->counter_known && rx->sweep && rx_on_sync_hop(rx, 0))
            good = rx_sweep(rx);
        else {
            lora_frame_t frame;
            rx->tried++;
            const int64_t expected = rx->packet;
            const int slot = rx_packet(rx, rx->sequence[rx->index], &frame);
            rx->packet = rx_clock(rx, expected, rx->packet);
            good = rx_accept(rx, slot, frame.data) != RX_NOTHING;
            rx->received += good;
        }
        const int64_t now = esp_timer_get_time();
        if (now - cycle > rx->longest_us) rx->longest_us = (unsigned)(now - cycle);
        cycle = now;
        rx->quality = rx->quality - rx->quality / RX_QUALITY_STEP + (good ? 255u : 0u);
        if (good && rx->quality >= RX_POOR_QUALITY) heard = now;
    }
    return true;
}

#include "elrs_pair.h"

static void rx_set_uid(elrs_rx_t *rx, const uint8_t uid[4]) {
    memcpy(rx->uid, uid, sizeof(rx->uid));
    elrs_hop_sequence(uid, rx->sequence);
    rx->mirror = !(uid[3] & 1); /* the parity of the UID chooses the direction of the chirps */
}
static bool rx_find(elrs_rx_t *rx) {
    return rx_find_hop(rx) && rx_find_place(rx);
}
/* Zero seconds is an automatic run. Without a UID it begins by pairing. Returns an error reply, or NULL. */
static const char *rx_run(const uint8_t *uid, unsigned seconds) {
    elrs_rx_t *rx = &elrs_rx;
    if (!output_begin()) return "ERR outputs\n";
    crsf_begin();
    pair_button_begin();
    status_led_begin();
    memset(rx, 0, sizeof(*rx));
    if (uid) rx_set_uid(rx, uid);
    rx->pairing = !uid;
    rx->automatic = !seconds;
    rx->end_us = seconds ? esp_timer_get_time() + (int64_t)seconds * 1000000 : INT64_MAX;
    rx->tuned = -1;
    lora_track_init();
    rx->sweep = heap_caps_malloc(RX_HOP_PACKETS * sizeof(*rx->sweep), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    rx_watchdog(rx, true);
    char boot[16];
    snprintf(boot, sizeof(boot), "BOOT %u\n", (unsigned)esp_reset_reason());
    rx_send(rx, boot);
    const unsigned old_mhz = frequency_mhz;
    rx_ready = false;
    for (;;) {
        rx->counter_known = false;
        memset(rx->switch_heard_us, 0, sizeof(rx->switch_heard_us));
        rx->denominator = 1;
        rx->search_us = esp_timer_get_time();
        const bool pairing = rx->pairing;
        rx->pairing = false;
        rx->pairing_now = pairing;
        const bool found = pairing ? rx_pair(rx) : rx_find(rx);
        rx->pairing_now = false;
        if (!found) {
            if (!rx_active(rx) && !rx->pairing) break;
            continue;
        }
        char line[40];
        snprintf(line, sizeof(line), "LOCK %u\n", (unsigned)((esp_timer_get_time() - rx->search_us) / 1000));
        rx_send(rx, line);
        rx->locks++;
        if (!rx_follow(rx) && !rx->pairing) break;
    }
    output_end();
    status_led_show(LED_OFF);
    rx_watchdog(rx, false);
    heap_caps_free(rx->sweep);
    if (!rx->automatic) {
        const int64_t deadline = esp_timer_get_time() + 500000;
        while (rx->head != rx->tail && esp_timer_get_time() < deadline) rx_pump(rx);
        char line[96];
        snprintf(line, sizeof(line), "RXEND %u %u %u %u %u\n", rx->tried, rx->received, rx->failed, rx->locks,
                 rx->longest_us);
        reply(line);
    }
    memset(rx->uid, 0, sizeof(rx->uid));
    memset(rx->sequence, 0, sizeof(rx->sequence));
    frequency_mhz = old_mhz;
    rx_ready = false;
    prepare_rx();
    return NULL;
}

static bool elrs_receiver_command(const char *line) {
    unsigned seconds;
    char extra;
    uint8_t uid[4];
    const bool pair = !strncmp(line, "ELRSPAIR ", 9);
    if (!pair && strncmp(line, "ELRSRX ", 7)) return false;
    const char *error;
    if (sscanf(strchr(line, ' '), "%u %c", &seconds, &extra) != 1 || seconds < 1 || seconds > 3600)
        error = "ERR args\n";
    else if (!pair && !elrs_uid_load(uid))
        error = "ERR uid\n";
    else
        error = rx_run(pair ? NULL : uid, seconds);
    if (error) reply(error);
    memset(uid, 0, sizeof(uid));
    return true;
}

static void elrs_receiver_autostart(void) {
    uint8_t uid[4];
    pair_button_begin();
    status_led_begin();
    if (elrs_uid_load(uid))
        (void)rx_run(uid, 0);
    else {
        while (!burst_serial_waiting()) {
            status_led_show(LED_WAITING);
            if (pair_button_pressed()) {
                (void)rx_run(NULL, 0);
                break;
            }
            vTaskDelay(1);
        }
        status_led_show(LED_OFF);
    }
    memset(uid, 0, sizeof(uid));
}
