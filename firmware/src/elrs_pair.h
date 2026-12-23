/* Pairs with the radio that is on, without its binding phrase: press the BOOT button, or send ELRSPAIR.
 * Included by elrs_receiver.h.
 *
 *   1. Wait on the sync channel until a packet is heard. It tells when the radio visits that channel,
 *      because it returns every 80 hops.
 *   2. Record every packet of those visits until one is a sync packet (elrs_identify.h).
 *   3. Listen in the following hops where the remaining sequences differ, until only one is left. */
#include "elrs_identify.h"

#define PAIR_VISIT_PACKETS (80 * (int)RX_HOP_PACKETS)
#define PAIR_VISITS        8  /* a sync packet comes every two or three */
#define PAIR_EMPTY_VISITS  2  /* in a row: what was heard first was not on the sync channel */
#define PAIR_HOPS          400
#define PAIR_DRIFT         (70 * RX_TIME_ONE) /* two crystals may differ this much after a visit */

/* Find any packet on the sync channel. The direction of its chirps is not known yet. */
static bool pair_glimpse(elrs_rx_t *rx) {
    int64_t next_us = 0;
    while (rx_active(rx)) {
        rx_record_t record;
        int32_t start;
        rx->mirror = !rx->mirror;
        if (!rx_record(rx, ELRS_SYNC_CHANNEL, next_us, RX_WHOLE, NULL, &record)) continue;
        next_us = record.start_us + RX_SEARCH_STEP_US;
        if (!lora_find(record.samples, record.count, record.peak, &start)) continue;
        rx->packet = record.start_us * RX_TIME_ONE + start;
        return true;
    }
    return false;
}

typedef struct {
    int64_t time;
    uint8_t data[LORA_BYTES];
    bool valid;
} pair_packet_t;

/* Decode without a checksum, somewhat before or after the expected time too. */
static void pair_decode(const rx_record_t *record, pair_packet_t *packet) {
    static const int32_t offsets[] = {0, PAIR_DRIFT, -PAIR_DRIFT};
    const int64_t expected = packet->time;
    packet->valid = false;
    for (unsigned i = 0; i < 3 && !packet->valid; i++) {
        lora_frame_t frame;
        int32_t start = (int32_t)(expected - record->start_us * RX_TIME_ONE) + offsets[i];
        packet->valid = lora_receive(record->samples, record->count, record->peak, &start, &frame) && !frame.failed;
        packet->time = record->start_us * RX_TIME_ONE + start;
        memcpy(packet->data, frame.data, LORA_BYTES);
    }
}

/* The place in the hop of the first packet, from -3 to 3, for which two of them have the same key. */
static bool pair_place(const pair_packet_t packets[RX_HOP_PACKETS], int *place) {
    for (int first = 1 - (int)RX_HOP_PACKETS; first < (int)RX_HOP_PACKETS; first++) {
        unsigned keys[RX_HOP_PACKETS], count = 0;
        for (int i = 0; i < (int)RX_HOP_PACKETS; i++) {
            const int at = first + i;
            if (!packets[i].valid || (packets[i].data[0] & 3) || at < 0 || at >= (int)RX_HOP_PACKETS) continue;
            keys[count++] = elrs_key(packets[i].data, (unsigned)at + 1);
        }
        for (unsigned i = 1; i < count; i++)
            if (keys[i] == keys[i - 1]) {
                *place = first;
                return true;
            }
    }
    return false;
}

/* Record the four packets from rx->packet on, which must be the first one recorded. */
static void pair_visit(elrs_rx_t *rx, pair_packet_t packets[RX_HOP_PACKETS]) {
    rx_record_t records[RX_HOP_PACKETS];
    for (unsigned i = 0; i < RX_HOP_PACKETS; i++) {
        packets[i].time = rx->packet + (int64_t)i * RX_PACKET_TIME;
        packets[i].valid = rx_record(rx, ELRS_SYNC_CHANNEL, packets[i].time / RX_TIME_ONE + RX_LISTEN_US,
                                     RX_SWEEP_PAIRS, rx->sweep[i], &records[i]);
    }
    for (unsigned i = 0; i < RX_HOP_PACKETS; i++)
        if (packets[i].valid) pair_decode(&records[i], &packets[i]);
}

