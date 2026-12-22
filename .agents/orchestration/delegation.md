# 分派与回收约定

使用[分派单](../templates/assignments.md)逐项核对目标、允许读写路径及权限。一个实例只承担一个角色职责，所有人直接回复 Main。

| 产物 | 默认写入者 | 其他人如何参与 |
| --- | --- | --- |
| 版本源 | Architect | Documenter 核对交接 |
| 业务调用点 | Developer | LogManager 指定字段 |
| 日志模块 | LogManager | Developer 提供语义 |
| 测试和夹具 | Tester | Developer 提供触发条件 |
| docs/ 和 CHANGELOG | Documenter | 其他角色给材料，笔记正文除外 |
| 获派笔记正文 | 已启用的 Noter | Documenter 更新索引 |
| 共享任务状态 | Main | 其他角色只回传 |
| Git 写操作 | 已启用的 GitManager | Main 提供核准范围 |

Main 可在同一角色职责下顺序完成。写集偏离默认归属时在分派中指定唯一写者。仅运行测试的任务也要列明可能修改的缓存、容器和外部环境。
