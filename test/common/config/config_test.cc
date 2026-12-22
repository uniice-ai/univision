#include "univision/common/config/config.h"

#include <gtest/gtest.h>

#include <fstream>

namespace uniice::vision::core {
namespace {

TEST(LogConfigTest, ReadsOverridesAndKeepsDefaults) {
  std::ofstream("valid.yaml") << R"(logging:
  level: debug
  modules: {camera: warn}
  console: {color: false}
  file: {max_size_mb: 2}
)";
  LogConfig config;
  ASSERT_TRUE(LoadLogConfig("valid.yaml", config).ok());
  EXPECT_EQ(config.level, LogLevel::kDebug);
  EXPECT_EQ(config.modules.at("camera"), LogLevel::kWarn);
  EXPECT_FALSE(config.color);
  EXPECT_EQ(config.max_size_mb, 2u);
  EXPECT_EQ(config.queue_size, 8192u);
}

TEST(LogConfigTest, RejectsInvalidInputAtomically) {
  LogConfig config;
  config.name = "original";
  for (const auto* yaml : {"{}", "logging: [", "logging: {queue_size: 0}",
                           "logging: {level: invalid}", "logging: {typo: true}",
                           "logging: {level: warn, level: info}",
                           "logging: {file: {max_files: 21}}",
                           "logging: {file: {max_size_mb: 11}}",
                           "logging: {file: {max_files: -1}}"}) {
    std::ofstream("invalid.yaml") << yaml;
    EXPECT_EQ(LoadLogConfig("invalid.yaml", config).code, ErrorCode::kInvalidConfig);
    EXPECT_EQ(config.name, "original");
  }
  EXPECT_EQ(LoadLogConfig("missing/file.yaml", config).code, ErrorCode::kIoError);
}

}  // namespace
}  // namespace uniice::vision::core
