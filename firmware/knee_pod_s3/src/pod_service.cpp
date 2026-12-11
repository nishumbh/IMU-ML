/* Shared BLE request service (both pods). See pod_service.h. Moved out of main_thigh.cpp
 * unchanged apart from the role callbacks, so the thigh answers exactly as before. */
#include "pod_service.h"

#include <Arduino.h>
#include <esp_ota_ops.h>
#include <esp_partition.h>
#include <esp_system.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/task.h>
#include <mbedtls/md.h>
#include <string.h>

#include "config.h"
#include "log_store.h"
#include "pod_setup.h"

namespace {
constexpr uint32_t JOB_QUEUE_LEN = 8; /* room for a burst of OTA_STREAM chunks */

kp_svc_role_t g_role = {};
QueueHandle_t g_q = nullptr;
TaskHandle_t g_task = nullptr;
/* Immediate answers and the ticket counter (pod_rq_*), guarded by g_rq_mux. */
portMUX_TYPE g_rq_mux = portMUX_INITIALIZER_UNLOCKED;
pod_rq_t g_rq;
uint32_t g_ticket = 0;
volatile bool g_busy = false;
/* PROVISION blob waiting for the data task (copied from the NimBLE task, wiped after). */
uint8_t g_prov_blob[POD_PROV_BLOB_LEN];
volatile bool g_prov_busy = false;
kp_log_seg_t g_list[KP_LOG_INDEX_CAP]; /* data task only */

/* BLE OTA transaction (data task only): one phone-delivered image at a time, written to
 * the next update partition with esp_ota_ops. SHA-256 is fed incrementally as bytes are
 * written and compared with the OTA_BEGIN hash at OTA_END. */
struct OtaState {
    bool active = false;
    esp_ota_handle_t handle = 0;
    const esp_partition_t *partition = nullptr;
    uint32_t partition_size = 0;
    uint16_t version = 0;
    uint32_t total_size = 0;
    uint32_t written = 0;
    uint8_t expected_sha[32] = {};
    mbedtls_md_context_t sha = {};
    bool sha_ready = false;
};
OtaState g_ota;

void wipe_blob(void) {
    volatile uint8_t *p = g_prov_blob;
    for (size_t i = 0; i < sizeof g_prov_blob; ++i) p[i] = 0;
}

/* ---- hooks (NimBLE task: checks and copies only) -------------------------------- */
void hook_log_list(void) { svc_queue(POD_BLE_CMD_LIST, 0, 0, 0, 0); }
void hook_log_read(uint32_t session, uint16_t segment, uint32_t offset) {
    svc_queue(POD_BLE_CMD_READ, session, segment, offset, 0);
}
void hook_log_ack(uint32_t session, uint16_t segment) {
    svc_queue(POD_BLE_CMD_ACK, session, segment, 0, 0);
}
void hook_log_delete(uint32_t session, uint16_t segment) {
    svc_queue(POD_BLE_CMD_DELETE, session, segment, 0, 0);
}
void hook_time(uint32_t unix_s, uint16_t unix_ms) {
    svc_queue(POD_BLE_CMD_TIME, unix_s, 0, unix_ms, 0);
}
void hook_bad_length(uint8_t op, size_t len) {
    Serial.printf("# BLE opcode 0x%02x: bad length %u\n", op, (unsigned)len);
    svc_reply(op, POD_BLE_ERR_BAD_ARG, 0, POD_BLE_DETAIL_LENGTH);
}
void hook_unsupported(uint8_t op) {
    Serial.printf("# BLE opcode 0x%02x: not supported on this pod\n", op);
    svc_reply(op, POD_BLE_ERR_NOT_SUPPORTED, 0, 0);
}
void hook_getinfo(void) { svc_queue(POD_BLE_CMD_GETINFO, 0, 0, 0, 0); }
void hook_getcal(void) { svc_queue(POD_BLE_CMD_GETCAL, 0, 0, 0, 0); }
/* CLEAR_BONDS: OK now, the bonds go once this (authenticated) link is down (ble_poll). */
void hook_clear_bonds(void) {
    if (!svc_reply_room()) {
        Serial.println("# CLEAR_BONDS dropped: reply ring full");
        return;
    }
    if (!ble_clear_bonds_after_disconnect()) {
        svc_reply(POD_BLE_CMD_CLEAR_BONDS, POD_BLE_ERR_NOT_READY, 0, 0);
        return;
    }
    svc_reply(POD_BLE_CMD_CLEAR_BONDS, 0, 0, 0);
}
void hook_provision(const uint8_t *blob, size_t len) {
    if (len != sizeof g_prov_blob || g_prov_busy) {
        svc_queue(POD_BLE_CMD_PROVISION, 0, g_prov_busy ? 0 : POD_BLE_DETAIL_LENGTH, 0,
                  g_prov_busy ? POD_BLE_ERR_NOT_READY : POD_BLE_ERR_BAD_ARG);
        return;
    }
    g_prov_busy = true;
    memcpy(g_prov_blob, blob, sizeof g_prov_blob);
    if (!svc_queue(POD_BLE_CMD_PROVISION, 0, 0, 0, 0)) { /* answered queue_full */
        wipe_blob();
        g_prov_busy = false;
    }
}
void hook_cal_still(uint8_t seconds) {
    if (seconds < POD_CAL_MIN_SECONDS || seconds > POD_CAL_MAX_SECONDS) {
        svc_queue(POD_BLE_CMD_CAL_STILL, 0, 0, 0, POD_BLE_ERR_BAD_ARG);
        return;
    }
    svc_queue(POD_BLE_CMD_CAL_STILL, seconds, 0, 0, 0);
}

/* Defined below (data task plumbing); used by the OTA queue helper. */
uint32_t next_ticket(void);
void wake_task(void);

/* Queues an OTA job carrying its payload (NimBLE task: copy and queue only). On a full
 * queue svc_queue answers queue_full; the payload copy is dropped with the job. */
bool queue_ota_job(uint8_t op, uint32_t a, uint32_t b, const uint8_t *sha,
                   const uint8_t *chunk, size_t chunk_len) {
    kp_job_t job = {};
    job.op = op;
    job.a = a;
    job.b = b;
    if (sha) memcpy(job.ota_sha, sha, sizeof job.ota_sha);
    if (chunk && chunk_len > 0) {
        if (chunk_len > sizeof job.ota_chunk) chunk_len = sizeof job.ota_chunk;
        memcpy(job.ota_chunk, chunk, chunk_len);
    }
    job.ticket = next_ticket();
    if (!g_q || xQueueSend(g_q, &job, 0) != pdTRUE) {
        Serial.printf("# BLE opcode 0x%02x rejected: data task queue full\n", op);
        /* OTA_STREAM is never answered: the phone's next checkpoint finds the gap. */
        if (op != POD_BLE_CMD_OTA_STREAM) svc_reply(op, POD_BLE_ERR_QUEUE_FULL, 0, 0);
        return false;
    }
    wake_task();
    return true;
}

/* OTA hooks: only parse and queue. Lengths were checked in ble_link.cpp (OTA_BEGIN exact,
 * OTA_WRITE 6..136 B); the data task re-validates the values. The recording and busy
 * refusals are answered in the data task (they read role/flash state there). */
void hook_ota_begin(const uint8_t *payload, size_t len) {
    /* [version u16][total_size u32][sha256 32] */
    uint16_t version = (uint16_t)(payload[0] | (payload[1] << 8));
    uint32_t total = (uint32_t)payload[2] | ((uint32_t)payload[3] << 8) |
                     ((uint32_t)payload[4] << 16) | ((uint32_t)payload[5] << 24);
    (void)len;
    queue_ota_job(POD_BLE_CMD_OTA_BEGIN, total, version, payload + 6, nullptr, 0);
}
void hook_ota_write(uint32_t offset, const uint8_t *chunk, size_t len) {
    queue_ota_job(POD_BLE_CMD_OTA_WRITE, offset, (uint32_t)len, nullptr, chunk, len);
}
void hook_ota_stream(uint32_t offset, const uint8_t *chunk, size_t len) {
    queue_ota_job(POD_BLE_CMD_OTA_STREAM, offset, (uint32_t)len, nullptr, chunk, len);
}
void hook_ota_end(void) { queue_ota_job(POD_BLE_CMD_OTA_END, 0, 0, nullptr, nullptr, 0); }
void hook_ota_abort(void) { queue_ota_job(POD_BLE_CMD_OTA_ABORT, 0, 0, nullptr, nullptr, 0); }

/* ---- answers (data task) ---------------------------------------------------------- */
void serve_list(kp_tx_t *t) {
    kp_log_stats_t st;
    log_stats(&st);
    if (!st.mounted) {
        svc_emit_error(t, POD_BLE_CMD_LIST, POD_BLE_ERR_NO_LOG, 0, 0);
        return;
    }
    size_t n = log_list(g_list, KP_LOG_INDEX_CAP);
    uint8_t rec[POD_BLE_MAX_RECORD];
    for (size_t i = 0; i < n && t->ok; ++i) {
        const kp_log_seg_t &e = g_list[i];
        svc_tx_put(t, rec, pod_ble_put_seg(rec, sizeof rec, e.counter, e.segment, e.size,
                                           e.first_seq, e.last_seq, e.acked));
    }
    svc_tx_put(t, rec, pod_ble_put_listend(rec, sizeof rec, (uint16_t)n));
}

/* Streams [offset, size) of a sealed segment, then SEGEND with the CRC of the whole
 * file (bytes before offset are read for the CRC only, so a resumed READ verifies). */
void serve_read(kp_tx_t *t, uint32_t session, uint16_t segment, uint32_t offset) {
    uint32_t size = 0;
    int rc = log_read_open(session, segment, &size);
    if (rc != 0) {
        svc_emit_error(t, POD_BLE_CMD_READ, rc, session, segment);
        return;
    }
    if (offset > size) {
        log_read_close();
        svc_emit_error(t, POD_BLE_CMD_READ, POD_BLE_ERR_RANGE, session, segment);
        return;
    }
    uint8_t piece[POD_BLE_SEGDATA_MAX];
    uint8_t rec[POD_BLE_MAX_STORE_RECORD];
    uint32_t crc = 0, pos = 0;
    bool io_ok = true;
    while (pos < size && t->ok) {
        uint32_t want = size - pos;
        if (pos < offset && offset - pos < want) want = offset - pos; /* CRC-only part */
        if (want > POD_BLE_SEGDATA_MAX) want = POD_BLE_SEGDATA_MAX;
        if (log_read(pos, piece, want) != (int)want) {
            io_ok = false;
            break;
        }
        crc = pod_crc32_update(crc, piece, want);
        if (pos >= offset) svc_tx_put(t, rec, pod_ble_put_segdata(rec, sizeof rec, pos, piece, want));
        pos += want;
    }
    log_read_close();
    if (!io_ok) {
        svc_emit_error(t, POD_BLE_CMD_READ, POD_BLE_ERR_IO, session, segment);
        return;
    }
    svc_tx_put(t, rec, pod_ble_put_segend(rec, sizeof rec, session, segment, size, crc));
    Serial.printf("# READ %08lx_%04x from %lu: %s\n", (unsigned long)session, segment,
                  (unsigned long)offset, t->ok ? "sent" : "link lost");
}

void serve_getcal(kp_tx_t *t) {
    pod_cal_rec_t rec;
    setup_calibration(&rec);
    uint8_t out[POD_BLE_MAX_SETUP_RECORD];
    int n = pod_ble_put_cal_stored(out, sizeof out, &rec);
    if (n < 0) svc_emit_error(t, POD_BLE_CMD_GETCAL, POD_BLE_ERR_NOT_CALIBRATED, 0, 0);
    else svc_tx_put(t, out, n);
}

void serve_getinfo(kp_tx_t *t) {
    pod_info_t info;
    setup_info(&info, g_role.role, g_role.info_flags(), g_role.session_counter());
    uint8_t out[POD_BLE_MAX_SETUP_RECORD];
    svc_tx_put(t, out, pod_ble_put_info(out, sizeof out, &info));
}

void serve_provision(kp_tx_t *t) {
    int code = POD_BLE_ERR_RECORDING;
    uint16_t detail = 0;
    if (!g_role.busy_recording()) {
        code = setup_provision(g_prov_blob, sizeof g_prov_blob, g_role.role, &detail);
    }
    wipe_blob();
    g_prov_busy = false;
    if (code == 0) {
        svc_emit_ok(t, POD_BLE_CMD_PROVISION, 0, 0);
        if (g_role.provisioned) g_role.provisioned();
    } else {
        svc_emit_error(t, POD_BLE_CMD_PROVISION, code, 0, detail);
    }
}

/* Blocks the data task for the window (2..10 s); other jobs wait in the queue. */
void serve_cal(kp_tx_t *t, uint32_t seconds) {
    if (g_role.busy_recording()) {
        svc_emit_error(t, POD_BLE_CMD_CAL_STILL, POD_BLE_ERR_RECORDING, 0, 0);
        return;
    }
    if (!g_role.cal_ready() || !setup_cal_begin()) {
        svc_emit_error(t, POD_BLE_CMD_CAL_STILL, POD_BLE_ERR_NOT_READY, 0, 0);
        return;
    }
    Serial.printf("# CAL_STILL: %lu s, keep the pod still\n", (unsigned long)seconds);
    vTaskDelay(pdMS_TO_TICKS(seconds * 1000u + KP_TICK_MS));
    /* The shank closes BLE and logs as soon as the thigh records again: samples taken
     * then are not a still pose on a table, so nothing is stored. (The thigh refuses
     * START while calibrating, so this never fires there.) */
    if (g_role.busy_recording()) {
        setup_cal_abort();
        svc_emit_error(t, POD_BLE_CMD_CAL_STILL, POD_BLE_ERR_RECORDING, 0, 0);
        Serial.println("# CAL_STILL aborted: recording started");
        return;
    }
    uint32_t unix_s = g_role.cal_unix();
    pod_cal_result_t res;
    pod_cal_rec_t cur;
    bool stored = false;
    uint32_t min_n = seconds * (1000u / KP_TICK_MS) * 9u / 10u; /* tolerate 10 % lost reads */
    uint8_t st = setup_cal_finish(min_n, unix_s, &res, &cur, &stored);
    uint8_t out[POD_BLE_MAX_SETUP_RECORD];
    svc_tx_put(t, out, pod_ble_put_cal(out, sizeof out, &res, cur.version, stored ? cur.unix_s : 0));
    Serial.printf("# CAL_STILL: status %u, n %u, |a| %.1f, gyro std %.1f %.1f %.1f, accel std "
                  "%.1f %.1f %.1f -> %s v%u\n",
                  st, res.n, res.accel_norm, res.gyro_std[0], res.gyro_std[1], res.gyro_std[2],
                  res.accel_std[0], res.accel_std[1], res.accel_std[2],
                  stored ? "stored" : "not stored", cur.version);
    if (st != POD_CAL_OK) svc_emit_error(t, POD_BLE_CMD_CAL_STILL, POD_BLE_ERR_NOT_STILL, 0, st);
    else if (!stored) svc_emit_error(t, POD_BLE_CMD_CAL_STILL, POD_BLE_ERR_IO, 0, 0);
    else svc_emit_ok(t, POD_BLE_CMD_CAL_STILL, 0, cur.version);
}

/* ---- BLE OTA (data task) ------------------------------------------------------- */
/* Delayed restart after a successful OTA_END: the OK record goes out first (serve_job
 * flushes after this returns), then the pod reboots ~500 ms later and the link drops,
 * which the phone treats as success. */
void ota_reboot_task(void *arg) {
    (void)arg;
    vTaskDelay(pdMS_TO_TICKS(500));
    Serial.println("# OTA: restarting into the new firmware");
    esp_restart();
}

void ota_sha_start(void) {
    mbedtls_md_init(&g_ota.sha);
    const mbedtls_md_info_t *info = mbedtls_md_info_from_type(MBEDTLS_MD_SHA256);
    g_ota.sha_ready = info && mbedtls_md_setup(&g_ota.sha, info, 0) == 0 &&
                      mbedtls_md_starts(&g_ota.sha) == 0;
}

void ota_sha_clear(void) {
    if (g_ota.sha_ready) {
        mbedtls_md_free(&g_ota.sha);
        g_ota.sha_ready = false;
    }
}

/* Aborts the active transaction (if any) and clears the state. Data task only. */
void ota_txn_clear(bool abort_hw) {
    if (g_ota.active && abort_hw) esp_ota_abort(g_ota.handle);
    ota_sha_clear();
    g_ota.active = false;
    g_ota.handle = 0;
    g_ota.partition = nullptr;
    g_ota.partition_size = 0;
    g_ota.total_size = 0;
    g_ota.written = 0;
}

void serve_ota_begin(kp_tx_t *t, const kp_job_t *job) {
    uint32_t total = job->a;
    /* Thigh: refused while recording (the shank's busy flag is its logging/BLE-window
     * state, which is false whenever a BLE window is open to receive this). */
    if (g_role.busy_recording && g_role.busy_recording()) {
        svc_emit_error(t, POD_BLE_CMD_OTA_BEGIN, POD_BLE_ERR_RECORDING, 0, 0);
        return;
    }
    if (g_ota.active) {
        /* fw 1.1+: a new BEGIN replaces an unfinished transfer (phone app killed, link lost
         * for good). Only the phone that is bonded can get here. */
        Serial.printf("# OTA BEGIN: replacing an unfinished transfer at %lu B\n",
                      (unsigned long)g_ota.written);
        ota_txn_clear(true);
    }
    const esp_partition_t *part = esp_ota_get_next_update_partition(nullptr);
    if (!part) {
        svc_emit_error(t, POD_BLE_CMD_OTA_BEGIN, POD_BLE_ERR_IO, 0, 0);
        return;
    }
    if (total == 0 || total > part->size) {
        svc_emit_error(t, POD_BLE_CMD_OTA_BEGIN, POD_BLE_ERR_BAD_ARG, 0, POD_BLE_DETAIL_VALUE);
        return;
    }
    esp_ota_handle_t handle = 0;
    if (esp_ota_begin(part, total, &handle) != ESP_OK) {
        svc_emit_error(t, POD_BLE_CMD_OTA_BEGIN, POD_BLE_ERR_IO, 0, 0);
        return;
    }
    g_ota.active = true;
    g_ota.handle = handle;
    g_ota.partition = part;
    g_ota.partition_size = (uint32_t)part->size;
    g_ota.version = (uint16_t)job->b;
    g_ota.total_size = total;
    g_ota.written = 0;
    memcpy(g_ota.expected_sha, job->ota_sha, sizeof g_ota.expected_sha);
    ota_sha_start();
    if (!g_ota.sha_ready) { /* cannot verify at END: do not accept the image */
        ota_txn_clear(true);
        svc_emit_error(t, POD_BLE_CMD_OTA_BEGIN, POD_BLE_ERR_IO, 0, 0);
        return;
    }
    Serial.printf("# OTA BEGIN: v%u, %lu B -> partition %s (0x%lx, %lu B)\n", g_ota.version,
                  (unsigned long)total, part->label, (unsigned long)part->address,
                  (unsigned long)part->size);
    svc_emit_ok(t, POD_BLE_CMD_OTA_BEGIN, 0, 0);
}

/* OTA_WRITE answers OK/ERROR; OTA_STREAM (quiet) answers nothing and only logs: a lost or
 * misplaced stream chunk is reported by the phone's next checkpoint OTA_WRITE. */
void serve_ota_write(kp_tx_t *t, const kp_job_t *job) {
    const bool quiet = job->op == POD_BLE_CMD_OTA_STREAM;
    kp_tx_t sink;
    if (quiet) { /* collect the would-be answer and drop it */
        sink.len = 0;
        sink.ok = true;
        t = &sink;
    }
    uint32_t offset = job->a;
    uint32_t len = job->b;
    if (!g_ota.active) {
        svc_emit_error(t, POD_BLE_CMD_OTA_WRITE, POD_BLE_ERR_BAD_ARG, 0, POD_BLE_DETAIL_NO_TXN);
        return;
    }
    if (len == 0 || len > sizeof job->ota_chunk) { /* ble_link already bounded this */
        svc_emit_error(t, POD_BLE_CMD_OTA_WRITE, POD_BLE_ERR_BAD_ARG, g_ota.written,
                       POD_BLE_DETAIL_LENGTH);
        return;
    }
    if (offset < g_ota.written && offset + len <= g_ota.written) {
        svc_emit_ok(t, POD_BLE_CMD_OTA_WRITE, g_ota.written, 0); /* idempotent replay */
        return;
    }
    if (offset != g_ota.written) {
        svc_emit_error(t, POD_BLE_CMD_OTA_WRITE, POD_BLE_ERR_BAD_ARG, g_ota.written,
                       POD_BLE_DETAIL_VALUE);
        return;
    }
    if (offset + len > g_ota.total_size) {
        svc_emit_error(t, POD_BLE_CMD_OTA_WRITE, POD_BLE_ERR_BAD_ARG, g_ota.written,
                       POD_BLE_DETAIL_VALUE);
        return;
    }
    if (esp_ota_write(g_ota.handle, job->ota_chunk, len) != ESP_OK) {
        uint32_t at = g_ota.written;
        ota_txn_clear(true); /* flash error: the partial image is unusable */
        svc_emit_error(t, POD_BLE_CMD_OTA_WRITE, POD_BLE_ERR_IO, at, 0);
        return;
    }
    if (g_ota.sha_ready) mbedtls_md_update(&g_ota.sha, job->ota_chunk, len);
    g_ota.written += len;
    svc_emit_ok(t, POD_BLE_CMD_OTA_WRITE, g_ota.written, 0);
}

void serve_ota_end(kp_tx_t *t) {
    if (!g_ota.active) {
        svc_emit_error(t, POD_BLE_CMD_OTA_END, POD_BLE_ERR_BAD_ARG, 0, POD_BLE_DETAIL_NO_TXN);
        return;
    }
    uint32_t written = g_ota.written;
    uint32_t total = g_ota.total_size;
    uint8_t digest[32];
    bool hash_ok = false;
    if (g_ota.sha_ready && written == total) {
        hash_ok = mbedtls_md_finish(&g_ota.sha, digest) == 0 &&
                  memcmp(digest, g_ota.expected_sha, sizeof digest) == 0;
    }
    ota_sha_clear();
    if (!hash_ok) {
        ota_txn_clear(true);
        Serial.printf("# OTA END: reject (written %lu of %lu, sha %s)\n", (unsigned long)written,
                      (unsigned long)total, written == total ? "mismatch" : "size");
        svc_emit_error(t, POD_BLE_CMD_OTA_END, POD_BLE_ERR_BAD_ARG, written, POD_BLE_DETAIL_VALUE);
        return;
    }
    const esp_partition_t *part = g_ota.partition;
    esp_ota_handle_t handle = g_ota.handle;
    g_ota.active = false; /* esp_ota_end consumes the handle either way */
    g_ota.handle = 0;
    if (esp_ota_end(handle) != ESP_OK || !part ||
        esp_ota_set_boot_partition(part) != ESP_OK) {
        ota_txn_clear(false);
        svc_emit_error(t, POD_BLE_CMD_OTA_END, POD_BLE_ERR_BAD_ARG, written, POD_BLE_DETAIL_VALUE);
        return;
    }
    ota_txn_clear(false);
    Serial.printf("# OTA END: %lu B verified, boot partition %s set\n", (unsigned long)written,
                  part->label);
    svc_emit_ok(t, POD_BLE_CMD_OTA_END, written, 0);
    if (xTaskCreate(ota_reboot_task, "ota_reboot", 2048, nullptr, 2, nullptr) != pdPASS) {
        Serial.println("# OTA: reboot task failed, restarting now");
        esp_restart();
    }
}

void serve_ota_abort(kp_tx_t *t) {
    uint32_t written = g_ota.active ? g_ota.written : 0;
    if (g_ota.active) Serial.printf("# OTA ABORT at %lu B\n", (unsigned long)written);
    ota_txn_clear(true);
    svc_emit_ok(t, POD_BLE_CMD_OTA_ABORT, written, 0);
}

void serve_job(const kp_job_t &job) {
    kp_tx_t tx;
    svc_tx_init(&tx);
    int rc;
    if (job.err) {
        svc_emit_error(&tx, job.op, job.err, 0, job.segment);
        svc_tx_flush(&tx);
        return;
    }
    /* Setup mode needs no gate here: CAL_STILL finds no sampler (NOT_READY) and the log
     * opcodes still serve whatever is on flash. A Wi-Fi sync owns the log and the radio. */
    bool log_op = job.op == POD_BLE_CMD_LIST || job.op == POD_BLE_CMD_READ ||
                  job.op == POD_BLE_CMD_ACK || job.op == POD_BLE_CMD_DELETE;
    if ((log_op || job.op == POD_BLE_CMD_PROVISION || job.op == POD_BLE_CMD_CAL_STILL) &&
        g_role.busy_sync && g_role.busy_sync()) {
        if (job.op == POD_BLE_CMD_PROVISION) {
            wipe_blob();
            g_prov_busy = false;
        }
        svc_emit_error(&tx, job.op, POD_BLE_ERR_NOT_READY, job.a, job.segment);
        svc_tx_flush(&tx);
        return;
    }
    if (log_op && !log_sync_lock(30000)) {
        svc_emit_error(&tx, job.op, POD_BLE_ERR_NOT_READY, job.a, job.segment);
        svc_tx_flush(&tx);
        return;
    }
    switch (job.op) {
    case POD_BLE_CMD_LIST:
        serve_list(&tx);
        break;
    case POD_BLE_CMD_READ:
        serve_read(&tx, job.a, job.segment, job.b);
        break;
    case POD_BLE_CMD_ACK:
        rc = log_ack(job.a, job.segment);
        if (rc == 0) svc_emit_ok(&tx, job.op, job.a, job.segment);
        else svc_emit_error(&tx, job.op, rc, job.a, job.segment);
        break;
    case POD_BLE_CMD_DELETE:
        rc = log_delete(job.a, job.segment);
        if (rc == 0) svc_emit_ok(&tx, job.op, job.a, job.segment);
        else svc_emit_error(&tx, job.op, rc, job.a, job.segment);
        break;
    case POD_BLE_CMD_GETINFO:
        serve_getinfo(&tx);
        break;
    case POD_BLE_CMD_GETCAL:
        serve_getcal(&tx);
        break;
    case POD_BLE_CMD_PROVISION:
        serve_provision(&tx);
        break;
    case POD_BLE_CMD_CAL_STILL:
        serve_cal(&tx, job.a);
        break;
    case POD_BLE_CMD_OTA_BEGIN:
        serve_ota_begin(&tx, &job);
        break;
    case POD_BLE_CMD_OTA_WRITE:
    case POD_BLE_CMD_OTA_STREAM:
        serve_ota_write(&tx, &job);
        break;
    case POD_BLE_CMD_OTA_END:
        serve_ota_end(&tx);
        break;
    case POD_BLE_CMD_OTA_ABORT:
        serve_ota_abort(&tx);
        break;
    default:
        if (g_role.serve_role) g_role.serve_role(&tx, &job);
        break;
    }
    if (log_op) log_sync_unlock();
    svc_tx_flush(&tx);
}

/* Sends the immediate answers older than ticket `before` (all of them when all is true). */
void flush_replies(uint32_t before, bool all) {
    kp_tx_t tx;
    bool any = false;
    for (;;) {
        pod_rq_item_t it;
        portENTER_CRITICAL(&g_rq_mux);
        int got = pod_rq_pop_before(&g_rq, before, all ? 1 : 0, &it);
        portEXIT_CRITICAL(&g_rq_mux);
        if (!got) break;
        if (!any) svc_tx_init(&tx);
        any = true;
        uint8_t rec[POD_BLE_MAX_RECORD];
        svc_tx_put(&tx, rec, pod_rq_put_record(rec, sizeof rec, &it));
        if (it.code) {
            Serial.printf("# BLE opcode 0x%02x: error %u (detail %u)\n", it.op, it.code,
                          it.segment);
        }
    }
    if (any) svc_tx_flush(&tx);
}

/* Jobs and immediate answers leave in ticket (arrival) order. A notification wakes the task
 * for an immediate answer while the queue is empty. */
void data_task(void *arg) {
    (void)arg;
    kp_job_t job;
    for (;;) {
        if (xQueuePeek(g_q, &job, 0) == pdTRUE) {
            flush_replies(job.ticket, false);
            if (xQueueReceive(g_q, &job, 0) != pdTRUE) continue;
            g_busy = true;
            serve_job(job);
            g_busy = false;
            continue;
        }
        flush_replies(0, true);
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    }
}

uint32_t next_ticket(void) {
    portENTER_CRITICAL(&g_rq_mux);
    uint32_t t = g_ticket++;
    portEXIT_CRITICAL(&g_rq_mux);
    return t;
}

void wake_task(void) {
    if (g_task) xTaskNotifyGive(g_task);
}
}  // namespace

