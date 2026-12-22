#!/bin/sh
set -eu
cd "$(dirname "$0")"
BUILD_DIR=$(mktemp -d "${TMPDIR:-/tmp}/freeink-tdeckpro-touch.XXXXXX")
trap 'rm -rf "$BUILD_DIR"' EXIT
# tdeckpro_stubs first: its Wire.h is a fake CST328; the rest of the platform stubs are shared.
c++ -std=c++17 -Wall -Wextra -Wno-unused-parameter \
  -DFREEINK_DEVICE_TDECK_PRO_V10=1 -DARDUINO_USB_CDC_ON_BOOT=1 \
  -Itdeckpro_stubs -Ipicco_stubs -I../../include -I../../../BoardConfig/include \
  test_tdeckpro_touch.cpp ../../src/InputManager.cpp -o "$BUILD_DIR/test_tdeckpro_touch"
"$BUILD_DIR/test_tdeckpro_touch"
