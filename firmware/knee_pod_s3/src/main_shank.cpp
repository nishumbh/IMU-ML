/* SHANK pod (slave). Samples its MPU6050 at 25 Hz on an esp_timer and answers
 * the thigh's sequenced requests with the latest sample. Never sends unsolicited
 * data, and never answers with a stale sample (silence is counted as loss).
 *
 * Flash log: while the latest accepted request has POD_REQ_RECORDING (and no
 * ENTER_SYNC) and BLE is off, every row the shank actually served (response handed to
 * the radio) is logged with the request's session and seq and the raw counts it read
 * (before the float conversion). The check is made on every request (a level, not an
 * edge): a new segment starts when logging becomes allowed or the session changes, and
 * the segment is sealed when it stops being allowed. During link loss nothing is logged:
 * the thigh's LINK_LOSS row flags say which seqs the shank never answered. The session
 * gate only adopts a session whose counter is above the last accepted one (persisted in
 * NVS "kpstate"/"acc_sess").
 *
 * BLE (ble_link.cpp + pod_service.cpp, the same service as the thigh, "KneePod-S<mac4>"):
 * NimBLE starts once at boot; the BLE window state machine (pod_sble_* in pod_core,
 * README "Shank BLE") decides, in loop(), whether advertising and a link are allowed.
 * BLE and logging never overlap: the Wi-Fi callback only records what it saw, loop()
 * stops advertising and drops the link, and only once the radio is idle does it let the
 * callback log again (g_log_ok). NimBLE is never called from the Wi-Fi or timer
 * callbacks. Served: GETINFO, PROVISION, CAL_STILL, LIST, READ, ACK, DELETE, TIME and the
 * status characteristic; START, STOP, EXERCISE, STREAM, MARK, SHANK_SYNC get ERROR
 * not_supported. */
#include <Arduino.h>
#include <Wire.h>
#include <esp_heap_caps.h>
#include <esp_ota_ops.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <math.h>
#include <string.h>

#include "ble_link.h"
#include "config.h"
#include "espnow_link.h"
#include "imu_mpu6050.h"
#include "log_store.h"
#include "pins.h"
#include "pod_config.h"
#include "pod_core.h"
#include "pod_service.h"
#include "pod_setup.h"
#include "ui.h"

