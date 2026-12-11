#include "config.h"
#include "ble_link.h"

#include <Arduino.h>
#include <NimBLEDevice.h>
#include <Preferences.h>
#include <esp_mac.h>
#include <esp_random.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <string.h>

#include "pod_config.h"
#include "pod_core.h"

/* NimBLE host (ble_gatt_priv.h, not in the public headers): permissions of every CCCD
 * registered after this call. */
extern "C" void ble_gatts_set_clt_cfg_perm_flags(uint8_t flags);

/* Pairing policy: LE Secure Connections, bonding, MITM (passkey entry). This pod
 * displays the passkey (DisplayOnly) and the central types it in. Links that end up
 * unencrypted or unauthenticated (for example Just Works) are disconnected. The
 * passkey is random per pod, stored in NVS, and printed on the serial log only while
 * no central is bonded. Only one central is served at a time. */

namespace {
#define KP_BLE_PASSKEY_KEY "ble_pk"
constexpr uint32_t PASSKEY_MAX = 999999;
constexpr uint32_t SEND_RETRY_LIMIT = 1000; /* x 2 ms: about 2 s with the stack full */
constexpr size_t MAX_CHUNK = 244;          /* ATT payload cap; MTU may be larger */

constexpr size_t CONTROL_MAX_LEN = POD_BLE_CONTROL_MAX; /* longest: OTA_WRITE/STREAM, 237 B */

kp_ble_hooks_t g_hooks = {};
NimBLEServer *g_server = nullptr;
NimBLECharacteristic *g_status = nullptr;
NimBLECharacteristic *g_data = nullptr;
volatile uint16_t g_conn = BLE_HS_CONN_HANDLE_NONE;
/* Set only after the link is encrypted and passkey-authenticated. Nothing is sent before. */
volatile bool g_secure = false;
uint32_t g_passkey = 0;
bool g_ready = false;              /* ble_begin succeeded */
volatile bool g_drop_sent = false; /* ble_poll(false) already asked to drop this link */
volatile bool g_clear_bonds = false; /* CLEAR_BONDS: delete every bond once the link is down */

uint32_t load_or_create_passkey(void) {
    Preferences prefs;
    uint32_t pk = PASSKEY_MAX + 1;
    if (prefs.begin(KP_NVS_NAMESPACE, false)) {
        pk = prefs.getUInt(KP_BLE_PASSKEY_KEY, PASSKEY_MAX + 1);
        if (pk > PASSKEY_MAX) {
            pk = esp_random() % (PASSKEY_MAX + 1);
            prefs.putUInt(KP_BLE_PASSKEY_KEY, pk);
        }
        prefs.end();
    } else {
        /* NVS unavailable: a fresh random key each boot (pairing still needs it). */
        pk = esp_random() % (PASSKEY_MAX + 1);
        Serial.println("# BLE: NVS open failed, passkey changes on every boot");
    }
    return pk;
}

uint32_t le32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
           ((uint32_t)p[3] << 24);
}

uint16_t le16(const uint8_t *p) { return (uint16_t)(p[0] | ((uint16_t)p[1] << 8)); }

/* Opcodes whose hook this role leaves NULL get ERROR not_supported. */
bool served(bool have_hook, uint8_t op) {
    if (have_hook) return true;
    if (g_hooks.unsupported) g_hooks.unsupported(op);
    else Serial.printf("# BLE: opcode 0x%02x not served\n", op);
    return false;
}
#define SERVED(field) served(g_hooks.field != nullptr, d[0])

void bad_len(uint8_t op, size_t n) {
    if (g_hooks.bad_length) g_hooks.bad_length(op, n);
    else Serial.printf("# BLE: opcode 0x%02x bad length %u\n", op, (unsigned)n);
}

/* Every write ends in exactly one answer: the hook's, ERROR bad_arg (length) or ERROR
 * not_supported (no hook for this role, or an unknown opcode). */
