# 嵌入式 CMake 核心与主流平台写法笔记

## 一、底层本质：两层架构思维

无论面对多少种芯片，嵌入式 CMake 的构建逻辑都只有**两层**：

1. **通用核心层（占 80%）**：CMake 原生语法（目标管理、添加源码、指定头文件路径、添加宏、链接库）。所有平台底层均基于此。
2. **硬件与框架层（占 20%）**：
   * **工具链文件（`toolchain.cmake`）**：规定交叉编译器（如 `arm-none-eabi-gcc`）、CPU 内核指令集（如 `-mcpu=cortex-m3`）及链接脚本（`.ld`）。由官方或 CubeMX 自动生成，无需从零手写。
   * **厂商框架封装**：部分大型 SDK（如乐鑫 ESP-IDF）在原生 CMake 上封装了专属宏函数，用于自动管理庞大组件库。

---

## 二、原生 CMake 通用核心指令（适用于 STM32、Linux/龙芯应用、纯 C 库）

原生 CMake 一切围绕**构建目标（Target）**展开：先创建目标，再像拼积木一样往里追加属性。

| 核心指令 | 作用 | 类比 Keil / GCC 概念 |
| :--- | :--- | :--- |
| `add_executable(目标名)` | 创建最终生成的可执行固件目标（`.elf`） | 创建工程 Target |
| `add_library(库名 STATIC ...)` | 将子模块编译为静态库（`.a`） | 生成 `.lib` 库文件 |
| `target_sources(目标 PRIVATE ...)` | 为目标添加需要编译的 **`.c` 源文件** | Keil 工程树添加 `.c` |
| `target_include_directories(目标 PRIVATE ...)` | 为目标添加 **`.h` 头文件搜索目录** | Keil 魔术棒 `Include Paths`（GCC `-I`） |
| `target_compile_definitions(目标 PRIVATE ...)` | 为目标添加**全局预处理宏** | Keil 魔术棒 `Define`（GCC `-D`） |
| `add_subdirectory(子目录)` | 引入包含独立 `CMakeLists.txt` 的子文件夹 | 引入子工程 |
| `target_link_libraries(目标 库名)` | 将静态库或底层驱动库链接到主目标 | 链接库文件 |

### 关键作用域关键字：`PRIVATE` vs `PUBLIC`
* **`PRIVATE`**：仅当前目标自己编译时生效（主程序 `add_executable` 添加路径时通常用 `PRIVATE`）。
* **`PUBLIC`**：不仅当前目标自己用，**任何链接了该库的其他目标也会自动继承**该头文件路径或宏定义（封装子模块 `add_library` 时常用）。

---

## 三、STM32 (STM32CubeMX) 实战写法

STM32CubeMX 采用**“总管 + 底层驱动库”**分离结构。重新生成代码时，CubeMX 只会更新 `cmake/stm32cubemx/`，**不会覆盖**根目录 `CMakeLists.txt` 中的用户修改。

### 1. 工程结构
```text
STM32_Project/
├── CMakeLists.txt              # 【总管】主要修改此文件（填加用户源码与头文件路径）
├── cmake/
│   ├── gcc-arm-none-eabi.cmake # 【工具链】自动生成，指定交叉编译器与芯片架构
│   └── stm32cubemx/
│       └── CMakeLists.txt      # 【底层库】自动生成，管理 HAL 库与启动文件（勿手动改）
├── Core/                       # main.c 与外设初始化代码
├── Drivers/                    # HAL 库与 CMSIS
└── Hardware/ / FreeRTOS/       # 用户自建模块或手动移植的第三方库
```

### 2. 根目录 `CMakeLists.txt` 核心填空区
```cmake
cmake_minimum_required(VERSION 3.22)
set(CMAKE_C_STANDARD 11)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON) # 生成编译数据库，供 IDE 代码跳转索引

set(CMAKE_PROJECT_NAME P4_RTOS)
project(${CMAKE_PROJECT_NAME})
enable_language(C ASM)                # 必须开启 ASM，否则启动文件 startup_xxx.s 无法编译

add_executable(${CMAKE_PROJECT_NAME})

# 1. 引入并链接 CubeMX 自动生成的底层驱动库（保持默认）
add_subdirectory(cmake/stm32cubemx)
target_link_libraries(${CMAKE_PROJECT_NAME} stm32cubemx)

# 2. 【核心填空区 1】添加用户 .c 源文件（不放 .h 文件）
target_sources(${CMAKE_PROJECT_NAME} PRIVATE
    FreeRTOS/src/tasks.c
    FreeRTOS/src/list.c
    FreeRTOS/src/queue.c
    FreeRTOS/portable/GCC/ARM_CM3/port.c
    FreeRTOS/portable/MemMang/heap_4.c
    Hardware/oled.c
)

# 3. 【核心填空区 2】添加用户 .h 头文件所在文件夹路径
target_include_directories(${CMAKE_PROJECT_NAME} PRIVATE
    FreeRTOS/include
    FreeRTOS/portable/GCC/ARM_CM3
    Hardware
)

# 4. 【按需】添加全局宏定义
target_compile_definitions(${CMAKE_PROJECT_NAME} PRIVATE
    DEBUG_ENABLE=1
)
```

