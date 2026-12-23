/* Which GPIO does what: channel outputs, CRSF, the status LED and the pairing button. Portable C.
 *
 * A map is edited and listed one line at a time. Listing a map gives lines that rebuild it:
 *   CLEAR                        no outputs, and CRSF, LED and button unused
 *   DEFAULTS                     the layout of pin_map_default
 *   ADD <gpio> <channel> servo <hz>   pulses of the channel's 988 to 2012 us, 50 to 400 Hz
 *   ADD <gpio> <channel> pwm <hz>     duty from 0% at 988 us to 100% at 2012 us, 10 to 40000 Hz
 *   ADD <gpio> <channel> switch       high above the middle of the channel's range
 *   CRSF <gpio|->
 *   LED <gpio|-> <low|high>     "low" lights the LED when its pin is low
 *   BUTTON <gpio|->
 * Channels are numbered 1 to 12: roll, pitch, throttle, yaw, then AUX1 to AUX8. */
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define PIN_NONE      255
#define PIN_OUTPUTS   8
#define PIN_CHANNELS  12
#define PIN_PULSES    6  /* LEDC channels of the ESP32-C3 */
#define PIN_RATES     4  /* LEDC timers, one per frequency */
#define PIN_LINE      32 /* bytes, enough for the longest line and its terminator */

typedef enum { PIN_SERVO, PIN_PWM, PIN_SWITCH } pin_mode_t;

typedef struct {
    uint8_t gpio, channel; /* channel from 1 */
    uint8_t mode;          /* pin_mode_t */
    uint16_t hz;           /* 0 for a switch */
} pin_output_t;

typedef struct {
    uint8_t count;
    pin_output_t output[PIN_OUTPUTS];
    uint8_t crsf, led, button;
    bool led_active_low;
} pin_map_t;

extern const pin_map_t pin_map_default;

/* GPIO 0 to 10. ESP-SDR keeps the flash, USB and UART pins (11 to 21) for itself. */
bool pin_map_usable(unsigned gpio);
/* Applies one line. NULL on success, otherwise "args" or "full". */
const char *pin_map_apply(pin_map_t *map, const char *line);
/* NULL if the whole map can be used, otherwise "unusable", "duplicate", "pulses" or "rates". */
const char *pin_map_check(const pin_map_t *map);
/* Line `index` of the listing, for index from 0 to pin_map_lines(map) - 1. */
unsigned pin_map_lines(const pin_map_t *map);
void pin_map_line(const pin_map_t *map, unsigned index, char line[PIN_LINE]);
