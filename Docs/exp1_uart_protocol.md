# 实验一 UART 二进制协议

协议版本：1

## 1. 链路参数

- 物理接口：USART1，PB14 为 TX、PB15 为 RX；
- 当前采用：1,500,000 baud、8 data bits、No parity、1 stop bit、无流控；
- 多字节整数和 IEEE-754 `float32` 均为小端；
- STM32 发送使用非阻塞中断队列，不在 ADC DMA 回调中发送；
- MATLAB 接收端必须允许粘包、拆包、噪声字节和单包 CRC 错误，并持续搜索下一组 `A5 5A`。

六通道 6000 Hz、16 bit 原始数据本体是 72,000 bytes/s。每毫秒一个 RAW_BLOCK，连同协议开销约 88,000 bytes/s；1.5 Mbaud 的 8N1 有效字节率约 150,000 bytes/s，具有足够余量。115200 baud 无法持续发送完整原始流。

## 2. 通用帧格式

| 偏移 | 字段 | 类型 | 长度 | 说明 |
|---:|---|---|---:|---|
| 0 | Header0 | `uint8` | 1 | 固定 `0xA5` |
| 1 | Header1 | `uint8` | 1 | 固定 `0x5A` |
| 2 | Version | `uint8` | 1 | 当前为 `0x01` |
| 3 | PacketType | `uint8` | 1 | 见下文 |
| 4 | PayloadLength | `uint16` | 2 | Payload 字节数，小端 |
| 6 | Sequence | `uint32` | 4 | 每个发送方向独立递增，小端 |
| 10 | Payload | byte array | N | 由 PacketType 决定 |
| 10+N | CRC16 | `uint16` | 2 | 小端 |

总包长为 `12 + PayloadLength`。

CRC 使用 CRC16-CCITT-FALSE：

- Polynomial：`0x1021`；
- Initial value：`0xFFFF`；
- RefIn / RefOut：false；
- XorOut：`0x0000`；
- 校验范围：从 `Version` 开始，到 Payload 最后一个字节结束；即不包括两个 Header，也不包括 CRC 字段本身；
- 标准字符串 `123456789` 的结果为 `0x29B1`。

## 3. STM32 → MATLAB 数据包

### 3.1 `0x01 STATUS`，Payload 24 bytes

| Payload 偏移 | 字段 | 类型 | 单位/说明 |
|---:|---|---|---|
| 0 | state | `uint8` | 0 未初始化、1 空闲、2 基线校准、3 就绪、4 运行、5 完成、6 错误 |
| 1 | baseline_valid | `uint8` | 0/1 |
| 2 | reserved | `uint16` | 0 |
| 4 | processed_frames | `uint32` | 已处理六通道帧数 |
| 8 | dma_block_overruns | `uint32` | DMA 半块未及时处理次数 |
| 12 | tx_queue_overflows | `uint32` | UART 发送队列溢出次数 |
| 16 | rx_crc_errors | `uint32` | STM32 命令接收 CRC 错误数 |
| 20 | rx_length_errors | `uint32` | STM32 命令长度/接收环溢出数 |

### 3.2 `0x02 RAW_BLOCK`，Payload 76 bytes

| Payload 偏移 | 字段 | 类型 | 说明 |
|---:|---|---|---|
| 0 | first_sample_index | `uint32` | 本块第一帧的连续样本序号 |
| 4 | adc[36] | `uint16[36]` | 6 frames × 6 ranks，严格 frame-major |

数组顺序：

```text
frame0 Rank1 ... Rank6,
frame1 Rank1 ... Rank6,
...
frame5 Rank1 ... Rank6
```

每个 RAW_BLOCK 覆盖 1 ms。`raw_stream_decimation = D` 时只发送每 D 个块中的一个，但 MCU 内部仍完整处理全部 6000 samples/s/channel 数据。

### 3.3 `0x03 SENSOR_EVENT`，Payload 32 bytes

| 偏移 | 字段 | 类型 | 单位/说明 |
|---:|---|---|---|
| 0 | station_index | `uint8` | 内部测量站编号 0...5 |
| 1 | sensor_a | `uint8` | 物理传感器编号 0...5 |
| 2 | sensor_b | `uint8` | 配对传感器编号；独立模式为 `0xFF` |
| 3 | valid | `uint8` | 0/1 |
| 4 | reason | `uint8` | 见事件原因 |
| 5 | reserved | `uint8[3]` | 0 |
| 8 | peak_sample_index | `uint32` | 相对 START 的峰值整数样本序号 |
| 12 | interpolation_fraction | `float32` | 抛物线插值，sample，范围约 -0.5...0.5 |
| 16 | event_time_s | `float32` | 已包含 Rank 时间补偿，s |
| 20 | position_m | `float32` | 测量站轴向位置，m |
| 24 | peak_abs | `float32` | 基线/极性修正后的峰值绝对幅值，ADC count |
| 28 | threshold | `float32` | 本测量站高阈值，ADC count |

事件原因：0 有效、1 未检测、2 顺序错误、3 重复/间隔过短、4 时间倒序、5 速度超限、6 超时、7 配置无效。

### 3.4 `0x04 MOTION_RESULT`，Payload 264 bytes

所有数组采用固定最大容量；有效数量由开头三个 count 指示，未使用的 float 元素为 0，未检测的事件时间为 NaN。

