#pragma once

#include <yaml-cpp/yaml.h>

#include "univision/pipeline/render.h"

namespace uniice::vision::pipeline {

// 独立运行模式下每路可单独选择图层和样式。
RenderOptions ReadRenderOptions(const YAML::Node& channel);

}  // namespace uniice::vision::pipeline
