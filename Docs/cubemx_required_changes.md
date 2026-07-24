# 实验一：CubeMX 必改配置

更新时间：2026-07-20

本文只列 CubeMX 中需要人工修改或确认的外设配置。实验库不会直接改写 `physics.ioc`、`adc.c`、`tim.c`、`usart.c`、`dma.c` 的 CubeMX 管理区域。

## 1. ADC1：必须修改

当前 `.ioc` 和 `Core/Src/adc.c` 实际把 Rank1～Rank6 全部配置成了 `ADC_CHANNEL_3`，因此当前固件会连续采六次同一个 ADC 通道，无法得到六路霍尔信号。

请在 CubeMX 的 **ADC1 → Parameter Settings → Regular Conversion** 中按下表配置：

| ADC Rank | ADC1 通道 | MCU 引脚 | 当前 GPIO Label | 物理传感器 |
|---:|---|---|---|---|
| Rank 1 | `ADC1_INP3` | PA6 | `hall1` | Hall 1 |
| Rank 2 | `ADC1_INP4` | PC4 | `hall2` | Hall 2 |
| Rank 3 | `ADC1_INP5` | PB1 | `hall3` | Hall 3 |
| Rank 4 | `ADC1_INP10` | PC0 | `hall4` | Hall 4 |
| Rank 5 | `ADC1_INP16` | PA0 | `hall5` | Hall 5 |
| Rank 6 | `ADC1_INP18` | PA4 | `hall6` | Hall 6 |

六个 Rank 的 **Sampling Time 必须全部设为 `64.5 cycles`**。当前只有 Rank1 是 64.5 cycles，Rank2～Rank6 是 1.5 cycles，需要统一修改。

同时确认下列参数保持不变：

- Resolution：16 bit；
- Scan Conversion Mode：Enable；
- Number of Conversions：6；
- Continuous Conversion Mode：Disable；
- Discontinuous Conversion Mode：Disable；
- External Trigger：TIM2 TRGO；
- External Trigger Edge：Rising；
- Conversion Data Management：DMA Circular；
- Overrun：Preserve Data（当前如此）；
- 每个 Rank：Single-ended、No offset。

## 2. ADC 内核时钟：必须保持 10 MHz

按全部六个 Rank 均为 64.5 cycles、16 位转换约 8.5 cycles 计算：

```text
单 Rank 时间 = (64.5 + 8.5) / 10 MHz = 7.3 us
六 Rank 总时间 = 6 × 7.3 us = 43.8 us
6000 Hz 触发周期 = 166.6667 us
剩余裕量 = 166.6667 - 43.8 = 122.8667 us
占用触发周期约 26.28%
```

5 MHz 虽然按简化公式看似足够，但裸板实测只能稳定处理约 3000 frames/s，表现为隔次接受 TIM2 触发；提高到 10 MHz 后实测恢复约 6000 frames/s。因此烧录前必须确认 `.ioc` 为 10 MHz，且 `adc.c` 中 PLL2P=25。实验代码使用的默认 Rank 时间补偿为：

```text
Rank1  0.0 us
Rank2  7.3 us
Rank3 14.6 us
Rank4 21.9 us
Rank5 29.2 us
Rank6 36.5 us
```

## 3. TIM2：当前配置正确，无需修改

保持：

- TIM2 输入时钟：270 MHz；
- Prescaler：0；
- Counter Period：44999；
- TRGO：Update Event；
- Auto-reload preload：Disable（当前配置可用）。

触发频率：

```text
270 MHz / (0 + 1) / (44999 + 1) = 6000 Hz
```

## 4. ADC1 DMA：当前配置正确，只需确认

保持：

- DMA1 Stream0；
- Request：ADC1；
- Direction：Peripheral to Memory；
- Peripheral Increment：Disable；
- Memory Increment：Enable；
- Peripheral Data Width：Half Word；
- Memory Data Width：Half Word；
- Mode：Circular；
- Priority：Very High；
- DMA1 Stream0 interrupt：Enable。

