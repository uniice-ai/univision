# 日志与生产排障

优先复用现有日志框架。每条事件应能说明哪个版本、哪个模块、哪次操作发生何种状态变化，下一步可查什么。保留时间基准、等级、稳定事件名、模块、关联 ID、结果和必要错误码。耗时注明单位。

| 级别 | 使用条件 |
| --- | --- |
| TRACE / DEBUG | 细粒度追踪或诊断，按框架能力配置，生产默认控制数量 |
| INFO | 启动就绪、配置生效、恢复、正常退出 |
| WARN | 暂时降级、可恢复中断、容量逼近限制 |
| ERROR | 请求最终失败或功能不可用 |
| FATAL | 无法继续安全运行且符合已有终止策略时使用 |

## 从事件还原现场

示例为虚构日志。按 stream 和进程实例关联，重试高峰用摘要代替逐帧输出。

```text
INFO receiver.ready instance=a version=1.1.0 config_rev=7
WARN link.lost instance=a stream=2 reason=timeout
WARN link.retry_summary instance=a stream=2 retries=5 window_ms=3000
INFO link.restored instance=a stream=2 downtime_ms=3400
INFO receiver.stopped instance=a reason=shutdown pending=0
```

- 请求失败需能区分外部错误、内部排队和主动取消。同一失败由拥有处置上下文的一层打印，其他层传递错误。
- 禁止输出令牌、密码、私钥和未经允许的载荷。限定字段、长度和标签基数。使采集端能按版本、模块、错误码过滤。
- 记录频率、耗时、尾延迟、队列深度、丢帧率和资源占用。按需求给周期摘要、首次事件、恢复通知和抑制计数。
- 文件出口配置轮转、总量和留存上限。容器标准输出注明采集端责任。异步队列须明确溢出、关键日志保护和关闭刷新期限。

检查满盘、出口断开、断连风暴、日志级别切换和退出期间的开销。日志失败不得递归写日志或无限阻塞业务线程。
