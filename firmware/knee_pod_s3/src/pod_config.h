/* Provisioned settings, read from NVS namespace "kpod". See firmware/knee_pod_s3/README.md. */
#ifndef KP_POD_CONFIG_H
#define KP_POD_CONFIG_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "pod_core.h"
#include "pod_wsync.h"

#define KP_NVS_NAMESPACE "kpod"

enum kp_role { KP_ROLE_NONE = 0, KP_ROLE_THIGH = 1, KP_ROLE_SHANK = 2 };

typedef struct {
    uint8_t role;        /* must match the env the board was flashed with */
    uint8_t channel;     /* Wi-Fi channel 1..13, same on both pods */
    uint8_t pmk[16];     /* ESP-NOW primary key (both) */
    uint8_t lmk[16];     /* ESP-NOW local key for the one peer (both) */
    uint8_t peer_mac[6]; /* thigh: shank MAC; shank: thigh MAC */
    bool has_pmk, has_lmk, has_peer, has_channel;
} kp_config_t;

/* Loads and validates what the role needs. Returns false and prints the missing key.
 * The SD-era keys (aes_key, salt, dev_id) are no longer read; tools/provision.py may
 * still send them and the device accepts and ignores them. */
bool kp_config_load(kp_config_t *cfg, uint8_t expected_role);

/* Reads serial bytes without blocking and runs complete lines as KPOD commands.
 * Call from loop(). Writes are refused while a session is recording. */
void kp_provision_poll(void);

/* Set by the thigh while a session is open; provisioning writes (set, erase) are
 * refused then. status, show-passkey and stop always work. */
extern volatile bool kp_session_active;

/* Called by `KPOD stop` (thigh: stops recording so provisioning can change). */
void kp_set_stop_hook(void (*fn)(void));

/* Called by `KPOD status` after the NVS summary: each role prints its timing counters. */
void kp_set_status_hook(void (*fn)(void));

/* Stores a validated pairing blob in "kpod": role, channel, pmk, lmk and peer_mac (the
 * other pod's MAC). Clears "kpstate"/"acc_sess" like `KPOD set peer_mac`. Used by the BLE
 * PROVISION opcode (both roles). Applied at the next boot. Never prints the keys. */
bool kp_config_store(const pod_prov_t *p);

/* ---- persistent pod state (NVS namespace "kpstate") --------------------------------
 * Kept apart from "kpod" so `KPOD erase` does not reset it:
 *   sess      u32  thigh: last session counter used (one per boot)
 *   ex        u32  thigh: last exercise selected over BLE (auto-start uses it)
 *   anchor    blob thigh: last TIME anchor (counter u32, t_ms u32, unix u32, ms u16)
 *   acc_sess  8 B  shank: the last session accepted from the thigh (counter floor);
 *                  cleared by `KPOD set peer_mac` (a new thigh starts again from 1)
 *   log_ovw   u32  both: unsynced segments deleted by rotation
 *   cal       19 B both: still-pose calibration (pod_cal_rec_put; version 0 = none) */
#define KP_STATE_NAMESPACE "kpstate"
uint32_t kp_state_get_u32(const char *key, uint32_t def);
bool kp_state_put_u32(const char *key, uint32_t v);
bool kp_state_get_blob(const char *key, void *out, size_t n);
bool kp_state_put_blob(const char *key, const void *in, size_t n);
bool kp_state_remove(const char *key);
bool kp_cal_load(pod_cal_rec_t *out);
bool kp_cal_store(const pod_cal_rec_t *rec);

/* ---- Wi-Fi sync credentials (thigh, NVS namespace "kpwifi") -------------------------
 *   ssid  blob 1..32 B   pass  blob 0..64 B   key  blob 32 B (sync key)
 * Written by BLE WIFI_SET, removed by WIFI_CLEAR and by `KPOD erase` (which clears "kpod"
 * and "kpwifi"). Plaintext NVS unless flash encryption is enabled. Never printed. */
#define KP_WIFI_NAMESPACE "kpwifi"
bool kp_wifi_store(const pod_ws_creds_t *c);
/* Loads all three; false if any is missing or malformed. The caller wipes *c after use. */
bool kp_wifi_load(pod_ws_creds_t *c);
bool kp_wifi_clear(void);
bool kp_wifi_present(void);

#endif /* KP_POD_CONFIG_H */
