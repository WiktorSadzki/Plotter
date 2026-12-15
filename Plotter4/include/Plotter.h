#pragma once
#include <Arduino.h>
#include <ESP32Servo.h>
#include "Config.h"

class Plotter {
public:
    void begin();

    float x() const { return posX / STEPS_PER_MM_X; }
    float y() const { return posY / STEPS_PER_MM_Y; }

    void setOriginX() { posX = 0; }
    void setOriginY() { posY = 0; }
    bool setMaxX();
    bool setMaxY();
    void clearMax() { maxStepsX = 0; maxStepsY = 0; }
    float maxX() const { return maxStepsX / STEPS_PER_MM_X; }
    float maxY() const { return maxStepsY / STEPS_PER_MM_Y; }

    void restoreCalibration(long mx, long my) {
        posX = 0;
        posY = 0;
        maxStepsX = mx;
        maxStepsY = my;
    }

    void enableLimits(bool on) { limitsOn = on; }

    bool jogStep(int dx, int dy);

    // Pen
    void penUp() { setPen(false); }
    void penDown() { setPen(true); }
    void togglePen() { setPen(!penIsDown); }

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
