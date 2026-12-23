// BoardTDeckPro against a fake I2C bus: the revision check and pin policy,
// the TCA8418 decode, the key map, navigation buttons, text entry and sleep.
// Usage: test_board <v10|v11|max>; begin() runs once per process.
#include <BoardConfig.h>
#include <BoardTDeckPro.h>
#define private public
#include <InputManager.h>
#undef private
#include <Wire.h>

#include <cassert>
#include <cstdio>
#include <cstring>
#include <string>

InputManager::ButtonHook InputManager::s_buttonHook = nullptr;

using namespace BoardTDeckPro;

namespace {
constexpr uint8_t UP = 1 << InputManager::BTN_UP, DOWN = 1 << InputManager::BTN_DOWN,
                  LEFT = 1 << InputManager::BTN_LEFT, RIGHT = 1 << InputManager::BTN_RIGHT,
                  CONFIRM = 1 << InputManager::BTN_CONFIRM, BACK = 1 << InputManager::BTN_BACK;
constexpr int RAILS[] = {41, 46, 39, 38, 2, 42};  // modem, LoRa, GPS, gyro, motor, keyboard light

// Launcher boards/lilygo-t-deck-pro/interface.cpp _key_value_map, transcribed
// independently of the library: \b = Backspace, \r = Enter, \001 = Alt,
// \002 = Shift, \003 = Fn/Sym. The one factory key (row 3, column 6, '*' in
// the first two layers, where Launcher has none) is written in.
const char* const LAUNCHER[3][4] = {
    {"qwertyuiop", "asdfghjkl\b", "\001zxcvbnm$\r", "     \002* \003\002"},
    {"QWERTYUIOP", "ASDFGHJKL\b", "\001ZXCVBNM0\r", "     \002* \003\002"},
    {"#123()_-+@", "*456/:;'\"\b", "\001789?!,.0\r", "     \0020 \003\002"},
};

uint8_t hook() { return InputManager::s_buttonHook(); }

// Press and release one key inside a single poll, as a quick tap between two
// InputManager updates.
uint8_t tap(int row, int col) {
  Wire.key(row, col, true);
  Wire.key(row, col, false);
  return hook();
}

// Lets every pending tap pulse be taken and dropped.
void flushPulses() {
  for (int i = 0; i < 3; i++) {
    fakeNow += 100;
    hook();
  }
}

void testDecode() {
  keyboard::Decoded k;
  assert(!keyboard::decode(0x00, k));                         // empty FIFO slot
  assert(!keyboard::decode(0x80 | 41, k));                    // outside 4x10
  assert(!keyboard::decode(0x80 | 0x5B, k));                  // GPI event
  assert(keyboard::decode(0x81, k) && k.press && k.row == 0 && k.col == 9);   // key 1 = P
  assert(keyboard::decode(0x0A, k) && !k.press && k.row == 0 && k.col == 0);  // key 10 = Q, release
  assert(keyboard::decode(0x80 | 11, k) && k.row == 1 && k.col == 9);         // Backspace
  assert(keyboard::decode(0x80 | 31, k) && k.row == 3 && k.col == 9);         // right Shift
  assert(keyboard::decode(0x80 | 35, k) && k.row == 3 && k.col == 5);         // left Shift
  // The vendor's ranges: presses 129..163 and releases 1..35 decode, with
  // row = k / 10 and col = 9 - k % 10 (peri_keypad.cpp).
  for (int v = 1; v <= 40; v++) {
    keyboard::Decoded press, release;
    assert(keyboard::decode(static_cast<uint8_t>(0x80 | v), press) && keyboard::decode(static_cast<uint8_t>(v), release));
    assert(press.press && !release.press && press.row == release.row && press.col == release.col);
    assert(press.row == (v - 1) / 10 && press.col == 9 - (v - 1) % 10);
  }
}

void testBootV10() {
  // A previous deep sleep left every pin this board parks latched.
  for (int pin : {34, 48, 3, 4, 41, 46, 39, 38, 2, 42}) {
    gpioLevel[pin] = LOW;
    gpioHeld[pin] = true;
  }
  const ProbeResult& r = begin();
  assert(r.matches && r.detected == Revision::V10 && !r.ack20 && !r.ack5A && !r.ack23);
  assert(revisionMismatchText() == nullptr);
  assert(Wire.sda == 13 && Wire.scl == 14 && Wire.hz == 100000);
  // 0x5A three times, as the factory firmware.
  unsigned drv = 0;
  for (uint8_t a : Wire.probes) drv += a == 0x5A;
  assert(drv == 3);
  for (int pin : {34, 48, 3, 4}) assert(gpioMode[pin] == OUTPUT && gpioLevel[pin] == HIGH && !gpioHeld[pin]);
  for (int pin : {41, 39, 38, 2, 42}) assert(gpioMode[pin] == OUTPUT && gpioLevel[pin] == LOW && !gpioHeld[pin]);
  assert(gpioMode[46] == OUTPUT && gpioLevel[46] == HIGH);  // LoRa rail on while awake
  // Boot order on the shared SPI bus, before the app mounts the card: the panel
  // and card chip selects go HIGH before anything else (I2C included); the
  // radio's CS and RST go HIGH only after its rail is on.
  assert(firstHighAt[34] != 0 && firstHighAt[48] != 0 && firstHighAt[34] < Wire.begunAt &&
         firstHighAt[48] < Wire.begunAt);
  assert(firstHighAt[46] < firstHighAt[3] && firstHighAt[46] < firstHighAt[4]);
  assert(!keyboardLight());
  assert(gpioMode[40] == -1 && gpioMode[45] == -1);         // PWRKEY untouched; touch reset is InputManager's
  assert(BoardConfig::ACTIVE.touch.controller == BoardConfig::TouchController::Cst328);
  assert(&begin() == &r);  // once
}

void testMismatch(Revision expected, const char* name) {
  const ProbeResult& r = begin();
  assert(!r.matches && r.detected == expected);
  for (int pin : RAILS) assert(gpioMode[pin] == -1);  // no revision-specific pin driven
  assert(gpioMode[45] == -1 && gpioMode[16] == -1 && gpioMode[9] == -1);
  for (int pin : {34, 48}) assert(gpioMode[pin] == OUTPUT && gpioLevel[pin] == HIGH);  // panel and card deselected
  // The radio's rail is unknown on another revision: nothing driven into it.
  for (int pin : {3, 4}) assert(gpioMode[pin] == -1 && firstHighAt[pin] == 0);
  assert(BoardConfig::ACTIVE.touch.controller == BoardConfig::TouchController::None);
  const std::string text = revisionMismatchText();
  assert(text == std::string("This build is for T-Deck Pro V1.0; this unit looks like ") + name);
  prepareForSleep();  // keyboard only: still no revision pin
  for (int pin : RAILS) assert(gpioMode[pin] == -1 && !gpioHeld[pin]);
  for (int pin : {3, 4}) assert(gpioMode[pin] == -1 && !gpioHeld[pin]);
}

void testKeyboardInit() {
  assert(beginKeyboard());
  assert(Wire.regs[0x1D] == 0x0F && Wire.regs[0x1E] == 0xFF && Wire.regs[0x1F] == 0x03 && Wire.regs[0x01] == 0x01);
  assert(InputManager::hasButtonHook());
  assert(gpioMode[15] == INPUT_PULLUP);
}

void testNavigation() {
  struct K {
    int row, col;
    uint8_t bit;
  };
  const K keys[] = {{0, 1, UP},   {0, 7, UP},    {1, 1, DOWN},  {1, 7, DOWN},    {3, 7, DOWN},  {3, 0, DOWN},
                    {1, 0, LEFT}, {1, 6, LEFT},  {1, 2, RIGHT}, {1, 8, RIGHT},   {2, 9, CONFIRM}, {1, 9, BACK},
                    {0, 0, 0},    {2, 1, 0},     {3, 6, 0}};
  for (const K& k : keys) {
    flushPulses();
    assert(tap(k.row, k.col) == k.bit);  // a tap inside one poll still reports
    fakeNow += 20;
    assert(hook() == k.bit);  // ...until InputManager's debounce has seen it twice
    fakeNow += 30;
    assert(hook() == 0);
  }
  // Updates far apart (a slow loop): the tap is still there on the next one.
  flushPulses();
  assert(tap(0, 1) == UP);
  fakeNow += 400;
  assert(hook() == UP);
  fakeNow += 400;
  assert(hook() == 0);
  // Updates close together: held past the debounce, however many calls that takes.
  flushPulses();
  assert(tap(1, 9) == BACK);
  for (int i = 0; i < 10; i++) {
    fakeNow += 1;
    assert(hook() == BACK);
  }
  fakeNow += 1;
  assert(hook() == BACK);  // 11 ms after the first report: taken
  fakeNow += 1;
  assert(hook() == 0);
  // Held: reported until the release, then the pulse runs out.
  flushPulses();
  Wire.key(1, 1, true);
  for (int i = 0; i < 10; i++) {
    assert(hook() == DOWN);
    fakeNow += 25;
  }
  Wire.key(1, 1, false);
  assert(hook() == 0);
  // Two buttons at once.
  Wire.key(0, 1, true);
  Wire.key(1, 9, true);
  assert(hook() == (UP | BACK));
  Wire.key(0, 1, false);
  Wire.key(1, 9, false);
  flushPulses();
  assert(hook() == 0);
}

void testIntGating() {
  flushPulses();
  // KE_IEN off: the event waits in the FIFO with INT high until the safety poll.
  Wire.regs[0x01] = 0;
  Wire.updateInt();
  fakeNow += 5;
  hook();  // reads only if 50 ms passed since the last read
  Wire.key(0, 1, true);
  fakeNow += 10;
  assert(hook() == 0 && Wire.fifo.size() == 1);
  fakeNow += 50;
  assert(hook() == UP && Wire.fifo.empty());
  Wire.key(0, 1, false);
  Wire.regs[0x01] = 0x01;
  flushPulses();
  // With KE_IEN the INT line triggers the read at once and is released after it.
  Wire.key(0, 7, true);
  assert(gpioLevel[15] == LOW);
  assert(hook() == UP && gpioLevel[15] == HIGH);
  Wire.key(0, 7, false);
  flushPulses();
}

freeink::KeyEvent typed() {
  freeink::KeyEvent e;
  assert(popKey(e));
  return e;
}

void press(int row, int col) { Wire.key(row, col, true), hook(); }
void release(int row, int col) { Wire.key(row, col, false), hook(); }
void typeKey(int row, int col) { press(row, col), release(row, col); }

void testTextEntry() {
  setTextEntry(true);
  assert(textEntry());
  // Every character key in each layer against Launcher's table.
  for (int layer = 0; layer < 3; layer++) {
    if (layer == 1) press(3, 5);  // Shift held
    if (layer == 2) press(3, 8);  // Sym held
    for (int row = 0; row < 4; row++) {
      for (int col = 0; col < 10; col++) {
        const char want = LAUNCHER[layer][row][col];
        if (want == '\001' || want == '\002' || want == '\003') continue;  // modifiers queue nothing
        typeKey(row, col);
        const auto e = typed();
        if (want == '\b') {
          assert(e.ch == 0 && e.special == freeink::SpecialKey::Backspace);
        } else if (want == '\r') {
          assert(e.ch == 0 && e.special == freeink::SpecialKey::Enter);
        } else {
          assert(e.ch == want && e.special == freeink::SpecialKey::None);
        }
        assert(e.keycode == row * 10 + (9 - col) + 1);
        assert(e.mods == (layer == 1 ? 0x02 : 0));
      }
    }
    if (layer == 1) release(3, 5);
    if (layer == 2) release(3, 8);
  }
  freeink::KeyEvent none;
  assert(!popKey(none));  // modifiers and releases queue nothing

  // Sym held, then Shift: caps lock, until toggled again the same way.
  press(3, 8), typeKey(3, 9), release(3, 8);
  typeKey(0, 0);
  assert(typed().ch == 'Q');
  press(3, 8), typeKey(3, 9), release(3, 8);
  typeKey(0, 0);
  assert(typed().ch == 'q');

  // Alt + Backspace = Escape.
  press(2, 0), typeKey(1, 9), release(2, 0);
  const auto esc = typed();
  assert(esc.special == freeink::SpecialKey::Escape && esc.mods == 0x04);

  // Text mode reports no navigation buttons.
  Wire.key(0, 1, true);
  assert(hook() == 0);
  Wire.key(0, 1, false);
  hook();
  assert(typed().ch == 'w');

  // The queue holds 15 presses and drops the rest.
  for (int i = 0; i < 20; i++) typeKey(0, 0);
  int n = 0;
  while (popKey(none)) n++;
  assert(n == 15);

  // The keyboard light: a typed key turns it on for 5 s; a key in
  // navigation mode does not.
  typeKey(0, 0);
  assert(popKey(none) && keyboardLight() && gpioLevel[42] == HIGH);
  fakeNow += 4000;
  hook();
  assert(keyboardLight());
  typeKey(0, 1);  // another key: 5 s again
  assert(popKey(none));
  fakeNow += 4000;
  hook();
  assert(keyboardLight());
  fakeNow += 1100;
  hook();
  assert(!keyboardLight() && gpioLevel[42] == LOW);
  typeKey(0, 0);
  assert(popKey(none) && keyboardLight());

  // Back to navigation: queue and held keys cleared, light off.
  Wire.key(0, 0, true);
  hook();
  setTextEntry(false);
  assert(!popKey(none) && hook() == 0);
  assert(!keyboardLight() && gpioLevel[42] == LOW);
  Wire.key(0, 0, false);
  flushPulses();
  typeKey(1, 1);  // navigation: no light
  assert(!keyboardLight() && gpioLevel[42] == LOW);
  flushPulses();
}

void testSleep() {
  Wire.key(0, 0, true);  // pending: INT low
  assert(gpioLevel[15] == LOW);
  prepareForSleep();
  assert(Wire.fifo.empty() && gpioLevel[15] == HIGH);  // INT released, so it can wake the board
  // A hold outlasts the wake reset, so only this firmware may set one: begin()
  // releases it. A build under Launcher (SLEEP_HOLDS 0) holds nothing, since
  // Launcher boots on the wake and never releases a hold.
  if (FREEINK_TDECK_PRO_SLEEP_HOLDS) {
    for (int pin : {41, 46, 39, 38, 42}) assert(gpioHeld[pin] && gpioLevel[pin] == LOW);
    assert(gpioHeld[34] && gpioLevel[34] == HIGH);
    assert(BoardConfig::ACTIVE.sd.holdCsInSleep);  // PowerManager holds SD CS 48 HIGH
  } else {
    for (int pin = 0; pin < 49; pin++) assert(!gpioHeld[pin]);
    for (int pin : {41, 46, 39, 38, 42, 34}) assert(gpioMode[pin] == INPUT);
    assert(!BoardConfig::ACTIVE.sd.holdCsInSleep);
  }
  assert(!gpioHeld[45] && !gpioHeld[40]);
  // Motor, LoRa CS and RST are undriven, and CS and RST went undriven before the
  // radio's rail dropped (never HIGH into an unpowered radio).
  for (int pin : {2, 3, 4}) assert(gpioMode[pin] == INPUT && !gpioHeld[pin]);
  assert(inputAt[3] != 0 && inputAt[4] != 0 && inputAt[3] < lastDriveAt[46] && inputAt[4] < lastDriveAt[46]);
  assert(!keyboardLight());
  static_assert(WAKE_PIN_MASK == ((1ULL << 0) | (1ULL << 15)));
}
}  // namespace

int main(int argc, char** argv) {
  resetGpio();
  BoardConfig::ACTIVE = BoardConfig::LILYGO_TDECK_PRO_V10;
  const std::string scenario = argc > 1 ? argv[1] : "v10";
  testDecode();
  if (scenario == "v11") {
    Wire.present.insert(0x5A);
    testMismatch(Revision::V11, "V1.1");
  } else if (scenario == "max") {
    Wire.present.insert({0x20, 0x5A});
    testMismatch(Revision::Max, "Max");
  } else {
    testBootV10();
    testKeyboardInit();
    testNavigation();
    testIntGating();
    testTextEntry();
    testSleep();
  }
  std::printf("T-Deck Pro board (%s, sleep holds %d): revision check, pins, keyboard decode and map, navigation, text, sleep passed\n",
              scenario.c_str(), FREEINK_TDECK_PRO_SLEEP_HOLDS);
}
