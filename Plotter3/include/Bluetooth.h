#ifndef BLUETOOTH_H
#define BLUETOOTH_H

#include <Arduino.h>
#include <atomic>
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"

class BLECharacteristic;
class BLEAdvertising;

constexpr size_t BT_LINE_MAX = 64;
constexpr size_t BT_QUEUE_LEN = 32;
constexpr size_t BT_QUEUE_HIGH = 24;

class Bluetooth {

public:
    Bluetooth();

    void begin();

    void handleReceivedData(String data);
    void restartAdvertising();

    void service();
    bool nextCommand(char *out);
    void setAccepting(bool value);
    void send(const char *message);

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