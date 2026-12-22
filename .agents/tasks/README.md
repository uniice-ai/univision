# 任务记录与恢复

简单任务用对话即可。跨仓、长周期或需要交接时，获准写入后由 Main 在本目录选未使用的编号（如 TASK-001），仅复制需要的表单，保持原文件名。所有表单中的示例均替换为真实信息，未知写待核实，不保存敏感数据。

| 文件 | 使用时机 |
| --- | --- |
| [task.md](../templates/task.md) | 固定需求、范围与验收 |
| [design.md](../templates/design.md) | 记录设计取舍 |
| [contract.md](../templates/contract.md) | 固定跨边界语义 |
| [assignments.md](../templates/assignments.md) | 分配写集及交接 |
| [status.md](../templates/status.md) | 更新进度与恢复点 |
| [verification.md](../templates/verification.md) | 登记验收证据 |

恢复时先只读核对原需求、最新用户指令、当前授权、分仓版本与未提交差异，再对照最后状态、契约版本、写者存活情况和证据。过期结果标待复核，未确认的写集不重派。重新确认下一步依赖后继续，历史授权记录不能替代当前有效授权。

## 状态与证据分离

```mermaid
stateDiagram-v2
  [*] --> Planned
  Planned --> Assigned
  Assigned --> InProgress
  InProgress --> Reviewing
  Reviewing --> InProgress
  Reviewing --> Verifying
  Verifying --> InProgress
  Verifying --> Completed
  InProgress --> Blocked
  Blocked --> Planned
  InProgress --> Cancelled
```

图示为主路径。任一未完成阶段可阻塞或取消，实际记录使用[状态表](../templates/status.md)中的中文。计划与分派均属待处理，实施为进行中，审查和验证属于待验收。计划期不写状态文件。无独立子任务时跳过分派。阻塞解除先重新核对前置条件，重派时保留旧分派历史。

实施完成可以与运行未执行并存。仅当本次约定的交付物都满足标准时标完成，必需运行证据不足时保持待验收。任务关联 [REQ 与 DES](../standards/documentation.md)，临时记录不替代长期档案。
