/* Generates test/host/chunk_vectors.h: input rows and the bytes pod_chunk_encode
 * (codec v2) produces for them, plus a pod_round_shift table. Read by test_pod_core.c and tech/iot/tests/test_chunk_codec.py.
 *
 * Regenerate (from the repository root):
 *   cc -std=c99 -Wall -Wextra -Werror -I firmware/knee_pod_s3/lib/pod_core/include \
 *      firmware/knee_pod_s3/lib/pod_core/src/pod_core.c \
 *      firmware/knee_pod_s3/test/host/gen_chunk_vectors.c -lm -o /tmp/gen_chunk_vectors
 *   /tmp/gen_chunk_vectors > firmware/knee_pod_s3/test/host/chunk_vectors.h
 *
 * The random numbers come from a fixed LCG, so the output is deterministic. */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "pod_core.h"

#define NCASES 7
#define MAXN 50

static uint32_t lcg_state = 12345u;

static uint32_t lcg(void) {
    lcg_state = lcg_state * 1664525u + 1013904223u;
    return lcg_state >> 8;
}

static int16_t clamp16(double v) {
    if (v > 32767.0) return 32767;
    if (v < -32768.0) return -32768;
    return (int16_t)v;
}

/* Gait-like signal: thigh and shank, accel (with 1 g on z) and gyro, plus small noise. */
static void fill_gait(pod_row_t *r, uint32_t i) {
    for (uint32_t c = 0; c < POD_CHANNELS; ++c) {
        int accel = (c % 6) < 3;
        double amp = accel ? 2000.0 : 6000.0;
        double offset = (accel && (c % 3) == 2) ? 8192.0 : 0.0;
        double phase = 0.7 * (double)(c % 6) + (c >= 6 ? 1.3 : 0.0);
        double w = 2.0 * 3.14159265358979 * (double)i / 55.0;
        double noise = (double)((int)(lcg() % 31u) - 15);
        r->raw[c] = clamp16(offset + amp * sin(w + phase) + noise);
    }
}

static void plain_times(pod_row_t *rows, uint32_t n, uint32_t seq0, uint32_t t0) {
    for (uint32_t i = 0; i < n; ++i) {
        rows[i].seq = seq0 + i;
        rows[i].t_ms = t0 + 20u * i;
    }
}

