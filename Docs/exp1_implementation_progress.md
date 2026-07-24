# 实验一实现进度

更新时间：2026-07-20

## 修改边界

- 不修改 `physics.ioc`。
- 不修改 CubeMX 已生成的 `Core/Src/main.c`、`adc.c`、`tim.c`、`usart.c`、`dma.c` 及其头文件。
- 仅新增实验库、UART 协议、MATLAB 上位机、测试和集成说明。
- 所有必须在 CubeMX 或 `USER CODE` 区域完成的配置与接线，集中记录在本文档和最终集成说明中。

## 当前进度

- [x] 完整读取实验要求。
- [x] 确认工程位于 `/Users/yuhaojin/Desktop/physics`。
- [x] 建立持续更新的进度文档。
- [x] 检查 `.ioc`、外设句柄、ADC Rank、DMA、时钟、MPU/D-Cache、链接脚本和构建方式。
- [x] 输出 CubeMX 必改/确认项文档。
- [x] 实现 `exp1_eddy_current` 实验库主体。
- [x] 实现 UART 二进制协议与非阻塞发送队列主体。
- [x] 编写 CubeMX/`main.c` 人工集成说明。
- [x] 实现 MATLAB 协议解析器和 GUI 主体。
- [x] 添加主机侧模拟数据测试（仍会继续扩充匀加速与错误包场景）。
- [x] 执行首次工程实际编译并修复错误与明显警告。
- [x] 完成 Debug/Release、Sanitizer、MATLAB checkcode/GUI 冒烟测试和烧录前自动检查。
- [x] 生成最终实现与验证报告。

## 初始风险

- ADC 六个 Rank 在一个 6000 Hz 触发周期内必须全部完成；将按实际 ADC 内核时钟和采样周期复核时序裕量。
- 72 kB/s 仅为 ADC 净负载，包含协议后约 88 kB/s；当前采用精确的 1.5 Mbaud，8N1 有效容量约 150 kB/s。
- STM32H7 DMA 缓冲区不能放在 DTCM；将结合链接脚本和 D-Cache 状态确定安全放置与失效处理方式。

## 检查记录

- 实际句柄：`hadc1` / ADC1、`hdma_adc1` / DMA1 Stream0、`htim2` / TIM2、`huart1` / USART1。
- `adc.c` 当前六个 Rank 已正确为 INP3、INP4、INP5、INP10、INP16、INP18；`.ioc` 无法持久保存，重新生成/烧录前需复查。
- ADC1 六个 Rank 的 64.5 cycles 已生效。
- ADC kernel 当前为 10 MHz：六 Rank 理论总转换时间约 43.8 us；5 MHz 在裸板实测会隔次接受 6000 Hz 触发，不能使用。
- TIM2 当前 PSC=0、ARR=44999、TRGO Update，严格得到 6000 Hz。
- USART1 运行时代码当前为 1,500,000 baud；135 MHz / 90 可精确生成。`.ioc` 仍为 9600，烧录前需检查 `usart.c`。
- D-Cache 已启用；按用户后续要求改为 Cacheable D1 AXI SRAM 方案。
- Linker `.dma_buffer` 固定在 `0x24018000`：数组 144 bytes、段按 32-byte 对齐为 160 bytes；启动前 Clean+Invalidate，半满/全满各按对齐后的 96 bytes Invalidate。
- 清理了 `main.h` USER CODE 中未定义 `HALL_CHANNEL_NUM` 及 `extern` 带初始化器造成的基线编译错误。
- 新库已在 `main.c` USER CODE 回调和主循环中接入。
- ARM GCC Debug 构建通过：FLASH 68,860 bytes，DTCMRAM 104,776 bytes，无编译错误。
- 主机模拟测试已通过：CRC 标准向量、协议拆包/错误 CRC、36+36 DMA 块、Rank/传感器拆分、六独立模式、三对模式、匀速运动和基础物理量。
- 最新复查：`adc.c` 六个通道、六 Rank 的 64.5 cycles、USART GPIO Very High 和 `usart.c` 的 1.5 Mbaud 均已生效；ADC/UART 的 `.ioc` 持久化仍有问题。
- UART 协议字段、固定长度、单位、CRC 范围、命令与错误恢复已写入 `Docs/exp1_uart_protocol.md`。
- 主机模拟测试已增加人工匀加速轨迹，差分加速度验证通过。
- MATLAB 已实现流式粘包/拆包解析、CRC/Sequence 检查、九幅图、命令与配置、滚动显示、CSV/MAT 导出；默认 1.5 Mbaud。
- Cacheable D1 DMA 方案实际链接验证通过：ELF 符号 `exp1_adc_dma_buffer` 地址为 `0x24018000`，`.dma_buffer` 对齐为 `2**5`。
- MATLAB 已按用户要求合并为唯一 `eddy_current_experiment_gui.m`；协议为本地函数并提供 `"selftest"` 入口。
- MATLAB R2026a：内置协议测试通过，单个 `.m` 文件 checkcode 为 0，九轴 GUI 构造与实验二切换回调通过。
- Debug/Release ARM GCC 构建、ASan/UBSan 主机测试以及 `Tests/check_preflash_config.sh` 均通过。

