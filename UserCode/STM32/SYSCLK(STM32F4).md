# STM32F4 时钟系统与定时机制核心笔记

> **整理说明**：本笔记基于你的手写笔记进行了结构化整理与公式规范化，并补充了 STM32F4 实战开发与面试中的高频遗漏点（如定时器 2 倍频规律、Flash 等待周期、SysTick 中断抢占等）。

---

## 一、 STM32F4 四大时钟源与 PLL 锁相环

### 1. 四大基础时钟源
* **LSI（内置低速时钟）**：内部 RC 振荡器，频率约 $32\text{ kHz}$。精度较差、受温度影响大，但成本低，主要用于**独立看门狗（IWDG）**和备用 **RTC**。
* **LSE（外置低速时钟）**：外接晶振，标准频率为 $32.768\text{ kHz}$（因为 $2^{15} = 32768$，刚好 15 次二分频得到精确的 $1\text{ Hz}$）。精度极高、功耗极低，专用于 **RTC 实时时钟**。
* **HSE（外置高速时钟）**：外接晶振（常见 $8\text{ MHz}$，范围 $4 \sim 26\text{ MHz}$）。作为 **PLL 锁相环**的输入源，倍频后得到 $168\text{ MHz}$ 系统主频，是 `SYSCLK` 的主要高精度来源。
* **HSI（内置高速时钟）**：内部 RC 振荡器，频率 $16\text{ MHz}$。系统上电启动时的默认时钟，精度不如外部晶振，通常在 **HSE 失效时作为备用时钟**。

### 2. HSE $\rightarrow$ PLL 倍频流程（以 $8\text{ MHz}$ 晶振为例）
为了得到 $168\text{ MHz}$ 系统主频及 $48\text{ MHz}$ 外设时钟，PLL 内部经过先分频、再倍频、最后分频的过程（各项参数范围限制需查阅芯片数据手册）：

$$\text{HSE } (8\text{ MHz}) \xrightarrow{\div \text{PLLM } (8)} 1\text{ MHz (VCO 输入)} \xrightarrow{\times \text{PLLN } (336)} 336\text{ MHz (VCO 输出)}$$

VCO 输出后分两路输出：
1. **主系统时钟**：$336\text{ MHz} \xrightarrow{\div \text{PLLP } (2)} \mathbf{SYSCLK = 168\text{ MHz}}$
2. **专用外设时钟**：$336\text{ MHz} \xrightarrow{\div \text{PLLQ } (7)} \mathbf{48\text{ MHz}}$（专供 **USB OTG FS、SDIO、RNG 随机数生成器**使用）

### 3. 总线时钟分配（AHB / APB1 / APB2）
> **核心概念区分**：**AHB 是总线，HCLK 才是时钟**。$\text{SYSCLK}$ 经过 AHB 预分频器后得到 $\text{HCLK}$（即内核时钟，默认 1 分频，所以 $\text{HCLK} = 168\text{ MHz}$）。

* **AHB 总线（最高 $168\text{ MHz}$）**：挂载高速核心外设，如 **DMA、SRAM、FSMC、CPU 访问内存、GPIO**（注意：F4 系列的 GPIO 挂载在 AHB1 总线上，速度极快）。
* **APB1 总线（低速外设总线，最高 $42\text{ MHz}$）**：挂载低速外设，如 **USART2~5、I2C、SPI2/3、基本/通用定时器 TIM2~7**。
* **APB2 总线（高速外设总线，最高 $84\text{ MHz}$）**：挂载高速外设，如 **USART1/6、SPI1、高级定时器 TIM1/8、ADC**。

---

## 二、 SysTick 系统定时器与 `HAL_Delay` 原理

### 1. SysTick 硬件特性
* **本质**：Cortex-M4 内核自带的 **24 位向下递减计数器**，带有自动重装载值寄存器（LOAD），计数到 0 时触发中断，一般开机即开启计时。
* **时钟源**：直接来源于内核时钟 $\text{HCLK}$（或 $\text{HCLK}/8$）。

### 2. `HAL_Delay()` 阻塞延时原理
1. **时钟配置**：$\text{HCLK} \rightarrow \text{预分频} \rightarrow \text{SysTick}$，配置为每 **$1\text{ ms}$** 产生一次 SysTick 中断。
2. **全局计数**：每次进入 SysTick 中断服务函数，全局变量 `uwTick` 自动加 1（`uwTick++`）。
3. **非溢出差值比较**：`HAL_GetTick()` 用于读取当前的 `uwTick` 值。`HAL_Delay(Delay)` 内部通过以下循环实现延时：
   ```c
   uint32_t tickstart = HAL_GetTick(); // 记录起始时间
   while ((HAL_GetTick() - tickstart) < Delay) {
       // 利用无符号整型减法特性，即使 uwTick 发生 32 位溢出也能正确计算差值
   }
   ```

---

## 三、 RTC（实时时钟）

* **本质**：一个独立的 **32 位掉电可继续运行（依靠 VBAT 纽扣电池）的计数器**。
* **分频原理**：
  $$\text{LSE } (32.768\text{ kHz}) \xrightarrow{\text{异步预分频 } (128) \times \text{同步预分频 } (256) = 32768} 1\text{ Hz (1秒脉冲)}$$