void handle_command(const uint8_t *d, size_t n) {
    if (n == 0) return; /* an empty write carries no opcode: nothing to answer */
    switch (d[0]) {
    case POD_BLE_CMD_START:
        if (!SERVED(start)) break;
        if (n == 1) g_hooks.start();
        else bad_len(d[0], n);
        break;
    case POD_BLE_CMD_STOP:
        if (!SERVED(stop)) break;
        if (n == 1) g_hooks.stop();
        else bad_len(d[0], n);
        break;
    case POD_BLE_CMD_EXERCISE:
        if (!SERVED(set_exercise)) break;
        if (n == 2) g_hooks.set_exercise(d[1]);
        else bad_len(d[0], n);
        break;
    case POD_BLE_CMD_STREAM:
        if (!SERVED(stream)) break;
        if (n == 5) g_hooks.stream(le32(d + 1));
        else bad_len(d[0], n);
        break;
    case POD_BLE_CMD_LIST:
        if (!SERVED(log_list)) break;
        if (n == POD_BLE_LEN_LIST) g_hooks.log_list();
        else bad_len(d[0], n);
        break;
    case POD_BLE_CMD_READ:
        if (!SERVED(log_read)) break;
        if (n == POD_BLE_LEN_READ) g_hooks.log_read(le32(d + 1), le16(d + 5), le32(d + 7));
        else bad_len(d[0], n);
        break;
    case POD_BLE_CMD_ACK:
        if (!SERVED(log_ack)) break;
        if (n == POD_BLE_LEN_ACK) g_hooks.log_ack(le32(d + 1), le16(d + 5));
        else bad_len(d[0], n);
        break;
    case POD_BLE_CMD_DELETE:
        if (!SERVED(log_delete)) break;
        if (n == POD_BLE_LEN_DELETE) g_hooks.log_delete(le32(d + 1), le16(d + 5));
        else bad_len(d[0], n);
        break;
    case POD_BLE_CMD_TIME:
        if (!SERVED(time)) break;
        if (n == POD_BLE_LEN_TIME) g_hooks.time(le32(d + 1), le16(d + 5));
        else bad_len(d[0], n);
        break;
    case POD_BLE_CMD_GETINFO:
        if (!SERVED(getinfo)) break;
        if (n == POD_BLE_LEN_GETINFO) g_hooks.getinfo();
        else bad_len(d[0], n);
        break;
    case POD_BLE_CMD_PROVISION:
        if (!SERVED(provision)) break;
        /* Never log the blob: it carries the ESP-NOW keys. */
        if (n == POD_BLE_LEN_PROVISION) g_hooks.provision(d + 1, n - 1);
        else bad_len(d[0], n);
        break;
    case POD_BLE_CMD_CAL_STILL:
        if (!SERVED(cal_still)) break;
        if (n == POD_BLE_LEN_CAL_STILL) g_hooks.cal_still(d[1]);
        else bad_len(d[0], n);
        break;
    case POD_BLE_CMD_MARK:
        if (!SERVED(mark)) break;
        if (n == POD_BLE_LEN_MARK) g_hooks.mark(d[1]);
        else bad_len(d[0], n);
        break;
    case POD_BLE_CMD_SHANK_SYNC:
        if (!SERVED(shank_sync)) break;
        if (n == POD_BLE_LEN_SHANK_SYNC) g_hooks.shank_sync();
        else bad_len(d[0], n);
        break;
    case POD_BLE_CMD_WIFI_SET:
        if (!SERVED(wifi_set)) break;
        /* Never log the write: Wi-Fi password and sync key. */
        if (n >= POD_BLE_LEN_WIFI_SET_MIN && n <= POD_BLE_LEN_WIFI_SET_MAX) g_hooks.wifi_set(d + 1, n - 1);
        else bad_len(d[0], n);
        break;
    case POD_BLE_CMD_WIFI_CLEAR:
        if (!SERVED(wifi_clear)) break;
        if (n == POD_BLE_LEN_WIFI_CLEAR) g_hooks.wifi_clear();
        else bad_len(d[0], n);
        break;
    case POD_BLE_CMD_WIFI_SYNC:
        if (!SERVED(wifi_sync)) break;
        if (n == POD_BLE_LEN_WIFI_SYNC) g_hooks.wifi_sync();
        else bad_len(d[0], n);
        break;
    case POD_BLE_CMD_GETCAL:
        if (!SERVED(getcal)) break;
        if (n == POD_BLE_LEN_GETCAL) g_hooks.getcal();
        else bad_len(d[0], n);
        break;
    case POD_BLE_CMD_CLEAR_BONDS:
        if (!SERVED(clear_bonds)) break;
        if (n == POD_BLE_LEN_CLEAR_BONDS) g_hooks.clear_bonds();
        else bad_len(d[0], n);
        break;
    case POD_BLE_CMD_OTA_BEGIN:
        if (!SERVED(ota_begin)) break;
        if (n == POD_BLE_LEN_OTA_BEGIN) g_hooks.ota_begin(d + 1, n - 1);
        else bad_len(d[0], n);
        break;
    case POD_BLE_CMD_OTA_WRITE:
        if (!SERVED(ota_write)) break;
        if (n >= POD_BLE_LEN_OTA_WRITE_MIN && n <= POD_BLE_LEN_OTA_WRITE_MAX)
            g_hooks.ota_write(le32(d + 1), d + 5, n - 5);
        else bad_len(d[0], n);
        break;
    case POD_BLE_CMD_OTA_STREAM:
        /* Unanswered by design, even a wrong length: the next checkpoint OTA_WRITE reports
         * the expected offset. */
        if (g_hooks.ota_stream && n >= POD_BLE_LEN_OTA_WRITE_MIN && n <= POD_BLE_LEN_OTA_WRITE_MAX)
            g_hooks.ota_stream(le32(d + 1), d + 5, n - 5);
        break;
    case POD_BLE_CMD_OTA_END:
        if (!SERVED(ota_end)) break;
        if (n == POD_BLE_LEN_OTA_END) g_hooks.ota_end();
        else bad_len(d[0], n);
        break;
    case POD_BLE_CMD_OTA_ABORT:
        if (!SERVED(ota_abort)) break;
        if (n == POD_BLE_LEN_OTA_ABORT) g_hooks.ota_abort();
        else bad_len(d[0], n);
        break;
    default:
        Serial.printf("# BLE: unknown opcode 0x%02x\n", d[0]);
        served(false, d[0]); /* ERROR not_supported */
        break;
    }
}

