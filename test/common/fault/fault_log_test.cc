#include "univision/common/fault/fault_log.h"

#include <gtest/gtest.h>

#include <string>
#include <thread>
#include <vector>

#include "univision/common/log/logger.h"

namespace uniice::vision::core {
namespace {

class FaultLogTest : public testing::Test {
 protected:
  void SetUp() override {
    config.file_enabled = false;
    config.color = false;
  }

  void TearDown() override { Logger::Shutdown(); }

  LogConfig config;
};

TEST_F(FaultLogTest, MapsAllLevelsWithoutChangingControlFlow) {
  EXPECT_EQ(detail::FaultLogLevel(FaultLevel::kWarn), LogLevel::kWarn);
  EXPECT_EQ(detail::FaultLogLevel(FaultLevel::kError), LogLevel::kError);
  EXPECT_EQ(detail::FaultLogLevel(FaultLevel::kFailure), LogLevel::kError);
  EXPECT_EQ(detail::FaultLogLevel(FaultLevel::kFault), LogLevel::kCritical);
}

TEST_F(FaultLogTest, ShutdownSummaryIsOneLineOnStderr) {
  ASSERT_TRUE(Logger::Init(config));
  Logger::Shutdown();
  testing::internal::CaptureStderr();
  LOG_FAULT(fault_codes::kLogQueueOverflow, "overruns={}\nnext", 3);
  const auto text = testing::internal::GetCapturedStderr();
  EXPECT_NE(text.find("fault_code=0x010103EE"), std::string::npos);
  EXPECT_NE(text.find("detail=overruns=3 next"), std::string::npos);
  ASSERT_FALSE(text.empty());
  EXPECT_EQ(text.find('\n'), text.size() - 1);
  EXPECT_FALSE(Logger::IsInitialized());
}

TEST_F(FaultLogTest, StderrFallbackPreservesUnknownCodeAndDoesNotRecurse) {
  ASSERT_FALSE(Logger::IsInitialized());
  testing::internal::CaptureStderr();
  LOG_FAULT(fault_codes::kLogWriteFailed);
  UV_LOG_FAULT(0xFEED1234u, "frame={}", 17);
  const auto text = testing::internal::GetCapturedStderr();
  EXPECT_FALSE(Logger::IsInitialized());
  EXPECT_NE(text.find("fault_code=" +
                      FormatFaultCode(fault_codes::kLogWriteFailed)),
            std::string::npos);
  EXPECT_NE(text.find("fault_code=0xFEED1234"), std::string::npos);
  EXPECT_NE(text.find("detail=frame=17"), std::string::npos);
  const auto first = text.find("fault_code=");
  ASSERT_NE(first, std::string::npos);
  const auto second = text.find("fault_code=", first + 1);
  ASSERT_NE(second, std::string::npos);
  EXPECT_EQ(text.find("fault_code=", second + 1), std::string::npos);
}

TEST_F(FaultLogTest, FiltersBeforeFormattingAndEvaluatesOnce) {
  config.level = LogLevel::kCritical;
  ASSERT_TRUE(Logger::Init(config));
  int count = 0;
  LOG_FAULT(fault_codes::kConfigReadFailed, "ignored={}", ++count);
  EXPECT_EQ(count, 0);
  ASSERT_TRUE(Logger::SetLevel(LogLevel::kError));
  testing::internal::CaptureStdout();
  LOG_FAULT(fault_codes::kConfigReadFailed, "attempt={:02}", ++count);
  Logger::Shutdown();
  const auto text = testing::internal::GetCapturedStdout();
  EXPECT_EQ(count, 1);
  EXPECT_NE(text.find("[error]"), std::string::npos);
  EXPECT_NE(text.find("fault_level=FAILURE"), std::string::npos);
  EXPECT_NE(text.find("name="), std::string::npos);
  EXPECT_NE(text.find("detail=attempt=01"), std::string::npos);
  EXPECT_EQ(text.find("ignored="), std::string::npos);
}

TEST_F(FaultLogTest, ConcurrentFaultsReachLoggerAndDrain) {
  ASSERT_TRUE(Logger::Init(config));
  testing::internal::CaptureStdout();
  std::vector<std::thread> writers;
  for (int id = 0; id < 4; ++id) {
    writers.emplace_back([id] {
      UV_LOG_FAULT(fault_codes::kLogQueueOverflow, "worker={}", id);
    });
  }
  for (auto& writer : writers) writer.join();
  Logger::Shutdown();
  const auto text = testing::internal::GetCapturedStdout();
  EXPECT_NE(text.find("[warning]"), std::string::npos);
  for (int id = 0; id < 4; ++id) {
    EXPECT_NE(text.find("detail=worker=" + std::to_string(id)),
              std::string::npos);
  }
}

}  // namespace
}  // namespace uniice::vision::core
