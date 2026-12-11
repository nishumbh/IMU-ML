/* BLE for both pods. NimBLE-Arduino peripheral with one custom GATT service, the same
 * on the thigh ("KneePod-T<mac4>") and the shank ("KneePod-S<mac4>"). Every access
 * requires an encrypted, authenticated (passkey) link: the characteristic values by their
 * READ_AUTHEN / WRITE_AUTHEN flags, the notify subscriptions (CCCD descriptors, read and
 * write) by ble_gatts_set_clt_cfg_perm_flags (encrypted + authenticated) before the server
 * starts, so a subscribe on an unpaired link gets an ATT insufficient authentication or
 * encryption error. Nothing is notified before the link is authenticated (g_secure), and an
 * unauthenticated link is disconnected. NimBLE is started once at boot; afterwards only advertising and the
 * link are switched (ble_poll), never the stack. The shank keeps BLE off while it logs.
 *
 * GATT (all UUIDs are project-specific and fixed):
 *   service  7b1d0000-6e7e-4c2b-9a51-6b6e65000000
 *   control  7b1d0001-6e7e-4c2b-9a51-6b6e65000000  write (with response), auth required,
 *            up to POD_BLE_CONTROL_MAX (237) bytes (PROVISION is 48: long write or MTU >= 51;
 *            WIFI_SET is up to 131: long write or MTU >= 134)
 *   status   7b1d0002-6e7e-4c2b-9a51-6b6e65000000  read + notify, auth required, 80 B (v3)
 *   data     7b1d0003-6e7e-4c2b-9a51-6b6e65000000  notify only, record stream
 * Frame formats: pod_core.h (POD_BLE_*, POD_STATUS_*), tech/iot/tools/ble_share.py.
 */
#ifndef KP_BLE_LINK_H
#define KP_BLE_LINK_H

#include <stddef.h>
#include <stdint.h>

#define KP_BLE_SERVICE_UUID "7b1d0000-6e7e-4c2b-9a51-6b6e65000000"
#define KP_BLE_CONTROL_UUID "7b1d0001-6e7e-4c2b-9a51-6b6e65000000"
#define KP_BLE_STATUS_UUID "7b1d0002-6e7e-4c2b-9a51-6b6e65000000"
#define KP_BLE_DATA_UUID "7b1d0003-6e7e-4c2b-9a51-6b6e65000000"

/* Called from the NimBLE host task on control writes. Keep them short. */
typedef struct {
    void (*start)(void);
    void (*stop)(void);
    void (*set_exercise)(uint8_t code);
    void (*stream)(uint32_t start_seq);
    /* Flash log opcodes 0x10..0x14 (lengths already checked). The hooks only queue
     * the work; the answers go out from the thigh's data task. */
    void (*log_list)(void);
    void (*log_read)(uint32_t session, uint16_t segment, uint32_t offset);
    void (*log_ack)(uint32_t session, uint16_t segment);
    void (*log_delete)(uint32_t session, uint16_t segment);
    void (*time)(uint32_t unix_s, uint16_t unix_ms);
    /* Setup opcodes 0x20..0x23. Lengths are checked here; a wrong length calls bad_length.
     * provision gets the 47-byte blob (no opcode); the buffer is wiped after the call, so
     * the hook must copy it. */
    void (*getinfo)(void);
    void (*provision)(const uint8_t *blob, size_t len);
    void (*cal_still)(uint8_t seconds);
    void (*mark)(uint8_t kind);
    void (*shank_sync)(void); /* 0x24, thigh only */
    /* 0x25..0x27, thigh only (Wi-Fi sync). wifi_set gets the write without the opcode
     * (length already within 35..130, exact layout checked by the hook); the buffer is wiped
     * after the call, so the hook must copy it. Never log it: password and sync key. */
    void (*wifi_set)(const uint8_t *blob, size_t len);
    void (*wifi_clear)(void);
    void (*wifi_sync)(void);
    void (*getcal)(void);      /* 0x28, both pods */
    void (*clear_bonds)(void); /* 0x29, both pods */
    /* BLE OTA opcodes 0x2A..0x2D, both pods. ota_begin gets the 38-byte payload after the
     * opcode (version u16, total_size u32, sha256 32 B); ota_write gets offset u32 and the
     * chunk (1..POD_OTA_CHUNK_MAX B); ota_end / ota_abort take no payload. The buffer is wiped after the
     * call, so hooks must copy what they need. */
    void (*ota_begin)(const uint8_t *payload, size_t len);
    void (*ota_write)(uint32_t offset, const uint8_t *chunk, size_t len);
    /* 0x2E OTA_STREAM (fw 1.1+): like ota_write, never answered. */
    void (*ota_stream)(uint32_t offset, const uint8_t *chunk, size_t len);
    void (*ota_end)(void);
    void (*ota_abort)(void);
    /* A known opcode with a wrong length (every opcode): answer ERROR bad_arg, detail 1. */
    void (*bad_length)(uint8_t opcode, size_t len);
    /* A known opcode whose hook is NULL (not served by this role), or an unknown opcode:
     * answer ERROR not_supported. */
    void (*unsupported)(uint8_t opcode);
    /* The live central disconnected (NimBLE task; set a flag only). */
    void (*disconnected)(void);
} kp_ble_hooks_t;

/* Starts the stack and the GATT service, named "KneePod-<role_letter><mac4>" ('T' or
 * 'S'). Advertises at once only if advertise is true (else ble_poll(true) starts it).
 * Loads or creates the 6-digit pairing passkey (NVS "kpod"/"ble_pk") and prints it while
 * no central is bonded. Call once. */
bool ble_begin(const kp_ble_hooks_t *hooks, char role_letter, bool advertise);

/* Call often from a task (never a Wi-Fi or timer callback). allowed: advertise whenever
 * no central is connected (this also restarts advertising after a disconnect).
 * !allowed: stop advertising and disconnect the central (once per link). */
void ble_poll(bool allowed);

/* Not advertising and no link (also no refused second link pending). */
bool ble_radio_idle(void);

/* Stores the status value and notifies the secure central if it is subscribed. */
void ble_publish_status(const uint8_t *buf, size_t len);

/* CLEAR_BONDS: every bond is deleted (by ble_poll) once the current link is down, and the
 * passkey is printed again. False (nothing scheduled) unless the link is authenticated. */
bool ble_clear_bonds_after_disconnect(void);

/* True only for an encrypted, passkey-authenticated link. */
bool ble_connected(void);

/* Sends bytes on the data characteristic, cut to the negotiated MTU. Blocks (in the
 * caller's task, never the NimBLE task) while the stack is busy. False when the
 * link drops or the stack stays busy for about 2 s. */
bool ble_send(const uint8_t *buf, size_t len);

#endif /* KP_BLE_LINK_H */
