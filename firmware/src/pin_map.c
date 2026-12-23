#include "pin_map.h"

#include <stdio.h>
#include <string.h>

#define PIN_LAST_USABLE 10

/* The Seeed Studio XIAO ESP32C3 layout, and the blue LED that many small C3 boards have on GPIO8. */
const pin_map_t pin_map_default = {
    .count = 6,
    .output = {{2, 1, PIN_SERVO, 50}, {3, 2, PIN_SERVO, 50}, {4, 3, PIN_SERVO, 50},
               {5, 4, PIN_SERVO, 50}, {6, 5, PIN_SERVO, 50}, {7, 6, PIN_SERVO, 50}},
    .crsf = 10, .led = 8, .button = 9, .led_active_low = true};

static const char *const mode_names[] = {"servo", "pwm", "switch"};

bool pin_map_usable(unsigned gpio) {
    return gpio <= PIN_LAST_USABLE;
}

/* Parsing advances `at` past a token and the single space after it, or to the end of the line. */
static bool token(const char **at, const char *word) {
    const size_t size = strlen(word);
    if (strncmp(*at, word, size) || ((*at)[size] != ' ' && (*at)[size])) return false;
    *at += size + ((*at)[size] == ' ');
    return true;
}

/* A decimal number of at most `digits` digits, without a sign or leading zeros. */
static bool number(const char **at, unsigned digits, unsigned *value) {
    const char *s = *at;
    unsigned n = 0, count = 0;
    while (*s >= '0' && *s <= '9' && count <= digits) n = n * 10 + (unsigned)(*s++ - '0'), count++;
    if (!count || count > digits || (count > 1 && **at == '0') || (*s != ' ' && *s)) return false;
    *value = n;
    *at = s + (*s == ' ');
    return true;
}

/* A GPIO number, or "-" for unused. */
static bool pin(const char **at, uint8_t *gpio) {
    unsigned n;
    if (token(at, "-")) {
        *gpio = PIN_NONE;
        return true;
    }
    if (!number(at, 2, &n)) return false;
    *gpio = (uint8_t)n;
    return true;
}

static const char *add(pin_map_t *map, const char *at) {
    pin_output_t out = {0};
    unsigned channel, hz = 0;
    if (!pin(&at, &out.gpio) || out.gpio == PIN_NONE || !number(&at, 2, &channel) || !channel ||
        channel > PIN_CHANNELS)
        return "args";
    out.channel = (uint8_t)channel;
    if (token(&at, "servo")) {
        out.mode = PIN_SERVO;
        if (!number(&at, 3, &hz) || hz < 50 || hz > 400) return "args";
    } else if (token(&at, "pwm")) {
        out.mode = PIN_PWM;
        if (!number(&at, 5, &hz) || hz < 10 || hz > 40000) return "args";
    } else if (token(&at, "switch"))
        out.mode = PIN_SWITCH;
    else
        return "args";
    if (*at) return "args";
    if (map->count == PIN_OUTPUTS) return "full";
    out.hz = (uint16_t)hz;
    map->output[map->count++] = out;
    return NULL;
}

/* Single spaces between tokens, none at either end. */
static bool tidy(const char *line) {
    const size_t size = strlen(line);
    return size && line[0] != ' ' && line[size - 1] != ' ' && !strstr(line, "  ");
}

const char *pin_map_apply(pin_map_t *map, const char *line) {
    const char *at = line;
    uint8_t gpio;
    if (!tidy(line)) return "args";
    if (!strcmp(line, "CLEAR")) {
        *map = (pin_map_t){.crsf = PIN_NONE, .led = PIN_NONE, .button = PIN_NONE, .led_active_low = true};
    } else if (!strcmp(line, "DEFAULTS")) {
        *map = pin_map_default;
    } else if (token(&at, "ADD")) {
        return add(map, at);
    } else if (token(&at, "CRSF")) {
        if (!pin(&at, &gpio) || *at) return "args";
        map->crsf = gpio;
    } else if (token(&at, "LED")) {
        bool low;
        if (!pin(&at, &gpio)) return "args";
        if (token(&at, "low")) low = true;
        else if (token(&at, "high")) low = false;
        else return "args";
        if (*at) return "args";
        map->led = gpio;
        map->led_active_low = low;
    } else if (token(&at, "BUTTON")) {
        if (!pin(&at, &gpio) || *at) return "args";
        map->button = gpio;
    } else
        return "args";
    return NULL;
}

const char *pin_map_check(const pin_map_t *map) {
    uint8_t pins[PIN_OUTPUTS + 3];
    uint16_t rates[PIN_RATES];
    unsigned count = 0, pulses = 0, rate_count = 0;
    if (map->count > PIN_OUTPUTS) return "args";
    for (unsigned i = 0; i < map->count; i++) {
        const pin_output_t *out = &map->output[i];
        if (out->channel < 1 || out->channel > PIN_CHANNELS || out->mode > PIN_SWITCH) return "args";
        pins[count++] = out->gpio;
        if (out->mode == PIN_SWITCH) continue;
        pulses++;
        unsigned r = 0;
        while (r < rate_count && rates[r] != out->hz) r++;
        if (r == rate_count) {
            if (rate_count == PIN_RATES) return "rates";
            rates[rate_count++] = out->hz;
        }
    }
    if (pulses > PIN_PULSES) return "pulses";
    pins[count++] = map->crsf;
    pins[count++] = map->led;
    pins[count++] = map->button;
    uint32_t used = 0;
    for (unsigned i = 0; i < count; i++) {
        if (pins[i] == PIN_NONE) continue;
        if (!pin_map_usable(pins[i])) return "unusable";
        if (used & 1u << pins[i]) return "duplicate";
        used |= 1u << pins[i];
    }
    return NULL;
}

unsigned pin_map_lines(const pin_map_t *map) {
    return 1u + map->count + 3u;
}

static void gpio_text(uint8_t gpio, char text[4]) {
    if (gpio == PIN_NONE) strcpy(text, "-");
    else snprintf(text, 4, "%u", gpio);
}

void pin_map_line(const pin_map_t *map, unsigned index, char line[PIN_LINE]) {
    char gpio[4];
    if (index == 0) {
        strcpy(line, "CLEAR");
    } else if (index <= map->count) {
        const pin_output_t *out = &map->output[index - 1];
        const char *mode = out->mode <= PIN_SWITCH ? mode_names[out->mode] : "?";
        if (out->mode == PIN_SWITCH)
            snprintf(line, PIN_LINE, "ADD %u %u %s", out->gpio, out->channel, mode);
        else
            snprintf(line, PIN_LINE, "ADD %u %u %s %u", out->gpio, out->channel, mode, out->hz);
    } else if (index == map->count + 1u) {
        gpio_text(map->crsf, gpio);
        snprintf(line, PIN_LINE, "CRSF %s", gpio);
    } else if (index == map->count + 2u) {
        gpio_text(map->led, gpio);
        snprintf(line, PIN_LINE, "LED %s %s", gpio, map->led_active_low ? "low" : "high");
    } else {
        gpio_text(map->button, gpio);
        snprintf(line, PIN_LINE, "BUTTON %s", gpio);
    }
}
