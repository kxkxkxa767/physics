# 实验一固件集成与实测参数

## 已接入位置

实验库已经在 `Core/Src/main.c` 的 USER CODE 区域完成以下接入：

- 引入 `exp1_eddy_current.h`；
- 定义 `Exp1_Config exp1_config`；
- 外设初始化后调用 `Exp1_GetDefaultConfig()` 与 `Exp1_Init(&exp1_config, &hadc1, &htim2, &huart1)`；
- 主循环调用 `Exp1_Process()`；
- ADC 半满、全满，UART TX、RX 和 Error 回调转发给实验库。

实际句柄和实例：

| 功能 | 句柄 | 实例/资源 |
|---|---|---|
| ADC | `hadc1` | ADC1 |
| ADC DMA | `hdma_adc1` | DMA1 Stream0 |
| 触发定时器 | `htim2` | TIM2 |
| 串口 | `huart1` | USART1，PB14 TX / PB15 RX |

`main.c` USER CODE 在初始化后把 USART1 IRQ 调整为抢占优先级 1；ADC DMA1 Stream0 保持优先级 0，使每字节 UART IT 发送不能阻塞更重要的 ADC DMA 完成处理。

顶层 `CMakeLists.txt` 已加入：

```cmake
Core/Src/exp1_eddy_current.c
Core/Src/exp1_uart_protocol.c
```

## 启动状态机

上电只执行 `Exp1_Init()`，不会立即启动 ADC。推荐由 MATLAB 操作：

```text
SET_CONFIG
    ↓
CALIBRATE
    ↓ ADC hardware calibration
HAL_ADC_Start_DMA(72 half-words)
    ↓
HAL_TIM_Base_Start(TIM2)
    ↓ 3000 frames baseline, magnet away
ARMED
    ↓ START
RUNNING
```

必须让 `Exp1_Process()` 高频运行。DMA 每 1 ms 产生一个半块；如果主循环超过约 2 ms 未处理同一 DMA 半区，数据可能已被下一轮 DMA 覆盖，库会增加 `dma_block_overruns`，但无法恢复已覆盖的原始采样。

ADC DMA 数组由 linker 的 `.dma_buffer` 放在 Cacheable D1 AXI SRAM `0x24018000`。启动前执行整段 Clean+Invalidate；半满/全满回调只执行对应半块的 32-byte 对齐 Invalidate 和待处理标记，不执行浮点、协议编码或 UART 发送。每次修改 linker script 或重新生成工程后，应在 map/ELF 中复核该地址。

## UART 接线

| STM32H723 | USB-UART | 说明 |
|---|---|---|
| PB14 / USART1_TX | RXD | 交叉连接 |
| PB15 / USART1_RX | TXD | 交叉连接 |
| GND | GND | 必须共地 |

不要把 5 V TTL 信号直接输入 STM32。USB-UART 必须使用 3.3 V 逻辑电平，并确认芯片和驱动支持 1.5 Mbaud。

## 六个霍尔模块的机械安装

三对模式按三个轴向测量站安装：

- 上站：Hall1 与 Hall2，在铜管圆周上相隔 180°，两只敏感元件中心处于同一高度；
- 中站：Hall3 与 Hall4，同样相隔 180°；
- 下站：Hall5 与 Hall6，同样相隔 180°；
- 磁体向下为位置正方向，三个站的位置必须严格递增；推荐在 0.5 m 铜管距上端约 0.08、0.25、0.42 m 处安装，最终以实测敏感元件中心位置为准。

49E 敏感元件尽量贴近管壁，六只采用相同的局部朝向：敏感面均朝向铜管，模块板和引线方向保持一致。使用薄的绝缘胶带、热熔胶或非金属夹具固定，避免厚泡棉、铁磁件和铝/铜箔胶带。每一对的轴向高度差建议不超过 1 mm，并在管壁标出敏感元件中心线，而不是以 PCB 边缘定位。

