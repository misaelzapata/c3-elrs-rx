/* Channel outputs on GPIO, as the pin assignment says (pin_map.h): servo pulses, PWM or on/off.
 * Included by elrs_receiver.h. Servo and PWM outputs come from the LEDC peripheral, so recordings
 * with interrupts masked do not disturb them.
 *
 * Outputs stay low until the first packet. One second after the last one, and at the end of a run,
 * servo and PWM outputs take their failsafe value (output_signal.h) and switch outputs turn off.
 * A pin that a GPIO command already drives is left alone. */
#include "driver/gpio.h"
#include "driver/ledc.h"
#include "output_signal.h"

#define OUTPUT_TIMEOUT_US 1000000

typedef struct {
    bool ours;
    uint8_t ledc, bits;
} output_state_t;

static output_state_t output_state[PIN_OUTPUTS];
static bool output_ready, output_started;
static esp_timer_handle_t output_timer;
static portMUX_TYPE output_lock = portMUX_INITIALIZER_UNLOCKED;

/* Channel values in us, or the failsafe values when us is NULL. A zero value leaves an output as it is. */
static void output_write(const uint16_t *us) {
    const pin_map_t *map = pin_config();
    /* The failsafe timer may interrupt the receiver here, and the LEDC driver does not allow that. */
    portENTER_CRITICAL(&output_lock);
    for (unsigned i = 0; i < map->count; i++) {
        const pin_output_t *out = &map->output[i];
        const uint16_t value = us ? us[out->channel - 1] : output_failsafe_us(out->channel);
        if (!output_state[i].ours || !value) continue;
        if (out->mode == PIN_SWITCH) {
            gpio_set_level(out->gpio, us && output_on(value));
            continue;
        }
        const ledc_channel_t channel = (ledc_channel_t)output_state[i].ledc;
        ledc_set_duty(LEDC_LOW_SPEED_MODE, channel, output_duty(out, value, output_state[i].bits));
        ledc_update_duty(LEDC_LOW_SPEED_MODE, channel);
    }
    portEXIT_CRITICAL(&output_lock);
}

static void output_failsafe(void *arg) {
    (void)arg;
    if (output_started) output_write(NULL);
}

static void output_packet(const uint16_t us[ELRS_CHANNELS]) {
    output_started = true;
    output_write(us);
    if (esp_timer_restart(output_timer, OUTPUT_TIMEOUT_US) != ESP_OK)
        esp_timer_start_once(output_timer, OUTPUT_TIMEOUT_US);
}

static void output_end(void) {
    if (output_timer) esp_timer_stop(output_timer);
    output_failsafe(NULL);
}

/* One LEDC timer per frequency. pin_map_check keeps their number within PIN_RATES. */
static bool output_timer_for(uint16_t hz, uint16_t rates[PIN_RATES], unsigned *count, unsigned *timer) {
    for (*timer = 0; *timer < *count; (*timer)++)
        if (rates[*timer] == hz) return true;
    if (*count == PIN_RATES) return false;
    const ledc_timer_config_t config = {.speed_mode = LEDC_LOW_SPEED_MODE,
                                        .duty_resolution = (ledc_timer_bit_t)output_bits(hz),
                                        .timer_num = (ledc_timer_t)*count,
                                        .freq_hz = hz,
                                        .clk_cfg = LEDC_USE_XTAL_CLK};
    if (ledc_timer_config(&config) != ESP_OK) return false;
    rates[(*count)++] = hz;
    return true;
}

/* Sets up the outputs once. The assignment only changes with a restart. */
static bool output_begin(void) {
    if (output_ready) return true;
    const esp_timer_create_args_t args = {.callback = output_failsafe, .name = "failsafe"};
    if (!output_timer && esp_timer_create(&args, &output_timer) != ESP_OK) return false;
    const pin_map_t *map = pin_config();
    uint16_t rates[PIN_RATES];
    unsigned rate_count = 0, ledc = 0;
    for (unsigned i = 0; i < map->count; i++) {
        const pin_output_t *out = &map->output[i];
        output_state_t *state = &output_state[i];
        if (!burst_gpio_claim(out->gpio)) continue;
        if (out->mode == PIN_SWITCH) {
            const gpio_config_t config = {.pin_bit_mask = 1ull << out->gpio, .mode = GPIO_MODE_OUTPUT};
            state->ours = gpio_config(&config) == ESP_OK && gpio_set_level(out->gpio, 0) == ESP_OK;
            continue;
        }
        unsigned timer;
        if (!output_timer_for(out->hz, rates, &rate_count, &timer)) continue;
        const ledc_channel_config_t channel = {.gpio_num = out->gpio,
                                               .speed_mode = LEDC_LOW_SPEED_MODE,
                                               .channel = (ledc_channel_t)ledc,
                                               .timer_sel = (ledc_timer_t)timer};
        state->ledc = (uint8_t)ledc++;
        state->bits = (uint8_t)output_bits(out->hz);
        state->ours = ledc_channel_config(&channel) == ESP_OK;
    }
    output_ready = true;
    return true;
}
