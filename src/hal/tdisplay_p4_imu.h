#pragma once
// T-Display P4 ICM-20948 accelerometer, used only to tell which way up the
// device is held (Config -> Orientation -> Auto). Gyro and magnetometer stay
// off. Lives on the Wire1 "audio" route (20/21) with the codec and haptic
// driver, so like them it must only be called from the main loop task.

#include <stdint.h>

// Wakes the chip with the accelerometer alone running. Cheap to call again.
bool tdisplayP4ImuBegin();
// Puts the chip back to sleep, its power-on state.
void tdisplayP4ImuSleep();
// One raw sample, +-2 g full scale (16384 per g). False on any bus error.
bool tdisplayP4ImuReadAccel(int16_t &x, int16_t &y, int16_t &z);

// Which way up gravity says the panel is, as a UI_ORIENT_* code (0 landscape,
// 1 portrait, 2 portrait 180), or -1 when it cannot say: lying flat, tilted
// between two, held in the landscape this board does not offer, or no IMU.
// Classifies one sample; see hw_tdisplay_p4.h for the axis mapping.
int tdisplayP4ImuSenseOrientation(int16_t x, int16_t y, int16_t z);
