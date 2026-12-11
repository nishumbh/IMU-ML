/* Flash log. See log_store.h. */
#include "log_store.h"

#include <Arduino.h>
#include <FS.h>
#include <LittleFS.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>
#include <string.h>
#include <unistd.h>

#include "pod_config.h"

namespace {
constexpr const char *PARTITION = "log";
constexpr const char *BASE_PATH = "/littlefs";
constexpr const char *DIR = "/s";
constexpr const char *KEY_OVERWRITTEN = "log_ovw";

/* ---- producer side: RAM only, under s_mux ------------------------------------ */
struct ring_item_t {
    uint32_t seq;
    uint32_t t_ms;
    int16_t raw[6];
    uint8_t flags;
    uint8_t pad;
    uint16_t epoch;
};

struct seg_desc_t {
    uint8_t session[POD_SESSION_LEN];
    uint8_t exercise;
};

constexpr uint32_t DESC_SLOTS = 8; /* epochs in flight at once; begins are rare */

portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
ring_item_t s_ring[KP_LOG_RING_ROWS]; /* guarded by s_mux */
uint32_t s_head = 0, s_tail = 0, s_count = 0;
uint16_t s_epoch = 0;                 /* bumped by log_begin_segment */
seg_desc_t s_desc[DESC_SLOTS];
bool s_active = false;
bool s_drop_pending = false;
uint32_t s_drops = 0;
uint32_t s_seal_req = 0;   /* bumped by log_seal */
uint16_t s_seal_epoch = 0; /* the epoch that log_seal closed */
struct {
    uint32_t counter, t_ms, unix_s;
    uint16_t unix_ms;
    bool valid;
} s_anchor = {0, 0, 0, 0, false};
pod_cal_rec_t s_cal = {0, {0, 0, 0}, {0, 0, 0}, 0}; /* guarded by s_mux */

/* Timing of the writer task's flash calls (writer task writes, others read). */
volatile uint32_t s_write_max_us = 0;
volatile uint32_t s_sync_max_us = 0;
volatile uint32_t s_fs_max_us = 0;

inline void note_max(volatile uint32_t &slot, uint32_t t0) {
    uint32_t d = (uint32_t)micros() - t0;
    if (d > slot) slot = d;
}

/* ---- index: guarded by s_idx_lock ----------------------------------------------- */
struct seg_entry_t {
    uint32_t counter;
    uint16_t segment;
    uint8_t acked;
    uint8_t sealed;
    uint8_t reading;
    uint32_t size; /* bytes served: header + whole valid frames */
    uint32_t first_seq;
    uint32_t last_seq;
};

SemaphoreHandle_t s_idx_lock = nullptr;
seg_entry_t s_idx[KP_LOG_INDEX_CAP];
uint32_t s_idx_n = 0;
bool s_mounted = false;
uint32_t s_max_counter = 0;
uint32_t s_overwritten = 0;
uint32_t s_write_errors = 0;
uint32_t s_total_bytes = 0;
uint32_t s_free_at_scan = 0;  /* free bytes when last measured */
uint32_t s_open_at_scan = 0;  /* open segment size at that moment */
uint8_t s_role = 0;

/* ---- writer task state (writer task only) --------------------------------------- */
File s_file;
bool s_open = false;
uint16_t s_open_epoch = 0;
seg_entry_t *s_open_entry = nullptr; /* points into s_idx while open */
uint32_t s_open_size = 0;
bool s_open_dirty = false; /* a partial write left bytes past s_open_size: truncate at seal */
pod_row_t s_chunk[POD_CHUNK_MAX_ROWS];
uint32_t s_chunk_n = 0;
uint32_t s_chunks_unsynced = 0;
uint32_t s_last_row_ms = 0;
uint8_t s_enc[POD_SEG_FRAME_PREFIX + POD_CHUNK_MAX_BYTES];
pod_row_t s_scan_rows[POD_CHUNK_MAX_ROWS];
const pod_chunk_fmt_t LOG_FMT = {POD_LOG_CHANNELS, POD_LOG_ACCEL_SHIFT, POD_LOG_GYRO_SHIFT};

/* ---- reader state (sync task only) ------------------------------------------------ */
File s_rfile;

void lock_idx(void) { xSemaphoreTake(s_idx_lock, portMAX_DELAY); }
void unlock_idx(void) { xSemaphoreGive(s_idx_lock); }

void seg_path(char *out, size_t cap, const seg_entry_t &e) {
    pod_seg_name(out, cap, e.counter, e.segment, e.acked);
}

seg_entry_t *find_locked(uint32_t counter, uint16_t segment) {
    for (uint32_t i = 0; i < s_idx_n; ++i) {
        if (s_idx[i].counter == counter && s_idx[i].segment == segment) return &s_idx[i];
    }
    return nullptr;
}

/* Removes entry i, keeping the order. The open entry pointer is fixed up. */
void remove_locked(uint32_t i) {
    seg_entry_t *open_before = s_open_entry;
    for (uint32_t j = i + 1; j < s_idx_n; ++j) s_idx[j - 1] = s_idx[j];
    s_idx_n--;
    if (open_before && open_before > &s_idx[i]) s_open_entry = open_before - 1;
}

uint32_t measure_free(void) {
    size_t total = LittleFS.totalBytes();
    size_t used = LittleFS.usedBytes();
    return total > used ? (uint32_t)(total - used) : 0;
}

/* Walks one file: header, then frames. A frame that does not check is skipped up to the next
 * offset where a whole frame checks (pod_seg_resync, the same rule as the phone's reader),
 * and logged as a gap; those bytes stay in the file and in the served size. Bytes after the
 * last frame that checks (a torn tail: power cut during a write) are cut off the file, so
 * the file, its served size and its SEGEND CRC agree. Returns the served size (0 = delete). */
uint32_t scan_file(const char *path, uint32_t *first_seq, uint32_t *last_seq) {
    File f = LittleFS.open(path, "r");
    if (!f) return 0;
    uint8_t head[POD_SEG_HEADER_SIZE];
    pod_seg_header_t h;
    if (f.read(head, sizeof head) != sizeof head ||
        pod_seg_header_get(head, sizeof head, &h) != 0) {
        f.close();
        return 0;
    }
    const pod_chunk_fmt_t fmt = {h.n_ch, h.accel_shift, h.gyro_shift};
    uint32_t file_size = (uint32_t)f.size();
    uint32_t pos = POD_SEG_HEADER_SIZE;
    uint32_t good_end = POD_SEG_HEADER_SIZE; /* end of the last frame that checked */
    uint32_t gap_bytes = 0, gaps = 0;
    bool any = false;
    *first_seq = h.first_seq;
    *last_seq = h.first_seq;
    while (pos + POD_SEG_FRAME_PREFIX <= file_size) {
        /* Fast path: the frame its length prefix announces. */
        int n = 0, r = 0;
        if (!f.seek(pos) || f.read(s_enc, POD_SEG_FRAME_PREFIX) != POD_SEG_FRAME_PREFIX) break;
        uint32_t k = (uint32_t)s_enc[0] | ((uint32_t)s_enc[1] << 8);
        if (k <= POD_CHUNK_MAX_BYTES && pos + POD_SEG_FRAME_PREFIX + k <= file_size) {
            if (f.read(s_enc + POD_SEG_FRAME_PREFIX, k) != k) break;
            r = pod_seg_frame_check(s_enc, POD_SEG_FRAME_PREFIX + k, &fmt, s_scan_rows, &n);
        }
        if (r > 0) {
            if (!any) *first_seq = s_scan_rows[0].seq;
            *last_seq = s_scan_rows[n - 1].seq;
            any = true;
            pos += (uint32_t)r;
            good_end = pos;
            continue;
        }
        /* Not a frame here: search a window for the next offset where one checks. */
        uint32_t want = file_size - pos;
        if (want > sizeof s_enc) want = sizeof s_enc;
        if (!f.seek(pos) || f.read(s_enc, want) != want) break;
        bool final = pos + want == file_size;
        size_t q = pod_seg_resync(s_enc, want, 1, final ? 1 : 0, &fmt, s_scan_rows);
        if (q >= want && final) break; /* nothing checks before the end: torn tail */
        if (q >= want) q = want - (POD_SEG_FRAME_PREFIX - 1); /* keep the last byte as a start */
        gaps++;
        gap_bytes += (uint32_t)q;
        pos += (uint32_t)q;
    }
    f.close();
    if (gaps && good_end > POD_SEG_HEADER_SIZE) {
        Serial.printf("# log: %s: skipped %lu bad bytes in %lu places (readers report gaps)\n",
                      path, (unsigned long)gap_bytes, (unsigned long)gaps);
    }
    if (good_end < file_size) {
        char full[48];
        snprintf(full, sizeof full, "%s%s", BASE_PATH, path);
        bool cut = any && truncate(full, (off_t)good_end) == 0;
        Serial.printf("# log: %s has a torn tail: %s to %lu of %lu bytes\n", path,
                      cut ? "truncated" : "serving", (unsigned long)good_end,
                      (unsigned long)file_size);
    }
    return any ? good_end : 0;
}

/* Returns true when more unusable files remain than one pass could delete. */
bool scan_dir(void) {
    File dir = LittleFS.open(DIR);
    if (!dir || !dir.isDirectory()) return false;
    bool more = false;
    char doomed[8][POD_SEG_NAME_MAX];
    uint32_t n_doomed = 0;
    for (File f = dir.openNextFile(); f; f = dir.openNextFile()) {
        char name[32];
        strncpy(name, f.name(), sizeof name - 1);
        name[sizeof name - 1] = 0;
        f.close();
        seg_entry_t e;
        memset(&e, 0, sizeof e);
        int acked = 0;
        if (pod_seg_parse_name(name, &e.counter, &e.segment, &acked) != 0) continue;
        e.acked = (uint8_t)acked;
        e.sealed = 1; /* nothing is open at boot: every leftover file is sealed */
        char path[POD_SEG_NAME_MAX];
        seg_path(path, sizeof path, e);
        if (e.counter > s_max_counter) s_max_counter = e.counter;
        e.size = scan_file(path, &e.first_seq, &e.last_seq);
        if (e.size == 0 || s_idx_n >= KP_LOG_INDEX_CAP) {
            if (n_doomed < 8) {
                memcpy(doomed[n_doomed++], path, sizeof path);
            } else {
                more = true;
            }
            continue;
        }
        /* insertion sort by (counter, segment): the index stays oldest first */
        uint32_t i = s_idx_n;
        while (i > 0 && (s_idx[i - 1].counter > e.counter ||
                         (s_idx[i - 1].counter == e.counter && s_idx[i - 1].segment > e.segment))) {
            s_idx[i] = s_idx[i - 1];
            --i;
        }
        s_idx[i] = e;
        s_idx_n++;
    }
    dir.close();
    for (uint32_t i = 0; i < n_doomed; ++i) {
        Serial.printf("# log: removing unusable %s\n", doomed[i]);
        LittleFS.remove(doomed[i]);
    }
    return more;
}

/* Deletes rotation victims until there is room for KP_LOG_MIN_FREE_SEGMENTS segments
 * and an index slot. Writer task only. */
void ensure_space(void) {
    uint32_t free_b = measure_free();
    for (int guard = 0; guard < 64; ++guard) {
        lock_idx();
        bool room = free_b >= KP_LOG_MIN_FREE_SEGMENTS * KP_LOG_SEGMENT_BYTES &&
                    s_idx_n < KP_LOG_INDEX_CAP;
        if (room) {
            unlock_idx();
            break;
        }
        static pod_seg_info_t info[KP_LOG_INDEX_CAP]; /* writer task only; keeps the stack small */
        for (uint32_t i = 0; i < s_idx_n; ++i) {
            info[i].counter = s_idx[i].counter;
            info[i].segment = s_idx[i].segment;
            info[i].acked = s_idx[i].acked;
            info[i].locked = (!s_idx[i].sealed || s_idx[i].reading) ? 1 : 0;
        }
        int unsynced = 0;
        int v = pod_seg_pick_victim(info, s_idx_n, &unsynced);
        if (v < 0) {
            unlock_idx();
            Serial.println("# log: flash full and nothing can be deleted");
            break;
        }
        char path[POD_SEG_NAME_MAX];
        seg_path(path, sizeof path, s_idx[v]);
        uint32_t t0 = (uint32_t)micros();
        bool ok = LittleFS.remove(path);
        note_max(s_fs_max_us, t0);
        if (ok || !LittleFS.exists(path)) remove_locked((uint32_t)v);
        unlock_idx();
        if (unsynced) {
            s_overwritten++;
            kp_state_put_u32(KEY_OVERWRITTEN, s_overwritten);
        }
        Serial.printf("# log: rotation deleted %s%s\n", path,
                      unsynced ? " (NOT synced: overwritten unsynced)" : "");
        if (!ok) break;
        free_b = measure_free();
    }
    s_free_at_scan = free_b;
    s_open_at_scan = 0;
}

void flush_file(bool force) {
    if (!s_open) return;
    if (force || s_chunks_unsynced >= KP_LOG_FLUSH_CHUNKS) {
        uint32_t t0 = (uint32_t)micros();
        s_file.flush(); /* fflush + fsync (Arduino VFS) */
        note_max(s_sync_max_us, t0);
        s_chunks_unsynced = 0;
    }
}

void seal_open(const char *why);

void write_chunk(void) {
    if (!s_open || s_chunk_n == 0) return;
    int k = pod_chunk_encode(s_chunk, s_chunk_n, &LOG_FMT, s_enc + POD_SEG_FRAME_PREFIX,
                             sizeof s_enc - POD_SEG_FRAME_PREFIX);
    uint32_t last_seq = s_chunk[s_chunk_n - 1].seq;
    s_chunk_n = 0;
    if (k <= 0) {
        s_write_errors++;
        return;
    }
    s_enc[0] = (uint8_t)k;
    s_enc[1] = (uint8_t)((uint32_t)k >> 8);
    size_t want = POD_SEG_FRAME_PREFIX + (size_t)k;
    uint32_t t0 = (uint32_t)micros();
    size_t wrote = s_file.write(s_enc, want);
    note_max(s_write_max_us, t0);
    if (wrote != want) {
        /* The served size stays at the last whole frame. Go back there, so the next frame
         * overwrites the partial one instead of leaving a bad frame inside the segment; the
         * bytes it does not cover are cut at seal (and by the mount scan after a power cut). */
        s_write_errors++;
        s_open_dirty = true;
        bool back = s_file.seek(s_open_size);
        Serial.printf("# log: write failed (%u of %u bytes)%s\n", (unsigned)wrote,
                      (unsigned)want, back ? "" : ", seek back failed: sealing");
        if (!back) seal_open("write error");
        return;
    }
    s_open_size += (uint32_t)want;
    s_chunks_unsynced++;
    flush_file(false);
    lock_idx();
    if (s_open_entry) {
        s_open_entry->size = s_open_size;
        s_open_entry->last_seq = last_seq;
    }
    unlock_idx();
}

void seal_open(const char *why) {
    if (!s_open) return;
    write_chunk();
    flush_file(true);
    uint32_t t0 = (uint32_t)micros();
    s_file.close();
    note_max(s_fs_max_us, t0);
    if (s_open_dirty && s_open_entry) {
        char path[POD_SEG_NAME_MAX], full[48];
        seg_path(path, sizeof path, *s_open_entry);
        snprintf(full, sizeof full, "%s%s", BASE_PATH, path);
        if (truncate(full, (off_t)s_open_size) != 0) Serial.printf("# log: truncate %s failed\n", path);
    }
    s_open_dirty = false;
    uint32_t counter = 0, size = 0;
    uint16_t seg = 0;
    lock_idx();
    if (s_open_entry) {
        s_open_entry->sealed = 1;
        counter = s_open_entry->counter;
        seg = s_open_entry->segment;
        size = s_open_entry->size;
        /* A header with no chunk is useless: drop it. */
        if (size <= POD_SEG_HEADER_SIZE) {
            char path[POD_SEG_NAME_MAX];
            seg_path(path, sizeof path, *s_open_entry);
            LittleFS.remove(path);
            remove_locked((uint32_t)(s_open_entry - s_idx));
        }
    }
    s_open_entry = nullptr;
    unlock_idx();
    s_open = false;
    Serial.printf("# log: sealed %08lx_%04x (%lu B, %s)\n", (unsigned long)counter, seg,
                  (unsigned long)size, why);
}

bool open_segment(const ring_item_t &it) {
    seg_desc_t d;
    pod_seg_header_t h;
    pod_seg_header_defaults(&h);
    portENTER_CRITICAL(&s_mux);
    d = s_desc[it.epoch % DESC_SLOTS];
    uint32_t counter = pod_session_counter(d.session);
    if (s_anchor.valid && s_anchor.counter == counter) {
        h.time_unix_s = s_anchor.unix_s;
        h.time_unix_ms = s_anchor.unix_ms;
        h.time_t_ms = s_anchor.t_ms;
    }
    pod_cal_to_header(&s_cal, &h);
    portEXIT_CRITICAL(&s_mux);

    ensure_space();

    lock_idx();
    if (s_idx_n >= KP_LOG_INDEX_CAP) {
        unlock_idx();
        return false;
    }
    /* Next segment index of this session: one above every file on flash. */
    int32_t max_seg = -1;
    for (uint32_t i = 0; i < s_idx_n; ++i) {
        if (s_idx[i].counter == counter && (int32_t)s_idx[i].segment > max_seg) {
            max_seg = s_idx[i].segment;
        }
    }
    unlock_idx();
    if (max_seg >= 0xFFFF) return false;
    seg_entry_t e;
    memset(&e, 0, sizeof e);
    e.counter = counter;
    e.segment = (uint16_t)(max_seg + 1);
    e.size = POD_SEG_HEADER_SIZE;
    e.first_seq = it.seq;
    e.last_seq = it.seq;

    h.role = s_role;
    memcpy(h.session, d.session, POD_SESSION_LEN);
    h.segment = e.segment;
    h.exercise = d.exercise;
    h.first_seq = it.seq;
    h.first_t_ms = it.t_ms;
    uint8_t head[POD_SEG_HEADER_SIZE];
    pod_seg_header_put(head, sizeof head, &h);

    char path[POD_SEG_NAME_MAX];
    seg_path(path, sizeof path, e);
    uint32_t t0 = (uint32_t)micros();
    s_file = LittleFS.open(path, "w");
    note_max(s_fs_max_us, t0);
    if (!s_file || s_file.write(head, sizeof head) != sizeof head) {
        if (s_file) s_file.close();
        s_write_errors++;
        Serial.printf("# log: cannot create %s\n", path);
        return false;
    }
    lock_idx();
    s_idx[s_idx_n] = e; /* newest: appended keeps the index ordered */
    s_open_entry = &s_idx[s_idx_n];
    s_idx_n++;
    unlock_idx();
    s_open = true;
    s_open_dirty = false;
    s_open_epoch = it.epoch;
    s_open_size = POD_SEG_HEADER_SIZE;
    s_chunk_n = 0;
    s_chunks_unsynced = 1; /* the header counts as one: synced with the 4th chunk */
    if (counter > s_max_counter) s_max_counter = counter;
    Serial.printf("# log: segment %s from seq %lu\n", path, (unsigned long)it.seq);
    return true;
}

void handle_row(const ring_item_t &it) {
    if (s_open && it.epoch != s_open_epoch) seal_open("new segment");
    if (!s_open && !open_segment(it)) {
        s_write_errors++;
        return;
    }
    pod_row_t &r = s_chunk[s_chunk_n++];
    memset(&r, 0, sizeof r);
    r.seq = it.seq;
    r.t_ms = it.t_ms;
    r.flags = it.flags;
    for (unsigned c = 0; c < POD_LOG_CHANNELS; ++c) {
        r.raw[c] = pod_round_shift(it.raw[c], pod_chunk_shift(&LOG_FMT, c));
    }
    if (s_chunk_n == POD_CHUNK_MAX_ROWS) {
        write_chunk();
        if (s_open_size >= KP_LOG_SEGMENT_BYTES) seal_open("size limit");
    }
}

bool ring_pop(ring_item_t *out) {
    bool got = false;
    portENTER_CRITICAL(&s_mux);
    if (s_count > 0) {
        *out = s_ring[s_tail];
        s_tail = (s_tail + 1) % KP_LOG_RING_ROWS;
        s_count--;
        got = true;
    }
    portEXIT_CRITICAL(&s_mux);
    return got;
}

void writer_task(void *arg) {
    (void)arg;
    uint32_t seen_seal = 0;
    for (;;) {
        /* Snapshot the seal request BEFORE draining: every row of the sealed epoch was
         * queued before log_seal, so it is written before the segment closes. */
        uint32_t seal_req;
        uint16_t seal_epoch;
        portENTER_CRITICAL(&s_mux);
        seal_req = s_seal_req;
        seal_epoch = s_seal_epoch;
        portEXIT_CRITICAL(&s_mux);

        ring_item_t it;
        int budget = 100; /* yield now and then even under a backlog */
        bool any = false;
        while (budget-- > 0 && ring_pop(&it)) {
            handle_row(it);
            any = true;
        }
        uint32_t now = millis();
        if (any) s_last_row_ms = now;
        if (seal_req != seen_seal) {
            seen_seal = seal_req;
            if (s_open && s_open_epoch == seal_epoch) seal_open("stop");
        }
        if (s_open && s_chunk_n > 0 && now - s_last_row_ms >= KP_LOG_IDLE_FLUSH_MS) {
            write_chunk(); /* rows stopped (link loss on the shank): make them durable */
            flush_file(true);
        }
        if (budget <= 0) {
            taskYIELD();
        } else {
            vTaskDelay(pdMS_TO_TICKS(100));
        }
    }
}
}  // namespace

