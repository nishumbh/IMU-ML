/* Host test for lib/pod_core. Build and run with test/host/run.sh.
 * Checks the wire v2 packets against the Python v1 reference bytes (vectors.h,
 * generated; only the version byte and the request flags differ), the
 * master pairing and loss counting, the slave request gate, the row ring and
 * the MPU6050 count <-> SI conversion. No hardware is involved. */
#define _DEFAULT_SOURCE /* mmap / mprotect for the chunk fuzz guard page */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

#include "pod_core.h"
#include "vectors.h"
#include "chunk_vectors.h"
#include "angle_vectors.h"

void test_wsync(int *checks, int *failures); /* test_wsync.c */

static const uint8_t OTHER_SESSION[8] = {0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA};

static int failures = 0;
static int checks = 0;

#define CHECK(cond)                                                            \
    do {                                                                       \
        checks++;                                                              \
        if (!(cond)) {                                                         \
            failures++;                                                        \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);    \
        }                                                                      \
    } while (0)

#define PEER_OK 1
#define PEER_BAD 0

/* Pack the Python SHANK float32 bit patterns into SI values. */
static void shank_values(float out[6]) {
    for (int i = 0; i < 6; ++i) {
        uint32_t bits = V_SHANK_BITS[i];
        memcpy(&out[i], &bits, sizeof bits);
    }
}

static void test_conversions(void) {
    /* Every int16 count must survive counts -> SI -> counts. */
    int bad = 0;
    for (int c = -32768; c <= 32767; ++c) {
        if (pod_accel_to_counts(pod_accel_to_ms2((int16_t)c)) != (int16_t)c) bad++;
        if (pod_gyro_to_counts(pod_gyro_to_rads((int16_t)c)) != (int16_t)c) bad++;
    }
    CHECK(bad == 0);
    /* 1 g on the +/-4 g range is 8192 counts = 9.80665 m/s^2. */
    CHECK(pod_accel_to_counts(9.80665f) == 8192);
}

static void test_mpu_block(void) {
    /* ax=0x1234, ay=0xFF00 (-256), az=0x0001, temp ignored, gx=0x7FFF, gy=0x8000, gz=0 */
    const uint8_t block[14] = {0x12, 0x34, 0xFF, 0x00, 0x00, 0x01, 0x11, 0x22,
                               0x7F, 0xFF, 0x80, 0x00, 0x00, 0x00};
    int16_t out[6];
    pod_mpu_parse_block(block, out);
    CHECK(out[0] == 0x1234);
    CHECK(out[1] == -256);
    CHECK(out[2] == 1);
    CHECK(out[3] == 0x7FFF);
    CHECK(out[4] == -32768);
    CHECK(out[5] == 0);
}

static void test_packets(void) {
    uint8_t buf[64];
    /* Request v2 = Python v1 request with version 2, plus the flags byte. */
    int n = pod_encode_request(buf, sizeof buf, V_SESSION, 5, 100, 0);
    CHECK(n == 19 && POD_REQUEST_SIZE == 19u);
    CHECK(buf[0] == POD_WIRE_VERSION && POD_WIRE_VERSION == 2u);
    CHECK(memcmp(buf + 1, V_REQ_SEQ5 + 1, 17) == 0 && buf[18] == 0);

    float v[6];
    shank_values(v);
    n = pod_encode_response(buf, sizeof buf, V_SESSION, 7, 140, v);
    CHECK(n == 42);
    CHECK(buf[0] == POD_WIRE_VERSION && memcmp(buf + 1, V_RESP_SEQ7 + 1, 41) == 0);

    pod_packet_t pkt;
    CHECK(pod_decode(buf, 42, &pkt) == 0);
    CHECK(pkt.kind == POD_KIND_RESPONSE && pkt.seq == 7 && pkt.ticks == 140 && pkt.flags == 0);
    CHECK(memcmp(pkt.session, V_SESSION, 8) == 0);

    /* Old version rejected: the v1 bytes, and a v2-shaped request carrying version 1. */
    CHECK(pod_decode(V_REQ_SEQ5, 18, &pkt) != 0);
    CHECK(pod_decode(V_RESP_SEQ7, 42, &pkt) != 0);
    uint8_t req[POD_REQUEST_SIZE];
    CHECK(pod_encode_request(req, sizeof req, V_SESSION, 5, 100, POD_REQ_RECORDING) == 19);
    CHECK(pod_decode(req, 19, &pkt) == 0);
    req[0] = 1;
    CHECK(pod_decode(req, 19, &pkt) != 0);
    req[0] = 3;
    CHECK(pod_decode(req, 19, &pkt) != 0);

    /* Request flags round trip; reserved bits refused by the encoder and the decoder. */
    int flags_ok = 1;
    for (uint8_t f = 0; f <= POD_REQ_FLAGS_KNOWN; ++f) {
        if (pod_encode_request(req, sizeof req, V_SESSION, 9, 180, f) != 19 ||
            pod_decode(req, 19, &pkt) != 0 || pkt.flags != f || pkt.kind != POD_KIND_REQUEST ||
            pkt.seq != 9 || pkt.ticks != 180) {
            flags_ok = 0;
        }
    }
    CHECK(flags_ok);
    CHECK(pod_encode_request(req, sizeof req, V_SESSION, 9, 180, 0x04) < 0);
    CHECK(pod_encode_request(req, sizeof req, V_SESSION, 9, 180, 0x80) < 0);
    CHECK(pod_encode_request(req, sizeof req, V_SESSION, 9, 180, 0) == 19);
    req[18] = 0x04;
    CHECK(pod_decode(req, 19, &pkt) != 0);
    req[18] = 0;

    /* Strictness: wrong length, NaN, out-of-range value. */
    CHECK(pod_decode(req, 18, &pkt) != 0);
    CHECK(pod_decode(req, 42, &pkt) != 0);
    CHECK(pod_decode(buf, 41, &pkt) != 0);
    uint8_t bad[42];
    memcpy(bad, buf, 42);
    bad[18] = bad[19] = bad[20] = bad[21] = 0xFF; /* NaN in ax */
    CHECK(pod_decode(bad, 42, &pkt) != 0);
    float big = 40.0f; /* > 4 g */
    CHECK(pod_valid_sample((float[6]){big, 0, 0, 0, 0, 0}) == 0);
    CHECK(pod_valid_sample((float[6]){3.9f * 9.80665f, 0, 0, 0, 0, 0}) == 1);
    CHECK(pod_encode_request(buf, 18, V_SESSION, 1, 1, 0) < 0);
}

/* Build a response from the shank values; sess may differ to test rejection. */
static int make_resp(uint8_t *buf, const uint8_t sess[8], uint32_t seq, uint32_t ticks) {
    float v[6];
    shank_values(v);
    return pod_encode_response(buf, 64, sess, seq, ticks, v);
}

static void test_pairing_scenario(void) {
    static const int16_t thigh[6] = {1000, -2000, 8192, 10, -20, 30};
    pod_pairer_t p;
    pod_pairer_init(&p, V_SESSION);
    pod_ring_t ring;
    static pod_row_t storage[16];
    pod_ring_init(&ring, storage, 16);

    uint8_t req[POD_REQUEST_SIZE], pkt[64];
    size_t reqlen = 0;
    pod_row_t row;
    int64_t t;
    int rc;

#define TICK(ms, s)                                                                 \
    do {                                                                            \
        t = (int64_t)(ms) * 1000;                                                   \
        rc = pod_pairer_tick(&p, t, (s), (uint32_t)(ms), thigh, 0, POD_REQ_RECORDING,  \
                             req, sizeof req, &reqlen, &row);                       \
        CHECK(rc >= 0);                                                             \
        if (rc == 1) pod_ring_push(&ring, &row);                                    \
    } while (0)

#define RX(ms, ok, len)                                                             \
    do {                                                                            \
        t = (int64_t)(ms) * 1000;                                                   \
        if (pod_pairer_accept(&p, (ok), pkt, (len), t, &row) == 1)                  \
            pod_ring_push(&ring, &row);                                             \
    } while (0)

    /* Mirrors STEPS in gen_vectors.py. */
    TICK(0, 0);
    int n = make_resp(pkt, V_SESSION, 0, 0);
    RX(5, PEER_OK, n);
    TICK(20, 1);
    TICK(40, 2);                       /* seq 1 expires */
    n = make_resp(pkt, V_SESSION, 1, 20);
    RX(45, PEER_OK, n);                /* late and unmatched */
    n = make_resp(pkt, V_SESSION, 2, 40);
    RX(50, PEER_OK, n);                /* paired */
    TICK(60, 3);
    n = make_resp(pkt, V_SESSION, 3, 60);
    RX(80, PEER_OK, n);                /* late: unmatched */
    TICK(100, 4);                      /* seq 3 expires */
    n = make_resp(pkt, V_SESSION, 4, 80);
    RX(103, PEER_BAD, n);              /* wrong sender */
    memcpy(pkt, "\x01\x02\x03", 3);
    RX(104, PEER_OK, 3);               /* invalid: 3 bytes */
    n = make_resp(pkt, OTHER_SESSION, 4, 80);
    RX(106, PEER_OK, n);               /* stale session */
    n = make_resp(pkt, V_SESSION, 4, 80);
    RX(110, PEER_OK, n);               /* paired */

    CHECK(p.counts.paired == PY_PAIR_PAIRED);
    CHECK(p.counts.timeouts == PY_PAIR_TIMEOUT);
    CHECK(p.counts.wrong_sender == PY_PAIR_WRONG_SENDER);
    CHECK(p.counts.invalid == PY_PAIR_INVALID);
    CHECK(p.counts.stale_session == PY_PAIR_STALE_SESSION);
    CHECK(p.counts.unmatched == PY_PAIR_UNMATCHED);

    /* Rows: 3 paired (seq 0, 2, 4) and 2 loss rows (seq 1, 3), in tick order. */
    CHECK(ring.count == 5);
    pod_row_t r;
    int idx = 0;
    uint32_t expect_seq[5] = {0, 1, 2, 3, 4};
    uint8_t expect_loss[5] = {0, 1, 0, 1, 0};
    while (pod_ring_pop(&ring, &r)) {
        CHECK(r.seq == expect_seq[idx]);
        CHECK((r.flags & POD_FLAG_LINK_LOSS) == (expect_loss[idx] ? POD_FLAG_LINK_LOSS : 0));
        if (!expect_loss[idx]) {
            CHECK(memcmp(&r.raw[0], thigh, sizeof thigh) == 0);
            CHECK(memcmp(&r.raw[6], V_SHANK_COUNTS, sizeof V_SHANK_COUNTS) == 0);
        }
        idx++;
    }
    CHECK(idx == 5);

    /* The request for the last tick carries the RECORDING flag. */
    pod_packet_t last;
    CHECK(reqlen == POD_REQUEST_SIZE && pod_decode(req, reqlen, &last) == 0);
    CHECK(last.kind == POD_KIND_REQUEST && last.seq == 4 && last.flags == POD_REQ_RECORDING);
#undef TICK
#undef RX
}

static void test_sequence_must_increase(void) {
    static const int16_t thigh[6] = {0};
    pod_pairer_t p;
    pod_pairer_init(&p, V_SESSION);
    uint8_t req[POD_REQUEST_SIZE];
    size_t len = 0;
    pod_row_t row;
    CHECK(pod_pairer_tick(&p, 0, 5, 0, thigh, 0, 0, req, sizeof req, &len, &row) == 0);
    CHECK(pod_pairer_tick(&p, 20000, 5, 20, thigh, 0, 0, req, sizeof req, &len, &row) < 0);
    CHECK(pod_pairer_tick(&p, 20000, 6, 20, thigh, 0, 0, req, sizeof req, &len, &row) == 1);
    /* Pending seq 6 is not expired at 25 ms, so a new tick is refused. */
    CHECK(pod_pairer_tick(&p, 25000, 7, 25, thigh, 0, 0, req, sizeof req, &len, &row) == -2);
    /* Reserved request flags are refused before anything changes. */
    CHECK(pod_pairer_tick(&p, 40000, 7, 40, thigh, 0, 0x10, req, sizeof req, &len, &row) == -1);
}

static void test_gate_scenario(void) {
    static const uint8_t SESSION_B[8] = {0xB0, 0xB1, 0xB2, 0xB3, 0xB4, 0xB5, 0xB6, 0xB7};
    pod_gate_t g;
    pod_gate_init(&g);
    uint8_t req[POD_REQUEST_SIZE];
    uint32_t seq = 0, ticks = 0;
    uint8_t fl = 0xFF;
    int n;
#define REQ(seq_v, sess, f) \
    (n = pod_encode_request(req, sizeof req, (sess), (seq_v), (seq_v) * 20, (f)), n == 19)
#define ACC(ok) pod_gate_accept(&g, (ok), req, 19, &seq, &ticks, &fl)
    /* Session A from seq 1000. The first request is a new session. */
    CHECK(REQ(1000, V_SESSION, 0) && ACC(1) == 2 && seq == 1000 && fl == 0);
    CHECK(REQ(1000, V_SESSION, 0) && ACC(1) == 0);                       /* replay */
    CHECK(REQ(999, V_SESSION, 0) && ACC(1) == 0);                        /* older */
    CHECK(REQ(1001, V_SESSION, POD_REQ_RECORDING) && ACC(1) == 1 && seq == 1001 &&
          ticks == 20020 && fl == POD_REQ_RECORDING);                    /* flags out */
    /* The thigh reboots: session B restarts at seq 0, accepted and tracking reset. */
    CHECK(REQ(0, SESSION_B, POD_REQ_RECORDING | POD_REQ_ENTER_SYNC) && ACC(1) == 2 &&
          seq == 0 && fl == (POD_REQ_RECORDING | POD_REQ_ENTER_SYNC));
    CHECK(memcmp(g.session, SESSION_B, 8) == 0 && g.last_seq == 0);
    CHECK(REQ(0, SESSION_B, 0) && ACC(1) == 0);                          /* replay in B */
    CHECK(REQ(1, SESSION_B, POD_REQ_ENTER_SYNC) && ACC(1) == 1 && fl == POD_REQ_ENTER_SYNC);
    CHECK(REQ(2, SESSION_B, 0) && ACC(0) == 0);                          /* wrong sender */
    CHECK(pod_gate_accept(&g, 1, req, 2, &seq, &ticks, &fl) == 0);       /* length */
    float v[6];
    shank_values(v);
    uint8_t resp[64];
    n = pod_encode_response(resp, sizeof resp, SESSION_B, 9, 0, v);
    CHECK(n == 42 && pod_gate_accept(&g, 1, resp, 42, &seq, &ticks, &fl) == 0); /* kind */
    /* Old version (Python v1 bytes, a different session): rejected, and the current
     * session and sequence are left alone. */
    seq = 77;
    CHECK(pod_gate_accept(&g, 1, V_REQ_SEQ5, 18, &seq, &ticks, &fl) == 0 && seq == 77);
    CHECK(REQ(5, V_SESSION, 0) && (req[0] = 1, ACC(1) == 0));
    CHECK(memcmp(g.session, SESSION_B, 8) == 0 && g.last_seq == 1);
    /* Reserved flag bit in an otherwise valid request. */
    CHECK(REQ(2, SESSION_B, 0) && (req[18] = 0x40, ACC(1) == 0));
    CHECK(g.last_seq == 1);
    /* Output pointers are optional (the shank passes NULL for a wrong sender). */
    CHECK(REQ(2, SESSION_B, 0) && pod_gate_accept(&g, 1, req, 19, NULL, NULL, NULL) == 1);
    CHECK(pod_gate_accept(&g, 0, req, 19, NULL, NULL, NULL) == 0);
    CHECK(g.accepted == 5);
    CHECK(g.new_session == 2);
    CHECK(g.replay == 3);
    CHECK(g.wrong_sender == 2);
    CHECK(g.invalid == 5);
#undef REQ
#undef ACC
}

