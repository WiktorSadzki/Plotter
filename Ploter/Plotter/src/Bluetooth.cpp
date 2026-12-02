#include "Bluetooth.h"

#include <BLEDevice.h>
#include <BLEServer.h>
#include <BLEUtils.h>
#include <BLE2902.h>

#define DEVICE_NAME "ESP32 Ploter"

#define SERVICE_UUID "8e400001-b5a3-f393-a8e9-4bd8c1c5b2a4"
#define RX_UUID      "8e400002-b5a3-f393-a8e9-4bd8c1c5b2a4"
#define TX_UUID      "8e400003-b5a3-f393-a8e9-4bd8c1c5b2a4"


// Constructor
Bluetooth::Bluetooth() {
    txCharacteristic = nullptr;
    advertising = nullptr;
    queue = nullptr;
    txMutex = nullptr;
    accepting = false;
    deferredAcks = 0;
}


// SERVER CALLBACKS
class ServerCallbacks : public BLEServerCallbacks {

private:
    Bluetooth *bluetooth;

public:
    ServerCallbacks(Bluetooth *bt) {
        bluetooth = bt;
    }

    void onConnect(BLEServer *server) override {
        Serial.println("BLE CLIENT CONNECTED");
    }

    void onDisconnect(BLEServer *server) override {
        Serial.println("BLE CLIENT DISCONNECTED");

        bluetooth->restartAdvertising();
    }
};


// RECEIVER CALLBACKS
class ReceiverCallbacks : public BLECharacteristicCallbacks {

private:
    Bluetooth *bluetooth;

public:
    ReceiverCallbacks(Bluetooth *bt) {
        bluetooth = bt;
    }

    void onWrite(BLECharacteristic *characteristic) override {

        std::string value = characteristic->getValue();

        if (value.empty()) return;

        String data = String(value.c_str());

        bluetooth->handleReceivedData(data);
    }
};


// START BLE
void Bluetooth::begin() {

    Serial.println("Starting BLE...");

    queue = xQueueCreate(BT_QUEUE_LEN, BT_LINE_MAX);
    txMutex = xSemaphoreCreateMutex();

    BLEDevice::init(DEVICE_NAME);
    BLEDevice::setMTU(517);

    BLEServer *server = BLEDevice::createServer();

    server->setCallbacks(new ServerCallbacks(this));

    BLEService *service =
        server->createService(SERVICE_UUID);


    // RX CHARACTERISTIC
    BLECharacteristic *rxCharacteristic =
        service->createCharacteristic(
            RX_UUID,
            BLECharacteristic::PROPERTY_WRITE |
            BLECharacteristic::PROPERTY_WRITE_NR
        );


    // TX CHARACTERISTIC
    txCharacteristic =
        service->createCharacteristic(
            TX_UUID,
            BLECharacteristic::PROPERTY_NOTIFY
        );

    txCharacteristic->addDescriptor(new BLE2902());


    // REGISTER CALLBACK
    rxCharacteristic->setCallbacks(
        new ReceiverCallbacks(this)
    );


    // START SERVICE
    service->start();

    advertising = BLEDevice::getAdvertising();

    advertising->addServiceUUID(SERVICE_UUID);
    advertising->setScanResponse(true);

    BLEDevice::startAdvertising();

    Serial.println("ESP32 BLE READY");
    Serial.print("Name: ");Serial.println(DEVICE_NAME);
}


// HANDLE RECEIVED DATA (runs in the BLE task)
void Bluetooth::handleReceivedData(String data) {

    rxBuffer += data;

    int idx;
    while ((idx = rxBuffer.indexOf('\n')) >= 0) {
        String line = rxBuffer.substring(0, idx);
        rxBuffer.remove(0, idx + 1);
        handleLine(line);
    }

    if (rxBuffer.length() > 256) rxBuffer = "";
}


// One complete line: queue it and acknowledge
void Bluetooth::handleLine(String line) {

    line.trim();

    if (line.length() == 0) {
        send("ok");
        return;
    }

    if (!accepting) {
        send("error:not ready");
        return;
    }

    if (line.length() >= BT_LINE_MAX) {
        send("error:line too long");
        return;
    }

    char buf[BT_LINE_MAX];
    line.toCharArray(buf, sizeof(buf));

    if (xQueueSend(queue, buf, 0) != pdTRUE) {
        send("error:queue full");
        return;
    }

    // The PC waits for "ok" before sending the next line. When the queue is
    // nearly full the "ok" is held back until the plotter has caught up.
    if (uxQueueMessagesWaiting(queue) >= BT_QUEUE_HIGH) {
        deferredAcks++;
    } else {
        send("ok");
    }
}


// Called from loop(): release delayed "ok" replies
void Bluetooth::service() {
    while (deferredAcks.load() > 0 &&
           uxQueueMessagesWaiting(queue) < BT_QUEUE_HIGH) {
        deferredAcks--;
        send("ok");
    }
}


bool Bluetooth::nextCommand(char *out) {
    return xQueueReceive(queue, out, 0) == pdTRUE;
}


void Bluetooth::setAccepting(bool value) {
    accepting = value;

    if (!value) {
        xQueueReset(queue);
        deferredAcks = 0;
    }
}


void Bluetooth::send(const char *message) {

    if (!txCharacteristic || !txMutex) return;

    if (xSemaphoreTake(txMutex, pdMS_TO_TICKS(50)) != pdTRUE) return;

    txCharacteristic->setValue((uint8_t *)message, strlen(message));
    txCharacteristic->notify();

    xSemaphoreGive(txMutex);
}


// RESTART ADVERTISING
void Bluetooth::restartAdvertising() {

    advertising->start();

    Serial.println("Advertising restarted");
}