bool log_mount(void) {
    if (!s_idx_lock) s_idx_lock = xSemaphoreCreateMutex();
    if (!s_idx_lock) return false;
    s_overwritten = kp_state_get_u32(KEY_OVERWRITTEN, 0);
    if (!LittleFS.begin(false, BASE_PATH, 4, PARTITION)) {
        Serial.println("# log: LittleFS mount failed, formatting the log partition");
        if (!LittleFS.begin(true, BASE_PATH, 4, PARTITION)) {
            Serial.println("# log: format failed: no flash log this boot");
            return false;
        }
    }
    if (!LittleFS.exists(DIR)) LittleFS.mkdir(DIR);
    s_total_bytes = (uint32_t)LittleFS.totalBytes();
    uint32_t t0 = millis();
    for (int pass = 0; pass < 32; ++pass) { /* rescan until every unusable file is gone */
        s_idx_n = 0;
        if (!scan_dir()) break;
    }
    s_free_at_scan = measure_free();
    s_mounted = true;
    uint32_t stored = 0;
    for (uint32_t i = 0; i < s_idx_n; ++i) stored += s_idx[i].size;
    Serial.printf("# log: %lu segments, %lu B stored, %lu B free of %lu (scan %lu ms)\n",
                  (unsigned long)s_idx_n, (unsigned long)stored, (unsigned long)s_free_at_scan,
                  (unsigned long)s_total_bytes, (unsigned long)(millis() - t0));
    return true;
}

