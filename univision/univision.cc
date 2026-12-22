#ifdef UV_PIPELINE
#include "univision/pipeline/pipeline.h"
#endif
#include "univision/univision.h"
#include <yaml-cpp/yaml.h>

#include "univision/common/config/config.h"
#include "univision/common/fault/fault_log.h"
#include "univision/common/log/log.h"

namespace uniice::vision {
namespace faults = core::fault_codes;

int UniVision::Run(const std::string& config_path) {
  using core::Logger;
  core::LogConfig config;
  if (!config_path.empty()) {
    const auto status = core::LoadLogConfig(config_path, config);
    if (!status.ok()) {
      LOG_FAULT(status.code == core::ErrorCode::kIoError
                    ? faults::kConfigReadFailed
                    : faults::kConfigInvalid);
      return 2;
    }
  }
  if (!Logger::Init(config)) {
    LOG_FAULT(faults::kLoggingInitFailed);
    return 1;
  }
  const auto startup = Logger::GetStats();
  if (startup.fallback_directory || startup.stderr_only) {
    LOG_FAULT(faults::kLogDirectoryUnavailable, "output={}",
              startup.stderr_only ? "stderr" : "fallback_directory");
  }

  LOG_INFO("UniVision started");
  int result = 0;
#ifdef UV_PIPELINE
  result = pipeline::Run(config_path);
#else
  try {
    if (!config_path.empty() && YAML::LoadFile(config_path)["channels"]) {
      LOG_ERROR("Channel processing requires UNIVISION_WITH_OPENCV");
      result = 2;
    }
  } catch (const YAML::Exception&) {
    result = 2;
  }
#endif
  LOG_INFO("UniVision stopped");
  Logger::Shutdown();

  // 在排空并关闭后报告，避免将日志出口的故障写回该出口。
  const auto stats = Logger::GetStats();
  if (stats.write_errors) {
    LOG_FAULT(faults::kLogWriteFailed, "write_errors={}", stats.write_errors);
  }
  if (stats.overruns) {
    LOG_FAULT(faults::kLogQueueOverflow, "overruns={}", stats.overruns);
  }
  return stats.errors == 0 ? result : 1;
}

}  // namespace uniice::vision
