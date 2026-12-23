# LilyGo T-Deck Pro (3.1" GDEQ031T10)

The LilyGo T-Deck Pro is an ESP32-S3 handheld with a 3.1" 240×320 black-and-white
e-paper panel (Good Display GDEQ031T10 on a **UC8253** controller), a CST328
capacitive touch panel, a 35-key TCA8418 keyboard, a BQ27220 fuel gauge with a
BQ25896 charger, a microSD slot, and LoRa, GPS, modem and audio options.

**Status: the code below has only been checked with host tests and an ESP32-S3
compile. None of it has run on a device yet.** Each section says what a person
with the board has to confirm; the bring-up order is at the end.

## Hardware revisions

LilyGo ships three revisions that move pins. Following the SDK rule that
different GPIOs mean a separate profile and a separate build env, each revision
gets its own `FREEINK_DEVICE_*` flag and profile. **Only V1.0 is implemented.**

| | V1.0 | V1.1 | Max |
|---|---|---|---|
| Flag / profile | `FREEINK_DEVICE_TDECK_PRO_V10` / `LILYGO_TDECK_PRO_V10` | not yet | not yet |
| Detect (I²C ACK) | neither 0x5A nor 0x20 | DRV2605 at 0x5A | XL9555 at 0x20 (and 0x5A) |
| EPD reset | none | GPIO16 | GPIO9 |
| Front light | none | GPIO45, on/off | GPIO41, PWM |
| Touch reset | GPIO45 | GPIO38 | XL9555 IO7 |
| Touch chip | CST328 | CST3530 | CST328 or CST3530 (sources disagree) |
| Modem / LoRa / GPS / gyro rails | GPIO41 / 46 / 39 / 38 | GPIO41 / 46 / 39 / none | XL9555 IO0 / IO1 / IO2 / IO3 |

Sources: V1.0 `examples/factory/utilities.h` (branch HD-V1-250326, the same file as
master); V1.1 `utilities.h:46, 69, 70, 107-109` (branch HD-V2-250915); Max
`utilities.h:37-52, 118, 124` (branch HD-V3-250911).

