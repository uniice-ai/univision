#include "univision/pipeline/visualization/options.h"

#include <set>
#include <stdexcept>

namespace uniice::vision::pipeline {
namespace {

void Validate(const YAML::Node& node, const std::set<std::string>& allowed) {
  if (!node.IsMap()) throw std::invalid_argument("expected mapping");
  std::set<std::string> seen;
  for (const auto& item : node) {
    const auto key = item.first.as<std::string>();
    if (!allowed.count(key) || !seen.insert(key).second) {
      throw std::invalid_argument("unknown or duplicate visualization setting");
    }
  }
}

}  // namespace

RenderOptions ReadRenderOptions(const YAML::Node& channel) {
  RenderOptions options;
  // 1. 复用规则定义的类别名，未配置的类别回退到数字 ID。
  const auto rules = channel["rules"];
  if (rules && rules["classes"]) {
    const auto classes = rules["classes"];
    if (!classes.IsMap()) throw std::invalid_argument("expected named classes");
    for (const auto& item : classes) {
      options.classes.emplace(item.second.as<int>(), item.first.as<std::string>());
    }
  }
  // 2. 明确配置的无效值必须在启动采集前失败。
  const auto visual = channel["visualization"];
  if (!visual) return options;
  Validate(visual, {"enabled", "renderer", "draw", "style"});
  if (visual["enabled"]) options.enabled = visual["enabled"].as<bool>();
  if (visual["renderer"] && visual["renderer"].as<std::string>() != "opencv") {
    throw std::invalid_argument("unsupported renderer");
  }
  if (const auto draw = visual["draw"]) {
    Validate(draw, {"bounding_box", "class_name", "confidence", "track_id",
                    "trajectory", "roi", "event", "fps", "latency"});
    const auto read = [&](const char* key, bool& value) {
      if (draw[key]) value = draw[key].as<bool>();
    };
    read("bounding_box", options.bounding_box);
    read("class_name", options.class_name);
    read("confidence", options.confidence);
    read("track_id", options.track_id);
    read("trajectory", options.trajectory);
    read("roi", options.roi);
    read("event", options.event);
    read("fps", options.fps);
    read("latency", options.latency);
  }
  if (const auto style = visual["style"]) {
    Validate(style, {"font_scale", "line_width"});
    if (style["font_scale"]) options.font_scale = style["font_scale"].as<double>();
    if (style["line_width"]) options.line_width = style["line_width"].as<int>();
    if (!options.ValidStyle()) throw std::invalid_argument("invalid overlay style");
  }
  return options;
}

}  // namespace uniice::vision::pipeline
