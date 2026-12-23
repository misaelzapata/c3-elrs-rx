/* The BOOT button of the board, which starts pairing. Included by elrs_receiver.h. */
#include "driver/gpio.h"

#define PAIR_BUTTON  GPIO_NUM_9 /* low when pressed */
#define PAIR_PRESSED 3          /* checks in a row */

static void pair_button_begin(void) {
    const gpio_config_t button = {.pin_bit_mask = 1ull << PAIR_BUTTON,
                                  .mode = GPIO_MODE_INPUT,
                                  .pull_up_en = GPIO_PULLUP_ENABLE};
    gpio_config(&button);
}
/* True once for each press. */
static bool pair_button_pressed(void) {
    static uint8_t held;
    if (gpio_get_level(PAIR_BUTTON)) {
        held = 0;
        return false;
    }
    if (held <= PAIR_PRESSED) held++;
    return held == PAIR_PRESSED;
}