static void test_session_counter_gate(void) {
    static const uint8_t R1[4] = {0xDE, 0xAD, 0xBE, 0xEF};
    static const uint8_t R2[4] = {0x01, 0x02, 0x03, 0x04};
    uint8_t s5[8], s6[8], s6b[8], s4[8];
    pod_session_make(s5, 5, R1);
    CHECK(s5[0] == 5 && s5[1] == 0 && s5[3] == 0 && s5[4] == 0xDE && s5[7] == 0xEF);
    CHECK(pod_session_counter(s5) == 5);
    pod_session_make(s6, 6, R1);
    pod_session_make(s6b, 6, R2);
    pod_session_make(s4, 4, R2);
    CHECK(pod_session_counter(V_SESSION) == 0x43322110u);

    pod_gate_t g;
    pod_gate_init(&g);
    CHECK(g.floor == 0);
    uint8_t req[POD_REQUEST_SIZE];
    uint32_t seq = 0;
#define REQ(sess, sq) (pod_encode_request(req, sizeof req, (sess), (sq), (sq) * 20, 0) == 19)
#define ACC() pod_gate_accept(&g, 1, req, 19, &seq, NULL, NULL)
    CHECK(REQ(s5, 10) && ACC() == 2 && g.floor == 5);        /* first session */
    CHECK(REQ(s5, 10) && ACC() == 0 && g.replay == 1);       /* same session, same seq */
    CHECK(REQ(s5, 11) && ACC() == 1);
    CHECK(REQ(s6, 0) && ACC() == 2 && g.floor == 6);         /* newer session: adopted */
    CHECK(REQ(s5, 500) && ACC() == 0 && g.old_session == 1); /* replayed older session */
    CHECK(REQ(s4, 500) && ACC() == 0 && g.old_session == 2);
    CHECK(REQ(s6b, 900) && ACC() == 0 && g.old_session == 3); /* equal counter, other bytes */
    CHECK(memcmp(g.session, s6, 8) == 0 && g.last_seq == 0);
    CHECK(REQ(s6, 0) && ACC() == 0 && g.replay == 2);        /* same session replay */
    CHECK(REQ(s6, 1) && ACC() == 1 && seq == 1);

    /* Shank reboot: restore the persisted session. The current session keeps working,
     * older and equal counters stay refused, a newer one is adopted. */
    pod_gate_init(&g);
    pod_gate_restore(&g, s6);
    CHECK(g.floor == 6 && g.has_session && !g.has_last);
    CHECK(REQ(s6, 40) && ACC() == 1 && seq == 40);
    CHECK(REQ(s6, 40) && ACC() == 0);
    CHECK(REQ(s5, 41) && ACC() == 0 && g.old_session == 1);
    CHECK(REQ(s6b, 41) && ACC() == 0);
    uint8_t s7[8];
    pod_session_make(s7, 7, NULL);
    CHECK(s7[4] == 0 && s7[7] == 0);
    CHECK(REQ(s7, 0) && ACC() == 2 && g.floor == 7);
    /* Counter 0 is never accepted (floor starts at 0). */
    uint8_t s0[8];
    pod_session_make(s0, 0, R1);
    pod_gate_init(&g);
    CHECK(REQ(s0, 1) && ACC() == 0 && g.old_session == 1);
#undef REQ
#undef ACC
}

/* Shared with tech/iot/tests/test_log_sync.py (V_SEG_HEADER). */
static const uint8_t V_SEG_HEADER[80] = {
    0x4B, 0x50, 0x4C, 0x31, 0x01, 0x02, 0x50, 0x00, 0x2A, 0x00, 0x00, 0x00, 0xA1, 0xB2, 0xC3,
    0xD4, 0x03, 0x00, 0x06, 0x01, 0xE8, 0x03, 0x00, 0x00, 0x20, 0x4E, 0x00, 0x00, 0x32, 0x00,
    0x03, 0x01, 0x00, 0x00, 0x00, 0x46, 0x6F, 0x12, 0x83, 0x42, 0x01, 0x00, 0x01, 0x00, 0xFE,
    0xFF, 0x03, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x80, 0x05, 0x00, 0xFA, 0xFF, 0x00, 0x00,
    0x40, 0xC3, 0x33, 0x69, 0xF4, 0x01, 0x20, 0x4E, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x4B, 0xBE, 0xE5, 0xFA};

static void vector_header(pod_seg_header_t *h) {
    static const uint8_t SESS[8] = {0x2A, 0, 0, 0, 0xA1, 0xB2, 0xC3, 0xD4};
    pod_seg_header_defaults(h);
    h->role = POD_SEG_ROLE_SHANK;
    memcpy(h->session, SESS, 8);
    h->segment = 3;
    h->exercise = 1;
    h->first_seq = 1000;
    h->first_t_ms = 20000;
    h->calib_version = 1;
    h->calib_offset[0] = 1;
    h->calib_offset[1] = -2;
    h->calib_offset[2] = 3;
    h->calib_offset[5] = -32768;
    h->gyro_bias[0] = 5;
    h->gyro_bias[1] = -6;
    h->time_unix_s = 1765000000u; /* 0x6933C340 */
    h->time_unix_ms = 500;
    h->time_t_ms = 20000;
    h->sample_hz = 50; /* fixed vector: a fw 1.0 (50 Hz) file header; readers must use the field */
}

static void test_seg_header(void) {
    pod_seg_header_t h, got;
    uint8_t buf[POD_SEG_HEADER_SIZE + 4];
    vector_header(&h);
    CHECK(h.n_ch == 6 && h.sample_hz == 50 && h.accel_shift == 3 && h.gyro_shift == 1);
    {
        pod_seg_header_t now;
        pod_seg_header_defaults(&now);
        CHECK(now.sample_hz == 1000u / POD_SAMPLE_PERIOD_MS && now.sample_hz == 25);
    }
    CHECK(pod_seg_header_put(buf, sizeof buf, &h) == 80);
    CHECK(memcmp(buf, V_SEG_HEADER, 80) == 0);
    CHECK(pod_crc32(buf, 76) == ((uint32_t)buf[76] | ((uint32_t)buf[77] << 8) |
                                 ((uint32_t)buf[78] << 16) | ((uint32_t)buf[79] << 24)));
    CHECK(pod_seg_header_get(buf, 80, &got) == 0);
    CHECK(got.role == 2 && got.segment == 3 && got.first_seq == 1000 && got.exercise == 1);
    CHECK(pod_session_counter(got.session) == 42 && got.first_t_ms == 20000);
    CHECK(got.accel_lsb_per_g == 8192.0f && got.gyro_lsb_per_dps == 65.536f);
    CHECK(got.calib_offset[1] == -2 && got.calib_offset[5] == -32768 && got.gyro_bias[1] == -6);
    CHECK(got.time_unix_s == 1765000000u && got.time_unix_ms == 500 && got.time_t_ms == 20000);
    CHECK(pod_seg_header_put(buf, 79, &h) == -1);
    CHECK(pod_seg_header_get(buf, 79, &got) == -1);
    uint8_t bad[80];
    memcpy(bad, buf, 80);
    bad[0] = 'X';
    CHECK(pod_seg_header_get(bad, 80, &got) == -2);
    memcpy(bad, buf, 80);
    bad[4] = 2;
    CHECK(pod_seg_header_get(bad, 80, &got) == -3);
    memcpy(bad, buf, 80);
    bad[20] ^= 1; /* first_seq changed, CRC stale */
    CHECK(pod_seg_header_get(bad, 80, &got) == -4);
    memcpy(bad, buf, 80);
    bad[18] = 13; /* n_ch out of range, CRC fixed */
    uint32_t c = pod_crc32(bad, 76);
    bad[76] = (uint8_t)c;
    bad[77] = (uint8_t)(c >> 8);
    bad[78] = (uint8_t)(c >> 16);
    bad[79] = (uint8_t)(c >> 24);
    CHECK(pod_seg_header_get(bad, 80, &got) == -5);
}

static void test_seg_names(void) {
    char name[POD_SEG_NAME_MAX];
    CHECK(pod_seg_name(name, sizeof name, 0x2A, 3, 0) == 20);
    CHECK(strcmp(name, "/s/0000002a_0003.kpl") == 0);
    CHECK(pod_seg_name(name, sizeof name, 0xDEADBEEFu, 0xFFFF, 1) == 20);
    CHECK(strcmp(name, "/s/deadbeef_ffff.kpa") == 0);
    CHECK(pod_seg_name(name, 20, 1, 1, 0) == -1);
    uint32_t c = 0;
    uint16_t sg = 0;
    int a = -1;
    CHECK(pod_seg_parse_name("deadbeef_ffff.kpa", &c, &sg, &a) == 0 && c == 0xDEADBEEFu &&
          sg == 0xFFFF && a == 1);
    CHECK(pod_seg_parse_name("0000002a_0003.kpl", &c, &sg, &a) == 0 && c == 42 && sg == 3 &&
          a == 0);
    CHECK(pod_seg_parse_name("0000002A_0003.kpl", &c, &sg, &a) == -1); /* upper case */
    CHECK(pod_seg_parse_name("0000002a-0003.kpl", &c, &sg, &a) == -1);
    CHECK(pod_seg_parse_name("0000002a_0003.kpx", &c, &sg, &a) == -1);
    CHECK(pod_seg_parse_name("0000002a_0003.kpl.tmp", &c, &sg, &a) == -1);
    CHECK(pod_seg_parse_name("0000002a_003.kpl", &c, &sg, &a) == -1);
    CHECK(pod_seg_parse_name(NULL, &c, &sg, &a) == -1);
}

static void test_seg_victim(void) {
    int unsynced = -1;
    CHECK(pod_seg_pick_victim(NULL, 0, &unsynced) == -1);
    pod_seg_info_t s[5] = {
        {7, 2, 0, 0}, /* 0 */
        {7, 1, 1, 0}, /* 1 acked */
        {6, 9, 0, 0}, /* 2 oldest */
        {8, 0, 1, 0}, /* 3 acked, newer */
        {8, 1, 0, 1}, /* 4 open (locked) */
    };
    /* Oldest acked wins over an older unacked one. */
    CHECK(pod_seg_pick_victim(s, 5, &unsynced) == 1 && unsynced == 0);
    s[1].acked = 0;
    CHECK(pod_seg_pick_victim(s, 5, &unsynced) == 3 && unsynced == 0);
    s[3].acked = 0;
    /* No acked one: the oldest unlocked, flagged as overwritten unsynced. */
    CHECK(pod_seg_pick_victim(s, 5, &unsynced) == 2 && unsynced == 1);
    s[2].locked = 1; /* being read over BLE */
    CHECK(pod_seg_pick_victim(s, 5, &unsynced) == 1 && unsynced == 1);
    /* Only the locked ones left: nothing. */
    pod_seg_info_t only[2] = {{1, 0, 1, 1}, {1, 1, 0, 1}};
    CHECK(pod_seg_pick_victim(only, 2, &unsynced) == -1 && unsynced == 0);
    /* Same counter: lower segment index is older. */
    pod_seg_info_t same[2] = {{3, 5, 1, 0}, {3, 4, 1, 0}};
    CHECK(pod_seg_pick_victim(same, 2, &unsynced) == 1);
}

/* Shared with tech/iot/tests/test_log_sync.py. */
static const uint8_t V_REC_SEG[21] = {0x06, 0x13, 0x2A, 0x00, 0x00, 0x00, 0x03, 0x00,
                                      0x00, 0x80, 0x00, 0x00, 0xE8, 0x03, 0x00, 0x00,
                                      0xCF, 0x07, 0x00, 0x00, 0x01};
static const uint8_t V_REC_SEGEND[16] = {0x08, 0x0E, 0x2A, 0x00, 0x00, 0x00, 0x03, 0x00,
                                         0x00, 0x80, 0x00, 0x00, 0x78, 0x56, 0x34, 0x12};
static const uint8_t V_REC_ERROR[10] = {0x09, 0x08, 0x13, 0x03, 0x2A, 0x00, 0x00, 0x00, 0x03, 0x00};
static const uint8_t V_REC_LISTEND[4] = {0x0A, 0x02, 0x05, 0x00};
static const uint8_t V_REC_OK[9] = {0x0B, 0x07, 0x12, 0x2A, 0x00, 0x00, 0x00, 0x03, 0x00};
static const uint8_t V_REC_SEGDATA[9] = {0x07, 0x07, 0x50, 0x00, 0x00, 0x00, 0xAA, 0xBB, 0xCC};

static void test_storage_records(void) {
    uint8_t buf[POD_BLE_MAX_STORE_RECORD];
    CHECK(pod_ble_put_seg(buf, sizeof buf, 42, 3, 32768, 1000, 1999, 1) == 21);
    CHECK(memcmp(buf, V_REC_SEG, 21) == 0);
    CHECK(pod_ble_put_seg(buf, 20, 42, 3, 32768, 1000, 1999, 1) == -1);
    CHECK(pod_ble_put_segend(buf, sizeof buf, 42, 3, 32768, 0x12345678u) == 16);
    CHECK(memcmp(buf, V_REC_SEGEND, 16) == 0);
    CHECK(pod_ble_put_error(buf, sizeof buf, POD_BLE_CMD_DELETE, POD_BLE_ERR_NOT_ACKED, 42, 3) == 10);
    CHECK(memcmp(buf, V_REC_ERROR, 10) == 0);
    CHECK(pod_ble_put_listend(buf, sizeof buf, 5) == 4 && memcmp(buf, V_REC_LISTEND, 4) == 0);
    CHECK(pod_ble_put_ok(buf, sizeof buf, POD_BLE_CMD_ACK, 42, 3) == 9);
    CHECK(memcmp(buf, V_REC_OK, 9) == 0);
    const uint8_t d[3] = {0xAA, 0xBB, 0xCC};
    CHECK(pod_ble_put_segdata(buf, sizeof buf, 80, d, 3) == 9 && memcmp(buf, V_REC_SEGDATA, 9) == 0);
    uint8_t big[POD_BLE_SEGDATA_MAX + 1];
    memset(big, 0x5A, sizeof big);
    CHECK(pod_ble_put_segdata(buf, sizeof buf, 0, big, POD_BLE_SEGDATA_MAX) ==
          (int)POD_BLE_MAX_STORE_RECORD);
    CHECK(buf[1] == 204 && buf[205] == 0x5A);
    CHECK(pod_ble_put_segdata(buf, sizeof buf, 0, big, POD_BLE_SEGDATA_MAX + 1) == -1);
    CHECK(pod_ble_put_segdata(buf, sizeof buf, 0, big, 0) == -1);
    CHECK(pod_ble_put_segdata(buf, 205, 0, big, POD_BLE_SEGDATA_MAX) == -1);
    /* Every new type is distinct from the v1 records. */
    CHECK(POD_BLE_REC_SEG > POD_BLE_REC_RANGE && POD_BLE_REC_OK == 0x0B);
}

/* A whole segment as the log writer builds it: header, then len u16 + chunk frames of
 * shifted counts. Walk it back the way the pod's mount scan and the phone do. */