| 偏移 | 字段 | 类型 | 容量 | 单位 |
|---:|---|---|---:|---|
| 0 | station_count | `uint8` | 1 | 3 或 6 |
| 1 | velocity_count | `uint8` | 1 | 0...5 |
| 2 | acceleration_count | `uint8` | 1 | 0...4 |
| 3 | assumption_flags | `uint8` | 1 | bit0=电磁力为运动学估算 |
| 4 | sensor_position_m | `float32` | 6 | m |
| 28 | event_time_s | `float32` | 6 | s |
| 52 | displacement_m | `float32` | 6 | m |
| 76 | event_valid | `uint8` | 6 | 0/1 |
| 82 | event_reason | `uint8` | 6 | 原因码 |
| 88 | velocity_time_s | `float32` | 5 | s |
| 108 | velocity_mps | `float32` | 5 | m/s |
| 128 | acceleration_time_s | `float32` | 4 | s |
| 144 | acceleration_mps2 | `float32` | 4 | m/s² |
| 160 | electromagnetic_force_N | `float32` | 4 | N |
| 176 | electromagnetic_power_W | `float32` | 4 | W |
| 192 | dissipated_energy_power_J | `float32` | 4 | 功率梯形积分，J |
| 208 | dissipated_energy_balance_J | `float32` | 4 | 区间能量平衡累计，J |
| 224 | mechanical_energy_time_s | `float32` | 5 | s |
| 244 | mechanical_energy_J | `float32` | 5 | J |

`electromagnetic_force_N = m(g-a)` 不是直接力测量值。其解释必须是：“由运动学估算，假设无接触摩擦且忽略空气阻力”。

### 3.5 `0x05 CALIBRATION_RESULT`，Payload 100 bytes

| 偏移 | 字段 | 类型 | 容量 | 说明 |
|---:|---|---|---:|---|
| 0 | baseline_sample_count | `uint32` | 1 | 实际基线帧数 |
| 4 | baseline_mean | `float32` | 6 | ADC count |
| 28 | noise_stddev | `float32` | 6 | ADC count |
| 52 | max_noise_deviation | `float32` | 6 | ADC count |
| 76 | high_threshold | `float32` | 6 | ADC count |

### 3.6 `0x06 ERROR`，Payload 8 bytes

| 偏移 | 字段 | 类型 | 说明 |
|---:|---|---|---|
| 0 | code | `uint16` | 1 ADC 校准；2 ADC DMA 启动；3 TIM 启动；4 事件超时；5 sample index 不连续 |
| 2 | detail | `uint16` | 与错误相关的通道、半块或已完成站数 |
| 4 | sample_index | `uint32` | 发生错误时的样本序号或期望块首序号 |

### 3.7 `0x10 COMMAND_ACK`，Payload 8 bytes

| 偏移 | 字段 | 类型 | 说明 |
|---:|---|---|---|
| 0 | command | `uint8` | 被确认的命令类型 |
| 1 | result | `uint8` | 0 成功，1 拒绝/参数错误 |
| 2 | state | `uint8` | 执行命令后的状态 |
| 3 | reserved | `uint8` | 0 |
| 4 | request_sequence | `uint32` | 对应 MATLAB 命令包的 Sequence |

## 4. MATLAB → STM32 命令

| PacketType | 名称 | Payload |
|---:|---|---|
| `0x80` | CALIBRATE | 空；ADC 硬件校准后启动 DMA、TIM 和 3000 帧基线采集 |
| `0x81` | ARM | 空；基线有效时复位事件状态机 |
| `0x82` | START | 空；从当前帧建立 t=0 并开始事件检测 |
| `0x83` | STOP | 空；停止 TIM/ADC 并输出可用的部分结果 |
| `0x84` | CLEAR | 空；非运行状态清除历史与结果 |
| `0x85` | SET_CONFIG | 固定 50 bytes，见下表 |
| `0x86` | REQUEST_STATUS | 空；返回 STATUS，若已有完成结果则紧接着重发最新 MOTION_RESULT |

SET_CONFIG Payload：

| 偏移 | 字段 | 类型 | 说明 |
|---:|---|---|---|
| 0 | sensor_mode | `uint8` | 0 三对，1 六独立 |
| 1 | enable_raw_stream | `uint8` | 0/1 |
| 2 | raw_stream_decimation | `uint16` | 大于等于 1 |
| 4 | magnet_mass_kg | `float32` | kg，大于 0 |
| 8 | gravity_mps2 | `float32` | m/s²，默认 9.80665 |
| 12 | sensor_position_m | `float32[6]` | m；三对模式每对位置可相同、三个站必须不同 |
| 36 | sensor_polarity | `int8[6]` | 每项只能 +1 或 -1 |
| 42 | trigger_sigma | `float32` | 默认 6 |
| 46 | minimum_trigger_delta | `uint16` | ADC count |
| 48 | hysteresis_delta | `uint16` | ADC count |

MATLAB 应先发送 SET_CONFIG 并等待成功 ACK，再发送 CALIBRATE。校准期间磁体必须远离全部传感器。

## 5. Sequence 与错误恢复

- STM32 的全部输出包共用一个递增 Sequence；即使发送队列溢出，序号仍递增，MATLAB 可据此统计丢包；
- MATLAB 命令使用自己的递增 Sequence，ACK 中回显 `request_sequence`；
- 接收端看到 Sequence 跳变时累计差值，但继续解析；
- PayloadLength 超过 300、CRC 错误或版本不支持时丢弃当前候选包，并重新搜索帧头；
- 单个错误包不得使 GUI 串口回调停止。
