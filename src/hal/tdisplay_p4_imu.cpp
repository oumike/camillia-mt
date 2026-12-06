// T-Display P4 ICM-20948 accelerometer. See tdisplay_p4_imu.h.
//
// Address and bus from LilyGO's lilygo_device_driver t_display_p4_config.h
// (icm20948::kI2cAddress 0x68 on i2c::kPort2, 20/21). Registers from the
// ICM-20948 datasheet (DS-000189), user bank 0.
#include "tdisplay_p4_imu.h"

#include <Arduino.h>
#include <Wire.h>

#include "hw_tdisplay_p4.h"
#include "tdisplay_p4_io.h"

namespace {

constexpr uint8_t REG_WHO_AM_I     = 0x00;   // reads 0xEA
constexpr uint8_t REG_PWR_MGMT_1   = 0x06;   // [6] sleep, [2:0] clock source
constexpr uint8_t REG_PWR_MGMT_2   = 0x07;   // [5:3] accel off, [2:0] gyro off
constexpr uint8_t REG_ACCEL_XOUT_H = 0x2D;   // X, Y, Z, big-endian pairs
constexpr uint8_t REG_BANK_SEL     = 0x7F;   // [5:4] user bank

constexpr uint8_t kWhoAmI       = 0xEA;
constexpr uint8_t kPwr1Awake    = 0x01;      // auto clock, sleep clear
constexpr uint8_t kPwr1Asleep   = 0x41;      // the power-on value
constexpr uint8_t kPwr2AccelOnly = 0x07;     // all gyro axes off

bool s_awake = false;
// After a failed wake, the loop's polling waits this long before trying again,
// and only the first failure is logged.
constexpr uint32_t kRetryMs = 10000;
bool s_failedOnce = false;
uint32_t s_failedAtMs = 0;

TwoWire &bus() { return tdisplayP4I2c1(TDISPLAY_P4_I2C1_AUDIO); }

bool imuWrite(uint8_t reg, uint8_t val) {
    TwoWire &w = bus();
    w.beginTransmission(TDISPLAY_P4_IMU_ADDR);
    w.write(reg);
    w.write(val);
    return w.endTransmission() == 0;
}

bool imuReadN(uint8_t reg, uint8_t *data, size_t len) {
    TwoWire &w = bus();
    w.beginTransmission(TDISPLAY_P4_IMU_ADDR);
    w.write(reg);
    if (w.endTransmission(false) != 0) return false;
    if (w.requestFrom((uint8_t)TDISPLAY_P4_IMU_ADDR, len) != len) return false;
    for (size_t i = 0; i < len; i++) data[i] = (uint8_t)w.read();
    return true;
}

} // namespace

static bool wakeFailed(const char *why, uint8_t id) {
    if (!s_failedOnce) Serial.printf("[imu] ICM-20948 %s (0x%02X)\n", why, id);
    s_failedOnce = true;
    s_failedAtMs = millis();
    return false;
}

bool tdisplayP4ImuBegin() {
    if (s_awake) return true;
    if (s_failedOnce && millis() - s_failedAtMs < kRetryMs) return false;
    // Bank 0 holds everything used here; a previous session may have left
    // another selected.
    if (!imuWrite(REG_BANK_SEL, 0x00)) return wakeFailed("not answering", 0);
    uint8_t id = 0;
    if (!imuReadN(REG_WHO_AM_I, &id, 1) || id != kWhoAmI) {
        return wakeFailed("unexpected WHO_AM_I", id);
    }
    if (!imuWrite(REG_PWR_MGMT_1, kPwr1Awake)) return wakeFailed("wake failed", 0);
    delay(2);
    if (!imuWrite(REG_PWR_MGMT_2, kPwr2AccelOnly)) return wakeFailed("config failed", 0);
    // Accelerometer start-up time is 20 ms (datasheet table 2).
    delay(25);
    s_awake = true;
    Serial.println("[imu] ICM-20948 accelerometer on");
    return true;
}

void tdisplayP4ImuSleep() {
    if (!s_awake) return;
    (void)imuWrite(REG_PWR_MGMT_1, kPwr1Asleep);
    s_awake = false;
}

bool tdisplayP4ImuReadAccel(int16_t &x, int16_t &y, int16_t &z) {
    uint8_t b[6];
    if (!s_awake || !imuReadN(REG_ACCEL_XOUT_H, b, sizeof(b))) return false;
    x = (int16_t)((b[0] << 8) | b[1]);
    y = (int16_t)((b[2] << 8) | b[3]);
    z = (int16_t)((b[4] << 8) | b[5]);
    return true;
}

int tdisplayP4ImuSenseOrientation(int16_t x, int16_t y, int16_t z) {
    (void)z;
    const int32_t axes[2] = {x, y};
    // Gravity along the panel's long side (portrait) and short side (landscape),
    // signed so that positive is "this side up".
    const int32_t lng = axes[TDISPLAY_P4_IMU_PORTRAIT_AXIS] * TDISPLAY_P4_IMU_PORTRAIT_SIGN;
    const int32_t shrt = axes[1 - TDISPLAY_P4_IMU_PORTRAIT_AXIS] * TDISPLAY_P4_IMU_LANDSCAPE_SIGN;
    const int32_t aLng = lng < 0 ? -lng : lng;
    const int32_t aShrt = shrt < 0 ? -shrt : shrt;

    // At least half a g in the panel's plane (about 30 degrees up from flat),
    // and one axis clearly ahead of the other so a diagonal hold does not
    // flicker between two answers.
    constexpr int32_t kMin = 16384 / 2;
    if (aLng >= kMin && aLng * 2 >= aShrt * 3) return lng > 0 ? 1 : 2;
    if (aShrt >= kMin && aShrt * 2 >= aLng * 3) return shrt > 0 ? 0 : -1;
    return -1;
}
