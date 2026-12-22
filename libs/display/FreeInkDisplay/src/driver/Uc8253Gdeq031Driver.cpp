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
constexpr uint8_t CMD_CASCADE = 0xE0;     // CCSET
constexpr uint8_t CMD_FORCE_TEMP = 0xE5;  // TSSET

constexpr uint8_t PSR_SOFT_RESET = 0x1E;  // RST_N = 0
constexpr uint8_t PSR_OTP_BW = 0x1F;      // RES=00 (resolution from TRES/OTP), REG=0 (OTP LUT), KW, UD, SHL, run
constexpr uint8_t PSR_SECOND = 0x0D;
constexpr uint8_t CDI_FULL = 0x97;
constexpr uint8_t CDI_FAST = 0xD7;
constexpr uint8_t TSFIX = 0x02;
constexpr uint8_t TEMP_FAST = 0x79;

constexpr uint16_t MAX_CTRL_ROW_BYTES = 64;  // controller rows up to 512 px
}  // namespace

Uc8253Gdeq031Driver::Uc8253Gdeq031Driver()
    : _fbW(BoardConfig::ACTIVE.displayWidth),
      _fbH(BoardConfig::ACTIVE.displayHeight),
      _fbWb(BoardConfig::ACTIVE.displayWidth / 8) {}

uint32_t Uc8253Gdeq031Driver::spiHz() const {
  // The vendor factory firmware runs this panel at 2 MHz on the shared bus.
  return BoardConfig::ACTIVE.displaySpiHz != 0 ? BoardConfig::ACTIVE.displaySpiHz : 2000000;
}

PanelGeometry Uc8253Gdeq031Driver::geometry() const {
  return {_fbW, _fbH, _fbWb, static_cast<uint32_t>(_fbWb) * _fbH};
}

int8_t Uc8253Gdeq031Driver::spiMiso() const { return BoardConfig::ACTIVE.sd.miso; }
int8_t Uc8253Gdeq031Driver::coCs() const { return BoardConfig::ACTIVE.sd.cs; }

// Rotate the landscape framebuffer into the controller's portrait RAM: controller
// row cy (0.._fbW-1) is framebuffer column cy, read bottom to top, so controller
// pixel (cx,cy) is framebuffer (cy, _fbH-1-cx).
void Uc8253Gdeq031Driver::writePlane(EpdBus& bus, const uint8_t command, const uint8_t* fb) {
  const uint16_t rowBytes = _fbH / 8;
  if (rowBytes > MAX_CTRL_ROW_BYTES) return;
  bus.cmd(command);
  auto txn = bus.beginTxn();
  uint8_t row[MAX_CTRL_ROW_BYTES];
  for (uint16_t cy = 0; cy < _fbW; cy++) {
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

void Uc8253Gdeq031Driver::initController(EpdBus& bus) {
  if (_hibernating && BoardConfig::ACTIVE.display.rst >= 0) {
    bus.reset();
  } else {
    bus.cmd(CMD_PANEL_SETTING);
    bus.data(PSR_SOFT_RESET);
    bus.data(PSR_SECOND);
    delay(1);
  }
  _hibernating = false;
  _isScreenOn = false;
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
}

void Uc8253Gdeq031Driver::begin(EpdBus& bus) {
  // A board with a reset line starts from a clean controller; V1.0 has none.
  if (BoardConfig::ACTIVE.display.rst >= 0) _hibernating = true;
  initController(bus);
}

void Uc8253Gdeq031Driver::display(EpdBus& bus, const uint8_t* fb, const uint8_t* prev, RefreshMode mode,
                                  bool turnOff) {
  // GxEPD2 re-initializes after every update ("needed, reason unknown"). It also
  // clears a forced temperature left by the previous fast refresh.
  initController(bus);

  const bool fast = mode == RefreshMode::Fast;
  writePlane(bus, CMD_DTM1, fast && prev != nullptr ? prev : fb);
  writePlane(bus, CMD_DTM2, fb);
  if (fast) {
    bus.cmd(CMD_CASCADE);
    bus.data(TSFIX);
    bus.cmd(CMD_FORCE_TEMP);
    bus.data(TEMP_FAST);
  }
  bus.cmd(CMD_VCOM_DATA_INTERVAL);
  bus.data(fast ? CDI_FAST : CDI_FULL);

  bus.cmd(CMD_POWER_ON);
  bus.waitBusy(" GDEQ031_PON");
  _isScreenOn = true;
  bus.cmd(CMD_DISPLAY_REFRESH);
  bus.waitBusy(" GDEQ031_DRF");
  if (turnOff) {
    bus.cmd(CMD_POWER_OFF);
    bus.waitBusy(" GDEQ031_POF");
    _isScreenOn = false;
  }
}

void Uc8253Gdeq031Driver::deepSleep(EpdBus& bus) {
  if (_isScreenOn) {
    bus.cmd(CMD_POWER_OFF);
    bus.waitBusy(" GDEQ031_POF");
    _isScreenOn = false;
  }
  if (BoardConfig::ACTIVE.display.rst < 0) return;  // nothing could wake it again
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
