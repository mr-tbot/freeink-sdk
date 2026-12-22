// LilyGo T-Deck Pro V1.0 CST328 touch: probe, frames built in the vendor's
// report format (hyn_cst3xx.c cst3xx_report), acknowledgements, INT gating,
// release, mount transform and the deep-sleep command.
#include <BoardConfig.h>
#include <Wire.h>
#define private public
#include <InputManager.h>
#undef private

#include <cassert>
#include <cstdio>

static_assert(FREEINK_DEVICE_TDECK_PRO_V10 && FREEINK_TOUCH_CST328);
static_assert(!FREEINK_TOUCH_CHSC6X && !FREEINK_TOUCH_GT911, "a T-Deck Pro build carries only its own driver");

namespace {
constexpr int IRQ = 12, RST = 45;
const std::vector<uint8_t> ACK = {0xD0, 0x00, 0xAB};

// One point-0 report as the controller sends it: [0] id<<4 | event (6 = down),
// [1] x[11:4], [2] y[11:4], [3] x[3:0]<<4 | y[3:0], [4] pressure,
// [5] key flag | finger count, [6] 0xAB marker.
void setFrame(unsigned rawX, unsigned rawY, bool down, uint8_t count = 1, uint8_t marker = 0xAB) {
  uint8_t* f = Wire.frame;
  f[0] = down ? 0x06 : 0x00;
  f[1] = static_cast<uint8_t>(rawX >> 4);
  f[2] = static_cast<uint8_t>(rawY >> 4);
  f[3] = static_cast<uint8_t>((rawX & 0x0F) << 4 | (rawY & 0x0F));
  f[4] = 0x20;
  f[5] = count;
  f[6] = marker;
}

// The vendor info block: fw_res_x at [4..5], fw_res_y at [6..7], little-endian.
void setInfo(unsigned resX, unsigned resY) {
  memset(Wire.info, 0, sizeof Wire.info);
  Wire.info[0] = 15;
  Wire.info[2] = 10;
  Wire.info[4] = static_cast<uint8_t>(resX);
  Wire.info[5] = static_cast<uint8_t>(resX >> 8);
  Wire.info[6] = static_cast<uint8_t>(resY);
  Wire.info[7] = static_cast<uint8_t>(resY >> 8);
  Wire.info[18] = 0x28;
  Wire.info[19] = 0x03;
}

// One update with INT asserted (level) so the driver reads a report.
void report(InputManager& in) {
  gpioLevels[IRQ] = LOW;
  fakeNow += 10;
  in.update();
  gpioLevels[IRQ] = HIGH;
}

void idle(InputManager& in, unsigned ms = 10) {
  fakeNow += ms;
  in.update();
}

bool sentLast(const std::vector<uint8_t>& bytes) { return !Wire.sent.empty() && Wire.sent.back() == bytes; }

void restoreProfile() { BoardConfig::ACTIVE = BoardConfig::LILYGO_TDECK_PRO_V10; }

InputManager& freshInput() {
  static InputManager* in = nullptr;
  restoreProfile();
  Wire.sent.clear();
  Wire.reads = 0;
  Wire.nackReads = false;
  gpioLevels[IRQ] = HIGH;
  gpioLevels[RST] = LOW;
  delete in;
  in = new InputManager;
  in->begin();
  return *in;
}

void testProbeAndResolution() {
  setInfo(240, 320);
  InputManager& in = freshInput();
  assert(in.hasTouch() && in.touchDataEnabled);
  assert(gpioLevels[RST] == HIGH);  // released after the reset pulse
  // Info mode, the info read, then normal mode.
  assert(Wire.sent.size() >= 3);
  assert((Wire.sent[0] == std::vector<uint8_t>{0xD1, 0x01}));
  assert((Wire.sent[1] == std::vector<uint8_t>{0xD1, 0xF4}));
  assert((Wire.sent[2] == std::vector<uint8_t>{0xD1, 0x09}));
  // Ranges from the reported resolution, in post-swap order.
  const auto& t = BoardConfig::ACTIVE.touch;
  assert(t.rawMinX == 0 && t.rawMaxX == 319 && t.rawMinY == 0 && t.rawMaxY == 239);
  assert(touchIsr != nullptr);  // falling-edge latch armed

  // A reported resolution of 0 keeps the profile's ranges and touch stays on.
  setInfo(0, 0);
  BoardConfig::ACTIVE.touch.rawMaxX = 300;  // freshInput() restores the profile's 319
  InputManager& in2 = freshInput();
  assert(in2.touchDataEnabled && BoardConfig::ACTIVE.touch.rawMaxX == 319);

  // No info block: an address that only acknowledges does not enable touch.
  setInfo(240, 320);
  restoreProfile();
  Wire.nackReads = true;
  Wire.sent.clear();
  InputManager silent;
  silent.begin();
  assert(!silent.touchDataEnabled);
  Wire.nackReads = false;
}

void testPressMoveRelease() {
  setInfo(240, 320);
  InputManager& in = freshInput();
  // fb x = raw y, fb y = 239 - raw x.
  setFrame(10, 20, true);
  report(in);
  assert(in.wasTouchPressed() && in.isTouchPressed());
  assert(in.touchPoint.x == 20 && in.touchPoint.y == 229);
  assert(sentLast(ACK));
  setFrame(12, 22, true);
  report(in);
  assert(in.isTouchPressed() && !in.wasTouchPressed());
  assert(in.touchUpPoint.x == 22 && in.touchUpPoint.y == 227);
  // The lift report (event nibble not 6) releases at once.
  setFrame(12, 22, false);
  report(in);
  assert(in.wasTouchReleased() && !in.isTouchPressed());
  float nx, ny;
  assert(in.wasTouchTap(nx, ny));
  assert(in.lastTouchHeldMs() == 10);  // first to last down sample, not to the lift
}

void testSkippedFramesAreAcknowledged() {
  InputManager& in = freshInput();
  struct Bad {
    const char* what;
    void (*make)();
  };
  const Bad bad[] = {
      {"key only", [] { setFrame(10, 20, true, 0x80); }},
      {"key with finger", [] { setFrame(10, 20, true, 0x81); }},
      {"no finger", [] { setFrame(10, 20, true, 0x00); }},
      {"no marker", [] { setFrame(10, 20, true, 1, 0x00); }},
      {"idle pattern", [] {
         setFrame(10, 20, true);
         Wire.frame[0] = 0xAB;
       }},
  };
  for (const auto& b : bad) {
    b.make();
    const unsigned before = Wire.reads;
    report(in);
    assert(Wire.reads == before + 1 && sentLast(ACK));
    assert(!in.isTouchPressed() && !in.wasTouchPressed());
    (void)b.what;
  }
  // A read the controller does not answer is acknowledged too.
  Wire.nackReads = true;
  setFrame(10, 20, true);
  Wire.sent.clear();
  report(in);
  assert(sentLast(ACK) && !in.isTouchPressed());
  Wire.nackReads = false;
}

void testIntGating() {
  InputManager& in = freshInput();
  setFrame(0, 0, false, 0);
  idle(in);  // the read begin() asked for
  const unsigned before = Wire.reads;
  setFrame(10, 20, true);
  idle(in, 50);  // INT high, no edge: no read
  assert(Wire.reads == before && !in.isTouchPressed());
  touchIsr();  // a pulse that ended before this poll
  idle(in);
  assert(Wire.reads == before + 1 && in.isTouchPressed());
}

void testReleaseTimerFallback() {
  InputManager& in = freshInput();
  setFrame(100, 100, true);
  report(in);
  assert(in.isTouchPressed());
  // No lift report arrives (INT stays high): the hold-over releases it.
  for (int i = 0; i < 20 && in.isTouchPressed(); i++) idle(in);
  assert(!in.isTouchPressed());
  assert(in.lastTouchHeldMs() == 0);  // one sample: held for no measured time
}

void testCorners() {
  setInfo(240, 320);
  InputManager& in = freshInput();
  struct C {
    unsigned rawX, rawY, x, y;
  };
  const C corners[] = {{0, 0, 0, 239}, {239, 0, 0, 0}, {0, 319, 319, 239}, {239, 319, 319, 0}};
  for (const auto& c : corners) {
    setFrame(c.rawX, c.rawY, true);
    report(in);
    assert(in.touchPoint.x == c.x && in.touchPoint.y == c.y);
    setFrame(c.rawX, c.rawY, false);
    report(in);
    assert(!in.isTouchPressed());
  }
}

void testScaledSwipe() {
  InputManager& in = freshInput();
  // Mean span (319 + 239) / 2 = 279: the 60-count swipe minimum becomes 26.
  assert(in.touchSwipeMinPx() == 26 && in.touchTapSlopPx() == 12);
  setFrame(120, 100, true);  // fb (100, 119)
  report(in);
  setFrame(120, 130, true);  // fb (130, 119): 30 counts right
  report(in);
  setFrame(120, 130, false);
  report(in);
  float a, b, c, d;
  assert(in.wasSwipe(a, b, c, d) && c > a);
}

void testSleepCommand() {
  InputManager& in = freshInput();
  assert(in.prepareForDeepSleep());
  assert((sentLast({0xD1, 0x05})));
  assert(touchIsr == nullptr && !in.touchDataEnabled);
}
}  // namespace

int main() {
  powerInterruptEnabled = false;  // the shared stub asserts on pin 2, the Picco's power key
  testProbeAndResolution();
  testPressMoveRelease();
  testSkippedFramesAreAcknowledged();
  testIntGating();
  testReleaseTimerFallback();
  testCorners();
  testScaledSwipe();
  testSleepCommand();
  std::puts("T-Deck Pro CST328 probe, frames, acknowledgements, INT gating, release, mount and sleep passed");
}
