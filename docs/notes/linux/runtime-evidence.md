# 如何核对发布容器与测试对象

适用 Linux Docker 和基于 dpkg 的用户空间。2026-12-22 查阅 Docker 官方资料，以下步骤为工程实践建议。

1. **测试前固定镜像身份。** 同一标签可在两次运行间指向不同镜像。先用 `docker image inspect --format '{{.Id}}' "$image"` 取得本机 ID，再按 ID 运行。跨机器分发时单独登记仓库摘要、操作系统和架构，不能把本地 ID 填入仓库摘要栏。参见 Docker 的 [Building best practices](https://docs.docker.com/build/building/best-practices/) 和 [docker image ls](https://docs.docker.com/reference/cli/docker/image/ls/)。
2. **拆开构建约束与实物清单。** 固定基础镜像和直接依赖后，软件源中的传递依赖仍可能变化。将容器中 dpkg-query 的实际版本、额外复制的动态库摘要及外部模型摘要分别保存。若软件源移除旧版本，需要归档源或保存已验证的镜像。锁定版本后仍要主动复核更新。
3. **按真实权限执行。** 保留镜像默认用户，让根文件系统只读，模型和输入只读挂载，临时输出写入独立 tmpfs。用 [docker container run](https://docs.docker.com/reference/cli/docker/container/run/) 的挂载和权限选项明确每个可写目录。若业务依赖网络或物理设备，另做对应的受控测试。
4. **核对产物。** 例如程序对快照保存失败只告警，退出码为零仍可能没有图片。为每次测试使用空的临时输出目录，分别断言退出状态、业务计数和非空文件。保留一组预期失败的版本或依赖样本，确认检查确实能阻止错误交付。

以上示例自行编写。镜像 ID、文件摘要和业务检查各自覆盖不同问题，不能据此推断镜像来源可信、板端驱动兼容或长期运行稳定。
