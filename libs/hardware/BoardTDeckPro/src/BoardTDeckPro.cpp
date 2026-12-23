#include <Arduino.h>
#include <BoardConfig.h>
#include <BoardTDeckPro.h>
#include <I2cBusLock.h>
#include <InputManager.h>
#include <Wire.h>
#include <driver/gpio.h>

#include <cstdio>
#include <initializer_list>

// The SX1262 shares SCK/MOSI/MISO with the panel and the SD card. The vendor
// factory firmware and Launcher both keep its rail on while awake, with its CS
// and RST HIGH, so an unpowered radio never sits on the bus. 0 turns the rail
// off while awake and parks CS and RST LOW instead (never HIGH into an
// unpowered chip): a bench setting for the SD bring-up, not a tested mode.
#ifndef FREEINK_TDECK_PRO_LORA_RAIL_AWAKE
#define FREEINK_TDECK_PRO_LORA_RAIL_AWAKE 1
#endif

namespace BoardTDeckPro {
namespace {
// TCA8418 registers (TI datasheet; Adafruit_TCA8418_registers.h).
constexpr uint8_t REG_CFG = 0x01;
constexpr uint8_t REG_INT_STAT = 0x02;
constexpr uint8_t REG_KEY_LCK_EC = 0x03;
constexpr uint8_t REG_KEY_EVENT_A = 0x04;
constexpr uint8_t REG_KP_GPIO_1 = 0x1D;  // rows 0-7
constexpr uint8_t REG_KP_GPIO_2 = 0x1E;  // columns 0-7
constexpr uint8_t REG_KP_GPIO_3 = 0x1F;  // columns 8-9
constexpr uint8_t CFG_KE_IEN = 0x01;      // key events assert INT
constexpr uint8_t INT_K = 0x01;
constexpr uint8_t INT_GPI = 0x02;
constexpr uint8_t INT_OVR_FLOW = 0x08;
constexpr uint8_t FIFO_DEPTH = 10;

constexpr uint8_t ROWS = 4, COLS = 10;
// INT is the trigger; this also reads when INT never asserts (not verified on a device).
constexpr unsigned long SAFETY_POLL_MS = 50;
// A key pressed and released between two polls still reports its button until
// InputManager has taken it: it must see the same state on two updates more
// than its DEBOUNCE_DELAY (5 ms) apart, however far apart its updates are.
// Twice that here, so a millisecond tick between its clock read and ours cannot
// drop the pulse one update early.
constexpr unsigned long PULSE_DEBOUNCE_MS = 10;
constexpr uint8_t QUEUE_LEN = 16;
// The keyboard light stays on this long after a key typed into a text field.
constexpr unsigned long KEYBOARD_LIGHT_MS = 5000;

// Key codes in the maps besides printable ASCII.
constexpr uint8_t K_NONE = 0x00;
constexpr uint8_t K_BKSP = 0x08;
constexpr uint8_t K_ENTER = 0x0D;
constexpr uint8_t K_SHIFT = 0x81;
constexpr uint8_t K_ALT = 0x82;
constexpr uint8_t K_SYM = 0x83;

// [layer][row][column], columns as printed left to right. Launcher's
// boards/lilygo-t-deck-pro/interface.cpp map (value_first/second/third), with
// one key from the factory map: Launcher gives the key at row 3, column 6
// ("Opt") no character in its first two layers, and the factory
// examples/factory/peri_keypad.cpp map has '*' there.
constexpr uint8_t KEYMAP[3][ROWS][COLS] = {
    {{'q', 'w', 'e', 'r', 't', 'y', 'u', 'i', 'o', 'p'},
     {'a', 's', 'd', 'f', 'g', 'h', 'j', 'k', 'l', K_BKSP},
     {K_ALT, 'z', 'x', 'c', 'v', 'b', 'n', 'm', '$', K_ENTER},
     {' ', ' ', ' ', ' ', ' ', K_SHIFT, '*', ' ', K_SYM, K_SHIFT}},
    {{'Q', 'W', 'E', 'R', 'T', 'Y', 'U', 'I', 'O', 'P'},
     {'A', 'S', 'D', 'F', 'G', 'H', 'J', 'K', 'L', K_BKSP},
     {K_ALT, 'Z', 'X', 'C', 'V', 'B', 'N', 'M', '0', K_ENTER},
     {' ', ' ', ' ', ' ', ' ', K_SHIFT, '*', ' ', K_SYM, K_SHIFT}},
    {{'#', '1', '2', '3', '(', ')', '_', '-', '+', '@'},
     {'*', '4', '5', '6', '/', ':', ';', '\'', '"', K_BKSP},
     {K_ALT, '7', '8', '9', '?', '!', ',', '.', '0', K_ENTER},
     {' ', ' ', ' ', ' ', ' ', K_SHIFT, '0', ' ', K_SYM, K_SHIFT}},
};

// Navigation: InputManager button bit + 1 per key, 0 = none. WASD and IJKL,
// Enter, Backspace, and Space as page forward.
constexpr uint8_t NU = InputManager::BTN_UP + 1, ND = InputManager::BTN_DOWN + 1, NL = InputManager::BTN_LEFT + 1,
                  NR = InputManager::BTN_RIGHT + 1, NC = InputManager::BTN_CONFIRM + 1, NB = InputManager::BTN_BACK + 1;
constexpr uint8_t NAVMAP[ROWS][COLS] = {
    {0, NU, 0, 0, 0, 0, 0, NU, 0, 0},
    {NL, ND, NR, 0, 0, 0, NL, ND, NR, NB},
    {0, 0, 0, 0, 0, 0, 0, 0, 0, NC},
    {ND, ND, ND, ND, ND, 0, 0, ND, 0, 0},
};

ProbeResult g_probe;
bool g_begun = false;
bool g_keyboard = false;
bool g_text = false;
uint64_t g_down = 0;  // pressed keys, bit row * COLS + col
unsigned long g_lastPoll = 0;
unsigned long g_pulseFirstReported[8] = {};  // when the hook first returned the pulse
uint8_t g_navPulse = 0;      // buttons tapped and not yet taken by InputManager
uint8_t g_pulseReported = 0;  // pulses the hook has returned at least once
uint8_t g_pulseTaken = 0;     // pulses returned again past the debounce: InputManager has them
unsigned long g_lightOffAt = 0;  // keyboard light: on until then (0 = off)
bool g_shift = false, g_alt = false, g_sym = false, g_caps = false;
freeink::KeyEvent g_queue[QUEUE_LEN];
uint8_t g_head = 0, g_tail = 0;

bool ack(uint8_t addr) {
  const freeink::I2cBusLock busLock;
  Wire.beginTransmission(addr);
  return Wire.endTransmission() == 0;
}

bool writeReg(uint8_t reg, uint8_t value) {
  const freeink::I2cBusLock busLock;
  Wire.beginTransmission(pins::ADDR_KEYBOARD);
  Wire.write(reg);
  Wire.write(value);
  return Wire.endTransmission() == 0;
}

bool readReg(uint8_t reg, uint8_t& value) {
  const freeink::I2cBusLock busLock;
  Wire.beginTransmission(pins::ADDR_KEYBOARD);
  Wire.write(reg);
  if (Wire.endTransmission(false) != 0) return false;
  if (Wire.requestFrom(pins::ADDR_KEYBOARD, static_cast<uint8_t>(1), static_cast<uint8_t>(true)) != 1) return false;
  value = Wire.read();
  return true;
}

// Undriven, with no hold left on it.
void releasePin(int8_t pin) {
  if (pin < 0) return;
  gpio_hold_dis(static_cast<gpio_num_t>(pin));
  pinMode(pin, INPUT);
}

// Drive `pin` and latch it through deep sleep (PowerManager::deepSleep enables
// the deep-sleep hold). The hold outlasts the wake reset; begin() releases it.
// With FREEINK_TDECK_PRO_SLEEP_HOLDS 0 the pin is released instead.
void holdPin(int8_t pin, uint8_t level) {
  if (pin < 0) return;
  if (!FREEINK_TDECK_PRO_SLEEP_HOLDS) return releasePin(pin);
  const auto g = static_cast<gpio_num_t>(pin);
  gpio_hold_dis(g);
  pinMode(pin, OUTPUT);
  digitalWrite(pin, level);
  gpio_hold_en(g);
}

void setLight(bool on) {
  if (!g_probe.matches) return;  // GPIO42 is this revision's keyboard light only
  digitalWrite(pins::KEYBOARD_LED, on ? HIGH : LOW);
  if (!on) g_lightOffAt = 0;
}

void push(const freeink::KeyEvent& event) {
  const uint8_t next = static_cast<uint8_t>((g_head + 1) % QUEUE_LEN);
  if (next == g_tail) return;  // full: drop the newest
  g_queue[g_head] = event;
  g_head = next;
}

void handleEvent(uint8_t event, unsigned long now) {
  keyboard::Decoded key;
  if (!keyboard::decode(event, key)) return;
  const uint8_t bit = static_cast<uint8_t>(key.row * COLS + key.col);
  if (key.press) {
    g_down |= 1ULL << bit;
  } else {
    g_down &= ~(1ULL << bit);
  }
  const uint8_t base = KEYMAP[0][key.row][key.col];
  // Modifiers, as Launcher: Shift and Sym act while held; Shift pressed while Sym
  // is held toggles caps lock.
  if (base == K_SHIFT) {
    if (key.press && g_sym) g_caps = !g_caps;
    g_shift = key.press;
    return;
  }
  if (base == K_SYM) {
    g_sym = key.press;
    return;
  }
  if (base == K_ALT) {
    g_alt = key.press;
    return;
  }
  if (!key.press) return;
  if (!g_text) {
    if (const uint8_t nav = NAVMAP[key.row][key.col]) {
      const uint8_t bit = static_cast<uint8_t>(1U << (nav - 1));
      g_navPulse |= bit;
      g_pulseReported &= static_cast<uint8_t>(~bit);
      g_pulseTaken &= static_cast<uint8_t>(~bit);
    }
    return;
  }
  // A key typed into a text field lights the keys for a while.
  setLight(true);
  g_lightOffAt = now + KEYBOARD_LIGHT_MS;
  if (g_lightOffAt == 0) g_lightOffAt = 1;
  const uint8_t layer = g_sym ? 2 : ((g_shift != g_caps) ? 1 : 0);
  const uint8_t code = KEYMAP[layer][key.row][key.col];
  if (code == K_NONE) return;
  freeink::KeyEvent out;
  out.keycode = static_cast<uint8_t>(key.row * COLS + (COLS - 1 - key.col) + 1);  // the TCA8418 key number
  out.mods = static_cast<uint8_t>(((g_shift != g_caps) ? 0x02 : 0) | (g_alt ? 0x04 : 0));
  if (code == K_ENTER) {
    out.special = freeink::SpecialKey::Enter;
  } else if (code == K_BKSP) {
    out.special = g_alt ? freeink::SpecialKey::Escape : freeink::SpecialKey::Backspace;
  } else {
    out.ch = static_cast<char>(code);
  }
  push(out);
}

uint8_t navButtons(unsigned long now) {
  uint8_t bits = 0;
  for (uint8_t bit = 0; bit < ROWS * COLS; bit++) {
    if (!(g_down >> bit & 1)) continue;
    if (const uint8_t nav = NAVMAP[bit / COLS][bit % COLS]) bits |= static_cast<uint8_t>(1U << (nav - 1));
  }
  // A pulse is dropped only after the hook returned it on two calls more than the
  // debounce apart (InputManager has then committed the press), then once more.
  for (uint8_t b = 0; b < 8; b++) {
    const uint8_t bit = static_cast<uint8_t>(1U << b);
    if (!(g_navPulse & bit)) continue;
    if (g_pulseTaken & bit) {
      g_navPulse &= static_cast<uint8_t>(~bit);
      g_pulseReported &= static_cast<uint8_t>(~bit);
      g_pulseTaken &= static_cast<uint8_t>(~bit);
      continue;
    }
    if (!(g_pulseReported & bit)) {
      g_pulseReported |= bit;
      g_pulseFirstReported[b] = now;
    } else if (now - g_pulseFirstReported[b] > PULSE_DEBOUNCE_MS) {
      g_pulseTaken |= bit;
    }
    bits |= bit;
  }
  return bits;
}

uint8_t buttonHook() {
  pollKeyboard();
  return g_text ? 0 : navButtons(millis());
}

void drainKeyboard() {
  uint8_t event = 0;
  for (uint8_t i = 0; i < FIFO_DEPTH && readReg(REG_KEY_EVENT_A, event) && event != 0; i++) {
  }
  writeReg(REG_INT_STAT, INT_K | INT_GPI | INT_OVR_FLOW);
}
}  // namespace

namespace keyboard {
bool decode(uint8_t event, Decoded& out) {
  const uint8_t number = event & 0x7F;
  if (number == 0 || number > ROWS * COLS) return false;
  const uint8_t k = static_cast<uint8_t>(number - 1);
  out.row = k / COLS;
  out.col = static_cast<uint8_t>(COLS - 1 - k % COLS);
  out.press = (event & 0x80) != 0;
  return true;
}
}  // namespace keyboard

const ProbeResult& begin() {
  if (g_begun) return g_probe;
  g_begun = true;

  // The panel and the card are powered on every revision: deselect them first.
  // A previous sleep may have latched these pins, so release the hold.
  BoardConfig::driveReleasingHold(pins::EPD_CS, HIGH);
  BoardConfig::driveReleasingHold(pins::SD_CS, HIGH);

  freeink::enableI2cBusLock();
  {
    const freeink::I2cBusLock busLock;
    Wire.begin(pins::I2C_SDA, pins::I2C_SCL, pins::I2C_HZ);
    Wire.setTimeOut(10);
  }
  g_probe.ack20 = ack(pins::ADDR_XL9555);
  // The vendor factory probes 0x5A three times.
  for (int i = 0; i < 3 && !g_probe.ack5A; i++) g_probe.ack5A = ack(pins::ADDR_DRV2605);
  g_probe.ack23 = ack(pins::ADDR_ALS);
  g_probe.detected = g_probe.ack20 ? Revision::Max : (g_probe.ack5A ? Revision::V11 : Revision::V10);
  g_probe.matches = g_probe.detected == BUILD_PINS.revision && BUILD_PINS.implemented;

  const bool loraRail = g_probe.matches && FREEINK_TDECK_PRO_LORA_RAIL_AWAKE;
  if (g_probe.matches) {
    const RevisionPins& p = BUILD_PINS;
    // Unused rails off. GPIO40 (modem PWRKEY) is left alone: the audio variant
    // has no modem, and its use there is not documented.
    for (const int8_t pin : {p.modemEnable, p.gpsEnable, p.gyroEnable, p.motor, pins::KEYBOARD_LED}) {
      BoardConfig::driveReleasingHold(pin, LOW);
    }
    BoardConfig::driveReleasingHold(p.loraEnable, loraRail ? HIGH : LOW);
    // LoRa CS and RST, only once the rail is in a known state: HIGH (deselected,
    // out of reset) into a powered radio, as the vendor parks them; with the rail
    // off, released (input), so nothing drives an unpowered chip.
    if (loraRail) {
      BoardConfig::driveReleasingHold(pins::LORA_CS, HIGH);
      BoardConfig::driveReleasingHold(pins::LORA_RST, HIGH);
    } else {
      releasePin(pins::LORA_CS);
      releasePin(pins::LORA_RST);
    }
  } else {
    // The touch reset pin is another revision's backlight or rail. The radio's
    // rail is not this build's to know (V1.1 leaves it off, the Max's expander
    // floats it on), so LoRa CS and RST stay as they came out of reset.
    BoardConfig::ACTIVE.touch = BoardConfig::NO_TOUCH;
  }
  return g_probe;
}

const ProbeResult& probeResult() { return g_probe; }

const char* revisionName(Revision revision) {
  switch (revision) {
    case Revision::V10:
      return "V1.0";
    case Revision::V11:
      return "V1.1";
    case Revision::Max:
      return "Max";
  }
  return "?";
}

const char* revisionMismatchText() {
  if (!g_begun || g_probe.matches) return nullptr;
  static char text[80];
  snprintf(text, sizeof(text), "This build is for T-Deck Pro %s; this unit looks like %s",
           revisionName(BUILD_PINS.revision), revisionName(g_probe.detected));
  return text;
}

bool beginKeyboard() {
  pinMode(pins::KEYBOARD_INT, INPUT_PULLUP);
  g_keyboard = ack(pins::ADDR_KEYBOARD) && writeReg(REG_KP_GPIO_1, 0x0F) && writeReg(REG_KP_GPIO_2, 0xFF) &&
               writeReg(REG_KP_GPIO_3, 0x03) && writeReg(REG_CFG, CFG_KE_IEN);
  if (!g_keyboard) return false;
  drainKeyboard();
  g_down = 0;
  g_navPulse = g_pulseReported = g_pulseTaken = 0;
  g_shift = g_alt = g_sym = false;
  InputManager::setButtonHook(buttonHook);
  return true;
}

void setTextEntry(bool on) {
  g_text = on;
  g_down = 0;
  g_navPulse = g_pulseReported = g_pulseTaken = 0;
  g_head = g_tail = 0;
  setLight(false);  // only a key typed into the field turns it on
}

bool textEntry() { return g_text; }

bool popKey(freeink::KeyEvent& out) {
  if (g_tail == g_head) return false;
  out = g_queue[g_tail];
  g_tail = static_cast<uint8_t>((g_tail + 1) % QUEUE_LEN);
  return true;
}

bool keyboardLight() { return g_lightOffAt != 0; }

void pollKeyboard() {
  if (!g_keyboard) return;
  const unsigned long now = millis();
  if (g_lightOffAt != 0 && static_cast<long>(now - g_lightOffAt) >= 0) setLight(false);
  if (digitalRead(pins::KEYBOARD_INT) != LOW && now - g_lastPoll < SAFETY_POLL_MS) return;
  g_lastPoll = now;
  uint8_t count = 0;
  if (!readReg(REG_KEY_LCK_EC, count)) return;
  count &= 0x0F;
  for (uint8_t i = 0; i < count && i < FIFO_DEPTH; i++) {
    uint8_t event = 0;
    if (!readReg(REG_KEY_EVENT_A, event) || event == 0) break;
    handleEvent(event, now);
  }
  writeReg(REG_INT_STAT, INT_K | INT_OVR_FLOW);
}

void prepareForSleep() {
  // A pending event holds INT low, which would wake the board at once.
  if (g_keyboard) drainKeyboard();
  if (!g_probe.matches) return;
  g_lightOffAt = 0;
  const RevisionPins& p = BUILD_PINS;
  // LoRa CS and RST go undriven before the radio's rail drops, so neither is
  // HIGH into an unpowered radio. The motor driver's base has a 100 k pull-down
  // (schematic Q4/R40).
  for (const int8_t pin : {p.motor, pins::LORA_CS, pins::LORA_RST}) releasePin(pin);
  // Rails off and the panel deselected. A per-pad hold outlasts the wake reset
  // on the S3 (digital pads included: gpio_hal.h, "resume the hold function
  // when the chip wakes up"), and begin() releases it. Under a boot manager
  // that boots first on a wake (FREEINK_TDECK_PRO_SLEEP_HOLDS 0), holdPin()
  // releases the pin instead.
  for (const int8_t pin : {p.modemEnable, p.loraEnable, p.gpsEnable, p.gyroEnable, pins::KEYBOARD_LED}) {
    holdPin(pin, LOW);
  }
  holdPin(pins::EPD_CS, HIGH);
}

}  // namespace BoardTDeckPro
