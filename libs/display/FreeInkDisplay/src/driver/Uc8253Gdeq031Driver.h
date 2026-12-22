#pragma once

// UC8253 panel driver: Good Display GDEQ031T10 (3.1", 240x320 B/W) running the
// controller's OTP waveforms, as on the LilyGo T-Deck Pro.
//
// A sibling of Uc8253MurphyDriver, not a configuration of it: the same command
// set, but this glass uploads no LUTs (PSR 0x1F, REG=0 selects OTP), writes no
// power, booster, PLL, resolution or VCOM registers, and the board may have no
// reset line. The refresh is the sequence measured on a V1.0 (DATA-Deck
// 8b2b97c, confirmed on the glass), sent the same way every time:
//   00 1E 0D, wait BUSY   soft reset (or the reset line after a deep sleep)
//   00 1F 0D              panel setting (OTP LUT)
//   04, wait BUSY         power on: the soft reset switched the booster off
//   Fast only:            E0 02, E5 79, 50 D7, 91, 90 <full-screen window>
//   10 <on the glass>     the old plane, tracked here (white at power-up)
//   13 <new frame>
//   12, >= 300 us, wait BUSY
//   Fast only: 92         partial out, after BUSY
//   02, wait BUSY         power off
// Full and Half write no waveform registers: the OTP temperature-compensated
// waveform (about 3 s). Half is CrossPoint's periodic ghost clear, so it keeps
// the temperature range. Fast is the partial waveform (about 0.8 s).
// deepSleep: 07 A5 only with a reset pin. The controller leaves deep sleep only
// on a reset pulse, so a board without one (V1.0) stays at power off.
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

#include <vector>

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
  void writeShown(EpdBus& bus);
  void writeNew(EpdBus& bus, const uint8_t* fb);

  uint16_t _fbW;   // framebuffer width (320) = controller rows
  uint16_t _fbH;   // framebuffer height (240) = controller row length
  uint16_t _fbWb;  // framebuffer width bytes (40)
  // What is on the glass, in controller RAM layout (one plane, 9600 bytes on V1.0).
  std::vector<uint8_t> _shown;
  bool _hibernating = false;  // 07 A5 was sent; only a hardware reset wakes the controller
};

PanelDriver& uc8253Gdeq031Driver();

}  // namespace freeink
