#include "Plotter.h"

#include <ctype.h>
#include <math.h>
#include <stdlib.h>

constexpr uint32_t STEP_HIGH_US = 800;
constexpr uint32_t STEP_LOW_US = 800;

// Finds a G-code word such as X12.5 in the line. Stops at comments.
static bool findWord(const char *s, char letter, float &out) {
    for (; *s; s++) {
        if (*s == ';' || *s == '(') break;
        if (toupper((unsigned char)*s) == letter) {
            char *end;
            float v = strtof(s + 1, &end);
            if (end != s + 1) {
                out = v;
                return true;
            }
        }
    }
    return false;
}

void Plotter::begin() {
    pinMode(M1_STEP, OUTPUT);
    pinMode(M1_DIR, OUTPUT);
    pinMode(M2_STEP, OUTPUT);
    pinMode(M2_DIR, OUTPUT);
    digitalWrite(M1_STEP, LOW);
    digitalWrite(M2_STEP, LOW);

    ESP32PWM::allocateTimer(0);
    servo.setPeriodHertz(50);
    servo.attach(SERVO, 500, 2400);
    setPen(false, true);
}

bool Plotter::setMaxX() {
    if (posX <= 0) return false;
    maxStepsX = posX;
    return true;
}

bool Plotter::setMaxY() {
    if (posY <= 0) return false;
    maxStepsY = posY;
    return true;
}

void Plotter::setPen(bool down, bool force) {
    if (!force && down == penIsDown) return;
    servo.write(down ? PEN_DOWN_ANGLE : PEN_UP_ANGLE);
    penIsDown = down;
    delay(PEN_SETTLE_MS);
}

// One step on each axis that has a non-zero direction
void Plotter::applyStep(int sx, int sy) {
    if (sx) digitalWrite(M1_DIR, ((sx > 0) != INVERT_X) ? HIGH : LOW);
    if (sy) digitalWrite(M2_DIR, ((sy > 0) != INVERT_Y) ? HIGH : LOW);
    delayMicroseconds(20);

    if (sx) digitalWrite(M1_STEP, HIGH);
    if (sy) digitalWrite(M2_STEP, HIGH);
    delayMicroseconds(STEP_HIGH_US);
    digitalWrite(M1_STEP, LOW);
    digitalWrite(M2_STEP, LOW);
    delayMicroseconds(STEP_LOW_US);

    posX += sx;
    posY += sy;
}

bool Plotter::jogStep(int dx, int dy) {
    if (limitsOn) {
        if (dx) {
            long nx = posX + dx;
            if (nx < 0 || (maxStepsX > 0 && nx > maxStepsX)) dx = 0;
        }
        if (dy) {
            long ny = posY + dy;
            if (ny < 0 || (maxStepsY > 0 && ny > maxStepsY)) dy = 0;
        }
    }
    if (!dx && !dy) return false;
    applyStep(dx, dy);
    return true;
}

// Straight line move (Bresenham) at the requested feed rate
void Plotter::moveTo(float nx, float ny, float feedMmMin) {
    long tx = lroundf(nx * STEPS_PER_MM_X);
    long ty = lroundf(ny * STEPS_PER_MM_Y);
    long dx = tx - posX;
    long dy = ty - posY;
    long ax = labs(dx);
    long ay = labs(dy);
    long n = ax > ay ? ax : ay;
    if (n == 0) return;

    int sx = dx > 0 ? 1 : -1;
    int sy = dy > 0 ? 1 : -1;

    float mmx = dx / STEPS_PER_MM_X;
    float mmy = dy / STEPS_PER_MM_Y;
    float seconds = sqrtf(mmx * mmx + mmy * mmy) / (feedMmMin / 60.0f);
    uint32_t interval = (uint32_t)(seconds * 1e6f / n);
    if (interval < MIN_STEP_INTERVAL_US) interval = MIN_STEP_INTERVAL_US;

    long ex = n / 2;
    long ey = n / 2;
    uint32_t next = micros();

    for (long i = 0; i < n; i++) {
        int stx = 0, sty = 0;
        ex += ax;
        if (ex >= n) { ex -= n; stx = sx; }
        ey += ay;
        if (ey >= n) { ey -= n; sty = sy; }

        applyStep(stx, sty);

        next += interval;
        while ((int32_t)(micros() - next) < 0) {}

        if ((i & 0xFF) == 0) yield();
    }
}

bool Plotter::runGcode(const char *line, char *msg, size_t msgLen) {
    float g, m;
    bool hasM = findWord(line, 'M', m);
    bool hasG = findWord(line, 'G', g);

    if (hasM) {
        switch ((int)m) {
            case 3: penDown(); return true;
            case 5: penUp(); return true;
            case 2:
            case 30: penUp(); return true;
            default:
                snprintf(msg, msgLen, "unsupported M%d", (int)m);
                return false;
        }
    }

    if (hasG) {
        switch ((int)g) {
            case 0:
            case 1: {
                float f;
                if (findWord(line, 'F', f) && f > 0) feed = f;

                float nx = x(), ny = y();
                findWord(line, 'X', nx);
                findWord(line, 'Y', ny);

                // Keep inside the work area chosen with the buttons
                nx = fmaxf(nx, 0.0f);
                ny = fmaxf(ny, 0.0f);
                if (maxStepsX > 0) nx = fminf(nx, maxX());
                if (maxStepsY > 0) ny = fminf(ny, maxY());

                moveTo(nx, ny, (int)g == 0 ? RAPID_FEED : feed);
                return true;
            }
            case 21:   // millimetres, already the only unit
            case 90:   // absolute positioning, already the only mode
                return true;
            default:
                snprintf(msg, msgLen, "unsupported G%d", (int)g);
                return false;
        }
    }

    snprintf(msg, msgLen, "unknown command");
    return false;
}
