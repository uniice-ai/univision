#pragma once

#include <string>

namespace uniice::vision::pipeline {

// 阻塞至所有回放结束、收到退出信号或发生不可恢复错误。
int Run(const std::string& config_path);

}  // namespace uniice::vision::pipeline
