# Python

## 设计约束

默认使用 Python 3 和 Google Python Style Guide。编码风格以主仓库 AGENTS.md 的明确重定义为先，详见[生效顺序](../standards/coding.md)。用 pyproject.toml 管理元数据和依赖，核对 ARM64 上的包与原生扩展支持。

## 核查与交接

资源用上下文管理器。CPU 密集任务评估 GIL，必要时比较多进程与原生扩展的传输和维护成本。

## 资源与模块边界

包入口只组装依赖。把文件访问、解析和业务决策拆开，便于注入内存流做单测。公共参数和返回值提供类型提示，异常注明调用者能否恢复。

```python
from pathlib import Path

def load_names(path: Path) -> list[str]:
    """读取 UTF-8 名称，文件错误交给调用方处理。"""
    with path.open(encoding="utf-8") as source:
        return [line.strip() for line in source if line.strip()]
```

示例要求 Python 3.9 及以上，未运行。不要从 with 内返回依赖已关闭文件的惰性迭代器。大文件可把流寿命交给调用者并逐条消费，避免全量加载。

## 选择执行模型

I/O 等待可考虑线程或已有异步框架。事件循环中隔离阻塞调用，取消时在 finally 清理。CPU 密集计算先测量，评估解释器、进程间复制和原生库内部并行。检查跨平台依赖能否在目标 Python 版本安装，避免开发机隐式包。
