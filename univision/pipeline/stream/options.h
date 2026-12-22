#pragma once

#include <vector>

#include <yaml-cpp/yaml.h>

#include "univision/pipeline/stream.h"

namespace uniice::vision::pipeline {

enum class StreamSource { kRaw, kAnnotated };

struct StreamOutput {
  StreamSource source = StreamSource::kAnnotated;
  StreamConfig config;
};

// 解析阶段不初始化插件或连接网络，便于独立检查配置。
std::vector<StreamOutput> ReadStreams(const YAML::Node& channel, int width,
                                      int height, int fps);

}  // namespace uniice::vision::pipeline
