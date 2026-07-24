# 实验一实现与验证报告

> 2026-07-20 实机更新：ADC kernel 从 5 MHz 提高到 10 MHz 后，裸板实测采样率恢复为约 6000 frames/s；1,500,000 baud 下协议、CRC、Sequence、命令 ACK、RAW_BLOCK 和 CALIBRATION_RESULT 均通过验证，DMA overrun 和 TX overflow 均为 0。详见 `Docs/exp1_implementation_progress.md` 的“裸板串口实测”。

日期：2026-07-20

## 1. 实现结果

工程已加入可编译的六路霍尔采集、电磁阻尼运动学估算、UART 二进制协议、MATLAB GUI 和主机模拟测试。

运行架构：

- TIM2 以 6000 Hz TRGO 触发 ADC1；
- ADC1 每次触发依次转换六个 Rank；
- DMA Circular 数组为 72 个 `uint16_t`；
- 半满处理前 36 个数据，全满处理后 36 个数据；
- ADC 回调只做 Cache Invalidate 和半块待处理标记；
- 拆分、校准、事件检测、物理计算、协议编码和 UART 启动全部在 `Exp1_Process()`；
- 六路原始历史为六个独立的 8192 点一维环形数组；
- 不使用动态内存。

## 2. 修改和新增文件

固件：

- `Core/Inc/exp1_eddy_current.h`：配置、状态、结果、诊断和公共接口；
- `Core/Src/exp1_eddy_current.c`：采集、历史、校准、状态机、物理量、发送队列和命令处理；
- `Core/Inc/exp1_uart_protocol.h`；
- `Core/Src/exp1_uart_protocol.c`：CRC16、编码和流式解析；
- `Core/Src/main.c` USER CODE：初始化、主循环和 HAL 回调接入；
- `Core/Inc/main.h` USER CODE：删除旧的重复/无效实验变量；
- `CMakeLists.txt`：加入两个实验源文件；
- `STM32H723xG_flash.ld`：新增 Cacheable D1 `.dma_buffer` 段；
- `Core/Src/adc.c`：当前六个 Rank 已由用户修正；
- `Core/Src/usart.c`：当前波特率已由用户修正为 1,500,000。

MATLAB：

- `Matlab/eddy_current_experiment_gui.m`：唯一 MATLAB 文件，包含两个实验入口、程序化 GUI、九幅图、串口、命令、配置、导出、粘包/拆包/CRC/Sequence 解析和内置自测；实验二当前显示预留消息。

测试和文档：

- `Tests/test_exp1.c`、`Tests/host_stubs/stm32h7xx_hal.h`；
- `Tests/run_host_tests.sh`；
- `Tests/check_preflash_config.sh`；
- `Docs/cubemx_required_changes.md`；
- `Docs/exp1_uart_protocol.md`；
- `Docs/exp1_integration.md`；
- `Docs/exp1_matlab_usage.md`；
- `Docs/exp1_implementation_progress.md`；
- 本报告。

## 3. 当前 ADC Rank 对应关系

| Rank | ADC1 通道 | 引脚 | GPIO Label | DMA 帧内下标 |
|---:|---|---|---|---:|
| 1 | Channel 3 | PA6 | hall1 | 0 |
| 2 | Channel 4 | PC4 | hall2 | 1 |
| 3 | Channel 5 | PB1 | hall3 | 2 |
| 4 | Channel 10 | PC0 | hall4 | 3 |
| 5 | Channel 16 | PA0 | hall5 | 4 |
| 6 | Channel 18 | PA4 | hall6 | 5 |

当前 `adc.c` 已验证为上述六个不同通道。每个 Rank 继承 `ADC_SAMPLETIME_64CYCLES_5`。

当前实机使用 10 MHz ADC 内核时钟：

```text
单 Rank = (64.5 + 8.5) / 10 MHz = 7.3 us
六 Rank = 43.8 us
6000 Hz 周期 = 166.6667 us
剩余裕量 = 122.8667 us
```

5 MHz 配置在裸板上实测只得到约 3000 frames/s；提高到 10 MHz 后恢复为约 6000 frames/s，因此正式烧录必须保持 ADC kernel 为 10 MHz。

## 4. DMA、MPU 与 D-Cache

DMA 数组：

```c
uint16_t exp1_adc_dma_buffer[72]
    __attribute__((section(".dma_buffer"), aligned(32), used));
```

链接结果：

```text
__dma_buffer_start__  = 0x24018000
exp1_adc_dma_buffer   = 0x24018000, size 0x90 (144 bytes)
__dma_buffer_end__    = 0x240180A0
```

`0x24018000` 位于当前 MPU Region0 的 Cacheable D1 AXI SRAM 范围内，DMA1 可访问。

- DMA 启动前：对 160-byte 对齐段执行 Clean+Invalidate；
- 半满：`0x24018000` 开始，Invalidate 96 bytes；
- 全满：第二半块从 `0x24018048` 开始，向下对齐后 Invalidate 96 bytes；
- `_Static_assert` 验证 72/36/6 布局和环形数组长度；
- `Exp1_Init()` 验证数组的 32-byte 对齐和最终链接地址。

## 5. main.c 集成

当前 USER CODE 已加入：

```c
Exp1_GetDefaultConfig(&exp1_config);
HAL_NVIC_SetPriority(USART1_IRQn, 1, 0);
Exp1_Init(&exp1_config, &hadc1, &htim2, &huart1);
```

主循环：

```c
while (1)
{
    Exp1_Process();
}
```

