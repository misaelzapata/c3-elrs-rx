#include "output_signal.h"

#define LOWEST_US   988u
#define HIGHEST_US  2012u
#define MIDDLE_US   1500u
#define THROTTLE    3u
#define SWITCH_ON_US 1600u /* above the middle position of a three-position switch */

static uint16_t clamp(uint16_t us) {
    return us < LOWEST_US ? LOWEST_US : us > HIGHEST_US ? HIGHEST_US : us;
}

unsigned output_bits(uint16_t hz) {
    unsigned bits = OUTPUT_MAX_BITS;
    while (bits > 1 && (uint64_t)hz << bits > OUTPUT_CLOCK_HZ) bits--;
    return bits;
}

uint32_t output_duty(const pin_output_t *output, uint16_t us, unsigned bits) {
    const uint64_t full = (uint64_t)1 << bits;
    us = clamp(us);
    if (output->mode == PIN_SERVO) /* the pulse lasts us microseconds of the period */
        return (uint32_t)(((uint64_t)us * output->hz * full + 500000) / 1000000);
    return (uint32_t)(((uint64_t)(us - LOWEST_US) * full + (HIGHEST_US - LOWEST_US) / 2) / (HIGHEST_US - LOWEST_US));
}

bool output_on(uint16_t us) {
    return us > SWITCH_ON_US;
}

uint16_t output_failsafe_us(uint8_t channel) {
    return channel == THROTTLE ? LOWEST_US : MIDDLE_US;
}
