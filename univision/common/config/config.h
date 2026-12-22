#pragma once

#include <string>

#include "univision/common/error/status.h"
#include "univision/common/log/log_config.h"

namespace uniice::vision::core {

// 从 YAML 的 logging 节点加载。缺省字段继承默认值，失败保留原配置。
[[nodiscard]] Status LoadLogConfig(const std::string& path, LogConfig& output);

}  // namespace uniice::vision::core
