/* BLE request service shared by both pods: the job queue, the data task and the answers
 * to the opcodes both roles serve the same way (LIST, READ, ACK, DELETE, GETINFO,
 * PROVISION, CAL_STILL, GETCAL, CLEAR_BONDS, OTA_BEGIN/WRITE/END/ABORT, bad lengths,
 * not_supported). The role code
 * supplies a few callbacks (kp_svc_role_t) and serves its own queued opcodes (thigh: STREAM,
 * TIME, MARK; shank: TIME) from serve_role, in the same data task. Opcodes answered at once
 * (START, STOP, EXERCISE, SHANK_SYNC, CLEAR_BONDS, refusals, queue_full) use svc_reply; both
 * paths keep the write order (tickets, pod_rq_* in pod_core).
 *
 * Threads: the kp_ble_hooks_t filled by svc_fill_hooks run in the NimBLE host task and
 * only check, copy and queue. Every answer, flash access and ble_send happens in the data
 * task (svc_begin), which may block.
 */
#ifndef KP_POD_SERVICE_H
#define KP_POD_SERVICE_H

#include <stddef.h>
#include <stdint.h>

#include "ble_link.h"
#include "pod_core.h"

#define KP_SVC_TX_CAP 512u
/* Job ops at or above this are not BLE opcodes (role-internal events, e.g. WIFI records). */
#define KP_JOB_INTERNAL 0xF0u

/* Work for the data task (answers on the data characteristic). */
typedef struct {
    uint8_t op;       /* POD_BLE_CMD_* */
    uint8_t err;      /* nonzero: answer ERROR(op, err) with segment = detail */
    uint16_t segment; /* segment | ERROR detail */
    uint32_t a;       /* STREAM start seq | session counter | TIME unix s | CAL s | MARK seq |
                         OTA_BEGIN total_size | OTA_WRITE offset */
    uint32_t b;       /* READ offset | TIME ms | MARK kind | OTA_BEGIN version | OTA_WRITE len */
    uint32_t ticket;  /* arrival order (set by svc_queue); answers keep this order */
    /* OTA payloads (copied in the NimBLE task, consumed in the data task). ota_sha: the
     * expected SHA-256 from OTA_BEGIN. ota_chunk: the OTA_WRITE/STREAM chunk (1..POD_OTA_CHUNK_MAX
     * B, ota_len bytes used). Zero for other opcodes. */
    uint8_t ota_sha[32];
    uint8_t ota_chunk[POD_OTA_CHUNK_MAX];
} kp_job_t;

/* Records batched into notifications. ok goes false once a send fails (link lost). */
typedef struct {
    uint8_t buf[KP_SVC_TX_CAP];
    uint32_t len;
    bool ok;
} kp_tx_t;

typedef struct {
    uint8_t role; /* POD_SEG_ROLE_THIGH or POD_SEG_ROLE_SHANK (GETINFO, PROVISION) */
    /* PROVISION and CAL_STILL are refused while this is true (thigh: recording; shank:
     * logging, or its BLE window closing). Checked again after the CAL window. */
    bool (*busy_recording)(void);
    uint8_t (*info_flags)(void);     /* POD_INFO_PROVISIONED | POD_INFO_RECORDING */
    uint32_t (*session_counter)(void);
    bool (*cal_ready)(void);         /* sampler running and IMU ok */
    uint32_t (*cal_unix)(void);      /* unix time now from a TIME anchor, else 0 */
    /* Opcodes the shared code does not answer (STREAM, TIME, MARK, SHANK_SYNC, WIFI_*), and
     * role-internal jobs (op >= KP_JOB_INTERNAL). */
    void (*serve_role)(kp_tx_t *t, const kp_job_t *job);
    /* A PROVISION was stored (data task). May be NULL. */
    void (*provisioned)(void);
    /* Thigh: a Wi-Fi sync is running. LIST, READ, ACK, DELETE, PROVISION and CAL_STILL then
     * answer ERROR not_ready (the HTTP server owns the log). NULL on the shank. */
    bool (*busy_sync)(void);
} kp_svc_role_t;

/* Creates the queue and the data task. Call once, before ble_begin. */
bool svc_begin(const kp_svc_role_t *role);

/* Sets the shared hooks: log_list, log_read, log_ack, log_delete, time (queued for
 * serve_role), getinfo, provision, cal_still, bad_length, unsupported. The role adds the
 * rest (start, stop, exercise, stream, mark, shank_sync); NULL ones get not_supported. */
void svc_fill_hooks(kp_ble_hooks_t *h);

/* Queues a job from any task (non-blocking). err nonzero: no job, the answer is ERROR(op, err,
 * session 0, segment = detail) through the reply ring. When the queue is full the answer is
 * ERROR queue_full (BLE opcodes only) and false is returned: the caller must undo anything
 * it did for the job. */
bool svc_queue(uint8_t op, uint32_t a, uint16_t segment, uint32_t b, uint8_t err);

/* Answers a control write at once with OK (code 0) or ERROR(code), in arrival order with the
 * queued jobs (pod_rq_*). NimBLE task. False (log line) if the reply ring is full. */
bool svc_reply(uint8_t op, uint8_t code, uint32_t session, uint16_t segment);
/* Room for one immediate answer / one job. Hooks that change state check this BEFORE they act,
 * so a command that cannot be answered (or queued) is not run either. Only the NimBLE task
 * adds BLE answers and jobs, so the room cannot vanish between the check and the push. */
bool svc_reply_room(void);
bool svc_job_room(void);

/* The data task is serving a job. */
bool svc_busy(void);

/* Record helpers for serve_role (data task only). */
void svc_tx_init(kp_tx_t *t);
void svc_tx_put(kp_tx_t *t, const uint8_t *rec, int n);
void svc_tx_flush(kp_tx_t *t);
void svc_emit_error(kp_tx_t *t, uint8_t op, int code, uint32_t session, uint16_t segment);
void svc_emit_ok(kp_tx_t *t, uint8_t op, uint32_t session, uint16_t segment);
void svc_emit_event(kp_tx_t *t, uint32_t seq, uint8_t exercise);

#endif /* KP_POD_SERVICE_H */
