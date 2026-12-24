#include <BoardT5S3.h>
#include <LgfxEpdConfig.h>
#include <Wire.h>

namespace {

constexpr int kDefaultVcomMv = -1600;
constexpr uint8_t kTpsRegEnable = 0x01;
constexpr uint8_t kTpsRegVcom = 0x03;
constexpr uint8_t kTpsRegPowerGood = 0x0F;
constexpr uint8_t kTpsEnableOutputs = 0x3F;

#define LUT_MAKE(d0, d1, d2, d3, d4, d5, d6, d7, d8, d9, da, db, dc, dd, de, df) \
  (uint32_t)((d0 << 0) | (d1 << 2) | (d2 << 4) | (d3 << 6) | (d4 << 8) | (d5 << 10) | (d6 << 12) | \
             (d7 << 14) | (d8 << 16) | (d9 << 18) | (da << 20) | (db << 22) | (dc << 24) | \
             (dd << 26) | (de << 28) | (df << 30))

// Single waveform for BOTH the B/W base push and the AA gray overlay push.
// Panel_EPD's per-pixel diff embeds the epd_mode LUT offset in the stored
// value, so alternating modes between the two pushes of a page turn defeats
// the diff and re-drives the whole screen — the LovyanGFX default lut_fast
// then flashes every white pixel black for two frames (the full-screen black
// "swipe"). Using one LUT under one mode keeps unchanged pixels skipped.
// Columns 0/15 carry the lut_fast drive (changed B/W text pixels), with eight
// landing frames where the default has six: six leave a changed pixel short of
// its rail on this glass, which shows as the shape of what stood there before.
// columns 1-6 / 9-14 carry the AA nudge for the gray levels AA produces.
constexpr uint32_t kFastLut[] = {
    LUT_MAKE(2, 1, 1, 1, 1, 1, 1, 3, 3, 2, 2, 2, 2, 2, 2, 1),
    LUT_MAKE(2, 3, 1, 1, 1, 1, 3, 3, 3, 3, 2, 2, 2, 2, 3, 1),
    LUT_MAKE(1, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 2),
    LUT_MAKE(1, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 2),
    LUT_MAKE(1, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 2),
    LUT_MAKE(1, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 2),
    LUT_MAKE(1, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 2),
    LUT_MAKE(1, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 2),
    LUT_MAKE(1, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 2),
    LUT_MAKE(1, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 2),
    ~0u,
    0u,
};

// The clean refresh (Half and Full), cut for this panel.
//
// LovyanGFX's stock lut_text is tuned for another panel and leaves the previous
// screen standing as a faint shape here: it lands each rail with six frames,
// which does not saturate this glass, and then idles for nineteen frames (0.67 s
// at this board's 35 ms frame) that drive nothing.
//
// This table drives every pixel away from its target for kCleanAwayFrames, so
// that old ink and old paper share one history, and then to its target for
// kCleanLandFrames. Together with the two eraser frames Panel_EPD prepends, the
// away phase is a full rail visit from either source. No idle frames.
//
// ponytail: one fixed length, for room temperature. A cold panel needs a longer
// landing (the vendor waveform asks 24 frames at 15 C against 14 at 35 C in its
// own frame time). Raise kCleanLandFrames if shapes come back in a cold room, or
// select by the TPS65185 thermistor as jpirnay's ED047TC2 waveform branch does.
constexpr int kCleanAwayFrames = 8;
constexpr int kCleanLandFrames = 16;

// Stock lut_text rows, kept for the gray columns 1..14 that the anti-aliasing
// overlay addresses. Columns 0 and 15 are replaced below.
constexpr uint32_t kStockTextRows[] = {
    LUT_MAKE(2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 1),
    LUT_MAKE(2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 1),
    LUT_MAKE(2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 1),
    LUT_MAKE(2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 1, 2, 2, 2, 1),
    LUT_MAKE(2, 2, 2, 2, 1, 2, 2, 2, 2, 2, 2, 1, 2, 2, 2, 1),
    LUT_MAKE(1, 2, 2, 1, 1, 1, 1, 1, 3, 3, 1, 1, 3, 3, 1, 2),
    LUT_MAKE(1, 3, 3, 1, 1, 1, 1, 3, 3, 1, 1, 1, 1, 3, 1, 2),
    LUT_MAKE(1, 3, 3, 1, 2, 2, 1, 1, 1, 1, 2, 1, 1, 1, 1, 2),
    LUT_MAKE(3, 1, 3, 2, 2, 2, 1, 1, 1, 2, 2, 1, 1, 1, 2, 3),
    LUT_MAKE(1, 1, 1, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2),
    LUT_MAKE(1, 1, 1, 1, 1, 1, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2),
    LUT_MAKE(1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 3, 3, 3, 3, 2),
};

constexpr size_t kCleanLutStep = kCleanAwayFrames + kCleanLandFrames + 1;

// Codes: 1 = to black, 2 = to white, 3 = no operation, 0 = end of table.
const uint32_t* cleanLut() {
  static uint32_t lut[kCleanLutStep];
  constexpr size_t stockRows = sizeof(kStockTextRows) / sizeof(kStockTextRows[0]);
  for (size_t row = 0; row + 1 < kCleanLutStep; ++row) {
    const uint32_t grays = (row < stockRows ? kStockTextRows[row] : ~0u) & 0x3FFFFFFCu;
    const bool away = row < static_cast<size_t>(kCleanAwayFrames);
    const uint32_t black = away ? 2u : 1u;  // column 0
    const uint32_t white = away ? 1u : 2u;  // column 15
    lut[row] = grays | black | (white << 30);
  }
  lut[kCleanLutStep - 1] = 0u;
  return lut;
}

// A bank that drives nothing. The driver pushes white through it ahead of a
// clean refresh that follows another clean refresh, so that Panel_EPD drives the
// whole screen again and not only the ink (LgfxEpdConfig.h,
// cleanBankNeedsFreshBackground). No refresh of this firmware uses epd_fastest.
constexpr uint32_t kNoDriveLut[] = {0u};

#undef LUT_MAKE

bool writeTpsRegister(uint8_t reg, const uint8_t* data, size_t len) {
  BoardT5S3::ScopedI2CLock lock;
  Wire.beginTransmission(T5S3_TPS65185_ADDR);
  Wire.write(reg);
  if (data && len) Wire.write(data, len);
  return Wire.endTransmission() == 0;
}

bool writeTpsRegister8(uint8_t reg, uint8_t value) { return writeTpsRegister(reg, &value, 1); }

bool readTpsRegister(uint8_t reg, uint8_t* data, size_t len) {
  if (!data || !len) return false;
  BoardT5S3::ScopedI2CLock lock;
  Wire.beginTransmission(T5S3_TPS65185_ADDR);
  Wire.write(reg);
  if (Wire.endTransmission(false) != 0) return false;
  const uint8_t want = static_cast<uint8_t>(len);
  if (Wire.requestFrom(static_cast<uint8_t>(T5S3_TPS65185_ADDR), want) != want) {
    while (Wire.available()) Wire.read();
    return false;
  }
  for (size_t i = 0; i < len; ++i) data[i] = Wire.read();
  return true;
}

bool waitForPcaPinHigh(uint8_t pin, uint32_t timeoutMs) {
  const uint32_t start = millis();
  bool high = false;
  while (millis() - start < timeoutMs) {
    if (BoardT5S3::readPca9535Pin(pin, &high) && high) return true;
    delay(1);
  }
  return false;
}

bool waitForTpsReady(uint32_t timeoutMs) {
  const uint32_t start = millis();
  uint8_t powerGood = 0;
  while (millis() - start < timeoutMs) {
    if (readTpsRegister(kTpsRegPowerGood, &powerGood, 1) && (powerGood & 0xFA) == 0xFA) return true;
    delay(1);
  }
  return false;
}

bool prepareEpdPower() {
  // Deselect the SX1262 before the EPD bus is built, and do it here rather than
  // anywhere else, because this hook is the last thing that runs before
  // Bus_EPD::init() (LgfxEpdDriver.cpp, FreeInkBusEPD::init()).
  //
  // pinPwr below is T5S3_LORA_CS (GPIO46) and has to stay a real GPIO: it is
  // handed to the i80 driver as dc_gpio_num, and the IDF rejects a negative one
  // (esp_lcd_panel_io_i80.c, lcd_i80_bus_configure_gpio). GPIO46 is also the
  // LoRa radio's NSS, on the same SPI bus as the SD card. Bus_EPD::init() then
  // makes it an output with lgfx::pinMode(), which does NOT write a level
  // (common.cpp, the gpio_hi() there is guarded to non-output modes), so the pin
  // keeps whatever the output register held -- 0 out of reset. That asserts the
  // radio's chip select for the whole run, and measured on hardware 2026-09-03
  // the SD card is unreadable whenever the radio is selected while its supply
  // rail is off.
  //
  // Writing the level here survives, for the same reason the bug exists: nothing
  // downstream sets it. Between the i80 bus setup and the pinMode that hands the
  // pad back to plain GPIO out, the peripheral drives DC on it for a few
  // microseconds, and that is the one window this does not cover.
  pinMode(T5S3_LORA_CS, OUTPUT);
  digitalWrite(T5S3_LORA_CS, HIGH);

  pinMode(EP_STV, OUTPUT);
  digitalWrite(EP_STV, LOW);

  bool ok = true;
  ok &= BoardT5S3::setPca9535PinMode(PCA9535_IO10_EP_OE, OUTPUT);
  ok &= BoardT5S3::setPca9535PinMode(PCA9535_IO11_EP_MODE, OUTPUT);
  ok &= BoardT5S3::setPca9535PinMode(PCA9535_IO13_TPS_PWRUP, OUTPUT);
  ok &= BoardT5S3::setPca9535PinMode(PCA9535_IO14_VCOM_CTRL, OUTPUT);
  ok &= BoardT5S3::setPca9535PinMode(PCA9535_IO15_TPS_WAKEUP, OUTPUT);
  ok &= BoardT5S3::setPca9535PinMode(PCA9535_IO16_TPS_PWR_GOOD, INPUT);
  ok &= BoardT5S3::setPca9535PinMode(PCA9535_IO17_TPS_INT, INPUT);
  ok &= BoardT5S3::writePca9535Pin(PCA9535_IO10_EP_OE, false);
  ok &= BoardT5S3::writePca9535Pin(PCA9535_IO11_EP_MODE, false);
  ok &= BoardT5S3::writePca9535Pin(PCA9535_IO13_TPS_PWRUP, false);
  ok &= BoardT5S3::writePca9535Pin(PCA9535_IO14_VCOM_CTRL, false);
  ok &= BoardT5S3::writePca9535Pin(PCA9535_IO15_TPS_WAKEUP, false);
  return ok;
}

void epdPowerOff() {
  BoardT5S3::writePca9535Pin(PCA9535_IO10_EP_OE, false);
  BoardT5S3::writePca9535Pin(PCA9535_IO11_EP_MODE, false);
  BoardT5S3::writePca9535Pin(PCA9535_IO13_TPS_PWRUP, false);
  BoardT5S3::writePca9535Pin(PCA9535_IO14_VCOM_CTRL, false);
  delay(1);
  BoardT5S3::writePca9535Pin(PCA9535_IO15_TPS_WAKEUP, false);
  digitalWrite(EP_STV, LOW);
}

bool epdPowerOn() {
  digitalWrite(EP_STV, HIGH);

  bool ok = true;
  ok &= BoardT5S3::writePca9535Pin(PCA9535_IO10_EP_OE, true);
  ok &= BoardT5S3::writePca9535Pin(PCA9535_IO11_EP_MODE, true);
  ok &= BoardT5S3::writePca9535Pin(PCA9535_IO15_TPS_WAKEUP, true);
  ok &= BoardT5S3::writePca9535Pin(PCA9535_IO13_TPS_PWRUP, true);
  ok &= BoardT5S3::writePca9535Pin(PCA9535_IO14_VCOM_CTRL, true);
  if (!ok) {
    epdPowerOff();
    return false;
  }

  delay(1);
  if (!waitForPcaPinHigh(PCA9535_IO16_TPS_PWR_GOOD, 400)) {
    epdPowerOff();
    return false;
  }
  if (!writeTpsRegister8(kTpsRegEnable, kTpsEnableOutputs)) {
    epdPowerOff();
    return false;
  }

  const uint16_t vcom = static_cast<uint16_t>(-kDefaultVcomMv / 10);
  const uint8_t vcomBytes[2] = {static_cast<uint8_t>(vcom & 0xFF), static_cast<uint8_t>(vcom >> 8)};
  if (!writeTpsRegister(kTpsRegVcom, vcomBytes, sizeof(vcomBytes))) {
    epdPowerOff();
    return false;
  }
  if (!waitForTpsReady(400)) {
    epdPowerOff();
    return false;
  }
  return true;
}

}  // namespace

