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
waveforms and the board has no reset line. The sequences follow GxEPD2's
`GxEPD2_310_GDEQ031T10` (vendored by LilyGo, `lib/GxEPD2/src/gdeq/`):

- **Geometry.** The profile is a 320×240 landscape framebuffer; the controller is
  240×320 portrait. The driver takes both sizes from the profile and writes
  controller pixel (cx, cy) from framebuffer pixel (cy, 239−cx), the Murphy
  rotation. With the reader's portrait rotation, logical (x, y) lands on
  controller (x, y), the orientation LilyGo runs.
- **Init, before every refresh:** soft reset `00: 1E 0D`, 1 ms, then `00: 1F 0D`
  (PSR: OTP LUT, B/W). No power, booster, PLL, resolution, VCOM or LUT writes.
- **Full and Half:** the new frame into both planes, `50: 97`, power on, refresh.
  No forced temperature, so the panel uses its temperature-compensated waveform
  (about 3 s at 25 °C; GxEPD2's forced-temperature 1.1 s variant is not used).
  CrossPoint's every-N-pages refresh is a Half refresh, so the periodic ghost
  clear keeps the full temperature range.
- **Fast:** previous frame into DTM1, new frame into DTM2, `E0: 02`, `E5: 79`,
  `50: D7`, power on, refresh. The soft reset before the next refresh drops the
  forced temperature.
- **Cadence.** The driver never promotes a Fast refresh itself; the host owns the
  ghost-clear cadence. The panel datasheet advises a full refresh after five fast
  ones (`gdeq031.txt:645-646`).
- **Sleep.** Power off. `07: A5` deep sleep is sent only when the profile has an
  EPD reset pin, because only a reset pulse wakes the controller; V1.0 has none.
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
  released between two polls still reports for 40 ms, past InputManager's debounce.
- **Text** (`setTextEntry(true)`): the hook reports no buttons and each key press is
  queued (16 entries) as a `freeink::KeyEvent` for `popKey()`: `ch` for printable
  keys, `special` Enter, Backspace or Escape, `keycode` the TCA8418 key number,
  `mods` bit 1 Shift or caps lock, bit 2 Alt.

## Battery

Data only: `{13, 14, 100000, 0x55, 0x6B, 0, Bq27220, 1400}`. `BatteryMonitor` reads
voltage and state of charge from the BQ27220, and charge state (REG0B CHRG_STAT)
and USB presence (VBUS_STAT, PG_STAT) from the BQ25896. `loadDesignCapacity()`
writes the 1400 mAh cell (vendor `FACTORY_BATTERY_DESIGN_CAPACITY_MAH`,
`factory.ino:33`) when the consumer calls it.

**Not configured:** the SDK writes nothing to the BQ25896, which runs at its
power-on settings. The vendor factory firmware sets input limit 1000 mA, minimum
system voltage 3.3 V, charge voltage 4.208 V, fast charge 512 mA, precharge and
termination 128 mA, and turns off the watchdog, Hi-Z and OTG
(`factory.ino:314-330`), and re-applies that every 5 s on USB when not charging
(`:356-387`). The BQ25896's power-on fast-charge current is higher than the
vendor's 512 mA (2 A by the datasheet; not checked here). `enterShipMode()`
(REG09 BATFET_DIS) works for this charger.

## SD card

SPI on the shared bus: SCK36, MISO47, MOSI33, CS48, no card rail, **4 MHz** (the
Arduino SD library default the vendor mounts with, `factory.ino:394`; SD.h
`frequency = 4000000`). Sleep holds CS HIGH (`holdCsInSleep`). `SDCardManager`
drives the panel CS high before it mounts; `BoardTDeckPro::begin()` has already
parked LoRa CS and RST.

The vendor's order before the first card command (`factory.ino:518-656`): rails
up (LoRa among them), then LoRa CS, LoRa RST, SD CS and EPD CS all HIGH, then
`Wire`, then `SPI.begin(36, 47, 33)`, then the panel's first init, the radio's
init, the keyboard and the charger, and only then `SD.begin(48)`. This SDK follows
it up to the probe; a consumer that mounts the card before the panel's first
refresh (CrossPoint does) differs in one step. On the owner's unit a plain Arduino
test got no answer to CMD0, with the chip selects high and the LoRa rail low or
high, at 20 and 4 MHz; it may be a badly seated card, and it is the first thing to
check at the bench.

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
   it, so the radio sharing the bus is powered and its MISO idles. GPIO40 (modem
   PWRKEY) is left alone: the audio variant has no modem.
5. LoRa CS (3) and RST (4) HIGH.

`-DFREEINK_TDECK_PRO_LORA_RAIL_AWAKE=0` turns the LoRa rail off while awake and
parks its CS and RST LOW instead; a bench setting for the SD bring-up, not a tested
mode.

The profile's `power` latches and `sd.powerEnable` stay unassigned:
`holdPowerRails()` runs before any probe, and these pins mean different things on
other revisions.

Before deep sleep, in this order:

1. the display's `deepSleep()` (power off only on V1.0),
2. `InputManager::prepareForDeepSleep()` (touch `D1 05`),
3. `BoardTDeckPro::prepareForSleep()`: empties the keyboard FIFO so its INT line is
   released, holds the modem, LoRa, GPS and gyro rails, the motor and the keyboard
   light LOW, LoRa CS and RST LOW (their rail is off; never HIGH into an unpowered
   chip) and EPD CS HIGH (the panel stays powered),
4. `PowerManager::powerDownRailsForSleep()` (SD CS held HIGH),
5. `PowerManager::armWakeOnPins(BoardTDeckPro::WAKE_PIN_MASK, true)`: BOOT (GPIO0)
   and the keyboard INT (GPIO15), both RTC pins, ext1 any-low. For BOOT-only wake
   arm `1ULL << 0` instead. A keyboard wake reports as ext1, like BOOT.
6. `PowerManager::deepSleep()`.

Touch does not wake the board: the controller is in deep sleep. The vendor wakes
on BOOT only (`ui_deckpro.cpp:2843-2866`).

## Build

```ini
[env:tdeckpro_v10]
extends = base
board = esp32-s3-devkitc1-n16r2
board_build.mcu = esp32s3
board_build.arduino.memory_type = dio_qspi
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

The module has 8 MB of quad (QSPI) PSRAM: `qio_qspi` in the vendor's board JSON,
`dio_qspi` here to match the DIO flash mode in `[base]`. The CST328 driver logs
through the consumer's `Logging.h` (`LOG_ERR`, `LOG_INF`), as the Picco and EEGO
drivers do.

## Bring-up order with a device

Each step is unproven until it has been done on a V1.0:

1. **Revision.** Boot log: the probe result (0x20, 0x5A, 0x23) and no mismatch text.
2. **Display, card removed.** One full refresh, upright and not mirrored; about 3 s
   for Full/Half and under 1 s for Fast. Stripes in the bottom rows mean the OTP
   resolution is not 240×320: rebuild with `FREEINK_UC8253_GDEQ031_WRITE_TRES=1`.
   The first refresh after a soft reset must not swap old and new planes (the
   Murphy panel does that without a hardware reset).
3. **SD card.** First confirm the card with the vendor factory firmware. Then the
   mount log, no "card did not respond", and a book opened while the panel
   refreshes. If it fails: mount after the panel's first refresh (vendor order),
   then try `FREEINK_TDECK_PRO_LORA_RAIL_AWAKE=0`. Raise the clock only after it
   works.
4. **Keyboard.** INT15 goes low on a key; every key types what the table above
   says, in each layer; row 3 (Shift, Opt, Space, Sym) is where it is printed.
   Navigation keys move through lists.
5. **Touch.** The logged chip type and resolution; the four corners land where the
   finger is; a 2 s hold gives one press and one release; a swipe from the left
   edge goes back. Whether the controller sends lift reports and keeps INT low or
   pulses it during a contact decides how often the 120 ms timer fires.
6. **Battery.** Plausible voltage and charge; on USB, the charge state and whether
   the BQ25896 at its power-on settings charges at a sensible current.
7. **Sleep and wake.** BOOT sleeps and wakes; the first frame after wake is clean;
   a key wakes the board (if armed); touch works after wake; sleep current.
8. **PSRAM.** The boot log reports 8 MB.

## Not in this support yet

V1.1 and Max profiles, the CST3530 touch controller and the XL9555 expander; the
PCM5102A audio variant (I²S 7/8/9), PDM microphone, LoRa, GPS, modem, gyroscope,
light sensor and vibration motor; BQ25896 charge configuration; keyboard light;
touch wake from deep sleep.
