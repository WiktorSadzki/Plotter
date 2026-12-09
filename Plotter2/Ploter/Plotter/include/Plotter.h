#pragma once
#include <Arduino.h>
#include <ESP32Servo.h>
#include "Config.h"

// Steps
#define STEPS_PER_MM_X 800
#define STEPS_PER_MM_Y 800

class Plotter {
public:
    void begin();

    // Current position in mm, relative to the chosen origin
    float x() const { return posX / STEPS_PER_MM_X; }
    float y() const { return posY / STEPS_PER_MM_Y; }

    // Calibration
    void setOriginX() { posX = 0; }
    void setOriginY() { posY = 0; }
    bool setMaxX();   // false if the pen is not on the positive side of the origin
    bool setMaxY();
    void clearMax() { maxStepsX = 0; maxStepsY = 0; }
    float maxX() const { return maxStepsX / STEPS_PER_MM_X; }
    float maxY() const { return maxStepsY / STEPS_PER_MM_Y; }

    long getMaxStepsX() const { return maxStepsX; }
    long getMaxStepsY() const { return maxStepsY; }

    void restoreCalibration(long mx, long my) {
        posX = 0;
        posY = 0;
        maxStepsX = mx;
        maxStepsY = my;
    }

    // When enabled, jogging stays inside 0..max (max only once it is set)
    void enableLimits(bool on) { limitsOn = on; }

    // One manual step per axis (dx, dy in -1, 0, 1). Returns false if nothing moved.
    bool jogStep(int dx, int dy);

    // Pen
    void penUp() { setPen(false); }
    void penDown() { setPen(true); }
    void togglePen() { setPen(!penIsDown); }

    // Executes one line of G-code. On failure writes a short reason into msg.
    bool runGcode(const char *line, char *msg, size_t msgLen);

private:
    void setPen(bool down, bool force = false);
    void applyStep(int sx, int sy);
    void moveTo(float nx, float ny, float feedMmMin);

    Servo servo;
    long posX = 0;
    long posY = 0;
    long maxStepsX = 0;
    long maxStepsY = 0;
    bool limitsOn = false;
    bool penIsDown = false;
    float feed = DEFAULT_FEED;
};
