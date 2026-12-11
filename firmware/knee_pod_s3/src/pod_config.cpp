/* NVS provisioning. The device stores what the host gives it; it never runs PBKDF2.
 *
 * Serial commands (115200, USB CDC), one per line. Read-only ones always work:
 *   KPOD status
 *   KPOD show-passkey              prints this pod's BLE pairing passkey (NVS ble_pk)
 *   KPOD stop                      thigh: stop recording (seals the log segment)
 * Writes are refused while a session is recording (the thigh auto-starts at boot once
 * provisioned: send KPOD stop or a BLE STOP first):
 *   KPOD set role thigh|shank
 *   KPOD set channel <1..13>
 *   KPOD set peer_mac <12 hex>
 *   KPOD set pmk <32 hex>          ESP-NOW primary key, both pods, same value
 *   KPOD set lmk <32 hex>          ESP-NOW local key for the peer, same value on both
 *   KPOD set dev_id|aes_key|salt   legacy SD keys: accepted and ignored
 * The phone can write the same keys over BLE (PROVISION opcode, kp_config_store).
 *   KPOD erase                     removes every kpod key and the Wi-Fi sync credentials
 *                                  ("kpwifi"; then set them again; the BLE passkey is
 *                                  regenerated at next boot)
 * Keys are stored in plaintext NVS unless ESP32 flash encryption is enabled.
 */
#include <Arduino.h>
#include <Preferences.h>
#include <WiFi.h>
#include <string.h>

#include "pod_config.h"

volatile bool kp_session_active = false;
static void (*s_stop_hook)(void) = nullptr;
static void (*s_status_hook)(void) = nullptr;

void kp_set_stop_hook(void (*fn)(void)) { s_stop_hook = fn; }
void kp_set_status_hook(void (*fn)(void)) { s_status_hook = fn; }

uint32_t kp_state_get_u32(const char *key, uint32_t def) {
    Preferences prefs;
    if (!prefs.begin(KP_STATE_NAMESPACE, true)) return def;
    uint32_t v = prefs.getUInt(key, def);
    prefs.end();
    return v;
}

bool kp_state_put_u32(const char *key, uint32_t v) {
    Preferences prefs;
    if (!prefs.begin(KP_STATE_NAMESPACE, false)) return false;
    bool ok = prefs.putUInt(key, v) == sizeof v;
    prefs.end();
    return ok;
}

bool kp_state_get_blob(const char *key, void *out, size_t n) {
    Preferences prefs;
    if (!prefs.begin(KP_STATE_NAMESPACE, true)) return false;
    bool ok = prefs.getBytesLength(key) == n && prefs.getBytes(key, out, n) == n;
    prefs.end();
    return ok;
}

bool kp_state_put_blob(const char *key, const void *in, size_t n) {
    Preferences prefs;
    if (!prefs.begin(KP_STATE_NAMESPACE, false)) return false;
    bool ok = prefs.putBytes(key, in, n) == n;
    prefs.end();
    return ok;
}

bool kp_state_remove(const char *key) {
    Preferences prefs;
    if (!prefs.begin(KP_STATE_NAMESPACE, false)) return false;
    bool ok = !prefs.isKey(key) || prefs.remove(key);
    prefs.end();
    return ok;
}

bool kp_cal_load(pod_cal_rec_t *out) {
    uint8_t buf[POD_CAL_REC_LEN];
    if (!kp_state_get_blob("cal", buf, sizeof buf)) return false;
    return pod_cal_rec_get(buf, sizeof buf, out) == 0;
}

bool kp_cal_store(const pod_cal_rec_t *rec) {
    uint8_t buf[POD_CAL_REC_LEN];
    if (pod_cal_rec_put(buf, sizeof buf, rec) != (int)POD_CAL_REC_LEN) return false;
    return kp_state_put_blob("cal", buf, sizeof buf);
}

bool kp_config_store(const pod_prov_t *p) {
    Preferences prefs;
    if (!prefs.begin(KP_NVS_NAMESPACE, false)) return false;
    bool ok = prefs.putUChar("role", p->role) == 1 && prefs.putUChar("channel", p->channel) == 1 &&
              prefs.putBytes("pmk", p->pmk, 16) == 16 && prefs.putBytes("lmk", p->lmk, 16) == 16 &&
              prefs.putBytes("peer_mac", pod_prov_peer_mac(p), 6) == 6;
    prefs.end();
    /* A new pairing: the shank's session floor belongs to the old thigh. */
    if (ok) kp_state_remove("acc_sess");
    return ok;
}

