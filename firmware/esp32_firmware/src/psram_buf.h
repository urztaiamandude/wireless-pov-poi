/*
 * Large ESP32 staging buffers belong in PSRAM. Internal DRAM is what the
 * Wi-Fi, BLE, and ESP-NOW drivers need for DMA. A static 400x64 RGB upload
 * buffer plus two 400x32 mirror images pushed this sketch to 81.5% static
 * RAM, and Wi-Fi then failed with ESP_ERR_NO_MEM after BLE started.
 *
 * Prefer SPIRAM. If PSRAM is missing, fall back to internal 8-bit heap so a
 * no-PSRAM board still boots far enough to report the failure.
 */

#ifndef PSRAM_BUF_H
#define PSRAM_BUF_H

#include <Arduino.h>
#include <esp_heap_caps.h>
#include <stddef.h>
#include <stdint.h>

inline void* allocPreferPsram(size_t bytes) {
  if (bytes == 0) return nullptr;
  void* ptr = heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (ptr == nullptr) {
    ptr = heap_caps_malloc(bytes, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
  }
  return ptr;
}

inline void logMemoryHeadroom(const char* stage) {
  const unsigned internalFree =
      (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
  const unsigned internalLargest =
      (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
  const unsigned psramFree = (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
  const unsigned psramTotal = (unsigned)heap_caps_get_total_size(MALLOC_CAP_SPIRAM);
  Serial.printf("[MEM] %s: internal_free=%u largest=%u psram_free=%u psram_total=%u\n",
                stage ? stage : "?", internalFree, internalLargest, psramFree, psramTotal);
}

#endif
