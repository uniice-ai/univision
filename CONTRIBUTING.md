# 参与 UniVision 开发

日常开发从 `develop` 开始。请先查看[路线图](docs/roadmap.md)、[需求与设计](docs/README.md)和[当前任务](TODO.md)，确认改动对应的验收项。

1. 从更新后的 `develop` 创建 `feat/<功能名>` 或 `fix/<问题名>` 分支。按需求拆分提交，附上测试、中文核心流程注释与必要文档。
2. 按 [README](README.md) 在 Docker 中编译和验证。记录平台、镜像、输入与未覆盖范围。测试容器使用 `--rm`，同一平台复用开发和测试镜像。
3. 将通过验证的分支合并到 `develop`。确认分支提交已全部合入、远端没有新增提交后，清理对应的本地及远端短期分支。
4. 每个小版本完成时，在 `develop` 统一更新[版本源](univision/version/version.h)、[变更记录](CHANGELOG.md)和[发布说明](docs/releases/README.md)。按 `[vX.Y.Z] - YYYY-MM-DD` 倒序记录，使用 `Add:`、`Fix:`、`Docs:` 分组，每组从 1 编号，省略空组。
5. 复验后将 `develop` 合并到 `main`，在 `main` 的发布提交上创建附注标签，推送主线和对应标签。同步 `develop` 后继续下一阶段。已有标签保持不变。

提交前检查第三方许可和源码归档校验值，禁止提交密钥、现场图像和生成的模型引擎。
