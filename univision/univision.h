#pragma once

#include <string>

namespace uniice::vision {

// 应用层统一管理配置和日志生命周期。空路径使用内置配置。
class UniVision {
 public:
  int Run(const std::string& config_path);
};

}  // namespace uniice::vision