static void test_segment_file(void) {
    static uint8_t file[POD_SEG_HEADER_SIZE + 3 * (2 + POD_CHUNK_MAX_BYTES)];
    pod_seg_header_t h, got;
    pod_seg_header_defaults(&h);
    h.role = POD_SEG_ROLE_THIGH;
    pod_session_make(h.session, 9, NULL);
    h.first_seq = 100;
    size_t len = (size_t)pod_seg_header_put(file, sizeof file, &h);
    pod_chunk_fmt_t fmt = {POD_LOG_CHANNELS, POD_LOG_ACCEL_SHIFT, POD_LOG_GYRO_SHIFT};
    pod_row_t rows[POD_CHUNK_MAX_ROWS], back[POD_CHUNK_MAX_ROWS];
    int16_t orig[120][6];
    uint32_t seq = 100;
    for (int c = 0; c < 3; ++c) {
        size_t n = c == 2 ? 20u : 50u; /* the last chunk is partial (seal or idle flush) */
        memset(rows, 0, sizeof rows);
        for (size_t i = 0; i < n; ++i, ++seq) {
            if (seq == 130) seq += 2; /* a gap: two seqs never logged */
            rows[i].seq = seq;
            rows[i].t_ms = seq * 20;
            rows[i].flags = seq == 132 ? POD_FLAG_LOG_DROP : 0;
            for (unsigned ch = 0; ch < 6; ++ch) {
                int16_t v = (int16_t)((int)(seq * 37 + ch * 1000) % 20000 - 10000);
                orig[c * 50 + i][ch] = v;
                rows[i].raw[ch] = pod_round_shift(v, pod_chunk_shift(&fmt, ch));
            }
        }
        int k = pod_chunk_encode(rows, n, &fmt, file + len + 2, sizeof file - len - 2);
        CHECK(k > 0);
        file[len] = (uint8_t)k;
        file[len + 1] = (uint8_t)(k >> 8);
        len += 2u + (size_t)k;
    }
    CHECK(pod_seg_header_get(file, len, &got) == 0 && pod_session_counter(got.session) == 9);
    size_t pos = POD_SEG_HEADER_SIZE;
    int total = 0, bad = 0;
    uint32_t last = 0;
    while (pos + 2 <= len) {
        size_t k = (size_t)file[pos] | ((size_t)file[pos + 1] << 8);
        int n = pod_chunk_decode(file + pos + 2, k, back, POD_CHUNK_MAX_ROWS, NULL);
        if (n <= 0) break;
        for (int i = 0; i < n; ++i) {
            for (unsigned ch = 0; ch < 6; ++ch) {
                unsigned sh = ch < 3 ? 3u : 1u;
                int err = (int)pod_unround(back[i].raw[ch], sh) - orig[total + i][ch];
                if (err < -(1 << (sh - 1)) || err > (1 << (sh - 1))) bad++;
            }
        }
        last = back[n - 1].seq;
        total += n;
        pos += 2 + k;
    }
    CHECK(pos == len && total == 120 && bad == 0 && last == 221);
    /* A torn last frame (power cut mid-write) stops the walk at the previous frame. */
    size_t torn = len - 5;
    pos = POD_SEG_HEADER_SIZE;
    total = 0;
    while (pos + 2 <= torn) {
        size_t k = (size_t)file[pos] | ((size_t)file[pos + 1] << 8);
        if (pos + 2 + k > torn) break;
        int n = pod_chunk_decode(file + pos + 2, k, back, POD_CHUNK_MAX_ROWS, NULL);
        if (n <= 0) break;
        total += n;
        pos += 2 + k;
    }
    CHECK(total == 100);
}

static void test_ring(void) {
    static pod_row_t storage[3];
    pod_ring_t r;
    pod_ring_init(&r, storage, 3);
    pod_row_t row;
    memset(&row, 0, sizeof row);
    for (uint32_t i = 0; i < 4; ++i) {
        row.seq = i;
        int ok = pod_ring_push(&r, &row);
        CHECK(ok == (i < 3));
    }
    CHECK(r.overflow == 1);
    pod_row_t out;
    CHECK(pod_ring_pop(&r, &out) && out.seq == 0);
    row.seq = 9;
    CHECK(pod_ring_push(&r, &row) == 1); /* wrap-around */
    CHECK(pod_ring_pop(&r, &out) && out.seq == 1);
    CHECK(pod_ring_pop(&r, &out) && out.seq == 2);
    CHECK(pod_ring_pop(&r, &out) && out.seq == 9);
    CHECK(!pod_ring_pop(&r, &out));
}


/* ---- knee angle ----------------------------------------------------------- */
#include <math.h>

#define KA_FS 50.0
#define KA_G 9.80665
#define KA_PI 3.14159265358979323846

/* Exact sagittal motion about +Y: gravity components in the sensor frame and the
 * gyro rate. Derived from R^T R' (rigid-body kinematics), so no hand-made signs. */
static void ka_sensor(double theta_deg, double theta_dot_deg_s, float *ax, float *az, float *gy) {
    double th = theta_deg * KA_PI / 180.0;
    *ax = (float)(-KA_G * sin(th));
    *az = (float)(KA_G * cos(th));
    *gy = (float)(theta_dot_deg_s * KA_PI / 180.0);
}

static void test_knee_angle(void) {
    /* Tilt sign: a segment rotated forward (ax negative) reads a positive tilt. */
    float ax = 0, az = 0, gy = 0;
    ka_sensor(25.0, 0.0, &ax, &az, &gy);
    CHECK(fabsf(pod_accel_tilt_deg(ax, az) - 25.0f) < 1e-3f);

    /* Gyro-driven filter tracks the true angle through a slow sinusoid. */
    pod_tilt_t f;
    pod_tilt_init(&f, 0.98f, 0.1f);
    double max_err = 0.0;
    for (int i = 0; i < (int)(10 * KA_FS); ++i) {
        double t = i / KA_FS;
        double th = 20.0 * sin(2.0 * KA_PI * 0.2 * t);
        double thd = 20.0 * 2.0 * KA_PI * 0.2 * cos(2.0 * KA_PI * 0.2 * t);
        ka_sensor(th, thd, &ax, &az, &gy);
        float est = pod_tilt_update(&f, ax, az, gy, (float)t);
        if (i > 10) {
            double e = fabs((double)est - th);
            if (e > max_err) max_err = e;
        }
    }
    CHECK(max_err < 1.0);

    /* A gap longer than max_gap_s restarts from the accelerometer (no stale integral). */
    pod_tilt_init(&f, 0.98f, 0.1f);
    ka_sensor(10.0, 0.0, &ax, &az, &gy);
    pod_tilt_update(&f, ax, az, 0.0f, 0.0f);
    ka_sensor(-30.0, 0.0, &ax, &az, &gy);
    float after_gap = pod_tilt_update(&f, ax, az, 500.0f, 5.0f);
    CHECK(fabsf(after_gap + 30.0f) < 0.5f);

    /* Flexion = thigh - shank, zeroed on a standing reference window. */
    pod_knee_zero_t z;
    pod_knee_zero_init(&z);
    for (int i = 0; i < 100; ++i) pod_knee_zero_add(&z, 7.0f); /* standing offset of 7 deg */
    pod_knee_zero_done(&z);
    CHECK(fabsf(pod_knee_flexion(&z, 7.0f)) < 1e-4f);
    CHECK(fabsf(pod_knee_flexion(&z, 27.0f) - 20.0f) < 1e-4f);
}


/* Shared vectors from gen_angle_vectors.py: the pod filter and zero must match
 * knee_rehab.knee_angle (float32 here vs float64 there). */
static void test_angle_vectors(void) {
    pod_tilt_t th, sh;
    pod_knee_zero_t z;
    static float raw[AV_N];
    double max_tilt = 0.0, max_flex = 0.0;
    pod_tilt_init(&th, AV_ALPHA, AV_MAX_GAP_S);
    pod_tilt_init(&sh, AV_ALPHA, AV_MAX_GAP_S);
    pod_knee_zero_init(&z);
    for (int i = 0; i < AV_N; ++i) {
        float a = pod_tilt_update(&th, AV_THIGH_AX[i], AV_THIGH_AZ[i], AV_THIGH_GY[i], AV_T[i]);
        float b = pod_tilt_update(&sh, AV_SHANK_AX[i], AV_SHANK_AZ[i], AV_SHANK_GY[i], AV_T[i]);
        double e1 = fabs((double)a - AV_THIGH_DEG[i]), e2 = fabs((double)b - AV_SHANK_DEG[i]);
        if (e1 > max_tilt) max_tilt = e1;
        if (e2 > max_tilt) max_tilt = e2;
        raw[i] = a - b;
        if (AV_T[i] - AV_T[0] <= AV_STANDING_S) pod_knee_zero_add(&z, raw[i]);
    }
    pod_knee_zero_done(&z);
    CHECK(fabsf(z.zero_deg - AV_ZERO_DEG) < 0.01f);
    for (int i = 0; i < AV_N; ++i) {
        double e = fabs((double)pod_knee_flexion(&z, raw[i]) - AV_FLEX_DEG[i]);
        if (e > max_flex) max_flex = e;
    }
    CHECK(max_tilt < 0.01);
    CHECK(max_flex < 0.02);
}

/* Shared with tech/iot/tests/test_ble_share.py: the same bytes must come out of both. */
static const uint8_t V_BLE_ROW[35] = {
    0x01, 0x21,                   /* type ROW, payload 33 */
    0x04, 0x03, 0x02, 0x01,       /* seq 0x01020304 */
    0x0A, 0x00, 0x00, 0x00,       /* t_ms 10 */
    0x02,                         /* flags */
    0x34, 0x12, 0xFE, 0xFF,       /* raw[0]=0x1234, raw[1]=-2 */
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, /* raw[2..10] */
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x80                    /* raw[11]=-32768 */
};

static void test_ble_records(void) {
    uint8_t buf[64];
    pod_row_t row;
    memset(&row, 0, sizeof row);
    row.seq = 0x01020304u;
    row.t_ms = 10;
    row.flags = 0x02;
    row.raw[0] = 0x1234;
    row.raw[1] = -2;
    row.raw[11] = -32768;
    CHECK(pod_ble_put_row(buf, sizeof buf, &row) == 35);
    CHECK(memcmp(buf, V_BLE_ROW, 35) == 0);
    CHECK(pod_ble_put_row(buf, 34, &row) == -1); /* cap too small */

    CHECK(pod_ble_put_gap(buf, sizeof buf, 100, 7, POD_BLE_GAP_AGED) == 11);
    CHECK(buf[0] == POD_BLE_REC_GAP && buf[1] == 9 && buf[2] == 100 && buf[6] == 7 &&
          buf[10] == POD_BLE_GAP_AGED);
    CHECK(pod_ble_put_event(buf, sizeof buf, 5, 3) == 7);
    CHECK(buf[0] == POD_BLE_REC_EVENT && buf[2] == 5 && buf[6] == 3);
    CHECK(pod_ble_put_end(buf, sizeof buf, 0x0102) == 6);
    CHECK(buf[0] == POD_BLE_REC_END && buf[1] == 4 && buf[2] == 0x02 && buf[3] == 0x01);
    CHECK(pod_ble_put_range(buf, sizeof buf, 1, 2) == 10);
    CHECK(buf[0] == POD_BLE_REC_RANGE && buf[1] == 8 && buf[2] == 1 && buf[6] == 2);
}

static void test_ble_status(void) {
    pod_status_t s;
    uint8_t out[POD_STATUS_LEN];
    memset(&s, 0, sizeof s);
    s.state = POD_STATE_RECORDING;
    s.exercise = 3; /* gait */
    s.flags = POD_STATUS_FLAG_IMU_OK | POD_STATUS_FLAG_CONFIG_OK;
    s.fw_major = 1;
    s.fw_minor = 2;
    s.battery_mv = 3900;
    s.samples = 1000;
    s.link_loss = 3;
    s.oldest = 500;
    s.next = 1500;
    CHECK(pod_status_put(out, sizeof out, &s) == (int)POD_STATUS_LEN);
    CHECK(out[0] == POD_STATUS_VERSION && out[1] == 1 && out[2] == 3 && out[3] == 3);
    CHECK(out[4] == 1 && out[5] == 2);
    CHECK(out[6] == (3900 & 0xFF) && out[7] == (3900 >> 8));
    CHECK(out[8] == (1000 & 0xFF) && out[9] == (1000 >> 8));
    CHECK(out[12] == 3 && out[16] == (500 & 0xFF) && out[20] == (1500 & 0xFF));
    CHECK(out[21] == 0x05 && out[22] == 0 && out[23] == 0);
    CHECK(POD_STATUS_LEN == 80u && POD_STATUS_VERSION == 3u && out[0] == 3);
    CHECK(out[24] == 0 && out[44] == 0 && out[46] == 0 && out[47] == 0);
    CHECK(out[48] == 0 && out[79] == 0);
    s.stored_bytes = 0x01020304u;
    s.free_bytes = 2000000u;
    s.session_counter = 42;
    s.overwritten = 7;
    s.log_drops = 9;
    s.unsynced_segments = 0x0102;
    s.log_flags = POD_STATUS_LOG_MOUNTED | POD_STATUS_LOG_OPEN;
    CHECK(pod_status_put(out, sizeof out, &s) == 80);
    CHECK(out[24] == 0x04 && out[27] == 0x01);
    CHECK(out[28] == (2000000u & 0xFF) && out[30] == ((2000000u >> 16) & 0xFF));
    CHECK(out[32] == 42 && out[36] == 7 && out[40] == 9);
    CHECK(out[44] == 0x02 && out[45] == 0x01 && out[46] == 3 && out[47] == 0);
    s.tick_late_max_us = 0x11223344u;
    s.tick_late_total_ms = 5;
    s.tick_late_count = 6;
    s.pair_timeouts = 7;
    s.pair_late = 8;
    s.log_write_max_us = 9;
    s.log_sync_max_us = 10;
    s.log_fs_max_us = 0xA0B0C0D0u;
    CHECK(pod_status_put(out, sizeof out, &s) == 80);
    CHECK(out[48] == 0x44 && out[51] == 0x11 && out[52] == 5 && out[56] == 6);
    CHECK(out[60] == 7 && out[64] == 8 && out[68] == 9 && out[72] == 10);
    CHECK(out[76] == 0xD0 && out[79] == 0xA0);
    CHECK(pod_status_put(out, 79, &s) == -1);
}

static void test_history(void) {
    enum { CAP = 8 };
    pod_row_t store[CAP];
    pod_hist_t h;
    pod_row_t r, got;
    pod_hist_init(&h, store, CAP);
    pod_hist_clear(&h, 10);
    CHECK(pod_hist_oldest(&h) == 10 && pod_hist_next(&h) == 10);
    CHECK(pod_hist_get(&h, 10, &got) == 0);

    memset(&r, 0, sizeof r);
    r.seq = 5; /* before the session: refused */
    CHECK(pod_hist_put(&h, &r) == 0);

    for (uint32_t s = 10; s < 14; ++s) {
        r.seq = s;
        r.t_ms = s * 20;
        CHECK(pod_hist_put(&h, &r) == 1);
    }
    CHECK(pod_hist_oldest(&h) == 10 && pod_hist_next(&h) == 14);
    CHECK(pod_hist_get(&h, 12, &got) == 1 && got.t_ms == 240);
    CHECK(pod_hist_get(&h, 14, &got) == 0); /* not yet recorded */

    /* A hole at 14 and 15 (no row), then 16. Window still starts at 10. */
    r.seq = 16;
    CHECK(pod_hist_put(&h, &r) == 1);
    CHECK(pod_hist_get(&h, 15, &got) == 0);
    CHECK(pod_hist_get(&h, 16, &got) == 1);

    /* Advance far: window is the last CAP seqs. 10..13 and the 14..15 hole age out. */
    for (uint32_t s = 17; s < 30; ++s) {
        r.seq = s;
        CHECK(pod_hist_put(&h, &r) == 1);
    }
    CHECK(pod_hist_oldest(&h) == 22 && pod_hist_next(&h) == 30);
    CHECK(pod_hist_get(&h, 21, &got) == 0);   /* aged out */
    CHECK(pod_hist_get(&h, 22, &got) == 1 && got.seq == 22);
    CHECK(pod_hist_get(&h, 29, &got) == 1);

    /* A late row older than the window is refused and does not clobber a newer slot. */
    r.seq = 13;
    CHECK(pod_hist_put(&h, &r) == 0);
    CHECK(pod_hist_get(&h, 21, &got) == 0);
    CHECK(pod_hist_get(&h, 29, &got) == 1 && got.seq == 29);
}

/* ---- IMU row chunks (codec v2) ---------------------------------------------- */
static uint32_t xs_next(uint32_t *s) {
    uint32_t x = *s;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *s = x;
    return x;
}

static int rows_equal(const pod_row_t *a, const pod_row_t *b, uint32_t n, unsigned n_ch) {
    for (uint32_t i = 0; i < n; ++i) {
        if (a[i].seq != b[i].seq || a[i].t_ms != b[i].t_ms || a[i].flags != b[i].flags ||
            memcmp(a[i].raw, b[i].raw, n_ch * sizeof(int16_t)) != 0) {
            return 0;
        }
        for (unsigned c = n_ch; c < POD_CHANNELS; ++c) {
            if (b[i].raw[c] != 0) return 0; /* unused channels decode as 0 */
        }
        if (b[i].pad != 0) return 0;
    }
    return 1;
}

static int fmt_equal(const pod_chunk_fmt_t *a, const pod_chunk_fmt_t *b) {
    return a->n_ch == b->n_ch && a->accel_shift == b->accel_shift && a->gyro_shift == b->gyro_shift;
}

