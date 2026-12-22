#pragma once

// UC8253 panel driver: Good Display GDEQ031T10 (3.1", 240x320 B/W) running the
// controller's OTP waveforms, as on the LilyGo T-Deck Pro.
//
// A sibling of Uc8253MurphyDriver, not a configuration of it: the same command
// set, but this glass uploads no LUTs (PSR 0x1F, REG=0 selects OTP), writes no
// power, booster, PLL, resolution or VCOM registers, and the board may have no
// reset line. The sequences follow GxEPD2's GxEPD2_310_GDEQ031T10, which the
// vendor ships:
//   * Before every refresh: a soft reset (PSR 1E 0D) and PSR 1F 0D. A hardware
//     reset replaces the soft one only after a deep sleep, and only when the
//     profile has a reset pin.
//   * Full and Half: both planes get the new frame and the panel runs its
//     temperature-compensated OTP waveform (no forced temperature, about 3 s at
//     25 C). Half is the periodic ghost clear CrossPoint asks for, and a forced
//     temperature would narrow the range it clears at.
//   * Fast: old frame to DTM1, new frame to DTM2, CCSET TSFIX and a forced
//     temperature of 0x79 (GxEPD2's partial update), VCOM/data interval 0xD7.
//     The soft reset before the next refresh drops the forced temperature.
//   * deepSleep: power off, then 07 A5 only with a reset pin. The controller
//     leaves deep sleep only on a reset pulse, so a board without one (V1.0)
//     only powers off.
//
// Geometry comes from the profile: the framebuffer is displayWidth x
// displayHeight (320x240 landscape) and the controller RAM is its transpose
// (240x320 portrait). Controller pixel (cx,cy) shows framebuffer pixel
// (cy, displayHeight-1-cx), the same rotation as the Murphy driver.
//
// The panel shares SPI with the SD card (and a LoRa radio): spiMiso() and coCs()
// return the profile's SD MISO and CS so the bus comes up with MISO and the card
// stays deselected during panel transfers. Every refresh blocks until BUSY
// releases, so only one is ever in flight.
//
// Gray: none. grayscaleCapabilities() keeps the default (unsupported) and
// displayGray() does nothing, so a host that still runs a gray pass does not
// push its gray plane as a B/W page.
//
// Bench fallback: build with -DFREEINK_UC8253_GDEQ031_WRITE_TRES=1 to write the
// resolution register from the profile when a panel's OTP resolution is wrong
// (stripes in the bottom rows).
//
// Selection: linked only when FREEINK_DRIVER_UC8253_GDEQ031 (T-Deck Pro envs).

#include "PanelDriver.h"

namespace freeink {

class Uc8253Gdeq031Driver : public PanelDriver {
 public:
  Uc8253Gdeq031Driver();

  const char* controllerName() const override { return "UC8253"; }
  uint32_t spiHz() const override;
  BusyPolarity busyPolarity() const override { return BusyPolarity::ActiveLow; }
  PanelGeometry geometry() const override;
  int8_t spiMiso() const override;
  int8_t coCs() const override;

  void begin(EpdBus& bus) override;
  void deepSleep(EpdBus& bus) override;
  void display(EpdBus& bus, const uint8_t* fb, const uint8_t* prev, RefreshMode mode, bool turnOff) override;
  void displayGray(EpdBus&, const uint8_t*, bool, const unsigned char*, bool) override {}

 private:
  void initController(EpdBus& bus);
  void writePlane(EpdBus& bus, uint8_t command, const uint8_t* fb);

  uint16_t _fbW;   // framebuffer width (320) = controller rows
  uint16_t _fbH;   // framebuffer height (240) = controller row length
  uint16_t _fbWb;  // framebuffer width bytes (40)
  bool _isScreenOn = false;
  bool _hibernating = false;  // 07 A5 was sent; only a hardware reset wakes the controller
};

PanelDriver& uc8253Gdeq031Driver();

}  // namespace freeink