namespace {
constexpr uint8_t IMU_ADDRESS = 0x69; /* AD0 high on the shank pod */
#define KP_BOOTS_KEY "boots"           /* kpstate: quick-boot counter (setup mode) */

portMUX_TYPE g_lock = portMUX_INITIALIZER_UNLOCKED;
struct latest_t {
    int16_t raw[6];
    int64_t t_us;
    bool valid;
} g_latest = {{0, 0, 0, 0, 0, 0}, 0, false};

/* Requests seen since loop() last ran the BLE window machine (guarded by g_lock), and the
 * newest one (TIME uses it as the thigh's clock). */
struct req_note_t {
    uint8_t seen, flags, rec_clean;
    bool have_last;
    uint32_t last_seq, last_ticks, last_counter;
    int64_t last_us;
} g_req = {0, 0, 0, false, 0, 0, 0, 0};

pod_gate_t g_gate;
uint8_t g_thigh_mac[6];
kp_config_t g_cfg;
bool g_provisioned = false;              /* complete pairing loaded at boot */
bool g_setup_boot = false;               /* this boot is a setup-mode boot */
bool g_link_up = false;                  /* ESP-NOW started (loop only after setup) */
bool g_link_failed = false;
volatile bool g_imu_ok = false;
volatile bool g_sampler_running = false;
esp_timer_handle_t g_imu_timer = nullptr;
volatile uint32_t g_imu_errors = 0;
volatile uint32_t g_responses = 0;
volatile uint32_t g_stale = 0;
volatile uint32_t g_logged = 0;          /* rows queued to the flash log this boot */
volatile bool g_thigh_recording = false; /* POD_REQ_RECORDING of the last accepted request */
uint8_t g_last_req_flags = 0;            /* Wi-Fi task only */
volatile bool g_sync_requested = false;  /* set in the Wi-Fi task, reported by loop() */
volatile bool g_session_dirty = false;   /* the gate adopted a session: persist it */
/* Logging allowed: set by loop() only in the BLE window state OFF once the radio is idle,
 * cleared by loop() before BLE is allowed again. Read by the Wi-Fi callback. */
volatile bool g_log_ok = false;
volatile uint8_t g_sble_state = POD_SBLE_OFF; /* loop() writes, others read */
volatile bool g_ble_disconnected = false;    /* NimBLE task sets, loop() clears */
uint8_t g_persisted[POD_SESSION_LEN];        /* loop() only */
pod_late_t g_late;                           /* guarded by g_lock: sampler lateness */
uint32_t g_ticks = 0;                        /* esp_timer task only */
/* TIME anchor of this boot (data task writes, data task reads for CAL_STILL). */
struct {
    bool valid;
    uint32_t unix_s;
    int64_t at_us; /* esp_timer time of unix_s.000 */
} g_unix = {false, 0, 0};

/* Wi-Fi task. ENTER_SYNC rising edge: only a log line (the BLE window machine in loop()
 * seals and opens BLE). */
void on_enter_sync_request(void) { g_sync_requested = true; }

/* 25 Hz sampler, esp_timer task context. One I2C burst per tick. */
void on_imu_tick(void *arg) {
    (void)arg;
    int64_t entry = esp_timer_get_time();
    portENTER_CRITICAL(&g_lock);
    pod_late_update(&g_late, g_ticks++, entry);
    portEXIT_CRITICAL(&g_lock);
    int16_t raw[6];
    bool ok = imu_read(Wire, IMU_ADDRESS, raw);
    if (!ok) g_imu_errors++;
    else setup_cal_feed(raw); /* no-op unless CAL_STILL is running */
    int64_t now = esp_timer_get_time();
    portENTER_CRITICAL(&g_lock);
    memcpy(g_latest.raw, raw, sizeof raw);
    g_latest.t_us = now;
    g_latest.valid = ok;
    portEXIT_CRITICAL(&g_lock);
}

/* Wi-Fi task context. Answer a request with the latest sample, echoing its sequence. */
void on_rx(const uint8_t *src, const uint8_t *data, int len) {
    if (memcmp(src, g_thigh_mac, 6) != 0) {
        pod_gate_accept(&g_gate, 0, data, (size_t)len, nullptr, nullptr, nullptr);
        return;
    }
    uint32_t seq = 0, ticks = 0;
    uint8_t flags = 0;
    int acc = pod_gate_accept(&g_gate, 1, data, (size_t)len, &seq, &ticks, &flags);
    if (!acc) return;
    int64_t rx_us = esp_timer_get_time();
    bool new_session = acc == 2;
    if (new_session) {
        g_last_req_flags = 0; /* edges restart with the new session */
        g_session_dirty = true;
    }
    uint8_t rising = (uint8_t)(flags & ~g_last_req_flags);
    g_last_req_flags = flags;
    g_thigh_recording = (flags & POD_REQ_RECORDING) != 0;
    if (rising & POD_REQ_ENTER_SYNC) on_enter_sync_request();

    /* Note it for the BLE window machine (loop) and the TIME anchor. */
    bool rec_clean = g_thigh_recording && !(flags & POD_REQ_ENTER_SYNC);
    portENTER_CRITICAL(&g_lock);
    g_req.seen = 1;
    g_req.flags |= flags;
    if (rec_clean) g_req.rec_clean = 1;
    g_req.have_last = true;
    g_req.last_seq = seq;
    g_req.last_ticks = ticks;
    g_req.last_counter = g_gate.floor;
    g_req.last_us = rx_us;
    portEXIT_CRITICAL(&g_lock);

    /* Logging is a level: allowed only while the thigh records, no ENTER_SYNC, BLE off. */
    bool want = rec_clean && g_log_ok;
    if (log_active() && (new_session || !want)) log_seal();
    if (want && !log_active()) log_begin_segment(g_gate.session, POD_SEG_EXERCISE_UNKNOWN);

    int16_t raw[6];
    bool valid;
    int64_t t_us;
    portENTER_CRITICAL(&g_lock);
    memcpy(raw, g_latest.raw, sizeof raw);
    valid = g_latest.valid;
    t_us = g_latest.t_us;
    portEXIT_CRITICAL(&g_lock);

    if (!valid || esp_timer_get_time() - t_us > KP_SHANK_STALE_US) {
        g_stale++; /* no reply: the master records a link loss for this tick */
        return;
    }
    float v[6];
    for (int i = 0; i < 6; ++i) {
        v[i] = (i < 3) ? pod_accel_to_ms2(raw[i]) : pod_gyro_to_rads(raw[i]);
    }
    uint8_t out[POD_RESPONSE_SIZE];
    int n = pod_encode_response(out, sizeof out, g_gate.session, seq,
                                (uint32_t)(t_us / 1000), v);
    if (n > 0 && link_send(out, (size_t)n)) {
        g_responses++;
        /* Served: log the raw counts under the thigh's seq and t_ms (request ticks). */
        if (want && log_push(seq, ticks, 0, raw)) g_logged++;
    }
}

bool start_imu_timer(void) {
    esp_timer_create_args_t args = {};
    args.callback = on_imu_tick;
    args.dispatch_method = ESP_TIMER_TASK;
    args.name = "imu50";
    if (esp_timer_create(&args, &g_imu_timer) != ESP_OK) return false;
    portENTER_CRITICAL(&g_lock);
    pod_late_init(&g_late, esp_timer_get_time(), KP_TICK_US);
    portEXIT_CRITICAL(&g_lock);
    if (esp_timer_start_periodic(g_imu_timer, KP_TICK_US) != ESP_OK) return false;
    g_sampler_running = true;
    return true;
}

const char *sble_name(uint8_t st) {
    switch (st) {
    case POD_SBLE_UNPROV: return "unprovisioned (BLE on)";
    case POD_SBLE_SETUP: return "setup mode (BLE on)";
    case POD_SBLE_SYNC: return "sync (BLE on)";
    case POD_SBLE_CLOSING: return "closing BLE";
    default: return "BLE off";
    }
}

/* `KPOD status`: timing counters. */
void print_timing(void) {
    uint32_t max_us, total_ms, count;
    portENTER_CRITICAL(&g_lock);
    max_us = g_late.max_us;
    total_ms = (uint32_t)(g_late.total_us / 1000u);
    count = g_late.count;
    portEXIT_CRITICAL(&g_lock);
    kp_log_stats_t ls;
    log_stats(&ls);
    Serial.printf("# timing: tick late max %lu us, total %lu ms, >%u us %lu ticks; stale "
                  "(no reply) %lu; log write max %lu us, sync max %lu us, fs max %lu us, "
                  "ring drops %lu\n",
                  (unsigned long)max_us, (unsigned long)total_ms, (unsigned)POD_LATE_COUNT_US,
                  (unsigned long)count, (unsigned long)g_stale, (unsigned long)ls.write_max_us,
                  (unsigned long)ls.sync_max_us, (unsigned long)ls.fs_max_us,
                  (unsigned long)ls.drops);
    Serial.printf("# provisioned=%d pending_reboot=%d ble_window=%s ble=%d\n",
                  (int)g_provisioned, (int)setup_provision_pending(), sble_name(g_sble_state),
                  (int)ble_connected());
}

/* ---- BLE service role (data task) ------------------------------------------------- */
/* PROVISION and CAL_STILL only while BLE is really open (never while logging). */
bool role_busy(void) { return log_active() || !pod_sble_ble_allowed(g_sble_state); }
uint8_t role_info_flags(void) {
    return (uint8_t)((g_provisioned ? POD_INFO_PROVISIONED : 0) |
                     (log_active() ? POD_INFO_RECORDING : 0));
}
uint32_t role_session_counter(void) { return g_gate.floor; }
bool role_cal_ready(void) { return g_sampler_running && g_imu_ok; }
uint32_t role_cal_unix(void) {
    if (!g_unix.valid) return 0;
    return g_unix.unix_s + (uint32_t)((esp_timer_get_time() - g_unix.at_us) / 1000000);
}

/* TIME on the shank: it has no seq clock of its own, so the thigh's clock is extrapolated
 * from the newest accepted request (seq, t_ms) and goes into the next segment header of
 * that session. EVENT(estimated seq, exercise 0xFF) + OK(session counter). NOT_READY when
 * no request was accepted this boot. The thigh's own anchor covers the merged data. */
void serve_time(kp_tx_t *t, uint32_t unix_s, uint16_t unix_ms) {
    req_note_t r;
    portENTER_CRITICAL(&g_lock);
    r = g_req;
    portEXIT_CRITICAL(&g_lock);
    int64_t now = esp_timer_get_time();
    g_unix.unix_s = unix_s;
    g_unix.at_us = now - (int64_t)unix_ms * 1000;
    g_unix.valid = true;
    if (!r.have_last || r.last_counter == 0) {
        svc_emit_error(t, POD_BLE_CMD_TIME, POD_BLE_ERR_NOT_READY, 0, 0);
        return;
    }
    int64_t dt = now - r.last_us;
    uint32_t t_ms = r.last_ticks + (uint32_t)(dt / 1000);
    uint32_t seq = r.last_seq + (uint32_t)(dt / KP_TICK_US);
    log_set_time_anchor(r.last_counter, t_ms, unix_s, unix_ms);
    svc_emit_event(t, seq, POD_SEG_EXERCISE_UNKNOWN);
    svc_emit_ok(t, POD_BLE_CMD_TIME, r.last_counter, 0);
    Serial.printf("# TIME anchor: thigh seq ~%lu (session %lu) = unix %lu.%03u\n",
                  (unsigned long)seq, (unsigned long)r.last_counter, (unsigned long)unix_s,
                  (unsigned)unix_ms);
}

void serve_role(kp_tx_t *t, const kp_job_t *job) {
    if (job->op == POD_BLE_CMD_TIME) serve_time(t, job->a, (uint16_t)job->b);
    else svc_emit_error(t, job->op, POD_BLE_ERR_NOT_SUPPORTED, 0, 0);
}

void hook_disconnected(void) { g_ble_disconnected = true; }

/* Status characteristic, once a second while BLE is allowed. Thigh-only fields carry
 * POD_STATUS_NA_* and POD_STATUS_FLAG_SHANK is set (pod_core.h). */
void publish_status(float bat_v) {
    pod_status_t st;
    memset(&st, 0, sizeof st);
    uint8_t w = g_sble_state;
    st.state = w == POD_SBLE_UNPROV  ? POD_STATE_SHANK_UNPROV
               : w == POD_SBLE_SETUP ? POD_STATE_SHANK_SETUP
               : w == POD_SBLE_SYNC  ? POD_STATE_SHANK_SYNC
               : log_active()        ? POD_STATE_RECORDING
                                     : POD_STATE_IDLE;
    st.exercise = POD_STATUS_NA_U8;
    st.flags = POD_STATUS_FLAG_SHANK | (g_provisioned ? POD_STATUS_FLAG_CONFIG_OK : 0);
    if (g_imu_ok) st.flags |= POD_STATUS_FLAG_IMU_OK;
    if (svc_busy()) st.flags |= POD_STATUS_FLAG_STREAM_BUSY;
    st.samples = g_logged;
    st.link_loss = g_stale;
    st.oldest = POD_STATUS_NA_U32;
    st.next = POD_STATUS_NA_U32;
    kp_log_stats_t ls;
    log_stats(&ls);
    st.stored_bytes = ls.stored_bytes;
    st.free_bytes = ls.free_bytes;
    st.session_counter = g_gate.floor;
    st.overwritten = ls.overwritten;
    st.log_drops = ls.drops;
    st.unsynced_segments = ls.unsynced;
    st.log_flags = (uint8_t)((ls.mounted ? POD_STATUS_LOG_MOUNTED : 0) |
                             (ls.open ? POD_STATUS_LOG_OPEN : 0));
    portENTER_CRITICAL(&g_lock);
    st.tick_late_max_us = g_late.max_us;
    st.tick_late_total_ms = (uint32_t)(g_late.total_us / 1000u);
    st.tick_late_count = g_late.count;
    portEXIT_CRITICAL(&g_lock);
    st.pair_timeouts = POD_STATUS_NA_U32;
    st.pair_late = POD_STATUS_NA_U32;
    st.log_write_max_us = ls.write_max_us;
    st.log_sync_max_us = ls.sync_max_us;
    st.log_fs_max_us = ls.fs_max_us;
    st.fw_major = KP_FW_MAJOR;
    st.fw_minor = KP_FW_MINOR;
    float mv = isnan(bat_v) ? 0.0f : bat_v * 1000.0f;
    st.battery_mv = (uint16_t)(mv < 0 ? 0 : mv > 65535 ? 65535 : mv);
    uint8_t buf[POD_STATUS_LEN];
    if (pod_status_put(buf, sizeof buf, &st) == (int)POD_STATUS_LEN) ble_publish_status(buf, sizeof buf);
}

/* LED codes (README "Shank BLE"): red fault, amber low battery, blue unprovisioned,
 * cyan blinking 4 Hz setup mode, white blinking 1 Hz PROVISION stored (power-cycle),
 * cyan sync (bright while a phone is connected), green logging, dim green running
 * without logging. Written only on change. */
void show_led(float bat_v, uint32_t now) {
    static uint32_t last = 0xFFFFFFFFu;
    uint8_t r = 0, g = 0, b = 0;
    uint8_t w = g_sble_state;
    bool blink4 = (now / 125u) & 1u, blink1 = (now / 500u) & 1u;
    if (!g_imu_ok || g_link_failed) r = 60;
    else if (!isnan(bat_v) && bat_v < KP_BATTERY_WARN_V) { r = 60; g = 40; }
    else if (w == POD_SBLE_UNPROV) b = 40;
    else if (w == POD_SBLE_SETUP) { g = blink4 ? 40 : 0; b = blink4 ? 40 : 0; }
    else if (setup_provision_pending()) { r = g = b = blink1 ? 30 : 0; }
    else if (w == POD_SBLE_SYNC) { g = b = ble_connected() ? 50 : 15; }
    else if (log_active()) g = 40;
    else g = 8;
    uint32_t c = ((uint32_t)r << 16) | ((uint32_t)g << 8) | b;
    if (c != last) {
        last = c;
        ui_led(r, g, b);
    }
}

void start_link(void) {
    if (g_link_up || g_link_failed || !g_provisioned || !g_imu_ok || setup_provision_pending()) {
        return;
    }
    if (link_begin(g_cfg, on_rx)) {
        g_link_up = true;
        Serial.println("# ESP-NOW up: answering the thigh over encrypted ESP-NOW.");
        Serial.printf("# heap with ESP-NOW and BLE up: free %u, largest block %u, min free %u\n",
                      (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
                      (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
                      (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
    } else {
        g_link_failed = true;
        Serial.println("# ESP-NOW init failed.");
    }
}

/* BLE window machine (pod_sble_*), loop() only. Order matters: logging is switched off
 * before BLE may run, and on again only once the radio is idle. */
pod_sble_t g_sble; /* loop() only */

void run_ble_window(uint32_t now) {
    pod_sble_t *s = &g_sble;
    pod_sble_in_t in;
    memset(&in, 0, sizeof in);
    in.now_ms = now;
    portENTER_CRITICAL(&g_lock);
    in.req_seen = g_req.seen;
    in.req_flags = g_req.flags;
    in.req_rec_clean = g_req.rec_clean;
    g_req.seen = g_req.flags = g_req.rec_clean = 0;
    portEXIT_CRITICAL(&g_lock);
    in.prov_stored = setup_provision_pending() ? 1 : 0;
    in.disconnected = g_ble_disconnected ? 1 : 0;
    g_ble_disconnected = false;
    in.radio_idle = ble_radio_idle() ? 1 : 0;

    uint8_t prev = s->state;
    uint8_t st = pod_sble_step(s, &in);
    bool allowed = pod_sble_ble_allowed(st);
    if (!pod_sble_log_allowed(st)) g_log_ok = false; /* before any BLE activity */
    g_sble_state = st;
    if (st != prev) {
        Serial.printf("# shank BLE window: %s -> %s\n", sble_name(prev), sble_name(st));
        if (st == POD_SBLE_SYNC) log_seal(); /* also when no request comes any more */
        if (prev == POD_SBLE_SETUP) start_link();
    }
    ble_poll(allowed);
    if (pod_sble_log_allowed(st) && ble_radio_idle()) g_log_ok = true;
}
}  // namespace

void setup() {
    /* Quick-boot counter first: an on-time shorter than the serial wait must count too. */
    uint32_t boots = 0;
    g_setup_boot = pod_sble_quick_boot(kp_state_get_u32(KP_BOOTS_KEY, 0), &boots) != 0;
    kp_state_put_u32(KP_BOOTS_KEY, boots);

    Serial.begin(115200);
    uint32_t wait_until = millis() + 3000;
    while (!Serial && millis() < wait_until) delay(10);
    setCpuFrequencyMhz(F_CPU / 1000000); /* see main_thigh.cpp setup() */
    Serial.println("# knee_pod_s3 SHANK. Research prototype, not a medical device.");
    Serial.printf("# CPU %lu MHz\n", (unsigned long)getCpuFrequencyMhz());
    ui_begin();
    ui_led(0, 0, 40);
    Wire.begin(PIN_I2C_SDA, PIN_I2C_SCL);
    Wire.setClock(400000);

    kp_set_status_hook(print_timing);
    g_provisioned = kp_config_load(&g_cfg, KP_ROLE_SHANK);
    pod_gate_init(&g_gate);
    memset(g_persisted, 0, sizeof g_persisted);
    if (g_provisioned) {
        memcpy(g_thigh_mac, g_cfg.peer_mac, 6);
        /* Restore the last accepted session: its counter is the floor for new sessions,
         * and the thigh's current session keeps working across a shank reboot. */
        if (kp_state_get_blob("acc_sess", g_persisted, sizeof g_persisted)) {
            pod_gate_restore(&g_gate, g_persisted);
            Serial.printf("# session floor %lu (from NVS)\n",
                          (unsigned long)pod_session_counter(g_persisted));
        } else {
            memset(g_persisted, 0, sizeof g_persisted);
            Serial.println("# no session floor yet: the first thigh session is accepted");
        }
    } else {
        Serial.println("# Not provisioned: BLE setup (GETINFO, PROVISION, CAL_STILL). No ESP-NOW.");
    }
    if (g_setup_boot && g_provisioned) {
        Serial.println("# setup mode (3 quick power cycles): BLE for 5 min, no ESP-NOW meanwhile");
    }
    setup_begin(); /* stored calibration -> segment headers */
    if (!log_mount() || !log_start(POD_SEG_ROLE_SHANK)) {
        Serial.println("# flash log unavailable: answering the thigh without logging.");
    }

    kp_svc_role_t role = {};
    role.role = POD_SEG_ROLE_SHANK;
    role.busy_recording = role_busy;
    role.info_flags = role_info_flags;
    role.session_counter = role_session_counter;
    role.cal_ready = role_cal_ready;
    role.cal_unix = role_cal_unix;
    role.serve_role = serve_role;
    if (!svc_begin(&role)) Serial.println("# BLE data task failed");
    kp_ble_hooks_t hooks = {};
    svc_fill_hooks(&hooks); /* START/STOP/EXERCISE/STREAM/MARK/SHANK_SYNC: not_supported */
    hooks.disconnected = hook_disconnected;
    /* Not advertising yet: the BLE window machine in loop() decides. */
    if (!ble_begin(&hooks, 'S', false)) Serial.println("# BLE init failed: no phone access.");
    Serial.printf("# heap after BLE init: free %u, largest block %u, min free %u\n",
                  (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
                  (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
                  (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));

    g_imu_ok = imu_init(Wire, IMU_ADDRESS);
    if (!g_imu_ok) {
        Serial.println("# IMU init failed (WHO_AM_I 0x68 expected). Check AD0 HIGH and 3V3.");
    } else if (!start_imu_timer()) {
        g_imu_ok = false;
        Serial.println("# IMU timer init failed.");
    }
    /* Config loaded and IMU ok: healthy boot, keep this firmware (cancel rollback). */
    if (g_provisioned && g_imu_ok) esp_ota_mark_app_valid_cancel_rollback();
    pod_sble_init(&g_sble, g_provisioned, g_setup_boot, millis());
    g_sble_state = g_sble.state;
    /* Logging allowed from the first request in the normal case (state OFF, no BLE). */
    g_log_ok = pod_sble_log_allowed(g_sble.state);
    if (!g_setup_boot) start_link();
    Serial.printf("# Running: %u Hz IMU. BLE only while not logging (README, Shank BLE).\n", 1000u / KP_TICK_MS);
}

void loop() {
    static uint32_t last_report = 0;
    static uint32_t last_battery = 0;
    static uint32_t last_status = 0;
    static float bat_v = NAN;
    static bool boots_cleared = false;
    uint32_t now = millis();
    kp_provision_poll();
    if (!boots_cleared && now >= POD_SBLE_BOOT_CLEAR_MS) {
        boots_cleared = true;
        if (kp_state_get_u32(KP_BOOTS_KEY, 0) != 0) kp_state_put_u32(KP_BOOTS_KEY, 0);
    }
    run_ble_window(now);
    if (g_session_dirty) {
        g_session_dirty = false;
        uint8_t cur[POD_SESSION_LEN];
        memcpy(cur, g_gate.session, sizeof cur); /* 8 bytes; a racing update re-sets dirty */
        if (memcmp(cur, g_persisted, sizeof cur) != 0) {
            if (kp_state_put_blob("acc_sess", cur, sizeof cur)) memcpy(g_persisted, cur, sizeof cur);
            Serial.printf("# new thigh session %lu\n", (unsigned long)pod_session_counter(cur));
        }
    }
    if (g_sync_requested) {
        g_sync_requested = false;
        Serial.println("# ENTER_SYNC from the thigh: segment sealed, BLE opens for the phone");
    }
    if (now - last_battery >= KP_BATTERY_PERIOD_MS) {
        last_battery = now;
        bat_v = ui_battery_volts();
    }
    if (pod_sble_ble_allowed(g_sble_state) && now - last_status >= 1000) {
        last_status = now;
        publish_status(bat_v);
    }
    show_led(bat_v, now);
    if (now - last_report >= 5000) {
        last_report = now;
        Serial.printf("# shank responses=%lu stale=%lu imu_errors=%lu tx_failures=%lu "
                      "sessions=%lu thigh_rec=%d bat=%.2fV ble_window=%s ble=%d chip=%.1fC\n",
                      (unsigned long)g_responses, (unsigned long)g_stale,
                      (unsigned long)g_imu_errors, (unsigned long)link_send_failures(),
                      (unsigned long)g_gate.new_session, (int)g_thigh_recording,
                      isnan(bat_v) ? 0.0f : bat_v, sble_name(g_sble_state), (int)ble_connected(),
                      temperatureRead());
        kp_log_stats_t ls;
        log_stats(&ls);
        Serial.printf("# log session=%lu old_session_rejects=%lu open=%d segs=%u unsynced=%u "
                      "stored=%lu free=%lu drops=%lu overwritten=%lu\n",
                      (unsigned long)g_gate.floor, (unsigned long)g_gate.old_session,
                      (int)ls.open, ls.segments, ls.unsynced, (unsigned long)ls.stored_bytes,
                      (unsigned long)ls.free_bytes, (unsigned long)ls.drops,
                      (unsigned long)ls.overwritten);
        Serial.printf("# heap free %u, min free since boot %u\n",
                      (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
                      (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
    }
    delay(10);
}
