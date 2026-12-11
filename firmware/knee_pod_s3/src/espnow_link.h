/* ESP-NOW link for both roles: one peer, encrypted with the LMK, PMK set first. */
#ifndef KP_ESPNOW_LINK_H
#define KP_ESPNOW_LINK_H

#include <stddef.h>
#include <stdint.h>

#include "pod_config.h"

typedef void (*kp_rx_fn)(const uint8_t *src_mac, const uint8_t *data, int len);

/* Starts Wi-Fi in station mode with power save off (latency over battery here).
 * Returns false on any ESP-NOW error; nothing is sent in plaintext. */
bool link_begin(const kp_config_t &cfg, kp_rx_fn on_rx);

/* Returns true when the radio accepted the frame. Delivery is reported only
 * through link_send_failures() (send-status callback). */
bool link_send(const uint8_t *data, size_t len);

uint32_t link_send_failures(void);

/* Thigh Wi-Fi sync (wifi_sync.cpp). link_end: link_send refuses at once (link_paused), then
 * after one sample period ESP-NOW is deinitialised. link_restore: the same steps as
 * link_begin with the config saved there (channel, ESP-NOW init, PMK, callbacks, encrypted
 * peer, power save off), checks the channel, then link_send works again. Loop context.
 * link_restore returns false if any step failed (call it again later). */
bool link_end(void);
bool link_restore(void);
bool link_paused(void);
bool link_started(void); /* link_begin succeeded once this boot */
void link_mac(uint8_t out[6]);

#endif /* KP_ESPNOW_LINK_H */
