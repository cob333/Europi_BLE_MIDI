# EuroPi BLE MIDI for RP2350

This is a EuroPi firmware project for RP2350 / Raspberry Pi Pico 2 W that converts standard BLE MIDI wireless input into 6-channel CV outputs.

The firmware runs the Pico 2 W as a BLE MIDI peripheral, receives messages from phones, tablets, computers, or other BLE MIDI hosts, and maps them into Eurorack-friendly CV signals.

[中文说明 / Chinese README](README_CN.md)

## Features

- Standard BLE MIDI GATT peripheral
- 6 independent EuroPi outputs
- Supported output types: `Gate`, `Note`, `CC`, `Transport`, `Clock`
- Per-output MIDI channel selection (`1-16`)
- Up to 6 voices per MIDI channel
- 11-point calibration per output saved to onboard flash
- SSD1306 `128x32` OLED text UI
- Persistent config and calibration storage in flash

## Supported Output Modes

Each of the 6 outputs can be independently configured as:

- `Gate`: note gate output
- `Note`: pitch CV using 1V/Oct scaling, with +/-8 octave offset support
- `CC`: map MIDI CC `0-127` to `0-10V`
- `Transport`: output `Run Gate`, `Start Trigger`, or `Stop Trigger`
- `Clock`: output `2 PPQ` or `4 PPQ` clock pulses

## Front Panel Operation

| Control | Action |
| --- | --- |
| `B1` | Select previous CV output |
| `B2` | Select next CV output |
| `K1` | Cycle route/type for the current output |
| `K2` | Edit the current route parameter |
| Hold `B2` and turn `K2` | Change MIDI channel for the current output |
| Press `B1 + B2` | Save current configuration to flash |
| Hold `B1 + B2` for ~3s | Enter calibration mode |

The OLED shows BLE link state, selected CV, route type, MIDI channel, and the active parameter.

## Performance & Key Parameters

These values come from the firmware design parameters in source and are not lab-measured latency figures.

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
| Output voltage target | `0-10V` |
| Gate high level | `5V` |
| Default trigger width | `5000 us` |
| Calibration resolution | `11` points per output (`0-10V`) |
| BLE event smoothing buffer | `45000 us` |
| Minimum MIDI event spacing | `400 us` |
| Button scan period | `4 ms` |
| Knob scan period | `12 ms` |
| OLED interface | `I2C`, `128x32`, default `0x3C` with fallback `0x3D` |
| BLE connection interval request | `7.5-15 ms` |
| Boot-time clock target | attempt to reach `250 MHz` |

## Default Configuration

On first power-up the defaults are:

| Output | Default mode |
| --- | --- |
| `CV1` | `Note` |
| `CV2` | `Gate` |
| `CV3` | `CC #1` |
| `CV4` | `Transport Start` trigger |
| `CV5` | `Transport Stop` trigger |
| `CV6` | `Clock 4 PPQ` |

All routes default to MIDI channel `1`.

## Voice Allocation Logic

When a route is set to `Gate` or `Note` the firmware constructs per-channel voice pools:

- The number of available voice slots equals the number of `Gate`/`Note` routes assigned to the same MIDI channel
- Each channel supports up to `6` voices
- If all voices are occupied the oldest active note is stolen
- `Note Off` for the same pitch releases in LIFO order

## Calibration

The firmware contains a full 6-output calibration flow. Calibration tables are persisted to flash and loaded on boot.

Supported modes:

- `Low (10V in)`: measure `0V` and `10V`, linearly interpolate intermediate points
- `Low (5V in)`: measure `0V` and `5V`, then extrapolate to `10V`
- `High (0-10V)`: measure each point across `0-10V`

Recommended procedure:

1. Power the EuroPi and boot the firmware.
2. Hold `B1 + B2` for ~3 seconds to enter calibration.
3. Use `K2` to pick the calibration mode and confirm with `B2`.
4. Follow OLED prompts to feed reference voltages into `AIN`.
5. Patch each CV output back into the analog input when prompted.
6. Wait for the firmware to compute and automatically save calibration data.

## Build

Requirements:

- `pico-sdk`
- `cmake`
- `arm-none-eabi-gcc`

Set the `PICO_SDK_PATH` environment variable:

```bash
export PICO_SDK_PATH=/path/to/pico-sdk
```

Build steps:

```bash
cmake -S . -B build-pico
cmake --build build-pico -j4
```

Artifacts produced:

- `build-pico/ble_midi_europi.uf2`
- `build-pico/ble_midi_europi.bin`
- `build-pico/ble_midi_europi.elf`
- `build-pico/ble_midi_europi.hex`

## Flashing

### UF2 drag-and-drop

1. Hold `BOOTSEL` on the Pico 2 W.
2. Connect USB.
3. Release `BOOTSEL` after the `RPI-RP2` drive appears.
4. Copy `build-pico/ble_midi_europi.uf2` to the drive.
5. The board will reboot into the firmware.

### Using `picotool`

```bash
picotool load -f build-pico/ble_midi_europi.uf2
```

## Usage

1. Flash the firmware and boot the EuroPi.
2. Wait until OLED shows BLE ready/advertising.
3. Connect from a BLE MIDI host to `EuroPi BLE MIDI`.
4. Send notes, CC, transport, or clock from your host.
5. Assign each CV output using the front-panel controls.
6. Save the configuration to flash.

## Directory Layout

| Path | Purpose |
| --- | --- |
| `app/` | routing logic, voice allocation, clock engine, calibration flow |
| `board/` | EuroPi GPIO, PWM, OLED, ADC, calibration mapping |
| `input/` | button and knob scanning |
| `output/` | CV/Gate outputs and pulse scheduler |
| `protocol/` | BLE MIDI transport, parser, BTstack integration |
| `storage/` | flash-backed config and calibration storage |
| `ui/` | OLED text UI |

## Current Scope & Limitations

- Firmware currently implements BLE MIDI receive only.
- Targets `pico2_w` / `RP2350`; not a universal EuroPi build for all revisions.
- Output accuracy depends on performing hardware calibration.

