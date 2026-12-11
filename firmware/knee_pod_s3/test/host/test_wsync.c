/* Host test for lib/pod_core/src/pod_wsync.c (the thigh's Wi-Fi sync, pure part).
 * SHA-256, HMAC, the request MAC, the sealed response bytes and the AAD are checked
 * against wsync_vectors.h (Python hashlib/hmac + cryptography). AES-GCM runs through
 * OpenSSL here (mbedTLS on the pod; both must pass pod_ws_gcm_selftest). HMAC-SHA256 is
 * checked through the pure C backend and through OpenSSL (the pod uses mbedTLS, checked on
 * the pod by pod_ws_hmac_selftest before every sync). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gcm_openssl.h"
#include "pod_core.h"
#include "pod_wsync.h"
#include "wsync_vectors.h"

static int *g_checks, *g_failures;
#define CHECK(cond)                                                                \
    do {                                                                           \
        (*g_checks)++;                                                             \
        if (!(cond)) {                                                             \
            (*g_failures)++;                                                       \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);        \
        }                                                                          \
    } while (0)

static void test_sha_hmac(void) {
    for (unsigned i = 0; i < sizeof WV_SHA / sizeof WV_SHA[0]; ++i) {
        uint8_t d[32];
        pod_sha256_t c;
        pod_sha256_init(&c);
        /* feed in odd pieces */
        uint32_t pos = 0, step = 1;
        while (pos < WV_SHA[i].len) {
            uint32_t n = WV_SHA[i].len - pos < step ? WV_SHA[i].len - pos : step;
            pod_sha256_update(&c, WV_SHA[i].msg + pos, n);
            pos += n;
            step = step * 3 + 1;
        }
        pod_sha256_final(&c, d);
        CHECK(memcmp(d, WV_SHA[i].digest, 32) == 0);
    }
    /* RFC 4231 test case 2: key "Jefe", "what do ya want for nothing?" */
    static const uint8_t RFC2[32] = {0x5b, 0xdc, 0xc1, 0x46, 0xbf, 0x60, 0x75, 0x4e, 0x6a, 0x04, 0x24,
                                     0x26, 0x08, 0x95, 0x75, 0xc7, 0x5a, 0x00, 0x3f, 0x08, 0x9d, 0x27,
                                     0x39, 0x83, 0x9d, 0xec, 0x58, 0xb9, 0x64, 0xec, 0x38, 0x43};
    uint8_t mac[32];
    pod_hmac_sha256((const uint8_t *)"Jefe", 4, (const uint8_t *)"what do ya want for nothing?", 28,
                    mac);
    CHECK(memcmp(mac, RFC2, 32) == 0);
    /* RFC 4231 test case 6: 131-byte key (hashed first) */
    static const uint8_t RFC6[32] = {0x60, 0xe4, 0x31, 0x59, 0x1e, 0xe0, 0xb6, 0x7f, 0x0d, 0x8a, 0x26,
                                     0xaa, 0xcb, 0xf5, 0xb7, 0x7f, 0x8e, 0x0b, 0xc6, 0x21, 0x37, 0x28,
                                     0xc5, 0x14, 0x05, 0x46, 0x04, 0x0f, 0x0e, 0xe3, 0x7f, 0x54};
    uint8_t key[131];
    memset(key, 0xaa, sizeof key);
    static const char M6[] = "Test Using Larger Than Block-Size Key - Hash Key First";
    pod_hmac_sha256(key, sizeof key, (const uint8_t *)M6, sizeof M6 - 1, mac);
    CHECK(memcmp(mac, RFC6, 32) == 0);
    uint8_t km[32], ke[32];
    pod_ws_derive_keys(WV_SYNC_KEY, km, ke);
    CHECK(memcmp(km, WV_K_MAC, 32) == 0 && memcmp(ke, WV_K_ENC, 32) == 0);
    CHECK(pod_ct_equal(km, WV_K_MAC, 32) == 1 && pod_ct_equal(km, WV_K_ENC, 32) == 0);
}

