/*
 * BLE Bridge Implementation for Wireless POV Poi
 * 
 * Implements Nordic UART Service to bridge BLE commands to Teensy via Serial.
 * Translates between BLE protocol (0xD0...0xD1) and internal protocol (0xFF...0xFE).
 */

#include "ble_bridge.h"
#include "BlePatternTranslate.h"
#include "teensy_uart.h"

BLEBridge::BLEBridge(TeensyUart* uart) {
    teensyUart = uart;
    pServer = nullptr;
    pRxCharacteristic = nullptr;
    pTxCharacteristic = nullptr;
    deviceConnected = false;
    oldDeviceConnected = false;
    bleUartQueue = nullptr;
    bleReplyBuf = nullptr;
    bleNotifyBuf = nullptr;
    bleCmdBuffer = nullptr;
    bleCmdBufferIndex = 0;
    inBLECommand = false;
    bleUartQueueHead = 0;
    bleUartQueueTail = 0;
    bleQueueDropPending = 0;
    bleUartMux = portMUX_INITIALIZER_UNLOCKED;
    for (int i = 0; i < BLE_UART_QUEUE_SLOTS; i++) {
        bleUartQueueLen[i] = 0;
        bleUartQueueCmd[i] = 0;
    }
}

bool BLEBridge::ensureBuffers() {
    if (bleUartQueue != nullptr && bleReplyBuf != nullptr &&
        bleNotifyBuf != nullptr && bleCmdBuffer != nullptr) {
        return true;
    }
    if (bleUartQueue == nullptr) {
        bleUartQueue = static_cast<uint8_t*>(
            allocPreferPsram((size_t)BLE_UART_QUEUE_SLOTS * (size_t)BLE_UART_FRAME_MAX));
    }
    if (bleReplyBuf == nullptr) {
        bleReplyBuf = static_cast<uint8_t*>(allocPreferPsram(BLE_UART_REPLY_MAX));
    }
    if (bleNotifyBuf == nullptr) {
        bleNotifyBuf = static_cast<uint8_t*>(allocPreferPsram(BLE_UART_REPLY_MAX));
    }
    if (bleCmdBuffer == nullptr) {
        bleCmdBuffer = static_cast<uint8_t*>(allocPreferPsram(BLE_CMD_BUFFER_SIZE));
    }
    if (bleUartQueue == nullptr || bleReplyBuf == nullptr ||
        bleNotifyBuf == nullptr || bleCmdBuffer == nullptr) {
        Serial.println("BLE Bridge buffer allocation failed");
        return false;
    }
    return true;
}

uint8_t* BLEBridge::bleQueueSlot(uint8_t slot) {
    return bleUartQueue + ((size_t)slot * (size_t)BLE_UART_FRAME_MAX);
}

void BLEBridge::setup() {
    Serial.println("Initializing BLE Bridge...");
    if (!ensureBuffers()) {
        return;
    }
    
    // Create BLE Device
    BLEDevice::init(BLE_DEVICE_NAME);
    
    // Create BLE Server
    pServer = BLEDevice::createServer();
    pServer->setCallbacks(new ServerCallbacks(this));
    
    // Create Nordic UART Service
    BLEService* pService = pServer->createService(SERVICE_UUID);
    
    // Create RX Characteristic (receive from app)
    pRxCharacteristic = pService->createCharacteristic(
        CHARACTERISTIC_UUID_RX,
        BLECharacteristic::PROPERTY_WRITE |
        BLECharacteristic::PROPERTY_WRITE_NR
    );
    pRxCharacteristic->setCallbacks(new RxCallbacks(this));
    
    // Create TX Characteristic (send to app)
    pTxCharacteristic = pService->createCharacteristic(
        CHARACTERISTIC_UUID_TX,
        BLECharacteristic::PROPERTY_READ |
        BLECharacteristic::PROPERTY_NOTIFY
    );
    pTxCharacteristic->addDescriptor(new BLE2902());
    
    // Start service
    pService->start();
    
    // Start advertising
    BLEAdvertising* pAdvertising = BLEDevice::getAdvertising();
    pAdvertising->addServiceUUID(SERVICE_UUID);
    pAdvertising->setScanResponse(true);
    pAdvertising->setMinPreferred(0x06);  // Apple connection interval guidelines (min)
    pAdvertising->setMaxPreferred(0x12);  // Apple connection interval guidelines (max)
    BLEDevice::startAdvertising();
    
    Serial.println("BLE Bridge initialized and advertising as: " + String(BLE_DEVICE_NAME));
}

