# STM32 移植 FreeRTOS 全流程与底层运行原理

把整个过程拆成 **“移植时每一步在干什么（搭舞台）”** 和 **“烧录进芯片后怎么一步步跑起来（走流程）”** 两部分来看，就能彻底吃透单核 CPU 实现多任务并发的本质。

## 一、 核心矛盾：单核 CPU 怎么“同时”干多件事？

STM32 只有一个 CPU 核心（单核系列），同一微秒只能执行一条指令。所谓的“多任务并发”，本质上是**极快地轮流使用 CPU**。要实现这种切换，需要解决两个根本问题：

1. **谁来计时、谁来切换？**（需要一个定时心跳，和一个能保存/恢复现场的机制）
2. **怎么和原有的裸机库（HAL 库）和平共处？**（HAL 库原本霸占了所有的定时器和中断资源）

移植的本质不是在写业务代码，而是在**划清界限、分配资源**。

---

## 二、 移植的 5 个步骤及底层作用

### 1. CubeMX 修改 `Timebase Source = TIM4`（分离时基，避免抢闹钟）

* **操作**：在 `SYS` 配置中将 `Timebase Source` 从默认的 `SysTick` 改为 `TIM4`（或其他通用硬件定时器）。
* **原因与冲突点**：
  * HAL 库的 `HAL_Delay()` 和外设超时判断（如 `HAL_UART_Transmit` 里的超时等待）默认依赖 `SysTick` 产生 1ms 中断。
  * FreeRTOS 启动调度器后，会接管 `SysTick` 并把它设为**最低中断优先级（15）**。
  * 如果你在高优先级外设中断（如优先级为 5 的串口中断）里调用了依赖 `SysTick` 的 HAL 函数，由于 `SysTick` 优先级（15）抢不过当前中断（5），秒表 `uwTick` 就会停走，直接导致死循环。
* **作用**：把 HAL 的秒表挪给硬件定时器 `TIM4`（保持较高优先级），把内核自带的 `SysTick` 完整让给 FreeRTOS，两人各用各的表，互不干扰。

### 2. CubeMX 取消勾选 `SVC` / `PendSV` / `SysTick` 生成（交出方向盘）

* **操作**：在 `NVIC -> Code generation` 中，取消勾选 `System service call via SWI instruction (SVC)`、`Pendable request for system service (PendSV)` 和 `Time base: System tick timer (SysTick)`。
* **原因**：Cortex-M 内核这 3 个最核心的系统异常必须交给 FreeRTOS 在 `port.c` 中用**汇编语言**接管，取消自动生成是为了防止和 FreeRTOS 里的同名函数产生重定义（multiple definition）编译报错。
* **3 个中断的分工配合**：
  * **`SVC_Handler`（发令枪）**：只在启动调度器时执行一次，负责把第一个任务从特权级主栈（MSP）送进任务私有进程栈（PSP），正式开启多任务世界。
  * **`SysTick_Handler`（节拍器）**：每 1ms 触发一次，给系统时钟 `xTickCount` 加 1、检查延时链表是否有任务到期。如果需要切换任务，它**不会在里面直接切**，而是向中断控制状态寄存器（ICSR）写一位，把 `PendSV` 挂起。
  * **`PendSV_Handler`（搬运工）**：优先级垫底（15）。即使 `SysTick` 在某个硬件中断（如 DMA、ADC）执行期间触发了，内核也会等所有紧迫的硬件中断处理完毕后，最后才进入 `PendSV` 执行上下文切换——把当前任务的寄存器现场存到它的私有栈里，再把下一个任务的现场恢复到 CPU 寄存器中，保证外设实时性不受拖累。

### 3. 拷贝 `FreeRTOS/` 下的 3 块源码并核对目录结构（拼装内核骨架）

FreeRTOS 的源码结构高度解耦，按职责分成三块拼进工程根目录：

