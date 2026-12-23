/* Timed captures for following a frequency-hopping transmitter.
 *
 * HOPWIDE mhz when          -> HOPWIDE <start us> <pairs>, then 16 MS/s pairs as 8-bit I and Q
 * HOP mhz offset_tenths when -> HOP <start us> <pairs>, then one channel at 2 MS/s in the same format
 *
 * "when" is the low 32 bits of esp_timer time, or 0 to start at once. offset_tenths is the channel
 * centre relative to mhz, in units of 0.1 MHz. Needs long_capture.h. */
#define HOP_DECIMATION 8u
#define HOP_PHASES     160 /* 16 MS/s over 0.1 MHz */
#define HOP_MARK_FROM  15400u
#define HOP_SETTLE_US  250
#define HOP_MAX_WAIT_US 100000

static int8_t hop_cos[HOP_PHASES];
/* The results replace samples that were already read: output i/4 never catches up with input i. */
static int32_t *const hop_sum = (int32_t *)LONG_LOWER;
static int8_t *const hop_out = (int8_t *)LONG_LOWER;

/* cos(2 pi k / 160) by rotation, so that no math library is needed. */
static void hop_table_init(void) {
    if (hop_cos[0]) return;
    int64_t c = 1 << 30, s = 0;
    const int64_t dc = 1072914008, ds = 42154906; /* cos and sin of 2 pi / 160 in Q30 */
    for (int k = 0; k < HOP_PHASES; k++) {
        hop_cos[k] = (int8_t)((c * 100 + (1 << 29)) >> 30);
        const int64_t next = (c * dc - s * ds) >> 30;
        s = (s * dc + c * ds) >> 30;
        c = next;
    }
}

/* Moves the LO without the 20 ms calibration, which prepare_rx has already done nearby. */
static void lo_move(unsigned mhz, int offset_khz) {
    phy_set_freq(mhz, offset_khz);
    rom_pbus_workmode();
    rom_pbus_xpd_tx_off();
    rom_pbus_xpd_rx_on(1);
    rom_set_rxclk_en(1);
    esp_rom_delay_us(HOP_SETTLE_US);
    gain_apply();
}
static void hop_tune(unsigned mhz) {
    if (mhz == frequency_mhz && rx_ready) return;
    frequency_mhz = mhz;
    if (rx_ready && !rx_recalibration_stale()) lo_move(mhz, 0);
}

static unsigned hop_record(uint32_t when, long_result_t *r) {
    for (unsigned i = HOP_MARK_FROM; i < LONG_PAIRS; i++) LONG_LOWER[i] = LONG_UPPER[i] = LONG_MARK;
    rx_filter_apply();
    if (when) {
        const int32_t wait = (int32_t)(when - (uint32_t)esp_timer_get_time());
        if (wait > 0 && wait < HOP_MAX_WAIT_US)
            while ((int32_t)(when - (uint32_t)esp_timer_get_time()) > 0) {}
    }
    long_run(6, r);
    rx_filter_restore();
    r->lower_end = r->upper_end = HOP_MARK_FROM;
    while (r->lower_end < LONG_PAIRS && LONG_LOWER[r->lower_end] != LONG_MARK) r->lower_end++;
    while (r->upper_end < LONG_PAIRS && LONG_UPPER[r->upper_end] != LONG_MARK) r->upper_end++;
    r->upper_start = r->upper_end;
    while (r->upper_start < LONG_PAIRS && LONG_UPPER[r->upper_start] == LONG_MARK) r->upper_start++;
    return r->timeout || r->lower_end != r->upper_start ? 0 : LONG_PAIRS + r->upper_end;
}

static inline uint32_t hop_word(const long_result_t *r, unsigned i) {
    return i < r->lower_end ? LONG_LOWER[i] : LONG_UPPER[i % LONG_PAIRS];
}

/* Mixes the channel to zero and decimates by 8 with a triangular (second-order CIC) filter. */
static unsigned IRAM_ATTR hop_channel(const long_result_t *r, unsigned pairs, int offset_tenths) {
    const int step = ((offset_tenths % HOP_PHASES) + HOP_PHASES) % HOP_PHASES;
    int phase = 0;
    uint32_t i1 = 0, i2 = 0, q1 = 0, q2 = 0, id1 = 0, id2 = 0, qd1 = 0, qd2 = 0;
    unsigned out = 0;
    for (unsigned i = 0; i < pairs; i++) {
        const uint32_t w = hop_word(r, i);
        const int32_t a = (int32_t)(w << 22) >> 22, b = (int32_t)(w << 12) >> 22;
        const int32_t c = hop_cos[phase], s = hop_cos[phase >= 40 ? phase - 40 : phase + 120];
        phase += step;
        if (phase >= HOP_PHASES) phase -= HOP_PHASES;
        i1 += (uint32_t)(a * c + b * s);
        q1 += (uint32_t)(b * c - a * s);
        i2 += i1;
        q2 += q1;
        if (i % HOP_DECIMATION != HOP_DECIMATION - 1) continue;
        const uint32_t ic = i2 - id1, qc = q2 - qd1;
        id1 = i2;
        qd1 = q2;
        hop_sum[out++] = (int32_t)(ic - id2);
        hop_sum[out++] = (int32_t)(qc - qd2);
        id2 = ic;
        qd2 = qc;
    }
    hop_sum[0] = hop_sum[1] = hop_sum[2] = hop_sum[3] = 0; /* filter start-up */
    int32_t peak = 1;
    for (unsigned i = 0; i < out; i++) {
        const int32_t v = hop_sum[i] < 0 ? -hop_sum[i] : hop_sum[i];
        if (v > peak) peak = v;
    }
    int shift = 0;
    while ((peak >> shift) > 127) shift++;
    for (unsigned i = 0; i < out; i++) hop_out[i] = (int8_t)(hop_sum[i] >> shift);
    return out / 2;
}

static bool hop_command(const char *line) {
    unsigned mhz, when;
    int offset = 0;
    char extra, text[64];
    const bool wide = !strncmp(line, "HOPWIDE ", 8);
    if (!wide && strncmp(line, "HOP ", 4)) return false;
    const int fields = wide ? sscanf(line + 8, "%u %u %c", &mhz, &when, &extra) + 1
                            : sscanf(line + 4, "%u %d %u %c", &mhz, &offset, &when, &extra);
    if (fields != 3 || mhz < 2390 || mhz > 2490 || offset < -79 || offset > 79) {
        reply("ERR args\n");
        return true;
    }
    hop_table_init();
    hop_tune(mhz);
    prepare_rx();
    long_result_t r;
    unsigned pairs = hop_record(when, &r);
    if (!wide && pairs) pairs = hop_channel(&r, pairs, offset);
    snprintf(text, sizeof(text), "%s %" PRIu32 " %u\n", wide ? "HOPWIDE" : "HOP", (uint32_t)r.start_us, pairs);
    reply(text);
    if (!wide) {
        send_bytes(hop_out, 2 * pairs);
        return true;
    }
    uint8_t block[256];
    for (unsigned i = 0, used = 0; i < pairs; i++) {
        const uint32_t w = hop_word(&r, i);
        block[used++] = (uint8_t)(w >> 2);
        block[used++] = (uint8_t)(w >> 12);
        if (used == sizeof(block) || i + 1 == pairs) {
            if (!send_bytes(block, used)) return true;
            used = 0;
        }
    }
    return true;
}