## 2026-07-20 裸板串口实测

- 使用 macOS MATLAB R2026a 通过 `/dev/cu.usbserial-120` 以 1,500,000 baud 实际收发成功；此前 macOS 只能稳定使用 9600 baud 的限制在本次 USB-UART 链路上未出现。
- 已实际发送 `REQUEST_STATUS (0x86)`、`CALIBRATE (0x80)` 和 `STOP (0x83)`；三种命令均返回 `COMMAND_ACK`，`result=0`，请求序号回显正确。
- 两轮共解析 1,094 个连续下行包；CRC 错误 0、Sequence 丢包 0、重复包 0、`ERROR` 包 0。
- 第二轮收到 652 个 `RAW_BLOCK` 和 1 个 `CALIBRATION_RESULT`；原始块 `first_sample` 从 0 连续到 3906，相邻块严格递增 6；停止状态包显示 `baseline_valid=1`、`dma_block_overruns=0`、`tx_queue_overflows=0`。
- 裸板 ADC 引脚悬空，因此六个 Rank 的数值仅用于验证字段长度、字节序和连续性，不能作为传感器物理数据。
- 首次实测时 ADC kernel 为 5 MHz，1.301284 s 内仅处理约 3906 帧（约 3002 frames/s），表现为稳定隔次接受 6000 Hz TIM2 触发。
- 用户在 CubeMX 中把 ADC kernel 提高到 10 MHz、保持 TIM2 PSC=0/ARR=44999 和六 Rank 64.5 cycles 后重新烧录。复测 1.301482 s 内处理约 7830 帧，恢复到约 6000 frames/s；因此 TIM2 配置无误，5 MHz ADC 配置在实机上不足以可靠完成六 Rank 序列。
- 10 MHz 复测共解析 1314 个连续下行包，其中 1306 个 `RAW_BLOCK`、1 个 `CALIBRATION_RESULT`；CRC 错误 0、Sequence 丢包/重复 0、`ERROR` 包 0、DMA overrun 0、TX overflow 0，1,500,000 baud 可稳定承载完整 6000 frames/s 原始流。

## 2026-07-20 MATLAB 实机 GUI 修复

- 复现“点击开始后曲线不动”：MATLAB R2026a 不支持代码中的 `computer('endian')` 调用，SET_CONFIG 在 `packF32()` 中直接报错，因此 CALIBRATE/START 实际没有发出；`readF32()` 也受同一问题影响。
- 已改为通过 `computer` 的第三返回值判断端序，SET_CONFIG、校准结果和运动结果的浮点编解码恢复正常。
- 将最小包字节回调改为 50 ms 定时批量读取；同一批 RAW_BLOCK 预分配并一次追加，避免约 1000 callbacks/s 和逐包扩容阻塞 UI。
- 滚动绘图每通道最多抽取约 2000 点，内存中保留至少 30 s 或用户设定窗口（最高 120 s），超过 110% 时分块裁剪。
- “开始实验”现在检查 `baseline_valid` 和固件状态；无有效基线时明确提示先校准，IDLE 且基线有效时自动发送 CLEAR 后 START，COMPLETE 时自动 ARM 后 START。
- 真实串口 GUI 自动点击复测通过：校准阶段收到 9426 行原始数据；开始后 0.40 s 收到 2862 行，绘制约 1432 点/通道，六路极差均非零；校准、开始、停止 ACK 成功，CRC/Sequence/DMA/UART 诊断均为 0。
- 2026-07-24 复现 GUI 默认误选 `/dev/tty.debug-console`：界面显示“已连接”，但命令没有发送到 USB-UART。端口刷新逻辑已改为优先 `/dev/cu.usbserial-*`，并禁止连接 `debug-console`/Bluetooth；当日 CH340 (`VID 0x1A86 / PID 0x7523`) 的 AppleUSBCHCOM 驱动随后出现端口可枚举但 MATLAB 无法打开的问题，需要物理拔插 USB-UART 复位驱动后再测。
- CH340 重新物理插拔后恢复为 `/dev/cu.usbserial-120`。以 1,500,000 baud 实际发送 REQUEST_STATUS、CALIBRATE、STOP 成功：1.300634 s 内收到 1306 个 RAW_BLOCK、1 个 CALIBRATION_RESULT，共 1314 个连续包；基线有效，CRC/丢包/重复/ERROR/DMA overrun/TX overflow 均为 0，说明校准固件和硬件链路正常。

