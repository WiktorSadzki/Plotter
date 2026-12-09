#include <Arduino.h>

#include "Config.h"
#include "Bluetooth.h"
#include "Plotter.h"

Bluetooth bluetooth;
Plotter plotter;

// Work area measured from the home buttons
constexpr float WORK_W_MM  = 285;
constexpr float WORK_H_MM  = 225;
constexpr float BACKOFF_MM = 2;     // release the buttons after homing


class Button {
public:
    Button(uint8_t pin, bool pullup) : pin(pin), pullup(pullup) {}

    void begin() { pinMode(pin, pullup ? INPUT_PULLUP : INPUT); }

    void update() {
        bool raw = digitalRead(pin) == LOW;
        uint32_t now = millis();

        if (raw != lastRaw) {
            lastRaw = raw;
            lastChange = now;
        }

        if (now - lastChange >= 30 && raw != down) {
            down = raw;
            if (down) pressed = true;
        }
    }

    bool isDown() const { return down; }

    // Immediate read, no debounce (used for homing)
    bool rawDown() const { return digitalRead(pin) == LOW; }

    bool wasPressed() {
        bool p = pressed;
        pressed = false;
        return p;
    }

private:
    uint8_t pin;
    bool pullup;
    bool lastRaw = false;
    bool down = false;
    bool pressed = false;
    uint32_t lastChange = 0;
};

Button btnX(BTN_X, true);
Button btnY(BTN_Y, true);
Button btnSw(SW, false);


enum class Mode { CAL_ORIGIN, CAL_MAX, HOMING, READY };

Mode mode = Mode::CAL_ORIGIN;
bool xDone = false;
bool yDone = false;

long homeX = 0;
long homeY = 0;

uint32_t lastMoveMs = 0;
uint32_t lastJobMs = 0;
uint32_t bothSince = 0;
bool restartArmed = true;


bool jobActive() {
    return mode == Mode::READY && millis() - lastJobMs < 1500;
}


