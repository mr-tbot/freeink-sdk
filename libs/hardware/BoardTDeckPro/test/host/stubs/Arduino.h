#pragma once
// Host stand-in for the Arduino core: GPIO levels, modes and pad holds per pin,
// and a clock the test advances. A held pad keeps its level, as on the S3.
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#define IRAM_ATTR
constexpr int HIGH = 1, LOW = 0, INPUT = 1, OUTPUT = 3, INPUT_PULLUP = 5, INPUT_PULLDOWN = 6, FALLING = 2;
inline unsigned long fakeNow = 1000;
inline int gpioLevel[49];
inline int gpioMode[49];  // -1 = never configured
inline bool gpioHeld[49];
inline unsigned swallowedWrites = 0;  // writes a held pad ignored
// Order of events: when each pin was first driven HIGH, and when I2C started.
inline int eventSeq = 0;
inline int firstHighAt[49];
inline int inputAt[49];      // last switch to INPUT
inline int lastDriveAt[49];  // last mode change or write
inline void resetGpio() {
  for (int i = 0; i < 49; i++) {
    gpioLevel[i] = HIGH;
    gpioMode[i] = -1;
    gpioHeld[i] = false;
    firstHighAt[i] = 0;
    inputAt[i] = 0;
    lastDriveAt[i] = 0;
  }
}
inline void pinMode(int p, int m) {
  if (gpioHeld[p]) {
    ++swallowedWrites;
    return;
  }
  gpioMode[p] = m;
  lastDriveAt[p] = ++eventSeq;
  if (m == INPUT) inputAt[p] = eventSeq;
}
inline void digitalWrite(int p, int v) {
  if (gpioHeld[p]) {
    ++swallowedWrites;
    return;
  }
  gpioLevel[p] = v;
  lastDriveAt[p] = ++eventSeq;
  if (v == HIGH && gpioMode[p] == OUTPUT && firstHighAt[p] == 0) firstHighAt[p] = ++eventSeq;
}
inline int digitalRead(int p) { return gpioLevel[p]; }
inline unsigned long millis() { return fakeNow; }
inline void delay(unsigned long ms) { fakeNow += ms; }
inline void delayMicroseconds(unsigned) {}
struct SerialStub {};
inline SerialStub Serial;
