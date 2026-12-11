/* THIGH pod (master). Owns the sampling clock (40 ms, esp_timer) and the merged
 * stream. Producers (esp_timer task, ESP-NOW receive task) touch only the pairer, the
 * RAM history and the flash log's RAM ring, under short spinlocks. Control comes from
 * BLE (ble_link.cpp): start, stop, exercise select, the RAM-window stream and the flash
 * log opcodes, the setup opcodes (GETINFO, PROVISION, CAL_STILL, MARK), SHANK_SYNC and the
 * Wi-Fi sync opcodes (WIFI_SET, WIFI_CLEAR, WIFI_SYNC: wifi_sync.cpp, driven from loop()).
 * The answers shared with the shank (log, GETINFO, PROVISION, CAL_STILL) are served by
 * pod_service.cpp; this file serves STREAM, TIME, MARK and SHANK_SYNC. There is no
 * SD card and no button; the only input is the slide switch. Without a complete pairing
 * in NVS the pod boots in setup mode: BLE answers GETINFO, PROVISION and log sync.
 *
 * Session: one power-on = one session. The session counter (NVS "kpstate"/"sess") is
 * bumped once per boot before sampling starts. Once provisioned, recording starts at
 * boot with the last exercise. A BLE STOP then START within one boot starts a new log
 * segment in the SAME session (the RAM window restarts too). Exercise changes while
 * recording also start a new segment, so each segment has one exercise.
 *
 * Storage: the RAM history (the last KP_RING_ROWS seqs, for the live BLE stream,
 * unrounded) and the flash log (log_store.cpp: this pod's own 6 raw
 * channels, rounded by the writer task only). Nothing here blocks sampling. */
#include <Arduino.h>
#include <Wire.h>
#include <esp_heap_caps.h>
#include <esp_ota_ops.h>
#include <esp_random.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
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
#include "wifi_sync.h"

