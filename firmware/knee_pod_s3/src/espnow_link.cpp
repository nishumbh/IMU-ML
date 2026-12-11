#include "config.h"
#include "espnow_link.h"

#include <Arduino.h>
#include <WiFi.h>
#include <esp_err.h>
#include <esp_now.h>
#include <esp_wifi.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <string.h>

namespace {
kp_rx_fn g_rx = nullptr;
uint8_t g_peer[6];
volatile uint32_t g_send_failures = 0;
kp_config_t g_cfg_copy;          /* for link_restore (keys stay in RAM as in main) */
bool g_started = false;          /* link_begin succeeded */
volatile bool g_paused = false;  /* link_end .. link_restore */
bool g_espnow_up = false;

void on_recv(const esp_now_recv_info_t *info, const uint8_t *data, int len) {
    /* Runs in the Wi-Fi task. Keep it short: the caller only pushes a fixed record. */
    if (g_rx && info && info->src_addr) g_rx(info->src_addr, data, len);
}

void on_sent(const wifi_tx_info_t *info, esp_now_send_status_t status) {
    (void)info;
    if (status != ESP_NOW_SEND_SUCCESS) g_send_failures++;
}


/* The ESP-NOW part of link_begin, shared with link_restore. */
bool espnow_up(const kp_config_t &cfg) {
    WiFi.setSleep(false);
    /* Low transmit power for the short pod-to-pod hop (config.h, "Power"). */
    if (esp_wifi_set_max_tx_power(KP_ESPNOW_TX_QDBM) != ESP_OK) {
        Serial.println("# ESP-NOW: could not lower TX power (left at default)");
    }
    if (esp_wifi_set_channel(cfg.channel, WIFI_SECOND_CHAN_NONE) != ESP_OK) return false;
    if (esp_now_init() != ESP_OK) return false;
    g_espnow_up = true;
    if (esp_now_set_pmk(cfg.pmk) != ESP_OK) return false;
    esp_now_register_recv_cb(on_recv);
    esp_now_register_send_cb(on_sent);

    esp_now_peer_info_t peer;
    memset(&peer, 0, sizeof peer);
    memcpy(peer.peer_addr, cfg.peer_mac, 6);
    memcpy(peer.lmk, cfg.lmk, 16);
    peer.channel = cfg.channel;
    peer.ifidx = WIFI_IF_STA;
    peer.encrypt = true;
    bool ok = esp_now_add_peer(&peer) == ESP_OK;
    memset(&peer, 0, sizeof peer); /* the LMK copy */
    return ok;
}
}  // namespace

bool link_begin(const kp_config_t &cfg, kp_rx_fn on_rx) {
    g_rx = on_rx;
    memcpy(g_peer, cfg.peer_mac, 6);
    g_cfg_copy = cfg;
    WiFi.mode(WIFI_STA);
    WiFi.setSleep(false);
    /* With the BT controller on (both pods since Phase 2b), IDF may refuse or override
     * WIFI_PS_NONE (coexistence). Log what is really in force: modem sleep would add
     * latency to the 50 Hz request/response. */
    wifi_ps_type_t ps = WIFI_PS_MAX_MODEM;
    if (esp_wifi_get_ps(&ps) == ESP_OK) {
        Serial.printf("# Wi-Fi power save: %s\n", ps == WIFI_PS_NONE ? "off (as wanted)"
                                                    : "ON (coexistence?): check timing");
    }
    g_started = espnow_up(cfg);
    return g_started;
}

bool link_end(void) {
    g_paused = true;
    vTaskDelay(pdMS_TO_TICKS(30)); /* a send already inside the sampler tick finishes */
    if (!g_espnow_up) return true;
    esp_now_unregister_recv_cb();
    esp_now_unregister_send_cb();
    bool ok = esp_now_deinit() == ESP_OK;
    g_espnow_up = false;
    return ok;
}

bool link_restore(void) {
    if (!g_started) {
        g_paused = false;
        return true;
    }
    if (g_espnow_up) {
        esp_now_deinit();
        g_espnow_up = false;
    }
    if (!espnow_up(g_cfg_copy)) {
        Serial.println("# ESP-NOW restore failed (retrying)");
        return false;
    }
    uint8_t primary = 0;
    wifi_second_chan_t second = WIFI_SECOND_CHAN_NONE;
    esp_wifi_get_channel(&primary, &second);
    wifi_ps_type_t ps = WIFI_PS_MAX_MODEM;
    esp_wifi_get_ps(&ps);
    Serial.printf("# ESP-NOW restored: channel %u (want %u), power save %s\n", primary,
                  g_cfg_copy.channel, ps == WIFI_PS_NONE ? "off" : "ON");
    if (primary != g_cfg_copy.channel) return false;
    g_paused = false;
    return true;
}

bool link_paused(void) { return g_paused; }
bool link_started(void) { return g_started; }

bool link_send(const uint8_t *data, size_t len) {
    if (g_paused || !g_espnow_up) return false;
    return esp_now_send(g_peer, data, len) == ESP_OK;
}

uint32_t link_send_failures(void) { return g_send_failures; }

void link_mac(uint8_t out[6]) { WiFi.macAddress(out); }