bool svc_begin(const kp_svc_role_t *role) {
    if (!role || g_q) return false;
    g_role = *role;
    pod_rq_init(&g_rq);
    g_q = xQueueCreate(JOB_QUEUE_LEN, sizeof(kp_job_t));
    if (!g_q) return false;
    return xTaskCreatePinnedToCore(data_task, "ble_stream", 6144, nullptr, 2, &g_task, 0) == pdPASS;
}

void svc_fill_hooks(kp_ble_hooks_t *h) {
    h->log_list = hook_log_list;
    h->log_read = hook_log_read;
    h->log_ack = hook_log_ack;
    h->log_delete = hook_log_delete;
    h->time = hook_time;
    h->getinfo = hook_getinfo;
    h->provision = hook_provision;
    h->cal_still = hook_cal_still;
    h->bad_length = hook_bad_length;
    h->unsupported = hook_unsupported;
    h->getcal = hook_getcal;
    h->clear_bonds = hook_clear_bonds;
    h->ota_begin = hook_ota_begin;
    h->ota_write = hook_ota_write;
    h->ota_stream = hook_ota_stream;
    h->ota_end = hook_ota_end;
    h->ota_abort = hook_ota_abort;
}

bool svc_reply(uint8_t op, uint8_t code, uint32_t session, uint16_t segment) {
    pod_rq_item_t it = {0, op, code, segment, session};
    portENTER_CRITICAL(&g_rq_mux);
    it.ticket = g_ticket++;
    int ok = pod_rq_push(&g_rq, &it);
    portEXIT_CRITICAL(&g_rq_mux);
    if (!ok) Serial.printf("# BLE opcode 0x%02x: answer lost (reply ring full)\n", op);
    wake_task();
    return ok != 0;
}