* **影子寄存器（Shadow Registers）机制**：
  * 内部日历计数器每秒更新一次（时间、日期）。
  * 硬件每隔一段时间将真实计数器的数据同步拷贝到**影子寄存器**中，MCU 读取时间时实际读的是影子寄存器。
  * **核心作用**：防止 MCU 在读取时间的瞬间，刚好遇到秒进位（例如从 `23:59:59` 跳变到 `00:00:00`），导致读出 `23:00:00` 这种撕裂的错误数据。

---

## 四、 DWT 内核组件与微秒（$\mu\text{s}$）级延时

### 1. DWT 简介
* **DWT（Data Watchpoint and Trace）** 与 ITM、FPB 同属于 Cortex-M4 内核的调试组件，时钟直接来源于内核时钟（$\text{HCLK} / \text{AHB}$ 时钟）。
* 内部包含一个 32 位向上计数的周期计数器 **`DWT->CYCCNT`**，每经过 $\frac{1}{\text{HCLK}}$ 秒自动加 1（在 $168\text{ MHz}$ 主频下，精度高达约 $5.95\text{ ns}$）。

### 2. 微秒级延时实现原理
* **前提条件**：必须在 `main()` 函数初始化阶段手动开启 TRCENA 和 `DWT->CYCCNT` 使能位。
* **计算公式**：全局变量 `SystemCoreClock` 保存着当前的 $\text{HCLK}$ 频率值（如 `168000000`）。若延时 `us` 微秒，需要经过的时钟周期数为：
  $$\text{cycles} = \text{us} \times \frac{\text{SystemCoreClock}}{1000000\text{U}}$$
* **代码逻辑**：
  ```c
  uint32_t old_CYCCNT = DWT->CYCCNT;
  uint32_t cycles = us * (SystemCoreClock / 1000000U);
  while ((DWT->CYCCNT - old_CYCCNT) < cycles); // 无符号减法自动处理 32 位溢出
  ```

---

## 五、 看门狗（Watchdog）

看门狗本质是一个递减计数器，用于在程序跑飞或死循环时强制复位芯片。

| 对比维度 | 独立看门狗（IWDG） | 窗口看门狗（WWDG） |
| :--- | :--- | :--- |
| **挂载时钟** | **LSI**（内部低速时钟，约 $32\text{ kHz}$） | **APB1** 总线时钟（如 $42\text{ MHz}$） |
| **独立性** | **完全独立**于主时钟，哪怕主晶振损坏，IWDG 依然能工作 | 依赖 APB1 时钟，主时钟停振则失效 |
| **喂狗时机** | 只要在计数器减到 `0` **之前**的任意时刻喂狗即可 | 必须在设定的**时间窗口内**喂狗（**太早喂或太晚喂都会触发复位**） |
| **中断能力** | 无中断，超时直接硬件复位 | 具备**提前唤醒中断（EWI）**，可在复位前瞬间保存关键数据 |

* **硬件看门狗 vs 软件看门狗**：
  * **硬件看门狗**：内部独立硬件计数器运行，完全不依赖 CPU 干预，只要不喂狗必定复位。
  * **软件看门狗**：靠定时器中断里跑代码计数来实现监控。一旦系统发生总中断关闭或高优先级中断死循环，软件看门狗也会跟着一起卡死失效。

---

## 六、 笔记缺漏补充（实战与面试必考）

你的原笔记已经覆盖了 85% 的核心内容，建议把以下 **4 个关键盲区** 补充进你的知识体系：

### 1. 定时器的“自动 2 倍频”机制（极易算错定时时间！）
* **规律**：在 STM32F4 中，当 APB1 或 APB2 的预分频系数 **$\neq 1$** 时，挂载在该总线上的**定时器时钟频率会自动乘以 2**。
* **实例**：SYSCLK 为 $168\text{ MHz}$ 时，APB1 预分频通常设为 `4`，所以 APB1 总线外设（如 I2C、UART）时钟为 $42\text{ MHz}$；但 **TIM2~TIM7 的实际输入时钟却是 $42 \times 2 = 84\text{ MHz}$**！计算定时器 `PSC` 和 `ARR` 时千万别按 $42\text{ MHz}$ 算。

### 2. Flash 等待周期（Flash Latency）
* CPU 跑在 $168\text{ MHz}$，但内部 Flash 存储器的读取速度跟不上这么高的频率。
* **实战要求**：在将主频提升到 $168\text{ MHz}$ **之前**，必须配置 Flash 访问控制寄存器（`FLASH_ACR`），插入 **5 个等待周期（5 WS）** 并开启预取指缓存；否则 CPU 读指令会出错，导致程序直接 HardFault 死机。

### 3. 时钟安全系统（CSS - Clock Security System）
* 开启 CSS 后，硬件会实时监控外部高速晶振 **HSE**。
* 一旦外部晶振因为受潮、虚焊或电磁干扰停振，CSS 会立刻自动将系统时钟切换回内部的 **HSI（$16\text{ MHz}$）**，并触发一个不可屏蔽中断（NMI），让程序有机会进行降频运行或报错处理，避免整机直接瘫痪。

### 4. `HAL_Delay()` 在中断中调用死锁的坑
* 在 HAL 库中，SysTick 中断的默认优先级通常被配置为最低（如 `15`）。
* **致命错误**：如果你在**外部中断（EXTI）或串口中断**里调用 `HAL_Delay()`，由于外部中断优先级高于 SysTick，SysTick 中断会被抢占而无法进入，`uwTick` 永远不会增加，`while` 循环将变成**永久死循环**！
* **解决方案**：中断服务函数中严禁使用 `HAL_Delay()`；如果实在需要微秒级短暂延时，必须使用不依赖中断的 **DWT 延时**。