已接入以下回调：

- `HAL_ADC_ConvHalfCpltCallback()`；
- `HAL_ADC_ConvCpltCallback()`；
- `HAL_UART_TxCpltCallback()`；
- `HAL_UART_RxCpltCallback()`；
- `HAL_UART_ErrorCallback()`。

ADC DMA IRQ 保持优先级 0，USART1 改为优先级 1。

## 6. UART 与接线

当前运行值：1,500,000 baud、8N1、无流控。135 MHz USART1 时钟除以 BRR 90，误差为 0%。

完整 RAW_BLOCK 协议流约 88,000 bytes/s；1.5 Mbaud 8N1 可承载约 150,000 bytes/s。

| STM32 | USB-UART |
|---|---|
| PB14 / USART1_TX | RXD |
| PB15 / USART1_RX | TXD |
| GND | GND |

USB-UART 必须使用 3.3 V TTL 并支持 1.5 Mbaud。

## 7. 仍需实测填写的参数

以下默认值只是软件联调占位：

- 磁体质量 0.050 kg；
- 三对位置 0、0.20、0.40 m；
- 配对关系为 (1,2)、(3,4)、(5,6)；
- 六路极性全部 +1；
- trigger sigma = 6；
- minimum trigger delta = 128 ADC counts；
- hysteresis = 32 ADC counts；
- 有效速度范围 0.01～100 m/s。

正式实验必须填写真实磁体质量、六个安装位置、真实配对、六路极性，并根据基线噪声和磁体峰值调整阈值。

## 8. 验证结果

固件：

- ARM GCC Debug 构建通过，0 个编译错误；
- ARM GCC Release 构建通过，0 个编译错误；
- Debug：text 69,016 bytes、data 96 bytes、bss 104,840 bytes；
- Release：text 33,128 bytes、data 96 bytes、bss 104,832 bytes；
- DTCMRAM 使用约 79.94%；
- `.dma_buffer` 地址、大小和 32-byte 对齐通过 ELF/map 验证。

主机测试：

- `-Wall -Wextra -Werror` 通过；
- AddressSanitizer + UndefinedBehaviorSanitizer 通过；
- CRC16 标准向量 `123456789 → 0x29B1`；
- UART 拆包、粘包和错误 CRC；
- DMA 半满/全满 36+36 数据；
- frame-major 六通道拆分和连续 sample index；
- Rank 时间补偿；
- 基线、sigma 阈值、迟滞、峰值及抛物线插值；
- 三对模式和六独立模式；
- 人工匀速与匀加速轨迹；
- 速度、加速度、力、功率、机械能和两种耗散能；
- Cache Clean/Invalidate 对齐地址与 160/96/96-byte 长度。

MATLAB R2026a：

- 协议自测通过；
- 唯一 `.m` 文件 `checkcode` 为 0 条问题；
- GUI 构造测试通过，九个 `uiaxes` 均有效；
- 默认 1,500,000 baud 和六行传感器表验证通过；
- 实验二按钮回调验证显示：“实验二功能预留，当前版本仅实现实验一。”
- 真实串口 GUI 的连接、校准、开始、停止及六路滚动绘图通过；已修复 MATLAB R2026a 端序 API 不兼容，并改为 50 ms 批量接收和约 2000 点/通道的显示抽取。

## 9. CubeMX 持久化问题与烧录前检查

当前 CubeMX `.ioc` 无法可靠保存六个 ADC Rank 和 1,500,000 baud，但当前 `adc.c`、`usart.c` 已正确。每次重新生成/烧录前运行：

```sh
Tests/check_preflash_config.sh
```

当前脚本结果为通过。它会检查：

- ADC Channel 3、4、5、10、16、18；
- ADC 10 MHz、64.5 cycles、六转换、TIM2 TRGO；
- ADC DMA Circular / half-word；
- TIM2 PSC 0 / ARR 44999 / Update TRGO；
- USART1 1,500,000；
- linker `.dma_buffer` 和 ELF 地址 `0x24018000`。

## 10. 已知限制

- 已完成真实 STM32、USB-UART、六路 49E 模块和磁体的闭环采集，并取得三站有效事件；传感器空间响应尚未做逐位置标定；
- `HAL_UART_Transmit_IT()` 符合非阻塞要求，但中断次数较高；若实测 CPU 占用明显，可再配置 USART1_TX DMA；
- 主循环必须持续在约 2 ms 内处理 DMA 半块，否则数据可能被下一轮覆盖；
- DTCM 已使用约 80%，主要来自六个 8192 点历史数组；
- 三对模式的直接测量信息只有 3 个位移时刻、2 个区间速度和约 1 个可靠差分加速度；MATLAB 以三个时刻拟合线性电磁阻尼模型的终端速度，并用管顶到首站的实测距离补齐释放初段。该 0.5 m 全管曲线满足 `v(0)=0、a(0)=g`，但仍不增加独立测量信息；
- 49E 输出对磁感应强度近似线性，不等于对磁铁位置线性；逐样本幅值反演位置必须先标定每对传感器的空间响应 `B(z)`；
- 电磁阻力与功率不是直接测量值，而是在线性阻尼、忽略接触摩擦和空气阻力假设下的运动学估算；
- CubeMX 重新生成可能覆盖 linker script、ADC Rank 或 UART 波特率，必须运行烧录前检查；
- 若实际 USB-UART 在 1.5 Mbaud 下丢包，可把 `raw_stream_decimation` 调到 2 或只发送事件/结果。
