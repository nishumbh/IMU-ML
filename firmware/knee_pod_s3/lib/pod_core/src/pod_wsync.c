/* Pure C part of the thigh's Wi-Fi sync. See pod_wsync.h. */
#include "pod_wsync.h"

#include <string.h>

#if defined(ESP_PLATFORM)
#include "mbedtls/md.h"
#endif

/* ---- HMAC backend --------------------------------------------------------------------- */
#if defined(ESP_PLATFORM)
/* mbedTLS: SHA-256 runs on the C3's SHA accelerator. A failure leaves an all-zero MAC (and
 * zero subkeys), which no request matches and which pod_ws_hmac_selftest catches. */
static void hmac_build_default(const uint8_t *key, size_t key_len, const uint8_t *msg, size_t n,
                               uint8_t out[32]) {
    const mbedtls_md_info_t *info = mbedtls_md_info_from_type(MBEDTLS_MD_SHA256);
    if (!info || mbedtls_md_hmac(info, key, key_len, msg, n, out) != 0) memset(out, 0, 32);
}
#else
static void hmac_build_default(const uint8_t *key, size_t key_len, const uint8_t *msg, size_t n,
                               uint8_t out[32]) {
    pod_hmac_sha256(key, key_len, msg, n, out);
}
#endif

static pod_hmac_fn_t s_hmac = hmac_build_default;

void pod_ws_set_hmac(pod_hmac_fn_t fn) { s_hmac = fn ? fn : hmac_build_default; }

void pod_ws_hmac_sha256(const uint8_t *key, size_t key_len, const uint8_t *msg, size_t n,
                        uint8_t out[32]) {
    s_hmac(key, key_len, msg, n, out);
}

int pod_ws_hmac_selftest(void) {
    /* RFC 4231 test case 2: key "Jefe" */
    static const uint8_t RFC2[32] = {0x5b, 0xdc, 0xc1, 0x46, 0xbf, 0x60, 0x75, 0x4e, 0x6a, 0x04, 0x24,
                                     0x26, 0x08, 0x95, 0x75, 0xc7, 0x5a, 0x00, 0x3f, 0x08, 0x9d, 0x27,
                                     0x39, 0x83, 0x9d, 0xec, 0x58, 0xb9, 0x64, 0xec, 0x38, 0x43};
    /* RFC 4231 test case 6: 131-byte key 0xaa (hashed first) */
    static const uint8_t RFC6[32] = {0x60, 0xe4, 0x31, 0x59, 0x1e, 0xe0, 0xb6, 0x7f, 0x0d, 0x8a, 0x26,
                                     0xaa, 0xcb, 0xf5, 0xb7, 0x7f, 0x8e, 0x0b, 0xc6, 0x21, 0x37, 0x28,
                                     0xc5, 0x14, 0x05, 0x46, 0x04, 0x0f, 0x0e, 0xe3, 0x7f, 0x54};
    static const char M2[] = "what do ya want for nothing?";
    static const char M6[] = "Test Using Larger Than Block-Size Key - Hash Key First";
    uint8_t key[131], mac[32];
    int bad = 0;
    pod_ws_hmac_sha256((const uint8_t *)"Jefe", 4, (const uint8_t *)M2, sizeof M2 - 1, mac);
    bad |= memcmp(mac, RFC2, 32) != 0;
    memset(key, 0xaa, sizeof key);
    pod_ws_hmac_sha256(key, sizeof key, (const uint8_t *)M6, sizeof M6 - 1, mac);
    bad |= memcmp(mac, RFC6, 32) != 0;
    return bad ? -1 : 0;
}