* **`src/` + `include/`**：与芯片无关的纯 C 调度核心（任务管理、双向链表、队列、软件定时器等），不管在 STM32 还是其他芯片上代码完全一致。
* **`portable/GCC/ARM_CM3/`（F407 用 `ARM_CM4F/`）**：硬件架构 + 编译器翻译官。包含对应内核在 GCC 下的汇编代码（`port.c` + `portmacro.h`），实现上述 3 个中断的底层逻辑、任务初始栈构造（F407 还包含硬件浮点寄存器 FPU 的压栈/出栈）。
* **`portable/MemMang/heap_4.c`**：RTOS 专属内存包工头。C 标准库的 `malloc` 在单片机上易产生碎片且线程不安全，`heap_4` 管理一大块静态 RAM 数组作为动态堆；创建任务时找它分配内存，删除任务时回收并自动合并相邻空闲内存块。

#### 标准目录结构核对（以 STM32F103 为例）：

```text
你的工程根目录/
├── Core/
│   ├── Inc/
│   │   └── FreeRTOSConfig.h      (放入对应芯片的配置文件并重命名)
│   └── Src/
├── Drivers/
├── CMakeLists.txt
└── FreeRTOS/
    ├── include/                  (FreeRTOS.h, task.h 等全部头文件)
    ├── src/                      (tasks.c, list.c, queue.c, timers.c, event_groups.c, stream_buffer.c)
    └── portable/
        ├── GCC/
        │   └── ARM_CM3/          (port.c, portmacro.h —— 注意：STM32F407 需换成 ARM_CM4F/)
        └── MemMang/
            └── heap_4.c
```

### 4. 在 `Core/Inc/` 下放入 `FreeRTOSConfig.h`（总控开关与接口映射）

将独立生成的头文件（`FreeRTOSConfig_F103.h` 或 `FreeRTOSConfig_F407.h`）放入 `Core/Inc/` 目录并重命名为 **`FreeRTOSConfig.h`**。其核心作用如下：

* **功能裁剪与参数设定**：设定 CPU 主频、系统心跳频率（1000Hz）、最大优先级数量（32）、动态堆总大小（F103 设 8KB，F407 设 32KB）。
* **中断优先级边界配置（关键避坑）**：
  * 对应 `configMAX_SYSCALL_INTERRUPT_PRIORITY`（在 STM32F1/F4 上通常配成 `5 << 4`，即 `0x50`）。
  * **优先级 `5 ~ 15`（数值大、优先级低）**：受 FreeRTOS 管理，中断服务函数（ISR）里**可以**安全调用 `xQueueSendFromISR` 等带 `FromISR` 后缀的 API，临界区（`taskENTER_CRITICAL`）会屏蔽这些中断。
  * **优先级 `0 ~ 4`（数值小、优先级高）**：完全不受 RTOS 开关中断的影响，响应极快（适合电机控制、紧急保护等硬实时需求），但**绝对不能**在里面调用任何 FreeRTOS API，否则会破坏内核链表导致 HardFault。
* **中断向量表名映射（转接头）**：文件末尾的 3 行 `#define` 负责把 FreeRTOS 内部函数名映射到 STM32 启动文件（`startup_stm32f103xb.s` / `startup_stm32f407xx.s`）中断向量表里的标准名称（`SVC_Handler`、`PendSV_Handler`、`SysTick_Handler`）。

### 5. 配置 `CMakeLists.txt`（告诉编译器怎么编译链接）

* **`target_sources`**：把 FreeRTOS 的 8 个 `.c` 文件（`src/` 下 6 个 + `port.c` + `heap_4.c`）加入编译清单，生成目标文件参与链接。
* **`target_include_directories`**：告诉编译器遇到 `#include "FreeRTOS.h"`、`#include "portmacro.h"` 时去 `FreeRTOS/include` 和 `FreeRTOS/portable/GCC/ARM_CM3`（F407 为 `ARM_CM4F`）目录查找头文件。
* *(工程化建议)*：可使用 `add_library(freertos STATIC ...)` 将 FreeRTOS 封装为独立静态库再链接到主工程，方便跨项目复用。

---

## 三、 烧录进单片机后，代码的完整运行流程

从芯片上电复位到多任务循环运转的完整执行链路如下：

