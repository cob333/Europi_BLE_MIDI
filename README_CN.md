# EuroPi BLE MIDI for RP2350

这是一个面向 `RP2350 / Raspberry Pi Pico 2 W` 的 EuroPi 固件项目，用于把标准 `BLE MIDI` 无线输入转换为 `6 路 CV` 输出。

固件会将 Pico 2 W 作为 BLE MIDI 外设运行，接收来自手机、平板、电脑或其他 BLE MIDI 主机的消息，并把它们映射为 Eurorack 环境下可用的音高、电平、触发、传输控制与时钟信号。

[English README](README.md)

## 功能概览

- 标准 BLE MIDI GATT 外设
- `6` 路独立 EuroPi 输出
- 支持输出类型：`Gate`、`Note`、`CC`、`Transport`、`Clock`
- 每路输出都可独立设置 MIDI 通道 `1-16`
- 单通道最多 `6` 声部，支持 oldest-note stealing
- 每路输出支持 `11` 点校准，并保存到板载 Flash
- 支持 `SSD1306 128x32` OLED 文本界面
- 配置与校准数据可持久化保存
- 基于 Pico SDK 与 BTstack，目标板卡为 `pico2_w`

## 性能与关键参数

下面这些值来自当前源码中的固件设计参数，可用于理解系统能力，但不等同于实验室实测的端到端延迟指标。

| 项目 | 参数 |
| --- | --- |
| 目标板卡 | `Raspberry Pi Pico 2 W` |
| MCU 平台 | `RP2350` |
| 无线角色 | BLE 外设，BLE MIDI 接收端 |
| 蓝牙设备名 | `EuroPi BLE MIDI` |
| 广播短名称 | `EuMIDI2W` |
| CV 输出数量 | `6` |
| 支持 MIDI 通道 | 每路 `1-16` |
| 最大声部分配数 | `6` |
| 输出电压目标范围 | `0-10V` |
| Gate 高电平 | `5V` |
| 默认 Trigger 脉宽 | `5000 us` |
| 校准分辨率 | 每路 `11` 点（`0-10V`） |
| BLE 事件平滑缓冲 | `45000 us` |
| 最小 MIDI 事件间隔 | `400 us` |
| 按键扫描周期 | `4 ms` |
| 旋钮扫描周期 | `12 ms` |
| OLED 接口 | `I2C`，`128x32`，默认地址 `0x3C`，回退 `0x3D` |
| BLE 连接参数请求 | `7.5-15 ms` |
| 启动后系统时钟目标 | 尝试提升到 `250 MHz` |

## 支持的输出模式

6 路输出都可以独立配置为以下任意模式：

- `Gate`：音符门控输出
- `Note`：音高 CV 输出，按 1V/Oct 逻辑生成，并支持八度偏移
- `CC`：将 MIDI CC `0-127` 映射到 `0-10V`
- `Transport`：输出 `Run Gate`、`Start Trigger` 或 `Stop Trigger`
- `Clock`：输出 `2 PPQ` 或 `4 PPQ` 时钟脉冲

## 默认配置

首次启动时，默认映射如下：

| 输出 | 默认模式 |
| --- | --- |
| `CV1` | `Note` |
| `CV2` | `Gate` |
| `CV3` | `CC #1` |
| `CV4` | `Transport Start` 触发 |
| `CV5` | `Transport Stop` 触发 |
| `CV6` | `Clock 4 PPQ` |

全部默认工作在 MIDI 通道 `1`。

## 面板操作

| 控件 | 作用 |
| --- | --- |
| `B1` | 选择上一条 CV 输出 |
| `B2` | 选择下一条 CV 输出 |
| `K1` | 切换当前输出的模式类型 |
| `K2` | 修改当前模式参数 |
| 按住 `B2` 再转 `K2` | 修改当前输出的 MIDI 通道 |
| 同时按下 `B1 + B2` | 保存当前配置到 Flash |
| 按住 `B1 + B2` 约 `3 秒` | 进入校准模式 |