电气上只使用 AO/AD：六个模块均由 3.3 V 供电并与 STM32 共地，DO 悬空。模拟线尽量短，每路 AO 可与一根 GND 绞合，信号线应远离 USB-UART 和开关电源线。

安装后保持磁体远离并完成基线校准，再让磁体按固定磁极方向缓慢向下经过。每一对修正后的主峰必须同号；若某一路相反，在 MATLAB 表格中把该路 `Polarity` 从 `+1` 改为 `-1`，不要让同一对的两路相互抵消。正式实验前把六行位置填写为三组相同值，例如 `0.08, 0.08, 0.25, 0.25, 0.42, 0.42` m。

## 默认值仅用于软件联调

`Exp1_GetDefaultConfig()` 中以下值是占位默认值，不应直接作为正式实验参数：

- 磁体质量：0.050 kg；
- 三对位置：0、0.20、0.40 m；
- 配对关系：(Hall1, Hall2)、(Hall3, Hall4)、(Hall5, Hall6)；
- 六路极性：全部 +1；
- 触发：6 sigma，最小 128 ADC counts，迟滞 32 ADC counts；
- 合理速度范围：0.01～100 m/s。

正式实验前必须实测并填写：

1. 磁体质量，单位 kg；
2. 每个传感器中心相对同一原点的轴向位置，单位 m；
3. 三对模式的真实配对关系；
4. 每路安装极性，磁体按向下正方向经过时修正后主峰方向应一致；
5. 基线噪声与实际磁体信号幅度，据此调整 sigma、最小阈值和迟滞；
6. 实际运动可能达到的最小/最大速度；
7. USB-UART 在 1.5 Mbaud 下的稳定性。

MATLAB GUI 可写入质量、六个位置、六路极性、模式和阈值；Rank 映射、配对关系、Rank 时间补偿等底层配置当前由固件结构体管理。

## 物理结果限制

- 速度是相邻传感器事件之间的区间平均值；
- 加速度由相邻区间速度差分得到；
- 电磁阻力为 `m(g-a)` 的运动学估算，不是测力传感器的直接读数；
- 全管连续曲线使用线性阻尼方程 `m dv/dt = mg - bv`，假设磁体从管顶静止释放、不接触铜管，并忽略空气阻力和其他损耗；
- MATLAB 中“管顶到首站 (m)”必须填写释放点到第一组敏感元件中心的实测距离；模型利用它向第一个可测事件之前补出 `v=0、a=g` 开始的释放段；
- 三对模式只有 3 个位移点、2 个区间速度和约 1 个可靠加速度/力估计；
- GUI 中散点代表离散传感器结果，连续线代表由三站时刻拟合终端速度后的全管线性阻尼模型；
- 功率积分与区间能量平衡同时输出，二者差异可用于判断模型误差、触碰或传感器误差。

## CubeMX 持久化限制与烧录前检查

2026-07-20 重新生成后的复查结果：

- 六个 Rank 的 64.5 cycles 已生效；
- PB14/PB15 Very High Speed 已生效；
- `adc.c` 当前 Rank1～6 已正确为 Channel 3、4、5、10、16、18；
- `usart.c` 当前已正确为 1,500,000 baud；
- `.ioc` 无法持久保存上述 ADC Rank 和 UART 波特率，这是当前 CubeMX 的已知问题。

每次重新生成和烧录前，必须直接检查 `adc.c` 与 `usart.c`。若生成代码回退，按 `Docs/cubemx_required_changes.md` 的六通道顺序和 1,500,000 baud 手工恢复；错误 Rank 配置下禁止用采集结果计算物理量。

可在工程根目录运行自动检查：

```sh
Tests/check_preflash_config.sh
```

脚本会核对 ADC Rank、采样周期、TIM2、ADC DMA、USART1、linker 段和已构建 ELF 中的 DMA 缓冲区地址；任一项回退都会返回非零状态并指出错误。