static void broken_hmac(const uint8_t *key, size_t key_len, const uint8_t *msg, size_t n,
                        uint8_t out[32]) {
    hmac_openssl(key, key_len, msg, n, out);
    out[31] ^= 1;
}

/* The backend switch: pure C (host default) and OpenSSL (the stand-in for the pod's mbedTLS
 * backend) must give the same subkeys and request MACs as the Python vectors; a broken
 * backend fails the self-test the pod runs before serving. */
static void test_hmac_backends(void) {
    pod_hmac_fn_t backends[2] = {NULL, hmac_openssl};
    for (unsigned b = 0; b < 2; ++b) {
        pod_ws_set_hmac(backends[b]);
        CHECK(pod_ws_hmac_selftest() == 0);
        uint8_t km[32], ke[32];
        pod_ws_derive_keys(WV_SYNC_KEY, km, ke);
        CHECK(memcmp(km, WV_K_MAC, 32) == 0 && memcmp(ke, WV_K_ENC, 32) == 0);
        int ok = 0;
        for (unsigned i = 0; i < sizeof WV_REQ / sizeof WV_REQ[0]; ++i) {
            const wv_req_t *r = &WV_REQ[i];
            uint32_t last = r->ctr - 1;
            ok += pod_ws_auth_check(WV_K_MAC, WV_SYNC_ID, &last, r->method, r->target, r->header,
                                    r->body, r->body_len, NULL) == POD_WS_AUTH_OK;
            uint8_t mac[32];
            pod_ws_hmac_sha256(WV_K_MAC, 32, r->msg, r->msg_len, mac);
            CHECK(memcmp(mac, r->mac, 32) == 0);
        }
        CHECK(ok == (int)(sizeof WV_REQ / sizeof WV_REQ[0]));
    }
    pod_ws_set_hmac(broken_hmac);
    CHECK(pod_ws_hmac_selftest() != 0);
    uint32_t last = WV_REQ[0].ctr - 1;
    CHECK(pod_ws_auth_check(WV_K_MAC, WV_SYNC_ID, &last, WV_REQ[0].method, WV_REQ[0].target,
                            WV_REQ[0].header, WV_REQ[0].body, WV_REQ[0].body_len, NULL) ==
          POD_WS_AUTH_ERR_MAC);
    pod_ws_set_hmac(NULL);
    CHECK(pod_ws_hmac_selftest() == 0);
}