bool svc_reply_room(void) {
    portENTER_CRITICAL(&g_rq_mux);
    bool room = pod_rq_space(&g_rq) > 0;
    portEXIT_CRITICAL(&g_rq_mux);
    return room;
}

bool svc_job_room(void) { return g_q && uxQueueSpacesAvailable(g_q) > 0 && svc_reply_room(); }

bool svc_queue(uint8_t op, uint32_t a, uint16_t segment, uint32_t b, uint8_t err) {
    if (err) return svc_reply(op, err, 0, segment);
    kp_job_t job = {op, 0, segment, a, b, next_ticket()};
    if (!g_q || xQueueSend(g_q, &job, 0) != pdTRUE) {
        Serial.printf("# BLE opcode 0x%02x rejected: data task queue full\n", op);
        if (op < KP_JOB_INTERNAL) svc_reply(op, POD_BLE_ERR_QUEUE_FULL, 0, 0);
        return false;
    }
    wake_task();
    return true;
}

bool svc_busy(void) { return g_busy; }

void svc_tx_init(kp_tx_t *t) {
    t->len = 0;
    t->ok = true;
}

void svc_tx_flush(kp_tx_t *t) {
    if (t->len > 0 && t->ok && !ble_send(t->buf, t->len)) t->ok = false;
    t->len = 0;
}