namespace {
constexpr uint8_t IMU_ADDRESS = 0x68; /* AD0 low on the thigh pod */
struct kp_event_t {
    uint32_t seq;      /* first seq that uses this exercise */
    uint8_t exercise;
};

portMUX_TYPE g_lock = portMUX_INITIALIZER_UNLOCKED;
pod_pairer_t g_pairer;             /* guarded by g_lock */
pod_hist_t g_hist;                 /* guarded by g_lock */
bool g_recording = false;          /* guarded by g_lock */
uint32_t g_next_seq = 0;           /* guarded by g_lock; sampler increments */
uint32_t g_session = 0;            /* guarded by g_lock; bumped at each START */
uint32_t g_session_rows = 0;       /* guarded by g_lock: rows stored this session */
uint32_t g_session_loss = 0;       /* guarded by g_lock: link-loss rows this session */
kp_event_t g_events[KP_EVENT_CAP]; /* guarded by g_lock */
uint32_t g_event_count = 0;        /* guarded by g_lock */
pod_mark_t g_mark = {0, 0};        /* guarded by g_lock: pending MARK row flag */
pod_late_t g_late;                 /* guarded by g_lock: sampler lateness */
uint32_t g_sync_until = 0;         /* guarded by g_lock: ENTER_SYNC in requests until this seq */
/* Seqs not recorded because of the last Wi-Fi sync: [first, end). STREAM reports them as
 * GAP reason sync. guarded by g_lock */
struct {
    uint32_t first, end;
    bool valid;
} g_wsync_gap = {0, 0, false};
uint32_t g_wsync_first = 0;        /* guarded by g_lock: seq at the sync's pause */
struct {
    uint32_t t_ms, unix_s;
    bool valid; /* a TIME anchor exists in this session */
} g_anchor = {0, 0, false};        /* guarded by g_lock */

/* false: setup mode (no complete pairing in NVS). BLE runs (GETINFO, PROVISION, log sync);
 * no ESP-NOW, no sampler, no recording, no calibration. */
bool g_provisioned = false;
volatile bool g_sampler_running = false;
uint8_t g_session_bytes[POD_SESSION_LEN];
uint32_t g_session_counter = 0;
volatile bool g_exercise_dirty = false;

uint8_t g_shank_mac[6];
kp_config_t g_cfg;
esp_timer_handle_t g_timer = nullptr;
volatile bool g_stream_busy = false;
volatile bool g_imu_ok = false;
volatile uint8_t g_exercise = KP_EX_SQUAT;
volatile uint32_t g_thigh_read_errors = 0;
volatile uint32_t g_tick_errors = 0;

/* Inference window: fed in seq order from the history, only from loop(). */

/* Call only with g_lock held. Rows that arrive while not recording are dropped. The
 * thigh's own 6 raw counts (raw[0..6), as read) and the row flags also go to the flash
 * log ring: RAM only, never blocks (the writer task does the flash work). */
void store_locked(const pod_row_t &in) {
    if (!g_recording) return;
    pod_row_t row = in;
    /* A pending MARK flags the first row at or after its seq, in the RAM window (live
     * stream) and in the flash log alike. */
    row.flags |= pod_mark_take(&g_mark, row.seq);
    if (pod_hist_put(&g_hist, &row)) {
        g_session_rows++;
        if (row.flags & POD_FLAG_LINK_LOSS) g_session_loss++;
    }
    log_push(row.seq, row.t_ms, row.flags, &row.raw[0]);
}

/* 25 Hz sampler: esp_timer task. One I2C burst, one request, no logging. */
void on_tick(void *arg) {
    (void)arg;
    int64_t entry = esp_timer_get_time();
    portENTER_CRITICAL(&g_lock);
    uint32_t seq = g_next_seq++;
    pod_late_update(&g_late, seq, entry); /* seq == tick index since the sampler started */
    portEXIT_CRITICAL(&g_lock);

    int16_t thigh[6];
    if (!imu_read(Wire, IMU_ADDRESS, thigh)) {
        /* Local read failed: skip this tick. The seq gap is the lost-sample record. */
        g_thigh_read_errors++;
        return;
    }
    setup_cal_feed(thigh); /* no-op unless CAL_STILL is running */
    uint8_t req[POD_REQUEST_SIZE];
    size_t req_len = 0;
    pod_row_t loss;
    int64_t now = esp_timer_get_time();
    portENTER_CRITICAL(&g_lock);
    /* RECORDING tells the shank to log this session. ENTER_SYNC (SHANK_SYNC over BLE, a
     * few seconds) asks it to open BLE for the phone now. */
    uint8_t req_flags = g_recording ? POD_REQ_RECORDING : 0;
    if ((int32_t)(g_sync_until - seq) > 0) req_flags |= POD_REQ_ENTER_SYNC;
    int rc = pod_pairer_tick(&g_pairer, now, seq, seq * KP_TICK_MS, thigh, 0, req_flags, req,
                             sizeof req, &req_len, &loss);
    if (rc == 1) store_locked(loss);
    portEXIT_CRITICAL(&g_lock);
    if (rc < 0) {
        g_tick_errors++;
        return;
    }
    if (!link_send(req, req_len) && !link_paused()) {
        portENTER_CRITICAL(&g_lock);
        pod_pairer_note_send_error(&g_pairer);
        portEXIT_CRITICAL(&g_lock);
    }
}

/* ESP-NOW receive: Wi-Fi task. Pairs the shank response with the pending request. */
void on_rx(const uint8_t *src, const uint8_t *data, int len) {
    bool sender_ok = memcmp(src, g_shank_mac, 6) == 0;
    pod_row_t row;
    int64_t now = esp_timer_get_time();
    portENTER_CRITICAL(&g_lock);
    int paired = pod_pairer_accept(&g_pairer, sender_ok ? 1 : 0, data, (size_t)len, now, &row);
    if (paired) store_locked(row);
    portEXIT_CRITICAL(&g_lock);
}

/* ---- BLE control (NimBLE task; short, non-blocking) ----------------------------- */
/* Starts recording (BLE START, auto-start at boot, the end of a Wi-Fi sync). Returns 0 or the
 * POD_BLE_ERR_* refusal (pod_start_refusal). */
uint8_t do_start(void) {
    portENTER_CRITICAL(&g_lock);
    bool rec = g_recording;
    portEXIT_CRITICAL(&g_lock);
    uint8_t err = pod_start_refusal(g_provisioned, g_hist.cap != 0, setup_cal_active(),
                                    wifi_sync_active(), rec);
    if (err) {
        Serial.printf("# START refused (error %u: %s)\n", err,
                      !g_provisioned        ? "not provisioned (PROVISION, then power-cycle)"
                      : g_hist.cap == 0     ? "no RAM history (allocation failed at boot)"
                      : err == POD_BLE_ERR_BUSY ? "calibration running"
                      : wifi_sync_active()  ? "Wi-Fi sync running (it resumes recording itself)"
                                            : "already recording");
        return err;
    }
    uint32_t base;
    portENTER_CRITICAL(&g_lock);
    base = g_next_seq;
    pod_hist_clear(&g_hist, base); /* a new session replaces the previous window */
    g_session++;
    g_recording = true;
    g_session_rows = 0;
    g_session_loss = 0;
    g_event_count = 0;
    g_events[g_event_count++] = kp_event_t{base, g_exercise};
    g_mark.flags = 0;
    g_sync_until = base; /* a SHANK_SYNC window ends: the shank must log again */
    /* New log segment, same session. Inside g_lock so no row of this START is missed. */
    log_begin_segment(g_session_bytes, g_exercise);
    portEXIT_CRITICAL(&g_lock);
    kp_session_active = true;
    Serial.printf("# RECORDING from seq %lu into RAM (about %u s kept)\n", (unsigned long)base,
                  (unsigned)(KP_RING_ROWS * KP_TICK_MS / 1000u));
    return 0;
}

/* BLE START: the answer is OK(session counter) or ERROR(refusal). */
void hook_start(void) {
    if (!svc_reply_room()) {
        Serial.println("# START dropped: reply ring full");
        return;
    }
    uint8_t err = do_start();
    svc_reply(POD_BLE_CMD_START, err, err ? 0 : g_session_counter, 0);
}

/* Returns false when not recording. */
bool stop_recording(void) {
    if (!g_recording) {
        Serial.println("# STOP ignored: not recording");
        return false;
    }
    uint32_t rows, next;
    portENTER_CRITICAL(&g_lock);
    g_recording = false;
    log_seal(); /* the writer seals the segment once its queued rows are on flash */
    rows = g_session_rows;
    next = pod_hist_next(&g_hist);
    portEXIT_CRITICAL(&g_lock);
    kp_session_active = false;
    Serial.printf("# STOPPED: %lu rows this session, newest seq %lu\n", (unsigned long)rows,
                  (unsigned long)next);
    return true;
}

/* KPOD stop, battery: during a Wi-Fi sync it ends the sync (no resume). Returns false when
 * there was nothing to stop. */
bool do_stop(void) {
    if (wifi_sync_active()) {
        Serial.println("# STOP: ending the Wi-Fi sync (recording stays stopped)");
        wifi_sync_abort();
        return true;
    }
    return stop_recording();
}
void stop_no_reply(void) { do_stop(); }

/* BLE STOP: OK(session counter), or ERROR not_recording. */
void hook_stop(void) {
    if (!svc_reply_room()) {
        Serial.println("# STOP dropped: reply ring full");
        return;
    }
    bool stopped = do_stop();
    svc_reply(POD_BLE_CMD_STOP, stopped ? 0 : POD_BLE_ERR_NOT_RECORDING,
              stopped ? g_session_counter : 0, 0);
}

/* BLE EXERCISE: OK(session counter, segment = code), or ERROR not_ready / bad_arg. */
void hook_exercise(uint8_t code) {
    if (!svc_reply_room()) {
        Serial.println("# EXERCISE dropped: reply ring full");
        return;
    }
    if (wifi_sync_active()) {
        Serial.println("# EXERCISE refused: Wi-Fi sync running");
        svc_reply(POD_BLE_CMD_EXERCISE, POD_BLE_ERR_NOT_READY, 0, 0);
        return;
    }
    if (code > KP_EX_GAIT) {
        Serial.printf("# EXERCISE %u rejected\n", (unsigned)code);
        svc_reply(POD_BLE_CMD_EXERCISE, POD_BLE_ERR_BAD_ARG, 0, POD_BLE_DETAIL_VALUE);
        return;
    }
    portENTER_CRITICAL(&g_lock);
    bool changed = g_exercise != code;
    g_exercise = code;
    if (g_recording && g_event_count < KP_EVENT_CAP) {
        g_events[g_event_count++] = kp_event_t{g_next_seq, code};
    }
    /* One exercise per log segment: a change while recording starts a new segment. */
    if (g_recording && changed) log_begin_segment(g_session_bytes, code);
    portEXIT_CRITICAL(&g_lock);
    if (changed) g_exercise_dirty = true; /* saved to NVS from loop() */
    Serial.printf("# exercise: %s\n", KP_EXERCISE_NAMES[code]);
    svc_reply(POD_BLE_CMD_EXERCISE, 0, g_session_counter, code);
}

/* STREAM: RANGE .. END from the data task, or ERROR busy (one stream at a time) / queue_full. */
void hook_stream(uint32_t start_seq) {
    if (g_stream_busy) {
        Serial.println("# STREAM rejected: busy");
        svc_reply(POD_BLE_CMD_STREAM, POD_BLE_ERR_BUSY, 0, 0);
        return;
    }
    g_stream_busy = true;
    if (!svc_queue(POD_BLE_CMD_STREAM, start_seq, 0, 0, 0)) g_stream_busy = false;
}

void queue_job(uint8_t op, uint32_t a, uint16_t segment, uint32_t b, uint8_t err = 0) {
    svc_queue(op, a, segment, b, err);
}

/* SHANK_SYNC: ENTER_SYNC in the requests for POD_SHANK_SYNC_REQ_MS, so the shank seals
 * and advertises now. Only while stopped: a recording thigh would make the shank close
 * BLE again as soon as ENTER_SYNC ends. */
void hook_shank_sync(void) {
    if (!svc_reply_room()) {
        Serial.println("# SHANK_SYNC dropped: reply ring full");
        return;
    }
    uint8_t err = 0;
    portENTER_CRITICAL(&g_lock);
    if (g_recording) {
        err = POD_BLE_ERR_RECORDING;
    } else if (!g_provisioned || !g_sampler_running || wifi_sync_active()) {
        err = POD_BLE_ERR_NOT_READY;
    } else {
        g_sync_until = g_next_seq + POD_SHANK_SYNC_REQ_MS / KP_TICK_MS;
    }
    portEXIT_CRITICAL(&g_lock);
    svc_reply(POD_BLE_CMD_SHANK_SYNC, err, err ? 0 : g_session_counter, 0);
    if (!err) Serial.printf("# SHANK_SYNC: ENTER_SYNC for %u ms\n", (unsigned)POD_SHANK_SYNC_REQ_MS);
}

/* The mark seq is taken here, not in the data task, so a long READ in progress does not
 * delay it. */
void hook_mark(uint8_t kind) {
    uint8_t flag = pod_mark_flag(kind);
    if (!svc_job_room()) { /* nothing is marked unless the answer can be queued */
        svc_reply(POD_BLE_CMD_MARK, POD_BLE_ERR_QUEUE_FULL, 0, 0);
        return;
    }
    if (!flag) {
        queue_job(POD_BLE_CMD_MARK, 0, POD_BLE_DETAIL_VALUE, 0, POD_BLE_ERR_BAD_ARG);
        return;
    }
    uint32_t seq = 0;
    bool rec;
    portENTER_CRITICAL(&g_lock);
    rec = g_recording;
    if (rec) {
        seq = g_next_seq;
        if (g_mark.flags) {
            g_mark.flags |= flag; /* still pending (same tick): keep the earlier seq */
            seq = g_mark.seq;
        } else {
            g_mark.seq = seq;
            g_mark.flags = flag;
        }
    }
    portEXIT_CRITICAL(&g_lock);
    if (!rec) {
        queue_job(POD_BLE_CMD_MARK, 0, 0, 0, POD_BLE_ERR_NOT_RECORDING);
        return;
    }
    queue_job(POD_BLE_CMD_MARK, seq, 0, kind);
}

/* ---- data stream (data task; may block on the link) ----------------------------- */
void emit_gap(kp_tx_t *t, uint32_t first, uint32_t count, uint8_t reason) {
    if (count == 0) return;
    uint8_t rec[POD_BLE_MAX_RECORD];
    svc_tx_put(t, rec, pod_ble_put_gap(rec, sizeof rec, first, count, reason));
}

/* Streams [start, newest stored seq) as records, then END with the resume point.
 * Seqs older than the window are one AGED gap. Seqs with no row are NOT_CAPTURED gaps.
 * The newest stored row is never pending (the pairer emits rows in order), so the
 * stream needs no settle margin. */
void serve_stream(kp_tx_t *t, uint32_t start) {
    kp_event_t events[KP_EVENT_CAP];
    uint32_t n_events, first, oldest, end;
    portENTER_CRITICAL(&g_lock);
    auto sync_gap = g_wsync_gap;
    first = g_hist.first;
    oldest = pod_hist_oldest(&g_hist);
    end = pod_hist_next(&g_hist);
    n_events = g_event_count;
    memcpy(events, g_events, n_events * sizeof(kp_event_t));
    portEXIT_CRITICAL(&g_lock);

    kp_tx_t &tx = *t;
    uint8_t rec[POD_BLE_MAX_RECORD];
    svc_tx_put(&tx, rec, pod_ble_put_range(rec, sizeof rec, oldest, end));

    uint32_t pos = start;
    if (pos < end) {
        if (pos < first) {
            uint32_t hi = first < end ? first : end;
            /* Before the window: the seqs of the last Wi-Fi sync are GAP sync, the rest
             * not captured. */
            if (sync_gap.valid && sync_gap.first < sync_gap.end && sync_gap.end > pos &&
                sync_gap.first < hi) {
                uint32_t a = sync_gap.first > pos ? sync_gap.first : pos;
                uint32_t b = sync_gap.end < hi ? sync_gap.end : hi;
                emit_gap(&tx, pos, a - pos, POD_BLE_GAP_NOT_CAPTURED);
                emit_gap(&tx, a, b - a, POD_BLE_GAP_SYNC);
                pos = b;
            }
            emit_gap(&tx, pos, hi - pos, POD_BLE_GAP_NOT_CAPTURED);
            pos = hi;
        }
        if (pos < oldest) {
            uint32_t hi = oldest < end ? oldest : end;
            emit_gap(&tx, pos, hi - pos, POD_BLE_GAP_AGED);
            pos = hi;
        }
        /* The exercise in force at pos, then every change after it. */
        uint32_t ev = 0;
        int32_t cur = -1;
        while (ev < n_events && events[ev].seq <= pos) cur = (int32_t)ev++;
        if (cur >= 0) svc_emit_event(&tx, events[cur].seq, events[cur].exercise);

        uint32_t gap_first = 0, gap_count = 0;
        for (uint32_t s = pos; s < end && tx.ok; ++s) {
            while (ev < n_events && events[ev].seq <= s) {
                svc_emit_event(&tx, events[ev].seq, events[ev].exercise);
                ev++;
            }
            pod_row_t row;
            portENTER_CRITICAL(&g_lock);
            bool have = pod_hist_get(&g_hist, s, &row);
            portEXIT_CRITICAL(&g_lock);
            if (have) {
                emit_gap(&tx, gap_first, gap_count, POD_BLE_GAP_NOT_CAPTURED);
                gap_count = 0;
                uint8_t rrec[POD_BLE_MAX_RECORD];
                svc_tx_put(&tx, rrec, pod_ble_put_row(rrec, sizeof rrec, &row));
            } else {
                if (gap_count == 0) gap_first = s;
                gap_count++;
            }
        }
        emit_gap(&tx, gap_first, gap_count, POD_BLE_GAP_NOT_CAPTURED);
    }
    uint32_t resume = end > start ? end : start;
    svc_tx_put(&tx, rec, pod_ble_put_end(rec, sizeof rec, resume));
    svc_tx_flush(&tx);
    Serial.printf("# STREAM from seq %lu: %s, resume at %lu\n", (unsigned long)start,
                  tx.ok ? "sent" : "link lost", (unsigned long)resume);
}

void serve_time(kp_tx_t *t, uint32_t unix_s, uint16_t unix_ms) {
    uint32_t seq;
    uint32_t t_ms;
    bool resegment;
    uint8_t ex;
    portENTER_CRITICAL(&g_lock);
    seq = g_next_seq;
    t_ms = seq * KP_TICK_MS;
    g_anchor.t_ms = t_ms;
    g_anchor.unix_s = unix_s;
    g_anchor.valid = true;
    /* The anchor goes into segment headers only. While recording, the open segment is sealed
     * and a new one (same session, same exercise) starts at this seq, so the anchor is on
     * flash at once and no reader needs a new frame type. Set before the new segment begins,
     * so its header carries it. */
    log_set_time_anchor(g_session_counter, t_ms, unix_s, unix_ms);
    resegment = g_recording;
    ex = g_exercise;
    if (resegment) log_begin_segment(g_session_bytes, ex);
    portEXIT_CRITICAL(&g_lock);
    uint8_t blob[14];
    memcpy(blob, &g_session_counter, 4); /* little endian on the C3 */
    memcpy(blob + 4, &t_ms, 4);
    memcpy(blob + 8, &unix_s, 4);
    memcpy(blob + 12, &unix_ms, 2);
    if (!kp_state_put_blob("anchor", blob, sizeof blob)) Serial.println("# TIME: NVS write failed");
    /* EVENT at the anchor seq (current exercise): the phone maps that seq to unix time. */
    svc_emit_event(t, seq, g_exercise);
    svc_emit_ok(t, POD_BLE_CMD_TIME, g_session_counter, 0);
    Serial.printf("# TIME anchor: seq %lu = unix %lu.%03u (%s)\n", (unsigned long)seq,
                  (unsigned long)unix_s, (unsigned)unix_ms,
                  resegment ? "new segment from this seq" : "next segment header");
}

void serve_mark(kp_tx_t *t, uint32_t seq, uint8_t kind) {
    uint8_t out[POD_BLE_MAX_SETUP_RECORD];
    svc_tx_put(t, out, pod_ble_put_mark(out, sizeof out, g_session_counter, seq, kind));
    svc_emit_ok(t, POD_BLE_CMD_MARK, g_session_counter, 0);
    Serial.printf("# MARK kind %u at seq %lu\n", kind, (unsigned long)seq);
}

/* Role opcodes for the shared data task (pod_service.cpp). */
void serve_role(kp_tx_t *t, const kp_job_t *job) {
    if (wifi_serve_job(t, job)) return;
    switch (job->op) {
    case POD_BLE_CMD_STREAM:
        serve_stream(t, job->a);
        g_stream_busy = false;
        break;
    case POD_BLE_CMD_TIME:
        serve_time(t, job->a, (uint16_t)job->b);
        break;
    case POD_BLE_CMD_MARK:
        serve_mark(t, job->a, (uint8_t)job->b);
        break;
    default:
        break;
    }
}

bool role_recording(void) {
    portENTER_CRITICAL(&g_lock);
    bool rec = g_recording;
    portEXIT_CRITICAL(&g_lock);
    return rec;
}
uint8_t role_info_flags(void) {
    return (uint8_t)((g_provisioned ? POD_INFO_PROVISIONED : 0) |
                     (role_recording() ? POD_INFO_RECORDING : 0) |
                     (wifi_creds_present() ? POD_INFO_WIFI_CREDS : 0) |
                     (wifi_sync_active() ? POD_INFO_WIFI_ACTIVE : 0));
}
bool role_busy_sync(void) { return wifi_sync_active(); }

/* Wi-Fi sync hooks (loop context). */
bool wifi_pause(void) {
    bool was = role_recording();
    if (was) stop_recording(); /* seals the segment */
    portENTER_CRITICAL(&g_lock);
    /* ENTER_SYNC in the requests: the shank seals and opens BLE for the phone. */
    g_sync_until = g_next_seq + POD_SHANK_SYNC_REQ_MS / KP_TICK_MS;
    g_wsync_first = g_next_seq;
    portEXIT_CRITICAL(&g_lock);
    return was;
}
void wifi_resume(bool start) {
    portENTER_CRITICAL(&g_lock);
    g_wsync_gap.first = g_wsync_first;
    g_wsync_gap.end = g_next_seq;
    g_wsync_gap.valid = true;
    portEXIT_CRITICAL(&g_lock);
    if (start) {
        Serial.println("# Wi-Fi sync over: recording again (new segment, same session)");
        do_start();
    }
}
uint32_t role_session_counter(void) { return g_session_counter; }
bool role_cal_ready(void) { return g_sampler_running && g_imu_ok; }
/* unix time of the calibration, only from an anchor of this session */
uint32_t role_cal_unix(void) {
    uint32_t unix_s = 0;
    portENTER_CRITICAL(&g_lock);
    if (g_anchor.valid) {
        uint32_t now_ms = g_next_seq * KP_TICK_MS;
        unix_s = g_anchor.unix_s + (now_ms - g_anchor.t_ms) / 1000u;
    }
    portEXIT_CRITICAL(&g_lock);
    return unix_s;
}

bool start_sampler(void) {
    esp_timer_create_args_t args = {};
    args.callback = on_tick;
    args.dispatch_method = ESP_TIMER_TASK;
    args.name = "imu50";
    if (esp_timer_create(&args, &g_timer) != ESP_OK) return false;
    portENTER_CRITICAL(&g_lock);
    pod_late_init(&g_late, esp_timer_get_time(), KP_TICK_US);
    portEXIT_CRITICAL(&g_lock);
    if (esp_timer_start_periodic(g_timer, KP_TICK_US) != ESP_OK) return false;
    g_sampler_running = true;
    return true;
}

/* Timing counters for the status and `KPOD status`. */
struct timing_t {
    uint32_t late_max_us, late_total_ms, late_count, timeouts, late_rx;
};
timing_t read_timing(void) {
    timing_t t;
    portENTER_CRITICAL(&g_lock);
    t.late_max_us = g_late.max_us;
    t.late_total_ms = (uint32_t)(g_late.total_us / 1000u);
    t.late_count = g_late.count;
    t.timeouts = g_pairer.counts.timeouts;
    t.late_rx = g_pairer.counts.unmatched;
    portEXIT_CRITICAL(&g_lock);
    return t;
}

void print_timing(void) {
    timing_t t = read_timing();
    kp_log_stats_t ls;
    log_stats(&ls);
    Serial.printf("# timing: tick late max %lu us, total %lu ms, >%u us %lu ticks; pair "
                  "timeouts %lu, late/unmatched %lu; log write max %lu us, sync max %lu us, "
                  "fs max %lu us, ring drops %lu\n",
                  (unsigned long)t.late_max_us, (unsigned long)t.late_total_ms,
                  (unsigned)POD_LATE_COUNT_US, (unsigned long)t.late_count,
                  (unsigned long)t.timeouts, (unsigned long)t.late_rx,
                  (unsigned long)ls.write_max_us, (unsigned long)ls.sync_max_us,
                  (unsigned long)ls.fs_max_us, (unsigned long)ls.drops);
    Serial.printf("# provisioned=%d pending_reboot=%d\n", (int)g_provisioned,
                  (int)setup_provision_pending());
}

/* Status for the BLE characteristic, once a second. */
void publish_status(float bat_v) {
    pod_status_t st;
    memset(&st, 0, sizeof st);
    portENTER_CRITICAL(&g_lock);
    st.state = g_recording ? POD_STATE_RECORDING : POD_STATE_IDLE;
    st.wifi = wifi_status_byte();
    st.samples = g_session_rows;
    st.link_loss = g_session_loss;
    st.oldest = pod_hist_oldest(&g_hist);
    st.next = pod_hist_next(&g_hist);
    portEXIT_CRITICAL(&g_lock);
    st.exercise = g_exercise;
    st.flags = g_provisioned ? POD_STATUS_FLAG_CONFIG_OK : 0;
    if (g_imu_ok) st.flags |= POD_STATUS_FLAG_IMU_OK;
    if (g_stream_busy || svc_busy()) st.flags |= POD_STATUS_FLAG_STREAM_BUSY;
    kp_log_stats_t ls;
    log_stats(&ls);
    st.stored_bytes = ls.stored_bytes;
    st.free_bytes = ls.free_bytes;
    st.session_counter = g_session_counter;
    st.overwritten = ls.overwritten;
    st.log_drops = ls.drops;
    st.unsynced_segments = ls.unsynced;
    st.log_flags = (uint8_t)((ls.mounted ? POD_STATUS_LOG_MOUNTED : 0) |
                             (ls.open ? POD_STATUS_LOG_OPEN : 0));
    timing_t tm = read_timing();
    st.tick_late_max_us = tm.late_max_us;
    st.tick_late_total_ms = tm.late_total_ms;
    st.tick_late_count = tm.late_count;
    st.pair_timeouts = tm.timeouts;
    st.pair_late = tm.late_rx;
    st.log_write_max_us = ls.write_max_us;
    st.log_sync_max_us = ls.sync_max_us;
    st.log_fs_max_us = ls.fs_max_us;
    st.fw_major = KP_FW_MAJOR;
    st.fw_minor = KP_FW_MINOR;
    float mv = isnan(bat_v) ? 0.0f : bat_v * 1000.0f;
    st.battery_mv = (uint16_t)(mv < 0 ? 0 : mv > 65535 ? 65535 : mv);
    uint8_t buf[POD_STATUS_LEN];
    if (pod_status_put(buf, sizeof buf, &st) == (int)POD_STATUS_LEN) {
        ble_publish_status(buf, sizeof buf);
    }
}

void show_led(bool recording, float bat_v) {
    static const uint8_t colours[4][3] = {{0, 0, 0}, {0, 0, 60}, {50, 0, 50}, {50, 40, 0}};
    const uint8_t *c = colours[g_exercise];
    if (!g_imu_ok) { ui_led(60, 0, 0); return; }
    if (!isnan(bat_v) && bat_v < KP_BATTERY_WARN_V) { ui_led(60, 30, 0); return; }
    if (recording) {
        ui_led(c[0], c[1], c[2]);
    } else {
        ui_led(c[0] / 4, c[1] / 4, c[2] / 4);
    }
}
}  // namespace

