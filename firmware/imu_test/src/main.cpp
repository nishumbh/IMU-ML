/* IMU bench test for one knee pod.
 *
 * Checks, in order, and prints a plain PASS / FAIL line for each:
 *   1. I2C bus: lists every device that answers on SDA GPIO1 / SCL GPIO3.
 *   2. Chip ID: reads WHO_AM_I at 0x68 (AD0 to GND, thigh) or 0x69 (AD0 to 3V3, shank).
 *      The pod firmware only accepts 0x68 (a real MPU6050). Some cheap boards carry a
 *      different chip and report another value: this test still reads them.
 *   3. Live readings, 5 times a second: acceleration in g, rotation in deg/s, temperature.
 *   4. Every 5 s, a still-test summary: lying still, total acceleration should be about
 *      1.00 g and every rotation close to 0.
 *
 * Self-contained: it does not use the pod firmware's IMU driver, so a pass here means
 * the sensor and wires are fine, whatever the firmware does.
 */
#include <Arduino.h>
#include <Wire.h>

namespace {
constexpr int PIN_SDA = 1;  /* same pins as the pod firmware (include/pins.h) */
constexpr int PIN_SCL = 3;

constexpr uint8_t REG_GYRO_CONFIG = 0x1B;
constexpr uint8_t REG_ACCEL_CONFIG = 0x1C;
constexpr uint8_t REG_ACCEL_XOUT_H = 0x3B;
constexpr uint8_t REG_PWR_MGMT_1 = 0x6B;
constexpr uint8_t REG_WHO_AM_I = 0x75;

constexpr float ACCEL_LSB_PER_G = 16384.0f;  /* +-2 g range */
constexpr float GYRO_LSB_PER_DPS = 131.0f;   /* +-250 deg/s range */

uint8_t g_addr = 0;  /* address of the IMU found, 0 if none */

bool write_reg(uint8_t reg, uint8_t value) {
    Wire.beginTransmission(g_addr);
    Wire.write(reg);
    Wire.write(value);
    return Wire.endTransmission() == 0;
}

/* Why the last read failed, for the report. */
int g_last_tx = 0;     /* endTransmission result: 0 ok, 2 address NACK, 3 data NACK, 5 timeout */
int g_last_got = 0;    /* bytes the IMU actually sent */

bool read_regs(uint8_t addr, uint8_t reg, uint8_t *buf, size_t n) {
    Wire.beginTransmission(addr);
    Wire.write(reg);
    g_last_tx = Wire.endTransmission(false);
    g_last_got = 0;
    if (g_last_tx != 0) return false;
    g_last_got = Wire.requestFrom(addr, (uint8_t)n);
    if (g_last_got != (int)n) return false;
    for (size_t i = 0; i < n; ++i) buf[i] = (uint8_t)Wire.read();
    return true;
}

/* Same register reads, one byte at a time (some boards fail long reads). */
bool read_regs_bytewise(uint8_t addr, uint8_t reg, uint8_t *buf, size_t n) {
    for (size_t i = 0; i < n; ++i) {
        if (!read_regs(addr, reg + i, &buf[i], 1)) return false;
    }
    return true;
}

bool g_bytewise = false;
int g_restarts = 0;      /* times the IMU was found asleep again */   /* set when 14-byte reads fail but 1-byte reads work */

const char *chip_name(uint8_t who) {
    switch (who) {
    case 0x68: return "MPU6050 (what the pod firmware expects)";
    case 0x70: return "MPU6500";
    case 0x71: return "MPU9250";
    case 0x73: return "MPU9255";
    case 0x98: return "ICM-20689";
    default:   return "unknown chip";
    }
}

int scan_bus(void) {
    Serial.println("\n[1] I2C scan on SDA=GPIO1, SCL=GPIO3");
    int found = 0;
    for (uint8_t a = 1; a < 127; ++a) {
        Wire.beginTransmission(a);
        if (Wire.endTransmission() == 0) {
            Serial.printf("    device at 0x%02X\n", a);
            found++;
        }
    }
    if (found == 0) {
        Serial.println("    FAIL: nothing answered.");
        Serial.println("    Check: VCC to 3V3, GND to GND, SDA to GPIO1, SCL to GPIO3,");
        Serial.println("    SDA and SCL not swapped, solder joints shiny and not touching.");
    }
    return found;
}

bool find_imu(void) {
    Serial.println("\n[2] Chip ID (WHO_AM_I)");
    const uint8_t candidates[2] = {0x68, 0x69};
    for (uint8_t a : candidates) {
        uint8_t who = 0;
        if (!read_regs(a, REG_WHO_AM_I, &who, 1)) continue;
        g_addr = a;
        Serial.printf("    IMU at 0x%02X (%s), WHO_AM_I = 0x%02X: %s\n", a,
                      a == 0x68 ? "AD0 to GND: thigh" : "AD0 to 3V3: shank", who,
                      chip_name(who));
        if (who == 0x68) {
            Serial.println("    PASS");
        } else {
            Serial.println("    WARNING: not a genuine MPU6050 ID. This test still reads it,");
            Serial.println("    but the pod firmware will refuse it (imu_mpu6050.cpp).");
        }
        return true;
    }
    Serial.println("    FAIL: no IMU at 0x68 or 0x69.");
    Serial.println("    If the scan found another address, the wiring works but that is not");
    Serial.println("    the IMU. If the scan found nothing, fix the wiring first.");
    return false;
}

bool start_imu(void) {
    bool ok = write_reg(REG_PWR_MGMT_1, 0x01)  /* wake up, gyro clock */
           && write_reg(REG_ACCEL_CONFIG, 0x00)  /* +-2 g */
           && write_reg(REG_GYRO_CONFIG, 0x00);  /* +-250 deg/s */
    delay(100);
    return ok;
}

/* Still-test running totals, reset every 5 s. */
float s_amag = 0, s_gmax = 0;
int s_n = 0, s_fail = 0;
uint32_t s_start = 0;
}  // namespace

