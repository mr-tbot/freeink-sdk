#pragma once
#include "../Arduino.h"
using gpio_num_t = int;
inline void gpio_hold_en(gpio_num_t p) { gpioHeld[p] = true; }
inline void gpio_hold_dis(gpio_num_t p) { gpioHeld[p] = false; }
inline int gpio_set_level(gpio_num_t p, unsigned v) {
  digitalWrite(p, static_cast<int>(v));
  return 0;
}
