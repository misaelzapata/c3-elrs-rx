/* What a channel output does with a channel value, in LEDC duty units. Portable C. */
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "pin_map.h"

#define OUTPUT_CLOCK_HZ 40000000u /* the crystal, which keeps PWM steady while radio work masks interrupts */
#define OUTPUT_MAX_BITS 14u

/* The finest duty resolution that the LEDC timer reaches at this frequency. */
unsigned output_bits(uint16_t hz);
/* Duty for a servo or PWM output, from a channel value in microseconds (988 to 2012). */
uint32_t output_duty(const pin_output_t *output, uint16_t us, unsigned bits);
/* Whether a switch output is on for a channel value. */
bool output_on(uint16_t us);
/* The value an output takes when packets stop: throttle low, every other channel centered. */
uint16_t output_failsafe_us(uint8_t channel);
