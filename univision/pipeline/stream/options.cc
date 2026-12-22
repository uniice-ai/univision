#include "univision/pipeline/stream/options.h"

#include <optional>
#include <set>
#include <stdexcept>
#include <utility>

namespace uniice::vision::pipeline {
namespace {

void CheckKeys(const YAML::Node& node, const std::set<std::string>& keys) {
  if (!node.IsMap()) throw std::invalid_argument("expected stream mapping");
  std::set<std::string> seen;
  for (const auto& field : node) {
    const auto key = field.first.as<std::string>();
    if (!keys.count(key) || !seen.insert(key).second) {
      throw std::invalid_argument("unknown or duplicate stream setting");
    }
  }
}

template <class T>
void Read(const YAML::Node& node, const char* key, T& value) {
  if (node[key]) value = node[key].as<T>();
}

std::string Encoder(const YAML::Node& node) {
  std::string backend = "auto";
  Read(node, "backend", backend);
  // auto 优先可移植的软件编码。显式选择硬件后不静默回退。
  if (backend == "auto") backend = "x264enc";
  const bool hevc = backend == "hevc_nvenc" || backend == "mpph265enc" ||
                    backend == "nvv4l2h265enc";
  const std::string codec = hevc ? "h265" : "h264";
  if (node["codec"] && node["codec"].as<std::string>() != codec) {
    throw std::invalid_argument("codec does not match encoder");
  }
  return backend;
}

std::optional<StreamOutput> ParseOutput(const YAML::Node& node) {
  CheckKeys(node, {"enabled", "source", "encoder", "rtsp", "queue"});
  if (node["enabled"] && !node["enabled"].as<bool>()) return std::nullopt;
  const auto rtsp = node["rtsp"];
  CheckKeys(rtsp, {"enabled", "url", "transport", "reconnect",
                   "reconnect_interval_ms"});
  if (rtsp["enabled"] && !rtsp["enabled"].as<bool>()) return std::nullopt;

  StreamOutput output;
  auto& config = output.config;
  config.url = rtsp["url"].as<std::string>();
  Read(rtsp, "transport", config.transport);
  Read(rtsp, "reconnect", config.reconnect);
  Read(rtsp, "reconnect_interval_ms", config.reconnect_interval_ms);
  if (const auto source = node["source"]) {
    const auto name = source.as<std::string>();
    if (name == "raw") output.source = StreamSource::kRaw;
    else if (name != "annotated") throw std::invalid_argument("invalid source");
  }
  if (const auto encoder = node["encoder"]) {
    CheckKeys(encoder, {"backend", "codec", "width", "height", "fps",
                        "bitrate_kbps", "gop"});
    config.encoder = Encoder(encoder);
    Read(encoder, "width", config.width);
    Read(encoder, "height", config.height);
    Read(encoder, "fps", config.fps);
    Read(encoder, "bitrate_kbps", config.bitrate_kbps);
    Read(encoder, "gop", config.gop);
  }
  if (const auto queue = node["queue"]) {
    CheckKeys(queue, {"capacity", "overflow_policy"});
    Read(queue, "capacity", config.capacity);
    if (queue["overflow_policy"] &&
        queue["overflow_policy"].as<std::string>() != "drop_oldest") {
      throw std::invalid_argument("unsupported queue policy");
    }
  }
  return output;
}

}  // namespace

std::vector<StreamOutput> ReadStreams(const YAML::Node& channel, int width,
                                      int height, int fps) {
  const auto stream = channel["stream"];
  const auto streams = channel["streams"];
  // 1. 保留旧配置的采集尺寸、帧率和带框画面语义，避免重复发布。
  if (channel["rtsp"]) {
    if (stream || streams) throw std::invalid_argument("conflicting RTSP settings");
    StreamOutput output;
    output.config.url = channel["rtsp"].as<std::string>();
    output.config.width = width;
    output.config.height = height;
    output.config.fps = fps;
    Read(channel, "encoder", output.config.encoder);
    return {output};
  }
  if (!stream && !streams) return {};
  if ((stream && streams) || channel["encoder"] || (streams && !streams.IsSequence())) {
    throw std::invalid_argument("ambiguous stream settings");
  }

  // 2. 每种来源最多一条流，两个来源不能争用同一发布地址。
  std::vector<StreamOutput> outputs;
  std::set<StreamSource> sources;
  std::set<std::string> urls;
  auto append = [&](const YAML::Node& entry) {
    auto output = ParseOutput(entry);
    if (!output) return;
    if (!sources.insert(output->source).second ||
        !urls.insert(output->config.url).second) {
      throw std::invalid_argument("duplicate stream source or URL");
    }
    outputs.push_back(std::move(*output));
  };
  if (stream) {
    append(stream);
  } else {
    for (const auto& entry : streams) append(entry);
  }
  return outputs;
}

}  // namespace uniice::vision::pipeline
