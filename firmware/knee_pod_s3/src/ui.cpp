#include "ui.h"

#include <Arduino.h>
#include <math.h>

#include "config.h"
#include "pins.h"

void ui_begin(void) {
    analogSetPinAttenuation(PIN_BATTERY_ADC, ADC_11db); /* up to ~2.5 V at the pin */
    ui_led(0, 0, 0);
}

void ui_led(uint8_t r, uint8_t g, uint8_t b) {
    /* Dimmed (config.h KP_LED_SHIFT): still readable indoors, less current. */
    rgbLedWrite(PIN_RGB_LED, r >> KP_LED_SHIFT, g >> KP_LED_SHIFT, b >> KP_LED_SHIFT);
}

float ui_battery_volts(void) {
    int mv = analogReadMilliVolts(PIN_BATTERY_ADC);
    if (mv <= 0) return NAN;
    float v = (float)mv / 1000.0f * BATTERY_DIVIDER_RATIO;
    if (v < KP_BATTERY_SENSE_MIN_V) return NAN; /* no divider fitted: GPIO 0 floats */
    return v;
}
