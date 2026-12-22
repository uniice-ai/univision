# UniVision 版本管理

[version.h](version.h) 是唯一产品版本源。修改 `PRODUCT_VERSION_MAJOR`、`PRODUCT_VERSION_MINOR`、`PRODUCT_VERSION_PATCH` 和 `PRODUCT_VERSION_SEMANTIC`。最后一项允许 `-alpha`、`-beta`、`-rc` 或空值，正式版保留宏定义并清空其值。程序自动拼接前缀 v，基础版本只含三个数字段。修改源码版本不会自动发布或创建 Git 标签。

## 查询版本

在发布容器的工作目录中使用 `./bin/univision -v` 或 `./bin/univision --version`。单独传入其中一个选项，程序向标准输出写入四行并退出，不读取 YAML 或创建日志文件。

| 字段 | 含义 |
| --- | --- |
| version | 产品版本，含预发布后缀 |
| commit_time | 源码提交时间，ISO 8601 格式，含时区 |
| commit | UniVision 主仓提交 ID 的前 12 位 |
| md5 | 通过 Linux /proc/self/exe 读取的可执行文件摘要，读取失败时显示错误 |

## 生成提交信息

在已获授权的开发容器中，从挂载的主仓根执行 `bash univision/version/gen_version_info.sh`，然后重新配置并构建。制作发布镜像时在发送构建上下文前完成刷新。脚本需要 Bash、Git、可读的主仓历史以及可写的版本目录。生成文件 `version_info.cmake` 不纳入 Git。每次切换提交后重新生成，未提交的改动不会体现在提交号中。

CMake 直接读取快照，不执行 Git 或生成脚本。没有快照或字段为空时，提交号和提交时间均显示 `unknown`。存在过时快照时需要手动刷新。生成的 version_config.h 只在构建树中使用。发布容器无需 Git 和源码目录。

主程序链接静态目标 `univision::version`，通过 `Version::PrintText()` 获取查询文本。其他接口见 [version.h](version.h)。本目录随主仓维护，保留[原始许可](LICENSE)。