## 2026-07-24 首次带磁铁实验数据诊断

- 从 MATLAB GUI 保存了当前采集快照 `Matlab/capture_20260724_1026.mat`。共保存 49,542 帧，时间范围为 4.926000–13.182833 s；六路 ADC 和基线修正数据均正常。
- 三组磁铁信号清晰可见，主要峰值约在 9.11 s、10.04 s、10.92 s；三对融合信号的峰值分别约为 3376、3123、2158 count，说明 ADC、六路通道、基线修正和磁铁响应都已工作。
- 本轮校准得到的六通道阈值依次约为 285、228、355、205、183、225 count；对应三站融合阈值仅约为 257、280、204 count。
- 磁铁到达前，三对融合信号的环境波动/漂移已经分别达到约 609、841、340 count，显著高于当前阈值。按固件现有状态机回放数据时，噪声在保存区间开始后的约 63 ms 内就依次满足了三站判定，因此固件会过早进入 `COMPLETE`，后续 9–11 s 的真实磁铁峰值不会再参与运动学计算。
- 当前 MAT 快照中的固件状态为 `COMPLETE`，但 `sensorEvents` 为空、`motion.stationCount=0`，同时 MATLAB 解析器累计记录 1 次 CRC 错误和 60 个 Sequence 缺口；因此本次关键 `SENSOR_EVENT/MOTION_RESULT` 也没有留在上位机，下面七幅结果图保持为空。
- 用本次数据离线验证：把最小触发阈值提高到约 1000 count 后，可把三次真实事件识别在约 9.02 s、9.94 s、10.83 s，并保留约 2.2 倍以上的最弱信号裕量。但当前总事件超时只有 30,000 帧，即 5 s；本轮人工操作第三站约在开始后 5.9 s，仍会被提前超时。
- 下一步建议（尚未修改固件）：GUI 的最小阈值先改为 1000 count，并在该数值下重新做基线校准；把固件事件总超时从 5 s 放宽到至少 10 s，人工放置场景建议 30 s；同时增加 `COMPLETE` 状态下重发最近一次 `MOTION_RESULT` 的机制，避免单个结果包丢失后只能重新实验。

## 2026-07-24 第二轮带磁铁实验与修复

- 第二轮快照为 `Matlab/capture_20260724_1038.mat`。六通道校准阈值均为 1000 count，证明 GUI 参数和重新校准已经生效；本轮解析器 CRC/Sequence 计数相对上一轮没有新增，DMA overrun 和发送队列 overflow 仍为 0。
- 本轮主机保存数据从 3.080000 s 开始，原 5 s 总事件超时对应约 8.080000 s；真实三站磁铁峰值分别约在 13.23、14.21、15.11 s，均发生在固件已经超时进入 `COMPLETE` 之后。因此“仍只有原始/修正曲线”不是阈值失败，而是人工操作等待时间超过固件总超时。
- 已在非 CubeMX 文件 `Core/Src/exp1_eddy_current.c` 中把默认总事件超时由 30,000 帧（5 s）改为 180,000 帧（30 s）。
- `REQUEST_STATUS` 在 `result_ready` 时现在会重发最新 `MOTION_RESULT`；MATLAB 在收到 `COMPLETE` 但本地尚无运动结果时会自动补发一次 `REQUEST_STATUS`，若自动恢复仍失败才提示手动重试。
- 以上固件改动需要重新编译和烧录，不需要修改 CubeMX 配置或任何 CubeMX 生成文件。
- 修复后 Debug/Release ARM GCC 构建通过，烧录前配置检查仍确认 ADC 10 MHz、TIM2 6000 Hz、USART1 1,500,000 baud 和 D1 Cacheable DMA 缓冲区正确；主机测试新增并通过“完成态 REQUEST_STATUS 重发 MOTION_RESULT”用例，MATLAB checkcode 为 0 且内置协议自检通过。

## 2026-07-24 第三轮带磁铁实验结果

