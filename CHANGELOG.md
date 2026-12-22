# 变更记录

## Unreleased

### 调整

- 按 [REQ-0004](docs/req/REQ-0004.md) 和 [DES-0004](docs/design/DES-0004.md) 统一源码、测试及产物布局。下游头文件前缀改为 `univision/common/`，发布入口改为 `bin/univision`。构建和运行待验证。

### 新增

- 独立日志目标、配置及统计接口，参见 [REQ-0002](docs/req/REQ-0002.md) 和 [DES-0002](docs/design/DES-0002.md)。
- 统一故障记录接口与[故障码表](docs/wiki/fault_codes.md)，覆盖完整示例的配置、日志初始化、目录降级和关闭后统计，参见 [REQ-0003](docs/req/REQ-0003.md) 和 [DES-0003](docs/design/DES-0003.md)。两项均待构建与运行验证。

- 2026-12-22 归档 UniVision [实施计划原文](docs/req/sources/original-plan.md)、[REQ-0001 总体需求](docs/req/REQ-0001.md)和 [DES-0001 设计提案](docs/design/DES-0001.md)。
- 建立[文档索引](docs/README.md)、[开发路线图](docs/roadmap.md)、[任务清单](TODO.md)及[候选依赖与 Docker 环境清单](docs/dependencies/README.md)。
