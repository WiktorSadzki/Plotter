#pragma once
#include <Arduino.h>

// ---------------- Pins ----------------
constexpr int M1_STEP = 12;
constexpr int M1_DIR = 13;
constexpr int M2_STEP = 14;
constexpr int M2_DIR = 27;
constexpr int SERVO = 26;

constexpr int BTN_X = 25;
constexpr int BTN_Y = 33;

constexpr int VRX = 32;
constexpr int VRY = 35;
constexpr int SW = 34;   // input only, needs an external pull-up (most joystick modules have one)

// On-board LED (GPIO2 on the DOIT DevKit V1) is LED_BUILTIN

// ---------------- Mechanics (TUNE THESE) ----------------
// Example: 200 steps/rev * 16 microsteps / (2 mm belt pitch * 20 teeth) = 80 steps/mm
constexpr float STEPS_PER_MM_X = 80.0f;
constexpr float STEPS_PER_MM_Y = 80.0f;

// Flip if an axis moves the wrong way
constexpr bool INVERT_X = true;
constexpr bool INVERT_Y = false;

constexpr float DEFAULT_FEED = 1500.0f;          // mm/min, used for G1 until an F word arrives
constexpr float RAPID_FEED = 4000.0f;            // mm/min, used for G0
constexpr uint32_t MIN_STEP_INTERVAL_US = 300;   // speed limit, raise it if the motors stall
constexpr uint32_t STEP_PULSE_US = 5;            // A4988 needs >= 1 us, DRV8825 >= 2 us

// ---------------- Pen servo (TUNE THESE) ----------------
constexpr int PEN_UP_ANGLE = 60;
constexpr int PEN_DOWN_ANGLE = 30;
constexpr int PEN_SETTLE_MS = 200;

// ---------------- Joystick ----------------
constexpr int JOY_DEADZONE = 400;                // out of 2048
constexpr bool JOY_INVERT_X = false;             // flip if the stick moves the pen the wrong way
constexpr bool JOY_INVERT_Y = false;
constexpr uint32_t JOG_SLOW_US = 2000;           // step interval at small deflection
constexpr uint32_t JOG_FAST_US = 400;            // step interval at full deflection
constexpr int JOY_MAX = 2000;
constexpr float JOY_CURVE = 2.0f;
constexpr float JOY_EMA = 0.2f;
constexpr float JOY_AXIS_LOCK = 0.4f;
constexpr bool JOY_SWAP_XY = false;
constexpr bool JOY_DEBUG = true;
constexpr uint32_t JOY_DEBUG_MS = 100;


// ---------------- Misc ----------------
constexpr uint32_t RESTART_HOLD_MS = 1500;       // hold BTN_X + BTN_Y this long to recalibrate