static void test_auth(void) {
    for (unsigned i = 0; i < sizeof WV_REQ / sizeof WV_REQ[0]; ++i) {
        const wv_req_t *r = &WV_REQ[i];
        uint8_t msg[256];
        int n = pod_ws_auth_msg(msg, sizeof msg, WV_SYNC_ID, r->method, r->target, r->ctr, r->body,
                                r->body_len);
        CHECK(n == (int)r->msg_len && memcmp(msg, r->msg, r->msg_len) == 0);
        char hdr[POD_WS_AUTH_HEX_LEN + 1];
        pod_ws_auth_format(hdr, r->ctr, r->mac);
        CHECK(strcmp(hdr, r->header) == 0);
        uint32_t ctr = 0;
        uint8_t mac[32];
        CHECK(pod_ws_auth_parse(r->header, &ctr, mac) == 0 && ctr == r->ctr &&
              memcmp(mac, r->mac, 32) == 0);
        uint32_t last = r->ctr - 1, got = 0;
        CHECK(pod_ws_auth_check(WV_K_MAC, WV_SYNC_ID, &last, r->method, r->target, r->header,
                                r->body, r->body_len, &got) == POD_WS_AUTH_OK);
        CHECK(last == r->ctr && got == r->ctr);
        /* replay of the same request */
        CHECK(pod_ws_auth_check(WV_K_MAC, WV_SYNC_ID, &last, r->method, r->target, r->header,
                                r->body, r->body_len, NULL) == POD_WS_AUTH_ERR_REPLAY);
        /* other sync id, other method, other target, other body: MAC fails, counter kept */
        last = 0;
        uint8_t other_id[8];
        memcpy(other_id, WV_SYNC_ID, 8);
        other_id[7] ^= 1;
        CHECK(pod_ws_auth_check(WV_K_MAC, other_id, &last, r->method, r->target, r->header, r->body,
                                r->body_len, NULL) == POD_WS_AUTH_ERR_MAC);
        CHECK(pod_ws_auth_check(WV_K_MAC, WV_SYNC_ID, &last, strcmp(r->method, "GET") ? "GET" : "POST",
                                r->target, r->header, r->body, r->body_len, NULL) ==
              POD_WS_AUTH_ERR_MAC);
        CHECK(pod_ws_auth_check(WV_K_MAC, WV_SYNC_ID, &last, r->method, "/v1/segments", r->header,
                                r->body, r->body_len, NULL) == POD_WS_AUTH_ERR_MAC);
        CHECK(pod_ws_auth_check(WV_K_MAC, WV_SYNC_ID, &last, r->method, r->target, r->header,
                                (const uint8_t *)"x", 1, NULL) == POD_WS_AUTH_ERR_MAC);
        CHECK(last == 0);
        /* every flipped header character is refused */
        int bad = 0;
        for (unsigned k = 0; k < POD_WS_AUTH_HEX_LEN; ++k) {
            char h2[POD_WS_AUTH_HEX_LEN + 1];
            memcpy(h2, r->header, sizeof h2);
            h2[k] = h2[k] == '0' ? '1' : '0';
            uint32_t l2 = 0;
            if (pod_ws_auth_check(WV_K_MAC, WV_SYNC_ID, &l2, r->method, r->target, h2, r->body,
                                  r->body_len, NULL) == POD_WS_AUTH_OK)
                bad++;
        }
        CHECK(bad == 0);
    }
    uint32_t last = 0, ctr;
    uint8_t mac[32];
    CHECK(pod_ws_auth_check(WV_K_MAC, WV_SYNC_ID, &last, "GET", "/v1/info", NULL, NULL, 0, NULL) ==
          POD_WS_AUTH_ERR_FORMAT);
    char up[POD_WS_AUTH_HEX_LEN + 1];
    memcpy(up, WV_REQ[0].header, sizeof up);
    for (unsigned k = 0; k < POD_WS_AUTH_HEX_LEN; ++k)
        if (up[k] >= 'a' && up[k] <= 'f') up[k] = (char)(up[k] - 32);
    CHECK(pod_ws_auth_parse(up, &ctr, mac) == POD_WS_AUTH_ERR_FORMAT); /* lower case only */
    CHECK(pod_ws_auth_parse("00", &ctr, mac) == POD_WS_AUTH_ERR_FORMAT);
    /* sizes */
    char longt[POD_WS_TARGET_MAX + 2];
    memset(longt, 'a', sizeof longt - 1);
    longt[0] = '/';
    longt[sizeof longt - 1] = 0;
    CHECK(pod_ws_auth_check(WV_K_MAC, WV_SYNC_ID, &last, "GET", longt, WV_REQ[0].header, NULL, 0,
                            NULL) == POD_WS_AUTH_ERR_SIZE);
    uint8_t body[POD_WS_BODY_MAX + 1] = {0};
    CHECK(pod_ws_auth_check(WV_K_MAC, WV_SYNC_ID, &last, "POST", "/v1/done", WV_REQ[0].header, body,
                            sizeof body, NULL) == POD_WS_AUTH_ERR_SIZE);
    uint8_t small[8];
    CHECK(pod_ws_auth_msg(small, sizeof small, WV_SYNC_ID, "GET", "/v1/info", 1, NULL, 0) == -1);
}