class ServerCb : public NimBLEServerCallbacks {
  public:
    void onConnect(NimBLEServer *pServer, NimBLEConnInfo &info) override {
        (void)pServer;
        /* One central at a time: a second link would otherwise take over g_conn while
         * the first is still live, and its disconnect would clear g_secure for the other. */
        if (g_conn != BLE_HS_CONN_HANDLE_NONE) {
            Serial.println("# BLE: second central refused (one link at a time)");
            if (g_server) g_server->disconnect(info.getConnHandle());
            return;
        }
        g_conn = info.getConnHandle();
        g_secure = false;
        /* The passkey is printed only while no central is bonded yet. */
        if (NimBLEDevice::getNumBonds() == 0) {
            Serial.printf("# BLE connected. Pairing passkey: %06lu\n", (unsigned long)g_passkey);
        } else {
            Serial.println("# BLE connected");
        }
        /* Start pairing at once: nothing is served on an unpaired link. */
        NimBLEDevice::startSecurity(info.getConnHandle());
    }
    void onDisconnect(NimBLEServer *pServer, NimBLEConnInfo &info, int reason) override {
        (void)pServer;
        if (info.getConnHandle() != g_conn) return; /* a refused second link */
        g_conn = BLE_HS_CONN_HANDLE_NONE;
        g_secure = false;
        g_drop_sent = false;
        Serial.printf("# BLE disconnected (reason %d)\n", reason);
        if (g_hooks.disconnected) g_hooks.disconnected();
    }
    void onAuthenticationComplete(NimBLEConnInfo &info) override {
        if (info.getConnHandle() != g_conn) return; /* not the live link */
        if (!info.isEncrypted() || !info.isAuthenticated()) {
            Serial.println("# BLE link refused: pairing must be encrypted and passkey-authenticated");
            if (g_server) g_server->disconnect(info.getConnHandle());
            return;
        }
        g_secure = true;
        Serial.printf("# BLE paired (bonded=%d), link encrypted\n", info.isBonded() ? 1 : 0);
    }
    uint32_t onPassKeyDisplay() override { return g_passkey; }
};