`BoardTDeckPro::begin()` checks the revision at boot with ACK-only probes, as the
vendor factory firmware (`factory.ino:611-619`) and Launcher do. The V1.1's DRV2605
acknowledges its address with its enable pin low but answers no register, and that
enable pin is the V1.0's motor, so a register read is not used. On a unit that is
not a V1.0 the library drives no revision-specific pin, turns touch off (the V1.0
touch reset is another revision's backlight or rail) and offers
`revisionMismatchText()`: "This build is for T-Deck Pro V1.0; this unit looks like
V1.1". `RevisionPins` in `BoardTDeckProPins.h` has a slot for each revision, so
V1.1 and Max can be added as further profiles and envs.

## V1.0 pins

All from `examples/factory/utilities.h` of the V1.0 factory firmware, by line.

| Signal | GPIO / address | utilities.h | Used by |
|---|---|---|---|
| I²C SDA / SCL | 13 / 14 | :29, :30 | touch, keyboard, gauge, charger (100 kHz) |
| CST328 touch | 0x1A | :21 | `InputManager` |
| LTR-553 light sensor | 0x23 | :22 | probed and logged only |
| BHI260AP gyro | 0x28 | :23 | unused, rail off |
| TCA8418 keyboard | 0x34 | :24 | `BoardTDeckPro` |
| BQ27220 gauge / BQ25896 charger | 0x55 / 0x6B | :25, :26 | `BatteryMonitor` |
| Keyboard INT | 15 | :39 | keyboard read trigger, optional wake |
| Keyboard light | 42 | :40 | held off |
| Touch INT / RST | 12 / 45 | :45, :46 | `InputManager` |
| SPI SCK / MOSI / MISO | 36 / 33 / 47 | :60-62 | panel, SD, LoRa |
| EPD DC / CS / BUSY / RST | 35 / 34 / 37 / none | :71-74 | `Uc8253Gdeq031Driver` |
| SD CS | 48 | :77 | `SDCardManager` (SPI, 4 MHz) |
| LoRa CS / BUSY / RST / INT | 3 / 6 / 4 / 5 | :86-89 | CS and RST parked |
| BOOT | 0 | :105 | power key and wake |
| Motor | 2 | :108 | held off |
| GPS / gyro 1.8 V / modem / LoRa rails | 39 / 38 / 41 / 46 | :111-114 | see the rail policy |
| ALS INT, gyro INT | 16, 21 | :51, :56 | unused |
| GPS RX / TX / PPS | 44 / 43 / 1 | :92-94 | unused |
| Modem RI / ITR / RST / RXD / TXD / PWRKEY | 7 / 8 / 9 / 10 / 11 / 40 | :97-102 | unused |
| I²S BCLK / DOUT / LRC (PCM5102A audio variant) | 7 / 8 / 9 | :32-34 | not supported yet |
| PDM mic data / clock | 17 / 18 | :117, :118 | not supported yet |

## Display

`Uc8253Gdeq031Driver` (`FREEINK_DRIVER_UC8253_GDEQ031`) is a sibling of the Murphy
UC8253 driver: the same controller, but this glass runs the controller's OTP
waveforms and the board has no reset line. The refresh sequence is the one measured
on the owner's V1.0 with another firmware (DATA-Deck commit 8b2b97c, "T-Deck Pro
e-paper: rebuild the refresh sequence from the vendor sample"), which the owner
confirmed on the glass after an earlier version left horizontal lines:

- **Geometry.** The profile is a 320×240 landscape framebuffer; the controller is
  240×320 portrait. The driver takes both sizes from the profile and writes
  controller pixel (cx, cy) from framebuffer pixel (cy, 239−cx), the Murphy
  rotation. With the reader's portrait rotation, logical (x, y) lands on
  controller (x, y), the orientation LilyGo runs. 30 bytes per controller row,
  320 rows, MSB first. The framebuffer's 1 is white, as is the controller's, so
  bytes go out as they are (DATA-Deck inverts because its framebuffer's 1 is black).
- **Every refresh, in this order:**

  | Step | Bytes | Note |
  |---|---|---|
  | soft reset | `00: 1E 0D`, wait BUSY | after a deep sleep, the reset line instead (V1.1, Max) |
  | panel setting | `00: 1F 0D` | OTP LUT, B/W; no power, booster, PLL, VCOM or LUT writes |
  | power on | `04`, wait BUSY | always: the soft reset switched the booster off (measured 40 ms) |
  | Fast only | `E0: 02`, `E5: 79`, `50: D7`, `91`, `90: 00 EF 00 00 01 3F 01` | partial waveform, fixed temperature, full-screen window |
  | old plane | `10` + what is on the glass | tracked by the driver; white after power-up |
  | new plane | `13` + the new frame | |
  | refresh | `12`, 300 µs, wait BUSY | measured about 780 ms partial, about 3 s normal |
  | Fast only | `92` | partial out, only after BUSY |
  | power off | `02`, wait BUSY | after every refresh (measured 41 ms) |

- **Full and Half** write no waveform registers: the temperature-compensated OTP
  waveform. CrossPoint's every-N-pages refresh is a Half refresh, so the periodic
  ghost clear keeps the full temperature range. The forced-temperature fast full
  refresh (`E0: 02`, `E5: 5A`, about 1 s) is not used.
- **The old plane** is the driver's own copy of the glass (one 9,600-byte plane),
  not the host's `prev`: CrossPoint runs single-buffered and passes none. The four
  causes of the earlier lines, all ruled out here: refreshing without power-on
  after the soft reset; an old plane never written before the first refresh, or
  written after it; `92` sent while BUSY was low; SPI at 10 MHz.
- **Cadence.** The driver never promotes a Fast refresh itself; the host owns the
  ghost-clear cadence. The panel datasheet advises a full refresh after five fast
  ones (`gdeq031.txt:645-646`).
- **Sleep.** The panel is already powered off. `07: A5` deep sleep is sent only
  when the profile has an EPD reset pin, because only a reset pulse wakes the
  controller; V1.0 has none.
- **Bus.** 2 MHz (vendor `FACTORY_EPD_SPI_HZ`, `factory.ino:42`), BUSY active-low.
  `spiMiso()` and `coCs()` return the SD card's MISO and CS so the shared bus comes
  up with MISO and the card stays deselected. Each refresh blocks until BUSY
  releases, so only one is in flight.
- **Gray:** none. `displayGray()` does nothing.
- **Bench option:** if the bottom rows show stripes, the module's OTP resolution is
  wrong; build with `-DFREEINK_UC8253_GDEQ031_WRITE_TRES=1` to write `61: F0 01 40`.

## Touch

`TouchController::Cst328` in `InputManager`, after the vendor's `hyn_cst3xx.c`:

- **Bring-up:** reset pulse on GPIO45 (LOW 10 ms, then HIGH, 100 ms settle), info
  mode `D1 01`, read 28 bytes from `D1 F4`. Touch stays off if that read fails, so
  an address that only acknowledges does not enable it. The reported resolution
  (`fw_res_x`, `fw_res_y`) replaces the profile's ranges when it is plausible; the
  chip type, project, firmware and resolution are logged. Then normal mode `D1 09`.
- **Reads:** 7 bytes from `D0 00`, on the INT falling-edge latch or while INT is
  low. Every read is acknowledged with `D0 00 AB`, valid or not. Reports without
  the `0xAB` marker, with the idle pattern, with the key flag or with no finger
  are skipped. Point 0 only; event nibble `0x06` is a contact, anything else
  releases at once, and a 120 ms timer releases a contact whose lift report was
  missed.
- **Mount:** fb x = raw y, fb y = 239 − raw x (`swapXY`, `flipY`), the inverse of
  the panel rotation. The vendor applies no transform.
- **Gestures:** tap slop and swipe minimum are scaled to the 319×239 span (12 and 26
  counts), as for the Murphy's CHSC6x.
- **Sleep:** `InputManager::prepareForDeepSleep()` sends `D1 05`. The reset pulse at
  the next boot wakes it.

## Keyboard

`BoardTDeckPro::beginKeyboard()` configures the TCA8418: rows 0-3 (`0x1D = 0x0F`),
columns 0-9 (`0x1E = 0xFF`, `0x1F = 0x03`), key-event interrupt (`CFG = 0x01`), and
empties the FIFO. Events are read when INT (GPIO15) is low, and every 50 ms in case
INT never asserts: the event count from `KEY_LCK_EC`, then one `KEY_EVENT_A` read
per event, then `INT_STAT` cleared (TI datasheet, Key Event (FIFO) Reading). Bit 7
of an event is press; key k = (event & 0x7F) − 1 sits at row k / 10, column
9 − k % 10 of the printed map (the matrix columns are mirrored, `peri_keypad.cpp:71-84`).

The map is Launcher's (`boards/lilygo-t-deck-pro/interface.cpp:276-320`). The
factory map (`examples/factory/peri_keypad.cpp:13-18`) disagrees on the key at row 1,
column 9 (Backspace in Launcher, '0' in the factory map) and on most of row 3, so it
is used only where Launcher has no character: row 3, column 6 gives '*' in the first
two layers.

| Row | Base | Shift | Sym |
|---|---|---|---|
| 0 | `q w e r t y u i o p` | `Q W E R T Y U I O P` | `# 1 2 3 ( ) _ - + @` |
| 1 | `a s d f g h j k l` Bksp | `A S D F G H J K L` Bksp | `* 4 5 6 / : ; ' "` Bksp |
| 2 | Alt `z x c v b n m $` Enter | Alt `Z X C V B N M 0` Enter | Alt `7 8 9 ? ! , . 0` Enter |
| 3 | Space×5, Shift, `*`, Space, Sym, Shift | same | Space×5, Shift, `0`, Space, Sym, Shift |

Shift and Sym act while held; Shift pressed while Sym is held toggles caps lock
(as Launcher). Alt + Backspace is Escape. Row 3, columns 0-4 do not exist on the
vendor's matrix (it accepts key numbers up to 35 only); they map to Space in case
they do.

The keyboard has two outputs:

- **Navigation buttons** (default): `InputManager::setButtonHook()` reports
  BTN_UP (W, I), BTN_DOWN (S, K, Space), BTN_LEFT (A, J), BTN_RIGHT (D, L),
  BTN_CONFIRM (Enter) and BTN_BACK (Backspace) while held. A key pressed and
  released between two polls still reports until the hook has returned it on two
  calls more than 10 ms apart (twice InputManager's debounce), however far apart
  the calls are, so a quick tap is never lost.
- **Text** (`setTextEntry(true)`): the hook reports no buttons and each key press is
  queued (16 entries) as a `freeink::KeyEvent` for `popKey()`: `ch` for printable
  keys, `special` Enter, Backspace or Escape, `keycode` the TCA8418 key number,
  `mods` bit 1 Shift or caps lock, bit 2 Alt.
- **Light** (GPIO42): off at boot and in navigation mode. A key typed in text mode
  turns it on for 5 s from the last key; leaving text mode and sleep turn it off
  (sleep holds it LOW).

## Battery

`{13, 14, 100000, 0x55, 0x6B, 0, Bq27220, 1400, Bq25896, 512}`. `BatteryMonitor`
reads voltage and state of charge from the BQ27220, and charge state (REG0B
CHRG_STAT) and USB presence (VBUS_STAT, PG_STAT) from the BQ25896.
`loadDesignCapacity()` writes the 1400 mAh cell (vendor
`FACTORY_BATTERY_DESIGN_CAPACITY_MAH`, `factory.ino:33`) when the consumer calls it.

**Charger.** `configureCharger()` applies the vendor factory profile
(`factory.ino:314-330`, `bq25896_apply_factory_profile`, through XPowersLib
`PowersBQ25896.tpp`), in the vendor's order, as read-modify-writes:

| Register | Bits | Value | Vendor call |
|---|---|---|---|
| REG14 | 7 REG_RST | 1 | `resetDefault()` |
| REG07 | 5:4 WATCHDOG | 00 (off) | `disableWatchdog()` |
| REG00 | 7 EN_HIZ | 0 | `exitHizMode()` |
| REG03 | 5 OTG_CONFIG, 4 CHG_CONFIG | 0, 1 | `disableOTG()` |
| REG09 | 5 BATFET_DIS | 0 | `enableBatterPowerPath()` |
| REG00 | 5:0 IINLIM | 0x12 = 1000 mA | `setInputCurrentLimit(1000)` |
| REG03 | 3:1 SYS_MIN | 3 = 3.3 V | `setSysPowerDownVoltage(3300)` |
| REG06 | 7:2 VREG | 23 = 4208 mV | `setChargeTargetVoltage(4208)` |
| REG04 | 6:0 ICHG | 8 = 512 mA | `setChargerConstantCurr(512)` |
| REG05 | 7:4 IPRECHG | 1 = 128 mA | `setPrechargeCurr(128)` |
| REG05 | 3:0 ITERM | 1 = 128 mA | `setTerminationCurr(128)` |
| REG07 | 7 EN_TERM | 1 | `enableChargingTermination()` |

The fast-charge current comes from the profile's `chargeCurrentMa` (512); a
profile with 0 there (the T5 S3, which has the same charger) is left alone. The
vendor's last call, `enableMeasure()` (continuous ADC), is not made: it sets no
charging, and the ADC would keep converting in sleep. The vendor also re-applies
the profile every 5 s on USB when not charging (`:356-387`); this SDK applies it
once per boot. The register encodings are XPowersLib's; no BQ25896 datasheet is on
disk to check them or the power-on values (2048 mA, 40 s watchdog) against.
`enterShipMode()` (REG09 BATFET_DIS) works for this charger.

## SD card

SPI on the shared bus: SCK36, MISO47, MOSI33, CS48, no card rail, **4 MHz** (the
Arduino SD library default the vendor mounts with, `factory.ino:394`; SD.h
`frequency = 4000000`). The owner's card also mounted at 20 MHz in a plain Arduino
sketch; 4 MHz is kept as the conservative clock. Sleep holds CS HIGH
(`holdCsInSleep`), except with `FREEINK_TDECK_PRO_SLEEP_HOLDS=0` (see "Holds and
the next firmware" below).

**Order, measured.** On the owner's V1.0 a plain Arduino sketch mounted the card
(32 GB SDHC, FAT32) at 20 MHz with chip selects 34, 3 and 48 driven HIGH first,
the LoRa rail (GPIO46) left LOW, and no panel initialization before it (an earlier
"no answer" was a badly seated card). So the card needs neither the panel's first
refresh nor a powered radio: what matters is that every chip select on the bus is
HIGH before the first transfer. The order here, tested on the host
(`test/host/test_board.cpp`, `testBootV10`):

1. `BoardTDeckPro::begin()`: EPD CS (34) and SD CS (48) HIGH, before anything
   else, I²C included;
2. the revision probe over I²C;
3. LoRa rail (46) on, then LoRa CS (3) and LoRa RST (4) HIGH;
4. the consumer mounts the card (CrossPoint: `Storage.begin()` after
   `HalGPIO::begin()`), then brings the panel up. `SDCardManager` drives the panel
   CS HIGH again before it mounts.

## Rails, chip selects and sleep

`BoardTDeckPro::begin()` (call it first in the consumer's GPIO setup, before
`InputManager::begin()` and the SD mount):

1. Releases any sleep hold and drives EPD CS and SD CS HIGH.
2. Starts `Wire` on 13/14 at 100 kHz and enables `freeink::I2cBusLock` (touch,
   keyboard and battery share the bus across tasks).
3. Probes 0x20, 0x5A (three tries) and 0x23 (logged only: the light sensor may not
   answer with the rails off).
4. On V1.0: modem (41), GPS (39) and gyro (38) rails, motor (2) and keyboard light
   (42) LOW. LoRa rail (46) HIGH, as the vendor factory firmware and Launcher keep
   it, so the radio sharing the bus is powered (its standby draw is the cost).
   GPIO40 (modem PWRKEY) is left alone: the audio variant has no modem.
5. LoRa CS (3) and RST (4) HIGH, into the powered radio.

On another revision none of steps 4 and 5 runs: the radio's rail is not this
build's to know (the V1.1 leaves GPIO46 at its strap pull-down, the Max's expander
floats its enable high), so LoRa CS and RST are not driven at all.

`-DFREEINK_TDECK_PRO_LORA_RAIL_AWAKE=0` turns the LoRa rail off while awake and
leaves its CS and RST undriven instead; the card does not need the radio powered
(see SD card above), but this mode has not run on a unit.

The profile's `power` latches and `sd.powerEnable` stay unassigned:
`holdPowerRails()` runs before any probe, and these pins mean different things on
other revisions.

Before deep sleep, in this order:

1. the display's `deepSleep()` (power off only on V1.0),
2. `InputManager::prepareForDeepSleep()` (touch `D1 05`),
3. `BoardTDeckPro::prepareForSleep()`: empties the keyboard FIFO so its INT line is
   released, turns the keyboard light off, releases the motor, LoRa CS and LoRa
   RST (undriven, before the radio's rail drops), then holds the modem, LoRa, GPS
   and gyro rails and the keyboard light LOW and EPD CS HIGH (the panel stays
   powered),
4. `PowerManager::powerDownRailsForSleep()` (SD CS held HIGH),
5. `PowerManager::armWakeOnPins(BoardTDeckPro::WAKE_PIN_MASK, true)`: BOOT (GPIO0)
   and the keyboard INT (GPIO15), both RTC pins, ext1 any-low. For BOOT-only wake
   arm `1ULL << 0` instead. A keyboard wake reports as ext1, like BOOT.
6. `PowerManager::deepSleep()`.

Touch does not wake the board: the controller is in deep sleep. The vendor wakes
on BOOT only (`ui_deckpro.cpp:2843-2866`).

**Holds and the next firmware.** A pad hold set with `gpio_hold_en()` outlasts the
wake reset on the S3, digital pads (GPIO22 and up) included: ESP-IDF 5.5
`hal/include/hal/gpio_hal.h` says a held digital pad "will resume the hold function
when the chip wakes up from Deep-sleep", the hold bits live in the RTC register
`RTC_CNTL_DIG_PAD_HOLD_REG`, and the startup code releases only the ext1 wake pins.
Launcher's own reTerminal E1001 port calls `gpio_hold_dis()` at boot for exactly
this reason. A firmware that owns the board is fine with that, because its
`begin()` releases every hold. Under bmorcelli's Launcher it is not: Launcher boots
on a deep-sleep wake (unless the user turned that off), its T-Deck Pro port never
calls `gpio_hold_dis()`, and it may start another app. Latched pins would leave
Launcher's screen (EPD CS 34 HIGH) and card (SD CS 48 HIGH) dead, keep the LoRa
rail (46) off under another app, and let that app drive LoRa CS HIGH into the
unpowered radio.

So a build installed as an app under Launcher sets
`-DFREEINK_TDECK_PRO_SLEEP_HOLDS=0`: no pin is latched (the board hook releases
them, and the profile's `holdCsInSleep` is false), and the rails and chip selects
are left to the board's own pulls in sleep. The sleep current of that mode has not
been measured. The default (1) keeps the holds for a firmware that owns the board.
In both modes the motor (2, a 100 kΩ pull-down on its driver transistor's base,
schematic Q4, R40), LoRa CS (3) and RST (4) are released, never held. BOOT (0)
is the ext1 wake pin, whose hold ESP-IDF's startup releases in any app.

## Build

```ini
[env:tdeckpro_v10]
extends = base
board = esp32-s3-devkitc1-n16r2
board_build.mcu = esp32s3
board_build.arduino.memory_type = qio_qspi
build_flags =
  ${base.build_flags}
  -DFREEINK_DEVICE_TDECK_PRO_V10=1
  -DBOARD_HAS_PSRAM
lib_deps =
  ${base.lib_deps}
  BoardTDeckPro=symlink://freeink-sdk/libs/hardware/BoardTDeckPro
  BleKeyboardHost=symlink://freeink-sdk/libs/network/BleKeyboardHost
  PowerManager=symlink://freeink-sdk/libs/hardware/PowerManager
```

The module has 8 MB of quad (QSPI) PSRAM, detected on the owner's V1.0 with
`memory_type = qio_qspi` (as in the vendor's board JSON). The flash header keeps
`[base]`'s DIO mode, the combination the shipped Murphy firmware runs with
`qio_opi`. The CST328 driver logs through the consumer's `Logging.h` (`LOG_ERR`,
`LOG_INF`), as the Picco and EEGO drivers do.

## Bring-up order with a device

Each step is unproven until it has been done on a V1.0:

1. **Revision.** Boot log: the probe result (0x20, 0x5A, 0x23) and no mismatch text.
2. **Display.** One full refresh, upright and not mirrored, no horizontal lines;
   about 3 s for Full/Half (`GDEQ031_DRF` in the log) and under 1 s for Fast,
   with page turns that change the page. Stripes in the bottom rows mean the OTP
   resolution is not 240×320: rebuild with `FREEINK_UC8253_GDEQ031_WRITE_TRES=1`.
3. **SD card.** The mount log, no "card did not respond", and a book opened while
   the panel refreshes.
4. **Keyboard.** INT15 goes low on a key; every key types what the table above
   says, in each layer; row 3 (Shift, Opt, Space, Sym) is where it is printed.
   Navigation keys move through lists.
5. **Touch.** The logged chip type and resolution; the four corners land where the
   finger is; a 2 s hold gives one press and one release; a swipe from the left
   edge goes back. Whether the controller sends lift reports and keeps INT low or
   pulses it during a contact decides how often the 120 ms timer fires.
6. **Battery.** Plausible voltage and charge; on USB, the charge state, and a
   charge current near 512 mA (the gauge's average current), not 2 A.
7. **Sleep and wake.** BOOT sleeps and wakes; the first frame after wake is clean;
   a key wakes the board (if armed); touch works after wake; sleep current.
8. **PSRAM.** The boot log reports 8 MB.

## Not in this support yet

V1.1 and Max profiles, the CST3530 touch controller and the XL9555 expander; the
PCM5102A audio variant (I²S 7/8/9), PDM microphone, LoRa, GPS, modem, gyroscope,
light sensor and vibration motor; touch wake from deep sleep.