/* Rewrites the CRC at buf[body_len..body_len+4) so that a damaged body reaches the parser. */
static void recrc(uint8_t *buf, size_t body_len) {
    uint32_t c = pod_crc32(buf, body_len);
    for (int i = 0; i < 4; ++i) buf[body_len + i] = (uint8_t)(c >> (8 * i));
}

/* Rows, format and encoded bytes of chunk vector k, from chunk_vectors.h. */
static void cv_case(int k, pod_row_t *rows, uint32_t *n_out, pod_chunk_fmt_t *fmt,
                    size_t *byte_off) {
    uint32_t row_off = 0, raw_off = 0;
    size_t b_off = 0;
    for (int j = 0; j < k; ++j) {
        row_off += CV_N[j];
        raw_off += CV_N[j] * CV_NCH[j];
        b_off += CV_BLEN[j];
    }
    memset(rows, 0, sizeof(pod_row_t) * POD_CHUNK_MAX_ROWS);
    fmt->n_ch = (uint8_t)CV_NCH[k];
    fmt->accel_shift = (uint8_t)CV_ASH[k];
    fmt->gyro_shift = (uint8_t)CV_GSH[k];
    for (uint32_t i = 0; i < CV_N[k]; ++i) {
        uint32_t g = row_off + i;
        rows[i].seq = CV_SEQ[g];
        rows[i].t_ms = CV_T[g];
        rows[i].flags = CV_FLAGS[g];
        memcpy(rows[i].raw, &CV_RAW[raw_off + i * CV_NCH[k]], CV_NCH[k] * sizeof(int16_t));
    }
    *n_out = CV_N[k];
    *byte_off = b_off;
}

static void test_crc32(void) {
    CHECK(pod_crc32((const uint8_t *)"123456789", 9) == 0xCBF43926u); /* standard check value */
    CHECK(pod_crc32(NULL, 0) == 0u);
    /* Running CRC over split input equals the one-shot CRC (SEGEND on a resumed READ). */
    const uint8_t *m = (const uint8_t *)"123456789";
    int split_ok = 1;
    for (size_t cut = 0; cut <= 9; ++cut) {
        uint32_t c = pod_crc32_update(0, m, cut);
        c = pod_crc32_update(c, m + cut, 9 - cut);
        if (c != 0xCBF43926u) split_ok = 0;
    }
    CHECK(split_ok);
    CHECK(pod_crc32_update(pod_crc32_update(0, m, 4), NULL, 0) == pod_crc32(m, 4));
}

static void test_round_shift(void) {
    /* Shared table (the Python mirror checks the same values). */
    int table_ok = 1;
    for (int i = 0; i < CV_NROUND; ++i) {
        if (pod_round_shift(CV_ROUND_IN[i], CV_ROUND_K[i]) != CV_ROUND_OUT[i]) table_ok = 0;
    }
    CHECK(table_ok);
    /* Round half up, including negative halves. */
    CHECK(pod_round_shift(12, 3) == 2);   /* 1.5 -> 2 */
    CHECK(pod_round_shift(4, 3) == 1);    /* 0.5 -> 1 */
    CHECK(pod_round_shift(-4, 3) == 0);   /* -0.5 -> 0 */
    CHECK(pod_round_shift(-12, 3) == -1); /* -1.5 -> -1 */
    CHECK(pod_round_shift(-13, 3) == -2); /* -1.625 -> -2 */
    CHECK(pod_round_shift(3, 1) == 2 && pod_round_shift(-3, 1) == -1);
    /* Saturation keeps the inverse inside int16. */
    CHECK(pod_round_shift(32767, 3) == 4095 && pod_round_shift(-32768, 3) == -4096);
    CHECK(pod_round_shift(32767, 1) == 16383 && pod_round_shift(-32768, 1) == -16384);
    CHECK(pod_round_shift(32767, 15) == 0 && pod_round_shift(-32768, 15) == -1);
    CHECK(pod_round_shift(-32768, 0) == -32768 && pod_round_shift(1234, 0) == 1234);
    CHECK(pod_round_shift(100, 99) == pod_round_shift(100, 15)); /* k clamped to 15 */
    CHECK(pod_unround(4095, 3) == 32760 && pod_unround(-4096, 3) == -32768);
    CHECK(pod_unround(5000, 3) == 32767 && pod_unround(-5000, 3) == -32768);
    CHECK(pod_unround(-7, 0) == -7 && pod_unround(-1, 15) == -32768);
    /* Exhaustive: error at most 2^(k-1), or the top value saturated downwards. */
    int bad = 0;
    for (unsigned k = 0; k <= 15; ++k) {
        int32_t lo = -(int32_t)(32768u >> k), hi = (int32_t)(32767u >> k);
        for (int32_t v = -32768; v <= 32767; ++v) {
            int16_t r = pod_round_shift((int16_t)v, k);
            int32_t back = pod_unround(r, k);
            int32_t err = v - back;
            int32_t half = k ? (int32_t)(1u << (k - 1)) : 0;
            if (r < lo || r > hi || back != (int32_t)r * (int32_t)(1u << k)) bad++;
            else if (!(err >= -half && err < half + (k ? 0 : 1)) && !(r == hi && err > 0)) bad++;
        }
    }
    CHECK(bad == 0);
}

static void test_chunk_vectors(void) {
    pod_row_t rows[POD_CHUNK_MAX_ROWS], back[POD_CHUNK_MAX_ROWS];
    uint8_t enc[POD_CHUNK_MAX_BYTES];
    pod_chunk_fmt_t fmt, got_fmt;
    for (int k = 0; k < CV_NCASES; ++k) {
        uint32_t n = 0;
        size_t off = 0;
        cv_case(k, rows, &n, &fmt, &off);
        int len = pod_chunk_encode(rows, n, &fmt, enc, sizeof enc);
        CHECK(len == (int)CV_BLEN[k]);
        CHECK(len > 0 && memcmp(enc, &CV_BYTES[off], CV_BLEN[k]) == 0);
        memset(&got_fmt, 0xEE, sizeof got_fmt);
        int got = pod_chunk_decode(&CV_BYTES[off], CV_BLEN[k], back, POD_CHUNK_MAX_ROWS, &got_fmt);
        CHECK(got == (int)n);
        CHECK(got == (int)n && rows_equal(rows, back, n, fmt.n_ch) && fmt_equal(&fmt, &got_fmt));
        CHECK(CV_BYTES[off] == POD_CHUNK_MAGIC);
    }

    uint32_t n = 0;
    size_t off = 0;
    /* Case 1: the seq gap is kept, LINK_LOSS and the reserved 0x04 bit survive on their rows (the codec carries any flag byte). */
    cv_case(1, rows, &n, &fmt, &off);
    CHECK(pod_chunk_decode(&CV_BYTES[off], CV_BLEN[1], back, POD_CHUNK_MAX_ROWS, NULL) == 50);
    CHECK(back[19].seq == 219u && back[20].seq == 222u && back[20].t_ms == 440u);
    CHECK(back[30].flags == POD_FLAG_LINK_LOSS);
    CHECK(back[31].flags == 0);
    CHECK(back[41].flags == (POD_FLAG_LINK_LOSS | POD_FLAG_RESERVED_04));
    /* Case 0 (one pod of gait) must beat raw int16 (12 B per row), case 4 (rounded) more. */
    CHECK(CV_BLEN[0] < 50u * 12u);
    CHECK(CV_BLEN[4] < CV_BLEN[0]);
    /* Case 2: one row with the reserved 0x02 bit. */
    cv_case(2, rows, &n, &fmt, &off);
    CHECK(pod_chunk_decode(&CV_BYTES[off], CV_BLEN[2], back, POD_CHUNK_MAX_ROWS, NULL) == 1);
    CHECK(back[0].flags == POD_FLAG_RESERVED_02 && back[0].seq == 7u && back[0].t_ms == 140u);
    /* Case 3: full-scale swings pick k = 15 (first nibble of the payload, after 14 header,
     * 50 flag and 98 one-byte delta bytes); case 5 picks k = 0 (no flags). */
    cv_case(3, rows, &n, &fmt, &off);
    CHECK((CV_BYTES[off + 14 + 50 + 98] >> 4) == 15);
    CHECK(back[0].seq == 7u); /* untouched by cv_case */
    cv_case(5, rows, &n, &fmt, &off);
    CHECK((CV_BYTES[off + 14 + 98] >> 4) == 0);
    /* Case 4 and 6 carry the shifts; reconstructed counts are within the rounding error. */
    cv_case(4, rows, &n, &fmt, &off);
    CHECK(pod_chunk_decode(&CV_BYTES[off], CV_BLEN[4], back, 50, &got_fmt) == 50);
    CHECK(got_fmt.accel_shift == 3 && got_fmt.gyro_shift == 1 && got_fmt.n_ch == 6);
    CHECK(pod_chunk_shift(&got_fmt, 2) == 3 && pod_chunk_shift(&got_fmt, 3) == 1 &&
          pod_chunk_shift(&got_fmt, 8) == 3 && pod_chunk_shift(&got_fmt, 11) == 1);
}

/* Random rows: slow drift with full-scale jumps on a quarter of the samples. */
static void random_rows(uint32_t *st, pod_row_t *rows, uint32_t n) {
    uint32_t seq = xs_next(st), t = xs_next(st);
    int16_t cur[POD_CHANNELS];
    for (uint32_t c = 0; c < POD_CHANNELS; ++c) cur[c] = (int16_t)xs_next(st);
    for (uint32_t i = 0; i < n; ++i) {
        if (i > 0) {
            uint32_t r = xs_next(st) % 16u;
            seq += (r == 0) ? 1u + xs_next(st) % 1000u : 1u; /* occasional seq gap */
            t += (r == 1) ? xs_next(st) % 5000u : 20u;
        }
        rows[i].seq = seq;
        rows[i].t_ms = t;
        rows[i].flags = (xs_next(st) % 10u == 0u) ? (uint8_t)(xs_next(st) & 0x07u) : 0;
        rows[i].pad = 0;
        for (uint32_t c = 0; c < POD_CHANNELS; ++c) {
            if (xs_next(st) % 4u == 0u) {
                cur[c] = (int16_t)xs_next(st); /* full-scale jump */
            } else {
                int v = (int)cur[c] + (int)(xs_next(st) % 41u) - 20;
                if (v > 32767) v = 32767;
                if (v < -32768) v = -32768;
                cur[c] = (int16_t)v;
            }
            rows[i].raw[c] = cur[c];
        }
    }
}

/* Random format: n_ch 6 or 12 mostly, sometimes any of 1..12; lossless or (3, 1). The
 * rows are rounded with pod_round_shift as the log writer would. */
static void random_fmt(uint32_t *st, pod_row_t *rows, uint32_t n, pod_chunk_fmt_t *fmt) {
    uint32_t r = xs_next(st) % 4u;
    fmt->n_ch = (uint8_t)(r == 0 ? 6u : r == 1 ? 12u : 1u + xs_next(st) % 12u);
    int shifted = (xs_next(st) & 1u) != 0;
    fmt->accel_shift = shifted ? 3u : 0u;
    fmt->gyro_shift = shifted ? 1u : 0u;
    for (uint32_t i = 0; i < n; ++i) {
        for (unsigned c = 0; c < POD_CHANNELS; ++c) {
            rows[i].raw[c] = (c < fmt->n_ch) ? pod_round_shift(rows[i].raw[c], pod_chunk_shift(fmt, c))
                                             : (int16_t)0x5A5A; /* ignored by the encoder */
        }
    }
}

static void test_chunk_random_roundtrip(void) {
    uint32_t st = 0x2545F491u;
    pod_row_t rows[POD_CHUNK_MAX_ROWS], back[POD_CHUNK_MAX_ROWS];
    uint8_t enc[POD_CHUNK_MAX_BYTES];
    int ok = 1, seen6 = 0, seen12 = 0, seen_shift = 0;
    for (int iter = 0; iter < 600; ++iter) {
        uint32_t n = 1u + xs_next(&st) % POD_CHUNK_MAX_ROWS;
        pod_chunk_fmt_t fmt, got;
        random_rows(&st, rows, n);
        random_fmt(&st, rows, n, &fmt);
        seen6 += fmt.n_ch == 6;
        seen12 += fmt.n_ch == 12;
        seen_shift += fmt.accel_shift == 3;
        int len = pod_chunk_encode(rows, n, &fmt, enc, sizeof enc);
        if (len <= 0 || (size_t)len > POD_CHUNK_MAX_BYTES) {
            ok = 0;
            continue;
        }
        if (pod_chunk_decode(enc, (size_t)len, back, POD_CHUNK_MAX_ROWS, &got) != (int)n ||
            !rows_equal(rows, back, n, fmt.n_ch) || !fmt_equal(&fmt, &got)) {
            ok = 0;
        }
        if (pod_chunk_encode(rows, n, &fmt, enc, (size_t)len - 1) != POD_CHUNK_ERR_SPACE) ok = 0;
    }
    CHECK(ok);
    CHECK(seen6 > 50 && seen12 > 50 && seen_shift > 100);
}

/* Worst case: 50 rows, 12 channels, every row flagged, 5-byte deltas and random
 * full-scale values. Must fit POD_CHUNK_MAX_BYTES. */
static void test_chunk_worst_case_size(void) {
    uint32_t st = 0xC0FFEEu;
    pod_row_t rows[POD_CHUNK_MAX_ROWS], back[POD_CHUNK_MAX_ROWS];
    uint8_t enc[POD_CHUNK_MAX_BYTES];
    pod_chunk_fmt_t fmt = {12, 0, 0};
    int max_len = 0, ok = 1;
    for (int iter = 0; iter < 50; ++iter) {
        for (uint32_t i = 0; i < POD_CHUNK_MAX_ROWS; ++i) {
            rows[i].seq = i * 0x80000001u;
            rows[i].t_ms = i * 0xF0000001u;
            rows[i].flags = 0x80u;
            for (unsigned c = 0; c < POD_CHANNELS; ++c) {
                rows[i].raw[c] = (iter & 1) ? (int16_t)xs_next(&st)
                                            : (((i + c + (uint32_t)iter) & 1u) ? 32767 : -32768);
            }
        }
        int len = pod_chunk_encode(rows, POD_CHUNK_MAX_ROWS, &fmt, enc, sizeof enc);
        if (len <= 0 || pod_chunk_decode(enc, (size_t)len, back, 50, NULL) != 50 ||
            !rows_equal(rows, back, 50, 12)) {
            ok = 0;
        }
        if (len > max_len) max_len = len;
    }
    CHECK(ok && max_len <= (int)POD_CHUNK_MAX_BYTES);
}

/* Hand-made chunk: header fields, then `pre` bytes (row flags and deltas), then the
 * payload bits given as a string of '0' / '1' (spaces ignored), zero padded to a byte,
 * then `extra` zero bytes, then a valid CRC. Returns the total length. */
static size_t make_chunk(uint8_t *buf, uint8_t n, uint8_t n_ch, uint8_t flags, uint8_t ash,
                         uint8_t gsh, const uint8_t *pre, size_t pre_len, const char *bits,
                         size_t extra) {
    size_t pos = 0;
    buf[pos++] = POD_CHUNK_MAGIC;
    const uint8_t s0[8] = {7, 0, 0, 0, 140, 0, 0, 0};
    memcpy(buf + pos, s0, 8);
    pos += 8;
    buf[pos++] = n;
    buf[pos++] = n_ch;
    buf[pos++] = flags;
    buf[pos++] = ash;
    buf[pos++] = gsh;
    if (pre_len) memcpy(buf + pos, pre, pre_len);
    pos += pre_len;
    unsigned nb = 0;
    uint8_t acc = 0;
    for (const char *p = bits; *p; ++p) {
        if (*p != '0' && *p != '1') continue;
        acc = (uint8_t)((acc << 1) | (*p == '1'));
        if (++nb == 8) {
            buf[pos++] = acc;
            acc = 0;
            nb = 0;
        }
    }
    if (nb) buf[pos++] = (uint8_t)(acc << (8 - nb));
    memset(buf + pos, 0, extra);
    pos += extra;
    recrc(buf, pos);
    return pos + POD_CHUNK_CRC_SIZE;
}