/* An ops wrapper that buffers partial 16-byte blocks (like mbedTLS "buffered output"). */
typedef struct {
    pod_gcm_ops_t inner;
    uint8_t pend[16];
    size_t npend;
} buf_ctx_t;
static int b_start(void *c, const uint8_t k[32], const uint8_t iv[12], const uint8_t *a, size_t al) {
    buf_ctx_t *b = (buf_ctx_t *)c;
    b->npend = 0;
    return b->inner.start(b->inner.ctx, k, iv, a, al);
}
static int b_update(void *c, const uint8_t *in, size_t n, uint8_t *out, size_t cap, size_t *w) {
    buf_ctx_t *b = (buf_ctx_t *)c;
    uint8_t tmp[4096 + 16];
    size_t tw = 0;
    if (n > 4096) return -1;
    if (b->inner.update(b->inner.ctx, in, n, tmp, sizeof tmp, &tw) != 0) return -1;
    uint8_t all[4096 + 32];
    memcpy(all, b->pend, b->npend);
    memcpy(all + b->npend, tmp, tw);
    size_t tot = b->npend + tw, emit = tot / 16 * 16;
    if (cap < emit) return -1;
    memcpy(out, all, emit);
    b->npend = tot - emit;
    memcpy(b->pend, all + emit, b->npend);
    *w = emit;
    return 0;
}
static int b_finish(void *c, uint8_t *out, size_t cap, size_t *w, uint8_t tag[16]) {
    buf_ctx_t *b = (buf_ctx_t *)c;
    size_t iw = 0;
    uint8_t tmp[16];
    if (b->inner.finish(b->inner.ctx, tmp, sizeof tmp, &iw, tag) != 0) return -1;
    if (cap < b->npend + iw) return -1;
    memcpy(out, b->pend, b->npend);
    memcpy(out + b->npend, tmp, iw);
    *w = b->npend + iw;
    b->npend = 0;
    return 0;
}

static void check_seals(const pod_gcm_ops_t *ops) {
    CHECK(pod_ws_gcm_selftest(ops) == 0);
    for (unsigned i = 0; i < sizeof WV_SEAL / sizeof WV_SEAL[0]; ++i) {
        const wv_seal_t *v = &WV_SEAL[i];
        uint8_t aad[POD_WS_AAD_MAX];
        int al = pod_ws_aad(aad, sizeof aad, WV_SYNC_ID, v->method, v->target, v->ctr);
        CHECK(al == (int)v->aad_len && memcmp(aad, v->aad, v->aad_len) == 0);
        uint8_t nonce[12];
        pod_ws_nonce(nonce, WV_SYNC_ID, v->rctr);
        static uint8_t out[2048];
        int n = pod_ws_seal(ops, WV_K_ENC, nonce, aad, (size_t)al, v->pt, v->pt_len, out, sizeof out);
        CHECK(n == (int)v->sealed_len && memcmp(out, v->sealed, v->sealed_len) == 0);
        /* streamed in uneven pieces (as the pod sends HTTP chunks) */
        pod_ws_sealer_t s;
        static uint8_t st[2048];
        size_t pos = POD_WS_SEAL_HDR;
        CHECK(pod_ws_seal_begin(&s, ops, WV_K_ENC, nonce, aad, (size_t)al, st) == 0);
        uint32_t off = 0, step = 5;
        int ok = 1;
        while (off < v->pt_len) {
            uint32_t k = v->pt_len - off < step ? v->pt_len - off : step;
            int w = pod_ws_seal_update(&s, v->pt + off, k, st + pos, sizeof st - pos);
            if (w < 0) ok = 0;
            else pos += (size_t)w;
            off += k;
            step = step * 2 + 3;
        }
        int w = pod_ws_seal_finish(&s, st + pos, sizeof st - pos);
        CHECK(ok && w >= 16);
        pos += (size_t)(w > 0 ? w : 0);
        CHECK(pos == v->sealed_len && memcmp(st, v->sealed, v->sealed_len) == 0);
        CHECK(pod_ws_seal_finish(&s, st, sizeof st) == -1); /* one body per begin */
    }
    /* too small output */
    uint8_t nonce[12], out[40];
    pod_ws_nonce(nonce, WV_SYNC_ID, 1);
    CHECK(pod_ws_seal(ops, WV_K_ENC, nonce, NULL, 0, WV_SEAL_PT0, 19, out, sizeof out) == -1);
}

static void test_seal(void) {
    pod_gcm_ops_t ops;
    CHECK(gcm_openssl_ops(&ops) == 0);
    check_seals(&ops);
    buf_ctx_t b;
    memset(&b, 0, sizeof b);
    b.inner = ops;
    pod_gcm_ops_t bops = {&b, b_start, b_update, b_finish};
    check_seals(&bops);
    /* a broken primitive fails the self-test */
    uint8_t key0 = WV_K_ENC[0];
    (void)key0;
    pod_gcm_ops_t none = {NULL, NULL, NULL, NULL};
    CHECK(pod_ws_gcm_selftest(&none) != 0);
    gcm_openssl_free(&ops);
}

