/*
 * Board mode for the D24V50F5 cutoff on BUCK_EN_PIN (Teensy pin 2).
 * No Arduino types, so the native tests can check the pin levels.
 *
 * Select at most one compile-time define:
 *   POI_BOARD_BREADBOARD  (default) pin 2 wired straight to the D24V50F5 EN pin.
 *                         Boot: high-Z (INPUT_DISABLE), the module's 100k pull-up
 *                         to VIN holds EN on. Cutoff: drive LOW.
 *   POI_BOARD_CARRIER_V1  pin 2 feeds the Nebula carrier v1 EN latch through 47k.
 *                         Boot: output LOW, the latch stays off. Cutoff: drive HIGH,
 *                         which turns the latch on and pulls EN low.
 *
 * Defining both is an error. Driving HIGH is only safe on the carrier latch:
 * on the breadboard, pin 2 sits on EN, which is pulled up to pack voltage.
 */

#ifndef BUCK_BOARD_MODE_H
#define BUCK_BOARD_MODE_H

#include <stdint.h>

#if defined(POI_BOARD_BREADBOARD) && defined(POI_BOARD_CARRIER_V1)
#error "Select only one of POI_BOARD_BREADBOARD or POI_BOARD_CARRIER_V1"
#endif

#if !defined(POI_BOARD_BREADBOARD) && !defined(POI_BOARD_CARRIER_V1)
#define POI_BOARD_BREADBOARD 1
#endif

#if defined(POI_BOARD_CARRIER_V1)
static const bool kBuckCarrierLatch = true;
#else
static const bool kBuckCarrierLatch = false;
#endif

// What the sketch does to BUCK_EN_PIN.
enum BuckPinDrive : uint8_t {
  kBuckPinHighZ = 0,  // INPUT_DISABLE
  kBuckPinLow = 1,    // OUTPUT, LOW
  kBuckPinHigh = 2    // OUTPUT, HIGH
};

static inline BuckPinDrive buckBootDrive() {
  return kBuckCarrierLatch ? kBuckPinLow : kBuckPinHighZ;
}

static inline BuckPinDrive buckCutoffDrive() {
  return kBuckCarrierLatch ? kBuckPinHigh : kBuckPinLow;
}

#endif