bool kp_wifi_store(const pod_ws_creds_t *c) {
    Preferences prefs;
    if (!prefs.begin(KP_WIFI_NAMESPACE, false)) return false;
    prefs.clear(); /* an old, longer password must not survive */
    bool ok = prefs.putBytes("ssid", c->ssid, c->ssid_len) == c->ssid_len &&
              (c->pass_len == 0 || prefs.putBytes("pass", c->pass, c->pass_len) == c->pass_len) &&
              prefs.putBytes("key", c->key, POD_WS_KEY_LEN) == POD_WS_KEY_LEN;
    if (!ok) prefs.clear();
    prefs.end();
    return ok;
}

bool kp_wifi_load(pod_ws_creds_t *c) {
    memset(c, 0, sizeof *c);
    Preferences prefs;
    if (!prefs.begin(KP_WIFI_NAMESPACE, true)) return false;
    size_t sl = prefs.getBytesLength("ssid");
    size_t pl = prefs.isKey("pass") ? prefs.getBytesLength("pass") : 0;
    bool ok = sl >= 1 && sl <= POD_WS_SSID_MAX && pl <= POD_WS_PASS_MAX &&
              prefs.getBytesLength("key") == POD_WS_KEY_LEN &&
              prefs.getBytes("ssid", c->ssid, sl) == sl &&
              (pl == 0 || prefs.getBytes("pass", c->pass, pl) == pl) &&
              prefs.getBytes("key", c->key, POD_WS_KEY_LEN) == POD_WS_KEY_LEN;
    prefs.end();
    if (!ok) {
        pod_wipe(c, sizeof *c);
        return false;
    }
    c->ssid_len = (uint8_t)sl;
    c->pass_len = (uint8_t)pl;
    return true;
}

bool kp_wifi_clear(void) {
    Preferences prefs;
    if (!prefs.begin(KP_WIFI_NAMESPACE, false)) return false;
    bool ok = prefs.clear();
    prefs.end();
    return ok;
}

bool kp_wifi_present(void) {
    Preferences prefs;
    if (!prefs.begin(KP_WIFI_NAMESPACE, true)) return false;
    bool ok = prefs.isKey("ssid") && prefs.getBytesLength("key") == POD_WS_KEY_LEN;
    prefs.end();
    return ok;
}

static bool parse_hex(const char *hex, uint8_t *out, size_t bytes) {
    if (strlen(hex) != bytes * 2) return false;
    for (size_t i = 0; i < bytes; ++i) {
        char pair[3] = {hex[2 * i], hex[2 * i + 1], 0};
        char *end = nullptr;
        long v = strtol(pair, &end, 16);
        if (end == pair || *end != 0 || v < 0 || v > 255) return false;
        out[i] = (uint8_t)v;
    }
    return true;
}

static bool read_blob(Preferences &prefs, const char *key, uint8_t *out, size_t bytes) {
    return prefs.getBytesLength(key) == bytes && prefs.getBytes(key, out, bytes) == bytes;
}

static void read_all(kp_config_t *cfg) {
    memset(cfg, 0, sizeof *cfg);
    Preferences prefs;
    if (!prefs.begin(KP_NVS_NAMESPACE, true)) return;
    cfg->role = prefs.getUChar("role", KP_ROLE_NONE);
    cfg->channel = prefs.getUChar("channel", 0);
    cfg->has_channel = cfg->channel >= 1 && cfg->channel <= 13;
    cfg->has_pmk = read_blob(prefs, "pmk", cfg->pmk, 16);
    cfg->has_lmk = read_blob(prefs, "lmk", cfg->lmk, 16);
    cfg->has_peer = read_blob(prefs, "peer_mac", cfg->peer_mac, 6);
    prefs.end();
}

bool kp_config_load(kp_config_t *cfg, uint8_t expected_role) {
    read_all(cfg);
    bool ok = cfg->role == expected_role && cfg->has_channel && cfg->has_pmk && cfg->has_lmk &&
              cfg->has_peer;
    if (cfg->role != expected_role) {
        Serial.printf("# NVS role=%u does not match this firmware (expected %u).\n", cfg->role,
                      expected_role);
    }
    if (!ok) Serial.println("# Provisioning incomplete. Send KPOD status over serial.");
    return ok;
}

