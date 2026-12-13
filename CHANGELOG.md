# Changelog

## V2（当前）

通用 CMake 构建 / 调试工程框架，不再依赖 mcuenv。

### 已实现

- **工程框架**
  - `CMakePresets.json` + 工程内 toolchain（`cmake/`）
  - VS Code：CMake Tools / clangd / Cortex-Debug；`tasks.json` 配置、编译、下载
  - `platform/`（CMSIS、SPL、lzport、board）与 `src/modules/` 扁平模块库，应用按需链接
- **基础中间件**

  | 模块 | 说明 |
  |------|------|
  | `threadx` | Azure RTOS ThreadX 内核|
  | `enor` | EasyNOR，NOR Flash 抽象层 |
  | `ekv` | EasyKV，键值库，支持 RAM / NOR Flash 存储后端 |

---

## V1（不再维护）

基于 **mcuenv** 的 GD32F503 + ThreadX 最小工程与早期板级 bring-up（USART 控制台、LED、LZPort、IMU、BQ25756 等）。

该路线已废弃，请使用 **V2**。
