/* RGB status LED and battery sense. Shared by both pods. There is no button: the
 * only input is the slide switch on the battery line. */
#ifndef KP_UI_H
#define KP_UI_H

#include <stdint.h>

/* Configures the LED and the battery ADC. */
void ui_begin(void);

/* Writes the RGB LED (WS2812 on GPIO10). Values 0..255. */
void ui_led(uint8_t r, uint8_t g, uint8_t b);

/* Battery voltage at BAT+ (divider already undone). NAN if the read failed. */
float ui_battery_volts(void);

#endif /* KP_UI_H */
