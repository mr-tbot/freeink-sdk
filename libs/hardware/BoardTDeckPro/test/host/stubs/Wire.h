#pragma once
// Fake I2C bus for the T-Deck Pro board test: an ACK set per address and a
// TCA8418 keyboard model (registers, 10-event FIFO, K_INT on GPIO15).
#include <cstdint>
#include <deque>
#include <set>
#include <vector>

#include "Arduino.h"
struct WireStub {
  std::set<uint8_t> present = {0x1A, 0x34, 0x55, 0x6B};  // the owner's V1.0 scan
  int sda = -1, scl = -1;
  uint32_t hz = 0;
  uint8_t regs[0x30] = {};
  std::deque<uint8_t> fifo;
  std::vector<uint8_t> probes;  // every address a transmission went to
  uint8_t address = 0, pointer = 0, value = 0;
  std::vector<uint8_t> tx;
  bool haveValue = false;
  int begunAt = 0;  // eventSeq when begin() ran

  bool begin(int d, int c, uint32_t f) {
    sda = d;
    scl = c;
    hz = f;
    begunAt = ++eventSeq;
    return true;
  }
  void setTimeOut(int) {}
  void beginTransmission(uint8_t a) {
    address = a;
    tx.clear();
  }
  size_t write(uint8_t b) {
    tx.push_back(b);
    return 1;
  }
  int endTransmission(bool = true) {
    probes.push_back(address);
    if (!present.count(address)) return 2;
    if (address == 0x34 && !tx.empty()) {
      pointer = tx[0];
      if (tx.size() >= 2) writeReg(tx[0], tx[1]);
    }
    return 0;
  }
  uint8_t requestFrom(uint8_t a, uint8_t n, uint8_t) {
    if (a != 0x34 || n != 1 || !present.count(a)) return 0;
    value = readReg(pointer);
    haveValue = true;
    return 1;
  }
  int available() { return haveValue ? 1 : 0; }
  uint8_t read() {
    haveValue = false;
    return value;
  }

  // TCA8418 behavior.
  void updateInt() { gpioLevel[15] = ((regs[0x02] & 0x01) && (regs[0x01] & 0x01)) ? LOW : HIGH; }
  void writeReg(uint8_t reg, uint8_t v) {
    if (reg == 0x02) {
      regs[0x02] &= static_cast<uint8_t>(~v);  // write 1 to clear
      if (!fifo.empty()) regs[0x02] |= 0x01;   // events left: asserted again
    } else if (reg < sizeof regs) {
      regs[reg] = v;
    }
    updateInt();
  }
  uint8_t readReg(uint8_t reg) {
    if (reg == 0x03) return static_cast<uint8_t>(fifo.size());
    if (reg == 0x04) {
      if (fifo.empty()) return 0;
      const uint8_t e = fifo.front();
      fifo.pop_front();
      return e;
    }
    return reg < sizeof regs ? regs[reg] : 0;
  }
  // A key at [row][col] of the printed map; the matrix mirrors the columns.
  void key(int row, int col, bool press) {
    const uint8_t number = static_cast<uint8_t>(row * 10 + (9 - col) + 1);
    if (fifo.size() < 10) fifo.push_back(static_cast<uint8_t>(press ? (0x80 | number) : number));
    regs[0x02] |= 0x01;
    updateInt();
  }
};
inline WireStub Wire;
