# SSH 与远程容器测试

- 适用范围与触发条件：在远端主机或指定设备的 Docker 容器内验证。
- 前置条件：明确目标、账号范围、工件、测试目录和许可。
- 参与角色：[tester](../roles/tester.md)、Main。遵循[公共流程](README.md)。

## 任务拆解与执行步骤

按行推进，上一阶段的产出作为下一阶段输入。未达到退出条件时按下方分支处理。

| 阶段 | 责任方 | 操作与判断 | 退出条件或交接产物 |
| --- | --- | --- | --- |
| 计划 | tester | 列出连接、传输、容器、执行、取证和清理动作 | 逐项授权清单 |
| 核验 | tester | 获准后核实主机身份、架构、可用资源、工作目录及 Docker 上下文 | 目标指纹与预期一致 |
| 准备 | tester | 按许可传输必要文件，核对摘要、镜像与挂载 | 独立测试目录及可复现输入 |
| 验证 | tester | 执行获准入口，限制时长，采集退出码及脱敏日志 | 用例结果和证据 |
| 收尾 | tester+Main | 核实残留和任务进程，仅清理获准的本次资源 | 结果、未清理项及故障交接 |

## 任务依赖与并行条件

每台设备和共享硬件独占。多台互不依赖且均被授权的设备可并行。

## 失败处理

身份或摘要不符立即停。连接中断先确认远端状态，不重复启动。测试失败保存首个现场交 Debugger。

## 验收标准与输出要求

- 验收标准：版本、设备、环境、输入与结论一一对应，未执行阶段可辨。
- 输出要求：[测试报告](../templates/test_report.md)、故障及残留。

参考[SSH](../specialties/ssh.md)、[Docker](../specialties/docker.md)。

## 示例交接

假设用户只准在 lab-device 的既有容器 test-box 运行指定离线用例。先核对 SSH 身份和 Docker 服务端上下文。下面是分步示意，名称及路径须由项目事实替换，不能批量执行。

```sh
ssh -o BatchMode=yes -o StrictHostKeyChecking=yes lab-device 'docker context show'
ssh -o BatchMode=yes -o StrictHostKeyChecking=yes lab-device 'docker inspect --format "{{.Image}} {{.State.Running}}" test-box'
ssh -o BatchMode=yes -o StrictHostKeyChecking=yes lab-device 'docker exec -w /work test-box ./test_session --case stop_idle'
```

前两项用于确认目标和实际镜像，第三项才会运行测试。若容器未运行或用例入口不符，不自动创建、启动或拉取镜像。用例需有明确超时机制。远程退出码与用例断言分别核对，连接断开后不能仅凭本地进程退出推断测试已停止。
