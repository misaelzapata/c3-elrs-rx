/* The pin assignment kept in flash (NVS), and the commands that change it. Included by elrs_receiver.h.
 *
 *   PINS?          the saved assignment, as lines "PINS <line>" (pin_map.h), then "PINS END"
 *   PINS <line>    edit a draft, for example PINS ADD 2 1 servo 50. Replies OK or ERR <reason>
 *   PINS SAVE      check the draft and store it. Replies OK or ERR <reason>
 *   RESTART        restart the board, which then uses the saved assignment
 *
 * The board reads the assignment once, when it starts. The draft starts as the saved assignment, and
 * again after every PINS? and PINS SAVE. Without a valid saved assignment the defaults apply. */
#include "esp_system.h"
#include "nvs.h"
#include "pin_map.h"

#define PIN_NVS_SPACE   "pins"
#define PIN_NVS_KEY     "map"
#define PIN_NVS_VERSION 1u
#define PIN_RESTART_MS  100 /* lets the reply leave before the restart */

typedef struct {
    uint8_t version;
    pin_map_t map;
} pin_record_t;

static pin_map_t pin_active, pin_draft;
static bool pin_loaded;

static void pin_config_read(pin_map_t *map) {
    pin_record_t record;
    size_t size = sizeof(record);
    nvs_handle_t nvs;
    bool ok = nvs_open(PIN_NVS_SPACE, NVS_READONLY, &nvs) == ESP_OK;
    if (ok) {
        ok = nvs_get_blob(nvs, PIN_NVS_KEY, &record, &size) == ESP_OK && size == sizeof(record) &&
             record.version == PIN_NVS_VERSION && !pin_map_check(&record.map);
        nvs_close(nvs);
    }
    *map = ok ? record.map : pin_map_default;
}

static bool pin_config_write(const pin_map_t *map) {
    const pin_record_t record = {.version = PIN_NVS_VERSION, .map = *map};
    nvs_handle_t nvs;
    if (nvs_open(PIN_NVS_SPACE, NVS_READWRITE, &nvs) != ESP_OK) return false;
    esp_err_t e = nvs_set_blob(nvs, PIN_NVS_KEY, &record, sizeof(record));
    if (e == ESP_OK) e = nvs_commit(nvs);
    nvs_close(nvs);
    return e == ESP_OK;
}

/* The assignment in use since the board started. */
static const pin_map_t *pin_config(void) {
    if (!pin_loaded) {
        pin_config_read(&pin_active);
        pin_draft = pin_active;
        pin_loaded = true;
    }
    return &pin_active;
}

static void pin_config_list(void) {
    pin_map_t saved;
    pin_config_read(&saved);
    pin_draft = saved;
    char line[PIN_LINE], text[PIN_LINE + 8];
    for (unsigned i = 0; i < pin_map_lines(&saved); i++) {
        pin_map_line(&saved, i, line);
        snprintf(text, sizeof(text), "PINS %s\n", line);
        reply(text);
    }
    reply("PINS END\n");
}

static void pin_config_reply(const char *error) {
    char text[24];
    if (!error) reply("OK\n");
    else {
        snprintf(text, sizeof(text), "ERR %s\n", error);
        reply(text);
    }
}

static bool pin_config_command(const char *line) {
    if (!strcmp(line, "RESTART")) {
        reply("OK\n");
        vTaskDelay(pdMS_TO_TICKS(PIN_RESTART_MS));
        esp_restart();
    }
    if (strncmp(line, "PINS", 4)) return false;
    (void)pin_config();
    if (!strcmp(line, "PINS?")) {
        pin_config_list();
    } else if (!strcmp(line, "PINS SAVE")) {
        const char *error = pin_map_check(&pin_draft);
        if (!error && !pin_config_write(&pin_draft)) error = "nvs";
        pin_config_reply(error);
    } else if (!strncmp(line, "PINS ", 5)) {
        pin_config_reply(pin_map_apply(&pin_draft, line + 5));
    } else
        return false;
    return true;
}
