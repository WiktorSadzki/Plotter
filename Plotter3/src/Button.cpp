#include "Button.h"
#include "Config.h"

Button::Button(uint8_t pin, bool pullup)
    : pin(pin), pullup(pullup) {}
    
void Button::begin() { 
    pinMode(pin, pullup ? INPUT_PULLUP : INPUT); 
}

void Button::update() {
    bool raw = digitalRead(pin) == LOW;
    uint32_t now = millis();

    if (raw != lastRaw) {
        lastRaw = raw;
        lastChange = now;
    }

    if (now - lastChange >= BUTTON_DEBOUNCE_MS && raw != down) {
        down = raw;
        if (down) pressed = true;
    }
}

bool Button::isDown() const { 
    return down; 
}

bool Button::rawDown() const { 
    return digitalRead(pin) == LOW; 
}

bool Button::wasPressed() {
    bool p = pressed;
    pressed = false;
    return p;
}
