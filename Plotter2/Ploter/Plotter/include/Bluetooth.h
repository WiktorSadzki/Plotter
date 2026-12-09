#ifndef BLUETOOTH_H
#define BLUETOOTH_H

#include <Arduino.h>
#include <atomic>
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"

class BLECharacteristic;
class BLEAdvertising;

constexpr size_t BT_LINE_MAX = 64;     // longest accepted G-code line
constexpr size_t BT_QUEUE_LEN = 32;
constexpr size_t BT_QUEUE_HIGH = 24;   // above this, "ok" is delayed (flow control)

class Bluetooth {

public:
    Bluetooth();

    void begin();

    void handleReceivedData(String data);
    void restartAdvertising();

    // Called from loop()
    void service();                    // sends delayed "ok" replies
    bool nextCommand(char *out);       // pops one G-code line, false if empty
    void setAccepting(bool value);     // false: reject G-code and clear the queue
    void send(const char *message);    // notify the PC

private:
    void handleLine(String line);

    BLECharacteristic *txCharacteristic;
    BLEAdvertising *advertising;

    QueueHandle_t queue;
    SemaphoreHandle_t txMutex;
    String rxBuffer;
    volatile bool accepting;
    std::atomic<int> deferredAcks;
};

#endif