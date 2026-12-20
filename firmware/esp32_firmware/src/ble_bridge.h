/*
 * BLE Bridge for Wireless POV Poi
 * 
 * Implements Nordic UART Service (NUS) to enable BLE communication
 * with Flutter apps (Windows/Web).
 * 
 * Architecture:
 *   Flutter App <--> BLE (NUS) <--> ESP32 <--> Serial UART <--> Teensy 4.1
 */

#ifndef BLE_BRIDGE_H
#define BLE_BRIDGE_H

#include <Arduino.h>
#include <BLEDevice.h>
#include <BLEServer.h>
#include <BLEUtils.h>
#include <BLE2902.h>

class TeensyUart;

#ifndef BLE_ENABLED
#define BLE_ENABLED true
#endif

#ifndef BLE_DEVICE_NAME
#define BLE_DEVICE_NAME "Wireless POV Poi"
#endif

#ifndef BLE_MAX_PACKET_SIZE
// 509-byte payload keeps BLE packets below 512-byte MTU after protocol framing.
#define BLE_MAX_PACKET_SIZE 509
#endif

#ifndef BLE_CMD_START
#define BLE_CMD_START 0xD0
#endif

#ifndef BLE_CMD_END
#define BLE_CMD_END 0xD1
#endif

// Nordic UART Service UUIDs
#define SERVICE_UUID           "6e400001-b5a3-f393-e0a9-e50e24dcca9e"
#define CHARACTERISTIC_UUID_RX "6e400002-b5a3-f393-e0a9-e50e24dcca9e"  // Receive from app
#define CHARACTERISTIC_UUID_TX "6e400003-b5a3-f393-e0a9-e50e24dcca9e"  // Send to app

// Command codes. Opcode numbers follow Open-Pixel-Poi by Mitch Lustig
// (GitHub Mitchlol), GPL-3.0. Names and numbers only; no source copied.
// https://github.com/Mitchlol/Open-Pixel-Poi
#define CC_SUCCESS           0x00
#define CC_ERROR             0x01
#define CC_SET_BRIGHTNESS    0x02
#define CC_SET_SPEED         0x03
#define CC_SET_PATTERN       0x04
#define CC_SET_PATTERN_SLOT  0x05
#define CC_SET_PATTERN_ALL   0x06
#define CC_SET_SEQUENCER     0x0E
#define CC_START_SEQUENCER   0x0F

class BLEBridge {
private:
    BLEServer* pServer;
    BLECharacteristic* pRxCharacteristic;
    BLECharacteristic* pTxCharacteristic;
    bool deviceConnected;
    bool oldDeviceConnected;
    TeensyUart* teensyUart;
    static const int BLE_UART_QUEUE_SLOTS = 8;
    static const int BLE_UART_FRAME_MAX = 1024;
    // Pattern-list replies are sized up to 4096 payload bytes on the HTTP path.
    // The UART reply parser cap is 4100, so the BLE reply buffer matches that.
    static const int BLE_UART_REPLY_MAX = 4100;
    uint8_t bleUartQueue[BLE_UART_QUEUE_SLOTS][BLE_UART_FRAME_MAX];
    uint16_t bleUartQueueLen[BLE_UART_QUEUE_SLOTS];
    uint8_t bleUartQueueCmd[BLE_UART_QUEUE_SLOTS];
    uint8_t bleReplyBuf[BLE_UART_REPLY_MAX];
    uint8_t bleNotifyBuf[BLE_UART_REPLY_MAX];
    volatile uint8_t bleUartQueueHead;
    volatile uint8_t bleUartQueueTail;
    volatile uint8_t bleQueueDropPending;
    portMUX_TYPE bleUartMux;
    
    // Command buffer for BLE protocol (0xD0...0xD1)
    static const int BLE_CMD_BUFFER_SIZE = 1024;
    uint8_t bleCmdBuffer[BLE_CMD_BUFFER_SIZE];
    int bleCmdBufferIndex;
    bool inBLECommand;
    
    // Server callback handler
    class ServerCallbacks : public BLEServerCallbacks {
    private:
        BLEBridge* bridge;
    public:
        ServerCallbacks(BLEBridge* b) : bridge(b) {}
        
        void onConnect(BLEServer* pServer) {
            bridge->deviceConnected = true;
            Serial.println("BLE: Device connected");
        }
        
        void onDisconnect(BLEServer* pServer) {
            bridge->deviceConnected = false;
            Serial.println("BLE: Device disconnected");
        }
    };
    
    // RX characteristic callback handler
    class RxCallbacks : public BLECharacteristicCallbacks {
    private:
        BLEBridge* bridge;
    public:
        RxCallbacks(BLEBridge* b) : bridge(b) {}
        
        void onWrite(BLECharacteristic* pCharacteristic) {
            std::string rxValue = pCharacteristic->getValue();
            
            if (rxValue.length() > 0) {
                bridge->onBLEDataReceived((uint8_t*)rxValue.c_str(), rxValue.length());
            }
        }
    };

public:
    BLEBridge(TeensyUart* uart);
    void setup();
    void loop();
    void onBLEDataReceived(uint8_t* data, size_t length);
    bool isConnected();
    void sendResponse(uint8_t* data, size_t length);
    
private:
    void processBLECommand(uint8_t* cmd, size_t length);
    void translateBLEtoInternalProtocol(uint8_t* cmd, size_t length);
    bool enqueueTeensyFrame(uint8_t cmd, const uint8_t* frame, uint16_t frameLen);
    void drainTeensyQueue();
    void notifyReject();
    void forwardTeensyReply(const uint8_t* frame, size_t frameLen);
    uint32_t replyTimeoutMs(uint8_t cmd, const uint8_t* payload, uint8_t payloadLen) const;
};

#endif // BLE_BRIDGE_H
