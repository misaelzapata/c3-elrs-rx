/* Works out the UID of a link from one sync packet and from where later packets are heard. Portable C.
 *
 * A sync packet carries bytes 3 and 4 of the binding UID, and its checksum gives byte 5. Byte 2 only
 * affects the hop sequence, and its highest bit affects nothing, which leaves 128 sequences. */
#pragma once
#include "elrs_link.h"

#define IDENTIFY_CANDIDATES 128u

typedef struct {
    uint8_t uid[4];
    int16_t score[IDENTIFY_CANDIDATES];
    uint8_t sequence[IDENTIFY_CANDIDATES][ELRS_HOPS];
} elrs_identify_t;

/* Take bytes 3 to 5 from a packet. False when it is not a consistent sync packet of a link whose UID
 * has the given parity. */
bool elrs_identify_sync(const uint8_t data[8], bool odd, uint8_t uid[4]);
void elrs_identify_start(elrs_identify_t *id, const uint8_t uid[4]);
/* The channel to listen on in a hop to learn the most. */
uint8_t elrs_identify_channel(const elrs_identify_t *id, uint8_t hop);
void elrs_identify_result(elrs_identify_t *id, uint8_t hop, uint8_t channel, bool heard);
/* Completes uid and returns true once a single sequence explains what was heard. */
bool elrs_identify_done(elrs_identify_t *id);