/* Bit string helpers for make_chunk. */
static char g_bits[512];
static void bits_reset(void) { g_bits[0] = '\0'; }
static void bits_add(uint32_t v, unsigned count) { /* count <= 32 */
    size_t at = strlen(g_bits);
    for (unsigned i = count; i > 0; --i) g_bits[at++] = ((v >> (i - 1)) & 1u) ? '1' : '0';
    g_bits[at] = '\0';
}
static void bits_zeros(unsigned count) {
    size_t at = strlen(g_bits);
    for (unsigned i = 0; i < count; ++i) g_bits[at++] = '0';
    g_bits[at] = '\0';
}

static void test_chunk_rice_paths(void) {
    pod_row_t rows[POD_CHUNK_MAX_ROWS];
    uint8_t buf[256];
    size_t l;
#define DEC(nr) pod_chunk_decode(buf, l, rows, (nr), NULL)
    /* k = 0, u = 0: value 0. */
    l = make_chunk(buf, 1, 1, 0, 0, 0, NULL, 0, "0000 1", 0);
    CHECK(DEC(50) == 1 && rows[0].raw[0] == 0);
    /* Longest unary without escape: 23 zeros then 1 -> u = 23 -> e = -12. */
    bits_reset(); bits_add(0, 4); bits_zeros(23); bits_add(1, 1);
    l = make_chunk(buf, 1, 1, 0, 0, 0, NULL, 0, g_bits, 0);
    CHECK(DEC(50) == 1 && rows[0].raw[0] == -12);
    /* First escape: 24 zeros, then u = 24 in 18 bits -> e = 12. */
    bits_reset(); bits_add(0, 4); bits_zeros(24); bits_add(24, 18);
    l = make_chunk(buf, 1, 1, 0, 0, 0, NULL, 0, g_bits, 0);
    CHECK(DEC(50) == 1 && rows[0].raw[0] == 12);
    /* Non-canonical escape (u = 23 could be written in unary). */
    bits_reset(); bits_add(0, 4); bits_zeros(24); bits_add(23, 18);
    l = make_chunk(buf, 1, 1, 0, 0, 0, NULL, 0, g_bits, 0);
    CHECK(DEC(50) == POD_CHUNK_ERR_CODE);
    /* Escape payload cut short: 24 zeros then only 10 bits (+2 pad) before the CRC. */
    bits_reset(); bits_add(0, 4); bits_zeros(24); bits_zeros(10);
    l = make_chunk(buf, 1, 1, 0, 0, 0, NULL, 0, g_bits, 0);
    CHECK(DEC(50) == POD_CHUNK_ERR_TRUNC);
    /* Unary running off the end: only zeros after k. */
    l = make_chunk(buf, 1, 1, 0, 0, 0, NULL, 0, "0000 000000000000", 0);
    CHECK(DEC(50) == POD_CHUNK_ERR_TRUNC);
    /* Many zeros: escape reads u = 0, non-canonical, rejected after bounded work. */
    bits_reset(); bits_add(0, 4); bits_zeros(200);
    l = make_chunk(buf, 1, 1, 0, 0, 0, NULL, 0, g_bits, 0);
    CHECK(DEC(50) == POD_CHUNK_ERR_CODE);
    /* Largest escape value: u = 2^18 - 1 -> e = -131072, outside int16. */
    bits_reset(); bits_add(0, 4); bits_zeros(24); bits_add(0x3FFFFu, 18);
    l = make_chunk(buf, 1, 1, 0, 0, 0, NULL, 0, g_bits, 0);
    CHECK(DEC(50) == POD_CHUNK_ERR_RANGE);
    /* Range limits: u = 65535 -> -32768 ok, u = 65536 -> 32768 rejected. */
    bits_reset(); bits_add(0, 4); bits_zeros(24); bits_add(65535, 18);
    l = make_chunk(buf, 1, 1, 0, 0, 0, NULL, 0, g_bits, 0);
    CHECK(DEC(50) == 1 && rows[0].raw[0] == -32768);
    bits_reset(); bits_add(0, 4); bits_zeros(24); bits_add(65536, 18);
    l = make_chunk(buf, 1, 1, 0, 0, 0, NULL, 0, g_bits, 0);
    CHECK(DEC(50) == POD_CHUNK_ERR_RANGE);
    /* Shifted range: accel shift 3 allows [-4096, 4095]. u = 8190 -> 4095, 8192 -> 4096. */
    bits_reset(); bits_add(0, 4); bits_zeros(24); bits_add(8190, 18);
    l = make_chunk(buf, 1, 1, 0, 3, 0, NULL, 0, g_bits, 0);
    CHECK(DEC(50) == 1 && rows[0].raw[0] == 4095);
    bits_reset(); bits_add(0, 4); bits_zeros(24); bits_add(8192, 18);
    l = make_chunk(buf, 1, 1, 0, 3, 0, NULL, 0, g_bits, 0);
    CHECK(DEC(50) == POD_CHUNK_ERR_RANGE);
    /* k = 15: unary 0 then 15 low bits. u = 32767 -> e = -16384. */
    bits_reset(); bits_add(15, 4); bits_add(1, 1); bits_add(0x7FFF, 15);
    l = make_chunk(buf, 1, 1, 0, 0, 0, NULL, 0, g_bits, 0);
    CHECK(DEC(50) == 1 && rows[0].raw[0] == -16384);
    /* k = 15: largest unary (q = 23) gives u >= 753664, outside int16. */
    bits_reset(); bits_add(15, 4); bits_zeros(23); bits_add(1, 1); bits_add(0, 15);
    l = make_chunk(buf, 1, 1, 0, 0, 0, NULL, 0, g_bits, 0);
    CHECK(DEC(50) == POD_CHUNK_ERR_RANGE);
    /* k = 15: any escape is non-canonical (18 bits cannot reach q = 24). */
    bits_reset(); bits_add(15, 4); bits_zeros(24); bits_add(0x3FFFFu, 18);
    l = make_chunk(buf, 1, 1, 0, 0, 0, NULL, 0, g_bits, 0);
    CHECK(DEC(50) == POD_CHUNK_ERR_CODE);
    /* k cut short; empty payload. */
    l = make_chunk(buf, 1, 1, 0, 0, 0, NULL, 0, "", 0);
    CHECK(DEC(50) == POD_CHUNK_ERR_TRUNC);
    /* Padding must be zero; no bytes after the payload. */
    l = make_chunk(buf, 1, 1, 0, 0, 0, NULL, 0, "0000 1 001", 0);
    CHECK(DEC(50) == POD_CHUNK_ERR_TRAILING);
    l = make_chunk(buf, 1, 1, 0, 0, 0, NULL, 0, "0000 1", 1);
    CHECK(DEC(50) == POD_CHUNK_ERR_TRAILING);
    /* Exactly 8 payload bits, no padding: k = 0, then u = 0 and u = 1 for two channels... */
    l = make_chunk(buf, 1, 2, 0, 0, 0, NULL, 0, "0000 1 0000 01 0", 0);
    CHECK(DEC(50) == 1 && rows[0].raw[0] == 0 && rows[0].raw[1] == -1);
    /* Second-order prediction: three rows 10, 13, 20 -> e = 10, 3, 4 (k = 0). */
    const uint8_t d2[4] = {1, 20, 1, 20};
    bits_reset(); bits_add(0, 4);
    bits_zeros(20); bits_add(1, 1); /* zigzag 10 = 20 */
    bits_zeros(6); bits_add(1, 1);  /* zigzag 3 = 6 */
    bits_zeros(8); bits_add(1, 1);  /* zigzag 4 = 8 */
    l = make_chunk(buf, 3, 1, 0, 0, 0, d2, sizeof d2, g_bits, 0);
    CHECK(DEC(50) == 3 && rows[0].raw[0] == 10 && rows[1].raw[0] == 13 && rows[2].raw[0] == 20);
    CHECK(rows[1].seq == 8 && rows[2].seq == 9 && rows[2].t_ms == 180);
#undef DEC
}

static void test_chunk_errors(void) {
    pod_row_t rows[POD_CHUNK_MAX_ROWS];
    uint8_t buf[POD_CHUNK_MAX_BYTES + 8];
    uint32_t n = 0;
    size_t off = 0;
    pod_chunk_fmt_t fmt;
    cv_case(0, rows, &n, &fmt, &off);
    uint8_t enc[POD_CHUNK_MAX_BYTES];
    int len = (int)CV_BLEN[0];
    memcpy(enc, &CV_BYTES[off], (size_t)len);

    /* Encoder argument and space checks. */
    CHECK(pod_chunk_encode(rows, 0, &fmt, enc, sizeof enc) == POD_CHUNK_ERR_ARG);
    CHECK(pod_chunk_encode(rows, 51, &fmt, enc, sizeof enc) == POD_CHUNK_ERR_ARG);
    CHECK(pod_chunk_encode(NULL, 1, &fmt, enc, sizeof enc) == POD_CHUNK_ERR_ARG);
    CHECK(pod_chunk_encode(rows, 1, NULL, enc, sizeof enc) == POD_CHUNK_ERR_ARG);
    CHECK(pod_chunk_encode(rows, 1, &fmt, NULL, sizeof enc) == POD_CHUNK_ERR_ARG);
    pod_chunk_fmt_t badf = {0, 0, 0};
    CHECK(pod_chunk_encode(rows, 1, &badf, enc, sizeof enc) == POD_CHUNK_ERR_ARG);
    badf.n_ch = 13;
    CHECK(pod_chunk_encode(rows, 1, &badf, enc, sizeof enc) == POD_CHUNK_ERR_ARG);
    badf.n_ch = 6;
    badf.gyro_shift = 16;
    CHECK(pod_chunk_encode(rows, 1, &badf, enc, sizeof enc) == POD_CHUNK_ERR_ARG);
    CHECK(pod_chunk_encode(rows, 50, &fmt, enc, (size_t)len - 1) == POD_CHUNK_ERR_SPACE);
    CHECK(pod_chunk_encode(rows, 50, &fmt, enc, 0) == POD_CHUNK_ERR_SPACE);
    CHECK(pod_chunk_encode(rows, 50, &fmt, enc, (size_t)len) == len);
    /* Encoder refuses values that the decoder would refuse (outside the shifted range). */
    pod_row_t one;
    memset(&one, 0, sizeof one);
    pod_chunk_fmt_t sh = {6, 3, 1};
    one.raw[0] = 4095;
    one.raw[1] = -4096;
    one.raw[3] = 16383;
    one.raw[4] = -16384;
    CHECK(pod_chunk_encode(&one, 1, &sh, enc, sizeof enc) > 0);
    one.raw[0] = 4096;
    CHECK(pod_chunk_encode(&one, 1, &sh, enc, sizeof enc) == POD_CHUNK_ERR_RANGE);
    one.raw[0] = 0;
    one.raw[4] = -16385;
    CHECK(pod_chunk_encode(&one, 1, &sh, enc, sizeof enc) == POD_CHUNK_ERR_RANGE);
    memcpy(enc, &CV_BYTES[off], (size_t)len);

    /* Bad CRC: any single flipped bit, in the body or in the CRC itself. */
    int crc_ok = 1;
    for (int j = 0; j < len; ++j) {
        enc[j] ^= 0x10;
        if (pod_chunk_decode(enc, (size_t)len, rows, 50, NULL) != POD_CHUNK_ERR_CRC) crc_ok = 0;
        enc[j] ^= 0x10;
    }
    CHECK(crc_ok);

    /* Truncation with a valid CRC over the shorter body: the parser must run out of bytes. */
    int trunc_ok = 1;
    for (int c = 0; c < CV_NCASES; ++c) {
        cv_case(c, rows, &n, &fmt, &off);
        for (size_t k = POD_CHUNK_HEADER_SIZE; k + POD_CHUNK_CRC_SIZE < CV_BLEN[c]; ++k) {
            memcpy(buf, &CV_BYTES[off], k);
            recrc(buf, k);
            if (pod_chunk_decode(buf, k + POD_CHUNK_CRC_SIZE, rows, 50, NULL) != POD_CHUNK_ERR_TRUNC) {
                trunc_ok = 0;
            }
        }
    }
    CHECK(trunc_ok);
    cv_case(0, rows, &n, &fmt, &off);
    CHECK(pod_chunk_decode(enc, 0, rows, 50, NULL) == POD_CHUNK_ERR_TRUNC);
    CHECK(pod_chunk_decode(enc, 17, rows, 50, NULL) == POD_CHUNK_ERR_TRUNC);
    CHECK(pod_chunk_decode(NULL, 18, rows, 50, NULL) == POD_CHUNK_ERR_ARG);
    CHECK(pod_chunk_decode(enc, (size_t)len, NULL, 50, NULL) == POD_CHUNK_ERR_ARG);

    /* Header fields: row count, magic, channel count and shifts. */
    struct { int at; uint8_t v; int rc; } hdr[] = {
        {9, 0, POD_CHUNK_ERR_COUNT},    {9, 51, POD_CHUNK_ERR_COUNT},
        {0, 0x01, POD_CHUNK_ERR_FORMAT}, {0, 0x03, POD_CHUNK_ERR_FORMAT},
        {10, 0, POD_CHUNK_ERR_FORMAT},   {10, 13, POD_CHUNK_ERR_FORMAT},
        {12, 16, POD_CHUNK_ERR_FORMAT},  {13, 255, POD_CHUNK_ERR_FORMAT},
    };
    int hdr_ok = 1;
    for (size_t h = 0; h < sizeof hdr / sizeof hdr[0]; ++h) {
        memcpy(buf, enc, (size_t)len);
        buf[hdr[h].at] = hdr[h].v;
        recrc(buf, (size_t)len - 4);
        if (pod_chunk_decode(buf, (size_t)len, rows, 50, NULL) != hdr[h].rc) hdr_ok = 0;
    }
    CHECK(hdr_ok);
    CHECK(pod_chunk_decode(enc, (size_t)len, rows, 49, NULL) == POD_CHUNK_ERR_COUNT);
    CHECK(pod_chunk_decode(enc, (size_t)len, rows, 0, NULL) == POD_CHUNK_ERR_COUNT);
    /* A header that says 12 channels when 6 were written runs out of payload. */
    memcpy(buf, enc, (size_t)len);
    buf[10] = 12;
    recrc(buf, (size_t)len - 4);
    CHECK(pod_chunk_decode(buf, (size_t)len, rows, 50, NULL) == POD_CHUNK_ERR_TRUNC);

    /* Row flags: with flags set, the per-row flag bytes come first. */
    const uint8_t f02[1] = {0x02}, f01[1] = {0x01};
    size_t l = make_chunk(buf, 1, 1, 0x02, 0, 0, f02, 1, "0000 1", 0);
    CHECK(pod_chunk_decode(buf, l, rows, 50, NULL) == 1 && rows[0].flags == 0x02);
    l = make_chunk(buf, 1, 1, 0x01, 0, 0, f02, 1, "0000 1", 0); /* OR disagrees */
    CHECK(pod_chunk_decode(buf, l, rows, 50, NULL) == POD_CHUNK_ERR_FLAGS);
    l = make_chunk(buf, 1, 1, 0x01, 0, 0, f01, 1, "0000 1", 0);
    CHECK(pod_chunk_decode(buf, l, rows, 50, NULL) == 1 && (rows[0].flags & POD_FLAG_LINK_LOSS));
    l = make_chunk(buf, 1, 1, 0x01, 0, 0, NULL, 0, "", 0); /* flag byte missing */
    CHECK(pod_chunk_decode(buf, l, rows, 50, NULL) == POD_CHUNK_ERR_TRUNC);

    /* Delta varints: non-minimal, over-long, 5th byte too big; the largest valid. */
    const uint8_t nonmin[3] = {0x80, 0x00, 20};
    const uint8_t overlong[6] = {0x80, 0x80, 0x80, 0x80, 0x80, 0x01};
    const uint8_t fifth[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0x1F, 20};
    const uint8_t maxv[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0x0F, 20};
    l = make_chunk(buf, 2, 1, 0, 0, 0, nonmin, sizeof nonmin, "0000 1 1", 0);
    CHECK(pod_chunk_decode(buf, l, rows, 50, NULL) == POD_CHUNK_ERR_VARINT);
    l = make_chunk(buf, 2, 1, 0, 0, 0, overlong, sizeof overlong, "0000 1 1", 0);
    CHECK(pod_chunk_decode(buf, l, rows, 50, NULL) == POD_CHUNK_ERR_VARINT);
    l = make_chunk(buf, 2, 1, 0, 0, 0, fifth, sizeof fifth, "0000 1 1", 0);
    CHECK(pod_chunk_decode(buf, l, rows, 50, NULL) == POD_CHUNK_ERR_VARINT);
    l = make_chunk(buf, 2, 1, 0, 0, 0, maxv, sizeof maxv, "0000 1 1", 0);
    CHECK(pod_chunk_decode(buf, l, rows, 50, NULL) == 2 && rows[1].seq == 6u &&
          rows[1].t_ms == 160u);
}