void BLEBridge::loop() {
    // Handle connection/disconnection events
    if (!deviceConnected && oldDeviceConnected) {
        delay(500); // Give the bluetooth stack time to prepare
        pServer->startAdvertising(); // Restart advertising
        Serial.println("BLE: Restarting advertising");
        oldDeviceConnected = deviceConnected;
    }
    
    if (deviceConnected && !oldDeviceConnected) {
        oldDeviceConnected = deviceConnected;
    }
    
    drainTeensyQueue();
}

void BLEBridge::notifyReject() {
    uint8_t bleResponse[3] = {BLE_CMD_START, 0xAB, BLE_CMD_END};
    sendResponse(bleResponse, 3);
}

void BLEBridge::forwardTeensyReply(const uint8_t* frame, size_t frameLen) {
    if (bleNotifyBuf == nullptr) return;
    const uint32_t notifyLen = uartReplyToBleNotify(frame, (uint32_t)frameLen, bleNotifyBuf, BLE_UART_REPLY_MAX);
    if (notifyLen == 0) return;
    sendResponse(bleNotifyBuf, notifyLen);
}

uint32_t BLEBridge::replyTimeoutMs(uint8_t cmd, const uint8_t* payload, uint8_t payloadLen) const {
    if (cmd == 0x17) return 8000;
    if (cmd == 0x20 || cmd == 0x21 || cmd == 0x22 || cmd == 0x23 || cmd == 0x24 || cmd == 0x30) return 2000;
    (void)payload;
    (void)payloadLen;
    return 400;
}

bool BLEBridge::enqueueTeensyFrame(uint8_t cmd, const uint8_t* frame, uint16_t frameLen) {
    if (frame == nullptr || frameLen < 4 || frameLen > BLE_UART_FRAME_MAX) return false;
    if (!ensureBuffers()) return false;
    portENTER_CRITICAL(&bleUartMux);
    const uint8_t next = (uint8_t)((bleUartQueueHead + 1) % BLE_UART_QUEUE_SLOTS);
    if (next == bleUartQueueTail) {
        bleQueueDropPending = 1;
        portEXIT_CRITICAL(&bleUartMux);
        Serial.println("BLE: UART queue full, dropping command");
        return false;
    }
    memcpy(bleQueueSlot(bleUartQueueHead), frame, frameLen);
    bleUartQueueLen[bleUartQueueHead] = frameLen;
    bleUartQueueCmd[bleUartQueueHead] = cmd;
    bleUartQueueHead = next;
    portEXIT_CRITICAL(&bleUartMux);
    return true;
}

void BLEBridge::drainTeensyQueue() {
    if (teensyUart == nullptr || !ensureBuffers()) return;

    // One command per loop so a 400 ms ack wait cannot fill the queue while
    // this drain is still sending earlier frames. A queue-full reject waits
    // until those earlier replies have been forwarded, so a client that
    // matches notifies in order does not treat the drop as an earlier result.
    if (bleUartQueueTail != bleUartQueueHead) {
        uint8_t frame[BLE_UART_FRAME_MAX];
        uint16_t frameLen = 0;
        uint8_t cmd = 0;
        portENTER_CRITICAL(&bleUartMux);
        frameLen = bleUartQueueLen[bleUartQueueTail];
        cmd = bleUartQueueCmd[bleUartQueueTail];
        memcpy(frame, bleQueueSlot(bleUartQueueTail), frameLen);
        bleUartQueueTail = (uint8_t)((bleUartQueueTail + 1) % BLE_UART_QUEUE_SLOTS);
        portEXIT_CRITICAL(&bleUartMux);

        const uint8_t payloadLen = frame[2];
        const uint8_t* payload = payloadLen > 0 ? &frame[3] : nullptr;
        if (cmd == 0x05) {
            teensyUart->sendLive(payload, payloadLen);
        } else if (!teensyUart->beginSession()) {
            if (deviceConnected) notifyReject();
        } else {
            size_t replyLen = 0;
            const uint32_t timeoutMs = replyTimeoutMs(cmd, payload, payloadLen);
            const uint32_t started = millis();
            // Hold the session across every self-test report. commandForward
            // takes the recursive mutex again and releases only its own hold.
            if (!teensyUart->commandForward(cmd, payload, payloadLen, bleReplyBuf, BLE_UART_REPLY_MAX, replyLen, timeoutMs)) {
                if (deviceConnected) notifyReject();
            } else {
                if (deviceConnected) forwardTeensyReply(bleReplyBuf, replyLen);
                // Byte 3 is the running flag on a 0xB4 report.
                bool selfTestDone = replyLen >= 4 && bleReplyBuf[1] == 0xB4 && bleReplyBuf[3] == 0;
                while (cmd == 0x17 && !selfTestDone && (millis() - started) < timeoutMs) {
                    replyLen = 0;
                    if (!teensyUart->readCommandReply(cmd, payload, payloadLen, bleReplyBuf, BLE_UART_REPLY_MAX, replyLen, 400)) {
                        continue;
                    }
                    if (deviceConnected) forwardTeensyReply(bleReplyBuf, replyLen);
                    selfTestDone = replyLen >= 4 && bleReplyBuf[1] == 0xB4 && bleReplyBuf[3] == 0;
                }
            }
            teensyUart->endSession();
        }
    }

    uint8_t dropped = 0;
    portENTER_CRITICAL(&bleUartMux);
    const bool queueEmpty = bleUartQueueTail == bleUartQueueHead;
    if (queueEmpty) {
        dropped = bleQueueDropPending;
        bleQueueDropPending = 0;
    }
    portEXIT_CRITICAL(&bleUartMux);
    if (dropped && deviceConnected) notifyReject();
}

