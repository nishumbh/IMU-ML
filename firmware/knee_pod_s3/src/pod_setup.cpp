/* Shared setup work. See pod_setup.h. */
#include "pod_setup.h"

#include <Arduino.h>
#include <esp_mac.h>
#include <freertos/FreeRTOS.h>
#include <string.h>

#include "config.h"
#include "log_store.h"
#include "pod_config.h"

namespace {
portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
pod_cal_acc_t s_acc;       /* guarded by s_mux */
bool s_cal_active = false; /* guarded by s_mux */
pod_cal_rec_t s_cal;       /* the record in force; written by the setup task only */
volatile bool s_pending = false;
}  // namespace

void setup_begin(void) {
    memset(&s_cal, 0, sizeof s_cal);
    if (kp_cal_load(&s_cal)) {
        Serial.printf("# calibration v%u loaded (gyro bias %d %d %d, accel offset %d %d %d)\n",
                      s_cal.version, s_cal.gyro_bias[0], s_cal.gyro_bias[1], s_cal.gyro_bias[2],
                      s_cal.accel_offset[0], s_cal.accel_offset[1], s_cal.accel_offset[2]);
    } else {
        memset(&s_cal, 0, sizeof s_cal);
        Serial.println("# no calibration yet (CAL_STILL over BLE)");
    }
    log_set_calibration(&s_cal);
}

void setup_own_mac(uint8_t out[6]) { esp_read_mac(out, ESP_MAC_WIFI_STA); }

void setup_calibration(pod_cal_rec_t *out) { *out = s_cal; }

bool setup_provision_pending(void) { return s_pending; }

void setup_info(pod_info_t *out, uint8_t role, uint8_t flags, uint32_t session_counter) {
    memset(out, 0, sizeof *out);
    out->role = role;
    setup_own_mac(out->mac);
    out->fw_major = KP_FW_MAJOR;
    out->fw_minor = KP_FW_MINOR;
    out->flags = flags;
    if (s_cal.version) out->flags |= POD_INFO_CALIBRATED;
    if (s_pending) out->flags |= POD_INFO_PENDING;
    out->calib_version = s_cal.version;
    out->session_counter = session_counter;
}

int setup_provision(const uint8_t *blob, size_t len, uint8_t role, uint16_t *detail) {
    uint8_t mac[6];
    setup_own_mac(mac);
    pod_prov_t p;
    int rc = pod_prov_parse(blob, len, role, mac, &p);
    *detail = rc < 0 ? (uint16_t)(-rc) : 0;
    if (rc != 0) {
        pod_prov_wipe(&p);
        Serial.printf("# PROVISION rejected (detail %d)\n", -rc);
        return rc == POD_PROV_ERR_ROLE ? POD_BLE_ERR_WRONG_ROLE : POD_BLE_ERR_BAD_ARG;
    }
    bool ok = kp_config_store(&p);
    const uint8_t *peer = pod_prov_peer_mac(&p);
    uint8_t ch = p.channel;
    uint8_t peer_copy[6];
    memcpy(peer_copy, peer, 6);
    pod_prov_wipe(&p);
    if (!ok) {
        Serial.println("# PROVISION: NVS write failed");
        return POD_BLE_ERR_IO;
    }
    s_pending = true;
    /* MACs and channel are not secret; the keys are never printed. */
    Serial.printf("# PROVISION stored: channel %u, peer %02x:%02x:%02x:%02x:%02x:%02x. "
                  "Power-cycle to apply.\n",
                  ch, peer_copy[0], peer_copy[1], peer_copy[2], peer_copy[3], peer_copy[4],
                  peer_copy[5]);
    return 0;
}

bool setup_cal_begin(void) {
    bool ok = false;
    portENTER_CRITICAL(&s_mux);
    if (!s_cal_active) {
        pod_cal_acc_init(&s_acc);
        s_cal_active = true;
        ok = true;
    }
    portEXIT_CRITICAL(&s_mux);
    return ok;
}

void setup_cal_feed(const int16_t raw[6]) {
    portENTER_CRITICAL(&s_mux);
    if (s_cal_active) pod_cal_acc_add(&s_acc, raw);
    portEXIT_CRITICAL(&s_mux);
}

bool setup_cal_active(void) {
    portENTER_CRITICAL(&s_mux);
    bool a = s_cal_active;
    portEXIT_CRITICAL(&s_mux);
    return a;
}

void setup_cal_abort(void) {
    portENTER_CRITICAL(&s_mux);
    s_cal_active = false;
    portEXIT_CRITICAL(&s_mux);
}

uint8_t setup_cal_finish(uint32_t min_samples, uint32_t unix_s, pod_cal_result_t *res,
                         pod_cal_rec_t *rec, bool *stored) {
    static pod_cal_acc_t acc; /* setup task only: keeps ~100 B off the stack */
    portENTER_CRITICAL(&s_mux);
    acc = s_acc;
    s_cal_active = false;
    portEXIT_CRITICAL(&s_mux);
    uint8_t st = pod_cal_compute(&acc, min_samples, res);
    *stored = false;
    if (st == POD_CAL_OK) {
        pod_cal_rec_t next;
        next.version = (uint16_t)(s_cal.version == 0xFFFFu ? 1u : s_cal.version + 1u);
        memcpy(next.gyro_bias, res->gyro_bias, sizeof next.gyro_bias);
        memcpy(next.accel_offset, res->accel_offset, sizeof next.accel_offset);
        next.unix_s = unix_s;
        if (kp_cal_store(&next)) {
            s_cal = next;
            *stored = true;
            log_set_calibration(&s_cal);
        }
    }
    *rec = s_cal;
    return st;
}