/* Mutated chunks and random bytes: the decoder must return cleanly and never read past
 * len. ASan is not available on every host, so each input is copied flush against a
 * PROT_NONE guard page: any read beyond len faults. */
static void test_chunk_fuzz(void) {
    long page = sysconf(_SC_PAGESIZE);
    size_t span = 2u * (size_t)page;
    while (span - (size_t)page < POD_CHUNK_MAX_BYTES) span += (size_t)page;
    uint8_t *map = mmap(NULL, span, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    CHECK(map != MAP_FAILED);
    if (map == MAP_FAILED) return;
    uint8_t *guard = map + span - (size_t)page;
    CHECK(mprotect(guard, (size_t)page, PROT_NONE) == 0);

    uint32_t st = 0x9E3779B9u;
    pod_row_t rows[POD_CHUNK_MAX_ROWS];
    uint8_t enc[POD_CHUNK_MAX_BYTES];
    int bad_rc = 0, ok_rc = 0, err_rc = 0;
    for (int iter = 0; iter < 2000; ++iter) {
        uint32_t n = 1u + xs_next(&st) % POD_CHUNK_MAX_ROWS;
        pod_row_t src[POD_CHUNK_MAX_ROWS];
        pod_chunk_fmt_t fmt;
        random_rows(&st, src, n);
        random_fmt(&st, src, n, &fmt);
        int len = pod_chunk_encode(src, n, &fmt, enc, sizeof enc);
        if (len <= 0) {
            bad_rc++;
            continue;
        }

        uint8_t work[POD_CHUNK_MAX_BYTES];
        size_t wl = (size_t)len;
        memcpy(work, enc, wl);
        switch (iter % 5) {
        case 0: { /* flip random bits in the body and fix the CRC */
            int flips = 1 + (int)(xs_next(&st) % 3u);
            for (int f = 0; f < flips; ++f) {
                size_t pos = xs_next(&st) % (wl - 4);
                work[pos] ^= (uint8_t)(1u << (xs_next(&st) % 8u));
            }
            recrc(work, wl - 4);
            break;
        }
        case 1: /* truncate to a random length and fix the CRC */
            wl = xs_next(&st) % (wl + 1);
            if (wl >= POD_CHUNK_HEADER_SIZE + POD_CHUNK_CRC_SIZE) recrc(work, wl - 4);
            break;
        case 2: /* random header bytes (counts, flags, shifts, seq, t) and fix the CRC */
            for (int h = 0; h < (int)POD_CHUNK_HEADER_SIZE; ++h) {
                if (xs_next(&st) % 3u == 0u) work[h] = (uint8_t)xs_next(&st);
            }
            recrc(work, wl - 4);
            break;
        case 3: /* random payload bytes after a valid header, CRC fixed */
            for (size_t j = POD_CHUNK_HEADER_SIZE; j + 4 < wl; ++j) {
                if (xs_next(&st) % 2u == 0u) work[j] = (uint8_t)xs_next(&st);
            }
            recrc(work, wl - 4);
            break;
        default: /* plain random bytes, usually failing the CRC */
            wl = xs_next(&st) % 120u;
            for (size_t j = 0; j < wl; ++j) work[j] = (uint8_t)xs_next(&st);
            break;
        }

        uint8_t *in = guard - wl;
        if (wl) memcpy(in, work, wl);
        uint32_t max_rows = xs_next(&st) % (POD_CHUNK_MAX_ROWS + 2u);
        pod_chunk_fmt_t got;
        int rc = pod_chunk_decode(in, wl, rows, max_rows, &got);
        if (rc > 0) {
            ok_rc++;
            if (rc > (int)POD_CHUNK_MAX_ROWS || (uint32_t)rc > max_rows || got.n_ch < 1 ||
                got.n_ch > 12) {
                bad_rc++;
            }
        } else if (rc == 0 || rc < POD_CHUNK_ERR_CODE) {
            bad_rc++; /* every failure is a negative POD_CHUNK_ERR_* code */
        } else {
            err_rc++;
        }
    }
    munmap(map, span);
    CHECK(bad_rc == 0);
    CHECK(ok_rc > 0 && err_rc > 0);
}

/* ---- setup: pairing blob, calibration, markers, lateness, records --------------- */
/* Shared with tech/iot/tests/test_ble_share.py (read from this file by name). Version 1,
 * role thigh, channel 6, pmk 0x01..0x10, lmk 0x21..0x30, thigh 24:6f:28:00:00:01,
 * shank 24:6f:28:00:00:02. */
static const uint8_t V_PROV_BLOB[47] = {
    0x01, 0x01, 0x06,
    0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0A, 0x0B, 0x0C, 0x0D, 0x0E, 0x0F, 0x10,
    0x21, 0x22, 0x23, 0x24, 0x25, 0x26, 0x27, 0x28, 0x29, 0x2A, 0x2B, 0x2C, 0x2D, 0x2E, 0x2F, 0x30,
    0x24, 0x6F, 0x28, 0x00, 0x00, 0x01,
    0x24, 0x6F, 0x28, 0x00, 0x00, 0x02};

static void make_prov(pod_prov_t *p) {
    memset(p, 0, sizeof *p);
    p->version = POD_PROV_VERSION;
    p->role = POD_SEG_ROLE_THIGH;
    p->channel = 6;
    for (int i = 0; i < 16; ++i) {
        p->pmk[i] = (uint8_t)(i + 1);
        p->lmk[i] = (uint8_t)(0x21 + i);
    }
    const uint8_t t[6] = {0x24, 0x6F, 0x28, 0, 0, 1}, k[6] = {0x24, 0x6F, 0x28, 0, 0, 2};
    memcpy(p->thigh_mac, t, 6);
    memcpy(p->shank_mac, k, 6);
}

static void test_prov_blob(void) {
    pod_prov_t p, q;
    uint8_t blob[64];
    make_prov(&p);
    CHECK(pod_prov_pack(blob, sizeof blob, &p) == (int)POD_PROV_BLOB_LEN);
    CHECK(memcmp(blob, V_PROV_BLOB, sizeof V_PROV_BLOB) == 0);
    CHECK(pod_prov_pack(blob, 46, &p) == -1);
    CHECK(POD_BLE_LEN_PROVISION == 1u + POD_PROV_BLOB_LEN);
    CHECK(POD_BLE_LEN_PROVISION <= POD_BLE_CONTROL_MAX);
    CHECK(POD_BLE_LEN_OTA_WRITE_MAX <= POD_BLE_CONTROL_MAX && POD_BLE_LEN_OTA_WRITE_MAX <= 244u);

    /* good blob, with and without the own-MAC check */
    memset(&q, 0xEE, sizeof q);
    CHECK(pod_prov_parse(V_PROV_BLOB, 47, POD_SEG_ROLE_THIGH, p.thigh_mac, &q) == 0);
    CHECK(memcmp(&q, &p, sizeof p) == 0);
    CHECK(pod_prov_peer_mac(&q) == q.shank_mac);
    CHECK(pod_prov_parse(V_PROV_BLOB, 47, POD_SEG_ROLE_THIGH, NULL, &q) == 0);
    /* wrong role: blob for the thigh sent to a shank */
    memset(&q, 0xEE, sizeof q);
    CHECK(pod_prov_parse(V_PROV_BLOB, 47, POD_SEG_ROLE_SHANK, NULL, &q) == POD_PROV_ERR_ROLE);
    CHECK(q.version == 0xEE); /* untouched on failure */
    CHECK(pod_prov_parse(V_PROV_BLOB, 47, 0, NULL, &q) == POD_PROV_ERR_ROLE);
    /* the shank's own blob */
    memcpy(blob, V_PROV_BLOB, 47);
    blob[1] = POD_SEG_ROLE_SHANK;
    CHECK(pod_prov_parse(blob, 47, POD_SEG_ROLE_SHANK, p.shank_mac, &q) == 0);
    CHECK(pod_prov_peer_mac(&q) == q.thigh_mac && q.thigh_mac[5] == 1);
    CHECK(pod_prov_parse(blob, 47, POD_SEG_ROLE_SHANK, p.thigh_mac, &q) == POD_PROV_ERR_OWN_MAC);
    /* wrong length */
    CHECK(pod_prov_parse(V_PROV_BLOB, 46, POD_SEG_ROLE_THIGH, NULL, &q) == POD_PROV_ERR_LEN);
    CHECK(pod_prov_parse(blob, 48, POD_SEG_ROLE_SHANK, NULL, &q) == POD_PROV_ERR_LEN);
    CHECK(pod_prov_parse(NULL, 47, POD_SEG_ROLE_THIGH, NULL, &q) == POD_PROV_ERR_LEN);
    /* version */
    memcpy(blob, V_PROV_BLOB, 47);
    blob[0] = 2;
    CHECK(pod_prov_parse(blob, 47, POD_SEG_ROLE_THIGH, NULL, &q) == POD_PROV_ERR_VERSION);
    /* bad channel */
    memcpy(blob, V_PROV_BLOB, 47);
    blob[2] = 0;
    CHECK(pod_prov_parse(blob, 47, POD_SEG_ROLE_THIGH, NULL, &q) == POD_PROV_ERR_CHANNEL);
    blob[2] = 14;
    CHECK(pod_prov_parse(blob, 47, POD_SEG_ROLE_THIGH, NULL, &q) == POD_PROV_ERR_CHANNEL);
    blob[2] = 13;
    CHECK(pod_prov_parse(blob, 47, POD_SEG_ROLE_THIGH, NULL, &q) == 0);
    /* all-zero keys */
    memcpy(blob, V_PROV_BLOB, 47);
    memset(blob + 3, 0, 16);
    CHECK(pod_prov_parse(blob, 47, POD_SEG_ROLE_THIGH, NULL, &q) == POD_PROV_ERR_KEY);
    memcpy(blob, V_PROV_BLOB, 47);
    memset(blob + 19, 0, 16);
    CHECK(pod_prov_parse(blob, 47, POD_SEG_ROLE_THIGH, NULL, &q) == POD_PROV_ERR_KEY);
    /* MACs: zero, multicast, equal */
    memcpy(blob, V_PROV_BLOB, 47);
    memset(blob + 41, 0, 6);
    CHECK(pod_prov_parse(blob, 47, POD_SEG_ROLE_THIGH, NULL, &q) == POD_PROV_ERR_MAC);
    memcpy(blob, V_PROV_BLOB, 47);
    blob[35] = 0x25; /* multicast bit */
    CHECK(pod_prov_parse(blob, 47, POD_SEG_ROLE_THIGH, NULL, &q) == POD_PROV_ERR_MAC);
    memcpy(blob, V_PROV_BLOB, 47);
    memcpy(blob + 41, blob + 35, 6);
    CHECK(pod_prov_parse(blob, 47, POD_SEG_ROLE_THIGH, NULL, &q) == POD_PROV_ERR_MAC);
    /* wipe */
    pod_prov_wipe(&q);
    CHECK(q.version == 0 && q.pmk[0] == 0 && q.lmk[15] == 0 && q.shank_mac[5] == 0);
}

/* Deterministic noise in [-amp, amp]. */
static uint32_t cal_rng = 12345u;
static int noise(int amp) {
    cal_rng = cal_rng * 1103515245u + 12345u;
    return (int)((cal_rng >> 16) % (uint32_t)(2 * amp + 1)) - amp;
}

static void cal_fill(pod_cal_acc_t *a, uint32_t n, const int base[6], int accel_amp, int gyro_amp) {
    pod_cal_acc_init(a);
    for (uint32_t i = 0; i < n; ++i) {
        int16_t raw[6];
        for (int c = 0; c < 6; ++c) raw[c] = (int16_t)(base[c] + noise(c < 3 ? accel_amp : gyro_amp));
        pod_cal_acc_add(a, raw);
    }
}

static void test_calibration(void) {
    pod_cal_acc_t a;
    pod_cal_result_t r;
    /* still, tilted (gravity mostly on -y and +z), 5 s, with a 3 % scale error and gyro bias */
    const int still[6] = {300, -6000, 5900, -40, 25, 7};
    cal_fill(&a, 250, still, 20, 2);
    CHECK(a.n == 250);
    CHECK(pod_cal_compute(&a, 200, &r) == POD_CAL_OK && r.status == POD_CAL_OK);
    CHECK(r.n == 250);
    CHECK(r.gyro_bias[0] == -40 && r.gyro_bias[1] == 25 && r.gyro_bias[2] == 7);
    CHECK(r.gyro_std[0] > 0.5f && r.gyro_std[0] < 2.0f);
    CHECK(r.accel_std[1] > 8.0f && r.accel_std[1] < 16.0f); /* uniform +/-20: 11.8 */
    double norm = sqrt(300.0 * 300 + 6000.0 * 6000 + 5900.0 * 5900);
    CHECK(fabs(r.accel_norm - norm) < 3.0);
    /* corrected = mean - offset has magnitude 8192 along the measured direction */
    double cx = 300 - r.accel_offset[0], cy = -6000 - r.accel_offset[1], cz = 5900 - r.accel_offset[2];
    CHECK(fabs(sqrt(cx * cx + cy * cy + cz * cz) - 8192.0) < 4.0);
    CHECK(fabs(cy / cz - (-6000.0 / 5900.0)) < 0.002);
    /* |m| > 1 g: the offset points along m (corrected = raw - offset is shorter) */
    CHECK(r.accel_offset[0] > 0 && r.accel_offset[1] < 0 && r.accel_offset[2] > 0);

    /* exact: gravity on +x only, |m| = 8000 -> offset -192 on x */
    const int flat[6] = {8000, 0, 0, 0, 0, 0};
    cal_fill(&a, 100, flat, 0, 0);
    CHECK(pod_cal_compute(&a, 100, &r) == POD_CAL_OK);
    CHECK(r.accel_offset[0] == -192 && r.accel_offset[1] == 0 && r.accel_offset[2] == 0);
    CHECK(r.accel_std[0] == 0.0f && r.gyro_std[2] == 0.0f && r.accel_norm == 8000.0f);

    /* moving: gyro swings of +/-300 counts (about 4.6 deg/s) */
    cal_fill(&a, 250, still, 20, 300);
    CHECK(pod_cal_compute(&a, 200, &r) == POD_CAL_GYRO_MOVING);
    CHECK(r.gyro_std[0] > POD_CAL_GYRO_STD_MAX);
    /* moving: accel shaken (+/-700 counts) but gyro quiet */
    cal_fill(&a, 250, still, 700, 2);
    CHECK(pod_cal_compute(&a, 200, &r) == POD_CAL_ACCEL_MOVING);
    /* a slow rotation: gyro steady at 2000 counts/s mean but the accel drifts a lot */
    pod_cal_acc_init(&a);
    for (int i = 0; i < 250; ++i) {
        double ang = i * 0.01;
        int16_t raw[6] = {(int16_t)(8192 * sin(ang)), 0, (int16_t)(8192 * cos(ang)), 0, 2000, 0};
        pod_cal_acc_add(&a, raw);
    }
    CHECK(pod_cal_compute(&a, 200, &r) == POD_CAL_ACCEL_MOVING);
    /* |a| far from 1 g (free fall-ish, or a wrong range setting) */
    const int light[6] = {0, 0, 4096, 0, 0, 0};
    cal_fill(&a, 250, light, 10, 1);
    CHECK(pod_cal_compute(&a, 200, &r) == POD_CAL_GRAVITY);
    const int heavy[6] = {0, 0, 16384, 0, 0, 0};
    cal_fill(&a, 250, heavy, 10, 1);
    CHECK(pod_cal_compute(&a, 200, &r) == POD_CAL_GRAVITY);
    /* too few samples, and none */
    cal_fill(&a, 50, still, 20, 2);
    CHECK(pod_cal_compute(&a, 200, &r) == POD_CAL_FEW_SAMPLES && r.n == 50);
    pod_cal_acc_init(&a);
    CHECK(pod_cal_compute(&a, 0, &r) == POD_CAL_FEW_SAMPLES);
    /* extremes do not overflow: 500 samples at -32768 */
    pod_cal_acc_init(&a);
    for (int i = 0; i < 500; ++i) {
        int16_t raw[6] = {-32768, -32768, -32768, -32768, -32768, -32768};
        pod_cal_acc_add(&a, raw);
    }
    CHECK(pod_cal_compute(&a, 1, &r) == POD_CAL_GRAVITY && r.accel_std[0] == 0.0f);
    CHECK(r.gyro_bias[0] == -32768);

    /* stored record and the segment header */
    pod_cal_rec_t rec = {7, {-40, 25, 7}, {-192, 3, -1}, 1760000000u}, back;
    uint8_t buf[POD_CAL_REC_LEN];
    CHECK(pod_cal_rec_put(buf, sizeof buf, &rec) == (int)POD_CAL_REC_LEN);
    CHECK(buf[0] == POD_CAL_REC_FORMAT && buf[1] == 7 && buf[3] == (uint8_t)(-40 & 0xFF));
    CHECK(pod_cal_rec_put(buf, 18, &rec) == -1);
    memset(&back, 0, sizeof back);
    CHECK(pod_cal_rec_get(buf, sizeof buf, &back) == 0);
    CHECK(memcmp(&back, &rec, sizeof rec) == 0);
    buf[0] = 9;
    CHECK(pod_cal_rec_get(buf, sizeof buf, &back) == -1);
    CHECK(pod_cal_rec_get(buf, 18, &back) == -1);
    pod_seg_header_t h;
    pod_seg_header_defaults(&h);
    h.calib_offset[4] = 99;
    pod_cal_to_header(&rec, &h);
    CHECK(h.calib_version == 7 && h.calib_offset[0] == -192 && h.calib_offset[2] == -1);
    CHECK(h.calib_offset[4] == 0 && h.gyro_bias[0] == -40 && h.gyro_bias[2] == 7);
    uint8_t head[POD_SEG_HEADER_SIZE];
    pod_seg_header_t h2;
    h.role = 1;
    CHECK(pod_seg_header_put(head, sizeof head, &h) == (int)POD_SEG_HEADER_SIZE);
    CHECK(pod_seg_header_get(head, sizeof head, &h2) == 0);
    CHECK(h2.calib_version == 7 && h2.calib_offset[0] == -192 && h2.gyro_bias[1] == 25);
}

static void test_marks(void) {
    pod_mark_t m = {0, 0};
    CHECK(pod_mark_flag(POD_MARK_STANDING_ZERO) == POD_FLAG_MARK_ZERO);
    CHECK(pod_mark_flag(POD_MARK_MARKER) == POD_FLAG_MARK_MARKER);
    CHECK(pod_mark_flag(0) == 0 && pod_mark_flag(3) == 0);
    CHECK((POD_FLAG_MARK_ZERO & (POD_FLAG_LINK_LOSS | POD_FLAG_RESERVED_02 | POD_FLAG_RESERVED_04 |
                                 POD_FLAG_LOG_DROP)) == 0);
    CHECK(pod_mark_take(&m, 5) == 0);
    m.seq = 100;
    m.flags = pod_mark_flag(POD_MARK_STANDING_ZERO);
    CHECK(pod_mark_take(&m, 98) == 0); /* an older row still pending in the pairer */
    CHECK(pod_mark_take(&m, 99) == 0);
    CHECK(pod_mark_take(&m, 101) == POD_FLAG_MARK_ZERO); /* seq 100 was lost: the next row */
    CHECK(pod_mark_take(&m, 102) == 0);                   /* only once */
    /* the flag survives the codec (a chunk carries per-row flags) */
    pod_row_t rows[3], back[3];
    memset(rows, 0, sizeof rows);
    for (int i = 0; i < 3; ++i) {
        rows[i].seq = 200u + (uint32_t)i;
        rows[i].t_ms = rows[i].seq * 20u;
        rows[i].raw[2] = 1000;
    }
    rows[1].flags = POD_FLAG_MARK_MARKER;
    pod_chunk_fmt_t fmt = {6, 3, 1};
    uint8_t enc[POD_CHUNK_MAX_BYTES];
    int k = pod_chunk_encode(rows, 3, &fmt, enc, sizeof enc);
    CHECK(k > 0);
    CHECK(pod_chunk_decode(enc, (size_t)k, back, 3, NULL) == 3);
    CHECK(back[0].flags == 0 && back[1].flags == POD_FLAG_MARK_MARKER && back[2].flags == 0);
}

static void test_lateness(void) {
    pod_late_t l;
    pod_late_init(&l, 1000000, 20000);
    CHECK(pod_late_update(&l, 0, 1020000) == 0);  /* on time */
    CHECK(pod_late_update(&l, 1, 1039000) == 0);  /* early */
    CHECK(pod_late_update(&l, 2, 1060300) == 300);
    CHECK(l.count == 0 && l.max_us == 300);
    /* a 45 ms flash stall: tick 3 runs late, then 4 and 5 catch up */
    CHECK(pod_late_update(&l, 3, 1125000) == 45000);
    CHECK(pod_late_update(&l, 4, 1125100) == 25100);
    CHECK(pod_late_update(&l, 5, 1125200) == 5200);
    CHECK(pod_late_update(&l, 6, 1140000) == 0);
    CHECK(l.max_us == 45000 && l.count == 3 && l.total_us == 300u + 45000u + 25100u + 5200u);
}

/* Shared with tech/iot/tests/test_ble_share.py. */
static const uint8_t V_REC_INFO[19] = {0x0C, 0x11, 0x01, 0x01, 0x24, 0x6F, 0x28, 0x00, 0x00, 0x01,
                                       0x01, 0x03, 0x03, 0x07, 0x00, 0x2A, 0x00, 0x00, 0x00};
static const uint8_t V_REC_MARK[11] = {0x0E, 0x09, 0x2A, 0x00, 0x00, 0x00, 0x10, 0x27, 0x00, 0x00,
                                       0x01};
static const uint8_t V_REC_CAL[51] = {
    0x0D, 0x31, 0x00, 0x07, 0x00, 0xFA, 0x00,
    0xD8, 0xFF, 0x19, 0x00, 0x07, 0x00,
    0x40, 0xFF, 0x03, 0x00, 0xFF, 0xFF,
    0x00, 0x00, 0xFA, 0x45,
    0x00, 0x00, 0xC0, 0x3F, 0x00, 0x00, 0x00, 0x40, 0x00, 0x00, 0x20, 0x40,
    0x00, 0x00, 0x40, 0x41, 0x00, 0x00, 0x50, 0x41, 0x00, 0x00, 0x60, 0x41,
    0x00, 0x78, 0xE7, 0x68};

static void test_setup_records(void) {
    uint8_t out[64];
    pod_info_t info = {POD_SEG_ROLE_THIGH, {0x24, 0x6F, 0x28, 0, 0, 1}, 1, 3,
                       POD_INFO_PROVISIONED | POD_INFO_CALIBRATED, 7, 42};
    CHECK(pod_ble_put_info(out, sizeof out, &info) == 19);
    CHECK(memcmp(out, V_REC_INFO, sizeof V_REC_INFO) == 0);
    CHECK(pod_ble_put_info(out, 18, &info) == -1);
    CHECK(pod_ble_put_mark(out, sizeof out, 42, 10000, POD_MARK_STANDING_ZERO) == 11);
    CHECK(memcmp(out, V_REC_MARK, sizeof V_REC_MARK) == 0);
    pod_cal_result_t r;
    memset(&r, 0, sizeof r);
    r.status = POD_CAL_OK;
    r.n = 250;
    r.gyro_bias[0] = -40;
    r.gyro_bias[1] = 25;
    r.gyro_bias[2] = 7;
    r.accel_offset[0] = -192;
    r.accel_offset[1] = 3;
    r.accel_offset[2] = -1;
    r.accel_norm = 8000.0f;
    r.gyro_std[0] = 1.5f;
    r.gyro_std[1] = 2.0f;
    r.gyro_std[2] = 2.5f;
    r.accel_std[0] = 12.0f;
    r.accel_std[1] = 13.0f;
    r.accel_std[2] = 14.0f;
    CHECK(pod_ble_put_cal(out, sizeof out, &r, 7, 1760000000u) == 51);
    CHECK(memcmp(out, V_REC_CAL, sizeof V_REC_CAL) == 0);
    CHECK(pod_ble_put_cal(out, 50, &r, 7, 0) == -1);
    CHECK(POD_BLE_MAX_SETUP_RECORD == 2u + POD_BLE_CAL_PAYLOAD);
}

static uint8_t sble(pod_sble_t *s, uint32_t now, uint8_t req_flags, int seen, int prov, int disc,
                    int idle) {
    pod_sble_in_t in;
    memset(&in, 0, sizeof in);
    in.now_ms = now;
    in.req_seen = (uint8_t)seen;
    in.req_flags = seen ? req_flags : 0;
    in.req_rec_clean = (uint8_t)(seen && (req_flags & POD_REQ_RECORDING) &&
                                 !(req_flags & POD_REQ_ENTER_SYNC));
    in.prov_stored = (uint8_t)prov;
    in.disconnected = (uint8_t)disc;
    in.radio_idle = (uint8_t)idle;
    return pod_sble_step(s, &in);
}

static void test_shank_ble_window(void) {
    const uint8_t REC = POD_REQ_RECORDING, SYNC = POD_REQ_ENTER_SYNC;
    uint32_t next = 99;
    /* quick boots: 1, 2, then the third enters setup mode and clears */
    CHECK(pod_sble_quick_boot(0, &next) == 0 && next == 1);
    CHECK(pod_sble_quick_boot(1, &next) == 0 && next == 2);
    CHECK(pod_sble_quick_boot(2, &next) == 1 && next == 0);
    CHECK(pod_sble_quick_boot(0xFFFFFFFFu, &next) == 1 && next == 0); /* erased NVS junk */
    CHECK(pod_sble_ble_allowed(POD_SBLE_UNPROV) && pod_sble_ble_allowed(POD_SBLE_SETUP) &&
          pod_sble_ble_allowed(POD_SBLE_SYNC));
    CHECK(!pod_sble_ble_allowed(POD_SBLE_OFF) && !pod_sble_ble_allowed(POD_SBLE_CLOSING));
    CHECK(pod_sble_log_allowed(POD_SBLE_OFF));
    CHECK(!pod_sble_log_allowed(POD_SBLE_SYNC) && !pod_sble_log_allowed(POD_SBLE_CLOSING) &&
          !pod_sble_log_allowed(POD_SBLE_SETUP) && !pod_sble_log_allowed(POD_SBLE_UNPROV));

    pod_sble_t s;
    /* unprovisioned: BLE for good, setup flag ignored, recording requests change nothing */
    pod_sble_init(&s, 0, 1, 1000);
    CHECK(s.state == POD_SBLE_UNPROV);
    CHECK(sble(&s, 2000, REC, 1, 0, 0, 0) == POD_SBLE_UNPROV);
    CHECK(sble(&s, 900000, 0, 0, 1, 1, 1) == POD_SBLE_UNPROV);

    /* provisioned, recording thigh: stays OFF while RECORDING requests keep coming */
    pod_sble_init(&s, 1, 0, 0);
    CHECK(s.state == POD_SBLE_OFF);
    for (uint32_t t = 20; t < 100000; t += 20) {
        if (sble(&s, t, REC, 1, 0, 0, 1) != POD_SBLE_OFF) {
            CHECK(0);
            break;
        }
    }
    /* thigh gone: SYNC after 30 s without a RECORDING request (not before) */
    CHECK(sble(&s, 100000 + POD_SBLE_IDLE_MS - 41, 0, 0, 0, 0, 1) == POD_SBLE_OFF);
    CHECK(sble(&s, 100000 + POD_SBLE_IDLE_MS, 0, 0, 0, 0, 1) == POD_SBLE_SYNC);
    /* a STOPped thigh (requests without RECORDING) keeps it in SYNC */
    CHECK(sble(&s, 140000, 0, 1, 0, 0, 0) == POD_SBLE_SYNC);
    /* RECORDING returns: CLOSING, and OFF only once the radio is idle */
    CHECK(sble(&s, 140020, REC, 1, 0, 0, 0) == POD_SBLE_CLOSING);
    CHECK(sble(&s, 140040, REC, 1, 0, 0, 0) == POD_SBLE_CLOSING);
    CHECK(sble(&s, 140060, REC, 1, 0, 0, 1) == POD_SBLE_OFF);

    /* ENTER_SYNC from OFF: SYNC at once, also with RECORDING set */
    CHECK(sble(&s, 140080, REC | SYNC, 1, 0, 0, 1) == POD_SBLE_SYNC);
    CHECK(sble(&s, 140100, REC | SYNC, 1, 0, 0, 0) == POD_SBLE_SYNC); /* held while set */
    CHECK(sble(&s, 145000, REC, 1, 0, 0, 0) == POD_SBLE_CLOSING);     /* thigh still records */
    CHECK(sble(&s, 145020, SYNC, 1, 0, 0, 0) == POD_SBLE_SYNC);       /* closing reverted */
    CHECK(sble(&s, 150000, 0, 1, 0, 0, 0) == POD_SBLE_SYNC);          /* stopped thigh */
    /* a request without RECORDING never closes; no request at all neither */
    CHECK(sble(&s, 900000, 0, 0, 0, 0, 0) == POD_SBLE_SYNC);

    /* idle timer counts from the last RECORDING request: OFF after closing, then
     * one more RECORDING request 29 s later keeps it OFF */
    CHECK(sble(&s, 900020, REC, 1, 0, 0, 0) == POD_SBLE_CLOSING);
    CHECK(sble(&s, 900040, 0, 0, 0, 0, 1) == POD_SBLE_OFF);
    CHECK(sble(&s, 900020 + POD_SBLE_IDLE_MS - 1, 0, 0, 0, 0, 1) == POD_SBLE_OFF);
    CHECK(sble(&s, 900020 + POD_SBLE_IDLE_MS, 0, 0, 0, 0, 1) == POD_SBLE_SYNC);

    /* setup mode: 5 minutes, recording requests do not end it */
    pod_sble_init(&s, 1, 1, 5000);
    CHECK(s.state == POD_SBLE_SETUP);
    CHECK(sble(&s, 6000, REC, 1, 0, 0, 0) == POD_SBLE_SETUP);
    CHECK(sble(&s, 7000, 0, 0, 0, 1, 0) == POD_SBLE_SETUP); /* disconnect without PROVISION */
    CHECK(sble(&s, 8000, 0, 0, 1, 0, 0) == POD_SBLE_SETUP); /* PROVISION, still connected */
    CHECK(sble(&s, 9000, 0, 0, 1, 1, 0) == POD_SBLE_CLOSING);
    CHECK(sble(&s, 9010, 0, 0, 1, 0, 1) == POD_SBLE_OFF);
    /* the idle timer restarted at the end of setup mode */
    CHECK(sble(&s, 9000 + POD_SBLE_IDLE_MS - 1, 0, 0, 1, 0, 1) == POD_SBLE_OFF);
    CHECK(sble(&s, 9000 + POD_SBLE_IDLE_MS, 0, 0, 1, 0, 1) == POD_SBLE_SYNC);
    /* setup mode timeout, and millis() wrap */
    pod_sble_init(&s, 1, 1, 0xFFFFF000u);
    CHECK(sble(&s, 0xFFFFF000u + POD_SBLE_SETUP_MS - 1, 0, 0, 0, 0, 0) == POD_SBLE_SETUP);
    CHECK(sble(&s, 0xFFFFF000u + POD_SBLE_SETUP_MS, 0, 0, 0, 0, 0) == POD_SBLE_CLOSING);
    CHECK(POD_BLE_ERR_NOT_SUPPORTED == 13u && POD_BLE_CMD_SHANK_SYNC == 0x24u);
    CHECK((POD_STATUS_FLAG_SHANK & (POD_STATUS_FLAG_IMU_OK | POD_STATUS_FLAG_CONFIG_OK |
                                    POD_STATUS_FLAG_STREAM_BUSY)) == 0);
    /* shank status: n/a fields land where ble_share.py reads them */
    pod_status_t st;
    memset(&st, 0, sizeof st);
    st.state = POD_STATE_SHANK_SYNC;
    st.exercise = POD_STATUS_NA_U8;
    st.flags = POD_STATUS_FLAG_SHANK;
    st.oldest = st.next = st.pair_timeouts = st.pair_late = POD_STATUS_NA_U32;
    uint8_t buf[POD_STATUS_LEN];
    static const uint8_t ff4[4] = {0xFF, 0xFF, 0xFF, 0xFF};
    CHECK(pod_status_put(buf, sizeof buf, &st) == (int)POD_STATUS_LEN);
    CHECK(buf[1] == 3 && buf[2] == 0xFF && buf[3] == POD_STATUS_FLAG_SHANK);
    CHECK(memcmp(buf + 16, ff4, 4) == 0 && memcmp(buf + 20, ff4, 4) == 0);
    CHECK(memcmp(buf + 60, ff4, 4) == 0 && memcmp(buf + 64, ff4, 4) == 0);
}

/* Buffer version of the pod's mount scan (log_store.cpp scan_file) and the phone's reader:
 * frames that check are taken, a bad region is skipped to the next frame that checks (a gap),
 * the bytes after the last good frame are a torn tail. Returns the rows found. */
static int scan_buffer(const uint8_t *file, size_t len, size_t *good_end, int *gaps,
                       size_t *gap_at, uint32_t *seqs) {
    pod_chunk_fmt_t fmt = {POD_LOG_CHANNELS, POD_LOG_ACCEL_SHIFT, POD_LOG_GYRO_SHIFT};
    static pod_row_t rows[POD_CHUNK_MAX_ROWS];
    size_t pos = POD_SEG_HEADER_SIZE;
    int total = 0;
    *good_end = pos;
    *gaps = 0;
    while (pos + 2 <= len) {
        int n = 0;
        int r = pod_seg_frame_check(file + pos, len - pos, &fmt, rows, &n);
        if (r > 0) {
            for (int i = 0; i < n; ++i) seqs[total + i] = rows[i].seq;
            total += n;
            pos += (size_t)r;
            *good_end = pos;
            continue;
        }
        size_t q = pod_seg_resync(file, len, pos + 1, 1, &fmt, rows);
        if (q >= len) break; /* torn tail */
        if (*gaps == 0) *gap_at = pos;
        (*gaps)++;
        pos = q;
    }
    return total;
}

static size_t build_segment(uint8_t *file, size_t cap, size_t frame_end[3]) {
    pod_seg_header_t h;
    pod_seg_header_defaults(&h);
    h.role = POD_SEG_ROLE_THIGH;
    pod_session_make(h.session, 9, NULL);
    h.first_seq = 100;
    size_t len = (size_t)pod_seg_header_put(file, cap, &h);
    pod_chunk_fmt_t fmt = {POD_LOG_CHANNELS, POD_LOG_ACCEL_SHIFT, POD_LOG_GYRO_SHIFT};
    pod_row_t rows[POD_CHUNK_MAX_ROWS];
    uint32_t seq = 100;
    for (int c = 0; c < 3; ++c) {
        memset(rows, 0, sizeof rows);
        for (size_t i = 0; i < 50; ++i, ++seq) {
            rows[i].seq = seq;
            rows[i].t_ms = seq * 20;
            for (unsigned ch = 0; ch < 6; ++ch) {
                int16_t v = (int16_t)((int)(seq * 53 + ch * 777) % 16000 - 8000);
                rows[i].raw[ch] = pod_round_shift(v, pod_chunk_shift(&fmt, ch));
            }
        }
        int k = pod_chunk_encode(rows, 50, &fmt, file + len + 2, cap - len - 2);
        CHECK(k > 0);
        file[len] = (uint8_t)k;
        file[len + 1] = (uint8_t)(k >> 8);
        len += 2u + (size_t)k;
        frame_end[c] = len;
    }
    return len;
}

static void test_segment_resync(void) {
    static uint8_t file[POD_SEG_HEADER_SIZE + 3 * (2 + POD_CHUNK_MAX_BYTES)];
    static uint8_t copy[sizeof file];
    size_t fe[3];
    uint32_t seqs[200];
    size_t len = build_segment(file, sizeof file, fe);
    size_t good = 0, gap_at = 0;
    int gaps = 0;
    CHECK(scan_buffer(file, len, &good, &gaps, &gap_at, seqs) == 150 && gaps == 0 && good == len);

    /* A bad byte inside the middle frame: frames 1 and 3 are kept, one gap, nothing torn. */
    memcpy(copy, file, len);
    copy[fe[0] + 30] ^= 0x5A;
    CHECK(scan_buffer(copy, len, &good, &gaps, &gap_at, seqs) == 100);
    CHECK(gaps == 1 && gap_at == fe[0] && good == len);
    CHECK(seqs[49] == 149 && seqs[50] == 200 && seqs[99] == 249);

    /* A partial write left in the middle: the first 40 bytes of a frame, then a whole frame
     * (the pre-fix writer appended after a short write). */
    size_t k1 = fe[1] - fe[0];
    size_t mid = fe[0] + 40;
    memcpy(copy, file, fe[0] + 40);
    memcpy(copy + mid, file + fe[0], len - fe[0]);
    CHECK(scan_buffer(copy, len + 40, &good, &gaps, &gap_at, seqs) == 150);
    CHECK(gaps == 1 && gap_at == fe[0] && good == len + 40);
    (void)k1;

    /* A wrong length prefix: resync finds the next frame by its own prefix and CRC. */
    memcpy(copy, file, len);
    copy[fe[0]] ^= 0x01;
    CHECK(scan_buffer(copy, len, &good, &gaps, &gap_at, seqs) == 100 && gaps == 1);

    /* Torn tail: the last frame cut short is not a gap; the good end is the previous frame. */
    CHECK(scan_buffer(file, len - 7, &good, &gaps, &gap_at, seqs) == 100);
    CHECK(gaps == 0 && good == fe[1]);
    /* Garbage after the last frame: torn tail as well. */
    memcpy(copy, file, len);
    memset(copy + len, 0xA5, 33);
    CHECK(scan_buffer(copy, len + 33, &good, &gaps, &gap_at, seqs) == 150 && good == len);

    /* frame_check: needs more vs not a frame; a frame of another format is not taken. */
    pod_row_t rows[POD_CHUNK_MAX_ROWS];
    pod_chunk_fmt_t fmt = {POD_LOG_CHANNELS, POD_LOG_ACCEL_SHIFT, POD_LOG_GYRO_SHIFT};
    pod_chunk_fmt_t other = {POD_LOG_CHANNELS, 0, 0};
    int n = 0;
    CHECK(pod_seg_frame_check(file + POD_SEG_HEADER_SIZE, 1, &fmt, rows, &n) == -1);
    CHECK(pod_seg_frame_check(file + POD_SEG_HEADER_SIZE, 20, &fmt, rows, &n) == -1);
    CHECK(pod_seg_frame_check(file + POD_SEG_HEADER_SIZE, fe[0] - POD_SEG_HEADER_SIZE, &fmt,
                              rows, &n) == (int)(fe[0] - POD_SEG_HEADER_SIZE) && n == 50);
    CHECK(pod_seg_frame_check(file + POD_SEG_HEADER_SIZE, fe[0] - POD_SEG_HEADER_SIZE, &other,
                              rows, &n) == 0);
    CHECK(pod_seg_frame_check(file + POD_SEG_HEADER_SIZE, fe[0] - POD_SEG_HEADER_SIZE, NULL,
                              rows, &n) > 0);
    static const uint8_t zero[64] = {0};
    CHECK(pod_seg_frame_check(zero, sizeof zero, &fmt, rows, &n) == 0);
    /* resync: not final, a candidate cut by the buffer end counts (read more and retry) */
    CHECK(pod_seg_resync(file, fe[0] + 10, POD_SEG_HEADER_SIZE + 1, 0, &fmt, rows) == fe[0]);
    CHECK(pod_seg_resync(file, fe[0] + 10, POD_SEG_HEADER_SIZE + 1, 1, &fmt, rows) == fe[0] + 10);
}

static void test_reply_ring(void) {
    pod_rq_t q;
    pod_rq_init(&q);
    pod_rq_item_t it, out;
    memset(&it, 0, sizeof it);
    /* Immediate answers with tickets 3, 5 and 9; jobs hold tickets 4 and 7. */
    uint32_t tickets[3] = {3, 5, 9};
    for (int i = 0; i < 3; ++i) {
        it.ticket = tickets[i];
        it.op = (uint8_t)(0x01 + i);
        it.code = i == 1 ? POD_BLE_ERR_NOT_RECORDING : 0;
        CHECK(pod_rq_push(&q, &it) == 1);
    }
    CHECK(pod_rq_pop_before(&q, 4, 0, &out) == 1 && out.ticket == 3); /* before job 4 */
    CHECK(pod_rq_pop_before(&q, 4, 0, &out) == 0);
    CHECK(pod_rq_pop_before(&q, 7, 0, &out) == 1 && out.ticket == 5); /* before job 7 */
    CHECK(pod_rq_pop_before(&q, 7, 0, &out) == 0);
    CHECK(pod_rq_pop_before(&q, 0, 1, &out) == 1 && out.ticket == 9); /* queue empty: all */
    CHECK(pod_rq_pop_before(&q, 0, 1, &out) == 0);
    /* wrap of the ticket counter */
    it.ticket = 0xFFFFFFFEu;
    CHECK(pod_rq_push(&q, &it) == 1);
    CHECK(pod_rq_pop_before(&q, 1u, 0, &out) == 1 && out.ticket == 0xFFFFFFFEu);
    /* full ring: counted as lost */
    for (uint32_t i = 0; i < POD_RQ_CAP; ++i) {
        it.ticket = i;
        CHECK(pod_rq_push(&q, &it) == 1);
    }
    CHECK(pod_rq_space(&q) == 0 && pod_rq_push(&q, &it) == 0 && q.lost == 1);
    /* records: OK and ERROR with the same bytes as the encoders */
    uint8_t a[16], b[16];
    pod_rq_item_t ok = {1, POD_BLE_CMD_START, 0, 0, 42};
    CHECK(pod_rq_put_record(a, sizeof a, &ok) == 9);
    CHECK(pod_ble_put_ok(b, sizeof b, POD_BLE_CMD_START, 42, 0) == 9 && memcmp(a, b, 9) == 0);
    pod_rq_item_t er = {2, POD_BLE_CMD_EXERCISE, POD_BLE_ERR_BAD_ARG, POD_BLE_DETAIL_VALUE, 0};
    CHECK(pod_rq_put_record(a, sizeof a, &er) == 10);
    CHECK(a[0] == POD_BLE_REC_ERROR && a[2] == POD_BLE_CMD_EXERCISE && a[3] == 9 && a[8] == 2);
    pod_rq_item_t qf = {3, POD_BLE_CMD_READ, POD_BLE_ERR_QUEUE_FULL, 0, 0};
    CHECK(pod_rq_put_record(a, sizeof a, &qf) == 10 && a[3] == 14);
}

static void test_start_refusal(void) {
    CHECK(pod_start_refusal(1, 1, 0, 0, 0) == 0);
    CHECK(pod_start_refusal(0, 1, 1, 1, 1) == POD_BLE_ERR_NOT_READY);
    CHECK(pod_start_refusal(1, 0, 0, 0, 0) == POD_BLE_ERR_NOT_READY);
    CHECK(pod_start_refusal(1, 1, 1, 1, 1) == POD_BLE_ERR_BUSY);
    CHECK(pod_start_refusal(1, 1, 0, 1, 1) == POD_BLE_ERR_NOT_READY);
    CHECK(pod_start_refusal(1, 1, 0, 0, 1) == POD_BLE_ERR_RECORDING);
    /* the new codes do not collide with the old ones */
    CHECK(POD_BLE_ERR_QUEUE_FULL == 14 && POD_BLE_ERR_BUSY == 15 &&
          POD_BLE_ERR_NOT_CALIBRATED == 16 && POD_BLE_ERR_BATTERY == 17);
}

/* GETCAL: the CAL record layout with status 5 (stored), n 0 and zero statistics. */
static const uint8_t V_REC_CAL_STORED[51] = {
    0x0D, 0x31, 0x05, 0x07, 0x00, 0x00, 0x00, 0xFE, 0xFF, 0x03, 0x00, 0x00, 0x00, 0x10, 0x00,
    0xF0, 0xFF, 0x08, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x5E, 0x5B, 0x00, 0x00};
static void test_getcal(void) {
    pod_cal_rec_t r = {7, {-2, 3, 0}, {16, -16, 8}, 0x00005B5Eu};
    uint8_t out[64];
    CHECK(pod_ble_put_cal_stored(out, sizeof out, &r) == 51);
    CHECK(memcmp(out, V_REC_CAL_STORED, 51) == 0);
    pod_cal_rec_t none = {0, {0, 0, 0}, {0, 0, 0}, 0};
    CHECK(pod_ble_put_cal_stored(out, sizeof out, &none) == -1);
    CHECK(pod_ble_put_cal_stored(out, sizeof out, NULL) == -1);
    CHECK(POD_BLE_CMD_GETCAL == 0x28 && POD_BLE_CMD_CLEAR_BONDS == 0x29 && POD_CAL_STORED == 5);
}

/* Status window rule: empty exactly when oldest == next; never the 0xFFFFFFFF sentinel. */
static void test_window_empty_rule(void) {
    pod_hist_t h;
    pod_hist_init(&h, NULL, 0);
    pod_hist_clear(&h, 77);
    CHECK(pod_hist_oldest(&h) == pod_hist_next(&h) && pod_hist_oldest(&h) != 0xFFFFFFFFu);
    pod_row_t store[4], r;
    memset(&r, 0, sizeof r);
    pod_hist_init(&h, store, 4);
    pod_hist_clear(&h, 0);
    CHECK(pod_hist_oldest(&h) == 0 && pod_hist_next(&h) == 0); /* empty, not 0xFFFFFFFF */
    r.seq = 0;
    CHECK(pod_hist_put(&h, &r) == 1);
    CHECK(pod_hist_oldest(&h) == 0 && pod_hist_next(&h) == 1); /* one row */
    for (r.seq = 1; r.seq < 10; ++r.seq) pod_hist_put(&h, &r);
    CHECK(pod_hist_oldest(&h) == 6 && pod_hist_next(&h) == 10);
    pod_hist_clear(&h, 10);
    CHECK(pod_hist_oldest(&h) == 10 && pod_hist_next(&h) == 10);
    pod_status_t st;
    memset(&st, 0, sizeof st);
    st.oldest = st.next = 10;
    uint8_t buf[POD_STATUS_LEN];
    CHECK(pod_status_put(buf, sizeof buf, &st) == (int)POD_STATUS_LEN);
    CHECK(buf[16] == 10 && buf[20] == 10 && buf[19] == 0);
}

int main(void) {
    test_conversions();
    test_mpu_block();
    test_packets();
    test_pairing_scenario();
    test_sequence_must_increase();
    test_gate_scenario();
    test_session_counter_gate();
    test_seg_header();
    test_seg_names();
    test_seg_victim();
    test_storage_records();
    test_segment_file();
    test_ring();
    test_knee_angle();
    test_angle_vectors();
    test_history();
    test_ble_records();
    test_ble_status();
    test_crc32();
    test_round_shift();
    test_chunk_vectors();
    test_chunk_random_roundtrip();
    test_chunk_worst_case_size();
    test_chunk_rice_paths();
    test_chunk_errors();
    test_chunk_fuzz();
    test_prov_blob();
    test_calibration();
    test_marks();
    test_lateness();
    test_setup_records();
    test_shank_ble_window();
    test_segment_resync();
    test_reply_ring();
    test_start_refusal();
    test_getcal();
    test_window_empty_rule();
    test_wsync(&checks, &failures);
    printf("host tests: %d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
