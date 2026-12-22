# UniVision 故障码速查

[需求](../req/REQ-0003.md) · [设计](../design/DES-0003.md) · 2026-12-22 初版，运行行为待验证。

## 编码

在 `uniice::vision::core::fault_codes` 中，32 位无符号码由高到低依次为项目 8 位、子模块 8 位、故障编号 16 位。当前 `kProject = 1`、`kSubmodule = 1`。低 16 位为模块号乘 1000 加局部编号（1–999），各模块的 999 表示该模块未知故障。例如 Core 首码为 1001，完整值为 `0x010103E9`。

| 模块号 | 模块 | 模块号 | 模块 |
| --- | --- | --- | --- |
| 1 | Core | 7 | Event |
| 2 | Camera | 8 | Visualization |
| 3 | Image | 9 | Stream |
| 4 | Inference | 10 | Pipeline |
| 5 | Detection | 11 | Ros2 |
| 6 | Tracking | 12 | Runtime |

## Core 登记表

等级映射为 warn → WARN、error → ERROR、failure → ERROR、fault → CRITICAL。下表“示例”列表示完整示例中的接入点，非运行验证结果。

| 低 16 位 | 常量 | 等级 | 示例 |
| --- | --- | --- | --- |
| 1001 | kConfigReadFailed | failure | 读取配置失败 |
| 1002 | kConfigInvalid | failure | 配置无效 |
| 1003 | kLoggingInitFailed | failure | Logger 初始化失败 |
| 1004 | kLogDirectoryUnavailable | warn | 日志目录降级 |
| 1005 | kLogWriteFailed | error | 关闭后 write_errors 非零 |
| 1006 | kLogQueueOverflow | warn | 关闭后 overruns 非零 |
| 1007 | kBufferPoolExhausted | warn | 仅登记 |
| 1008 | kBufferAllocationFailed | failure | 仅登记 |
| 1009 | kQueueOverflow | warn | 仅登记 |
| 1010 | kInvalidFrame | error | 仅登记 |
| 1011 | kInvalidArgument | error | 仅登记 |
| 1012 | kInternalException | failure | 仅登记 |
| 1999 | kUnknownCoreFault | error | 仅登记 |

## 调用与排查

链接 `univision::fault` 或 `univision::core`，包含 `<univision/common/fault/fault_log.h>`。在 `uniice::vision::core` 命名空间中可按以下形式记录。两种宏都可只传故障码或附带格式化上下文。若宿主已定义同名宏，在包含头文件前定义 `UNIVISION_LOG_DISABLE_SHORT_MACROS` 并使用 `UV_LOG_FAULT`。

```cpp
LOG_FAULT(fault_codes::kConfigInvalid);
UV_LOG_FAULT(fault_codes::kLogQueueOverflow, "overruns={}", overruns);
```

初始化前及关闭后检查 stderr，运行中检查 Logger 配置的出口。按完整编号检索，例如 `fault_code=0x010103EE` 对应日志队列溢出。附加字段由调用者脱敏，禁止传入凭据和原始载荷。记录不会创建、更新或清除故障状态。新增码时同步维护常量、等级、接入点和本表。
