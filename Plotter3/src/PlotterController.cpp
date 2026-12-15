#include "PlotterController.h"

#include "Bluetooth.h"
#include "Button.h"
#include "Config.h"
#include "Plotter.h"

PlotterController::PlotterController(Bluetooth &bluetooth, Plotter &plotter,
                                     Button &buttonX, Button &buttonY,
                                     Button &buttonSwitch)
    : bluetooth(bluetooth),
      plotter(plotter),
      btnX(buttonX),
      btnY(buttonY),
      btnSw(buttonSwitch) {}

bool PlotterController::jobActive() const {
    return mode == Mode::READY && millis() - lastJobMs < 1500;
}

void PlotterController::startCalibration() {
    mode = Mode::CAL_ORIGIN;
    xDone = false;
    yDone = false;

    bluetooth.setAccepting(false);
    plotter.clearMax();
    plotter.enableLimits(false);
    plotter.penUp();

    Serial.println();
    Serial.println("CALIBRATION 1/2: move the pen to 0,0 with 'jx N' / 'jy N'.");
    Serial.println("  BTN_X or 'origin' sets X = 0 and Y = 0.");
}

void PlotterController::startMaxStage() {
    mode = Mode::CAL_MAX;
    xDone = false;
    yDone = false;

    plotter.enableLimits(true);

    Serial.println();
    Serial.println("CALIBRATION 2/2: move the pen to the far corner.");
    Serial.println("  BTN_X / BTN_Y or 'max' stores the maximum.");
}

void PlotterController::startReady() {
    mode = Mode::READY;

    plotter.penUp();
    bluetooth.setAccepting(true);

    Serial.println();
    Serial.printf("READY. Work area: %.1f x %.1f mm\n", plotter.maxX(), plotter.maxY());
    Serial.println("Enter these values as field width and height on the web page.");
    Serial.println("Hold BTN_X + BTN_Y to calibrate manually, 'home' to re-home.");
}

void PlotterController::startHoming() {
    mode = Mode::HOMING;
    xDone = false;
    yDone = false;
    homeX = 0;
    homeY = 0;

    bluetooth.setAccepting(false);
    plotter.clearMax();
    plotter.enableLimits(false);
    plotter.penUp();

    Serial.println();
    Serial.println("HOMING: driving X and Y towards the buttons...");
}

void PlotterController::handleHoming() {
    if (mode != Mode::HOMING) return;

    const long limX = lroundf(WORK_W_MM * 1.5f * STEPS_PER_MM_X);
    const long limY = lroundf(WORK_H_MM * 1.5f * STEPS_PER_MM_Y);

    for (int i = 0; i < 40 && !(xDone && yDone); i++) {
        int dx = 0;
        int dy = 0;

        if (!xDone) {
            if (btnX.rawDown()) {
                xDone = true;
                Serial.println("X home reached");
            } else if (++homeX > limX) {
                Serial.println("X home NOT found, manual calibration");
                startCalibration();
                return;
            } else {
                dx = -1;
            }
        }

        if (!yDone) {
            if (btnY.rawDown()) {
                yDone = true;
                Serial.println("Y home reached");
            } else if (++homeY > limY) {
                Serial.println("Y home NOT found, manual calibration");
                startCalibration();
                return;
            } else {
                dy = -1;
            }
        }

        if (dx || dy) plotter.jogStep(dx, dy);
    }

    if (xDone && yDone) {
        long bx = lroundf(BACKOFF_MM * STEPS_PER_MM_X);
        long by = lroundf(BACKOFF_MM * STEPS_PER_MM_Y);
        long n = bx > by ? bx : by;
        for (long k = 0; k < n; k++) {
            plotter.jogStep(k < bx ? 1 : 0, k < by ? 1 : 0);
        }

        plotter.restoreCalibration(
            lroundf(WORK_W_MM * STEPS_PER_MM_X),
            lroundf(WORK_H_MM * STEPS_PER_MM_Y));
        plotter.enableLimits(true);

        lastMoveMs = millis();
        startReady();
    }
}

void PlotterController::setOrigin(bool setX, bool setY) {
    if (setX) {
        plotter.setOriginX();
        xDone = true;
        Serial.println("X origin set");
    }
    if (setY) {
        plotter.setOriginY();
        yDone = true;
        Serial.println("Y origin set");
    }
    if (mode == Mode::CAL_ORIGIN && xDone && yDone) startMaxStage();
}

void PlotterController::setMax(bool setX, bool setY) {
    if (setX) {
        if (plotter.setMaxX()) {
            xDone = true;
            Serial.printf("Max X = %.1f mm\n", plotter.maxX());
        } else {
            Serial.println("Max X must be on the positive side of the origin");
        }
    }
    if (setY) {
        if (plotter.setMaxY()) {
            yDone = true;
            Serial.printf("Max Y = %.1f mm\n", plotter.maxY());
        } else {
            Serial.println("Max Y must be on the positive side of the origin");
        }
    }
    if (mode == Mode::CAL_MAX && xDone && yDone) startReady();
}

void PlotterController::handleButtons() {
    btnX.update();
    btnY.update();
    btnSw.update();

    if (mode != Mode::HOMING && btnX.isDown() && btnY.isDown()) {
        if (!bothSince) bothSince = millis();

        if (restartArmed && millis() - bothSince >= RESTART_HOLD_MS) {
            restartArmed = false;
            btnX.wasPressed();
            btnY.wasPressed();
            startCalibration();
            return;
        }
    } else {
        bothSince = 0;
        restartArmed = true;
    }

    bool px = btnX.wasPressed();
    bool py = btnY.wasPressed();

    if (btnSw.wasPressed() && !jobActive() && mode != Mode::HOMING) {
        plotter.togglePen();
    }

    if (mode == Mode::CAL_ORIGIN) setOrigin(px, py);
    else if (mode == Mode::CAL_MAX) setMax(px, py);
}

void PlotterController::handleGcode() {
    if (mode != Mode::READY) return;

    char line[BT_LINE_MAX];
    if (!bluetooth.nextCommand(line)) return;

    digitalWrite(LED_BUILTIN, HIGH);

    char err[48] = "";
    bool ok = plotter.runGcode(line, err, sizeof(err));

    if (ok) {
        Serial.printf("> %s\n", line);
    } else {
        Serial.printf("! %s (%s)\n", line, err);
    }

    lastJobMs = millis();
    lastMoveMs = lastJobMs;
}

void PlotterController::updateLed() {
    bool on;

    if (mode != Mode::READY) {
        on = (millis() / 250) % 2 == 0;
    } else {
        on = millis() - lastMoveMs < 1000;
    }

    digitalWrite(LED_BUILTIN, on ? HIGH : LOW);
}

void PlotterController::markMove() {
    lastMoveMs = millis();
}