static void build_case(int k, pod_row_t *rows, uint32_t *n, pod_chunk_fmt_t *fmt) {
    memset(rows, 0, sizeof(pod_row_t) * MAXN);
    fmt->n_ch = 12;
    fmt->accel_shift = 0;
    fmt->gyro_shift = 0;
    switch (k) {
    case 0: /* one pod (6 channels) of real-looking gait, no gaps, no flags, lossless */
        *n = 50;
        fmt->n_ch = 6;
        plain_times(rows, *n, 1000u, 5000u);
        for (uint32_t i = 0; i < *n; ++i) fill_gait(&rows[i], i);
        for (uint32_t i = 0; i < *n; ++i) memset(&rows[i].raw[6], 0, 6 * sizeof(int16_t));
        break;
    case 1: /* 12 channels, seq gap of two missing rows, LINK_LOSS rows with zeroed shank */
        *n = 50;
        for (uint32_t i = 0; i < *n; ++i) {
            uint32_t skipped = (i >= 20) ? 2u : 0u;
            rows[i].seq = 200u + i + skipped;
            rows[i].t_ms = 20u * (i + skipped);
            fill_gait(&rows[i], i);
            if (i == 30 || i == 41) {
                for (uint32_t c = 6; c < POD_CHANNELS; ++c) rows[i].raw[c] = 0;
                rows[i].flags = (i == 30) ? POD_FLAG_LINK_LOSS
                                          : (POD_FLAG_LINK_LOSS | POD_FLAG_RESERVED_04);
            }
        }
        break;
    case 2: /* single 12-channel row with a thigh read error */
        *n = 1;
        rows[0].seq = 7u;
        rows[0].t_ms = 140u;
        rows[0].flags = POD_FLAG_RESERVED_02;
        for (uint32_t c = 6; c < POD_CHANNELS; ++c) rows[0].raw[c] = (int16_t)(100 * (int)c - 600);
        break;
    case 3: /* full-scale swings (k = 15, residuals +-131070), seq and t wrap past 2^32 */
        *n = 50;
        for (uint32_t i = 0; i < *n; ++i) {
            rows[i].seq = 0xFFFFFFF0u + i;
            rows[i].t_ms = 0xFFFFFFF0u + 20u * i;
            for (uint32_t c = 0; c < POD_CHANNELS; ++c) {
                rows[i].raw[c] = ((i + c) & 1u) ? (int16_t)-32768 : (int16_t)32767;
            }
        }
        rows[0].flags = POD_FLAG_LINK_LOSS;
        rows[49].flags = POD_FLAG_LINK_LOSS | POD_FLAG_RESERVED_04;
        break;
    case 4: /* one pod (6 channels, the shank half) rounded with accel 3, gyro 1 */
        *n = 50;
        fmt->n_ch = 6;
        fmt->accel_shift = 3;
        fmt->gyro_shift = 1;
        plain_times(rows, *n, 77u, 1540u);
        for (uint32_t i = 0; i < *n; ++i) {
            fill_gait(&rows[i], i);
            for (uint32_t c = 0; c < 6; ++c) {
                rows[i].raw[c] = pod_round_shift(rows[i].raw[c + 6], pod_chunk_shift(fmt, c));
                rows[i].raw[c + 6] = 0;
            }
        }
        break;
    case 5: { /* one channel, residuals chosen to hit k = 0 and every Rice path:
               * zigzag 24 (first escape), 23 (longest unary), 2000 (large escape) */
        *n = 50;
        fmt->n_ch = 1;
        plain_times(rows, *n, 5u, 100u);
        int32_t e[MAXN] = {0};
        e[5] = 12;    /* zigzag 24 */
        e[10] = -12;  /* zigzag 23 */
        e[30] = 1000; /* zigzag 2000 */
        int32_t x1 = 0, x2 = 0;
        for (uint32_t i = 0; i < *n; ++i) {
            int32_t x = (i == 0) ? e[i] : (i == 1) ? e[i] + x1 : e[i] + 2 * x1 - x2;
            rows[i].raw[0] = (int16_t)x;
            x2 = x1;
            x1 = x;
        }
        break;
    }
    default: /* 12 channels rounded (accel 3, gyro 1) with a seq gap and a flagged row */
        *n = 37;
        fmt->accel_shift = 3;
        fmt->gyro_shift = 1;
        for (uint32_t i = 0; i < *n; ++i) {
            uint32_t skipped = (i >= 9) ? 5u : 0u;
            rows[i].seq = 4000u + i + skipped;
            rows[i].t_ms = 80000u + 20u * (i + skipped);
            fill_gait(&rows[i], i + 3u);
            for (uint32_t c = 0; c < POD_CHANNELS; ++c) {
                rows[i].raw[c] = pod_round_shift(rows[i].raw[c], pod_chunk_shift(fmt, c));
            }
        }
        rows[12].flags = POD_FLAG_LINK_LOSS;
        break;
    }
}

static const char *case_name(int k) {
    static const char *const names[NCASES] = {"gait_6ch", "gap_and_link_loss", "single_row",
                                              "full_swing_wrap", "gait_6ch_rounded",
                                              "rice_escapes", "gait_12ch_rounded_gap"};
    return names[k];
}

static void print_list_u32(const char *name, const uint32_t *v, size_t count) {
    printf("static const uint32_t %s[] = {", name);
    for (size_t i = 0; i < count; ++i) {
        if (i % 12 == 0) printf("\n   ");
        printf(" %luu,", (unsigned long)v[i]);
    }
    printf("\n};\n");
}

static void print_list_i16(const char *name, const int16_t *v, size_t count) {
    printf("static const int16_t %s[] = {", name);
    for (size_t i = 0; i < count; ++i) {
        if (i % 12 == 0) printf("\n   ");
        printf(" %d,", (int)v[i]);
    }
    printf("\n};\n");
}

static void print_list_u8(const char *name, const uint8_t *v, size_t count) {
    printf("static const uint8_t %s[] = {", name);
    for (size_t i = 0; i < count; ++i) {
        if (i % 16 == 0) printf("\n   ");
        printf(" %u,", (unsigned)v[i]);
    }
    printf("\n};\n");
}

/* Rounding parity table: every input under every shift in ROUND_K. */
static const int16_t ROUND_IN[] = {0,    1,     -1,    3,     4,      5,     -3,   -4,
                                   -5,   12,    13,    -12,   -13,    -20,   20,   1000,
                                   -999, 32767, 32766, 32765, -32768, -32767, -32766};
static const uint8_t ROUND_K[] = {0, 1, 2, 3, 4, 8, 15};