uint32_t log_max_counter(void) { return s_max_counter; }

bool log_start(uint8_t role) {
    if (!s_mounted) return false;
    s_role = role;
    /* Below the esp_timer sampler (22) and the BLE host; above loop() (1). */
    return xTaskCreate(writer_task, "log_wr", 4096, nullptr, KP_LOG_TASK_PRIO, nullptr) == pdPASS;
}

void log_begin_segment(const uint8_t session[POD_SESSION_LEN], uint8_t exercise) {
    portENTER_CRITICAL(&s_mux);
    s_epoch++;
    seg_desc_t &d = s_desc[s_epoch % DESC_SLOTS];
    memcpy(d.session, session, POD_SESSION_LEN);
    d.exercise = exercise;
    s_active = s_mounted;
    portEXIT_CRITICAL(&s_mux);
}

void log_seal(void) {
    portENTER_CRITICAL(&s_mux);
    s_active = false;
    s_seal_epoch = s_epoch;
    s_seal_req++;
    portEXIT_CRITICAL(&s_mux);
}

bool log_active(void) {
    portENTER_CRITICAL(&s_mux);
    bool a = s_active;
    portEXIT_CRITICAL(&s_mux);
    return a;
}

bool log_push(uint32_t seq, uint32_t t_ms, uint8_t flags, const int16_t raw[6]) {
    bool ok = false;
    portENTER_CRITICAL(&s_mux);
    if (s_active) {
        if (s_count == KP_LOG_RING_ROWS) {
            s_drops++;
            s_drop_pending = true;
        } else {
            ring_item_t &it = s_ring[s_head];
            it.seq = seq;
            it.t_ms = t_ms;
            memcpy(it.raw, raw, sizeof it.raw);
            it.flags = (uint8_t)(flags | (s_drop_pending ? POD_FLAG_LOG_DROP : 0));
            it.pad = 0;
            it.epoch = s_epoch;
            s_drop_pending = false;
            s_head = (s_head + 1) % KP_LOG_RING_ROWS;
            s_count++;
            ok = true;
        }
    }
    portEXIT_CRITICAL(&s_mux);
    return ok;
}