void BLEBridge::onBLEDataReceived(uint8_t* data, size_t length) {
    Serial.print("BLE: Received ");
    Serial.print(length);
    Serial.println(" bytes");
    
    if (!ensureBuffers()) {
        return;
    }

    // Process incoming BLE data byte by byte to handle protocol markers
    for (size_t i = 0; i < length; i++) {
        uint8_t byte = data[i];
        
        if (byte == BLE_CMD_START && bleCmdBufferIndex == 0) {
            // Start of BLE command
            inBLECommand = true;
            bleCmdBufferIndex = 0;
        } else if (byte == BLE_CMD_END && inBLECommand) {
            // End of BLE command - process it
            processBLECommand(bleCmdBuffer, bleCmdBufferIndex);
            inBLECommand = false;
            bleCmdBufferIndex = 0;
        } else if (inBLECommand && bleCmdBufferIndex < BLE_CMD_BUFFER_SIZE) {
            bleCmdBuffer[bleCmdBufferIndex++] = byte;
        }
    }
}

void BLEBridge::processBLECommand(uint8_t* cmd, size_t length) {
    if (length < 1) return;
    
    Serial.print("BLE: Processing command 0x");
    Serial.print(cmd[0], HEX);
    Serial.print(", length: ");
    Serial.println(length);
    
    // Translate BLE protocol to internal Teensy protocol
    translateBLEtoInternalProtocol(cmd, length);
}