int main(void) {
    uint32_t ns[NCASES], nch[NCASES], ash[NCASES], gsh[NCASES], blen[NCASES];
    static uint32_t seqs[NCASES * MAXN], ts[NCASES * MAXN];
    static uint8_t flags[NCASES * MAXN], bytes[NCASES * POD_CHUNK_MAX_BYTES];
    static int16_t raws[NCASES * MAXN * POD_CHANNELS];
    size_t row_total = 0, byte_total = 0, raw_total = 0;

    for (int k = 0; k < NCASES; ++k) {
        pod_row_t rows[MAXN];
        uint32_t n = 0;
        pod_chunk_fmt_t fmt;
        build_case(k, rows, &n, &fmt);

        uint8_t enc[POD_CHUNK_MAX_BYTES];
        int len = pod_chunk_encode(rows, n, &fmt, enc, sizeof enc);
        pod_row_t back[MAXN];
        pod_chunk_fmt_t bf;
        int got = len > 0 ? pod_chunk_decode(enc, (size_t)len, back, MAXN, &bf) : -1;
        if (len <= 0 || got != (int)n || bf.n_ch != fmt.n_ch ||
            bf.accel_shift != fmt.accel_shift || bf.gyro_shift != fmt.gyro_shift) {
            fprintf(stderr, "case %s: encode/decode failed (%d, %d)\n", case_name(k), len, got);
            return 1;
        }
        for (uint32_t i = 0; i < n; ++i) {
            if (back[i].seq != rows[i].seq || back[i].t_ms != rows[i].t_ms ||
                back[i].flags != rows[i].flags ||
                memcmp(back[i].raw, rows[i].raw, fmt.n_ch * sizeof(int16_t))) {
                fprintf(stderr, "case %s: row %u does not round trip\n", case_name(k), i);
                return 1;
            }
        }

        ns[k] = n;
        nch[k] = fmt.n_ch;
        ash[k] = fmt.accel_shift;
        gsh[k] = fmt.gyro_shift;
        blen[k] = (uint32_t)len;
        for (uint32_t i = 0; i < n; ++i) {
            seqs[row_total + i] = rows[i].seq;
            ts[row_total + i] = rows[i].t_ms;
            flags[row_total + i] = rows[i].flags;
            memcpy(&raws[raw_total], rows[i].raw, fmt.n_ch * sizeof(int16_t));
            raw_total += fmt.n_ch;
        }
        memcpy(&bytes[byte_total], enc, (size_t)len);
        row_total += n;
        byte_total += (size_t)len;
    }

    enum { NIN = sizeof ROUND_IN / sizeof ROUND_IN[0], NK = sizeof ROUND_K / sizeof ROUND_K[0] };
    int16_t rin[NIN * NK], rout[NIN * NK];
    uint8_t rk[NIN * NK];
    for (int j = 0; j < NK; ++j) {
        for (int i = 0; i < NIN; ++i) {
            rin[j * NIN + i] = ROUND_IN[i];
            rk[j * NIN + i] = ROUND_K[j];
            rout[j * NIN + i] = pod_round_shift(ROUND_IN[i], ROUND_K[j]);
        }
    }

    printf("/* GENERATED by test/host/gen_chunk_vectors.c from lib/pod_core (chunk codec v2).\n"
           " * Do not edit. */\n");
    printf("#ifndef POD_CHUNK_VECTORS_H\n#define POD_CHUNK_VECTORS_H\n");
    printf("#include <stdint.h>\n\n");
    printf("#define CV_NCASES %d\n", NCASES);
    printf("/* Per case: CV_N rows of CV_NCH channels, shifts CV_ASH / CV_GSH, CV_BLEN encoded\n"
           " * bytes. Rows, raw values (CV_NCH per row) and bytes are concatenated. */\n");
    print_list_u32("CV_N", ns, NCASES);
    print_list_u32("CV_NCH", nch, NCASES);
    print_list_u32("CV_ASH", ash, NCASES);
    print_list_u32("CV_GSH", gsh, NCASES);
    print_list_u32("CV_BLEN", blen, NCASES);
    print_list_u32("CV_SEQ", seqs, row_total);
    print_list_u32("CV_T", ts, row_total);
    print_list_u8("CV_FLAGS", flags, row_total);
    print_list_i16("CV_RAW", raws, raw_total);
    print_list_u8("CV_BYTES", bytes, byte_total);
    printf("/* pod_round_shift(CV_ROUND_IN[i], CV_ROUND_K[i]) == CV_ROUND_OUT[i] */\n");
    printf("#define CV_NROUND %d\n", NIN * NK);
    print_list_i16("CV_ROUND_IN", rin, NIN * NK);
    print_list_u8("CV_ROUND_K", rk, NIN * NK);
    print_list_i16("CV_ROUND_OUT", rout, NIN * NK);
    printf("\n#endif /* POD_CHUNK_VECTORS_H */\n");
    return 0;
}