OLED 会显示当前 BLE 连接状态、所选 CV 编号、模式类型、MIDI 通道，以及当前模式的关键参数。

## 声部分配逻辑

当输出类型为 `Gate` 或 `Note` 时，固件会按 MIDI 通道自动建立声部池。

- 同一 MIDI 通道下分配了多少路 `Gate/Note`，就会有多少个可用 voice slot
- 每个通道最多可使用 `6` 个声部
- 当所有声部已占满时，会抢占最早分配的活动音符
- 同音高的 `Note Off` 按 LIFO 顺序回收

## 校准说明

固件内置 6 路输出的完整校准流程，校准表会写入 Flash，并在下次开机时自动加载。

支持三种校准方式：

- `Low (10V in)`：测量 `0V` 和 `10V`，中间点线性插值
- `Low (5V in)`：测量 `0V` 和 `5V`，再外推到 `10V`
- `High (0-10V)`：逐点测量 `0-10V`

推荐流程：

1. 给 EuroPi 上电并启动固件。
2. 按住 `B1 + B2` 约 3 秒进入校准。
3. 用 `K2` 选择校准模式，按 `B2` 确认。
4. 按 OLED 提示向 `AIN` 输入参考电压。
5. 按提示把每一路 `CV` 回插到模拟输入进行测量。
6. 等待固件完成计算并自动保存校准数据。

## 编译

本地需要准备：

- `pico-sdk`
- `cmake`
- `arm-none-eabi-gcc`

先设置 SDK 路径：

```bash
export PICO_SDK_PATH=/path/to/pico-sdk
```

然后在仓库根目录执行：

```bash
cmake -S . -B build-pico
cmake --build build-pico -j4
```

主要产物包括：

- `build-pico/ble_midi_europi.uf2`
- `build-pico/ble_midi_europi.bin`
- `build-pico/ble_midi_europi.elf`
- `build-pico/ble_midi_europi.hex`

## 烧录方法

### 方式一：UF2 拖拽烧录

1. 按住 Pico 2 W 的 `BOOTSEL` 键。
2. 连接 USB 到电脑。
3. 等待磁盘以 `RPI-RP2` 挂载后松开按键。
4. 将 `build-pico/ble_midi_europi.uf2` 拷贝到该磁盘。
5. 板子会自动重启并运行固件。

### 方式二：使用 `picotool`

```bash
picotool load -f build-pico/ble_midi_europi.uf2
```

## 使用方法

1. 烧录固件并启动 EuroPi。
2. 等待 OLED 显示 BLE 已就绪并开始广播。
3. 在手机、平板或电脑的 BLE MIDI 主机端连接 `EuroPi BLE MIDI`。
4. 从主机发送音符、CC、Transport 或 Clock 消息。
5. 使用面板按键和旋钮为 6 路输出分别指定功能。
6. 调整完成后保存配置到 Flash。

## 目录结构

| 路径 | 说明 |
| --- | --- |
| `app/` | 路由逻辑、声部分配、时钟引擎、校准流程 |
| `board/` | EuroPi GPIO、PWM、OLED、ADC 与校准映射 |
| `input/` | 按键与旋钮扫描 |
| `output/` | CV/Gate 输出与脉冲调度 |
| `protocol/` | BLE MIDI 传输、解析器与 BTstack 接入 |
| `storage/` | Flash 配置与校准数据存储 |
| `ui/` | OLED 文本界面 |

## 当前范围与限制

- 当前固件只实现了 BLE MIDI 接收链路，不包含发送功能。
- 目前目标平台固定为 `pico2_w / RP2350`，还不是一个面向所有 EuroPi 变体的通用工程。
- `trigger_us` 已存在于配置中，但暂时没有在当前面板 UI 中开放调整入口。
- `Gate` 模式当前以 note gate 场景为主。
- 输出精度依赖实际硬件校准，建议在上机后完成一次完整校准。
