#pragma once

#include <Arduino.h>

class Bluetooth;
class Plotter;
class Button;

class PlotterController {
public:
    enum class Mode { CAL_ORIGIN, CAL_MAX, HOMING, READY };

    PlotterController(Bluetooth &bluetooth, Plotter &plotter,
                      Button &buttonX, Button &buttonY, Button &buttonSwitch);

    void startCalibration();
    void startHoming();
    void setOrigin(bool setX, bool setY);
    void setMax(bool setX, bool setY);

    void handleButtons();
    void handleHoming();
    void handleGcode();
    void updateLed();
    void markMove();

private:
    void startMaxStage();
    void startReady();
    bool jobActive() const;

    Bluetooth &bluetooth;
    Plotter &plotter;
    Button &btnX;
    Button &btnY;
    Button &btnSw;

    Mode mode = Mode::CAL_ORIGIN;
    bool xDone = false;
    bool yDone = false;
    long homeX = 0;
    long homeY = 0;
    uint32_t lastMoveMs = 0;
    uint32_t lastJobMs = 0;
    uint32_t bothSince = 0;
    bool restartArmed = true;
};
