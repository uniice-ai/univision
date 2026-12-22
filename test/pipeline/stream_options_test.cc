#include "univision/pipeline/stream/options.h"

#include <stdexcept>

#include <gtest/gtest.h>

namespace uniice::vision::pipeline {
namespace {

TEST(StreamOptions, SeparateRawAndAnnotatedOutputs) {
  auto outputs = ReadStreams(YAML::Load(R"(
streams:
  - source: raw
    encoder: {backend: auto, codec: h264, width: 640, height: 360, fps: 15,
              bitrate_kbps: 1800, gop: 10}
    rtsp: {url: "rtsp://media/raw", transport: udp, reconnect: false}
    queue: {capacity: 2, overflow_policy: drop_oldest}
  - source: annotated
    encoder: {backend: hevc_nvenc, codec: h265}
    rtsp: {url: "rtsp://media/annotated", reconnect_interval_ms: 500}
)"), 1920, 1080, 30);
  ASSERT_EQ(outputs.size(), 2u);
  EXPECT_EQ(outputs[0].source, StreamSource::kRaw);
  const auto& raw = outputs[0].config;
  EXPECT_EQ(raw.encoder, "x264enc");
  EXPECT_EQ(raw.width, 640);
  EXPECT_EQ(raw.height, 360);
  EXPECT_EQ(raw.fps, 15);
  EXPECT_EQ(raw.gop, 10);
  EXPECT_EQ(raw.bitrate_kbps, 1800);
  EXPECT_EQ(raw.capacity, 2);
  EXPECT_EQ(raw.transport, "udp");
  EXPECT_FALSE(raw.reconnect);
  EXPECT_EQ(outputs[1].source, StreamSource::kAnnotated);
  const auto& annotated = outputs[1].config;
  EXPECT_EQ(annotated.encoder, "hevc_nvenc");
  EXPECT_EQ(annotated.width, 1280);
  EXPECT_EQ(annotated.height, 720);
  EXPECT_EQ(annotated.fps, 25);
  EXPECT_EQ(annotated.reconnect_interval_ms, 500);
  EXPECT_TRUE(annotated.reconnect);
}

TEST(StreamOptions, LegacyDefaultsAndExplicitDisable) {
  auto old = ReadStreams(YAML::Load("rtsp: rtsp://media/old"), 640, 480, 30);
  ASSERT_EQ(old.size(), 1u);
  EXPECT_EQ(old[0].config.width, 640);
  EXPECT_EQ(old[0].config.height, 480);
  EXPECT_EQ(old[0].config.fps, 30);
  for (const char* yaml : {"{}", "stream: {enabled: false}",
                            "stream: {rtsp: {enabled: false}}"}) {
    EXPECT_TRUE(ReadStreams(YAML::Load(yaml), 640, 480, 30).empty());
  }
}

TEST(StreamOptions, RejectAmbiguousOrInconsistentSettings) {
  for (const char* yaml : {
           "rtsp: rtsp://media/a\nstream: {}",
           "stream: {enabled: false, enabled: true}",
           "stream: {rtsp: {url: a}, encoder: {backend: x264enc, codec: h265}}",
           "stream: {rtsp: {url: a}, queue: {overflow_policy: block}}",
           "stream: {rtsp: {url: a}, source: other}",
           "streams: [{rtsp: {url: a}}, {rtsp: {url: b}}]",
           "streams: [{rtsp: {url: a}}, {source: raw, rtsp: {url: a}}]"}) {
    EXPECT_THROW(ReadStreams(YAML::Load(yaml), 640, 480, 30), std::invalid_argument);
  }
}

TEST(StreamOptions, ValidateBeforePluginInitialization) {
  const StreamConfig defaults{"rtsp://media/stream"};
  for (auto field : {&StreamConfig::fps, &StreamConfig::bitrate_kbps,
                     &StreamConfig::capacity, &StreamConfig::width,
                     &StreamConfig::height}) {
    auto config = defaults;
    config.*field = 0;
    EXPECT_THROW((void)Stream(config), std::invalid_argument);
  }
  auto config = defaults;
  config.transport = "tcp ! filesink";
  EXPECT_THROW((void)Stream(config), std::invalid_argument);
}

}  // namespace
}  // namespace uniice::vision::pipeline
