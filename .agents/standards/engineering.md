# 通用工程规范

按[项目入口](../../AGENTS.md)核对授权和最小修改范围。保持 SOLID、高内聚低耦合，优先组合、复用现有模块和依赖。选择满足当前需求的简单实现，不为假设需求抽象。不随意改第三方源码。避免重复判空、层层兜底、无意义捕获及兼容分支，保留外部输入与安全关键校验。

## 嵌入式视觉与实时 AI

所有开发和审查先确认[生效的编码规范](coding.md)。再按实际数据流核对下列边界，不假定项目采用某个中间件、操作系统或硬件。

| 场景 | 需要说明的工程约束 |
| --- | --- |
| 相机采集与帧处理 | 核对像素格式、行跨度、采集与接收时间、时钟域、缓冲区所有权、复用时机和丢帧策略 |
| AI 推理 | 隔离后端，核对模型版本、张量布局、数据类型、预处理与后处理的一致性 |
| 目标跟踪 | 核对帧序、跟踪 ID 生命周期、跨帧关联、坐标映射、目标丢失及异常帧处理 |
| 智能事件检测 | 明确状态归属、触发与解除条件、时间窗口、去重和乱序处理 |
| 实时性能 | 评估端到端延迟、吞吐量、队列上限、背压、过期帧、内存峰值和拷贝成本 |
| 平台与资源 | 隔离厂商 SDK，核对正常退出和异常路径的线程停止、异步任务完成、图像内存、推理资源和设备句柄释放顺序 |
| 回放与设备 | 记录输入版本、回放时钟和输出目标。涉及控制时核对指令时效与安全约束，缺少依据时不擅自定义失效动作 |

例如将检测框映射回原图时，核对缩放、裁剪和填充的逆变换，并确认推理结果对应的原始帧仍然有效。项目未给阈值时说明缺口，不能编造数值。

## 工程决策入口

始终以代码简洁、面向对象、高内聚低耦合为准。变更前确定验收行为，变更后核对差异、用户改动和证据。所有依赖必须有文档，构建、测试、运行、调试与部署必须使用 Docker。按影响选择正文，跨多项时取并集。

| 触发 | 查阅 |
| --- | --- |
| 类型和职责变化 | [编码](coding.md)、[架构](architecture.md)、[公共接口](api_design.md) |
| 外部输入、启动与关闭 | [配置](configuration.md)、[异常恢复](error_handling.md)、[资源所有权](resource_management.md) |
| 依赖、运行及验收 | [依赖](dependencies.md)、[日志](logging.md)、[测试](testing.md) |
| 需求和版本 | [文档归档](documentation.md)、[版本号](versioning.md)、[Git](git.md) |
| 技术调研与归纳 | [证据要求](research.md)、[笔记边界](note_management.md)、[资料检索](../specialties/technical_research.md) |
| 远程操作或故障 | [SSH](../specialties/ssh.md)、[调试工具](../specialties/diagnostics.md)、[GDB](../specialties/gdb.md) |

## 按任务加载

- 语言及新工程布局用 [C++](../specialties/cpp.md)、[Python](../specialties/python.md)、[目录规范](layout.md)。
- 构建及平台用 [CMake](../specialties/cmake.md)、[Docker](../specialties/docker.md)、[Linux](../specialties/linux.md)、[嵌入式与车端](../specialties/embedded.md)。
- 通信用[网络](../specialties/networking.md)、[Protobuf](../specialties/protobuf.md)、[共享内存](../specialties/shared_memory.md)。
- 高频或多线程用[并发](../specialties/concurrency.md)、[性能](../specialties/performance.md)。专项中的运行建议同样受项目授权限制。
