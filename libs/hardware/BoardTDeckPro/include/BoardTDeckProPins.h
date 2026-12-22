#pragma once

#include <stdint.h>

// LilyGo T-Deck Pro pins. Source: LilyGo T-Deck-Pro, examples/factory/utilities.h
// of the V1.0 factory firmware (branch HD-V1-250326, identical on master); line
// numbers in docs/lilygo-tdeck-pro-support.md.

namespace BoardTDeckPro {

// Same on every revision.
namespace pins {
constexpr int8_t I2C_SDA = 13;
constexpr int8_t I2C_SCL = 14;
constexpr uint32_t I2C_HZ = 100000;  // the vendor's Wire default; see LILYGO_TDECK_PRO_V10

constexpr int8_t SPI_SCK = 36;
constexpr int8_t SPI_MOSI = 33;
constexpr int8_t SPI_MISO = 47;
constexpr int8_t EPD_CS = 34;
constexpr int8_t EPD_DC = 35;
constexpr int8_t EPD_BUSY = 37;
constexpr int8_t SD_CS = 48;
constexpr int8_t LORA_CS = 3;
constexpr int8_t LORA_RST = 4;

constexpr int8_t TOUCH_INT = 12;
constexpr int8_t KEYBOARD_INT = 15;
constexpr int8_t KEYBOARD_LED = 42;
constexpr int8_t BOOT = 0;

constexpr uint8_t ADDR_TOUCH = 0x1A;     // CST328 (V1.0)
constexpr uint8_t ADDR_ALS = 0x23;       // LTR-553 (V1.0 only)
constexpr uint8_t ADDR_KEYBOARD = 0x34;  // TCA8418
constexpr uint8_t ADDR_GAUGE = 0x55;     // BQ27220
constexpr uint8_t ADDR_CHARGER = 0x6B;   // BQ25896
constexpr uint8_t ADDR_DRV2605 = 0x5A;   // haptic driver: V1.1 and Max only
constexpr uint8_t ADDR_XL9555 = 0x20;    // IO expander: Max only
}  // namespace pins

enum class Revision : uint8_t { V10, V11, Max };

// What differs between revisions. PIN_NONE where the revision has no such pin
// (or, on the Max, where the signal sits on the XL9555 expander instead).
constexpr int8_t PIN_NONE = -1;
struct RevisionPins {
  Revision revision;
  bool implemented;     // only an implemented revision is driven
  int8_t epdReset;      // panel RST
  int8_t touchReset;    // touch controller RST
  int8_t backlight;     // panel front light
  int8_t modemEnable;   // A7682E rail (6609_EN)
  int8_t loraEnable;    // SX1262 rail
  int8_t gpsEnable;     // GPS rail
  int8_t gyroEnable;    // BHI260AP 1.8 V rail
  int8_t motor;         // vibration motor
};

constexpr RevisionPins V10_PINS = {Revision::V10, true,
                                   /*epdReset=*/PIN_NONE, /*touchReset=*/45, /*backlight=*/PIN_NONE,
                                   /*modemEnable=*/41, /*loraEnable=*/46, /*gpsEnable=*/39,
                                   /*gyroEnable=*/38, /*motor=*/2};
// Declared for the revisions this library will add; nothing drives them yet.
// Their pins are listed in docs/lilygo-tdeck-pro-support.md.
constexpr RevisionPins V11_PINS = {Revision::V11, false, PIN_NONE, PIN_NONE, PIN_NONE, PIN_NONE,
                                   PIN_NONE, PIN_NONE, PIN_NONE, PIN_NONE};
constexpr RevisionPins MAX_PINS = {Revision::Max, false, PIN_NONE, PIN_NONE, PIN_NONE, PIN_NONE,
                                   PIN_NONE, PIN_NONE, PIN_NONE, PIN_NONE};

// The revision this build drives (one profile per revision).
constexpr RevisionPins BUILD_PINS = V10_PINS;

}  // namespace BoardTDeckPro