class ControlCb : public NimBLECharacteristicCallbacks {
  public:
    void onWrite(NimBLECharacteristic *pChar, NimBLEConnInfo &info) override {
        (void)info;
        NimBLEAttValue v = pChar->getValue();
        size_t n = v.size();
        handle_command(v.data(), n);
        /* Do not keep a PROVISION or WIFI_SET blob (keys, password) in the attribute value
         * or the local copy.
         * Best effort: the NimBLE host's own buffers are outside our control. */
        if (n > 0) {
            static const uint8_t zeros[POD_BLE_CONTROL_MAX] = {0};
            pChar->setValue(zeros, n <= sizeof zeros ? n : sizeof zeros);
            volatile uint8_t *p = const_cast<volatile uint8_t *>(v.data());
            for (size_t i = 0; i < n; ++i) p[i] = 0;
        }
    }
};

ServerCb g_server_cb;
ControlCb g_control_cb;
}  // namespace

bool ble_begin(const kp_ble_hooks_t *hooks, char role_letter, bool advertise) {
    if (!hooks || g_ready) return false;
    g_hooks = *hooks;
    g_passkey = load_or_create_passkey();

    uint8_t mac[6] = {0};
    esp_read_mac(mac, ESP_MAC_WIFI_STA);
    char name[16];
    snprintf(name, sizeof name, "KneePod-%c%02X%02X", role_letter, mac[4], mac[5]);

    if (!NimBLEDevice::init(name)) return false;
    NimBLEDevice::setPower(KP_BLE_TX_DBM); /* the phone is close by (config.h, "Power") */
    NimBLEDevice::setSecurityAuth(true, true, true); /* bonding, MITM, Secure Connections */
    NimBLEDevice::setSecurityIOCap(BLE_HS_IO_DISPLAY_ONLY);
    NimBLEDevice::setSecurityPasskey(g_passkey);

    /* Notify subscriptions (CCCD read and write) need an encrypted, passkey-authenticated
     * link, like the characteristic values. NimBLE applies this to every CCCD it registers
     * when the server starts (also the GATT service's Service Changed CCCD). */
    ble_gatts_set_clt_cfg_perm_flags(BLE_ATT_F_READ | BLE_ATT_F_WRITE | BLE_ATT_F_READ_ENC |
                                     BLE_ATT_F_READ_AUTHEN | BLE_ATT_F_WRITE_ENC |
                                     BLE_ATT_F_WRITE_AUTHEN);
    g_server = NimBLEDevice::createServer();
    g_server->setCallbacks(&g_server_cb, false);
    /* Advertising is restarted by ble_poll, never by the stack on its own: the shank
     * must not advertise again after the link it dropped to start logging. */
    g_server->advertiseOnDisconnect(false);

    NimBLEService *svc = g_server->createService(KP_BLE_SERVICE_UUID);
    NimBLECharacteristic *control = svc->createCharacteristic(
        KP_BLE_CONTROL_UUID, NIMBLE_PROPERTY::WRITE | NIMBLE_PROPERTY::WRITE_AUTHEN,
        CONTROL_MAX_LEN);
    control->setCallbacks(&g_control_cb);

    g_status = svc->createCharacteristic(KP_BLE_STATUS_UUID,
                                         NIMBLE_PROPERTY::READ | NIMBLE_PROPERTY::READ_AUTHEN |
                                             NIMBLE_PROPERTY::NOTIFY,
                                         POD_STATUS_LEN);
    g_data = svc->createCharacteristic(KP_BLE_DATA_UUID, NIMBLE_PROPERTY::NOTIFY, 20);
    if (!control || !g_status || !g_data) return false;
    g_server->start();

    NimBLEAdvertising *adv = NimBLEDevice::getAdvertising();
    NimBLEAdvertisementData advData;
    advData.setFlags(BLE_HS_ADV_F_DISC_GEN);
    advData.addServiceUUID(NimBLEUUID(KP_BLE_SERVICE_UUID));
    NimBLEAdvertisementData scanData;
    scanData.setName(name, true);
    adv->setMinInterval(KP_BLE_ADV_MIN_UNITS);
    adv->setMaxInterval(KP_BLE_ADV_MAX_UNITS);
    adv->setAdvertisementData(advData);
    adv->setScanResponseData(scanData);
    g_ready = true;
    bool ok = advertise ? adv->start() : true;

    const char *what = advertise ? "advertising as" : "ready (not advertising) as";
    if (NimBLEDevice::getNumBonds() == 0) {
        Serial.printf("# BLE %s %s. Pairing passkey: %06lu\n", what, name,
                      (unsigned long)g_passkey);
    } else {
        Serial.printf("# BLE %s %s (bonded)\n", what, name);
    }
    return ok;
}

