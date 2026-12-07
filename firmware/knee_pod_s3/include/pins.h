/* Pin map for the Waveshare ESP32-C3-Zero (ESP32-C3FH4: 4 MB in-package flash,
 * 400 KB SRAM, no PSRAM, single core 160 MHz). All boards in the kit are C3-Zeros
 * (confirmed on the bench 2026-11-25: esptool reports ESP32-C3 QFN32 rev v0.4,
 * embedded 4 MB flash). The project directory keeps its old "s3" name.
 *
 * Broken out on the C3-Zero: GPIO0..GPIO10 and GPIO18..GPIO21 (15 GPIOs).
 * GPIO12..GPIO17 are used by the in-package flash and are not broken out.
 *
 * Avoided on purpose:
 *   GPIO2, GPIO8, GPIO9   strapping pins (GPIO9 is also the on-board BOOT button)
 *   GPIO10                on-board WS2812 RGB LED (used as the status LED)
 *   GPIO18, GPIO19        native USB D-/D+ (serial and flashing)
 *   GPIO21                UART0 TX: the ROM boot log drives it at power-up, so a
 *                         button to GND there could short a driven output
 *
 * ADC: only ADC1 (GPIO0..GPIO4) is used, because ADC2 cannot be read while
 * Wi-Fi/ESP-NOW is active.
 *
 * Sources: Waveshare wiki (RGB LED on GPIO10, BOOT on GPIO9, GPIO12-17 not exposed,
 * 5V pad input 3.7-6 V, UART0 TX GPIO21 / RX GPIO20). The pad layout is only in the
 * wiki's pinout image: VERIFY every pad against the board silkscreen before soldering.
 */
#ifndef KNEE_POD_PINS_H
#define KNEE_POD_PINS_H

/* MPU6050 (GY-521) on I2C. AD0 is strapped LOW on thigh (0x68), HIGH on shank (0x69).
 * External 4.7 k pull-ups to 3V3 are on most GY-521 boards; do not add more. */
#define PIN_I2C_SDA 1
#define PIN_I2C_SCL 3

/* microSD on SPI (FSPI default pins on the C3). Thigh pod only. 3.3 V card module. */
#define PIN_SD_SCK 4
#define PIN_SD_MISO 5
#define PIN_SD_MOSI 6
#define PIN_SD_CS 7

/* Tactile button to GND, internal pull-up. Thigh pod only. GPIO20 is UART0 RX: an
 * input during boot, so a press at power-up is harmless. Serial runs over native USB. */
#define PIN_BUTTON 20

/* Battery sense: BAT+ -> 100 k -> ADC node -> 100 k -> GND (halves 4.2 V to 2.1 V).
 * ADC1_CH0. The divider is the only thing on this node. */
#define PIN_BATTERY_ADC 0
#define BATTERY_DIVIDER_RATIO 2.0f

/* On-board WS2812 RGB LED (ESP32-C3-Zero: GPIO10), driven with rgbLedWrite(). */
#define PIN_RGB_LED 10

#endif /* KNEE_POD_PINS_H */