namespace freeink {

const LgfxEpdConfig& lilygoT5S3LgfxConfig() {
  static const LgfxEpdConfig cfg = {
      {EP_D0, EP_D1, EP_D2, EP_D3, EP_D4, EP_D5, EP_D6, EP_D7},
      EP_STH,
      EP_STV,
      // pinOe: -1, not a dummy pin. This panel's real output-enable is
      // PCA9535_IO10_EP_OE, driven by the hooks above, so LovyanGFX needs no OE
      // of its own. It used to carry T5S3_LORA_CS as a placeholder, which put
      // the LoRa radio's chip select on an EPD pin. lgfx tolerates -1: pinMode()
      // returns early for a pin past GPIO_NUM_MAX and gpio_hi/gpio_lo are
      // guarded on pin >= 0.
      -1,
      EP_LEH,
      EP_CKH,
      EP_CKV,
      // pinPwr: still T5S3_LORA_CS and it has to be, because this one reaches
      // the i80 driver as dc_gpio_num and a negative value is rejected. There is
      // no free GPIO on this board to give it instead. prepareEpdPower() above
      // deselects it before the bus is built, which is what makes it harmless.
      T5S3_LORA_CS,
      16000000,
      8,
      0,
      {&prepareEpdPower, &epdPowerOn, &epdPowerOff},
      nullptr,
      0,
      cleanLut(),
      kCleanLutStep,
      kFastLut,
      sizeof(kFastLut) / sizeof(kFastLut[0]),
      kNoDriveLut,
      1,
      true,  // cleanBankNeedsFreshBackground
  };
  return cfg;
}

}  // namespace freeink