/* Visit the sync channel with the radio until it sends a sync packet there. */
static bool pair_sync(elrs_rx_t *rx) {
    pair_packet_t packets[RX_HOP_PACKETS];
    int64_t first = rx->packet; /* the first packet of a hop, once that is known */
    bool aligned = false;
    unsigned empty = 0;
    rx->pace = 0;
    for (unsigned visit = 1; visit <= PAIR_VISITS; visit++) {
        first += PAIR_VISIT_PACKETS * (int64_t)(RX_PACKET_TIME + rx->pace);
        /* Until the place of the first packet is known, look at the packets before and after in turns. */
        rx->packet = first - (!aligned && visit % 2 ? (int64_t)(RX_HOP_PACKETS - 1) * RX_PACKET_TIME : 0);
        while (rx->packet / RX_TIME_ONE > esp_timer_get_time() + RX_SEARCH_STEP_US) {
            if (!rx_active(rx)) return false;
            esp_rom_delay_us(1000);
        }
        pair_visit(rx, packets);
        int64_t late = INT64_MAX;
        for (unsigned i = 0; i < RX_HOP_PACKETS; i++) {
            if (!packets[i].valid) continue;
            /* A packet after a telemetry slot is late, so the earliest one tells the time. */
            const int64_t change = packets[i].time - (rx->packet + (int64_t)i * RX_PACKET_TIME);
            if (change < late) late = change;
            if (!elrs_identify_sync(packets[i].data, !rx->mirror, rx->uid)) continue;
            rx->packet = packets[i].time;
            rx_adopt(rx, packets[i].data);
            return true;
        }
        if (late == INT64_MAX) {
            if (++empty == PAIR_EMPTY_VISITS) return false;
            continue;
        }
        empty = 0;
        first += late;
        rx->pace += (int32_t)(late / PAIR_VISIT_PACKETS);
        int place;
        if (!aligned && pair_place(packets, &place)) {
            first = rx->packet + late - (int64_t)place * RX_PACKET_TIME;
            aligned = true;
        }
    }
    return false;
}

/* Listen where the remaining sequences differ. */
static bool pair_sequence(elrs_rx_t *rx) {
    elrs_identify_t *id = heap_caps_malloc(sizeof(*id), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (!id) return false;
    elrs_identify_start(id, rx->uid);
    bool done = false;
    for (unsigned hops = 0; hops < PAIR_HOPS && !done && rx_active(rx); hops++) {
        const uint8_t hop = rx->index;
        uint8_t channel;
        do {
            rx_advance(rx);
            channel = elrs_identify_channel(id, rx->index);
        } while (rx->index == hop || !rx_reachable(rx, channel));
        lora_frame_t frame;
        const int64_t expected = rx->packet;
        const int slot = rx_packet(rx, channel, &frame);
        const bool heard = slot - 1 == rx->counter % (int)RX_HOP_PACKETS;
        rx->packet = heard ? rx_clock(rx, expected, rx->packet) : expected;
        elrs_identify_result(id, rx->index, channel, heard);
        done = elrs_identify_done(id);
    }
    memcpy(rx->uid, id->uid, sizeof(rx->uid));
    heap_caps_free(id);
    return done;
}

/* Find a radio and store its UID. The run can follow it from there. */
static bool rx_pair(elrs_rx_t *rx) {
    rx_send(rx, "PAIR\n");
    while (pair_glimpse(rx)) {
        if (!pair_sync(rx) || !pair_sequence(rx)) continue;
        elrs_hop_sequence(rx->uid, rx->sequence);
        elrs_uid_save(rx->uid);
        rx_send(rx, "PAIRED\n");
        return true;
    }
    return false;
}
