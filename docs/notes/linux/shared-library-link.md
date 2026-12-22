# 共享库能编译，为什么运行时找不到函数

适用 Linux ELF、CMake 3.22 和 GNU ld，2026-12-22 核对。动态加载共享库时出现 undefined symbol，先对照使用方需要的签名和实现方实际导出的签名。

1. 在构建容器内用 `nm -D -C libconsumer.so` 找到带 U 的外部引用，在提供方查询同名函数的导出。C++ 默认参数由调用方编译时补入。增加带默认值的参数后，旧调用方仍请求旧签名，重新链接新实现不能替代重编调用方。
2. 如果是切换归档后复用了同一路径，检查目标文件和头文件时间戳。依赖文件较旧时增量构建可能跳过重新编译。用独立构建目录重建并验证实际加载路径，按源码快照、编译器和依赖版本隔离缓存。
3. 对依赖完整的共享库使用 `target_link_options(consumer PRIVATE "LINKER:--no-undefined")`，让普通对象文件的未解析引用在链接时失败。需要宿主进程提供符号的插件应单独评估。此选项也无法避免部署时加载不同版本的动态库，仍需在交付镜像中实测。

依据为 [GNU ld 未解析符号选项](https://sourceware.org/binutils/docs/ld/Options.html#index-no-undefined)和 [CMake 3.22 链接选项](https://cmake.org/cmake/help/v3.22/command/target_link_options.html)。示例自行编写，未验证其他链接器和操作系统。
