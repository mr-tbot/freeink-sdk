#pragma once

// FreeInk board support for the LilyGo T-Deck Pro, hardware V1.0.
//
// Boot order in the consumer (HalGPIO::begin() in CrossPoint):
//   1. BoardTDeckPro::begin()       park chip selects, start I2C, check the
//                                   revision, drive the V1.0 rails
//   2. InputManager::begin()        touch (CST328); skip touch on a mismatch
//   3. BoardTDeckPro::beginKeyboard()
//   4. SD mount, then the display.
// Before deep sleep: the display's deepSleep(), InputManager::prepareForDeepSleep()
// (touch sleep command), BoardTDeckPro::prepareForSleep(),
// PowerManager::powerDownRailsForSleep(), PowerManager::armWakeOnPins(WAKE_PIN_MASK),
// PowerManager::deepSleep().

#include <BleKeyboardHost.h>  // freeink::KeyEvent; the header is NimBLE-free
#include <stdint.h>

#include "BoardTDeckProPins.h"

namespace BoardTDeckPro {

// The boot-time revision check. ACK-only, as the vendor and Launcher probe:
// the V1.1's DRV2605 acknowledges with its enable pin low but answers no
// register, and that pin is the V1.0's motor.
struct ProbeResult {
  bool ack20 = false;  // XL9555: Max
  bool ack5A = false;  // DRV2605: V1.1 or Max
  bool ack23 = false;  // LTR-553: V1.0. Logged only; it may not answer with its rail off.
  Revision detected = Revision::V10;
  bool matches = false;  // detected is the revision this build drives (BUILD_PINS)
};

// Call first, before InputManager::begin() and before the SD card mounts.
//   * Releases the sleep holds and drives EPD CS and SD CS HIGH.
//   * Starts Wire on SDA13/SCL14 at 100 kHz and enables freeink::I2cBusLock.
//   * Probes 0x20 and 0x5A (and 0x23 for the log).
//   * On a match: modem, GPS and gyro rails, motor and keyboard light off; LoRa
//     rail as TDECK_PRO_LORA_RAIL_AWAKE says, then LoRa CS and RST HIGH into the
//     powered radio (or released, undriven, with the rail off).
//   * On a mismatch: drives no revision-specific pin and does not touch LoRa CS
//     or RST (the radio's rail state is unknown there), and clears ACTIVE.touch
//     so InputManager leaves the touch reset pin alone. The consumer then shows
//     revisionMismatchText().
// When it returns, the panel's and the card's chip selects are HIGH and, on a
// match, the radio is deselected: the shared SPI bus is ready for the card.
// Idempotent: a second call returns the first result.
const ProbeResult& begin();
const ProbeResult& probeResult();
const char* revisionName(Revision revision);  // "V1.0", "V1.1", "Max"
// "This build is for T-Deck Pro V1.0; this unit looks like V1.1", or nullptr on a match.
const char* revisionMismatchText();

// TCA8418 keyboard at 0x34, INT15. Configures the 4x10 matrix and installs
// InputManager's button hook. Returns false when the chip does not answer
// (InputManager still works, without keyboard buttons).
bool beginKeyboard();
// Navigation mode (default): the hook reports BTN_UP (W, I), BTN_DOWN (S, K,
// Space), BTN_LEFT (A, J), BTN_RIGHT (D, L), BTN_CONFIRM (Enter) and BTN_BACK
// (Backspace). Text mode: the hook reports nothing and each key press is queued
// for popKey(). Switching clears held keys.
void setTextEntry(bool on);
bool textEntry();
// The keyboard light (GPIO42): off at boot and in navigation mode; a key typed
// in text mode turns it on for 5 s; setTextEntry() and sleep turn it off.
bool keyboardLight();
// Next queued key press in text mode. Printable keys carry `ch`; Enter,
// Backspace, and Alt+Backspace (Escape) carry `special`. `keycode` is the
// TCA8418 key number (1..40), `mods` bit 1 = Shift (or caps lock), bit 2 = Alt.
bool popKey(freeink::KeyEvent& out);
// Read the keyboard now. The button hook already does this on every
// InputManager update; call it in text mode if nothing calls update().
void pollKeyboard();

// Deep sleep: drains the keyboard so its INT line is released, then on a
// matching board drives and holds the rails off (modem, LoRa, GPS, gyro,
// keyboard light) and EPD CS HIGH (the panel stays powered). Every held pin is
// a digital pad, whose hold ends at the wake reset, so a firmware Launcher
// boots after the wake finds no pin latched. The motor (100 k base pull-down),
// LoRa CS and LoRa RST are RTC pads, whose holds would outlast the wake: they
// are released (undriven) instead. SD CS is held by
// PowerManager::powerDownRailsForSleep() (profile holdCsInSleep). Touch sleep is
// InputManager::prepareForDeepSleep()'s CST328 command, not this hook.
void prepareForSleep();

// Wake sources for PowerManager::armWakeOnPins(mask, true) in place of
// armPowerButtonWakeup(): BOOT and the keyboard INT (both RTC GPIOs). A key wake
// reports as ESP_SLEEP_WAKEUP_EXT1 like BOOT; the consumer must not require
// BOOT to be held after it. Use (1ULL << pins::BOOT) alone for BOOT-only wake.
constexpr uint64_t WAKE_PIN_MASK = (1ULL << pins::BOOT) | (1ULL << pins::KEYBOARD_INT);

namespace keyboard {
// Exposed for tests. The TCA8418 event byte: bit 7 = press, low bits = key
// number 1..80 (row * 10 + column + 1). The T-Deck Pro wires 4 rows x 10
// columns with the columns mirrored, so key k = number - 1 is at
// row k / 10, column 9 - k % 10 of the key map. False for a GPIO event, an
// empty slot or a key outside the 4x10 matrix.
struct Decoded {
  uint8_t row;
  uint8_t col;
  bool press;
};
bool decode(uint8_t event, Decoded& out);
}  // namespace keyboard

}  // namespace BoardTDeckPro
