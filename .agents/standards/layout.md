# 新工程目录

仅用于从空目录开始的业务工程，初始化 Agent 文档不会自动创建源码。已有工程沿用合理结构。下图将 app 替换为仓库同名项目名，语言入口二选一或按混合工程实际组合。按需创建有内容的目录。

```text
仓库根/
├── AGENTS.md
├── README.md
├── CMakeLists.txt         C++ 顶层构建
├── pyproject.toml         Python 元数据和依赖
├── app/
│   ├── main.cc            C++ 入口
│   ├── app.h              主程序类声明
│   ├── app.cc             主程序类实现
│   ├── CMakeLists.txt     源码目标
│   ├── __init__.py        Python 包
│   ├── __main__.py        python -m 入口
│   ├── main.py            Python 启动逻辑
│   ├── app.py             Python 主程序类
│   ├── common/            复用工具和基础数据结构
│   ├── interfaces/        公共 API、抽象和类型
│   ├── communication/     网络、中间件和协议适配
│   └── modules/           各业务模块及私有接口
├── config/                运行配置和示例
├── docs/                  技术文档
├── third_libs/            固定版本的第三方依赖
├── docker/                开发和生产环境
├── scripts/               辅助脚本
├── test/                  单元与集成测试
├── build/                 中间产物，不提交
└── deploy/
    └── app/               部署程序、库、配置和脚本
```

入口仅解析参数、启动、处理信号与退出。主程序类组装依赖、初始化及协调生命周期。业务逻辑留在模块中，按功能划分，保持两种语言的模块边界一致，通过接口避免循环依赖。公共目录仅收确有复用价值的组件。业务第三方源码优先用固定版本的 Git Submodule 或 CMake 子项目，Agent 体系本身不依赖子模块。

项目 docs/ 按[文档规范](documentation.md)归档。新项目使用根 VERSION 和 CHANGELOG.md，已有版本源遵循[版本约定](versioning.md)。多仓只在项目级维护公共 Agent 文档。
