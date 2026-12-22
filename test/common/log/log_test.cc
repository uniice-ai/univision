#include "univision/common/log/log.h"

#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>

#include <gtest/gtest.h>

#include <atomic>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <thread>
#include <vector>

namespace uniice::vision::core {
namespace {
namespace fs = std::filesystem;

class Logging : public testing::Test {
 protected:
  void SetUp() override {
    char path[] = "log-test-XXXXXX";
    ASSERT_NE(::mkdtemp(path), nullptr);
    root = path;
    config.directory = (root / "primary").string();
    config.fallback_directory = (root / "backup").string();
    config.console_enabled = false;
  }

  void TearDown() override {
    Logger::Shutdown();
    if (!root.empty()) fs::remove_all(root);
  }

  std::string Contents() const {
    std::string result;
    for (const auto& entry : fs::directory_iterator(config.directory)) {
      std::ifstream file(entry.path());
      result.append(std::istreambuf_iterator<char>(file),
                    std::istreambuf_iterator<char>());
    }
    return result;
  }

  fs::path root;
  LogConfig config;
};

TEST_F(Logging, FiltersBeforeEvaluationAndDrainsAtShutdown) {
  int count = 0;
  LOG_INFO("disabled {}", ++count);
  ASSERT_TRUE(Logger::Init(config));
  EXPECT_TRUE(Logger::Init(config));
  auto changed = config;
  changed.name = "another";
  EXPECT_FALSE(Logger::Init(changed));
  LOG_DEBUG("disabled {}", ++count);
  LOG_INFO("accepted {}", ++count);
  EXPECT_TRUE(Logger::SetLevel(LogLevel::kTrace));
  LOG_TRACE("trace message");
  LOG_DEBUG("debug message");
  EXPECT_TRUE(Logger::SetModuleLevel("core", LogLevel::kWarn));
  LOG_INFO("disabled {}", ++count);
  LOG_WARN("warning");
  LOG_ERROR("error");
  LOG_CRITICAL("critical");
  Logger::Flush();
  Logger::Shutdown();
  LOG_INFO("disabled {}", ++count);
  EXPECT_EQ(count, 1);
  const auto text = Contents();
  EXPECT_EQ(text.find("disabled"), std::string::npos);
  for (const auto* value : {"accepted 1", "trace message", "debug message",
                            "warning", "error", "critical"}) {
    EXPECT_NE(text.find(std::string("[core] ") + value), std::string::npos);
  }
}

TEST_F(Logging, RestartDuringFormattingRejectsOldRecord) {
  ASSERT_TRUE(Logger::Init(config));
  auto restart = [&] {
    Logger::Shutdown();
    EXPECT_TRUE(Logger::Init(config));
    return 1;
  };
  LOG_INFO("old {}", restart());
  LOG_INFO("new instance");
  Logger::Shutdown();
  EXPECT_EQ(Contents().find("old 1"), std::string::npos);
  EXPECT_NE(Contents().find("new instance"), std::string::npos);
}

TEST_F(Logging, SuppressesRepeatedWarningsAndSummarizes) {
  config.asynchronous = false;
  ASSERT_TRUE(Logger::Init(config));
  for (int i = 0; i < 50; ++i) LOG_WARN("link lost");
  Logger::Shutdown();
  EXPECT_GT(Logger::GetStats().suppressed, 0u);
  EXPECT_NE(Contents().find("suppressed="), std::string::npos);
}

TEST_F(Logging, FallsBackWhenDirectoryIsAFile) {
  std::ofstream(config.directory) << "occupied";
  ASSERT_TRUE(Logger::Init(config));
  EXPECT_TRUE(Logger::GetStats().fallback_directory);
  EXPECT_EQ(Logger::GetStats().write_errors, 0u);
  LOG_INFO("backup");
  Logger::Shutdown();
  EXPECT_FALSE(fs::is_empty(config.fallback_directory));
  config.fallback_directory = config.directory;
  ASSERT_TRUE(Logger::Init(config));
  EXPECT_TRUE(Logger::GetStats().stderr_only);
  EXPECT_EQ(Logger::GetStats().errors, 2u);
  EXPECT_EQ(Logger::GetStats().write_errors, 0u);
}

TEST_F(Logging, RetainsActiveAndUnrelatedFilesAcrossRotation) {
  config.max_files = 2;
  config.max_size_mb = 1;
  fs::create_directory(config.directory);
  const fs::path dir(config.directory);
  const auto active = dir / "univision_2000-01-01-00-00-00_123_0.log";
  const auto unrelated = dir / "other.log";
  std::ofstream(unrelated) << "untouched";
  const int fd = ::open(active.c_str(), O_CREAT | O_WRONLY, 0600);
  ASSERT_GE(fd, 0);
  ASSERT_EQ(::flock(fd, LOCK_EX), 0);
  ASSERT_TRUE(Logger::Init(config));
  LOG_INFO("first");
  LOG_INFO("{}", std::string(1024 * 1024, 'x'));
  LOG_INFO("last");
  Logger::Shutdown();
  ::close(fd);
  EXPECT_TRUE(fs::exists(unrelated));
  EXPECT_TRUE(fs::exists(active));
  EXPECT_EQ(std::distance(fs::directory_iterator(dir), fs::directory_iterator()), 3);
  EXPECT_NE(Contents().find("last"), std::string::npos);
}

TEST_F(Logging, CountsOverrunsWhileRotationIsBlocked) {
  config.queue_size = 1;
  config.max_size_mb = 1;
  ASSERT_TRUE(Logger::Init(config));
  const int fd = ::open(config.directory.c_str(), O_RDONLY | O_DIRECTORY);
  ASSERT_GE(fd, 0);
  ASSERT_EQ(::flock(fd, LOCK_EX), 0);
  // 工作线程最晚在第二条大消息轮转时等待，生产者仍可提交。
  const std::string payload(1024 * 1024, 'x');
  for (int i = 0; i < 8; ++i) LOG_INFO("{}", payload);
  ::close(fd);
  Logger::Shutdown();
  EXPECT_GT(Logger::GetStats().overruns, 0u);
}

TEST_F(Logging, ConcurrentShutdownAndRestart) {
  ASSERT_TRUE(Logger::Init(config));
  std::atomic<bool> running{true};
  std::atomic<int> calls{0};
  std::vector<std::thread> writers;
  for (int i = 0; i < 4; ++i) {
    writers.emplace_back([&] {
      while (running.load()) LOG_INFO("record {}", ++calls);
    });
  }
  while (calls.load() < 100) std::this_thread::yield();
  Logger::Shutdown();
  EXPECT_FALSE(Logger::IsInitialized());
  EXPECT_TRUE(Logger::Init(config));
  running = false;
  for (auto& writer : writers) writer.join();
  LOG_INFO("restarted");
  Logger::Shutdown();
  EXPECT_NE(Contents().find("restarted"), std::string::npos);
}

TEST_F(Logging, DefaultsIncludeActiveFileAndBoundOversizedRecords) {
  ASSERT_EQ(config.max_files, 20u);
  ASSERT_EQ(config.max_size_mb, 10u);
  const auto limit = 10u * 1024 * 1024;
  // 1. 重启多次，每次保留当前文件和最近的历史记录。
  for (int i = 0; i < 21; ++i) {
    ASSERT_TRUE(Logger::Init(config));
    LOG_INFO("session {}", i);
    Logger::Shutdown();
  }
  // 2. 超长消息的时间、等级、结尾标记和换行也必须计入 10 MiB。
  ASSERT_TRUE(Logger::Init(config));
  LOG_INFO("{}", std::string(limit + 1, 'x'));
  LOG_INFO("after truncation");
  Logger::Shutdown();
  int count = 0;
  bool full = false;
  for (const auto& entry : fs::directory_iterator(config.directory)) {
    ++count;
    EXPECT_LE(entry.file_size(), limit);
    full |= entry.file_size() == limit;
  }
  EXPECT_TRUE(full);
  EXPECT_EQ(count, 20);
  const auto text = Contents();
  EXPECT_NE(text.find(" [truncated]\n"), std::string::npos);
  EXPECT_NE(text.find("after truncation"), std::string::npos);
}

TEST_F(Logging, RecyclesOnlyOwnFileWhenNoOtherSlotIsAvailable) {
  config.max_files = 1;
  config.max_size_mb = 1;
  config.asynchronous = false;
  ASSERT_TRUE(Logger::Init(config));
  LOG_INFO("{}", std::string(1024 * 1024, 'x'));
  LOG_INFO("last record");
  Logger::Shutdown();
  EXPECT_EQ(std::distance(fs::directory_iterator(config.directory),
                          fs::directory_iterator()), 1);
  EXPECT_NE(Contents().find("last record"), std::string::npos);
  const auto path = fs::directory_iterator(config.directory)->path();
  const int fd = ::open(path.c_str(), O_RDONLY);
  ASSERT_GE(fd, 0);
  ASSERT_EQ(::flock(fd, LOCK_EX), 0);
  ASSERT_TRUE(Logger::Init(config));
  EXPECT_TRUE(Logger::GetStats().fallback_directory);
  Logger::Shutdown();
  ::close(fd);
  EXPECT_NE(Contents().find("last record"), std::string::npos);
}

TEST_F(Logging, EnforcesCeilingsWithoutYaml) {
  config.max_files = 21;
  EXPECT_FALSE(Logger::Init(config));
  config.max_files = 20;
  config.max_size_mb = 11;
  EXPECT_FALSE(Logger::Init(config));
}

}  // namespace
}  // namespace uniice::vision::core
