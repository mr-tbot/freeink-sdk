#include "Uc8253Gdeq031Driver.h"

#include <BoardConfig.h>
#if FREEINK_DRIVER_UC8253_GDEQ031

namespace freeink {
namespace {
constexpr uint8_t CMD_PANEL_SETTING = 0x00;
constexpr uint8_t CMD_POWER_OFF = 0x02;
constexpr uint8_t CMD_POWER_ON = 0x04;
constexpr uint8_t CMD_DEEP_SLEEP = 0x07;
constexpr uint8_t CMD_DTM1 = 0x10;
constexpr uint8_t CMD_DISPLAY_REFRESH = 0x12;
constexpr uint8_t CMD_DTM2 = 0x13;
constexpr uint8_t CMD_VCOM_DATA_INTERVAL = 0x50;
constexpr uint8_t CMD_RESOLUTION = 0x61;
constexpr uint8_t CMD_PARTIAL_WINDOW = 0x90;
constexpr uint8_t CMD_PARTIAL_IN = 0x91;
constexpr uint8_t CMD_PARTIAL_OUT = 0x92;
constexpr uint8_t CMD_CASCADE = 0xE0;     // CCSET
constexpr uint8_t CMD_FORCE_TEMP = 0xE5;  // TSSET

constexpr uint8_t PSR_SOFT_RESET = 0x1E;  // RST_N = 0
constexpr uint8_t PSR_OTP_BW = 0x1F;      // RES=00 (resolution from TRES/OTP), REG=0 (OTP LUT), KW, UD, SHL, run
constexpr uint8_t PSR_SECOND = 0x0D;
constexpr uint8_t CDI_PARTIAL = 0xD7;
constexpr uint8_t TSFIX = 0x02;
constexpr uint8_t TEMP_PARTIAL = 0x79;

// BUSY falls within 200 us of a refresh command (datasheet); read it no sooner.
constexpr unsigned BUSY_ASSERT_US = 300;
constexpr uint16_t MAX_CTRL_ROW_BYTES = 64;  // controller rows up to 512 px
}  // namespace

Uc8253Gdeq031Driver::Uc8253Gdeq031Driver()
    : _fbW(BoardConfig::ACTIVE.displayWidth),
      _fbH(BoardConfig::ACTIVE.displayHeight),
      _fbWb(BoardConfig::ACTIVE.displayWidth / 8),
      // Controller RAM layout; white (the controller's 1) until a refresh puts something there.
      _shown(static_cast<size_t>(BoardConfig::ACTIVE.displayHeight / 8) * BoardConfig::ACTIVE.displayWidth, 0xFF) {}

uint32_t Uc8253Gdeq031Driver::spiHz() const {
  // The vendor factory firmware runs this panel at 2 MHz on the shared bus.
  return BoardConfig::ACTIVE.displaySpiHz != 0 ? BoardConfig::ACTIVE.displaySpiHz : 2000000;
}

PanelGeometry Uc8253Gdeq031Driver::geometry() const {
  return {_fbW, _fbH, _fbWb, static_cast<uint32_t>(_fbWb) * _fbH};
}

int8_t Uc8253Gdeq031Driver::spiMiso() const { return BoardConfig::ACTIVE.sd.miso; }
int8_t Uc8253Gdeq031Driver::coCs() const { return BoardConfig::ACTIVE.sd.cs; }

// DTM1 gets what is on the glass, as tracked in _shown.
void Uc8253Gdeq031Driver::writeShown(EpdBus& bus) {
  bus.cmd(CMD_DTM1);
  auto txn = bus.beginTxn();
  const uint16_t rowBytes = _fbH / 8;
  for (uint16_t cy = 0; cy < _fbW; cy++) txn.writeBytes(&_shown[static_cast<size_t>(cy) * rowBytes], rowBytes);
}

// DTM2 gets the new frame, rotated from the landscape framebuffer into the
// controller's portrait RAM: controller row cy (0.._fbW-1) is framebuffer
// column cy, read bottom to top, so controller pixel (cx,cy) is framebuffer
// (cy, _fbH-1-cx). Each row also becomes the tracked on-glass row: DTM1 already
// went out, and the refresh that follows puts this frame on the glass.
void Uc8253Gdeq031Driver::writeNew(EpdBus& bus, const uint8_t* fb) {
  const uint16_t rowBytes = _fbH / 8;
  bus.cmd(CMD_DTM2);
  auto txn = bus.beginTxn();
  for (uint16_t cy = 0; cy < _fbW; cy++) {
    uint8_t* row = &_shown[static_cast<size_t>(cy) * rowBytes];
    for (uint16_t b = 0; b < rowBytes; b++) row[b] = 0;
    const uint8_t shift = static_cast<uint8_t>(7 - (cy & 7));
    for (uint16_t cx = 0; cx < _fbH; cx++) {
      const uint16_t srcY = static_cast<uint16_t>(_fbH - 1 - cx);
      if ((fb[static_cast<size_t>(srcY) * _fbWb + (cy >> 3)] >> shift) & 0x01) {
        row[cx >> 3] |= static_cast<uint8_t>(0x80 >> (cx & 7));
      }
    }
    txn.writeBytes(row, rowBytes);
  }
}

void Uc8253Gdeq031Driver::begin(EpdBus& bus) {
  // A board with a reset line starts from a clean controller; V1.0 has none,
  // and every refresh soft-resets anyway, so there is nothing to send here.
  if (BoardConfig::ACTIVE.display.rst >= 0) _hibernating = true;
  (void)bus;
}

// One refresh, every time from a known state, in the order measured on the
// owner's V1.0 (DATA-Deck 8b2b97c): soft reset, wait; panel setting; power on,
// wait (the soft reset switched the booster off); the mode's registers; DTM1 =
// what is on the glass, DTM2 = the new frame; refresh, wait; partial out after
// BUSY; power off, wait.
void Uc8253Gdeq031Driver::display(EpdBus& bus, const uint8_t* fb, const uint8_t* prev, RefreshMode mode,
                                  bool turnOff) {
  (void)prev;     // the driver keeps its own copy of the glass (_shown)
  (void)turnOff;  // the panel is powered off after every refresh, as measured
  const uint16_t rowBytes = _fbH / 8;
  if (rowBytes > MAX_CTRL_ROW_BYTES || _shown.size() != static_cast<size_t>(rowBytes) * _fbW) return;

  if (_hibernating && BoardConfig::ACTIVE.display.rst >= 0) {
    bus.reset();
  } else {
    bus.cmd(CMD_PANEL_SETTING);
    bus.data(PSR_SOFT_RESET);
    bus.data(PSR_SECOND);
  }
  // The reset's BUSY pulse is short and may already be over: no assertion grace.
  bus.waitBusy(BusyPolarity::ActiveLowReady, " GDEQ031_RST");
  _hibernating = false;
  bus.cmd(CMD_PANEL_SETTING);
  bus.data(PSR_OTP_BW);
  bus.data(PSR_SECOND);
#if defined(FREEINK_UC8253_GDEQ031_WRITE_TRES) && FREEINK_UC8253_GDEQ031_WRITE_TRES
  // HRES (controller row length) then VRES (controller rows), from the profile.
  bus.cmd(CMD_RESOLUTION);
  bus.data(static_cast<uint8_t>(_fbH & 0xF8));
  bus.data(static_cast<uint8_t>(_fbW >> 8));
  bus.data(static_cast<uint8_t>(_fbW & 0xFF));
#else
  (void)CMD_RESOLUTION;
#endif
  bus.cmd(CMD_POWER_ON);
  bus.waitBusy(" GDEQ031_PON");

  // Full and Half: the OTP temperature-compensated waveform (about 3 s), no
  // registers. Fast: the partial waveform at a fixed temperature over a
  // full-screen window.
  const bool partial = mode == RefreshMode::Fast;
  if (partial) {
    bus.cmd(CMD_CASCADE);
    bus.data(TSFIX);
    bus.cmd(CMD_FORCE_TEMP);
    bus.data(TEMP_PARTIAL);
    bus.cmd(CMD_VCOM_DATA_INTERVAL);
    bus.data(CDI_PARTIAL);
    bus.cmd(CMD_PARTIAL_IN);
    const uint16_t xEnd = static_cast<uint16_t>(_fbH - 1);  // controller columns, byte-aligned end | 7
    const uint16_t yEnd = static_cast<uint16_t>(_fbW - 1);  // controller rows
    bus.cmd(CMD_PARTIAL_WINDOW);
    bus.data(0x00);
    bus.data(static_cast<uint8_t>(xEnd | 7));
    bus.data(0x00);
    bus.data(0x00);
    bus.data(static_cast<uint8_t>(yEnd >> 8));
    bus.data(static_cast<uint8_t>(yEnd & 0xFF));
    bus.data(0x01);
  }
  writeShown(bus);
  writeNew(bus, fb);

  bus.cmd(CMD_DISPLAY_REFRESH);
  delayMicroseconds(BUSY_ASSERT_US);
  bus.waitBusy(" GDEQ031_DRF");
  if (partial) bus.cmd(CMD_PARTIAL_OUT);  // only once BUSY is released
  bus.cmd(CMD_POWER_OFF);
  bus.waitBusy(" GDEQ031_POF");
}

void Uc8253Gdeq031Driver::deepSleep(EpdBus& bus) {
  // Every refresh already ends powered off. Deep sleep only with a reset line:
  // the controller leaves it only on a reset pulse, and V1.0 has none.
  if (BoardConfig::ACTIVE.display.rst < 0) return;
  bus.cmd(CMD_DEEP_SLEEP);
  bus.data(0xA5);
  _hibernating = true;
}

PanelDriver& uc8253Gdeq031Driver() {
  static Uc8253Gdeq031Driver instance;
  return instance;
}

}  // namespace freeink
#endif  // FREEINK_DRIVER_UC8253_GDEQ031
