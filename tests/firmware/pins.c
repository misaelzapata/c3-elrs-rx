/* Exercises the pin assignment on this computer.
 * Usage:
 *   pins map        applies the lines on standard input to a default map, then checks and lists it
 *   pins signal     prints LEDC resolutions and duties for known channel values
 *   pins commands   runs the serial commands on standard input against an empty simulated flash
 * Output lines: OK, ERR <reason>, CHECK OK, CHECK <reason>, LIST <line>, or the board's replies. */
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "output_signal.h"
#include "pin_map.h"

/* The flash and system calls that pin_config.h uses. */
typedef int esp_err_t;
typedef int nvs_handle_t;
#define ESP_OK            0
#define ESP_FAIL          -1
#define NVS_READONLY      0
#define NVS_READWRITE     1
#define pdMS_TO_TICKS(ms) (ms)
static uint8_t flash[256];
static size_t flash_size; /* 0 while nothing is stored */
static esp_err_t nvs_open(const char *space, int mode, nvs_handle_t *nvs) {
    (void)space;
    *nvs = mode;
    return mode == NVS_READONLY && !flash_size ? ESP_FAIL : ESP_OK;
}
static esp_err_t nvs_get_blob(nvs_handle_t nvs, const char *key, void *out, size_t *size) {
    (void)nvs, (void)key;
    if (!flash_size || *size < flash_size) return ESP_FAIL;
    memcpy(out, flash, flash_size);
    *size = flash_size;
    return ESP_OK;
}
static esp_err_t nvs_set_blob(nvs_handle_t nvs, const char *key, const void *data, size_t size) {
    (void)nvs, (void)key;
    if (size > sizeof(flash)) return ESP_FAIL;
    memcpy(flash, data, size);
    flash_size = size;
    return ESP_OK;
}
static esp_err_t nvs_commit(nvs_handle_t nvs) { return (void)nvs, ESP_OK; }
static void nvs_close(nvs_handle_t nvs) { (void)nvs; }
static void vTaskDelay(unsigned ticks) { (void)ticks; }
static void esp_restart(void) {
    puts("RESTARTED");
    exit(0);
}
static void reply(const char *text) { fputs(text, stdout); }

#include "pin_config_under_test.h"

static bool read_line(char *line, size_t size) {
    if (!fgets(line, (int)size, stdin)) return false;
    line[strcspn(line, "\r\n")] = '\0';
    return true;
}

static void map_mode(void) {
    pin_map_t map = pin_map_default;
    char line[128], text[PIN_LINE];
    while (read_line(line, sizeof(line))) {
        const char *error = pin_map_apply(&map, line);
        if (error) printf("ERR %s\n", error);
        else puts("OK");
    }
    const char *error = pin_map_check(&map);
    printf("CHECK %s\n", error ? error : "OK");
    for (unsigned i = 0; i < pin_map_lines(&map); i++) {
        pin_map_line(&map, i, text);
        printf("LIST %s\n", text);
    }
}

static void signal_mode(void) {
    static const pin_output_t outputs[] = {{2, 1, PIN_SERVO, 50}, {2, 1, PIN_SERVO, 400},
                                           {2, 1, PIN_PWM, 1000}, {2, 1, PIN_PWM, 40000}};
    static const uint16_t values[] = {900, 988, 1500, 2012, 2100};
    for (unsigned i = 0; i < sizeof(outputs) / sizeof(outputs[0]); i++) {
        const unsigned bits = output_bits(outputs[i].hz);
        printf("%s %u bits %u", outputs[i].mode == PIN_SERVO ? "servo" : "pwm", outputs[i].hz, bits);
        for (unsigned v = 0; v < sizeof(values) / sizeof(values[0]); v++)
            printf(" %u", output_duty(&outputs[i], values[v], bits));
        putchar('\n');
    }
    printf("switch %d %d %d\n", output_on(1500), output_on(1601), output_on(2000));
    printf("failsafe %u %u %u\n", output_failsafe_us(1), output_failsafe_us(3), output_failsafe_us(12));
}

static void commands_mode(void) {
    char line[128];
    while (read_line(line, sizeof(line)))
        if (!pin_config_command(line)) puts("NOT MINE");
    const pin_map_t *active = pin_config();
    printf("ACTIVE %u outputs, LED %u\n", active->count, active->led);
}

int main(int argc, char **argv) {
    if (argc != 2) return 2;
    if (!strcmp(argv[1], "map")) map_mode();
    else if (!strcmp(argv[1], "signal")) signal_mode();
    else if (!strcmp(argv[1], "commands")) commands_mode();
    else return 2;
    return 0;
}