void ble_poll(bool allowed) {
    if (!g_ready) return;
    NimBLEAdvertising *adv = NimBLEDevice::getAdvertising();
    uint16_t conn = g_conn;
    if (g_clear_bonds && conn == BLE_HS_CONN_HANDLE_NONE && g_server->getConnectedCount() == 0) {
        g_clear_bonds = false;
        bool ok = NimBLEDevice::deleteAllBonds();
        Serial.printf("# BLE: bonds %s (CLEAR_BONDS). Pairing passkey: %06lu\n",
                      ok ? "cleared" : "NOT all cleared", (unsigned long)g_passkey);
    }
    if (allowed) {
        if (conn == BLE_HS_CONN_HANDLE_NONE && !adv->isAdvertising()) adv->start();
        return;
    }
    if (adv->isAdvertising()) adv->stop();
    if (conn != BLE_HS_CONN_HANDLE_NONE && !g_drop_sent) {
        g_drop_sent = true;
        Serial.println("# BLE: dropping the link (logging resumes)");
        g_server->disconnect(conn);
    }
}

bool ble_radio_idle(void) {
    if (!g_ready) return true;
    return g_conn == BLE_HS_CONN_HANDLE_NONE && !NimBLEDevice::getAdvertising()->isAdvertising() &&
           g_server->getConnectedCount() == 0;
}

void ble_publish_status(const uint8_t *buf, size_t len) {
    if (!g_status || !buf || len == 0 || len > POD_STATUS_LEN) return;
    g_status->setValue(buf, len);
    uint16_t conn = g_conn;
    if (conn != BLE_HS_CONN_HANDLE_NONE && g_secure) g_status->notify(conn);
}

bool ble_connected(void) { return g_conn != BLE_HS_CONN_HANDLE_NONE && g_secure; }

bool ble_clear_bonds_after_disconnect(void) {
    if (!ble_connected()) return false;
    g_clear_bonds = true;
    return true;
}

bool ble_send(const uint8_t *buf, size_t len) {
    uint16_t conn = g_conn;
    if (conn == BLE_HS_CONN_HANDLE_NONE || !g_secure || !g_data || !g_server) return false;
    uint16_t mtu = g_server->getPeerMTU(conn);
    size_t chunk = mtu > 3 ? (size_t)(mtu - 3) : 20;
    if (chunk > MAX_CHUNK) chunk = MAX_CHUNK;

    size_t off = 0;
    while (off < len) {
        if (g_conn != conn || !g_secure) return false;
        size_t n = len - off < chunk ? len - off : chunk;
        uint32_t tries = 0;
        while (!g_data->notify(buf + off, n, conn)) {
            if (++tries > SEND_RETRY_LIMIT || g_conn != conn || !g_secure) return false;
            vTaskDelay(pdMS_TO_TICKS(2));
        }
        off += n;
    }
    return true;
}
