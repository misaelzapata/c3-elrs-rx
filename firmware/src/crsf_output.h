/* CRSF output for a flight controller, 420000 baud, on the pin of the assignment (pin_map.h): GPIO10
 * by default, D10 of the Seeed Studio XIAO ESP32C3. Included by elrs_receiver.h. Frames stop when packets stop, and the flight controller then applies
 * its own failsafe. */
#include "crsf.h"
#include "driver/uart.h"

#define CRSF_PORT          UART_NUM_1
#define CRSF_LINK_EVERY_US 100000

static bool crsf_ready;
static int64_t crsf_link_at;

static void crsf_begin(void) {
    const uint8_t pin = pin_config()->crsf;
    if (crsf_ready || pin == PIN_NONE || !burst_gpio_claim(pin)) return;
    const uart_config_t config = {.baud_rate = CRSF_BAUD,
                                  .data_bits = UART_DATA_8_BITS,
                                  .parity = UART_PARITY_DISABLE,
                                  .stop_bits = UART_STOP_BITS_1,
                                  .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
                                  .source_clk = UART_SCLK_DEFAULT};
    crsf_ready = uart_driver_install(CRSF_PORT, 256, 0, 0, NULL, 0) == ESP_OK &&
                 uart_param_config(CRSF_PORT, &config) == ESP_OK &&
                 uart_set_pin(CRSF_PORT, pin, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE) == ESP_OK;
}
/* Both frames fit in the transmit buffer of the peripheral, so this does not wait. */
static void crsf_packet(const uint16_t us[ELRS_CHANNELS], unsigned quality) {
    uint8_t frame[CRSF_CHANNELS_BYTES];
    if (!crsf_ready) return;
    crsf_channels(us, ELRS_CHANNELS, frame);
    (void)uart_tx_chars(CRSF_PORT, (const char *)frame, CRSF_CHANNELS_BYTES);
    const int64_t now = esp_timer_get_time();
    if (now - crsf_link_at < CRSF_LINK_EVERY_US) return;
    crsf_link_at = now;
    crsf_link(quality, frame);
    (void)uart_tx_chars(CRSF_PORT, (const char *)frame, CRSF_LINK_BYTES);
}
