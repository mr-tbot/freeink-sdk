// GDEQ031T10 UC8253 driver (LilyGo T-Deck Pro): the refresh sequence measured
// on the owner's V1.0 (DATA-Deck 8b2b97c, confirmed on the glass), command by
// command with the BUSY waits in place; the old plane carrying what is on the
// glass; the rotation into controller RAM; and sleep on a board without a reset
// line.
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

// A command with its payload (planes elided, checked separately), or a BUSY wait.
constexpr int WAIT = -1;
using Step = std::pair<int, std::vector<uint8_t>>;
using Seq = std::vector<Step>;

Seq sequence(const EpdBus& bus) {
  Seq out;
  size_t wait = 0;
  for (size_t i = 0; i <= bus.writes.size(); i++) {
    while (wait < bus.busyWaitWriteCounts.size() && bus.busyWaitWriteCounts[wait] == i) {
      out.push_back({WAIT, {}});
      wait++;
    }
    if (i == bus.writes.size()) break;
    const auto& w = bus.writes[i];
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

Seq concat(Seq a, const Seq& b) {
  a.insert(a.end(), b.begin(), b.end());
  return a;
}

// Soft reset, wait; panel setting; (TRES); power on, wait.
Seq head() {
  Seq s = {{0x00, {0x1E, 0x0D}}, {WAIT, {}}, {0x00, {0x1F, 0x0D}}};
  if (TRES) s.push_back({0x61, {0xF0, 0x01, 0x40}});
  s.push_back({0x04, {}});
  s.push_back({WAIT, {}});
  return s;
}
// Normal (temperature-compensated) refresh: no waveform registers.
const Seq NORMAL_TAIL = {{0x10, {}}, {0x13, {}}, {0x12, {}}, {WAIT, {}}, {0x02, {}}, {WAIT, {}}};
// Partial: fixed temperature, the partial waveform, partial mode over the whole
// panel (x 0..239, y 0..319), planes, refresh, 0x92 only after BUSY, power off.
const Seq PARTIAL_TAIL = {{0xE0, {0x02}},
                          {0xE5, {0x79}},
                          {0x50, {0xD7}},
                          {0x91, {}},
                          {0x90, {0x00, 0xEF, 0x00, 0x00, 0x01, 0x3F, 0x01}},
                          {0x10, {}},
                          {0x13, {}},
                          {0x12, {}},
                          {WAIT, {}},
                          {0x92, {}},
                          {0x02, {}},
                          {WAIT, {}}};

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

bool allWhite(const std::vector<uint8_t>& ram) {
  for (uint8_t b : ram) {
    if (b != 0xFF) return false;
  }
  return true;
}

void testIdentityAndBus() {
  Uc8253Gdeq031Driver driver;
  assert(!std::strcmp(driver.controllerName(), "UC8253"));
  const PanelGeometry g = driver.geometry();
  assert(g.width == 320 && g.height == 240 && g.widthBytes == 40 && g.bufferSize == 9600);
  assert(driver.spiHz() == 2000000);  // profile 0 -> the measured 2 MHz
  BoardConfig::ACTIVE.displaySpiHz = 1000000;
  assert(driver.spiHz() == 1000000);
  BoardConfig::ACTIVE.displaySpiHz = 0;
  assert(driver.busyPolarity() == BusyPolarity::ActiveLow);
  assert(driver.spiMiso() == 47 && driver.coCs() == 48);  // shares the SD card's bus
  assert(!driver.grayscaleCapabilities().supported());
}

// Every mode, in the measured order. The old plane is what the previous refresh
// put on the glass, whatever the host passes as prev (CrossPoint passes nullptr
// in single-buffer mode), and white before the first refresh.
void testMeasuredSequence() {
  unsigned resets = 0;
  EpdBus bus;
  bus.onReset = [&] { ++resets; };
  Uc8253Gdeq031Driver driver;
  driver.begin(bus);
  assert(bus.writes.empty());  // V1.0: nothing until the first refresh

  Frame a, b, c;
  a.black(10, 20);
  b.black(30, 40);
  c.black(50, 60);

  const unsigned long us0 = fakeDelayUs;
  driver.display(bus, a.data(), nullptr, RefreshMode::Full, false);
  assert(sequence(bus) == concat(head(), NORMAL_TAIL));
  assert(fakeDelayUs - us0 >= 300);       // >= 300 us between 0x12 and the BUSY read
  assert(allWhite(plane(bus, 0x10)));     // power-up: taken as white
  assert(!ramBit(plane(bus, 0x13), FB_H - 1 - 20, 10));

  bus.clear();
  driver.display(bus, b.data(), nullptr, RefreshMode::Fast, false);
  assert(sequence(bus) == concat(head(), PARTIAL_TAIL));
  assert(plane(bus, 0x10) != plane(bus, 0x13));
  assert(!ramBit(plane(bus, 0x10), FB_H - 1 - 20, 10) && ramBit(plane(bus, 0x10), FB_H - 1 - 40, 30));  // old = a
  assert(!ramBit(plane(bus, 0x13), FB_H - 1 - 40, 30) && ramBit(plane(bus, 0x13), FB_H - 1 - 20, 10));  // new = b

  // A host prev that disagrees with the glass is ignored: the old plane is b.
  bus.clear();
  driver.display(bus, c.data(), a.data(), RefreshMode::Half, true);
  assert(sequence(bus) == concat(head(), NORMAL_TAIL));
  assert(!ramBit(plane(bus, 0x10), FB_H - 1 - 40, 30) && ramBit(plane(bus, 0x10), FB_H - 1 - 20, 10));

  // The same page again: old == new, and the panel is still powered on first.
  bus.clear();
  driver.display(bus, c.data(), nullptr, RefreshMode::Fast, false);
  assert(sequence(bus) == concat(head(), PARTIAL_TAIL));
  assert(plane(bus, 0x10) == plane(bus, 0x13));
  assert(resets == 0);
}

// The host owns the ghost-clear cadence (CrossPoint's every-N-pages Half
// refresh): the driver never promotes a fast refresh, and the clearing refresh
// after a run of fast ones starts from a soft reset with no waveform registers.
void testGhostClearCadence() {
  EpdBus bus;
  Uc8253Gdeq031Driver driver;
  driver.begin(bus);
  Frame a, b;
  b.black(100, 100);
  for (int i = 0; i < 30; i++) {
    bus.clear();
    driver.display(bus, (i & 1 ? a : b).data(), nullptr, RefreshMode::Fast, false);
    assert(sequence(bus) == concat(head(), PARTIAL_TAIL));
  }
  bus.clear();
  driver.display(bus, a.data(), nullptr, RefreshMode::Half, false);
  assert(sequence(bus) == concat(head(), NORMAL_TAIL));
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
  assert(bus.writes.empty());  // already powered off; no 07 A5, nothing could wake it
  driver.display(bus, page.data(), nullptr, RefreshMode::Fast, false);
  assert(sequence(bus) == concat(head(), PARTIAL_TAIL));  // the soft reset still reaches it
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
  Frame page;
  driver.display(bus, page.data(), nullptr, RefreshMode::Fast, true);
  assert(resets == 1);  // the first refresh starts from the reset line
  const Seq soft = head();
  const Seq afterReset = concat(Seq{{WAIT, {}}}, Seq(soft.begin() + 2, soft.end()));
  assert(sequence(bus) == concat(afterReset, PARTIAL_TAIL));
  bus.clear();
  driver.display(bus, page.data(), nullptr, RefreshMode::Fast, true);
  assert(resets == 1);  // later refreshes soft-reset
  assert(sequence(bus) == concat(head(), PARTIAL_TAIL));
  bus.clear();
  driver.deepSleep(bus);
  assert(sequence(bus) == (Seq{{0x07, {0xA5}}}));
  bus.clear();
  driver.display(bus, page.data(), nullptr, RefreshMode::Full, false);
  assert(resets == 2);
  assert(sequence(bus) == concat(afterReset, NORMAL_TAIL));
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
  corners.black(0, 0);                // framebuffer top-left
  corners.black(FB_W - 1, FB_H - 1);  // framebuffer bottom-right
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
  testMeasuredSequence();
  testGhostClearCadence();
  testSleepWithoutResetLine();
  testSleepWithResetLine();
  testRotationIsPixelExact();
  testGrayDoesNothing();
  std::cout << "PASS: UC8253 GDEQ031T10 measured refresh sequence (normal/partial), old plane = glass, "
               "ghost-clear cadence, sleep without reset, rotation"
            << (TRES ? " (explicit TRES)" : "") << "\n";
}
