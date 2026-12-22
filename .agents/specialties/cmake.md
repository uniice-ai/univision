# CMake

## 设计约束

按 Target 设置编译特性、头文件目录、定义和链接依赖。区分 PRIVATE、PUBLIC、INTERFACE，避免污染全局。

## 核查与交接

交叉构建采用 Toolchain，分开宿主工具与目标库。核对导出目标在下游是否能解析所有公开依赖。

## 依赖传播

示意目标 codec 对外公开头文件且内部使用压缩库。以下片段不执行配置。

```cmake
add_library(codec codec.cc)
target_compile_features(codec PUBLIC cxx_std_17)
target_include_directories(codec PUBLIC
  $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
  $<INSTALL_INTERFACE:include>)
target_link_libraries(codec PRIVATE ZLIB::ZLIB)
```

前提是项目已发现相应导入目标。若公共头文件暴露依赖类型，检查消费者所需的头文件和链接要求。纯头文件库使用 INTERFACE 传递使用条件。静态库的最终链接仍可能需要底层库，核实安装包导出和下游查找。

区分构建树与安装树，避免导出开发机绝对路径。交叉构建分别列明宿主代码生成器和目标架构库。复核最小消费者能否解析目标，未经授权不执行构建。
