#include "SerialCommands.h"

#include <ctype.h>
#include <stdlib.h>

#include "Config.h"
#include "Plotter.h"
#include "PlotterController.h"

SerialCommands::SerialCommands(Plotter &plotter, PlotterController &controller)
    : plotter(plotter), controller(controller) {}

void SerialCommands::testMotor(int stepPin, int dirPin, const char *name) {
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

void SerialCommands::jog(bool xAxis, long n) {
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
    controller.markMove();
    Serial.printf("pos X=%.2f Y=%.2f mm\n", plotter.x(), plotter.y());
}

void SerialCommands::runLine(const char *line) {
    char err[48] = "";
    bool ok = plotter.runGcode(line, err, sizeof(err));
    if (!ok) Serial.printf("! %s (%s)\n", line, err);
    controller.markMove();
}

void SerialCommands::printHelp() {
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

void SerialCommands::handleCommand(char *line) {
    while (*line == ' ') line++;
    if (!*line) return;

    long n;
    float a, b;

    if ((toupper(line[0]) == 'G' || toupper(line[0]) == 'M') && isdigit((unsigned char)line[1])) {
        runLine(line);
    } else if (!strcmp(line, "home")) {
        controller.startHoming();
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
        controller.setOrigin(true, true);
    } else if (!strcmp(line, "max")) {
        controller.setMax(true, true);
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

void SerialCommands::service() {
    static char buf[64];
    static size_t len = 0;

    while (Serial.available()) {
        char c = Serial.read();
        if (c == '\b' || c == 127) {
            if (len > 0) {
                len--;
                Serial.print("\b \b");
            }
        } else if (c == '\n' || c == '\r') {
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