static void test_creds(void) {
    uint8_t blob[POD_BLE_LEN_WIFI_SET_MAX];
    pod_ws_creds_t c;
    /* ssid "lab", pass "password1", key 1..32 */
    size_t n = 0;
    blob[n++] = 3;
    memcpy(blob + n, "lab", 3);
    n += 3;
    blob[n++] = 9;
    memcpy(blob + n, "password1", 9);
    n += 9;
    for (unsigned i = 0; i < 32; ++i) blob[n++] = (uint8_t)(i + 1);
    CHECK(n + 1 == 35 + 3 + 9); /* the BLE write adds the opcode */
    CHECK(pod_ws_creds_parse(blob, n, &c) == 0);
    CHECK(c.ssid_len == 3 && strcmp(c.ssid, "lab") == 0 && c.pass_len == 9 &&
          strcmp(c.pass, "password1") == 0 && c.key[0] == 1 && c.key[31] == 32);
    CHECK(pod_ws_creds_parse(blob, n - 1, &c) == POD_WS_SET_ERR_LEN);
    CHECK(pod_ws_creds_parse(blob, n + 1, &c) == POD_WS_SET_ERR_LEN);
    CHECK(pod_ws_creds_parse(blob, 0, &c) == POD_WS_SET_ERR_LEN);
    /* open network */
    uint8_t open_[1 + 4 + 1 + 32];
    open_[0] = 4;
    memcpy(open_ + 1, "open", 4);
    open_[5] = 0;
    memset(open_ + 6, 0x11, 32);
    CHECK(pod_ws_creds_parse(open_, sizeof open_, &c) == 0 && c.pass_len == 0 && c.pass[0] == 0);
    /* all-zero key */
    memset(open_ + 6, 0, 32);
    CHECK(pod_ws_creds_parse(open_, sizeof open_, &c) == POD_WS_SET_ERR_KEY);
    memset(open_ + 6, 0x11, 32);
    /* NUL in ssid */
    open_[2] = 0;
    CHECK(pod_ws_creds_parse(open_, sizeof open_, &c) == POD_WS_SET_ERR_SSID);
    open_[2] = 'p';
    /* empty ssid */
    uint8_t e[1 + 1 + 32];
    e[0] = 0;
    e[1] = 0;
    memset(e + 2, 1, 32);
    CHECK(pod_ws_creds_parse(e, sizeof e, &c) == POD_WS_SET_ERR_SSID);
    /* 33-byte ssid */
    uint8_t big[1 + 33 + 1 + 32];
    big[0] = 33;
    memset(big + 1, 'x', 33);
    big[34] = 0;
    memset(big + 35, 1, 32);
    CHECK(pod_ws_creds_parse(big, sizeof big, &c) == POD_WS_SET_ERR_SSID);
    /* short pass, control char, 64-char PSK hex / non-hex, 65-char pass */
    blob[4] = 7;
    CHECK(pod_ws_creds_parse(blob, n - 2, &c) == POD_WS_SET_ERR_PASS);
    blob[4] = 9;
    blob[6] = 0x07;
    CHECK(pod_ws_creds_parse(blob, n, &c) == POD_WS_SET_ERR_PASS);
    uint8_t max[POD_BLE_LEN_WIFI_SET_MAX - 1];
    size_t m = 0;
    max[m++] = 32;
    memset(max + m, 's', 32);
    m += 32;
    max[m++] = 64;
    memset(max + m, 'A', 64);
    m += 64;
    memset(max + m, 9, 32);
    m += 32;
    CHECK(m == POD_BLE_LEN_WIFI_SET_MAX - 1);
    CHECK(pod_ws_creds_parse(max, m, &c) == 0 && c.pass_len == 64);
    max[34] = 'g';
    CHECK(pod_ws_creds_parse(max, m, &c) == POD_WS_SET_ERR_PASS);
    CHECK(POD_BLE_CONTROL_MAX >= POD_BLE_LEN_WIFI_SET_MAX);
    CHECK(POD_BLE_LEN_WIFI_SET_MIN == 1 + 35);
}