void setup() {
    Serial.begin(115200);
    uint32_t wait_until = millis() + 3000;
    while (!Serial && millis() < wait_until) delay(10);
    /* Clock from platformio.ini (board_build.f_cpu): applied here because the Arduino core
     * may keep its prebuilt default. 80 MHz is the C3's minimum with Wi-Fi/BLE; APB stays
     * 80 MHz, so I2C and UART timing do not change. Lower clock = less heat. */
    setCpuFrequencyMhz(F_CPU / 1000000);
    Serial.println("# knee_pod_s3 THIGH. Research prototype, not a medical device.");
    Serial.printf("# CPU %lu MHz\n", (unsigned long)getCpuFrequencyMhz());
    Serial.printf("# firmware %d.%d: BLE data sharing, no SD card, no button\n", KP_FW_MAJOR,
                  KP_FW_MINOR);
    ui_begin();
    ui_led(0, 0, 40); /* blue: booting */

    kp_set_status_hook(print_timing);
    g_provisioned = kp_config_load(&g_cfg, KP_ROLE_THIGH);
    if (g_provisioned) {
        memcpy(g_shank_mac, g_cfg.peer_mac, 6);
    } else {
        Serial.println("# Not provisioned: BLE setup mode (GETINFO, PROVISION). No ESP-NOW, "
                       "no recording.");
    }

    Wire.begin(PIN_I2C_SDA, PIN_I2C_SCL);
    Wire.setClock(400000);
    g_imu_ok = imu_init(Wire, IMU_ADDRESS);
    if (!g_imu_ok) Serial.println("# IMU init failed (WHO_AM_I 0x68). Check AD0 LOW and 3V3.");

    pod_row_t *storage = (pod_row_t *)heap_caps_malloc(KP_RING_ROWS * sizeof(pod_row_t),
                                                       KP_BUF_CAPS);
    if (!storage) {
        Serial.println("# RAM history allocation failed. Recording disabled.");
        pod_hist_init(&g_hist, nullptr, 0);
    } else {
        pod_hist_init(&g_hist, storage, KP_RING_ROWS);
    }

    /* Flash log first: the session counter must exceed every counter on flash, even
     * if NVS was erased. */
    bool log_ok = log_mount();
    if (!log_ok) Serial.println("# flash log unavailable: live BLE stream only.");

    /* Session identity: monotonic counter (once per boot, before sampling) + 4 random. */
    uint32_t stored = kp_state_get_u32("sess", 0);
    uint32_t base_counter = stored > log_max_counter() ? stored : log_max_counter();
    g_session_counter = base_counter + 1;
    if (g_session_counter == 0) g_session_counter = 1; /* wrap after 4e9 boots: never 0 */
    if (!kp_state_put_u32("sess", g_session_counter)) {
        Serial.println("# NVS: session counter not saved (the shank may refuse the next boot)");
    }
    uint8_t rnd[4];
    esp_fill_random(rnd, sizeof rnd);
    pod_session_make(g_session_bytes, g_session_counter, rnd);
    pod_pairer_init(&g_pairer, g_session_bytes);
    Serial.printf("# session %lu\n", (unsigned long)g_session_counter);
    setup_begin(); /* stored calibration -> segment headers */

    uint32_t ex = kp_state_get_u32("ex", KP_EX_SQUAT);
    g_exercise = (uint8_t)(ex <= (uint32_t)KP_EX_GAIT ? ex : (uint32_t)KP_EX_SQUAT);
    if (log_ok && !log_start(POD_SEG_ROLE_THIGH)) Serial.println("# log writer task failed");

    /* BLE first: an unprovisioned pod must still answer GETINFO and PROVISION. */
    kp_svc_role_t role = {};
    role.role = POD_SEG_ROLE_THIGH;
    role.busy_recording = role_recording;
    role.info_flags = role_info_flags;
    role.session_counter = role_session_counter;
    role.cal_ready = role_cal_ready;
    role.cal_unix = role_cal_unix;
    role.serve_role = serve_role;
    role.busy_sync = role_busy_sync;
    if (!svc_begin(&role)) Serial.println("# BLE data task failed");
    kp_wifi_hooks_t wh = {};
    wh.pause = wifi_pause;
    wh.resume = wifi_resume;
    wh.recording = role_recording;
    wh.info_flags = role_info_flags;
    wh.session_counter = role_session_counter;
    wifi_sync_begin(&wh);
    kp_ble_hooks_t hooks = {};
    svc_fill_hooks(&hooks);
    hooks.start = hook_start;
    hooks.stop = hook_stop;
    hooks.set_exercise = hook_exercise;
    hooks.stream = hook_stream;
    hooks.mark = hook_mark;
    hooks.shank_sync = hook_shank_sync;
    hooks.wifi_set = wifi_hook_set;
    hooks.wifi_clear = wifi_hook_clear;
    hooks.wifi_sync = wifi_hook_sync;
    kp_set_stop_hook(stop_no_reply);
    if (!ble_begin(&hooks, 'T', true)) {
        Serial.println("# BLE init failed: no data sharing this boot. Sampling continues.");
    }
    Serial.printf("# heap after BLE init: free %u, largest block %u, min free %u\n",
                  (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
                  (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
                  (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
    if (!g_provisioned) {
        ui_led(0, 0, 40); /* blue: needs provisioning */
        return;
    }

    if (!link_begin(g_cfg, on_rx)) {
        Serial.println("# ESP-NOW init failed.");
        ui_led(60, 0, 0);
        return;
    }
    Serial.printf("# heap with ESP-NOW and BLE up: free %u, largest block %u, min free %u\n",
                  (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
                  (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
                  (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));

    if (!g_imu_ok) {
        Serial.println("# sampler not started (IMU failure).");
        ui_led(60, 0, 0);
        return;
    }
    /* Provisioned, IMU ok, sampler about to run: this firmware is healthy, so it stays
     * the boot partition (cancels bootloader rollback). Once per boot, here only. */
    esp_ota_mark_app_valid_cancel_rollback();
    /* Auto-start: one power-on = one session, recording with the last exercise. */
    Serial.printf("# auto-start: recording, exercise %s\n", KP_EXERCISE_NAMES[g_exercise]);
    do_start();
    if (!start_sampler()) {
        do_stop();
        Serial.println("# sampler not started (timer failure).");
        ui_led(60, 0, 0);
        return;
    }
    Serial.printf("# Running at %u Hz. BLE: stop/start, stream the RAM window, sync the log.\n", 1000u / KP_TICK_MS);
}

void loop() {
    static uint32_t last_report = 0;
    static uint32_t last_battery = 0;
    static uint32_t last_status = 0;
    static float bat_v = NAN;
    static bool low_logged = false;
    kp_provision_poll();

    uint32_t now = millis();
    if (now - last_battery >= KP_BATTERY_PERIOD_MS) {
        last_battery = now;
        bat_v = ui_battery_volts();
        if (g_recording && !isnan(bat_v) && bat_v < KP_BATTERY_WARN_V && !low_logged) {
            low_logged = true;
            Serial.println("# low battery while recording");
        }
    }
    wifi_sync_poll(); /* Wi-Fi sync state machine: never long, never in the sampler */
    if (g_exercise_dirty) {
        g_exercise_dirty = false;
        kp_state_put_u32("ex", g_exercise);
    }
    /* Advertise whenever no central is connected (NimBLE does not restart advertising
     * after a disconnect by itself). */
    ble_poll(true);
    if (g_provisioned) show_led(g_recording, bat_v);
    else ui_led(0, 0, 40); /* blue: setup mode */

    if (now - last_status >= 1000) {
        last_status = now;
        publish_status(bat_v);
    }

    if (now - last_report >= 5000) {
        last_report = now;
        uint32_t pairs = 0, timeouts = 0, unmatched = 0, send_err = 0, rows = 0, loss = 0;
        uint32_t oldest = 0, next = 0;
        portENTER_CRITICAL(&g_lock);
        pairs = g_pairer.counts.paired;
        timeouts = g_pairer.counts.timeouts;
        unmatched = g_pairer.counts.unmatched;
        send_err = g_pairer.counts.send_errors;
        rows = g_session_rows;
        loss = g_session_loss;
        oldest = pod_hist_oldest(&g_hist);
        next = pod_hist_next(&g_hist);
        portEXIT_CRITICAL(&g_lock);
        Serial.printf("# paired=%lu link_loss=%lu unmatched=%lu send_err=%lu tx_fail=%lu "
                      "imu_err=%lu hist=[%lu,%lu) rec_rows=%lu rec_loss=%lu bat=%.2fV rec=%d "
                      "ble=%d chip=%.1fC\n",
                      (unsigned long)pairs, (unsigned long)timeouts, (unsigned long)unmatched,
                      (unsigned long)send_err, (unsigned long)link_send_failures(),
                      (unsigned long)g_thigh_read_errors, (unsigned long)oldest,
                      (unsigned long)next, (unsigned long)rows, (unsigned long)loss,
                      isnan(bat_v) ? 0.0 : bat_v, (int)g_recording, (int)ble_connected(),
                      temperatureRead());
        kp_log_stats_t ls;
        log_stats(&ls);
        Serial.printf("# log session=%lu open=%d segs=%u unsynced=%u stored=%lu free=%lu "
                      "drops=%lu overwritten=%lu wr_err=%lu\n",
                      (unsigned long)g_session_counter, (int)ls.open, ls.segments, ls.unsynced,
                      (unsigned long)ls.stored_bytes, (unsigned long)ls.free_bytes,
                      (unsigned long)ls.drops, (unsigned long)ls.overwritten,
                      (unsigned long)ls.write_errors);
    }
    delay(10);
}
