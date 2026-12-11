/* THIGH only: Wi-Fi sync of the flash log (README "Wi-Fi sync"). Pure parts (MAC check,
 * sealing, routes, state machine) are in lib/pod_core (pod_wsync.h), host-tested.
 *
 * Threads:
 *   NimBLE task   wifi_hook_set/clear/sync, wifi_sync_abort: copy, set flags, queue jobs.
 *   data task     wifi_serve_job: WIFI_SET / WIFI_CLEAR (NVS) and the WIFI records.
 *   loop()        wifi_sync_poll: the state machine and every radio change (ESP-NOW off,
 *                 STA, mDNS, HTTP, teardown, ESP-NOW back). Never blocks for long.
 *   httpd task    the HTTP handlers (auth check, log reads, sealed answers).
 * Nothing here runs in the 50 Hz sampler or the radio callbacks.
 */
#ifndef KP_WIFI_SYNC_H
#define KP_WIFI_SYNC_H

#include <stddef.h>
#include <stdint.h>

#include "pod_service.h"

typedef struct {
    /* Stop recording (seal), set ENTER_SYNC for the shank. Returns whether it was recording. */
    bool (*pause)(void);
    /* The sync ended (ESP-NOW is back). start: START again (new segment, same session). */
    void (*resume)(bool start);
    bool (*recording)(void);
    uint8_t (*info_flags)(void);
    uint32_t (*session_counter)(void);
} kp_wifi_hooks_t;

/* setup(): remembers the hooks and whether credentials are stored. */
void wifi_sync_begin(const kp_wifi_hooks_t *hooks);

/* BLE hooks (NimBLE task). */
void wifi_hook_set(const uint8_t *blob, size_t len);
void wifi_hook_clear(void);
void wifi_hook_sync(void);

/* BLE STOP, `KPOD stop` or battery critical during a sync: tear down, do not resume. */
void wifi_sync_abort(void);

/* From WIFI_SYNC accepted until the teardown is complete. */
bool wifi_sync_active(void);
bool wifi_creds_present(void);
/* Status byte 47 (pod_ws_status_byte). */
uint8_t wifi_status_byte(void);

/* loop() */
void wifi_sync_poll(void);

/* Data task: WIFI_SET, WIFI_CLEAR, WIFI_SYNC answers and KP_JOB_WIFI_EVENT records. Returns
 * false if the job is not a Wi-Fi one. */
#define KP_JOB_WIFI_EVENT KP_JOB_INTERNAL
bool wifi_serve_job(kp_tx_t *t, const kp_job_t *job);

#endif /* KP_WIFI_SYNC_H */