### 3. STM32 常用高频技巧
* **开启 `printf` 浮点数打印**（解决串口打印浮点显示异常）：
  ```cmake
  target_link_options(${CMAKE_PROJECT_NAME} PRIVATE -u _printf_float)
  ```
* **编译后自动生成 `.hex` 和 `.bin` 文件**：
  ```cmake
  add_custom_command(TARGET ${CMAKE_PROJECT_NAME} POST_BUILD
      COMMAND ${CMAKE_OBJCOPY} -O ihex $<TARGET_FILE:${CMAKE_PROJECT_NAME}> ${CMAKE_PROJECT_NAME}.hex
      COMMAND ${CMAKE_OBJCOPY} -O binary $<TARGET_FILE:${CMAKE_PROJECT_NAME}> ${CMAKE_PROJECT_NAME}.bin
  )
  ```
* **批量扫描文件夹下所有 `.c` 文件**（新增文件后需在 IDE 执行 `Reload CMake Project`）：
  ```cmake
  file(GLOB HARDWARE_SRCS "Hardware/*.c")
  target_sources(${CMAKE_PROJECT_NAME} PRIVATE ${HARDWARE_SRCS})
  ```

---

## 四、ESP32 (ESP-IDF) 实战写法

ESP-IDF 采用乐鑫封装的**“两级组件化构建系统”**，自动接管交叉编译工具链和底层 FreeRTOS/外设库。

### 1. 根目录 `CMakeLists.txt`（固定模板）
```cmake
cmake_minimum_required(VERSION 3.16)
# 必须在 project() 之前引入，否则会误用本机电脑编译器
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(my_project)
```
> **避坑**：不要保留极简模板中的 `set(COMPONENTS main)`，否则会屏蔽官方驱动组件，导致每次 `#include` 都要手动写一长串 `REQUIRES`。

### 2. 组件级 `main/CMakeLists.txt`（核心填空区）
```cmake
idf_component_register(
    # 1. 要编译的 .c 源文件（或使用 SRC_DIRS "." "sensor" 自动扫描）
    SRCS
        "main.c"
        "sensor/mpu6050.c"

    # 2. 公开头文件目录
    INCLUDE_DIRS
        "."
        "sensor"

    # 3. 依赖的其他组件（main 组件默认拥有特权可省略，但 components/ 下的自定义组件必须显式填写）
    REQUIRES
        driver
        nvs_flash
)

# 若需在 ESP-IDF 中添加原生编译宏或屏蔽警告，目标变量名固定写 ${COMPONENT_LIB}
target_compile_definitions(${COMPONENT_LIB} PRIVATE USE_V2=1)
target_compile_options(${COMPONENT_LIB} PRIVATE -Wno-unused-variable)
```

---

## 五、两大平台核心差异速查表

| 对比维度 | STM32 (CubeMX 原生 CMake) | ESP32 (ESP-IDF 封装 CMake) |
| :--- | :--- | :--- |
| **驱动与系统来源** | 手动移植或由 CubeMX 生成源码后手动/半自动添加 | 内置在 `$ENV{IDF_PATH}` 官方组件库中，自动按需链接 |
| **工程入口结构** | 根目录 `CMakeLists.txt` 统管全局 + `cmake/stm32cubemx` 子目录 | 根目录 `CMakeLists.txt`（仅声明工程） + `main/CMakeLists.txt`（注册源码） |
| **添加源码指令** | `target_sources(${CMAKE_PROJECT_NAME} PRIVATE ...)` | `idf_component_register(SRCS ...)` |
| **添加头文件指令** | `target_include_directories(${CMAKE_PROJECT_NAME} PRIVATE ...)` | `idf_component_register(INCLUDE_DIRS ...)` |
| **添加宏/编译器选项** | 针对 `${CMAKE_PROJECT_NAME}` 调用 `target_compile_xxx` | 在注册函数下方针对 `${COMPONENT_LIB}` 调用 `target_compile_xxx` |
| **重载配置操作** | CLion 右键 `CMakeLists.txt` $\rightarrow$ `Reload CMake Project` | 终端执行 `idf.py reconfigure` 或 VS Code 点击重新配置 |