实验库以 72 个 `uint16_t` 为循环 DMA 长度：前 36 个数据对应半满回调，后 36 个数据对应全满回调。

## 5. USART1：运行时代码必须为 1.5 Mbaud

六路完整原始流不能使用 9600 baud。当前采用：

- Baud rate：`1500000`；
- Word length：8 bits；
- Parity：None；
- Stop bits：1；
- Mode：TX/RX；
- Hardware flow control：None；
- USART1 global interrupt：Enable（当前已启用）；
- PB14 USART1_TX GPIO speed：建议 `Very High`；
- PB15 USART1_RX 保持输入复用配置。

当前 USART1 内核时钟来自 D2PCLK2，为 135 MHz。1.5 Mbaud 可精确整除：

```text
135 MHz / 90 = 1,500,000 baud
波特率误差 = 0%
```

当前 CubeMX 存在无法把 1,500,000 持久保存到 `.ioc` 的问题，因此每次生成代码和烧录前必须人工检查 `Core/Src/usart.c`。运行时代码必须是 `huart1.Init.BaudRate = 1500000;`。当前 `usart.c` 已正确，但 `.ioc` 仍显示 9600；后续重新生成可能回退。

当前实验库使用 `HAL_UART_Transmit_IT()` 非阻塞发送，符合“不阻塞 ADC 中断”的要求，因此这一步不强制增加 UART TX DMA。若实际测试发现中断占用偏高，可在 CubeMX 中增加 USART1_TX DMA，重新生成后告诉我，我再把发送后端切换成 `HAL_UART_Transmit_DMA()`。

## 6. MPU、D-Cache 和 SRAM：使用 Cacheable D1 AXI SRAM

当前工程：

- I-Cache：Enabled；
- D-Cache：Enabled；
- MPU Region0 的有效 Cacheable 范围包含 `0x24018000`；
- 链接脚本普通 `.bss` 位于 DTCM，DMA1 不可访问。

`STM32H723xG_flash.ld` 已新增 32-byte 对齐的 `.dma_buffer` 段，固定放在：

```text
0x24018000 ～ 0x2401808F
```

数组共 144 bytes；链接段尾部补齐到 `0x240180A0`，段大小为 160 bytes。该地址位于 DMA1 可访问的 D1 AXI SRAM，并且在当前 MPU Region0 的 Cacheable 区域内。

不关闭 D-Cache。默认 `Exp1_Config.dma_buffer_is_cacheable = true`：

- `HAL_ADC_Start_DMA()` 前，对 160-byte 对齐范围执行 `SCB_CleanInvalidateDCache_by_Addr()`；
- 半满回调读取前：原始 72-byte 半块向下/向上对齐后失效 96 bytes；
- 全满回调读取前：从第二半块地址向下对齐后失效 96 bytes；
- CPU 不向正在运行的 DMA 缓冲区写数据。

若 CubeMX 将来重新生成并覆盖 linker script，必须恢复 `.dma_buffer` 段；链接后的 map 文件应显示 `exp1_adc_dma_buffer = 0x24018000`。

## 7. 重新生成前后检查

在 CubeMX 修改并 Generate Code 后，请检查生成的 `Core/Src/adc.c` 是否明确出现以下六次通道配置：

```c
ADC_CHANNEL_3
ADC_CHANNEL_4
ADC_CHANNEL_5
ADC_CHANNEL_10
ADC_CHANNEL_16
ADC_CHANNEL_18
```

并检查每个 Rank 的：

```c
sConfig.SamplingTime = ADC_SAMPLETIME_64CYCLES_5;
```

最后检查 `Core/Src/usart.c`：

```c
huart1.Init.BaudRate = 1500000;
```

CubeMX 应保留 `main.c` 和 `main.h` 中的 USER CODE。顶层 `CMakeLists.txt` 是 CubeMX 仅首次生成、允许用户维护的文件，需继续包含：

```cmake
Core/Src/exp1_eddy_current.c
Core/Src/exp1_uart_protocol.c
```