void BLEBridge::translateBLEtoInternalProtocol(uint8_t* cmd, size_t length) {
    /*
     * Translate BLE protocol to internal protocol:
     * BLE:      0xD0 [command_code] [data...] 0xD1
     * Internal: 0xFF [command_code] [len] [data...] 0xFE
     * 
     * Command code mapping:
     * BLE Code -> Internal Code
     * 0x02 (CC_SET_BRIGHTNESS) -> 0x06 (Set brightness)
     * 0x03 (CC_SET_SPEED) -> 0x07 (Set frame rate)
     * 0x04 (CC_SET_PATTERN) -> 0x03 (Upload pattern)
     * 0x05 (CC_SET_PATTERN_SLOT) -> 0x01 (Set mode with pattern index)
     * 0x06 (CC_SET_PATTERN_ALL) -> 0x01 (Set mode to auto-cycle)
     * 0x0E (CC_SET_SEQUENCER) -> 0x04 (Upload sequence)
     * 0x0F (CC_START_SEQUENCER) -> 0x01 (Set mode to sequence)
     */
    
    if (length < 1) return;
    
    uint8_t bleCommandCode = cmd[0];
    size_t dataLen = length - 1;  // Exclude command code
    
    // Map BLE command to internal command
    uint8_t internalCommand = bleCommandCode;
    
    switch (bleCommandCode) {
        case CC_SET_BRIGHTNESS:      // 0x02 -> 0x06
            internalCommand = 0x06;
            break;
        case CC_SET_SPEED:           // 0x03 -> 0x07
            internalCommand = 0x07;
            break;
        case CC_SET_PATTERN: {       // 0x04 -> 0x03, slot-first 9-byte body
            uint8_t packet[16];
            const uint8_t packetLen = (dataLen <= 255)
                ? bleSetPatternToUartFrame(
                      (dataLen > 0) ? &cmd[1] : 0, (uint8_t)dataLen, packet, sizeof(packet))
                : 0;
            if (packetLen == 0) {
                Serial.println("BLE: SET_PATTERN payload rejected");
                return;
            }
            Serial.println("BLE: Mapped SET_PATTERN to Teensy slot,type,...");
            enqueueTeensyFrame(0x03, packet, packetLen);
            return;
        }
        case CC_SET_PATTERN_SLOT:    // 0x05 -> 0x01 (mode 2 = pattern mode)
            internalCommand = 0x01;
            // Need to convert: [pattern_slot] -> [mode=2, pattern_index]
            if (dataLen >= 1) {
                uint8_t packet[8];
                packet[0] = 0xFF;
                packet[1] = 0x01;  // Set mode command
                packet[2] = 0x02;  // Data length = 2
                packet[3] = 0x02;  // Mode 2 = pattern mode
                packet[4] = cmd[1]; // Pattern slot/index
                packet[5] = 0xFE;
                
                Serial.println("BLE: Mapped SET_PATTERN_SLOT to SetMode(2, slot)");
                enqueueTeensyFrame(0x01, packet, 6);
                return;
            }
            break;
        case CC_SET_PATTERN_ALL: {   // 0x06 -> 0x01 (mode 2, index 0xFF)
            uint8_t packet[8];
            const uint8_t packetLen = bleSetPatternAllToUartFrame(packet, sizeof(packet));
            Serial.println("BLE: Mapped SET_PATTERN_ALL to SetMode(2, 255)");
            enqueueTeensyFrame(0x01, packet, packetLen);
            return;
        }
        case CC_SET_SEQUENCER:       // 0x0E -> 0x04
            internalCommand = 0x04;
            break;
        case CC_START_SEQUENCER:     // 0x0F -> 0x01 (mode 3 = sequence mode)
            internalCommand = 0x01;
            // Start sequencer - use mode 3 with sequence index
            if (dataLen >= 1) {
                uint8_t packet[8];
                packet[0] = 0xFF;
                packet[1] = 0x01;  // Set mode command
                packet[2] = 0x02;  // Data length = 2
                packet[3] = 0x03;  // Mode 3 = sequence mode
                packet[4] = cmd[1]; // Sequence index
                packet[5] = 0xFE;
                
                Serial.println("BLE: Mapped START_SEQUENCER to SetMode(3, seq_idx)");
                enqueueTeensyFrame(0x01, packet, 6);
                return;
            }
            break;
        default:
            // For other commands, pass through as-is
            break;
    }
    
    // Build internal protocol packet for simple pass-through commands
    uint8_t packet[1024];
    int packetLen = 0;
    
    packet[packetLen++] = 0xFF;  // Start marker
    packet[packetLen++] = internalCommand;
    packet[packetLen++] = (uint8_t)dataLen;  // Length (8-bit for simple commands)
    
    // Copy data
    if (dataLen > 0) {
        memcpy(&packet[packetLen], &cmd[1], dataLen);
        packetLen += dataLen;
    }
    
    packet[packetLen++] = 0xFE;  // End marker
    
    // Queue for the Arduino loop. The BLE callback must not write Serial2
    // while an HTTP handler holds the UART session.
    Serial.print("BLE: Forwarding to Teensy: ");
    for (int i = 0; i < packetLen; i++) {
        Serial.print(packet[i], HEX);
        Serial.print(" ");
    }
    Serial.println();

    enqueueTeensyFrame(internalCommand, packet, (uint16_t)packetLen);
}

bool BLEBridge::isConnected() {
    return deviceConnected;
}

void BLEBridge::sendResponse(uint8_t* data, size_t length) {
    if (!deviceConnected || !pTxCharacteristic) {
        return;
    }
    
    Serial.print("BLE: Sending response: ");
    for (size_t i = 0; i < length; i++) {
        Serial.print(data[i], HEX);
        Serial.print(" ");
    }
    Serial.println();
    
    // Split large packets if needed (BLE has MTU limitations)
    size_t offset = 0;
    while (offset < length) {
        size_t chunkSize = min((size_t)BLE_MAX_PACKET_SIZE, length - offset);
        pTxCharacteristic->setValue(&data[offset], chunkSize);
        pTxCharacteristic->notify();
        offset += chunkSize;
        
        if (offset < length) {
            delay(10);  // Small delay between chunks
        }
    }
}
