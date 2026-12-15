#pragma once
#include <Arduino.h>

// Pins
constexpr int M1_STEP = 12;
constexpr int M1_DIR = 13;
constexpr int M2_STEP = 14;
constexpr int M2_DIR = 27;
constexpr int SERVO = 26;

constexpr int BTN_X = 25;
constexpr int BTN_Y = 33;
constexpr int SW = 34;

// Mechanics
constexpr float STEPS_PER_MM_X = 80.0f;
constexpr float STEPS_PER_MM_Y = 80.0f;

// Intert motors directions
constexpr bool INVERT_X = true;
constexpr bool INVERT_Y = false;

constexpr float DEFAULT_FEED = 1500.0f;
constexpr float RAPID_FEED = 4000.0f;
constexpr uint32_t MIN_STEP_INTERVAL_US = 300;

// servo
constexpr int PEN_UP_ANGLE = 60;
constexpr int PEN_DOWN_ANGLE = 30;
constexpr int PEN_SETTLE_MS = 200;

// Buttons helpers
constexpr uint32_t RESTART_HOLD_MS = 1500;
constexpr uint32_t BUTTON_DEBOUNCE_MS = 30;

// Bed size
constexpr float WORK_W_MM = 2.0f;
constexpr float WORK_H_MM = 2.0f;
constexpr float BACKOFF_MM = 2.0f;

