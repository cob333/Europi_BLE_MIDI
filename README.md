# BLE_MIDI

这是仓库根目录 `/BLE_MIDI` 下的 Pico SDK 固件工程，目标平台是 `RP2350 / Raspberry Pi Pico 2 W`，用于给 EuroPi 提供 BLE MIDI -> 6 路 CV 输出功能。

当前已经可以交叉编译并产出可刷写固件：

- `BLE_MIDI/build-pico/ble_midi_europi.elf`
- `BLE_MIDI/build-pico/ble_midi_europi.bin`
- `BLE_MIDI/build-pico/ble_midi_europi.uf2`

## 已实现

- BLE MIDI 标准 GATT service
- 固定大小 ring buffer 的 BLE MIDI 接收路径
- 轻量 `midi_event_t` 事件模型
- 6 路 CV 配置与事件驱动应用层
- `Gate/Note` 共享 poly voice allocator
- oldest voice stealing
- 同音高 `Note Off` 的 LIFO 回收
- 统一 trigger / clock pulse scheduler
- dirty-based UI 刷新
- 配置持久化到板载 flash

## 控制规则

- `B1 / B2`: 切换当前 CV 通道
- `K1`: 切换当前 CV 类型
- `K2`: 修改当前类型参数
- `B2 + K2`: 修改当前 CV 的 MIDI channel
- `Gate/Note` voice slot 自动分配：
  - `CV1 -> slot 1`
  - `CV2 -> slot 2`
  - `CV3 -> slot 3`
  - `CV4 -> slot 4`
  - `CV5 -> slot 5`
  - `CV6 -> slot 6`

## 构建

需要本地已安装：

- `pico-sdk`
- `arm-none-eabi-gcc`
- `cmake`

本机当前 SDK 路径示例：

```bash
export PICO_SDK_PATH=/Users/yangwenhaomac/pico/pico-sdk
```

执行：

```bash
cmake -S BLE_MIDI -B BLE_MIDI/build-pico
cmake --build BLE_MIDI/build-pico -j4
```

成功后会得到：

```bash
BLE_MIDI/build-pico/ble_midi_europi.uf2
```

## 烧录到 Pico 2 W

1. 按住 Pico 2 W 的 `BOOTSEL` 键。
2. 连接 USB 到电脑。
3. 松开 `BOOTSEL`，磁盘会以 `RPI-RP2` 挂载。
4. 将 `BLE_MIDI/build-pico/ble_midi_europi.uf2` 拷贝到该磁盘。
5. 设备会自动重启并运行固件。

也可以使用 `picotool`：

```bash
picotool load -f BLE_MIDI/build-pico/ble_midi_europi.uf2
```

## 当前限制

- `board/europi_board.c` 里的 OLED 还是占位实现，目前只把 4 行文本镜像输出到 USB `stdio`，还没有接入真实 SSD1306 绘制。
- CV 输出目前是线性 PWM 占位映射，还没有移植 EuroPi 的硬件校准表，所以“能跑通逻辑”不等于“已经是精确 1V/Oct / 0-10V 标定输出”。
- BLE 接收链路和 GATT 服务已经接上 Pico W BTstack，但还没有做实际硬件联调。
- 配置存储当前使用 flash 最后一个 sector，后续如果和别的持久化区域冲突，需要统一规划 offset。