void log_set_time_anchor(uint32_t counter, uint32_t t_ms, uint32_t unix_s, uint16_t unix_ms) {
    portENTER_CRITICAL(&s_mux);
    s_anchor.counter = counter;
    s_anchor.t_ms = t_ms;
    s_anchor.unix_s = unix_s;
    s_anchor.unix_ms = unix_ms;
    s_anchor.valid = true;
    portEXIT_CRITICAL(&s_mux);
}

void log_set_calibration(const pod_cal_rec_t *rec) {
    portENTER_CRITICAL(&s_mux);
    s_cal = *rec;
    portEXIT_CRITICAL(&s_mux);
}

void log_stats(kp_log_stats_t *out) {
    memset(out, 0, sizeof *out);
    out->mounted = s_mounted;
    out->write_max_us = s_write_max_us;
    out->sync_max_us = s_sync_max_us;
    out->fs_max_us = s_fs_max_us;
    out->overwritten = s_overwritten;
    out->write_errors = s_write_errors;
    portENTER_CRITICAL(&s_mux);
    out->drops = s_drops;
    portEXIT_CRITICAL(&s_mux);
    if (!s_mounted) return;
    if (xSemaphoreTake(s_idx_lock, pdMS_TO_TICKS(20)) != pdTRUE) return;
    uint32_t open_size = 0;
    for (uint32_t i = 0; i < s_idx_n; ++i) {
        out->stored_bytes += s_idx[i].size;
        if (!s_idx[i].acked) out->unsynced++;
        if (!s_idx[i].sealed) {
            out->open = true;
            open_size = s_idx[i].size;
        }
    }
    out->segments = (uint16_t)s_idx_n;
    uint32_t grown = open_size > s_open_at_scan ? open_size - s_open_at_scan : 0;
    out->free_bytes = s_free_at_scan > grown ? s_free_at_scan - grown : 0;
    unlock_idx();
}

