// BQ25896 charge setup (LilyGo T-Deck Pro V1.0, 1400 mAh cell): configureCharger()
// writes the vendor factory profile (examples/factory/factory.ino
// bq25896_apply_factory_profile through XPowersLib) in its order: register reset,
// watchdog off, Hi-Z off, OTG off + charging on, BATFET on, 1000 mA input limit,
// 3.3 V SYS_MIN, 4208 mV, 512 mA fast charge, 128 mA precharge and termination,
// termination on. Built for the T5 S3 (same charger, no chargeCurrentMa), it
// writes nothing.
#include <cstdio>
#include <vector>

#include "../../src/BatteryMonitor.cpp"

namespace {
int checksRun = 0;
int checksFailed = 0;
#define CHECK(condition)                                               \
  do {                                                                 \
    ++checksRun;                                                       \
    if (!(condition)) {                                                \
      ++checksFailed;                                                  \
      std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #condition); \
    }                                                                  \
  } while (0)

// A model BQ25896 at 0x6B. Reset values: a model, not the datasheet (not on
// disk); only the bits the profile leaves alone have to survive.
constexpr uint8_t RESET[0x15] = {0x08, 0x06, 0x1D, 0x3A, 0x20, 0x13, 0x5E, 0x9D, 0x03, 0x44,
                                 0x93, 0x00, 0x00, 0x12, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x02};
uint8_t regs[0x15];
std::vector<std::pair<uint8_t, uint8_t>> writes;
bool present = true;
}  // namespace

bool hostI2cWrite(const uint8_t addr, const std::vector<uint8_t>& bytes) {
  if (addr != 0x6B || !present || bytes.size() != 2 || bytes[0] >= sizeof(regs)) return false;
  writes.push_back({bytes[0], bytes[1]});
  if (bytes[0] == 0x14 && (bytes[1] & 0x80)) {
    std::memcpy(regs, RESET, sizeof(regs));  // REG_RST: every register to its reset value, bit 7 self-clears
  } else {
    regs[bytes[0]] = bytes[1];
  }
  return true;
}
bool hostI2cRead(const uint8_t addr, const uint8_t reg, uint8_t* out, const size_t length) {
  if (addr != 0x6B || !present || length != 1 || reg >= sizeof(regs)) return false;
  *out = regs[reg];
  return true;
}

int main() {
  // Whatever another firmware left: Hi-Z on, OTG on, 2048 mA, watchdog on, BATFET off.
  std::memcpy(regs, RESET, sizeof(regs));
  regs[0x00] = 0xBF;
  regs[0x03] = 0x2A;
  regs[0x04] = 0x20;
  regs[0x09] = 0x64;

#if FREEINK_DEVICE_TDECK_PRO_V10
  CHECK(BoardConfig::ACTIVE.batteryGauge.chargeCurrentMa == 512);
  CHECK(BatteryMonitor::configureCharger());
  // The final register state, field by field.
  CHECK((regs[0x00] & 0x80) == 0);           // Hi-Z off
  CHECK((regs[0x00] & 0x3F) == 0x12);        // IINLIM 1000 mA
  CHECK((regs[0x03] & 0x20) == 0);           // OTG off
  CHECK((regs[0x03] & 0x10) == 0x10);        // charging on
  CHECK(((regs[0x03] >> 1) & 0x07) == 3);    // SYS_MIN 3.3 V
  CHECK((regs[0x04] & 0x7F) == 8);           // ICHG 512 mA
  CHECK((regs[0x05] >> 4) == 1);             // IPRECHG 128 mA
  CHECK((regs[0x05] & 0x0F) == 1);           // ITERM 128 mA
  CHECK((regs[0x06] >> 2) == 23);            // VREG 4208 mV
  CHECK((regs[0x06] & 0x03) == (RESET[0x06] & 0x03));  // BATLOWV / VRECHG kept
  CHECK((regs[0x07] & 0x30) == 0);           // watchdog off
  CHECK((regs[0x07] & 0x80) == 0x80);        // termination on
  CHECK((regs[0x07] & 0x4F) == (RESET[0x07] & 0x4F));  // other REG07 bits kept
  CHECK((regs[0x09] & 0x20) == 0);           // BATFET on
  CHECK((regs[0x02] & 0xC0) == (RESET[0x02] & 0xC0));  // ADC left alone (no continuous conversion)
  // Order: the reset first, the watchdog off right after it, before anything else.
  CHECK(writes.size() >= 2 && writes[0].first == 0x14 && (writes[0].second & 0x80));
  CHECK(writes[1].first == 0x07 && (writes[1].second & 0x30) == 0);
  // Each later write goes to the register the vendor sequence names, in order.
  const uint8_t order[] = {0x14, 0x07, 0x00, 0x03, 0x09, 0x00, 0x03, 0x06, 0x04, 0x05, 0x05, 0x07};
  size_t at = 0;
  for (const auto& w : writes) {
    while (at < sizeof(order) && order[at] != w.first) at++;
    CHECK(at < sizeof(order));
    at++;
  }
  // Again on the next boot: the reset runs every time (the vendor re-applies
  // the profile the same way), and the result is the same.
  const size_t firstRun = writes.size();
  uint8_t after[sizeof(regs)];
  std::memcpy(after, regs, sizeof(regs));
  CHECK(BatteryMonitor::configureCharger());
  CHECK(writes.size() > firstRun && writes[firstRun].first == 0x14);
  CHECK(std::memcmp(after, regs, sizeof(regs)) == 0);

  present = false;
  CHECK(!BatteryMonitor::configureCharger());
#else
  // T5 S3: the same BQ25896, no charge current in its profile: untouched.
  CHECK(BoardConfig::ACTIVE.batteryGauge.chargerType == BoardConfig::ChargerType::Bq25896);
  CHECK(BoardConfig::ACTIVE.batteryGauge.chargeCurrentMa == 0);
  CHECK(!BatteryMonitor::configureCharger());
  CHECK(writes.empty());
#endif

  std::printf("%d checks, %d failures\n", checksRun, checksFailed);
  return checksFailed == 0 ? 0 : 1;
}
