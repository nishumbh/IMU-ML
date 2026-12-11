/* Pure C part of the thigh's Wi-Fi sync (no Arduino, no ESP-IDF, host-tested):
 * WIFI_SET parsing, the HTTP request authentication (HMAC-SHA256, implemented here), the
 * response sealing frame (AES-256-GCM through a small ops table: mbedTLS on the pod,
 * OpenSSL in the host test), the URL router and the sync state machine.
 * The Python mirror is tech/iot/tools/ble_share.py ("Wi-Fi sync"); README "Wi-Fi sync"
 * has the same layouts.
 *
 * Keys. The phone generates a 32-byte sync key with a CSPRNG and sends it in WIFI_SET.
 * Two subkeys are derived (pod_ws_derive_keys):
 *   k_mac = HMAC-SHA256(sync_key, "kneepod-wifi-v1 mac")
 *   k_enc = HMAC-SHA256(sync_key, "kneepod-wifi-v1 enc")
 *
 * Sync id. Each sync draws 8 random bytes (sync_id). The pod sends it over BLE in the WIFI
 * record. It is bound into every request MAC, every response AAD and every nonce, so
 * nothing captured in an earlier sync can be replayed into this one, and request counters
 * restart at 1 per sync.
 *
 * Request authentication. Header "X-KP-Auth: <ctr 8 hex><mac 64 hex>" (72 lower-case hex
 * characters, ctr big-endian as printed). mac = HMAC-SHA256(k_mac, M) with
 *   M = "KPQ1" | sync_id 8 B | method_len u8 | method | target_len u16 LE | target
 *       | ctr u32 LE | body_len u32 LE | body
 * where target is the request target exactly as sent (path and query, e.g.
 * "/v1/segments/0000002a/0003?offset=0&len=16384"). ctr must be strictly greater than the
 * last accepted ctr of this sync (the first may be 1). The MAC is compared in constant time.
 *
 * Response sealing (every answer to an authenticated request):
 *   body = "KPS1" | nonce 12 B | ciphertext | tag 16 B
 *   nonce = sync_id 8 B | rctr u32 LE   (rctr: 1, 2, ... per sealed response of this sync)
 *   AAD   = "KPR1" | sync_id 8 B | method_len u8 | method | target_len u16 LE | target
 *           | ctr u32 LE (the request's counter)
 *   AES-256-GCM with k_enc, 16-byte tag. The plaintext is the answer (pod_wsync README).
 */