size_t log_list(kp_log_seg_t *out, size_t cap) {
    if (!s_mounted) return 0;
    size_t n = 0;
    lock_idx();
    for (uint32_t i = 0; i < s_idx_n && n < cap; ++i) {
        const seg_entry_t &e = s_idx[i];
        if (!e.sealed) continue;
        out[n].counter = e.counter;
        out[n].segment = e.segment;
        out[n].size = e.size;
        out[n].first_seq = e.first_seq;
        out[n].last_seq = e.last_seq;
        out[n].acked = e.acked;
        n++;
    }
    unlock_idx();
    return n;
}

int log_read_open(uint32_t counter, uint16_t segment, uint32_t *size) {
    if (!s_mounted) return POD_BLE_ERR_NO_LOG;
    log_read_close();
    char path[POD_SEG_NAME_MAX];
    lock_idx();
    seg_entry_t *e = find_locked(counter, segment);
    if (!e) {
        unlock_idx();
        return POD_BLE_ERR_NOT_FOUND;
    }
    if (!e->sealed) {
        unlock_idx();
        return POD_BLE_ERR_NOT_SEALED; /* the open segment is never read from flash */
    }
    e->reading = 1; /* rotation leaves it alone until log_read_close */
    *size = e->size;
    seg_path(path, sizeof path, *e);
    unlock_idx();
    s_rfile = LittleFS.open(path, "r");
    if (!s_rfile) {
        log_read_close();
        return POD_BLE_ERR_IO;
    }
    return 0;
}