static void print_status(void) {
    kp_config_t cfg;
    read_all(&cfg);
    uint8_t mac[6];
    WiFi.macAddress(mac);
    Serial.printf("# own MAC %02x:%02x:%02x:%02x:%02x:%02x\n", mac[0], mac[1], mac[2], mac[3],
                  mac[4], mac[5]);
    Serial.printf("# role=%u channel=%u pmk=%d lmk=%d peer=%d wifi_creds=%d\n", cfg.role,
                  cfg.channel, cfg.has_pmk, cfg.has_lmk, cfg.has_peer, (int)kp_wifi_present());
    if (s_status_hook) s_status_hook();
}

static void handle_set(char *key, char *value) {
    Preferences prefs;
    if (!prefs.begin(KP_NVS_NAMESPACE, false)) {
        Serial.println("# NVS open failed");
        return;
    }
    bool ok = false;
    uint8_t buf[16];
    if (strcmp(key, "role") == 0) {
        uint8_t r = strcmp(value, "thigh") == 0 ? KP_ROLE_THIGH
                  : strcmp(value, "shank") == 0 ? KP_ROLE_SHANK : KP_ROLE_NONE;
        ok = r != KP_ROLE_NONE && prefs.putUChar("role", r) == 1;
    } else if (strcmp(key, "channel") == 0) {
        long c = atol(value);
        ok = c >= 1 && c <= 13 && prefs.putUChar("channel", (uint8_t)c) == 1;
    } else if (strcmp(key, "dev_id") == 0 || strcmp(key, "aes_key") == 0 ||
               strcmp(key, "salt") == 0) {
        ok = true; /* legacy SD-era key: accepted so old scripts keep working, not stored */
    } else if (strcmp(key, "peer_mac") == 0) {
        ok = parse_hex(value, buf, 6) && prefs.putBytes("peer_mac", buf, 6) == 6;
        /* A new peer: the shank's session floor belongs to the old thigh. */
        if (ok) kp_state_remove("acc_sess");
    } else if (strcmp(key, "pmk") == 0) {
        ok = parse_hex(value, buf, 16) && prefs.putBytes("pmk", buf, 16) == 16;
    } else if (strcmp(key, "lmk") == 0) {
        ok = parse_hex(value, buf, 16) && prefs.putBytes("lmk", buf, 16) == 16;
    }
    prefs.end();
    Serial.println(ok ? "# OK" : "# REJECTED (bad key name or value length)");
}

static void run_line(char *line) {
    char *tok = strtok(line, " \t\r\n");
    if (!tok || strcmp(tok, "KPOD") != 0) return;
    char *cmd = strtok(nullptr, " \t\r\n");
    if (!cmd) return;
    if (strcmp(cmd, "status") == 0) {
        print_status();
        return;
    }
    if (strcmp(cmd, "show-passkey") == 0) {
        Preferences prefs;
        uint32_t pk = 0xFFFFFFFFu;
        if (prefs.begin(KP_NVS_NAMESPACE, true)) {
            pk = prefs.getUInt("ble_pk", 0xFFFFFFFFu);
            prefs.end();
        }
        if (pk <= 999999u) {
            Serial.printf("# BLE passkey: %06lu\n", (unsigned long)pk);
        } else {
            Serial.println("# no BLE passkey yet (each pod, thigh and shank, creates its own at boot when BLE starts)");
        }
        return;
    }
    if (strcmp(cmd, "stop") == 0) {
        if (s_stop_hook) {
            s_stop_hook();
        } else {
            Serial.println("# nothing to stop on this pod");
        }
        return;
    }
    if (kp_session_active) {
        Serial.println("# REFUSED: stop the session before changing provisioning (KPOD stop)");
        return;
    }
    if (strcmp(cmd, "set") == 0) {
        char *key = strtok(nullptr, " \t\r\n");
        char *value = strtok(nullptr, " \t\r\n");
        if (key && value) handle_set(key, value);
        else Serial.println("# usage: KPOD set <key> <value>");
    } else if (strcmp(cmd, "erase") == 0) {
        Preferences prefs;
        prefs.begin(KP_NVS_NAMESPACE, false);
        bool ok = prefs.clear();
        prefs.end();
        bool wok = kp_wifi_clear();
        Serial.println(ok && wok ? "# erased kpod and kpwifi namespaces" : "# erase failed");
    } else {
        Serial.println("# unknown KPOD command");
    }
}

void kp_provision_poll(void) {
    static char line[160];
    static size_t len = 0;
    while (Serial.available()) {
        char c = (char)Serial.read();
        if (c == '\n' || c == '\r') {
            if (len > 0) {
                line[len] = 0;
                run_line(line);
                len = 0;
            }
        } else if (len + 1 < sizeof line) {
            line[len++] = c;
        } else {
            len = 0; /* overlong line: drop it */
        }
    }
}
