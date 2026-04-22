# EuroPi BLE MIDI for RP2350

BLE MIDI to 6-channel CV firmware for EuroPi, built for `RP2350` on `Raspberry Pi Pico 2 W`.

This project turns a Pico 2 W based EuroPi build into a wireless BLE MIDI peripheral that receives standard BLE MIDI messages and renders them as Eurorack-friendly CV, gate, trigger, transport, and clock outputs.

[中文说明 / Chinese README](README_CN.md)

## Highlights

- Standard BLE MIDI GATT peripheral
- 6 independent EuroPi outputs
- Route types: `Gate`, `Note`, `CC`, `Transport`, `Clock`
- Per-output MIDI channel assignment across channels `1-16`
- Up to 6 voice slots per MIDI channel, with oldest-note stealing
- 11-point per-output calibration stored in onboard flash
- SSD1306 `128x32` OLED UI
- Persistent routing/config storage in flash
- Built with Pico SDK and BTstack for `pico2_w`

## Performance And Key Parameters

These values are firmware design parameters taken from the current source, not lab-measured end-to-end latency figures.

| Item | Value |
| --- | --- |
| Target board | `Raspberry Pi Pico 2 W` |
| MCU platform | `RP2350` |
| Wireless role | BLE peripheral, BLE MIDI receive path |
| Device name | `EuroPi BLE MIDI` |
| Advertising short name | `EuMIDI2W` |
| CV outputs | `6` |
| Supported MIDI channels | `1-16` per route |
| Max voice slots | `6` |
| Output voltage target | `0-10 V` |
| Gate high level | `5 V` |
| Default trigger width | `5000 us` |
| Calibration resolution | `11` points per output (`0-10 V`) |
| BLE timing smoothing buffer | `45000 us` |
| Minimum MIDI event spacing | `400 us` |
| Button scan interval | `4 ms` |
| Knob scan interval | `12 ms` |
| OLED bus | `I2C`, `128x32`, address `0x3C` with `0x3D` fallback |
| BLE connection interval request | `7.5-15 ms` |
| Boot-time clock target | attempts `250 MHz` system clock |

## Route Types

Each of the 6 CV outputs can be assigned independently:

- `Gate`: note gate output
- `Note`: 1V/oct style pitch CV, with octave shift
- `CC`: `0-127` MIDI CC mapped to `0-10 V`
- `Transport`: run gate, start trigger, or stop trigger
- `Clock`: clock pulse output at `2 PPQ` or `4 PPQ`

## Default Routing

The default power-on configuration is:

| Output | Default mode |
| --- | --- |
| `CV1` | `Note` |
| `CV2` | `Gate` |
| `CV3` | `CC #1` |
| `CV4` | `Transport Start` trigger |
| `CV5` | `Transport Stop` trigger |
| `CV6` | `Clock 4 PPQ` |

All routes default to MIDI channel `1`.

## Front-Panel Operation

| Control | Action |
| --- | --- |
| `B1` | Select previous CV output |
| `B2` | Select next CV output |
| `K1` | Select route type for the current output |
| `K2` | Edit the current route parameter |
| Hold `B2` and turn `K2` | Change MIDI channel for the current output |
| Press `B1 + B2` | Save current configuration to flash |
| Hold `B1 + B2` for about `3 s` | Enter calibration mode |

The OLED shows BLE link state, selected CV output, route type, MIDI channel, and the active parameter for the selected route.

## Voice Allocation

For `Gate` and `Note` routes, the firmware builds per-channel voice pools automatically.

- Voice count follows how many `Gate` or `Note` routes are assigned to the same MIDI channel
- Maximum simultaneous voices per channel is `6`
- If all voice slots are busy, the oldest active note is stolen
- Repeated `Note Off` for the same pitch is released in LIFO order

## Calibration

The firmware includes an onboard calibration workflow for all 6 outputs. Calibration tables are written to flash and applied at boot.

Supported modes:

- `Low (10V in)`: measure `0 V` and `10 V`, interpolate in between
- `Low (5V in)`: measure `0 V` and `5 V`, extrapolate to `10 V`
- `High (0-10V)`: measure all `0-10 V` points directly

Typical workflow:

1. Power the EuroPi rack and boot the firmware.
2. Hold `B1 + B2` for about 3 seconds.
3. Choose a calibration mode with `K2`, confirm with `B2`.
4. Follow the OLED prompts to feed reference voltage into `AIN`.
5. Patch each CV output back into analogue input when prompted.
6. Wait for the firmware to finish and save calibration data.

## Build

Requirements:

- `pico-sdk`
- `cmake`
- `arm-none-eabi-gcc`

Set the Pico SDK path:

```bash
export PICO_SDK_PATH=/path/to/pico-sdk
```

Configure and build:

```bash
cmake -S . -B build-pico
cmake --build build-pico -j4
```

Main build outputs:

- `build-pico/ble_midi_europi.uf2`
- `build-pico/ble_midi_europi.bin`
- `build-pico/ble_midi_europi.elf`
- `build-pico/ble_midi_europi.hex`

## Flashing

### UF2 drag-and-drop

1. Hold the `BOOTSEL` button on the Pico 2 W.
2. Plug the board into USB.
3. Release `BOOTSEL` after the `RPI-RP2` drive appears.
4. Copy `build-pico/ble_midi_europi.uf2` to the drive.
5. The board will reboot into the firmware.

### With `picotool`

```bash
picotool load -f build-pico/ble_midi_europi.uf2
```

## Usage

1. Flash the firmware and boot the EuroPi.
2. Wait until the OLED shows BLE ready/advertising.
3. Pair or connect from a BLE MIDI host to `EuroPi BLE MIDI`.
4. Send MIDI notes, CC, transport, or clock from your host.
5. Use the front-panel controls to assign each CV output.
6. Save the setup to flash when you are done.

## Project Layout

| Path | Purpose |
| --- | --- |
| `app/` | routing logic, voice allocation, clock engine, calibration flow |
| `board/` | EuroPi GPIO, PWM, OLED, ADC, calibration mapping |
| `input/` | button and knob scanning |
| `output/` | CV/gate write path and pulse scheduler |
| `protocol/` | BLE MIDI transport, parser, BTstack integration |
| `storage/` | flash-backed config and calibration storage |
| `ui/` | OLED text UI |

## Current Scope And Limitations

- The firmware currently implements BLE MIDI receive only.
- This project targets `pico2_w` / `RP2350`; it is not set up as a generic EuroPi firmware for every board revision.
- Trigger width is stored in config but is not yet exposed in the current panel UI.
- Gate mode is currently note-gate oriented in the UI and default behavior.
- Output accuracy depends on running the calibration routine on your actual hardware.
