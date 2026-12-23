/* The status LED, on the pin of the assignment (pin_map.h). Included by elrs_receiver.h.
 *   slow blink   no radio paired yet: press the button to pair
 *   fast blink   pairing
 *   on           packets arriving
 *   off          looking for the paired radio, or not running */
#include "driver/gpio.h"

#define LED_SLOW_US      500000
#define LED_FAST_US      100000

typedef enum { LED_OFF, LED_WAITING, LED_PAIRING, LED_RECEIVING } led_mode_t;

static bool led_ours;

static void status_led_show(led_mode_t mode) {
    if (!led_ours) return;
    const int64_t t = esp_timer_get_time();
    const bool on = mode == LED_RECEIVING || (mode == LED_PAIRING && t / LED_FAST_US % 2) ||
                    (mode == LED_WAITING && t / LED_SLOW_US % 2);
    gpio_set_level(pin_config()->led, on != pin_config()->led_active_low);
}

static void status_led_begin(void) {
    const uint8_t pin = pin_config()->led;
    if (led_ours || pin == PIN_NONE || !burst_gpio_claim(pin)) return;
    const gpio_config_t config = {.pin_bit_mask = 1ull << pin, .mode = GPIO_MODE_OUTPUT};
    led_ours = gpio_config(&config) == ESP_OK;
    status_led_show(LED_OFF);
}
