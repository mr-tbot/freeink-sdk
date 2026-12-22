#!/usr/bin/env python3
"""Compile the real GDEQ031T10 UC8253 driver (T-Deck Pro) with a recording bus and host shims."""
from pathlib import Path
import os
import shutil
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent
SOURCE = HERE.parents[1] / "src"
STUBS = HERE / "pro_stubs"
# The T-Deck Pro V1.0 profile fields the driver reads. `rst` is a variable so the
# test can also model a board revision with a reset line.
BOARD_CONFIG = """#pragma once
#include <cstdint>
#define FREEINK_DRIVER_UC8253_GDEQ031 1
namespace BoardConfig {
struct Profile {
  uint16_t displayWidth = 320, displayHeight = 240;
  uint32_t displaySpiHz = 0;
  struct { int8_t sclk = 36, mosi = 33, cs = 34, dc = 35, rst = -1, busy = 37, powerEnable = -1; } display;
  struct { int8_t sclk = 36, miso = 47, mosi = 33, cs = 48; } sd;
};
inline Profile ACTIVE;
}
"""
with tempfile.TemporaryDirectory(prefix="uc8253_gdeq031-test-") as directory:
    root = Path(directory)
    for folder in ("driver", "bus"):
        (root / folder).mkdir()
    for name in ("Uc8253Gdeq031Driver.cpp", "Uc8253Gdeq031Driver.h", "PanelDriver.h"):
        shutil.copy2(SOURCE / "driver" / name, root / "driver" / name)
    shutil.copy2(SOURCE.parent / "include/GrayscaleCapabilities.h", root / "GrayscaleCapabilities.h")
    panel = root / "driver/PanelDriver.h"
    panel.write_text(panel.read_text().replace("../../include/GrayscaleCapabilities.h", "../GrayscaleCapabilities.h"))
    shutil.copy2(STUBS / "EpdBus.h", root / "bus/EpdBus.h")
    # The driver waits 300 us after the refresh command before it reads BUSY.
    (root / "Arduino.h").write_text((STUBS / "Arduino.h").read_text() + """
inline unsigned long fakeDelayUs = 0;
inline void delayMicroseconds(unsigned int us) { fakeDelayUs += us; }
""")
    (root / "BoardConfig.h").write_text(BOARD_CONFIG)
    for tres in (False, True):
        exe = root / ("test-tres" if tres else "test")
        command = [os.environ.get("CXX", "c++"), "-std=c++17", "-Wall", "-Wextra", "-Wno-unused-parameter",
                   f"-I{root}", str(HERE / "test_uc8253_gdeq031.cpp"), str(root / "driver/Uc8253Gdeq031Driver.cpp"),
                   "-o", str(exe)]
        if tres:
            command.insert(1, "-DFREEINK_UC8253_GDEQ031_WRITE_TRES=1")
        subprocess.check_call(command)
        subprocess.check_call([exe])