static void test_routes(void) {
    pod_ws_route_t r;
    CHECK(pod_ws_route("GET", "/v1/info", &r) == POD_WS_R_INFO);
    CHECK(pod_ws_route("POST", "/v1/info", &r) == POD_WS_ROUTE_METHOD);
    CHECK(pod_ws_route("GET", "/v1/segments", &r) == POD_WS_R_LIST);
    CHECK(pod_ws_route("POST", "/v1/done", &r) == POD_WS_R_DONE);
    CHECK(pod_ws_route("GET", "/v1/done", &r) == POD_WS_ROUTE_METHOD);
    CHECK(pod_ws_route("GET", "/v1/segments/0000002a/0003?offset=16384&len=16384", &r) ==
              POD_WS_R_READ &&
          r.session == 0x2a && r.segment == 3 && r.offset == 16384 && r.len == 16384);
    CHECK(pod_ws_route("GET", "/v1/segments/ffffffff/ffff?offset=4294967295&len=1", &r) ==
              POD_WS_R_READ &&
          r.session == 0xFFFFFFFFu && r.segment == 0xFFFF && r.offset == 0xFFFFFFFFu);
    CHECK(pod_ws_route("GET", "/v1/segments/0000002a/0003?offset=0&len=16385", &r) ==
          POD_WS_ROUTE_BAD_QUERY);
    CHECK(pod_ws_route("GET", "/v1/segments/0000002a/0003?offset=0&len=0", &r) ==
          POD_WS_ROUTE_BAD_QUERY);
    CHECK(pod_ws_route("GET", "/v1/segments/0000002a/0003?offset=4294967296&len=1", &r) ==
          POD_WS_ROUTE_BAD_QUERY);
    CHECK(pod_ws_route("GET", "/v1/segments/0000002a/0003?len=1&offset=0", &r) ==
          POD_WS_ROUTE_BAD_QUERY);
    CHECK(pod_ws_route("GET", "/v1/segments/0000002a/0003?offset=0&len=1&x=1", &r) ==
          POD_WS_ROUTE_BAD_QUERY);
    CHECK(pod_ws_route("GET", "/v1/segments/0000002a/0003", &r) == POD_WS_ROUTE_BAD_QUERY);
    CHECK(pod_ws_route("GET", "/v1/segments/0000002A/0003?offset=0&len=1", &r) ==
          POD_WS_ROUTE_NOT_FOUND);
    CHECK(pod_ws_route("GET", "/v1/segments/2a/3?offset=0&len=1", &r) == POD_WS_ROUTE_NOT_FOUND);
    CHECK(pod_ws_route("POST", "/v1/segments/0000002a/0003/ack", &r) == POD_WS_R_ACK &&
          r.session == 0x2a && r.segment == 3);
    CHECK(pod_ws_route("GET", "/v1/segments/0000002a/0003/ack", &r) == POD_WS_ROUTE_METHOD);
    CHECK(pod_ws_route("POST", "/v1/segments/0000002a/0003/ackx", &r) == POD_WS_ROUTE_NOT_FOUND);
    CHECK(pod_ws_route("GET", "/v2/info", &r) == POD_WS_ROUTE_NOT_FOUND);
    CHECK(pod_ws_route("GET", "/v1/info?x", &r) == POD_WS_ROUTE_NOT_FOUND);
    uint8_t h[POD_WS_DATA_HDR];
    CHECK(pod_ws_put_data_hdr(h, sizeof h, 0x2a, 3, 1000, 16) == (int)POD_WS_DATA_HDR);
    CHECK(h[0] == 0x10 && h[1] == 0x2a && h[5] == 3 && h[7] == 0xe8 && h[8] == 3 && h[11] == 16);
    CHECK(pod_ws_put_data_hdr(h, sizeof h - 1, 0, 0, 0, 0) == -1);
    uint8_t rec[2 + POD_BLE_WIFI_PAYLOAD];
    const uint8_t ip[4] = {192, 168, 1, 50};
    CHECK(pod_ble_put_wifi(rec, sizeof rec, POD_WS_ST_SERVING, 0, ip, 8080, WV_SYNC_ID) ==
          (int)sizeof rec);
    CHECK(rec[0] == 0x0F && rec[1] == 16 && rec[2] == 3 && rec[4] == 192 && rec[7] == 50 &&
          rec[8] == 0x90 && rec[9] == 0x1F && memcmp(rec + 10, WV_SYNC_ID, 8) == 0);
    CHECK(pod_ble_put_wifi(rec, sizeof rec - 1, 0, 0, NULL, 0, NULL) == -1);
    CHECK(pod_ws_status_byte(1, POD_WS_ST_SERVING, POD_WS_RES_LINK) == (1 | (3 << 1) | (8 << 4)));
    /* status byte 47 */
    pod_status_t st;
    memset(&st, 0, sizeof st);
    st.wifi = 0xA7;
    uint8_t sb[POD_STATUS_LEN];
    CHECK(pod_status_put(sb, sizeof sb, &st) == (int)POD_STATUS_LEN && sb[47] == 0xA7);
}

