#pragma once
// Fake Hynitron CST328 at 0x1A for the T-Deck Pro touch test. A write of a
// 16-bit register followed by a read serves `info` (0xD1F4) or `frame`
// (0xD000); every transmission is recorded so the test can check commands and
// acknowledgements.
#include <cstdint>
#include <cstring>
#include <vector>

#include "Arduino.h"
struct WireStub {
  uint8_t info[28] = {};
  uint8_t frame[7] = {};
  bool nackReads = false;  // the controller answers no read
  std::vector<std::vector<uint8_t>> sent;  // every completed write to 0x1A
  unsigned reads = 0;                      // successful 0xD000 reads
  uint8_t address = 0, rx[32] = {};
  std::vector<uint8_t> tx;
  unsigned offset = 0, len = 0;
  bool begin(int, int, uint32_t) { return true; }
  void setTimeOut(int) {}
  void beginTransmission(uint8_t a) {
    address = a;
    tx.clear();
  }
  size_t write(uint8_t b) {
    tx.push_back(b);
    return 1;
  }
  size_t write(const uint8_t* p, size_t n) {
    tx.insert(tx.end(), p, p + n);
    return n;
  }
  int endTransmission(bool = true) {
    if (address != 0x1A) return 2;
    sent.push_back(tx);
    return 0;
  }
  uint8_t requestFrom(uint8_t a, uint8_t n, uint8_t) {
    offset = len = 0;
    if (a != 0x1A || nackReads || sent.empty() || sent.back().size() != 2 || n > sizeof rx) return 0;
    const uint16_t reg = static_cast<uint16_t>(sent.back()[0] << 8 | sent.back()[1]);
    if (reg == 0xD1F4 && n == sizeof info) {
      memcpy(rx, info, n);
    } else if (reg == 0xD000 && n == sizeof frame) {
      memcpy(rx, frame, n);
      ++reads;
    } else {
      return 0;
    }
    return static_cast<uint8_t>(len = n);
  }
  int available() { return static_cast<int>(len - offset); }
  uint8_t read() { return rx[offset++]; }
  void end() {}
};
inline WireStub Wire;
