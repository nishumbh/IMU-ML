/* Flash log of this pod's own 6 channels (both envs). LittleFS on the "log" partition.
 *
 * Files are segments (format: pod_core.h, "flash log segments"):
 *   /s/<session counter 8 hex>_<segment 4 hex>.kpl   (.kpa once the phone acked it)
 * A segment is sealed (closed for good) on log_seal(), when it reaches about 32 KB, when
 * a new segment begins, and implicitly by a power cut: every file left on flash at
 * mount is sealed. Only sealed segments are listed and served over BLE.
 *
 * Threads: log_push, log_begin_segment and log_seal only touch RAM under a spinlock and
 * never block or touch flash, so the 50 Hz sampler and the radio callbacks may call
 * them (also while holding their own spinlock). A writer task (priority KP_LOG_TASK_PRIO,
 * below the sampler and BLE) drains the row ring, rounds (accel >> 3, gyro >> 1, round
 * half up), encodes 50-row codec v2 chunks and appends them. The list/read/ack/delete
 * calls are for one task at a time (the thigh's BLE data task).
 */
#ifndef KP_LOG_STORE_H
#define KP_LOG_STORE_H

#include <stddef.h>
#include <stdint.h>

#include "pod_core.h"

#define KP_LOG_SEGMENT_BYTES 32768u /* seal once a segment reaches this size */
#define KP_LOG_MIN_FREE_SEGMENTS 2u /* rotate when free space is below this many segments */
#define KP_LOG_RING_ROWS 384u       /* about 7.7 s of rows while flash is busy */
#define KP_LOG_INDEX_CAP 192u       /* segment files tracked (rotation keeps it below) */
/* LittleFS sync every N chunks (1 s each). Each sync commits the file's partial last
 * block, and the next append copies that block into a newly erased one (LittleFS CTZ
 * append), so a sync every second costs about one 4 KB erase per second, and every erase
 * stalls the C3's cache (sampler, Wi-Fi, BLE). 5 s cuts that by 5x. Cost: a power cut
 * (the normal end of a session) loses up to ~6 s (5 synced chunks + the open one); STOP
 * seals with no loss. */
#define KP_LOG_FLUSH_CHUNKS 5u
#define KP_LOG_IDLE_FLUSH_MS 2000u  /* write a partial chunk after this long without rows */
#define KP_LOG_TASK_PRIO 3

typedef struct {
    bool mounted;
    bool open;               /* a segment is being written */
    uint32_t stored_bytes;   /* bytes in all segment files */
    uint32_t free_bytes;     /* free space (estimate between scans) */
    uint16_t unsynced;       /* segments not acked (the open one included) */
    uint16_t segments;
    uint32_t overwritten;    /* unacked segments deleted by rotation (persistent, NVS) */
    uint32_t drops;          /* rows dropped because the ring was full, this boot */
    uint32_t write_errors;
    /* Writer task timing this boot (wall time, so preemption by higher-priority tasks is
     * included: an upper bound of the flash stall). */
    uint32_t write_max_us;   /* longest chunk write (File::write) */
    uint32_t sync_max_us;    /* longest flush + fsync */
    uint32_t fs_max_us;      /* longest open/create, close, remove (rotation) */
} kp_log_stats_t;

typedef struct {
    uint32_t counter;
    uint16_t segment;
    uint32_t size;
    uint32_t first_seq;
    uint32_t last_seq;
    uint8_t acked;
} kp_log_seg_t;

/* Mounts LittleFS on "log" (formats it, with a log line, if the mount fails) and scans
 * /s to rebuild the segment index. Torn tails are cut from the served size; files
 * without a valid header or any chunk are deleted. Call once in setup(). */
bool log_mount(void);

/* Highest session counter found in the file names at mount (0 if none). */
uint32_t log_max_counter(void);

/* Starts the writer task. role is POD_SEG_ROLE_THIGH or POD_SEG_ROLE_SHANK. */
bool log_start(uint8_t role);

/* Rows pushed after this go to a new segment of this session (exercise 0xFF unknown). */
void log_begin_segment(const uint8_t session[POD_SESSION_LEN], uint8_t exercise);

/* Stops logging: the open segment is sealed once its queued rows are written. */
void log_seal(void);

/* True between log_begin_segment and log_seal. */
bool log_active(void);

/* Queues one row: raw ax,ay,az,gx,gy,gz counts as read (no rounding yet). Never blocks.
 * Returns false when not logging or the ring is full (counted; the next stored row gets
 * POD_FLAG_LOG_DROP). */
bool log_push(uint32_t seq, uint32_t t_ms, uint8_t flags, const int16_t raw[6]);

/* (session counter, t_ms, unix time) anchor for the next segment header of that session. */
void log_set_time_anchor(uint32_t counter, uint32_t t_ms, uint32_t unix_s, uint16_t unix_ms);

/* Calibration record copied into every NEW segment header (metadata; rows stay raw). */
void log_set_calibration(const pod_cal_rec_t *rec);

void log_stats(kp_log_stats_t *out);

/* ---- phone sync (one caller task) ---------------------------------------------- */
/* Copies up to cap sealed segments, oldest first. Returns the count. */
size_t log_list(kp_log_seg_t *out, size_t cap);
/* Opens a sealed segment for reading and protects it from rotation. Returns 0 and the
 * served size, or a POD_BLE_ERR_* code. */
int log_read_open(uint32_t counter, uint16_t segment, uint32_t *size);
/* Reads up to n bytes at offset of the segment opened above. Returns bytes read or -1. */
int log_read(uint32_t offset, uint8_t *buf, size_t n);
void log_read_close(void);
/* Marks a sealed segment as synced (rename .kpl -> .kpa). 0 or POD_BLE_ERR_*. */
int log_ack(uint32_t counter, uint16_t segment);
/* Deletes an acked segment. 0 or POD_BLE_ERR_* (NOT_ACKED if the phone never acked it). */
int log_delete(uint32_t counter, uint16_t segment);

/* The phone-sync calls above (list, read_open..read_close, ack, delete) are for one task at
 * a time. Two tasks use them on the thigh: the BLE data task and, during a Wi-Fi sync, the
 * HTTP server task. Each holds this lock around one whole operation (a READ from open to
 * close). False on timeout. */
bool log_sync_lock(uint32_t timeout_ms);
void log_sync_unlock(void);

/* A segment is still open or being sealed (log_seal is asynchronous). Blocks briefly on the
 * index lock; loop/task context only. */
bool log_has_open_segment(void);

#endif /* KP_LOG_STORE_H */
