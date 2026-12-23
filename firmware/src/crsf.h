/* CRSF frames, the serial protocol between ExpressLRS receivers and flight controllers. Portable C. */
#pragma once
#include <stdint.h>

#define CRSF_BAUD           420000
#define CRSF_CHANNELS_BYTES 26
#define CRSF_LINK_BYTES     14

/* us holds pulse lengths of 988 to 2012 us. Channels after count are sent centered. */
void crsf_channels(const uint16_t *us, unsigned count, uint8_t frame[CRSF_CHANNELS_BYTES]);
/* quality is the share of packets received, in percent. */
void crsf_link(unsigned quality, uint8_t frame[CRSF_LINK_BYTES]);
