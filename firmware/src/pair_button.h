/* The pairing button, on the pin of the assignment (pin_map.h): BOOT by default. Included by elrs_receiver.h. */
#include "driver/gpio.h"

#define PAIR_PRESSED 3 /* checks in a row */

static bool pair_button_ours;

static void pair_button_begin(void) {
    const uint8_t pin = pin_config()->button;
    if (pair_button_ours || pin == PIN_NONE || !burst_gpio_claim(pin)) return;
    const gpio_config_t button = {.pin_bit_mask = 1ull << pin,
                                  .mode = GPIO_MODE_INPUT,
                                  .pull_up_en = GPIO_PULLUP_ENABLE};
    pair_button_ours = gpio_config(&button) == ESP_OK;
}
/* True once for each press. The pin is low while the button is pressed. */
static bool pair_button_pressed(void) {
    static uint8_t held;
    if (!pair_button_ours || gpio_get_level(pin_config()->button)) {
        held = 0;
        return false;
    }
    if (held <= PAIR_PRESSED) held++;
    return held == PAIR_PRESSED;
}
