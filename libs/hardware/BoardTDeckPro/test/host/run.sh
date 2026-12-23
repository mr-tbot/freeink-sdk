#!/bin/sh
set -eu
cd "$(dirname "$0")"
BUILD_DIR=$(mktemp -d "${TMPDIR:-/tmp}/freeink-tdeckpro-board.XXXXXX")
trap 'rm -rf "$BUILD_DIR"' EXIT
# The real BoardConfig, InputManager and BleKeyboardHost headers; Arduino, GPIO
# and a fake I2C bus (TCA8418 model) from stubs/.
c++ -std=c++17 -Wall -Wextra -Wno-unused-parameter -fsanitize=address,undefined \
  -DFREEINK_DEVICE_TDECK_PRO_V10=1 -DARDUINO_USB_CDC_ON_BOOT=1 \
  -Istubs -I../../include -I../../../BoardConfig/include -I../../../InputManager/include \
  -I../../../../network/BleKeyboardHost/include \
  test_board.cpp ../../src/BoardTDeckPro.cpp -o "$BUILD_DIR/test_board"
for scenario in v10 v11 max; do "$BUILD_DIR/test_board" "$scenario"; done
# A build installed under Launcher: no sleep holds.
c++ -std=c++17 -Wall -Wextra -Wno-unused-parameter -fsanitize=address,undefined \
  -DFREEINK_DEVICE_TDECK_PRO_V10=1 -DARDUINO_USB_CDC_ON_BOOT=1 -DFREEINK_TDECK_PRO_SLEEP_HOLDS=0 \
  -Istubs -I../../include -I../../../BoardConfig/include -I../../../InputManager/include \
  -I../../../../network/BleKeyboardHost/include \
  test_board.cpp ../../src/BoardTDeckPro.cpp -o "$BUILD_DIR/test_board_noholds"
"$BUILD_DIR/test_board_noholds" v10