#ifndef POD_WSYNC_H
#define POD_WSYNC_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ---- SHA-256 / HMAC-SHA256 (FIPS 180-4, RFC 2104) ----------------------------------
 * The pod (ESP_PLATFORM) computes HMAC-SHA256 with mbedTLS (mbedtls_md_hmac, SHA-256 in the
 * C3's SHA peripheral) and does not compile the pure C SHA-256 below; host builds use the
 * pure C code. pod_ws_derive_keys and pod_ws_auth_check call pod_ws_hmac_sha256, which runs
 * the backend in force: the build default, or the one set by pod_ws_set_hmac (host tests
 * run the vectors through both the pure C code and OpenSSL). */
typedef void (*pod_hmac_fn_t)(const uint8_t *key, size_t key_len, const uint8_t *msg, size_t n,
                              uint8_t out[32]);
/* NULL restores the build default (mbedTLS on the pod, pure C on the host). */
void pod_ws_set_hmac(pod_hmac_fn_t fn);
void pod_ws_hmac_sha256(const uint8_t *key, size_t key_len, const uint8_t *msg, size_t n,
                        uint8_t out[32]);
/* RFC 4231 test cases 2 and 6 through pod_ws_hmac_sha256. 0 when both match. The pod runs it
 * with the AES-GCM self-test before every sync and refuses to serve if it fails. */
int pod_ws_hmac_selftest(void);

/* Pure C SHA-256 / HMAC (host builds only; not compiled on the pod). */
typedef struct {
    uint32_t h[8];
    uint64_t bits;
    uint8_t buf[64];
    uint32_t n;
} pod_sha256_t;
void pod_sha256_init(pod_sha256_t *c);
void pod_sha256_update(pod_sha256_t *c, const uint8_t *d, size_t n);
void pod_sha256_final(pod_sha256_t *c, uint8_t out[32]);
void pod_hmac_sha256(const uint8_t *key, size_t key_len, const uint8_t *msg, size_t n,
                     uint8_t out[32]);
/* Constant time: 1 when equal. */
int pod_ct_equal(const uint8_t *a, const uint8_t *b, size_t n);
/* Overwrites n bytes through a volatile pointer. */
void pod_wipe(void *p, size_t n);

/* ---- WIFI_SET (BLE opcode 0x25) ---------------------------------------------------- */
#define POD_WS_SSID_MAX 32u
#define POD_WS_PASS_MAX 64u
#define POD_WS_KEY_LEN 32u
#define POD_WS_SET_ERR_LEN (-1)  /* length differs from 34 + s + p (35 + s + p with the opcode) */
#define POD_WS_SET_ERR_SSID (-2) /* ssid_len 0 or > 32, or a NUL byte in the SSID */
#define POD_WS_SET_ERR_PASS (-3) /* pass_len 1..7 or > 64, not printable ASCII, or 64 non-hex */
#define POD_WS_SET_ERR_KEY (-4)  /* the sync key is all zero */
typedef struct {
    uint8_t ssid_len;
    char ssid[POD_WS_SSID_MAX + 1]; /* NUL-terminated */
    uint8_t pass_len;               /* 0 = open network */
    char pass[POD_WS_PASS_MAX + 1]; /* NUL-terminated */
    uint8_t key[POD_WS_KEY_LEN];
} pod_ws_creds_t;
/* in = the write without the opcode: ssid_len u8, ssid, pass_len u8, pass, key 32 B.
 * Returns 0 or POD_WS_SET_ERR_*. out is written only on success. */
int pod_ws_creds_parse(const uint8_t *in, size_t len, pod_ws_creds_t *out);

/* ---- keys and request authentication ------------------------------------------------ */
#define POD_WS_SYNC_ID_LEN 8u
#define POD_WS_AUTH_HEX_LEN 72u
#define POD_WS_AUTH_HEADER "X-KP-Auth"
#define POD_WS_BODY_MAX 64u   /* longest request body accepted (all current ones are empty) */
#define POD_WS_TARGET_MAX 96u /* longest request target accepted */
#define POD_WS_METHOD_MAX 8u
#define POD_WS_AUTH_OK 0
#define POD_WS_AUTH_ERR_FORMAT (-1) /* header missing, wrong length, not lower-case hex */
#define POD_WS_AUTH_ERR_MAC (-2)    /* MAC mismatch */
#define POD_WS_AUTH_ERR_REPLAY (-3) /* ctr not above the last accepted one */
#define POD_WS_AUTH_ERR_SIZE (-4)   /* method, target or body too long */

void pod_ws_derive_keys(const uint8_t sync_key[32], uint8_t k_mac[32], uint8_t k_enc[32]);

/* Builds M (above). Returns its length or -1 when cap is too small or a field too long. */
int pod_ws_auth_msg(uint8_t *out, size_t cap, const uint8_t sync_id[8], const char *method,
                    const char *target, uint32_t ctr, const uint8_t *body, size_t body_len);
/* Parses the 72-character header value. 0 or POD_WS_AUTH_ERR_FORMAT. */
int pod_ws_auth_parse(const char *hdr, uint32_t *ctr, uint8_t mac[32]);
/* Formats the header value (72 chars + NUL into out[73]). For the host test and tools. */
void pod_ws_auth_format(char out[POD_WS_AUTH_HEX_LEN + 1], uint32_t ctr, const uint8_t mac[32]);
/* Checks a request. On success *last_ctr becomes ctr. hdr may be NULL (ERR_FORMAT). */
int pod_ws_auth_check(const uint8_t k_mac[32], const uint8_t sync_id[8], uint32_t *last_ctr,
                      const char *method, const char *target, const char *hdr,
                      const uint8_t *body, size_t body_len, uint32_t *ctr_out);

/* ---- response sealing (AES-256-GCM through an ops table) ---------------------------- */
#define POD_WS_SEAL_MAGIC "KPS1"
#define POD_WS_SEAL_HDR 16u /* magic 4 + nonce 12 */
#define POD_WS_TAG_LEN 16u
#define POD_WS_NONCE_LEN 12u
#define POD_WS_AAD_MAX (4u + 8u + 1u + POD_WS_METHOD_MAX + 2u + POD_WS_TARGET_MAX + 4u)

/* GCM primitive (encrypt only). Every function returns 0 on success. update may buffer: it
 * must accept out_cap >= n + 15 and reports what it wrote; finish writes the rest and the
 * tag. mbedTLS 3 and OpenSSL both fit. */
typedef struct {
    void *ctx;
    int (*start)(void *ctx, const uint8_t key[32], const uint8_t iv[12], const uint8_t *aad,
                 size_t aad_len);
    int (*update)(void *ctx, const uint8_t *in, size_t n, uint8_t *out, size_t out_cap,
                  size_t *out_len);
    int (*finish)(void *ctx, uint8_t *out, size_t out_cap, size_t *out_len, uint8_t tag[16]);
} pod_gcm_ops_t;

void pod_ws_nonce(uint8_t out[12], const uint8_t sync_id[8], uint32_t rctr);
/* Builds the AAD. Returns its length or -1. */
int pod_ws_aad(uint8_t *out, size_t cap, const uint8_t sync_id[8], const char *method,
               const char *target, uint32_t ctr);

typedef struct {
    const pod_gcm_ops_t *ops;
    int ok;
} pod_ws_sealer_t;
/* Starts a sealed body: writes the 16-byte header (magic, nonce) into hdr. 0 or -1. */
int pod_ws_seal_begin(pod_ws_sealer_t *s, const pod_gcm_ops_t *ops, const uint8_t k_enc[32],
                      const uint8_t nonce[12], const uint8_t *aad, size_t aad_len,
                      uint8_t hdr[POD_WS_SEAL_HDR]);
/* Encrypts n plaintext bytes into out (cap >= n + 15). Returns the bytes written or -1. */
int pod_ws_seal_update(pod_ws_sealer_t *s, const uint8_t *in, size_t n, uint8_t *out,
                       size_t cap);
/* Writes the remaining ciphertext and the tag (cap >= 31). Returns the bytes written or -1. */
int pod_ws_seal_finish(pod_ws_sealer_t *s, uint8_t *out, size_t cap);
/* One shot: header | ciphertext | tag into out. Returns the total length or -1. */
int pod_ws_seal(const pod_gcm_ops_t *ops, const uint8_t k_enc[32], const uint8_t nonce[12],
                const uint8_t *aad, size_t aad_len, const uint8_t *pt, size_t n, uint8_t *out,
                size_t cap);
/* Known-answer test of the ops (a fixed vector built into pod_wsync.c). 0 when it matches.
 * The pod runs it before every sync and refuses to serve if it fails. */
int pod_ws_gcm_selftest(const pod_gcm_ops_t *ops);

/* ---- HTTP routes ----------------------------------------------------------------------- */
#define POD_WS_HTTP_PORT 8080u
#define POD_WS_READ_MAX 16384u /* most file bytes per GET .../<g>?offset&len */
enum {
    POD_WS_R_INFO = 1,  /* GET  /v1/info */
    POD_WS_R_LIST = 2,  /* GET  /v1/segments */
    POD_WS_R_READ = 3,  /* GET  /v1/segments/<8 hex>/<4 hex>?offset=<dec>&len=<dec> */
    POD_WS_R_ACK = 4,   /* POST /v1/segments/<8 hex>/<4 hex>/ack */
    POD_WS_R_DONE = 5   /* POST /v1/done */
};
#define POD_WS_ROUTE_NOT_FOUND (-1)
#define POD_WS_ROUTE_METHOD (-2)
#define POD_WS_ROUTE_BAD_QUERY (-3) /* READ: query missing, malformed, or len 0 / > READ_MAX */
typedef struct {
    int route;
    uint32_t session; /* counter */
    uint16_t segment;
    uint32_t offset;
    uint32_t len;
} pod_ws_route_t;
/* Strict: lower-case hex, exact query "offset=<dec>&len=<dec>" (no other parameters, each
 * decimal at most 10 digits and <= 0xFFFFFFFF). Returns the route or POD_WS_ROUTE_*. */
int pod_ws_route(const char *method, const char *target, pod_ws_route_t *out);

/* Plaintext record that starts a READ answer (HTTP only; BLE records are 1-byte length):
 *   0x10, session u32, segment u16, size u32 (whole served file), offset u32, then the
 *   file bytes [offset, offset + n) to the end of the plaintext. */
#define POD_WS_REC_DATA 0x10u
#define POD_WS_DATA_HDR 15u
int pod_ws_put_data_hdr(uint8_t *out, size_t cap, uint32_t session, uint16_t segment,
                        uint32_t size, uint32_t offset);

/* ---- BLE WIFI record and status byte ------------------------------------------------- */
#define POD_BLE_REC_WIFI 0x0Fu /* payload 16 B: state u8, result u8, ip 4 B (a.b.c.d order),
                                  port u16, sync_id 8 B */
#define POD_BLE_WIFI_PAYLOAD 16u
int pod_ble_put_wifi(uint8_t *out, size_t cap, uint8_t state, uint8_t result,
                     const uint8_t ip[4], uint16_t port, const uint8_t sync_id[8]);

/* Sync states (status bits 1..3) */
#define POD_WS_ST_IDLE 0u
#define POD_WS_ST_STOPPING 1u   /* recording stopped, ENTER_SYNC to the shank, sealing */
#define POD_WS_ST_CONNECTING 2u /* ESP-NOW off, STA joining the stored network */
#define POD_WS_ST_SERVING 3u    /* mDNS + HTTP up */
/* Results (status bits 4..7, WIFI record) */
#define POD_WS_RES_NONE 0u
#define POD_WS_RES_OK 1u           /* the phone posted /v1/done */
#define POD_WS_RES_IDLE 2u         /* no authenticated request for POD_WS_IDLE_MS */
#define POD_WS_RES_CONNECT 3u      /* no IP within POD_WS_CONNECT_MS (wrong password, no AP) */
#define POD_WS_RES_WIFI_LOST 4u    /* the STA link dropped while serving */
#define POD_WS_RES_SERVER 5u       /* mDNS, HTTP, buffers or the GCM self-test failed */
#define POD_WS_RES_LOW_MEM 6u      /* heap below the floor before joining */
#define POD_WS_RES_ABORTED 7u      /* BLE STOP (or battery critical) during the sync */
#define POD_WS_RES_LINK 8u         /* ESP-NOW could not be restored (retried from loop) */
uint8_t pod_ws_status_byte(int creds, uint8_t state, uint8_t result);

/* ---- sync state machine (driven from the thigh's loop) ---------------------------- */
#define POD_WS_STOP_MS 2000u      /* ENTER_SYNC on air before ESP-NOW goes off (>= this) */
#define POD_WS_SEAL_MS 5000u      /* longest wait for the stopped segment to be sealed */
#define POD_WS_CONNECT_MS 20000u  /* STA join + DHCP */
#define POD_WS_IDLE_MS 600000u    /* 10 min without an authenticated request */

/* Actions returned by pod_ws_step (bit mask), to run in this order. */
#define POD_WS_ACT_PAUSE 0x01u    /* stop recording (seal), ENTER_SYNC to the shank */
#define POD_WS_ACT_JOIN 0x02u     /* ESP-NOW off, heap check, STA begin */
#define POD_WS_ACT_SERVE 0x04u    /* GCM self-test, buffers, mDNS, HTTP */
#define POD_WS_ACT_TEARDOWN 0x08u /* HTTP, mDNS, STA off; ESP-NOW back as at boot */
#define POD_WS_ACT_RESUME 0x10u   /* START again (new segment, same session) */
#define POD_WS_ACT_EVENT 0x20u    /* state or result changed: send a WIFI record */

typedef struct {
    uint8_t state;
    uint8_t result;        /* last result (kept after the sync ends) */
    uint8_t was_recording; /* set by the caller after PAUSE */
    uint32_t since_ms;     /* entry time of the state */
    uint32_t last_ms;      /* last authenticated request (SERVING) */
} pod_ws_t;

typedef struct {
    uint32_t now_ms;
    uint8_t start;      /* WIFI_SYNC accepted */
    uint8_t stop;       /* BLE STOP / battery: end without resuming */
    uint8_t done;       /* POST /v1/done */
    uint8_t sealed;     /* the log has no open segment */
    uint8_t joined;     /* STA has an IP */
    uint8_t wifi_lost;  /* STA lost while serving */
    uint8_t activity;   /* an authenticated request since the last step */
    uint8_t fail;       /* nonzero: a POD_WS_RES_* failure of the last action */
} pod_ws_in_t;

void pod_ws_init(pod_ws_t *w);
/* Advances the machine and returns POD_WS_ACT_*. Every path out of a non-idle state
 * returns TEARDOWN (ESP-NOW restored); RESUME only when it was recording, and never on
 * stop. */
uint8_t pod_ws_step(pod_ws_t *w, const pod_ws_in_t *in);

#ifdef __cplusplus
}
#endif

#endif /* POD_WSYNC_H */