void svc_tx_put(kp_tx_t *t, const uint8_t *rec, int n) {
    if (!t->ok || n <= 0) return;
    if (t->len + (uint32_t)n > KP_SVC_TX_CAP) svc_tx_flush(t);
    if (!t->ok) return;
    memcpy(t->buf + t->len, rec, (size_t)n);
    t->len += (uint32_t)n;
}

void svc_emit_error(kp_tx_t *t, uint8_t op, int code, uint32_t session, uint16_t segment) {
    uint8_t rec[POD_BLE_MAX_RECORD];
    svc_tx_put(t, rec, pod_ble_put_error(rec, sizeof rec, op, (uint8_t)code, session, segment));
    Serial.printf("# BLE opcode 0x%02x: error %d (%08lx_%04x)\n", op, code,
                  (unsigned long)session, segment);
}

void svc_emit_ok(kp_tx_t *t, uint8_t op, uint32_t session, uint16_t segment) {
    uint8_t rec[POD_BLE_MAX_RECORD];
    svc_tx_put(t, rec, pod_ble_put_ok(rec, sizeof rec, op, session, segment));
}

void svc_emit_event(kp_tx_t *t, uint32_t seq, uint8_t exercise) {
    uint8_t rec[POD_BLE_MAX_RECORD];
    svc_tx_put(t, rec, pod_ble_put_event(rec, sizeof rec, seq, exercise));
}
