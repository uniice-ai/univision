# univision
An open-source, cross-platform embedded vision framework for real-time camera acquisition, AI inference, object tracking and intelligent event detection.

## 查看版本

在开发容器的仓库根目录使用 `./deploy/univision/bin/univision -v`，在发布容器中使用 `./bin/univision -v`。也支持 `--version`。查询直接输出产品版本、提交时间、提交号及可执行文件 MD5。提交信息缺失时显示 `unknown`。

产品版本统一在 [univision/version/version.h](univision/version/version.h) 维护。发布前按[版本管理说明](univision/version/README.md)刷新主仓快照。

## 仓库布局

| 目录 | 职责 |
| --- | --- |
| [univision/](univision/) | C++17 主程序与源码目标，公共组件位于 common/ |
| [test/](test/) | common/ 单元测试、benchmark/ 性能基准、examples/ 示例 |
| [config/](config/) | 运行配置源文件 |
| [scripts/cmake/](scripts/cmake/) | 编译选项、依赖发现与测试注册 |
| [docker/](docker/) | 开发、测试和发布容器配置 |
| [docs/](docs/README.md) | 需求、设计和验收依据 |
| `build/` | CMake 构建树及中间文件 |
| `deploy/univision/` | bin/ 主程序、lib/ 库、config/ 配置副本、test/ 测试与示例程序 |

[主程序](univision/main.cc) 接受一个可选 YAML 路径。当前只执行配置加载、日志初始化和退出统计，未接入相机或推理。发布镜像使用 `config/univision.yaml`。只需日志库时可开启 `UNIVISION_LOG_ONLY`，此模式不生成主程序。

公共头文件按仓库根引用，例如 `#include "univision/common/log/log.h"`。目录迁移和构建边界见 [DES-0004](docs/design/DES-0004.md)。