- 第三轮快照为 `Matlab/capture_20260724_third.mat`。新固件和结果重发机制均已生效：固件状态为 `COMPLETE`，MATLAB 已收到完整 `MOTION_RESULT`。
- 三个测量站全部有效：位置为 0、0.2、0.4 m，事件时间为 2.8483、3.8245、4.7994 s，`eventValid=[1,1,1]`、原因均为 0。
- 两段速度为 0.2049、0.2052 m/s；单个内部加速度估计约为 0.000284 m/s²，电磁阻力估算约 0.4903 N，功率估算约 0.1005 W，区间能量平衡耗散约 0.0981 J。
- MATLAB 九幅图中后七幅均已有数据；三对模式按设计只能显示 3 个位移点、2 个速度点，以及 1 个加速度/力/功率点，不能形成高密度连续曲线。
- 本轮 MATLAB 解析器 CRC、长度、版本和 Sequence 丢包均为 0，固件 DMA overrun 与 TX queue overflow 均为 0，通信链路无异常。
- 根据用户提出的连续轨迹需求，MATLAB 曾使用“三站 PCHIP + 两端恒速外推”生成 0.5 m 全管曲线；该版本随后被下文的线性阻尼物理模型替代。
- GUI 保留原始离散测量点，连续线始终明确标为模型估算，不把补间结果伪装成新增测量。
- 科学边界：49E 只保证输出对磁感应强度近似线性，不能未经标定直接把 ADC 幅值线性换算为轴向位置。下一阶段若要利用每个采样点的模拟幅值修正轨迹，需要获得三对模块的实测空间响应 `B(z)`；传感器影响区之间仍由运动模型补间。

## 2026-07-24 第四轮带磁铁实验与空白结果图诊断

- 空白时保存的原始快照为 `Matlab/capture_20260724_fourth.mat`。六路修正信号范围分别约为 `[-2116,3155]`、`[-1731,4333]`、`[-1289,1339]`、`[-1596,2747]`、`[-922,687]`、`[-1229,1727]` count，证明磁铁已被六路 ADC 明显采到。
- 快照中 STM32 已处于 `COMPLETE`，累计处理 201,210 帧，基线有效；CRC、长度、版本、Sequence 丢包、DMA overrun 和 UART TX overflow 全部为 0。但主机的 `motion.stationCount=0`，说明空白原因仅是该 GUI 实例尚未取得 `MOTION_RESULT`，不是采样或通信质量问题。
- 点击一次“请求状态”后固件立即重发结果，后七幅图全部出现。结果快照为 `Matlab/capture_20260724_fourth_after_request.mat`：三站位置 0、0.2、0.4 m，事件时间 5.1655、5.8680、6.9160 s，三个事件全部有效；两段速度 0.2847、0.1908 m/s，加速度约 -0.1072 m/s²，阻力约 0.4957 N，功率约 0.1179 W。
- MATLAB 端现已把上述手动恢复改为自动恢复：首次看到 `COMPLETE` 且本地无运动结果时自动发送一次 `REQUEST_STATUS`；新实验、清空、校准或重新连接时复位恢复状态。无需修改或重新烧录 STM32。
- 本轮当时使用“PCHIP 锚点内插 + 两端恒定端点速度外推”避免全局二次模型提前停止；该临时方案已被下节记录的线性阻尼模型替代。

## 2026-07-24 参考曲线核对与释放初段修正

- 用户提供的参考速度、加速度和电磁阻力曲线符合线性阻尼方程 `m dv/dt = mg - bv`：`v=v_T(1-exp(-t/τ))`、`a=g exp(-t/τ)`、`F_em=mg(1-exp(-t/τ))`，其中 `τ=v_T/g`。
- MATLAB 连续轨迹已改为该物理模型。新增“管顶到首站 (m)”参数（默认 0.08 m），利用已知首站距离向前推算传感器测不到的释放初段；模型从管顶 `z=0、v=0、a=g、F_em=0` 开始并覆盖到 0.5 m 管尾。
- 终端速度不照抄参考图，而是由三个有效站位和通过时刻共同拟合；释放时刻作为共同时间偏移同时求得。参考图约 0.78 N 的平台值也不照抄，GUI 使用用户输入质量计算 `mg`，50 g 时约为 0.4903 N。
- 离散位移点现在显示为相对管顶的绝对位置；机械能和耗散能另生成以释放点为零点的离散值，以便与全管模型使用同一能量零点。原固件站间结果仍保留在 MAT/CSV 数据中。
- 该连续曲线仍依赖“阻力与速度成正比、静止释放、无接触摩擦、忽略空气阻力”的假设。若实测事件不能由该模型良好解释，应优先检查站位、首站距离和触碰情况，而不是把曲线当作直接测量。
