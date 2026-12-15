#pragma once
#include <Arduino.h>

class Button {
public:
    Button(uint8_t pin, bool pullup);

    void begin();
    void update();
    bool isDown() const;
    bool rawDown() const;
    bool wasPressed();

private:
    uint8_t pin;
    bool pullup;
    bool lastRaw = false;
    bool down = false;
    bool pressed = false;
    uint32_t lastChange = 0;
};