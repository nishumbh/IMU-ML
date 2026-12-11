/* THIGH only: Wi-Fi sync. See wifi_sync.h and README "Wi-Fi sync". */
#include "config.h"
#include "wifi_sync.h"

#include <esp_wifi.h>
#include <Arduino.h>
#include <WiFi.h>
#include <esp_heap_caps.h>
#include <esp_http_server.h>
#include <esp_mac.h>
#include <esp_random.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <mbedtls/gcm.h>
#include <mdns.h>
#include <string.h>

#include "espnow_link.h"
#include "log_store.h"
#include "pod_config.h"
#include "pod_core.h"
#include "pod_setup.h"
#include "pod_wsync.h"

namespace {
/* Heap floor before joining: lwIP, the WPA supplicant, mDNS and httpd come on top of
 * NimBLE and the Wi-Fi driver that are already up. Below this the sync is refused
 * (result low_mem). A guess to be checked on hardware with the heap prints. */
constexpr uint32_t HEAP_FLOOR = 60000;
constexpr uint32_t HEAP_LARGEST_FLOOR = 16000;
constexpr size_t PBUF_CAP = 1024;            /* plaintext batch per HTTP chunk */
constexpr size_t OUT_CAP = PBUF_CAP + 64;    /* ciphertext (+15 buffering, + tag) */
constexpr size_t IO_CAP = 512;               /* file piece per log_read */
constexpr uint32_t LOG_LOCK_MS = 5000;

kp_wifi_hooks_t s_hooks = {};
pod_ws_t s_ws;                       /* loop only */
volatile bool s_active = false;
volatile bool s_creds = false;
volatile bool s_start_req = false;
volatile bool s_stop_req = false;
volatile bool s_done_req = false;
volatile bool s_activity = false;
uint8_t s_fail = 0;                  /* loop only: failure of the last action */

/* WIFI_SET blob from the NimBLE task (wiped after use). */
uint8_t s_set_blob[POD_BLE_LEN_WIFI_SET_MAX];
volatile size_t s_set_len = 0;
volatile bool s_set_busy = false;

/* Per sync (written in loop before the server starts, read by the httpd task). */
uint8_t s_sync_id[POD_WS_SYNC_ID_LEN];
uint8_t s_kmac[32], s_kenc[32];
uint32_t s_last_ctr = 0;             /* httpd task */
uint32_t s_rctr = 0;                 /* httpd task: response counter (nonce) */
uint8_t s_ip[4] = {0, 0, 0, 0};
bool s_link_ended = false;
bool s_link_pending = false;         /* ESP-NOW restore failed: retry from loop */
uint32_t s_link_retry_ms = 0;
httpd_handle_t s_httpd = nullptr;
bool s_mdns_up = false;
bool s_sta_begun = false;
volatile uint32_t s_httpd_stack_min = 0xFFFFFFFFu; /* httpd stack high-water mark (bytes) */

/* Serving buffers (heap, only while serving). */
uint8_t *s_pbuf = nullptr;
uint8_t *s_out = nullptr;
uint8_t *s_io = nullptr;
kp_log_seg_t *s_list = nullptr;

/* ---- mbedTLS GCM ops --------------------------------------------------------------- */
mbedtls_gcm_context s_gcm;
bool s_gcm_init = false;

int g_start(void *ctx, const uint8_t key[32], const uint8_t iv[12], const uint8_t *aad,
            size_t aad_len) {
    (void)ctx;
    if (s_gcm_init) mbedtls_gcm_free(&s_gcm);
    mbedtls_gcm_init(&s_gcm);
    s_gcm_init = true;
    if (mbedtls_gcm_setkey(&s_gcm, MBEDTLS_CIPHER_ID_AES, key, 256) != 0) return -1;
    if (mbedtls_gcm_starts(&s_gcm, MBEDTLS_GCM_ENCRYPT, iv, 12) != 0) return -1;
    if (aad_len && mbedtls_gcm_update_ad(&s_gcm, aad, aad_len) != 0) return -1;
    return 0;
}
int g_update(void *ctx, const uint8_t *in, size_t n, uint8_t *out, size_t cap, size_t *w) {
    (void)ctx;
    return mbedtls_gcm_update(&s_gcm, in, n, out, cap, w) == 0 ? 0 : -1;
}
int g_finish(void *ctx, uint8_t *out, size_t cap, size_t *w, uint8_t tag[16]) {
    (void)ctx;
    int rc = mbedtls_gcm_finish(&s_gcm, out, cap, w, tag, 16);
    mbedtls_gcm_free(&s_gcm);
    s_gcm_init = false;
    return rc == 0 ? 0 : -1;
}
const pod_gcm_ops_t GCM_OPS = {nullptr, g_start, g_update, g_finish};

void heap_print(const char *what) {
    Serial.printf("# heap %s: free %u, largest block %u, min free %u\n", what,
                  (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
                  (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
                  (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
}

void queue_event(void) {
    uint32_t ip;
    memcpy(&ip, s_ip, 4);
    uint32_t b = (uint32_t)s_ws.state | ((uint32_t)s_ws.result << 8);
    svc_queue(KP_JOB_WIFI_EVENT, ip, s_ws.state == POD_WS_ST_SERVING ? POD_WS_HTTP_PORT : 0, b, 0);
}

/* ---- HTTP (httpd task) ---------------------------------------------------------------- */
struct writer_t {
    httpd_req_t *req;
    pod_ws_sealer_t s;
    size_t plen;
    bool ok;
};

void w_send(writer_t *w, const uint8_t *p, int n) {
    if (!w->ok || n <= 0) return;
    if (httpd_resp_send_chunk(w->req, (const char *)p, n) != ESP_OK) w->ok = false;
}

void w_flush(writer_t *w) {
    if (!w->ok || w->plen == 0) return;
    int k = pod_ws_seal_update(&w->s, s_pbuf, w->plen, s_out, OUT_CAP);
    w->plen = 0;
    if (k < 0) {
        w->ok = false;
        return;
    }
    w_send(w, s_out, k);
}

void w_put(writer_t *w, const uint8_t *p, size_t n) {
    while (w->ok && n > 0) {
        size_t take = PBUF_CAP - w->plen;
        if (take > n) take = n;
        memcpy(s_pbuf + w->plen, p, take);
        w->plen += take;
        p += take;
        n -= take;
        if (w->plen == PBUF_CAP) w_flush(w);
    }
}

void w_rec(writer_t *w, const uint8_t *rec, int n) {
    if (n > 0) w_put(w, rec, (size_t)n);
}

/* Ends the sealed body. Returns ESP_OK only if every byte went out. */
esp_err_t w_end(writer_t *w) {
    w_flush(w);
    if (w->ok) {
        int k = pod_ws_seal_finish(&w->s, s_out, OUT_CAP);
        if (k < 0) w->ok = false;
        else w_send(w, s_out, k);
    }
    if (!w->ok) return ESP_FAIL; /* closes the socket: the client sees a broken body */
    return httpd_resp_send_chunk(w->req, nullptr, 0);
}

esp_err_t plain_status(httpd_req_t *req, const char *status) {
    httpd_resp_set_status(req, status);
    return httpd_resp_send(req, nullptr, 0);
}

void put_error(writer_t *w, uint8_t op, uint8_t code, uint32_t session, uint16_t segment) {
    uint8_t rec[POD_BLE_MAX_RECORD];
    w_rec(w, rec, pod_ble_put_error(rec, sizeof rec, op, code, session, segment));
}

void serve_read(writer_t *w, const pod_ws_route_t &r) {
    if (!log_sync_lock(LOG_LOCK_MS)) {
        put_error(w, POD_BLE_CMD_READ, POD_BLE_ERR_NOT_READY, r.session, r.segment);
        return;
    }
    uint32_t size = 0;
    int rc = log_read_open(r.session, r.segment, &size);
    if (rc != 0) {
        log_sync_unlock();
        put_error(w, POD_BLE_CMD_READ, (uint8_t)rc, r.session, r.segment);
        return;
    }
    if (r.offset > size) {
        log_read_close();
        log_sync_unlock();
        put_error(w, POD_BLE_CMD_READ, POD_BLE_ERR_RANGE, r.session, r.segment);
        return;
    }
    uint32_t n = size - r.offset;
    if (n > r.len) n = r.len;
    uint8_t hdr[POD_WS_DATA_HDR];
    w_rec(w, hdr, pod_ws_put_data_hdr(hdr, sizeof hdr, r.session, r.segment, size, r.offset));
    uint32_t pos = r.offset, end = r.offset + n;
    while (w->ok && pos < end) {
        uint32_t want = end - pos;
        if (want > IO_CAP) want = IO_CAP;
        if (log_read(pos, s_io, want) != (int)want) {
            w->ok = false; /* the body is cut: the client retries */
            break;
        }
        w_put(w, s_io, want);
        pos += want;
    }
    log_read_close();
    log_sync_unlock();
}

esp_err_t handle(httpd_req_t *req) {
    const char *method = req->method == HTTP_GET ? "GET" : req->method == HTTP_POST ? "POST" : "";
    const char *target = req->uri;
    if (!*method || strlen(target) > POD_WS_TARGET_MAX) return plain_status(req, "404 Not Found");
    char auth[POD_WS_AUTH_HEX_LEN + 1];
    if (httpd_req_get_hdr_value_len(req, POD_WS_AUTH_HEADER) != POD_WS_AUTH_HEX_LEN ||
        httpd_req_get_hdr_value_str(req, POD_WS_AUTH_HEADER, auth, sizeof auth) != ESP_OK) {
        return plain_status(req, "401 Unauthorized");
    }
    if (req->content_len > POD_WS_BODY_MAX) return plain_status(req, "413 Payload Too Large");
    uint8_t body[POD_WS_BODY_MAX];
    size_t got = 0;
    while (got < req->content_len) {
        int k = httpd_req_recv(req, (char *)body + got, req->content_len - got);
        if (k <= 0) return ESP_FAIL;
        got += (size_t)k;
    }
    uint32_t ctr = 0;
    int rc = pod_ws_auth_check(s_kmac, s_sync_id, &s_last_ctr, method, target, auth, body, got, &ctr);
    if (rc != POD_WS_AUTH_OK) return plain_status(req, "401 Unauthorized");
    s_activity = true;
    uint32_t hw = (uint32_t)uxTaskGetStackHighWaterMark(nullptr);
    if (hw < s_httpd_stack_min) s_httpd_stack_min = hw;

    pod_ws_route_t r;
    int route = pod_ws_route(method, target, &r);
    if (route == POD_WS_ROUTE_METHOD) return plain_status(req, "405 Method Not Allowed");
    if (route == POD_WS_ROUTE_BAD_QUERY) return plain_status(req, "400 Bad Request");
    if (route < 0) return plain_status(req, "404 Not Found");

    uint8_t aad[POD_WS_AAD_MAX], nonce[POD_WS_NONCE_LEN], hdr[POD_WS_SEAL_HDR];
    int al = pod_ws_aad(aad, sizeof aad, s_sync_id, method, target, ctr);
    if (al < 0 || s_rctr == 0xFFFFFFFFu) return plain_status(req, "500 Internal Server Error");
    pod_ws_nonce(nonce, s_sync_id, ++s_rctr); /* never reused: one per response */
    writer_t w;
    w.req = req;
    w.plen = 0;
    w.ok = pod_ws_seal_begin(&w.s, &GCM_OPS, s_kenc, nonce, aad, (size_t)al, hdr) == 0;
    if (!w.ok) return plain_status(req, "500 Internal Server Error");
    httpd_resp_set_type(req, "application/octet-stream");
    w_send(&w, hdr, sizeof hdr);

    uint8_t rec[POD_BLE_MAX_SETUP_RECORD];
    switch (route) {
    case POD_WS_R_INFO: {
        pod_info_t info;
        setup_info(&info, POD_SEG_ROLE_THIGH, s_hooks.info_flags(), s_hooks.session_counter());
        w_rec(&w, rec, pod_ble_put_info(rec, sizeof rec, &info));
        w_rec(&w, rec, pod_ble_put_wifi(rec, sizeof rec, POD_WS_ST_SERVING, POD_WS_RES_NONE, s_ip,
                                        POD_WS_HTTP_PORT, s_sync_id));
        break;
    }
    case POD_WS_R_LIST: {
        kp_log_stats_t st;
        log_stats(&st);
        if (!st.mounted) {
            put_error(&w, POD_BLE_CMD_LIST, POD_BLE_ERR_NO_LOG, 0, 0);
            break;
        }
        if (!log_sync_lock(LOG_LOCK_MS)) {
            put_error(&w, POD_BLE_CMD_LIST, POD_BLE_ERR_NOT_READY, 0, 0);
            break;
        }
        size_t n = log_list(s_list, KP_LOG_INDEX_CAP);
        log_sync_unlock();
        for (size_t i = 0; i < n; ++i) {
            const kp_log_seg_t &e = s_list[i];
            w_rec(&w, rec, pod_ble_put_seg(rec, sizeof rec, e.counter, e.segment, e.size,
                                           e.first_seq, e.last_seq, e.acked));
        }
        w_rec(&w, rec, pod_ble_put_listend(rec, sizeof rec, (uint16_t)n));
        break;
    }
    case POD_WS_R_READ:
        serve_read(&w, r);
        break;
    case POD_WS_R_ACK: {
        int a = POD_BLE_ERR_NOT_READY;
        if (log_sync_lock(LOG_LOCK_MS)) {
            a = log_ack(r.session, r.segment);
            log_sync_unlock();
        }
        if (a == 0) w_rec(&w, rec, pod_ble_put_ok(rec, sizeof rec, POD_BLE_CMD_ACK, r.session, r.segment));
        else put_error(&w, POD_BLE_CMD_ACK, (uint8_t)a, r.session, r.segment);
        break;
    }
    case POD_WS_R_DONE:
        w_rec(&w, rec, pod_ble_put_ok(rec, sizeof rec, POD_BLE_CMD_WIFI_SYNC, 0, 0));
        s_done_req = true; /* loop tears down after this answer is out */
        break;
    default:
        break;
    }
    return w_end(&w);
}

const httpd_uri_t URI_GET = {"/v1/*", HTTP_GET, handle, nullptr};
const httpd_uri_t URI_POST = {"/v1/*", HTTP_POST, handle, nullptr};

/* ---- actions (loop) ------------------------------------------------------------------ */
void act_pause(void) {
    esp_fill_random(s_sync_id, sizeof s_sync_id);
    memset(s_ip, 0, sizeof s_ip);
    s_ws.was_recording = s_hooks.pause() ? 1 : 0;
    Serial.printf("# Wi-Fi sync: started (was recording %d); shank asked to sync over BLE\n",
                  (int)s_ws.was_recording);
}

void act_join(void) {
    heap_print("before Wi-Fi STA (ESP-NOW and BLE up)");
    s_link_ended = link_started();
    if (s_link_ended && !link_end()) Serial.println("# Wi-Fi sync: ESP-NOW deinit reported an error");
    uint32_t free_b = heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    uint32_t big = heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (free_b < HEAP_FLOOR || big < HEAP_LARGEST_FLOOR) {
        Serial.printf("# Wi-Fi sync refused: heap %u (largest %u) below the floor %u\n",
                      (unsigned)free_b, (unsigned)big, (unsigned)HEAP_FLOOR);
        s_fail = POD_WS_RES_LOW_MEM;
        return;
    }
    pod_ws_creds_t c;
    if (!kp_wifi_load(&c)) {
        Serial.println("# Wi-Fi sync: credentials unreadable");
        s_fail = POD_WS_RES_SERVER;
        return;
    }
    pod_ws_derive_keys(c.key, s_kmac, s_kenc);
    /* Do not let Arduino/IDF copy the credentials into the Wi-Fi driver's own NVS: only
     * "kpwifi" holds them, so WIFI_CLEAR and KPOD erase really remove them. */
    WiFi.persistent(false);
    WiFi.setAutoReconnect(false);
    WiFi.mode(WIFI_STA);
    /* The router may be rooms away: full power for the sync (link_restore lowers it). */
    esp_wifi_set_max_tx_power(KP_WIFI_TX_QDBM);
    WiFi.begin(c.ssid, c.pass_len ? c.pass : nullptr);
    s_sta_begun = true;
    pod_wipe(&c, sizeof c);
    Serial.println("# Wi-Fi sync: joining the stored network (SSID and password not printed)");
}

void act_serve(void) {
    IPAddress ip = WiFi.localIP();
    for (int i = 0; i < 4; ++i) s_ip[i] = ip[i];
    heap_print("Wi-Fi STA connected");
    if (pod_ws_gcm_selftest(&GCM_OPS) != 0 || pod_ws_hmac_selftest() != 0) {
        Serial.println("# Wi-Fi sync: AES-GCM / HMAC-SHA256 (mbedTLS) self-test FAILED, not serving");
        s_fail = POD_WS_RES_SERVER;
        return;
    }
    s_pbuf = (uint8_t *)malloc(PBUF_CAP);
    s_out = (uint8_t *)malloc(OUT_CAP);
    s_io = (uint8_t *)malloc(IO_CAP);
    s_list = (kp_log_seg_t *)malloc(KP_LOG_INDEX_CAP * sizeof(kp_log_seg_t));
    if (!s_pbuf || !s_out || !s_io || !s_list) {
        s_fail = POD_WS_RES_LOW_MEM;
        return;
    }
    s_last_ctr = 0;
    s_rctr = 0;
    uint8_t mac[6];
    esp_read_mac(mac, ESP_MAC_WIFI_STA);
    char inst[24], host[24];
    snprintf(inst, sizeof inst, "KneePod-T%02X%02X", mac[4], mac[5]);
    snprintf(host, sizeof host, "kneepod-t%02x%02x", mac[4], mac[5]);
    if (mdns_init() != ESP_OK) {
        s_fail = POD_WS_RES_SERVER;
        return;
    }
    s_mdns_up = true;
    if (mdns_hostname_set(host) != ESP_OK || mdns_instance_name_set(inst) != ESP_OK ||
        mdns_service_add(inst, "_kneepod", "_tcp", POD_WS_HTTP_PORT, nullptr, 0) != ESP_OK) {
        s_fail = POD_WS_RES_SERVER;
        return;
    }
    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.server_port = POD_WS_HTTP_PORT;
    cfg.ctrl_port = 32769;
    cfg.max_open_sockets = 2;
    cfg.max_uri_handlers = 2;
    cfg.stack_size = 6144;
    cfg.lru_purge_enable = true;
    cfg.recv_wait_timeout = 10;
    cfg.send_wait_timeout = 10;
    cfg.uri_match_fn = httpd_uri_match_wildcard;
    if (httpd_start(&s_httpd, &cfg) != ESP_OK) {
        s_httpd = nullptr;
        s_fail = POD_WS_RES_SERVER;
        return;
    }
    httpd_register_uri_handler(s_httpd, &URI_GET);
    httpd_register_uri_handler(s_httpd, &URI_POST);
    Serial.printf("# Wi-Fi sync: serving http://%u.%u.%u.%u:%u (mDNS %s._kneepod._tcp)\n", s_ip[0],
                  s_ip[1], s_ip[2], s_ip[3], (unsigned)POD_WS_HTTP_PORT, inst);
    heap_print("mDNS and HTTP up");
}

void free_buffers(void) {
    free(s_pbuf);
    free(s_out);
    free(s_io);
    free(s_list);
    s_pbuf = s_out = s_io = nullptr;
    s_list = nullptr;
}

/* Every path out of a sync comes here: ESP-NOW back exactly as at boot. */
void act_teardown(void) {
    if (s_httpd) {
        httpd_stop(s_httpd); /* waits for a running handler */
        s_httpd = nullptr;
        Serial.printf("# Wi-Fi sync: httpd stack free at least %lu B (of 6144)\n",
                      (unsigned long)s_httpd_stack_min);
        s_httpd_stack_min = 0xFFFFFFFFu;
    }
    if (s_mdns_up) {
        mdns_free();
        s_mdns_up = false;
    }
    if (s_sta_begun) {
        WiFi.disconnect(false, true); /* eraseap: the config leaves the driver's RAM too */
        s_sta_begun = false;
    }
    free_buffers();
    pod_wipe(s_kmac, sizeof s_kmac);
    pod_wipe(s_kenc, sizeof s_kenc);
    memset(s_ip, 0, sizeof s_ip);
    if (s_link_ended) {
        s_link_ended = false;
        if (!link_restore()) {
            s_link_pending = true;
            s_link_retry_ms = millis();
            s_ws.result = POD_WS_RES_LINK;
        }
    } else if (!link_started()) {
        WiFi.mode(WIFI_OFF); /* unprovisioned thigh: Wi-Fi was off before */
    }
    heap_print("after Wi-Fi sync teardown");
    Serial.printf("# Wi-Fi sync: ended, result %u\n", s_ws.result);
}

bool take(volatile bool &f) {
    if (!f) return false;
    f = false;
    return true;
}
}  // namespace

void wifi_sync_begin(const kp_wifi_hooks_t *hooks) {
    s_hooks = *hooks;
    pod_ws_init(&s_ws);
    s_creds = kp_wifi_present();
    Serial.printf("# Wi-Fi sync: credentials %s\n", s_creds ? "stored" : "not set (WIFI_SET)");
}

void wifi_hook_set(const uint8_t *blob, size_t len) {
    if (s_set_busy || len > sizeof s_set_blob) {
        svc_queue(POD_BLE_CMD_WIFI_SET, 0, 0, 0, POD_BLE_ERR_NOT_READY);
        return;
    }
    s_set_busy = true;
    memcpy(s_set_blob, blob, len);
    s_set_len = len;
    if (!svc_queue(POD_BLE_CMD_WIFI_SET, 0, 0, 0, 0)) {
        pod_wipe(s_set_blob, sizeof s_set_blob);
        s_set_busy = false;
    }
}

void wifi_hook_clear(void) { svc_queue(POD_BLE_CMD_WIFI_CLEAR, 0, 0, 0, 0); }

void wifi_hook_sync(void) {
    uint8_t err = 0;
    uint16_t detail = 0;
    if (!svc_job_room()) { /* never start a sync whose OK cannot be queued */
        svc_reply(POD_BLE_CMD_WIFI_SYNC, POD_BLE_ERR_QUEUE_FULL, 0, 0);
        return;
    }
    if (!s_creds) {
        err = POD_BLE_ERR_NOT_READY;
        detail = 1; /* no credentials */
    } else if (s_active) {
        err = POD_BLE_ERR_NOT_READY;
        detail = 2; /* already syncing */
    } else {
        s_active = true;
        s_start_req = true;
    }
    svc_queue(POD_BLE_CMD_WIFI_SYNC, 0, detail, 0, err);
}

void wifi_sync_abort(void) {
    if (s_active) s_stop_req = true;
}

bool wifi_sync_active(void) { return s_active; }
bool wifi_creds_present(void) { return s_creds; }
uint8_t wifi_status_byte(void) { return pod_ws_status_byte(s_creds, s_ws.state, s_ws.result); }

void wifi_sync_poll(void) {
    uint32_t now = millis();
    if (s_link_pending && !s_active && now - s_link_retry_ms >= 2000) {
        s_link_retry_ms = now;
        if (link_restore()) s_link_pending = false;
    }
    if (!s_active && s_ws.state == POD_WS_ST_IDLE) return;
    pod_ws_in_t in;
    memset(&in, 0, sizeof in);
    in.now_ms = now;
    in.start = take(s_start_req);
    /* A STOP in the same poll as the start stays pending and aborts on the next step. */
    if (s_ws.state != POD_WS_ST_IDLE) in.stop = take(s_stop_req);
    in.done = take(s_done_req);
    in.activity = take(s_activity);
    in.fail = s_fail;
    s_fail = 0;
    if (s_ws.state == POD_WS_ST_STOPPING) in.sealed = !log_has_open_segment();
    wl_status_t ws = WiFi.status();
    if (s_ws.state == POD_WS_ST_CONNECTING)
        in.joined = ws == WL_CONNECTED && (uint32_t)WiFi.localIP() != 0;
    if (s_ws.state == POD_WS_ST_SERVING) in.wifi_lost = ws != WL_CONNECTED;
    if (in.done) delay(50); /* let the /v1/done answer leave before httpd_stop */

    uint8_t act = pod_ws_step(&s_ws, &in);
    if (act & POD_WS_ACT_PAUSE) act_pause();
    if (act & POD_WS_ACT_JOIN) act_join();
    if (act & POD_WS_ACT_SERVE) act_serve();
    if ((act & (POD_WS_ACT_JOIN | POD_WS_ACT_SERVE)) && s_fail) {
        /* The action failed: tear down now, so the phone never sees a "connecting" or
         * "serving" record for something that is not there; only the final idle one. */
        pod_ws_in_t f;
        memset(&f, 0, sizeof f);
        f.now_ms = now;
        f.fail = s_fail;
        s_fail = 0;
        act = pod_ws_step(&s_ws, &f);
    }
    if (act & POD_WS_ACT_TEARDOWN) {
        act_teardown();
        s_active = false;
        s_hooks.resume((act & POD_WS_ACT_RESUME) != 0);
    }
    if (act & POD_WS_ACT_EVENT) queue_event();
}

bool wifi_serve_job(kp_tx_t *t, const kp_job_t *job) {
    switch (job->op) {
    case POD_BLE_CMD_WIFI_SET: {
        int code = 0;
        uint16_t detail = 0;
        if (s_hooks.recording()) {
            code = POD_BLE_ERR_RECORDING;
        } else if (s_active) {
            code = POD_BLE_ERR_NOT_READY;
        } else {
            pod_ws_creds_t c;
            int rc = pod_ws_creds_parse(s_set_blob, s_set_len, &c);
            if (rc != 0) {
                code = POD_BLE_ERR_BAD_ARG;
                detail = (uint16_t)(-rc);
            } else if (!kp_wifi_store(&c)) {
                code = POD_BLE_ERR_IO;
            }
            pod_wipe(&c, sizeof c);
        }
        pod_wipe(s_set_blob, sizeof s_set_blob);
        s_set_len = 0;
        s_set_busy = false;
        if (code) {
            svc_emit_error(t, POD_BLE_CMD_WIFI_SET, code, 0, detail);
        } else {
            s_creds = true;
            Serial.println("# WIFI_SET: credentials and sync key stored (not printed)");
            svc_emit_ok(t, POD_BLE_CMD_WIFI_SET, 0, 0);
        }
        return true;
    }
    case POD_BLE_CMD_WIFI_CLEAR:
        if (s_active) {
            svc_emit_error(t, POD_BLE_CMD_WIFI_CLEAR, POD_BLE_ERR_NOT_READY, 0, 0);
        } else if (!kp_wifi_clear()) {
            svc_emit_error(t, POD_BLE_CMD_WIFI_CLEAR, POD_BLE_ERR_IO, 0, 0);
        } else {
            s_creds = false;
            svc_emit_ok(t, POD_BLE_CMD_WIFI_CLEAR, 0, 0);
        }
        return true;
    case POD_BLE_CMD_WIFI_SYNC:
        svc_emit_ok(t, POD_BLE_CMD_WIFI_SYNC, 0, 0); /* errors were queued with err set */
        return true;
    case KP_JOB_WIFI_EVENT: {
        uint8_t ip[4], rec[2 + POD_BLE_WIFI_PAYLOAD];
        memcpy(ip, &job->a, 4);
        svc_tx_put(t, rec, pod_ble_put_wifi(rec, sizeof rec, (uint8_t)(job->b & 0xFF),
                                            (uint8_t)(job->b >> 8), ip, job->segment, s_sync_id));
        return true;
    }
    default:
        return false;
    }
}
