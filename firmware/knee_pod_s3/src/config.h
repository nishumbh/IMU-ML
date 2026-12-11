/* Firmware-wide constants. Protocol numbers live in lib/pod_core/include/pod_core.h. */
#ifndef KP_CONFIG_H
#define KP_CONFIG_H

#include <stdint.h>

#include "pod_core.h"

/* Firmware version reported in the BLE status characteristic. */
#define KP_FW_MAJOR 1
#define KP_FW_MINOR 2

/* Sampling: 25 Hz, one sequence number per 40 ms tick, shared by both pods. Halved from
 * 50 Hz in fw 1.1 to cut radio and CPU work (heat). Must equal POD_SAMPLE_PERIOD_MS. */
#define KP_TICK_US 40000
#define KP_TICK_MS 40
static_assert(KP_TICK_MS == POD_SAMPLE_PERIOD_MS, "pod tick and pod_core period differ");
static_assert(KP_TICK_US == KP_TICK_MS * 1000, "tick us/ms differ");

/* Power (fw 1.1): the pods sit 30-50 cm apart on one leg and the phone is close by, so
 * full radio power only makes heat. ESP-NOW runs at KP_ESPNOW_TX_QDBM (quarter dBm units,
 * 32 = 8 dBm); a Wi-Fi sync to the router raises it to KP_WIFI_TX_QDBM and link_restore
 * lowers it again. BLE at KP_BLE_TX_DBM; advertising every 0.5-1 s. If link loss rises
 * on a real leg, raise KP_ESPNOW_TX_QDBM first (44 = 11 dBm). */
#define KP_ESPNOW_TX_QDBM 32
#define KP_WIFI_TX_QDBM 78
#define KP_BLE_TX_DBM 0
#define KP_BLE_ADV_MIN_UNITS 800  /* x 0.625 ms = 500 ms */
#define KP_BLE_ADV_MAX_UNITS 1600 /* 1 s */
#define KP_LED_SHIFT 1            /* LED brightness divided by 2^shift */

/* No model runs on the pods: the phone app classifies the synced data. */
#define KP_CHANNELS POD_CHANNELS

/* RAM history (thigh). This is the ONLY storage on the pod: there is no SD card.
 * The last KP_RING_ROWS seqs of the current session are kept, one slot per seq, and
 * the oldest row is overwritten. At 25 Hz that is about 40 s. Anything older is gone
 * for good; the host receives a GAP record for it. A new START clears the window.
 * The buffers live in internal SRAM (the C3-Zero has no PSRAM). With PSRAM (an S3
 * board) they move there and the window grows. */
#include <esp_heap_caps.h>
#if defined(BOARD_HAS_PSRAM)
#define KP_RING_ROWS 8192
#define KP_BUF_CAPS MALLOC_CAP_SPIRAM
#else
#define KP_RING_ROWS 1024
#define KP_BUF_CAPS (MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)
#endif

/* Rows newer than (next_seq - this) may still be pending in the pairer. The BLE
 * stream stops this many seqs short of the newest so every row it sends is final. */
#define KP_BLE_SETTLE_ROWS 2

/* Shank: no response if the latest IMU sample is older than this. */
#define KP_SHANK_STALE_US 25000

/* Exercise codes (0 = none). The host selects one over BLE. The model header says
 * which exercise it was trained for; other exercises log "no model" and never run. */
enum kp_exercise { KP_EX_NONE = 0, KP_EX_SQUAT = 1, KP_EX_EXTENSION = 2, KP_EX_GAIT = 3 };
#define KP_EXERCISE_CYCLE_COUNT 3
static const uint8_t KP_EXERCISE_CYCLE[KP_EXERCISE_CYCLE_COUNT] = {KP_EX_SQUAT, KP_EX_EXTENSION,
                                                                  KP_EX_GAIT};
static const char *const KP_EXERCISE_NAMES[4] = {"none", "squat", "extension", "gait"};

/* Battery: thresholds on BAT+ volts. The C3-Zero 5V pad is rated 3.7-6 V in
 * (Waveshare); its ME6217 LDO holds 3.3 V a little below that. VERIFY on the bench. */
#define KP_BATTERY_WARN_V 3.5f
/* Below this the reading is not a battery: GPIO 0 floats when the BAT+ divider is not
 * fitted (USB power, or no sense wiring). Treated as "no battery sensor" (NaN): no
 * low-battery warning, no critical stop, the app shows 0 V. A real LiPo this low is dead. */
#define KP_BATTERY_SENSE_MIN_V 2.5f
#define KP_BATTERY_PERIOD_MS 5000

/* Session event log kept in RAM for the BLE stream (exercise changes). */
#define KP_EVENT_CAP 32

#endif /* KP_CONFIG_H */
