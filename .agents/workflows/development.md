# 功能开发与修复

- 适用范围与触发条件：新增行为或落实已定位的修复。
- 前置条件：明确需求边界、授权和调用者。
- 参与角色：Main、[documenter](../roles/documenter.md)、[architect](../roles/architect.md)、[developer](../roles/developer.md)、[logmanager](../roles/logmanager.md)、[reviewer](../roles/reviewer.md)、[tester](../roles/tester.md)。遵循[公共流程](README.md)。

## 任务拆解与执行步骤

按行推进，上一阶段的产出作为下一阶段输入。未达到退出条件时按下方分支处理。

| 阶段 | 责任方 | 操作与判断 | 退出条件或交接产物 |
| --- | --- | --- | --- |
| 建档 | Main+documenter | 梳理输入、旧行为、目标和排除项，授权后编号 | REQ 与可验证的验收项 |
| 定案 | architect+documenter | 比较局部修改和接口改变，确定缺省、异常与退出行为 | 已关联的 DES，关键歧义已解决 |
| 实现 | developer | 只在已授权范围实现最小行为，核对夹具接口和资源释放 | 改动及验收项映射 |
| 可观测性 | logmanager | 沿关键分支复核失败与恢复日志的关联和成本 | 日志缺口已分配或说明不适用 |
| 复核 | reviewer+tester | 固定差异审查，按授权编写隔离夹具并运行或交设计 | 发现、证据和未运行项 |
| 归档 | documenter+Main | 同步依赖、设计与未发布记录，核对交付 | 逐项结论 |

## 任务依赖与并行条件

契约稳定后可并行编写隔离夹具和实现。日志调用点只交一个写者。

## 失败处理

接口含义不清退回定案。复核发现可达缺陷退回实现，修复后旧结果按影响范围失效。

## 验收标准与输出要求

- 验收标准：需求能追到实现、用例和证据。只有实现授权时可交付代码，运行状态单列。
- 输出要求：变更文件、取舍、风险、测试状态与 REQ/DES。

衔接[需求](requirement.md)、[审查](review.md)和[测试](testing.md)。