#if !defined(ESP_PLATFORM)
/* ---- SHA-256 (pure C, host only) --------------------------------------------------- */
static const uint32_t K256[64] = {
    0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u, 0x3956c25bu, 0x59f111f1u, 0x923f82a4u,
    0xab1c5ed5u, 0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u, 0x72be5d74u, 0x80deb1feu,
    0x9bdc06a7u, 0xc19bf174u, 0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu, 0x2de92c6fu,
    0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau, 0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u,
    0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u, 0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu,
    0x53380d13u, 0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u, 0xa2bfe8a1u, 0xa81a664bu,
    0xc24b8b70u, 0xc76c51a3u, 0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u, 0x19a4c116u,
    0x1e376c08u, 0x2748774cu, 0x34b0bcb5u, 0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
    0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u, 0x90befffau, 0xa4506cebu, 0xbef9a3f7u,
    0xc67178f2u};

static uint32_t ror32(uint32_t x, unsigned n) { return (x >> n) | (x << (32u - n)); }

static void sha256_block(pod_sha256_t *c, const uint8_t *p) {
    uint32_t w[64];
    for (unsigned i = 0; i < 16; ++i) {
        w[i] = ((uint32_t)p[4 * i] << 24) | ((uint32_t)p[4 * i + 1] << 16) |
               ((uint32_t)p[4 * i + 2] << 8) | (uint32_t)p[4 * i + 3];
    }
    for (unsigned i = 16; i < 64; ++i) {
        uint32_t s0 = ror32(w[i - 15], 7) ^ ror32(w[i - 15], 18) ^ (w[i - 15] >> 3);
        uint32_t s1 = ror32(w[i - 2], 17) ^ ror32(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    uint32_t a = c->h[0], b = c->h[1], cc = c->h[2], d = c->h[3];
    uint32_t e = c->h[4], f = c->h[5], g = c->h[6], h = c->h[7];
    for (unsigned i = 0; i < 64; ++i) {
        uint32_t S1 = ror32(e, 6) ^ ror32(e, 11) ^ ror32(e, 25);
        uint32_t ch = (e & f) ^ (~e & g);
        uint32_t t1 = h + S1 + ch + K256[i] + w[i];
        uint32_t S0 = ror32(a, 2) ^ ror32(a, 13) ^ ror32(a, 22);
        uint32_t mj = (a & b) ^ (a & cc) ^ (b & cc);
        uint32_t t2 = S0 + mj;
        h = g;
        g = f;
        f = e;
        e = d + t1;
        d = cc;
        cc = b;
        b = a;
        a = t1 + t2;
    }
    c->h[0] += a;
    c->h[1] += b;
    c->h[2] += cc;
    c->h[3] += d;
    c->h[4] += e;
    c->h[5] += f;
    c->h[6] += g;
    c->h[7] += h;
}

void pod_sha256_init(pod_sha256_t *c) {
    static const uint32_t H0[8] = {0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u, 0xa54ff53au,
                                   0x510e527fu, 0x9b05688cu, 0x1f83d9abu, 0x5be0cd19u};
    memcpy(c->h, H0, sizeof H0);
    c->bits = 0;
    c->n = 0;
}

void pod_sha256_update(pod_sha256_t *c, const uint8_t *d, size_t n) {
    c->bits += (uint64_t)n * 8u;
    while (n > 0) {
        size_t take = 64u - c->n;
        if (take > n) take = n;
        memcpy(c->buf + c->n, d, take);
        c->n += (uint32_t)take;
        d += take;
        n -= take;
        if (c->n == 64u) {
            sha256_block(c, c->buf);
            c->n = 0;
        }
    }
}

void pod_sha256_final(pod_sha256_t *c, uint8_t out[32]) {
    uint64_t bits = c->bits;
    uint8_t pad = 0x80;
    pod_sha256_update(c, &pad, 1);
    pad = 0;
    while (c->n != 56u) pod_sha256_update(c, &pad, 1);
    uint8_t len[8];
    for (unsigned i = 0; i < 8; ++i) len[i] = (uint8_t)(bits >> (56u - 8u * i));
    pod_sha256_update(c, len, 8);
    for (unsigned i = 0; i < 8; ++i) {
        out[4 * i] = (uint8_t)(c->h[i] >> 24);
        out[4 * i + 1] = (uint8_t)(c->h[i] >> 16);
        out[4 * i + 2] = (uint8_t)(c->h[i] >> 8);
        out[4 * i + 3] = (uint8_t)c->h[i];
    }
    pod_wipe(c, sizeof *c);
}

void pod_hmac_sha256(const uint8_t *key, size_t key_len, const uint8_t *msg, size_t n,
                     uint8_t out[32]) {
    uint8_t k[64], pad[64], inner[32];
    pod_sha256_t c;
    memset(k, 0, sizeof k);
    if (key_len > 64) {
        pod_sha256_init(&c);
        pod_sha256_update(&c, key, key_len);
        pod_sha256_final(&c, k);
    } else if (key_len > 0) {
        memcpy(k, key, key_len);
    }
    for (unsigned i = 0; i < 64; ++i) pad[i] = (uint8_t)(k[i] ^ 0x36u);
    pod_sha256_init(&c);
    pod_sha256_update(&c, pad, 64);
    pod_sha256_update(&c, msg, n);
    pod_sha256_final(&c, inner);
    for (unsigned i = 0; i < 64; ++i) pad[i] = (uint8_t)(k[i] ^ 0x5cu);
    pod_sha256_init(&c);
    pod_sha256_update(&c, pad, 64);
    pod_sha256_update(&c, inner, 32);
    pod_sha256_final(&c, out);
    pod_wipe(k, sizeof k);
    pod_wipe(pad, sizeof pad);
    pod_wipe(inner, sizeof inner);
}

#endif /* !ESP_PLATFORM */

int pod_ct_equal(const uint8_t *a, const uint8_t *b, size_t n) {
    uint8_t diff = 0;
    for (size_t i = 0; i < n; ++i) diff |= (uint8_t)(a[i] ^ b[i]);
    return diff == 0;
}

void pod_wipe(void *p, size_t n) {
    volatile uint8_t *v = (volatile uint8_t *)p;
    for (size_t i = 0; i < n; ++i) v[i] = 0;
}

/* ---- WIFI_SET ------------------------------------------------------------------------ */
static int is_hex_lc_or_uc(uint8_t c) {
    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
}

int pod_ws_creds_parse(const uint8_t *in, size_t len, pod_ws_creds_t *out) {
    if (!in || !out || len < 1) return POD_WS_SET_ERR_LEN;
    size_t s = in[0];
    if (len < 1 + s + 1) return POD_WS_SET_ERR_LEN;
    size_t p = in[1 + s];
    if (len != 1 + s + 1 + p + POD_WS_KEY_LEN) return POD_WS_SET_ERR_LEN;
    if (s == 0 || s > POD_WS_SSID_MAX) return POD_WS_SET_ERR_SSID;
    for (size_t i = 0; i < s; ++i) {
        if (in[1 + i] == 0) return POD_WS_SET_ERR_SSID;
    }
    const uint8_t *pass = in + 2 + s;
    if ((p > 0 && p < 8) || p > POD_WS_PASS_MAX) return POD_WS_SET_ERR_PASS;
    for (size_t i = 0; i < p; ++i) {
        uint8_t c = pass[i];
        if (p == 64 ? !is_hex_lc_or_uc(c) : (c < 0x20 || c > 0x7E)) return POD_WS_SET_ERR_PASS;
    }
    const uint8_t *key = pass + p;
    uint8_t any = 0;
    for (size_t i = 0; i < POD_WS_KEY_LEN; ++i) any |= key[i];
    if (!any) return POD_WS_SET_ERR_KEY;
    memset(out, 0, sizeof *out);
    out->ssid_len = (uint8_t)s;
    memcpy(out->ssid, in + 1, s);
    out->pass_len = (uint8_t)p;
    memcpy(out->pass, pass, p);
    memcpy(out->key, key, POD_WS_KEY_LEN);
    return 0;
}

/* ---- keys and request authentication ------------------------------------------------ */
void pod_ws_derive_keys(const uint8_t sync_key[32], uint8_t k_mac[32], uint8_t k_enc[32]) {
    static const char LMAC[] = "kneepod-wifi-v1 mac";
    static const char LENC[] = "kneepod-wifi-v1 enc";
    pod_ws_hmac_sha256(sync_key, 32, (const uint8_t *)LMAC, sizeof LMAC - 1, k_mac);
    pod_ws_hmac_sha256(sync_key, 32, (const uint8_t *)LENC, sizeof LENC - 1, k_enc);
}

static void put32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

/* magic | sync_id | method_len u8 | method | target_len u16 | target | ctr u32. Returns the
 * length or -1. */
static int put_req_prefix(uint8_t *out, size_t cap, const char *magic, const uint8_t sync_id[8],
                          const char *method, const char *target, uint32_t ctr) {
    if (!out || !sync_id || !method || !target) return -1;
    size_t ml = strlen(method), tl = strlen(target);
    if (ml == 0 || ml > POD_WS_METHOD_MAX || tl == 0 || tl > POD_WS_TARGET_MAX) return -1;
    size_t need = 4 + 8 + 1 + ml + 2 + tl + 4;
    if (cap < need) return -1;
    uint8_t *p = out;
    memcpy(p, magic, 4);
    p += 4;
    memcpy(p, sync_id, 8);
    p += 8;
    *p++ = (uint8_t)ml;
    memcpy(p, method, ml);
    p += ml;
    *p++ = (uint8_t)tl;
    *p++ = (uint8_t)(tl >> 8);
    memcpy(p, target, tl);
    p += tl;
    put32(p, ctr);
    p += 4;
    return (int)(p - out);
}

int pod_ws_auth_msg(uint8_t *out, size_t cap, const uint8_t sync_id[8], const char *method,
                    const char *target, uint32_t ctr, const uint8_t *body, size_t body_len) {
    if (body_len > POD_WS_BODY_MAX || (body_len && !body)) return -1;
    int n = put_req_prefix(out, cap, "KPQ1", sync_id, method, target, ctr);
    if (n < 0 || (size_t)n + 4 + body_len > cap) return -1;
    put32(out + n, (uint32_t)body_len);
    if (body_len) memcpy(out + n + 4, body, body_len);
    return n + 4 + (int)body_len;
}

static int hexval(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1; /* upper case is refused: one spelling only */
}

int pod_ws_auth_parse(const char *hdr, uint32_t *ctr, uint8_t mac[32]) {
    if (!hdr || strlen(hdr) != POD_WS_AUTH_HEX_LEN) return POD_WS_AUTH_ERR_FORMAT;
    uint32_t c = 0;
    for (unsigned i = 0; i < 8; ++i) {
        int v = hexval(hdr[i]);
        if (v < 0) return POD_WS_AUTH_ERR_FORMAT;
        c = (c << 4) | (uint32_t)v;
    }
    for (unsigned i = 0; i < 32; ++i) {
        int hi = hexval(hdr[8 + 2 * i]), lo = hexval(hdr[9 + 2 * i]);
        if (hi < 0 || lo < 0) return POD_WS_AUTH_ERR_FORMAT;
        mac[i] = (uint8_t)((hi << 4) | lo);
    }
    *ctr = c;
    return 0;
}

void pod_ws_auth_format(char out[POD_WS_AUTH_HEX_LEN + 1], uint32_t ctr, const uint8_t mac[32]) {
    static const char HEX[] = "0123456789abcdef";
    for (unsigned i = 0; i < 8; ++i) out[i] = HEX[(ctr >> (28u - 4u * i)) & 0xFu];
    for (unsigned i = 0; i < 32; ++i) {
        out[8 + 2 * i] = HEX[mac[i] >> 4];
        out[9 + 2 * i] = HEX[mac[i] & 0xFu];
    }
    out[POD_WS_AUTH_HEX_LEN] = 0;
}

int pod_ws_auth_check(const uint8_t k_mac[32], const uint8_t sync_id[8], uint32_t *last_ctr,
                      const char *method, const char *target, const char *hdr,
                      const uint8_t *body, size_t body_len, uint32_t *ctr_out) {
    uint32_t ctr;
    uint8_t mac[32], want[32];
    uint8_t msg[4 + 8 + 1 + POD_WS_METHOD_MAX + 2 + POD_WS_TARGET_MAX + 4 + 4 + POD_WS_BODY_MAX];
    if (pod_ws_auth_parse(hdr, &ctr, mac) != 0) return POD_WS_AUTH_ERR_FORMAT;
    int n = pod_ws_auth_msg(msg, sizeof msg, sync_id, method, target, ctr, body, body_len);
    if (n < 0) return POD_WS_AUTH_ERR_SIZE;
    pod_ws_hmac_sha256(k_mac, 32, msg, (size_t)n, want);
    int same = pod_ct_equal(mac, want, 32);
    pod_wipe(want, sizeof want);
    if (!same) return POD_WS_AUTH_ERR_MAC;
    /* Only an authentic request may move the counter (and only an authentic one is told
     * it is a replay). */
    if (ctr <= *last_ctr) return POD_WS_AUTH_ERR_REPLAY;
    *last_ctr = ctr;
    if (ctr_out) *ctr_out = ctr;
    return POD_WS_AUTH_OK;
}

/* ---- sealing ---------------------------------------------------------------------------- */
void pod_ws_nonce(uint8_t out[12], const uint8_t sync_id[8], uint32_t rctr) {
    memcpy(out, sync_id, 8);
    put32(out + 8, rctr);
}

int pod_ws_aad(uint8_t *out, size_t cap, const uint8_t sync_id[8], const char *method,
               const char *target, uint32_t ctr) {
    return put_req_prefix(out, cap, "KPR1", sync_id, method, target, ctr);
}

int pod_ws_seal_begin(pod_ws_sealer_t *s, const pod_gcm_ops_t *ops, const uint8_t k_enc[32],
                      const uint8_t nonce[12], const uint8_t *aad, size_t aad_len,
                      uint8_t hdr[POD_WS_SEAL_HDR]) {
    if (!s || !ops || !ops->start || !ops->update || !ops->finish || !k_enc || !nonce || !hdr)
        return -1;
    s->ops = ops;
    s->ok = ops->start(ops->ctx, k_enc, nonce, aad, aad_len) == 0;
    if (!s->ok) return -1;
    memcpy(hdr, POD_WS_SEAL_MAGIC, 4);
    memcpy(hdr + 4, nonce, 12);
    return 0;
}

int pod_ws_seal_update(pod_ws_sealer_t *s, const uint8_t *in, size_t n, uint8_t *out,
                       size_t cap) {
    if (!s || !s->ok) return -1;
    if (n == 0) return 0;
    if (!in || !out || cap < n + 15) {
        s->ok = 0;
        return -1;
    }
    size_t w = 0;
    if (s->ops->update(s->ops->ctx, in, n, out, cap, &w) != 0 || w > cap) {
        s->ok = 0;
        return -1;
    }
    return (int)w;
}

int pod_ws_seal_finish(pod_ws_sealer_t *s, uint8_t *out, size_t cap) {
    if (!s || !s->ok || !out || cap < 15 + POD_WS_TAG_LEN) return -1;
    size_t w = 0;
    uint8_t tag[16];
    if (s->ops->finish(s->ops->ctx, out, cap - POD_WS_TAG_LEN, &w, tag) != 0 ||
        w > cap - POD_WS_TAG_LEN) {
        s->ok = 0;
        return -1;
    }
    memcpy(out + w, tag, 16);
    s->ok = 0; /* one body per begin */
    return (int)(w + 16);
}

int pod_ws_seal(const pod_gcm_ops_t *ops, const uint8_t k_enc[32], const uint8_t nonce[12],
                const uint8_t *aad, size_t aad_len, const uint8_t *pt, size_t n, uint8_t *out,
                size_t cap) {
    pod_ws_sealer_t s;
    if (!out || cap < POD_WS_SEAL_HDR + n + 15 + POD_WS_TAG_LEN) return -1;
    if (pod_ws_seal_begin(&s, ops, k_enc, nonce, aad, aad_len, out) != 0) return -1;
    size_t pos = POD_WS_SEAL_HDR;
    int w = pod_ws_seal_update(&s, pt, n, out + pos, cap - pos);
    if (w < 0) return -1;
    pos += (size_t)w;
    w = pod_ws_seal_finish(&s, out + pos, cap - pos);
    if (w < 0) return -1;
    return (int)(pos + (size_t)w);
}

int pod_ws_gcm_selftest(const pod_gcm_ops_t *ops) {
    /* Generated with Python cryptography AESGCM: key 00..1f, iv a0..ab, aad "KPR1-selftest",
     * pt[i] = (7 i + 3) & 0xff, 40 bytes. */
    static const uint8_t CT[40] = {
        0xe5, 0x12, 0x6d, 0x35, 0x5a, 0xed, 0x2f, 0x8b, 0x59, 0x27, 0xce, 0x83, 0x50, 0x24,
        0xa5, 0xb2, 0x03, 0xd6, 0xd8, 0x98, 0x1d, 0x21, 0xdf, 0xc8, 0x37, 0xbc, 0x9f, 0x46,
        0xb8, 0x65, 0xa0, 0xdd, 0x31, 0x9c, 0xb6, 0x07, 0x50, 0x24, 0x5e, 0x29};
    static const uint8_t TAG[16] = {0x3f, 0x6e, 0x1b, 0x8f, 0xd3, 0x02, 0xa6, 0xa5,
                                    0xab, 0xdb, 0x65, 0x36, 0x2e, 0x2e, 0xed, 0xa9};
    static const char AAD[] = "KPR1-selftest";
    uint8_t key[32], iv[12], pt[40], out[POD_WS_SEAL_HDR + 40 + 15 + 16];
    for (unsigned i = 0; i < 32; ++i) key[i] = (uint8_t)i;
    for (unsigned i = 0; i < 12; ++i) iv[i] = (uint8_t)(0xA0u + i);
    for (unsigned i = 0; i < 40; ++i) pt[i] = (uint8_t)((i * 7u + 3u) & 0xFFu);
    /* Odd split (17 + 23) to exercise buffering implementations. */
    pod_ws_sealer_t s;
    uint8_t hdr[POD_WS_SEAL_HDR];
    if (pod_ws_seal_begin(&s, ops, key, iv, (const uint8_t *)AAD, sizeof AAD - 1, hdr) != 0)
        return -1;
    size_t pos = 0;
    int w = pod_ws_seal_update(&s, pt, 17, out + pos, sizeof out - pos);
    if (w < 0) return -1;
    pos += (size_t)w;
    w = pod_ws_seal_update(&s, pt + 17, 23, out + pos, sizeof out - pos);
    if (w < 0) return -1;
    pos += (size_t)w;
    w = pod_ws_seal_finish(&s, out + pos, sizeof out - pos);
    if (w < 0) return -1;
    pos += (size_t)w;
    if (pos != 40 + 16) return -1;
    if (memcmp(out, CT, 40) != 0 || memcmp(out + 40, TAG, 16) != 0) return -1;
    return 0;
}

/* ---- routes ------------------------------------------------------------------------- */
static int parse_hex_fixed(const char *p, unsigned digits, uint32_t *out) {
    uint32_t v = 0;
    for (unsigned i = 0; i < digits; ++i) {
        int h = hexval(p[i]);
        if (h < 0) return -1;
        v = (v << 4) | (uint32_t)h;
    }
    *out = v;
    return 0;
}

/* Decimal, 1..10 digits, <= 0xFFFFFFFF, no sign. Returns the characters used or -1. */
static int parse_dec(const char *p, uint32_t *out) {
    uint64_t v = 0;
    int n = 0;
    while (p[n] >= '0' && p[n] <= '9') {
        if (n == 10) return -1;
        v = v * 10u + (uint64_t)(p[n] - '0');
        n++;
    }
    if (n == 0 || v > 0xFFFFFFFFull) return -1;
    *out = (uint32_t)v;
    return n;
}

int pod_ws_route(const char *method, const char *target, pod_ws_route_t *out) {
    if (!method || !target || !out) return POD_WS_ROUTE_NOT_FOUND;
    memset(out, 0, sizeof *out);
    int get = strcmp(method, "GET") == 0, post = strcmp(method, "POST") == 0;
    int r;
    if (strcmp(target, "/v1/info") == 0) {
        r = POD_WS_R_INFO;
        if (!get) return POD_WS_ROUTE_METHOD;
    } else if (strcmp(target, "/v1/segments") == 0) {
        r = POD_WS_R_LIST;
        if (!get) return POD_WS_ROUTE_METHOD;
    } else if (strcmp(target, "/v1/done") == 0) {
        r = POD_WS_R_DONE;
        if (!post) return POD_WS_ROUTE_METHOD;
    } else {
        static const char PFX[] = "/v1/segments/";
        size_t pl = sizeof PFX - 1;
        if (strncmp(target, PFX, pl) != 0) return POD_WS_ROUTE_NOT_FOUND;
        const char *p = target + pl;
        uint32_t sess, seg;
        if (strlen(p) < 13 || parse_hex_fixed(p, 8, &sess) != 0 || p[8] != '/' ||
            parse_hex_fixed(p + 9, 4, &seg) != 0)
            return POD_WS_ROUTE_NOT_FOUND;
        const char *rest = p + 13;
        out->session = sess;
        out->segment = (uint16_t)seg;
        if (strcmp(rest, "/ack") == 0) {
            r = POD_WS_R_ACK;
            if (!post) return POD_WS_ROUTE_METHOD;
        } else if (rest[0] == '?' || rest[0] == 0) {
            r = POD_WS_R_READ;
            if (!get) return POD_WS_ROUTE_METHOD;
            if (strncmp(rest, "?offset=", 8) != 0) return POD_WS_ROUTE_BAD_QUERY;
            const char *q = rest + 8;
            int n = parse_dec(q, &out->offset);
            if (n < 0) return POD_WS_ROUTE_BAD_QUERY;
            q += n;
            if (strncmp(q, "&len=", 5) != 0) return POD_WS_ROUTE_BAD_QUERY;
            q += 5;
            n = parse_dec(q, &out->len);
            if (n < 0 || q[n] != 0) return POD_WS_ROUTE_BAD_QUERY;
            if (out->len == 0 || out->len > POD_WS_READ_MAX) return POD_WS_ROUTE_BAD_QUERY;
        } else {
            return POD_WS_ROUTE_NOT_FOUND;
        }
    }
    out->route = r;
    return r;
}

int pod_ws_put_data_hdr(uint8_t *out, size_t cap, uint32_t session, uint16_t segment,
                        uint32_t size, uint32_t offset) {
    if (!out || cap < POD_WS_DATA_HDR) return -1;
    out[0] = POD_WS_REC_DATA;
    put32(out + 1, session);
    out[5] = (uint8_t)segment;
    out[6] = (uint8_t)(segment >> 8);
    put32(out + 7, size);
    put32(out + 11, offset);
    return (int)POD_WS_DATA_HDR;
}

int pod_ble_put_wifi(uint8_t *out, size_t cap, uint8_t state, uint8_t result,
                     const uint8_t ip[4], uint16_t port, const uint8_t sync_id[8]) {
    if (!out || cap < 2u + POD_BLE_WIFI_PAYLOAD) return -1;
    out[0] = POD_BLE_REC_WIFI;
    out[1] = POD_BLE_WIFI_PAYLOAD;
    out[2] = state;
    out[3] = result;
    if (ip) memcpy(out + 4, ip, 4);
    else memset(out + 4, 0, 4);
    out[8] = (uint8_t)port;
    out[9] = (uint8_t)(port >> 8);
    if (sync_id) memcpy(out + 10, sync_id, 8);
    else memset(out + 10, 0, 8);
    return 2 + (int)POD_BLE_WIFI_PAYLOAD;
}

uint8_t pod_ws_status_byte(int creds, uint8_t state, uint8_t result) {
    return (uint8_t)((creds ? 1u : 0u) | ((state & 0x7u) << 1) | ((result & 0xFu) << 4));
}

/* ---- state machine --------------------------------------------------------------------- */
void pod_ws_init(pod_ws_t *w) { memset(w, 0, sizeof *w); }

static uint8_t teardown(pod_ws_t *w, uint8_t result, uint32_t now) {
    w->result = result;
    w->state = POD_WS_ST_IDLE;
    w->since_ms = now;
    uint8_t act = POD_WS_ACT_TEARDOWN | POD_WS_ACT_EVENT;
    if (w->was_recording && result != POD_WS_RES_ABORTED) act |= POD_WS_ACT_RESUME;
    w->was_recording = 0;
    return act;
}

uint8_t pod_ws_step(pod_ws_t *w, const pod_ws_in_t *in) {
    uint32_t now = in->now_ms;
    uint32_t el = now - w->since_ms; /* wraps correctly */
    switch (w->state) {
    case POD_WS_ST_IDLE:
        if (in->start) {
            w->state = POD_WS_ST_STOPPING;
            w->result = POD_WS_RES_NONE;
            w->was_recording = 0;
            w->since_ms = now;
            return POD_WS_ACT_PAUSE | POD_WS_ACT_EVENT;
        }
        return 0;
    case POD_WS_ST_STOPPING:
        if (in->fail) return teardown(w, in->fail, now);
        if (in->stop) return teardown(w, POD_WS_RES_ABORTED, now);
        if (el >= POD_WS_STOP_MS && (in->sealed || el >= POD_WS_SEAL_MS)) {
            w->state = POD_WS_ST_CONNECTING;
            w->since_ms = now;
            return POD_WS_ACT_JOIN | POD_WS_ACT_EVENT;
        }
        return 0;
    case POD_WS_ST_CONNECTING:
        if (in->fail) return teardown(w, in->fail, now);
        if (in->stop) return teardown(w, POD_WS_RES_ABORTED, now);
        if (in->joined) {
            w->state = POD_WS_ST_SERVING;
            w->since_ms = now;
            w->last_ms = now;
            return POD_WS_ACT_SERVE | POD_WS_ACT_EVENT;
        }
        if (el >= POD_WS_CONNECT_MS) return teardown(w, POD_WS_RES_CONNECT, now);
        return 0;
    case POD_WS_ST_SERVING:
        if (in->fail) return teardown(w, in->fail, now);
        if (in->stop) return teardown(w, POD_WS_RES_ABORTED, now);
        if (in->done) return teardown(w, POD_WS_RES_OK, now);
        if (in->wifi_lost) return teardown(w, POD_WS_RES_WIFI_LOST, now);
        if (in->activity) w->last_ms = now;
        if (now - w->last_ms >= POD_WS_IDLE_MS) return teardown(w, POD_WS_RES_IDLE, now);
        return 0;
    default:
        return teardown(w, POD_WS_RES_SERVER, now);
    }
}
