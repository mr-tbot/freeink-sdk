// GDEQ031T10 UC8253 driver (LilyGo T-Deck Pro): command sequences, the rotation
// into controller RAM, and sleep on a board without a reset line.
#include <BoardConfig.h>

#include <cassert>
#include <cstring>
#include <iostream>
#include <vector>

#include "driver/Uc8253Gdeq031Driver.h"

using namespace freeink;

namespace {
constexpr uint16_t FB_W = 320, FB_H = 240, FB_WB = FB_W / 8, CTRL_W = 240, CTRL_H = 320, CTRL_WB = CTRL_W / 8;
constexpr size_t PLANE = static_cast<size_t>(FB_WB) * FB_H;
#if defined(FREEINK_UC8253_GDEQ031_WRITE_TRES) && FREEINK_UC8253_GDEQ031_WRITE_TRES
constexpr bool TRES = true;
#else
constexpr bool TRES = false;
#endif

struct Frame {
  std::vector<uint8_t> bytes = std::vector<uint8_t>(PLANE, 0xFF);  // white
  void black(uint16_t x, uint16_t y) { bytes[static_cast<size_t>(y) * FB_WB + (x >> 3)] &= ~(0x80 >> (x & 7)); }
  const uint8_t* data() const { return bytes.data(); }
};

using Seq = std::vector<std::pair<uint8_t, std::vector<uint8_t>>>;

// Commands with their payloads, plane payloads elided (checked separately).
Seq sequence(const EpdBus& bus) {
  Seq out;
  for (const auto& w : bus.writes) {
    if (w.command == 0x10 || w.command == 0x13) {
      assert(w.bytes.size() == static_cast<size_t>(CTRL_WB) * CTRL_H);
      assert(w.transactions == 1);  // one CS-low burst per plane
      out.push_back({w.command, {}});
    } else {
      out.push_back({w.command, w.bytes});
    }
  }
  return out;
}

Seq init() {
  Seq s = {{0x00, {0x1E, 0x0D}}, {0x00, {0x1F, 0x0D}}};
  if (TRES) s.push_back({0x61, {0xF0, 0x01, 0x40}});
  return s;
}

Seq concat(Seq a, const Seq& b) {
  a.insert(a.end(), b.begin(), b.end());
  return a;
}

const std::vector<uint8_t>& plane(const EpdBus& bus, uint8_t command) {
  for (auto it = bus.writes.rbegin(); it != bus.writes.rend(); ++it) {
    if (it->command == command) return it->bytes;
  }
  static const std::vector<uint8_t> none;
  assert(false && "plane not written");
  return none;
}

bool ramBit(const std::vector<uint8_t>& ram, uint16_t cx, uint16_t cy) {
  return (ram[static_cast<size_t>(cy) * CTRL_WB + (cx >> 3)] >> (7 - (cx & 7))) & 1;
}

const Seq FULL_TAIL = {{0x10, {}}, {0x13, {}}, {0x50, {0x97}}, {0x04, {}}, {0x12, {}}};
const Seq FAST_TAIL = {{0x10, {}}, {0x13, {}}, {0xE0, {0x02}}, {0xE5, {0x79}}, {0x50, {0xD7}}, {0x04, {}}, {0x12, {}}};

void testIdentityAndBus() {
  Uc8253Gdeq031Driver driver;
  assert(!std::strcmp(driver.controllerName(), "UC8253"));
  const PanelGeometry g = driver.geometry();
  assert(g.width == 320 && g.height == 240 && g.widthBytes == 40 && g.bufferSize == 9600);
  assert(driver.spiHz() == 2000000);  // profile 0 -> vendor 2 MHz
  BoardConfig::ACTIVE.displaySpiHz = 1000000;
  assert(driver.spiHz() == 1000000);
  BoardConfig::ACTIVE.displaySpiHz = 0;
  assert(driver.busyPolarity() == BusyPolarity::ActiveLow);
  assert(driver.spiMiso() == 47 && driver.coCs() == 48);  // shares the SD card's bus
  assert(!driver.grayscaleCapabilities().supported());
}

void testInitFullHalfFast() {
  unsigned resets = 0;
  EpdBus bus;
  bus.onReset = [&] { ++resets; };
  Uc8253Gdeq031Driver driver;
  driver.begin(bus);
  assert(sequence(bus) == init());  // soft reset only: V1.0 has no reset line

  Frame page, prev;
  page.black(10, 20);
  prev.black(30, 40);
  for (RefreshMode mode : {RefreshMode::Full, RefreshMode::Half}) {
    bus.clear();
    driver.display(bus, page.data(), prev.data(), mode, false);
    assert(sequence(bus) == concat(init(), FULL_TAIL));  // OTP waveform, temperature not forced
    assert(plane(bus, 0x10) == plane(bus, 0x13));        // both planes carry the new page
    assert(bus.waits == 2);                               // PON, DRF; the panel stays powered
  }
  bus.clear();
  driver.display(bus, page.data(), prev.data(), RefreshMode::Fast, true);
  assert(sequence(bus) == concat(concat(init(), FAST_TAIL), Seq{{0x02, {}}}));
  assert(bus.waits == 3);
  assert(plane(bus, 0x10) != plane(bus, 0x13));
  assert(!ramBit(plane(bus, 0x10), FB_H - 1 - 40, 30) && ramBit(plane(bus, 0x10), FB_H - 1 - 20, 10));  // old = prev
  assert(!ramBit(plane(bus, 0x13), FB_H - 1 - 20, 10) && ramBit(plane(bus, 0x13), FB_H - 1 - 40, 30));  // new = page

  // Single-buffer host: no previous frame, both planes new.
  bus.clear();
  driver.display(bus, page.data(), nullptr, RefreshMode::Fast, false);
  assert(sequence(bus) == concat(init(), FAST_TAIL));
  assert(plane(bus, 0x10) == plane(bus, 0x13));
  assert(resets == 0);
}

// The host owns the ghost-clear cadence (CrossPoint's every-N-pages Half refresh):
// the driver never promotes a fast refresh on its own, and the clearing refresh
// that follows a run of fast ones starts from a soft reset, which drops the
// forced temperature, and writes no forced temperature of its own.
void testGhostClearCadence() {
  EpdBus bus;
  Uc8253Gdeq031Driver driver;
  driver.begin(bus);
  Frame a, b;
  b.black(100, 100);
  for (int i = 0; i < 30; i++) {
    bus.clear();
    driver.display(bus, (i & 1 ? a : b).data(), (i & 1 ? b : a).data(), RefreshMode::Fast, false);
    assert(sequence(bus) == concat(init(), FAST_TAIL));
  }
  bus.clear();
  driver.display(bus, a.data(), b.data(), RefreshMode::Half, false);
  assert(sequence(bus) == concat(init(), FULL_TAIL));
}

void testSleepWithoutResetLine() {
  unsigned resets = 0;
  EpdBus bus;
  bus.onReset = [&] { ++resets; };
  Uc8253Gdeq031Driver driver;
  driver.begin(bus);
  Frame page;
  driver.display(bus, page.data(), nullptr, RefreshMode::Full, false);
  bus.clear();
  driver.deepSleep(bus);
  assert(sequence(bus) == (Seq{{0x02, {}}}));  // power off; no 07 A5, nothing could wake it
  bus.clear();
  driver.deepSleep(bus);  // already off: nothing to send
  assert(bus.writes.empty());
  bus.clear();
  driver.display(bus, page.data(), nullptr, RefreshMode::Fast, false);
  assert(sequence(bus) == concat(init(), FAST_TAIL));  // the soft reset still reaches it
  assert(resets == 0);
}

// A later revision with an EPD reset line sleeps fully and wakes by reset.
void testSleepWithResetLine() {
  BoardConfig::ACTIVE.display.rst = 16;
  unsigned resets = 0;
  EpdBus bus;
  bus.onReset = [&] { ++resets; };
  Uc8253Gdeq031Driver driver;
  driver.begin(bus);
  assert(resets == 1);
  const Seq full = init();
  const Seq afterReset(full.begin() + 1, full.end());  // no soft reset after a hardware one
  assert(sequence(bus) == afterReset);
  Frame page;
  bus.clear();
  driver.display(bus, page.data(), nullptr, RefreshMode::Fast, true);
  assert(resets == 1);  // refreshes soft-reset
  bus.clear();
  driver.deepSleep(bus);
  assert(sequence(bus) == (Seq{{0x07, {0xA5}}}));  // already powered off by turnOff
  bus.clear();
  driver.display(bus, page.data(), nullptr, RefreshMode::Full, false);
  assert(resets == 2);
  assert(sequence(bus) == concat(afterReset, FULL_TAIL));
  BoardConfig::ACTIVE.display.rst = -1;
}

// Framebuffer (x,y) lands on controller (239-y, x); every other bit stays white.
void testRotationIsPixelExact() {
  struct P {
    uint16_t x, y;
  };
  std::vector<P> points = {{0, 0}, {FB_W - 1, 0}, {0, FB_H - 1}, {FB_W - 1, FB_H - 1}};
  for (uint16_t y = 0; y < FB_H; y++) points.push_back({static_cast<uint16_t>(y * (FB_W - 1) / (FB_H - 1)), y});
  for (const P& p : points) {
    Frame page;
    page.black(p.x, p.y);
    EpdBus bus;
    Uc8253Gdeq031Driver driver;
    driver.display(bus, page.data(), nullptr, RefreshMode::Full, false);
    const auto& ram = plane(bus, 0x13);
    const uint16_t cx = static_cast<uint16_t>(FB_H - 1 - p.y), cy = p.x;
    assert(!ramBit(ram, cx, cy));
    size_t cleared = 0;
    for (uint8_t byte : ram) cleared += 8 - __builtin_popcount(byte);
    assert(cleared == 1);
  }
  // The corners by name, as the panel shows them in its native portrait frame.
  Frame corners;
  corners.black(0, 0);                 // framebuffer top-left
  corners.black(FB_W - 1, FB_H - 1);   // framebuffer bottom-right
  EpdBus bus;
  Uc8253Gdeq031Driver driver;
  driver.display(bus, corners.data(), nullptr, RefreshMode::Full, false);
  const auto& ram = plane(bus, 0x13);
  assert(!ramBit(ram, CTRL_W - 1, 0));  // -> controller top-right (cx 239, cy 0)
  assert(!ramBit(ram, 0, CTRL_H - 1));  // -> controller bottom-left (cx 0, cy 319)
  assert(ram[0] == 0xFF && ram[CTRL_WB - 1] == 0xFE);
}

void testGrayDoesNothing() {
  EpdBus bus;
  Uc8253Gdeq031Driver driver;
  Frame page;
  driver.displayGray(bus, page.data(), false, nullptr, false);
  assert(bus.writes.empty());
}
}  // namespace

int main() {
  testIdentityAndBus();
  testInitFullHalfFast();
  testGhostClearCadence();
  testSleepWithoutResetLine();
  testSleepWithResetLine();
  testRotationIsPixelExact();
  testGrayDoesNothing();
  std::cout << "PASS: UC8253 GDEQ031T10 init, full/half/fast, ghost-clear cadence, sleep without reset, rotation"
            << (TRES ? " (explicit TRES)" : "") << "\n";
}
