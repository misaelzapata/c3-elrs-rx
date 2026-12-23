/* See elrs_identify.h. */
#include "elrs_identify.h"
#include <string.h>

#define CHANNELS 80
#define GHOST    8 /* a strong signal is sometimes also heard this many channels away */

/* Logarithms of how likely a result is, in half nats, relative to the most likely case. */
#define HEARD_ON_GHOST  -3
#define HEARD_ELSEWHERE -10
#define MISSED_HERE     -3
#define MISSED_ON_GHOST -1
#define LEAD            24
#define IN_PLAY         6 /* candidates this close to the best one choose the next channel */

bool elrs_identify_sync(const uint8_t data[8], bool odd, uint8_t uid[4]) {
    if ((data[0] & 3) != 2 || data[1] >= ELRS_HOPS || data[1] % CHANNELS) return false;
    const unsigned low = elrs_key(data, 0) ^ ELRS_OTA_VERSION;
    if ((low >> 8 & 0x3f) != (data[5] & 0x3fu) || (low & 1) != odd) return false;
    uid[0] = 0;
    uid[1] = data[4];
    uid[2] = data[5];
    uid[3] = (uint8_t)low;
    return true;
}

void elrs_identify_start(elrs_identify_t *id, const uint8_t uid[4]) {
    memset(id, 0, sizeof(*id));
    memcpy(id->uid, uid, sizeof(id->uid));
    for (unsigned k = 0; k < IDENTIFY_CANDIDATES; k++) {
        const uint8_t candidate[4] = {(uint8_t)k, uid[1], uid[2], uid[3]};
        elrs_hop_sequence(candidate, id->sequence[k]);
    }
}

static unsigned best(const elrs_identify_t *id) {
    unsigned k = 0;
    for (unsigned i = 1; i < IDENTIFY_CANDIDATES; i++)
        if (id->score[i] > id->score[k]) k = i;
    return k;
}

uint8_t elrs_identify_channel(const elrs_identify_t *id, uint8_t hop) {
    const int limit = id->score[best(id)] - IN_PLAY;
    uint8_t votes[CHANNELS] = {0}, channel = id->sequence[best(id)][hop];
    for (unsigned i = 0; i < IDENTIFY_CANDIDATES; i++)
        if (id->score[i] >= limit) votes[id->sequence[i][hop]]++;
    for (unsigned c = 0; c < CHANNELS; c++)
        if (votes[c] > votes[channel]) channel = (uint8_t)c;
    return channel;
}

void elrs_identify_result(elrs_identify_t *id, uint8_t hop, uint8_t channel, bool heard) {
    for (unsigned i = 0; i < IDENTIFY_CANDIDATES; i++) {
        const int distance = id->sequence[i][hop] - channel;
        const bool ghost = distance == GHOST || distance == -GHOST;
        if (heard)
            id->score[i] += !distance ? 0 : ghost ? HEARD_ON_GHOST : HEARD_ELSEWHERE;
        else
            id->score[i] += !distance ? MISSED_HERE : ghost ? MISSED_ON_GHOST : 0;
    }
}

bool elrs_identify_done(elrs_identify_t *id) {
    const unsigned k = best(id);
    for (unsigned i = 0; i < IDENTIFY_CANDIDATES; i++)
        if (i != k && id->score[i] > id->score[k] - LEAD) return false;
    id->uid[0] = (uint8_t)k;
    return true;
}
