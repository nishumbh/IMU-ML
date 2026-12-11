/* Setup work shared by both roles (thigh and shank):
 * GETINFO, PROVISION and CAL_STILL, without any BLE code. The caller owns the transport:
 * it calls these from a task that may block (never the NimBLE host task or a timer
 * callback, except setup_cal_feed), and sends the records they produce.
 *
 * Calibration is METADATA. The raw counts on flash and in the live stream are never
 * corrected; the record goes into NVS ("kpstate"/"cal") and every new segment header.
 */
#ifndef KP_POD_SETUP_H
#define KP_POD_SETUP_H

#include <stddef.h>
#include <stdint.h>

#include "pod_core.h"

/* Loads the stored calibration at boot and hands it to the log writer (segment headers). */
void setup_begin(void);

/* This pod's Wi-Fi STA MAC: the ESP-NOW address the pairing blob must carry. */
void setup_own_mac(uint8_t out[6]);

/* Current calibration (version 0 = none). */
void setup_calibration(pod_cal_rec_t *out);

/* Fills an INFO record body. flags: POD_INFO_* the caller knows (provisioned, recording);
 * CALIBRATED and PENDING are added here. */
void setup_info(pod_info_t *out, uint8_t role, uint8_t flags, uint32_t session_counter);

/* Validates a PROVISION blob (without the opcode) against the flashed role and this pod's
 * MAC, stores it in NVS "kpod" (role, channel, pmk, lmk, peer_mac) and wipes every copy.
 * The caller must refuse it while recording. Applied at the next boot (ESP-NOW keys are
 * never swapped live). Returns 0, or a POD_BLE_ERR_* code with *detail = -POD_PROV_ERR_*.
 * Never prints the keys. */
int setup_provision(const uint8_t *blob, size_t len, uint8_t role, uint16_t *detail);

/* True once a PROVISION was stored this boot (reboot to apply). */
bool setup_provision_pending(void);

/* Calibration window. setup_cal_begin starts accumulating; the sampler calls
 * setup_cal_feed with every raw sample it reads (any context, spinlock only);
 * setup_cal_finish stops, checks stillness and, when still, stores a new record
 * (version + 1, unix_s as given) and updates the log writer. Returns the POD_CAL_*
 * status; *res is the full result, *rec the record now in force. */
bool setup_cal_begin(void);
void setup_cal_feed(const int16_t raw[6]);
bool setup_cal_active(void);
/* Stops a window without storing anything (the shank started logging meanwhile). */
void setup_cal_abort(void);
uint8_t setup_cal_finish(uint32_t min_samples, uint32_t unix_s, pod_cal_result_t *res,
                         pod_cal_rec_t *rec, bool *stored);

#endif /* KP_POD_SETUP_H */
