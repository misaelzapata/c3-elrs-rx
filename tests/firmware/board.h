/* Stands in for the parts of the board that elrs_receiver.h uses, on a simulated clock. */
#pragma once
#include <inttypes.h>
#include <stdio.h>
#include "transmitter.h"

#define LONG_PAIRS       16384u
#define LONG_LOWER       lower_bank
#define LONG_UPPER       upper_bank
#define LOWER_END        15803u
#define UPPER_END        15605u
#define RECORDING        (LONG_PAIRS + UPPER_END)
#define CHANNEL_ZERO_MHZ 2396

/* Measured on an ESP32-C3 at 160 MHz. */
#define START_US          23000
#define TUNE_US           890
#define RECORD_US         2060
#define FILTER_US         .0766 /* for each sample */
#define DECODE_US         4510
#define DECODE_PART_US    2700
#define WHOLE_SAMPLES     2600
#define FIND_US           4570

typedef struct {
    unsigned lower_end, upper_start, upper_end;
    bool timeout;
    int64_t start_us;
} long_result_t;
typedef int wdt_hal_context_t;

static uint32_t lower_bank[LONG_PAIRS], upper_bank[LONG_PAIRS];
static radio_t radio;
static double now_us, noise;
static bool rx_ready;
static unsigned frequency_mhz;
static int tuned_channel = -1;

static unsigned outputs, wrong_values;
static double first_output_us;
static uint16_t expected_channels[ELRS_CHANNELS];
static uint8_t stored_uid[4];
static double press_button_us = INFINITY;

static int64_t esp_timer_get_time(void) {
    now_us += .3;
    return (int64_t)now_us;
}

static bool rx_recalibration_stale(void) { return false; }
static void prepare_rx(void) {
    now_us += START_US;
    rx_ready = true;
}
static void lo_move(unsigned mhz, int khz) {
    (void)khz;
    now_us += TUNE_US;
    tuned_channel = (int)mhz - CHANNEL_ZERO_MHZ;
}

static double gauss(void) {
    return sqrt(-2 * log(1 - drand48())) * cos(TWO_PI * drand48());
}
/* The board records I and minus Q, 10 bits each. */
static uint32_t sample_word(double re, double im) {
    const int i = (int)lrint(re + noise * gauss()), q = (int)lrint(-(im + noise * gauss()));
    return ((uint32_t)i & 1023) | ((uint32_t)q & 1023) << 10;
}
static unsigned hop_record(uint32_t when, long_result_t *r) {
    static double re[RECORDING], im[RECORDING];
    if (when > now_us) now_us = when;
    now_us += 2 * drand48();
    memset(re, 0, sizeof(re));
    memset(im, 0, sizeof(im));
    transmit(&radio, now_us, RECORDING, tuned_channel, re, im);
    for (unsigned i = 0; i < RECORDING; i++) {
        uint32_t *bank = i < LOWER_END ? lower_bank : upper_bank;
        bank[i % LONG_PAIRS] = sample_word(re[i], im[i]);
    }
    *r = (long_result_t){.lower_end = LOWER_END, .upper_start = LOWER_END, .upper_end = UPPER_END,
                         .start_us = (int64_t)now_us};
    now_us += RECORD_US;
    return RECORDING;
}

static bool burst_serial_waiting(void) { return false; }
static bool burst_serial_stop_requested(void) { return false; }
static size_t burst_serial_try_send(const void *data, size_t size) { return fwrite(data, 1, size, stdout); }
static void reply(const char *text) { fputs(text, stdout); }

static bool output_begin(void) { return true; }
static void output_end(void) {}
static void output_packet(const uint16_t us[ELRS_CHANNELS]) {
    if (!outputs++) first_output_us = now_us;
    for (unsigned i = 0; i < 9; i++) wrong_values += abs(us[i] - expected_channels[i]) > 9;
}
static void crsf_begin(void) {}
static void crsf_packet(const uint16_t us[ELRS_CHANNELS], unsigned quality) {
    (void)us;
    (void)quality;
}

static bool elrs_uid_load(uint8_t uid[4]) {
    memcpy(uid, stored_uid, 4);
    return true;
}
static bool elrs_uid_save(const uint8_t *uid) {
    memcpy(stored_uid, uid, 4);
    return true;
}
typedef enum { LED_OFF, LED_WAITING, LED_PAIRING, LED_RECEIVING } led_mode_t;
static void status_led_begin(void) {}
static void status_led_show(led_mode_t mode) { (void)mode; }
static void pair_button_begin(void) {}
static bool pair_button_pressed(void) {
    if (now_us < press_button_us) return false;
    press_button_us = INFINITY;
    return true;
}
static void vTaskDelay(unsigned ticks) { now_us += 1000 * ticks; }
static void esp_rom_delay_us(unsigned us) { now_us += us; }
static int esp_reset_reason(void) { return 1; }
#define MALLOC_CAP_INTERNAL 0
#define MALLOC_CAP_8BIT     0
#define heap_caps_malloc(size, capabilities) malloc(size)
#define heap_caps_free      free
#define rtc_clk_slow_freq_get_hz()        1000
#define wdt_hal_init(ctx, ...)             (void)(ctx)
#define wdt_hal_write_protect_disable(...) (void)0
#define wdt_hal_write_protect_enable(...)  (void)0
#define wdt_hal_config_stage(...)          (void)0
#define wdt_hal_enable(...)                (void)0
#define wdt_hal_disable(...)               (void)0
#define wdt_hal_feed(...)                  (void)0