int log_read(uint32_t offset, uint8_t *buf, size_t n) {
    if (!s_rfile) return -1;
    if ((uint32_t)s_rfile.position() != offset && !s_rfile.seek(offset)) return -1;
    return (int)s_rfile.read(buf, n);
}

void log_read_close(void) {
    if (s_rfile) s_rfile.close();
    lock_idx();
    /* The entry may have moved (rotation shifts the index), so clear by flag. */
    for (uint32_t i = 0; i < s_idx_n; ++i) s_idx[i].reading = 0;
    unlock_idx();
}

int log_ack(uint32_t counter, uint16_t segment) {
    if (!s_mounted) return POD_BLE_ERR_NO_LOG;
    lock_idx();
    seg_entry_t *e = find_locked(counter, segment);
    int rc = 0;
    if (!e) {
        rc = POD_BLE_ERR_NOT_FOUND;
    } else if (!e->sealed) {
        rc = POD_BLE_ERR_NOT_SEALED;
    } else if (!e->acked) {
        char from[POD_SEG_NAME_MAX], to[POD_SEG_NAME_MAX];
        pod_seg_name(from, sizeof from, counter, segment, 0);
        pod_seg_name(to, sizeof to, counter, segment, 1);
        /* LittleFS rename is atomic: after a power cut the file has one name or the other. */
        if (LittleFS.rename(from, to)) {
            e->acked = 1;
        } else {
            rc = POD_BLE_ERR_IO;
        }
    }
    unlock_idx();
    return rc;
}