```text
芯片上电 → startup_stm32f103xb.s (Reset_Handler 初始化堆栈/全局变量) → 进入 main()
  │
  ▼
【阶段 1：裸机硬件初始化】（此时 RTOS 还未启动，处于单线程裸机状态）
  ├─ HAL_Init()            → 配置 NVIC 优先级分组 4，启动 TIM4 作为 HAL 时基
  ├─ SystemClock_Config()  → 把主频倍频到 72MHz(F103) / 168MHz(F407)，更新 SystemCoreClock
  ├─ MX_GPIO_Init()        → 初始化 LED、按键等引脚
  └─ MX_USART1_UART_Init() → 初始化串口 1（115200）
  │
  ▼
【阶段 2：建档与伪造现场】xTaskCreate(TestTask, "TestTask", 256, NULL, 2, NULL)
  ├─ 找 heap_4 分配两块 RAM：任务控制块(TCB，员工档案) + 任务私有栈(256×4 = 1024 字节)
  ├─ 在私有栈里伪造一份“初始现场”（把程序入口寄存器 PC 指向 TestTask 函数地址）
  └─ 把这个任务挂进 FreeRTOS 的“就绪链表”排队，此时 TestTask 尚未开始运行
  │
  ▼
【阶段 3：吹哨开工】vTaskStartScheduler()（永不返回，后面的 while(1) 不会执行）
  ├─ 自动创建最低优先级的空闲任务(Idle Task)和软件定时器任务(Timer Task)
  ├─ 把 PendSV 和 SysTick 设为最低中断优先级(15)，启动 SysTick 每 1ms 产生一次中断
  └─ 执行汇编指令 svc 0 ──► 触发 SVC_Handler
                              └─ 弹出最高优先级任务(TestTask)的初始现场，CPU 直接跳进 TestTask()！
  │
  ▼
【阶段 4：多任务循环运转与交接班】
  ├─ TestTask 运行：执行业务代码（如串口打印、翻转 LED）
  ├─ 调用 vTaskDelay(pdMS_TO_TICKS(1000)) 主动交出 CPU：
  │    ├─ 把 TestTask 移出就绪链表，放入“阻塞延时链表”（记录唤醒时间 = 当前Tick + 1000）
  │    └─ 挂起 PendSV ──► 触发 PendSV_Handler 保存 TestTask 寄存器现场，切换到 Idle Task
  ├─ 接下来的 1000ms 内，SysTick_Handler 每 1ms 响一次（Tick 计数 +1）
  └─ 第 1000ms 到达时，SysTick_Handler 发现 TestTask 延时到期：
       └─ 把 TestTask 移回就绪链表，再次挂起 PendSV ──► 恢复 TestTask 现场，从 vTaskDelay 下一行无缝继续！
```

---

## 四、 常见踩坑备忘

1. **任务栈大小单位**：`xTaskCreate` 传入的栈深度单位是 **字（Word，32 位机下为 4 字节）**，而非字节（Byte）。填 `256` 实际分配的是 `256 × 4 = 1024 字节`。若任务内调用了 `printf` 或浮点运算等深层函数，建议开启 `configCHECK_FOR_STACK_OVERFLOW` 检测栈溢出，或用 `uxTaskGetStackHighWaterMark()` 监测剩余最小栈水位。
2. **中断优先级分组**：STM32 使用 FreeRTOS 时，NVIC 优先级分组必须设置为 **Group 4**（即 4 位全为抢占优先级，0 位子优先级，CubeMX 默认已配置）。
3. **F407 移植路径与编译选项匹配**：移植到 STM32F407 时，源码必须拷贝 `portable/GCC/ARM_CM4F/`，且 `CMakeLists.txt` 中必须开启硬件浮点编译选项（`-mfpu=fpv4-sp-d16 -mfloat-abi=hard`），否则编译 `port.c` 里的浮点汇编指令会报错。

---

## 五、 一句话总结核心直觉

* **移植时**：是在给 RTOS **腾位置**（独立时基和 3 个系统异常）、**给资源**（动态内存堆和配置宏）、**建链接**（CMake 编译路径）。
* **运行时**：`xTaskCreate` 负责**“造好工人和工位”**，`SVC` 负责**“吹哨开工”**，`SysTick` 负责**“看表报时”**，`PendSV` 负责**“在后台把 CPU 寄存器现场换给下一个工人”**。