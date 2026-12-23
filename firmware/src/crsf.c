#include "crsf.h"

#include <string.h>

#define FLIGHT_CONTROLLER 0xc8
#define TYPE_LINK         0x14
#define TYPE_CHANNELS     0x16
#define CHANNELS          16
#define CHANNEL_BITS      11
#define CENTER            992

/* Address, length of the rest, type, payload, checksum of type and payload. */
static void finish(uint8_t *frame, uint8_t type, unsigned bytes) {
    uint8_t crc = 0;
    frame[0] = FLIGHT_CONTROLLER;
    frame[1] = (uint8_t)(bytes - 2);
    frame[2] = type;
    for (unsigned i = 2; i < bytes - 1; i++) {
        crc ^= frame[i];
        for (unsigned bit = 0; bit < 8; bit++) crc = (uint8_t)(crc & 0x80 ? crc << 1 ^ 0xd5 : crc << 1);
    }
    frame[bytes - 1] = crc;
}

void crsf_channels(const uint16_t *us, unsigned count, uint8_t frame[CRSF_CHANNELS_BYTES]) {
    memset(frame, 0, CRSF_CHANNELS_BYTES);
    for (unsigned i = 0; i < CHANNELS; i++) {
        /* 988 to 2012 us is 172 to 1811. */
        const unsigned value = i < count ? ((us[i] - 988u) * 1639 + 512) / 1024 + 172 : CENTER;
        for (unsigned bit = 0; bit < CHANNEL_BITS; bit++) {
            const unsigned place = i * CHANNEL_BITS + bit;
            frame[3 + place / 8] |= (uint8_t)((value >> bit & 1) << place % 8);
        }
    }
    finish(frame, TYPE_CHANNELS, CRSF_CHANNELS_BYTES);
}

void crsf_link(unsigned quality, uint8_t frame[CRSF_LINK_BYTES]) {
    memset(frame, 0, CRSF_LINK_BYTES);
    frame[5] = (uint8_t)quality; /* the signal strengths before it are not measured */
    finish(frame, TYPE_LINK, CRSF_LINK_BYTES);
}