void setup() {
    Serial.begin(115200);
    uint32_t t0 = millis();
    while (!Serial && millis() - t0 < 3000) delay(10);  /* wait for the USB monitor */
    delay(500);
    Serial.println("\n=== Knee pod IMU test ===");

    Wire.begin(PIN_SDA, PIN_SCL, 100000);
    scan_bus();
    if (!find_imu()) {
        Serial.println("\nStopped. Fix the problem above, then press RESET.");
        return;
    }
    if (!start_imu()) {
        Serial.println("    FAIL: the IMU answered but would not take settings.");
        g_addr = 0;
        return;
    }
    Serial.println("\n[3] Live readings (lay the pod flat and still, then move it)");
    Serial.println("    accel g: x      y      z   |a|   gyro deg/s: x      y      z    temp C");
    s_start = millis();
}

void loop() {
    if (g_addr == 0) {
        delay(5000);
        Serial.println("\n--- repeating the check ---");
        scan_bus();
        if (find_imu() && start_imu()) {
            Serial.println("\n[3] Live readings");
            s_start = millis();
        } else {
            g_addr = 0;
        }
        return;
    }

    uint8_t b[14];
    bool ok = g_bytewise ? read_regs_bytewise(g_addr, REG_ACCEL_XOUT_H, b, sizeof b)
                         : read_regs(g_addr, REG_ACCEL_XOUT_H, b, sizeof b);
    if (!ok && !g_bytewise) {
        int tx = g_last_tx, got = g_last_got;
        if (read_regs_bytewise(g_addr, REG_ACCEL_XOUT_H, b, sizeof b)) {
            Serial.printf("    14-byte read failed (tx=%d, got %d bytes) but 1-byte reads work:"
                          " switching to 1-byte reads\n", tx, got);
            g_bytewise = true;
            ok = true;
        }
    }
    if (!ok) {
        Serial.printf("    read FAILED: tx=%d (0 ok, 2 no answer, 3 data refused, 5 timeout),"
                      " got %d bytes\n", g_last_tx, g_last_got);
        s_fail++;
        if (millis() - s_start >= 5000) {
            Serial.printf("\n[4] Last 5 s: every read failed (%d). IMU at 0x%02X.\n\n", s_fail, g_addr);
            s_fail = 0;
            s_start = millis();
        }
        if (s_fail % 10 == 1) {
            uint8_t who = 0;
            bool w = read_regs(g_addr, REG_WHO_AM_I, &who, 1);
            Serial.printf("    re-check: WHO_AM_I at 0x%02X %s 0x%02X\n", g_addr,
                          w ? "still reads" : "no longer answers, last value", who);
            if (!w) scan_bus();
        }
        delay(200);
        return;
    }
    auto s16 = [&](int i) { return (int16_t)((b[i] << 8) | b[i + 1]); };
    float ax = s16(0) / ACCEL_LSB_PER_G, ay = s16(2) / ACCEL_LSB_PER_G, az = s16(4) / ACCEL_LSB_PER_G;
    float temp = s16(6) / 340.0f + 36.53f;
    float gx = s16(8) / GYRO_LSB_PER_DPS, gy = s16(10) / GYRO_LSB_PER_DPS, gz = s16(12) / GYRO_LSB_PER_DPS;
    float amag = sqrtf(ax * ax + ay * ay + az * az);
    float gmax = fmaxf(fabsf(gx), fmaxf(fabsf(gy), fabsf(gz)));

    Serial.printf("          %6.2f %6.2f %6.2f %5.2f            %7.1f %7.1f %7.1f   %5.1f\n",
                  ax, ay, az, amag, gx, gy, gz, temp);

    s_amag += amag;
    s_gmax = fmaxf(s_gmax, gmax);
    s_n++;
    if (millis() - s_start >= 5000) {
        float avg = s_n ? s_amag / s_n : 0;
        uint8_t who = 0, pwr = 0xFF;
        read_regs(g_addr, REG_WHO_AM_I, &who, 1);
        bool pwr_ok = read_regs(g_addr, REG_PWR_MGMT_1, &pwr, 1);
        Serial.printf("\n    power register = 0x%02X%s\n", pwr,
                      !pwr_ok ? " (read failed)"
                      : (pwr & 0x40) ? "  -> ASLEEP: the IMU restarted since it was woken"
                                       " (power dropped). Waking it again."
                                     : "  -> awake, as set");
        if (pwr_ok && (pwr & 0x40)) { start_imu(); g_restarts++; }
        Serial.printf("    IMU restarts seen so far: %d\n", g_restarts);
        Serial.printf("\n[4] IMU at 0x%02X, WHO_AM_I 0x%02X (%s)%s\n", g_addr, who, chip_name(who),
                      g_bytewise ? ", 1-byte reads" : "");
        Serial.printf("    Last 5 s: average |a| = %.2f g, largest rotation = %.1f deg/s,"
                      " failed reads = %d\n", avg, s_gmax, s_fail);
        if (s_n && fabsf(avg) < 0.01f) {
            Serial.println("    FAIL: all zeros. The chip is asleep or the readings are not real.");
        } else if (s_gmax < 5.0f && avg > 0.9f && avg < 1.1f) {
            Serial.println("    PASS: still and reading 1 g of gravity. Now move it: numbers should change.");
        } else if (s_gmax >= 5.0f) {
            Serial.println("    (it was moving; keep it still for 5 s for the still test)");
        } else {
            Serial.println("    CHECK: |a| should be close to 1.00 g when still. Far off means a bad sensor.");
        }
        Serial.println();
        s_amag = s_gmax = 0;
        s_n = s_fail = 0;
        s_start = millis();
    }
    delay(200);
}