int log_delete(uint32_t counter, uint16_t segment) {
    if (!s_mounted) return POD_BLE_ERR_NO_LOG;
    lock_idx();
    seg_entry_t *e = find_locked(counter, segment);
    int rc = 0;
    if (!e) {
        rc = POD_BLE_ERR_NOT_FOUND;
    } else if (!e->acked) {
        rc = POD_BLE_ERR_NOT_ACKED;
    } else {
        char path[POD_SEG_NAME_MAX];
        seg_path(path, sizeof path, *e);
        if (LittleFS.remove(path)) {
            remove_locked((uint32_t)(e - s_idx));
        } else {
            rc = POD_BLE_ERR_IO;
        }
    }
    unlock_idx();
    if (rc == 0) {
        uint32_t f = measure_free();
        lock_idx();
        s_free_at_scan = f;
        s_open_at_scan = 0;
        for (uint32_t i = 0; i < s_idx_n; ++i) {
            if (!s_idx[i].sealed) s_open_at_scan = s_idx[i].size;
        }
        unlock_idx();
    }
    return rc;
}

/* ---- phone-sync serialisation (BLE data task and the Wi-Fi sync HTTP task) ---------- */
namespace {
SemaphoreHandle_t s_sync_lock = nullptr;
portMUX_TYPE s_sync_lock_mux = portMUX_INITIALIZER_UNLOCKED;
}  // namespace

bool log_sync_lock(uint32_t timeout_ms) {
    if (!s_sync_lock) {
        SemaphoreHandle_t m = xSemaphoreCreateMutex();
        if (!m) return false;
        portENTER_CRITICAL(&s_sync_lock_mux);
        if (!s_sync_lock) {
            s_sync_lock = m;
            m = nullptr;
        }
        portEXIT_CRITICAL(&s_sync_lock_mux);
        if (m) vSemaphoreDelete(m);
    }
    return xSemaphoreTake(s_sync_lock, pdMS_TO_TICKS(timeout_ms)) == pdTRUE;
}

void log_sync_unlock(void) {
    if (s_sync_lock) xSemaphoreGive(s_sync_lock);
}

bool log_has_open_segment(void) {
    if (!s_mounted || !s_idx_lock) return false;
    lock_idx();
    bool open = false;
    for (uint32_t i = 0; i < s_idx_n; ++i) {
        if (!s_idx[i].sealed) open = true;
    }
    unlock_idx();
    return open || log_active();
}