static uint8_t step(pod_ws_t *w, uint32_t now, uint8_t start, uint8_t stop, uint8_t done,
                    uint8_t sealed, uint8_t joined, uint8_t lost, uint8_t act, uint8_t fail) {
    pod_ws_in_t in = {now, start, stop, done, sealed, joined, lost, act, fail};
    return pod_ws_step(w, &in);
}

static void test_state_machine(void) {
    pod_ws_t w;
    pod_ws_init(&w);
    CHECK(step(&w, 0, 0, 1, 1, 1, 1, 1, 1, 0) == 0 && w.state == POD_WS_ST_IDLE);
    /* happy path, was recording */
    CHECK(step(&w, 1000, 1, 0, 0, 0, 0, 0, 0, 0) == (POD_WS_ACT_PAUSE | POD_WS_ACT_EVENT));
    w.was_recording = 1;
    CHECK(step(&w, 1000 + POD_WS_STOP_MS - 1, 0, 0, 0, 1, 0, 0, 0, 0) == 0);
    CHECK(step(&w, 1000 + POD_WS_STOP_MS, 0, 0, 0, 0, 0, 0, 0, 0) == 0); /* not sealed yet */
    CHECK(step(&w, 1000 + POD_WS_STOP_MS + 1, 0, 0, 0, 1, 0, 0, 0, 0) ==
          (POD_WS_ACT_JOIN | POD_WS_ACT_EVENT));
    CHECK(w.state == POD_WS_ST_CONNECTING);
    CHECK(step(&w, 5000, 0, 0, 0, 1, 1, 0, 0, 0) == (POD_WS_ACT_SERVE | POD_WS_ACT_EVENT));
    CHECK(w.state == POD_WS_ST_SERVING);
    CHECK(step(&w, 5000 + POD_WS_IDLE_MS - 1, 0, 0, 0, 1, 1, 0, 1, 0) == 0); /* activity */
    CHECK(step(&w, 5000 + 2 * POD_WS_IDLE_MS - 2, 0, 0, 0, 1, 1, 0, 0, 0) == 0);
    CHECK(step(&w, 5000 + 2 * POD_WS_IDLE_MS, 0, 0, 1, 1, 1, 0, 0, 0) ==
          (POD_WS_ACT_TEARDOWN | POD_WS_ACT_EVENT | POD_WS_ACT_RESUME));
    CHECK(w.state == POD_WS_ST_IDLE && w.result == POD_WS_RES_OK && w.was_recording == 0);
    /* seal timeout, idle timeout, not recording before: no resume */
    CHECK(step(&w, 0, 1, 0, 0, 0, 0, 0, 0, 0) & POD_WS_ACT_PAUSE);
    CHECK(step(&w, POD_WS_SEAL_MS - 1, 0, 0, 0, 0, 0, 0, 0, 0) == 0);
    CHECK(step(&w, POD_WS_SEAL_MS, 0, 0, 0, 0, 0, 0, 0, 0) & POD_WS_ACT_JOIN);
    CHECK(step(&w, POD_WS_SEAL_MS + 1, 0, 0, 0, 0, 1, 0, 0, 0) & POD_WS_ACT_SERVE);
    CHECK(step(&w, POD_WS_SEAL_MS + 1 + POD_WS_IDLE_MS, 0, 0, 0, 0, 1, 0, 0, 0) ==
          (POD_WS_ACT_TEARDOWN | POD_WS_ACT_EVENT));
    CHECK(w.result == POD_WS_RES_IDLE);
    /* connect timeout with recording: resume */
    step(&w, 0, 1, 0, 0, 1, 0, 0, 0, 0);
    w.was_recording = 1;
    step(&w, POD_WS_STOP_MS, 0, 0, 0, 1, 0, 0, 0, 0);
    CHECK(step(&w, POD_WS_STOP_MS + POD_WS_CONNECT_MS - 1, 0, 0, 0, 1, 0, 0, 0, 0) == 0);
    CHECK(step(&w, POD_WS_STOP_MS + POD_WS_CONNECT_MS, 0, 0, 0, 1, 0, 0, 0, 0) ==
          (POD_WS_ACT_TEARDOWN | POD_WS_ACT_EVENT | POD_WS_ACT_RESUME));
    CHECK(w.result == POD_WS_RES_CONNECT);
    /* every state: stop -> teardown without resume; fail -> teardown with that result */
    for (unsigned target = POD_WS_ST_STOPPING; target <= POD_WS_ST_SERVING; ++target) {
        for (int kind = 0; kind < 3; ++kind) {
            pod_ws_init(&w);
            step(&w, 100, 1, 0, 0, 1, 0, 0, 0, 0);
            w.was_recording = 1;
            if (target >= POD_WS_ST_CONNECTING) step(&w, 100 + POD_WS_STOP_MS, 0, 0, 0, 1, 0, 0, 0, 0);
            if (target >= POD_WS_ST_SERVING) step(&w, 200 + POD_WS_STOP_MS, 0, 0, 0, 1, 1, 0, 0, 0);
            CHECK(w.state == target);
            uint8_t a;
            if (kind == 0) {
                a = step(&w, 300 + POD_WS_STOP_MS, 0, 1, 0, 1, 1, 0, 0, 0);
                CHECK(a == (POD_WS_ACT_TEARDOWN | POD_WS_ACT_EVENT) && w.result == POD_WS_RES_ABORTED);
            } else if (kind == 1) {
                a = step(&w, 300 + POD_WS_STOP_MS, 0, 0, 0, 1, 1, 0, 0, POD_WS_RES_LOW_MEM);
                CHECK(a == (POD_WS_ACT_TEARDOWN | POD_WS_ACT_EVENT | POD_WS_ACT_RESUME) &&
                      w.result == POD_WS_RES_LOW_MEM);
            } else {
                a = step(&w, 300 + POD_WS_STOP_MS, 0, 0, 0, 1, 1, 1, 0, 0);
                if (target == POD_WS_ST_SERVING) {
                    CHECK((a & POD_WS_ACT_TEARDOWN) && w.result == POD_WS_RES_WIFI_LOST);
                } else {
                    CHECK(!(a & POD_WS_ACT_TEARDOWN)); /* wifi_lost only counts while serving */
                    continue;
                }
            }
            CHECK(w.state == POD_WS_ST_IDLE);
        }
    }
    /* millis() wrap */
    pod_ws_init(&w);
    step(&w, 0xFFFFFF00u, 1, 0, 0, 1, 0, 0, 0, 0);
    CHECK(step(&w, 0xFFFFFF00u + POD_WS_STOP_MS, 0, 0, 0, 1, 0, 0, 0, 0) & POD_WS_ACT_JOIN);
}

void test_wsync(int *checks, int *failures) {
    g_checks = checks;
    g_failures = failures;
    test_sha_hmac();
    test_hmac_backends();
    test_auth();
    test_seal();
    test_creds();
    test_routes();
    test_state_machine();
}
