# GD32F503-ThreadX-CMake

GD32F503VET6 + ThreadX 的嵌入式 CMake 工程。

## 工具

- 构建：CMake、Ninja、Arm GNU Toolchain（`arm-none-eabi-gcc`）
- 烧录/仿真：pyOCD / J-Link
- 编辑器：VS Code（CMake Tools、clangd、Cortex-Debug）

## 构建

根目录 [`CMakePresets.json`](CMakePresets.json) 提供 `debug` / `release` 两个 preset，并配置了二进制输出目录（`build/<preset>/output/`）。

```sh
cmake --preset debug
cmake --build --preset debug
```

## 调试与下载

- [`launch.json`](.vscode/launch.json)：Cortex-Debug 仿真入口（J-Link / DAPLink）
- [`tasks.json`](.vscode/tasks.json)：CMake 配置、编译、下载
- [`pyocd.yaml`](pyocd.yaml)：工程根 pyOCD 配置，可在仓库根手动烧录，例如  
  `pyocd load -e sector build/debug/output/bringup_GD32F503.hex`

## 目录要点

- `config/board.cmake`：芯片宏、主频、节拍、启动与链接脚本
- `cmake/`：toolchain , 通用构建选项
- `platform/`：CMSIS、SPL、lzport、board
- `middleware/`：中间件
- `src/modules/`：扁平模块库（led / imu / power / console / …）
- `src/app/`：应用入口，固件链接

