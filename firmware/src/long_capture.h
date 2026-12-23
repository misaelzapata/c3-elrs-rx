/* Two-bank capture. The dump engine runs as a 16384-pair ring in the lower half of the reserved
 * block and is moved to the upper half before the ring wraps, then stopped before it reaches
 * the place where it entered that half.
 *
 * The CPU cannot read the block while the engine owns it, so both halves are marked first. The
 * lower half must end exactly where the upper half begins, otherwise samples were lost.
 *
 * LONG rate   ->  LONG <lower end> <upper start> <upper wrapped end> <switch index> <elapsed us>
 * LONGCAP rate -> the same line, then the pairs in time order as 8-bit I and Q. */
#include "esp_attr.h"
#include "esp_cpu.h"

#define LONG_LOWER   ((uint32_t *)0x3fca0000)
#define LONG_UPPER   ((uint32_t *)0x3fcb0000)
#define LONG_PAIRS   16384u
#define LONG_SWITCH  15800u /* leaves 36 us at 16 MS/s before the ring wraps */
#define LONG_STOP    15600u
#define LONG_MARK    0xa5c33c5au
#define LONG_CTRL    0x60033d5cu
#define LONG_INDEX   0x60033d60u
#define LONG_TIMEOUT (4000u * CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ)

typedef struct {
    unsigned lower_end, upper_start, upper_end, switch_index, cycles;
    bool timeout;
    int64_t start_us;
} long_result_t;

static void IRAM_ATTR long_run(unsigned rate, long_result_t *r) {
    const uint32_t rate_bits = rate == 1 ? 1u << 15 : rate == 6 ? 1u << 16 : 0;
    const uint32_t ctrl = rate_bits | LONG_PAIRS | 1u << 17;
    unsigned irq = portSET_INTERRUPT_MASK_FROM_ISR();
    const uint32_t owner = REG_READ(SRAM_OWNER_REG), lower = (owner & ~15u) | 2u, upper = lower | 8u;
    REG_WRITE(LONG_CTRL, 0);
    REG_WRITE(0x60033d90, (1u << 6) | (2u << 12) | (3u << 18));
    REG_WRITE(SRAM_OWNER_REG, lower);
    (void)REG_READ(SRAM_OWNER_REG);
    REG_WRITE(LONG_CTRL, ctrl | 1u << 18);
    REG_WRITE(LONG_CTRL, ctrl);
    const uint32_t begin = esp_cpu_get_cycle_count();
    REG_WRITE(LONG_CTRL, ctrl | 1u << 31);
    r->start_us = esp_timer_get_time();
    unsigned at, previous;
    r->timeout = false;
    do at = REG_READ(LONG_INDEX) & (LONG_PAIRS - 1);
    while (at < LONG_SWITCH && !(r->timeout = esp_cpu_get_cycle_count() - begin > LONG_TIMEOUT));
    REG_WRITE(SRAM_OWNER_REG, upper);
    r->switch_index = previous = at;
    bool wrapped = false;
    while (!r->timeout) {
        at = REG_READ(LONG_INDEX) & (LONG_PAIRS - 1);
        if (at < previous) wrapped = true;
        if (wrapped && at >= LONG_STOP) break;
        previous = at;
        r->timeout = esp_cpu_get_cycle_count() - begin > LONG_TIMEOUT;
    }
    REG_WRITE(LONG_CTRL, 0);
    r->cycles = esp_cpu_get_cycle_count() - begin;
    REG_WRITE(SRAM_OWNER_REG, owner);
    (void)REG_READ(SRAM_OWNER_REG);
    portCLEAR_INTERRUPT_MASK_FROM_ISR(irq);
}

static bool long_command(const char *line) {
    unsigned rate;
    char extra, text[96];
    const bool send = !strncmp(line, "LONGCAP ", 8);
    if (!send && strncmp(line, "LONG ", 5)) return false;
    if (sscanf(line + (send ? 8 : 5), "%u %c", &rate, &extra) != 1 || (rate != 0 && rate != 1 && rate != 6)) {
        reply("ERR args\n");
        return true;
    }
    prepare_rx();
    for (unsigned i = 0; i < 2 * LONG_PAIRS; i++) LONG_LOWER[i] = LONG_MARK;
    long_result_t r;
    rx_filter_apply();
    long_run(rate, &r);
    rx_filter_restore();
    r.lower_end = 0;
    while (r.lower_end < LONG_PAIRS && LONG_LOWER[r.lower_end] != LONG_MARK) r.lower_end++;
    r.upper_end = 0;
    while (r.upper_end < LONG_PAIRS && LONG_UPPER[r.upper_end] != LONG_MARK) r.upper_end++;
    r.upper_start = r.upper_end;
    while (r.upper_start < LONG_PAIRS && LONG_UPPER[r.upper_start] == LONG_MARK) r.upper_start++;
    snprintf(text, sizeof(text), "LONG %u %u %u %u %u %u\n", r.lower_end, r.upper_start, r.upper_end,
             r.switch_index, r.cycles / CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ, r.timeout);
    reply(text);
    if (!send || r.timeout) return true;
    uint8_t out[256];
    unsigned used = 0;
    const unsigned total = r.lower_end + LONG_PAIRS - r.upper_start + r.upper_end;
    for (unsigned i = 0; i < total; i++) {
        const unsigned u = i - r.lower_end + r.upper_start;
        const uint32_t w = i < r.lower_end ? LONG_LOWER[i] : LONG_UPPER[u % LONG_PAIRS];
        out[used++] = (uint8_t)(w >> 2);
        out[used++] = (uint8_t)(w >> 12);
        if (used == sizeof(out) || i + 1 == total) {
            if (!send_bytes(out, used)) return true;
            used = 0;
        }
    }
    return true;
}