void startCalibration() {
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

void startMaxStage() {
    mode = Mode::CAL_MAX;
    xDone = false;
    yDone = false;

    plotter.enableLimits(true);

    Serial.println();
    Serial.println("CALIBRATION 2/2: move the pen to the far corner.");
    Serial.println("  BTN_X / BTN_Y or 'max' stores the maximum.");
}

void startReady() {
    mode = Mode::READY;

    plotter.penUp();
    bluetooth.setAccepting(true);

    Serial.println();
    Serial.printf("READY. Work area: %.1f x %.1f mm\n", plotter.maxX(), plotter.maxY());
    Serial.println("Enter these values as field width and height on the web page.");
    Serial.println("Hold BTN_X + BTN_Y to calibrate manually, 'home' to re-home.");
}

void startHoming() {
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

// Runs a few steps per loop() so serial/BLE stay responsive
void handleHoming() {
    if (mode != Mode::HOMING) return;

    const long limX = lroundf(WORK_W_MM * 1.5f * STEPS_PER_MM_X);
    const long limY = lroundf(WORK_H_MM * 1.5f * STEPS_PER_MM_Y);

    for (int i = 0; i < 40 && !(xDone && yDone); i++) {
        int dx = 0, dy = 0;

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
        // Back off the switches; this spot becomes 0,0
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


void setOrigin(bool sx, bool sy) {
    if (sx) {
        plotter.setOriginX();
        xDone = true;
        Serial.println("X origin set");
    }
    if (sy) {
        plotter.setOriginY();
        yDone = true;
        Serial.println("Y origin set");
    }
    if (mode == Mode::CAL_ORIGIN && xDone && yDone) startMaxStage();
}

void setMax(bool sx, bool sy) {
    if (sx) {
        if (plotter.setMaxX()) {
            xDone = true;
            Serial.printf("Max X = %.1f mm\n", plotter.maxX());
        } else {
            Serial.println("Max X must be on the positive side of the origin");
        }
    }
    if (sy) {
        if (plotter.setMaxY()) {
            yDone = true;
            Serial.printf("Max Y = %.1f mm\n", plotter.maxY());
        } else {
            Serial.println("Max Y must be on the positive side of the origin");
        }
    }
    if (mode == Mode::CAL_MAX && xDone && yDone) startReady();
}


void handleButtons() {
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


void handleGcode() {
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


void updateLed() {
    bool on;

    if (mode != Mode::READY) {
        on = (millis() / 250) % 2 == 0;
    } else {
        on = millis() - lastMoveMs < 1000;
    }

    digitalWrite(LED_BUILTIN, on ? HIGH : LOW);
}


void testMotor(int stepPin, int dirPin, const char *name) {
    for (int d = 0; d < 2; d++) {
        Serial.printf("Raw test %s: %s\n", name, d == 0 ? "forward" : "backward");
        digitalWrite(dirPin, d == 0 ? HIGH : LOW);
        delayMicroseconds(20);
        for (int i = 0; i < 800; i++) {
            digitalWrite(stepPin, HIGH);
            delayMicroseconds(800);
            digitalWrite(stepPin, LOW);
            delayMicroseconds(800);
        }
        delay(300);
    }
    Serial.println("Raw test done (position tracking is not updated).");
}

void jog(bool xAxis, long n) {
    int dir = n >= 0 ? 1 : -1;
    long count = labs(n);
    for (long i = 0; i < count; i++) {
        bool moved = xAxis ? plotter.jogStep(dir, 0) : plotter.jogStep(0, dir);
        if (!moved) {
            Serial.println("Stopped by limit");
            break;
        }
        if ((i & 0xFF) == 0) yield();
    }
    lastMoveMs = millis();
    Serial.printf("pos X=%.2f Y=%.2f mm\n", plotter.x(), plotter.y());
}

void runLine(const char *line) {
    char err[48] = "";
    bool ok = plotter.runGcode(line, err, sizeof(err));
    if (!ok) Serial.printf("! %s (%s)\n", line, err);
    lastMoveMs = millis();
}

void printHelp() {
    Serial.println("home            drive to the buttons and set 0,0");
    Serial.println("jx N / jy N     jog N steps on X or Y (negative = other way)");
    Serial.println("go X Y          move to X,Y in mm (pen as it is)");
    Serial.println("sq S            pen-up square of side S mm from current origin");
    Serial.println("pen u|d|t       pen up / down / toggle");
    Serial.println("origin          set current position as 0,0");
    Serial.println("max             store current position as maximum");
    Serial.println("pos             print position");
    Serial.println("t1 / t2         raw motor 1 / 2 test, bypasses Plotter");
    Serial.println("G.. / M..       any G-code line, e.g. G1 X20 Y10 F1000");
    Serial.println("help            this list");
}

void handleCommand(char *line) {
    while (*line == ' ') line++;
    if (!*line) return;

    long n;
    float a, b;

    if ((toupper(line[0]) == 'G' || toupper(line[0]) == 'M') && isdigit((unsigned char)line[1])) {
        runLine(line);
    } else if (!strcmp(line, "home")) {
        startHoming();
    } else if (sscanf(line, "jx %ld", &n) == 1) {
        jog(true, n);
    } else if (sscanf(line, "jy %ld", &n) == 1) {
        jog(false, n);
    } else if (sscanf(line, "go %f %f", &a, &b) == 2) {
        char cmd[48];
        snprintf(cmd, sizeof(cmd), "G0 X%.2f Y%.2f", a, b);
        runLine(cmd);
        Serial.printf("pos X=%.2f Y=%.2f mm\n", plotter.x(), plotter.y());
    } else if (sscanf(line, "sq %f", &a) == 1) {
        char cmd[48];
        snprintf(cmd, sizeof(cmd), "G0 X%.2f Y0", a);
        runLine(cmd);
        snprintf(cmd, sizeof(cmd), "G0 X%.2f Y%.2f", a, a);
        runLine(cmd);
        snprintf(cmd, sizeof(cmd), "G0 X0 Y%.2f", a);
        runLine(cmd);
        runLine("G0 X0 Y0");
        Serial.printf("pos X=%.2f Y=%.2f mm\n", plotter.x(), plotter.y());
    } else if (!strcmp(line, "pen u")) {
        plotter.penUp();
    } else if (!strcmp(line, "pen d")) {
        plotter.penDown();
    } else if (!strcmp(line, "pen t")) {
        plotter.togglePen();
    } else if (!strcmp(line, "origin")) {
        setOrigin(true, true);
    } else if (!strcmp(line, "max")) {
        setMax(true, true);
    } else if (!strcmp(line, "pos")) {
        Serial.printf("pos X=%.2f Y=%.2f mm\n", plotter.x(), plotter.y());
    } else if (!strcmp(line, "t1")) {
        testMotor(M1_STEP, M1_DIR, "M1");
    } else if (!strcmp(line, "t2")) {
        testMotor(M2_STEP, M2_DIR, "M2");
    } else if (!strcmp(line, "help")) {
        printHelp();
    } else {
        Serial.println("unknown command, type: help");
    }
}

void handleSerial() {
    static char buf[64];
    static size_t len = 0;

    while (Serial.available()) {
        char c = Serial.read();
        if (c == '\n' || c == '\r') {
            if (len) {
                buf[len] = 0;
                handleCommand(buf);
                len = 0;
            }
        } else if (len < sizeof(buf) - 1) {
            buf[len++] = c;
        }
    }
}


void setup() {
    Serial.begin(115200);
    delay(500);

    pinMode(LED_BUILTIN, OUTPUT);

    btnX.begin();
    btnY.begin();
    btnSw.begin();

    plotter.begin();
    bluetooth.begin();

    printHelp();
    startHoming();
}

void loop() {
    handleSerial();
    handleButtons();
    handleHoming();
    bluetooth.service();
    handleGcode();
    updateLed();
    delay(1);
}