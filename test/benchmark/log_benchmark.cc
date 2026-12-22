#include <benchmark/benchmark.h>
#include <sys/resource.h>

#include <algorithm>
#include <chrono>
#include <vector>

#include "univision/common/log/log.h"

namespace {
using namespace uniice::vision::core;
using Clock = std::chrono::steady_clock;

void LogCall(benchmark::State& state) {
  LogConfig config;
  config.directory = "univsion_test/benchmark";
  config.fallback_directory.clear();
  config.console_enabled = false;
  config.level = state.range(0) ? LogLevel::kInfo : LogLevel::kWarn;
  if (!Logger::Init(config) || Logger::GetStats().stderr_only) {
    Logger::Shutdown();
    state.SkipWithError("Cannot initialize benchmark log");
    return;
  }
  std::vector<double> samples;
  samples.reserve(65536);
  int sequence = 0;
  for (auto _ : state) {
    const auto start = Clock::now();
    LOG_INFO("frame {}", ++sequence);
    const auto elapsed = Clock::now() - start;
    if (samples.size() < samples.capacity()) {
      samples.push_back(std::chrono::duration<double, std::nano>(elapsed).count());
    }
  }
  Logger::Shutdown();
  state.SetItemsProcessed(state.iterations());
  state.counters["overruns"] = Logger::GetStats().overruns;
  struct rusage usage {};
  if (::getrusage(RUSAGE_SELF, &usage) == 0) {
    state.counters["peak_rss_kib"] = usage.ru_maxrss;
  }
  if (samples.empty()) return;
  std::sort(samples.begin(), samples.end());
  for (int p : {50, 95, 99}) {
    state.counters["p" + std::to_string(p) + "_ns"] =
        samples[(samples.size() - 1) * p / 100];
  }
}

BENCHMARK(LogCall)->Arg(0)->Arg(1)->MeasureProcessCPUTime()->UseRealTime();
}  // namespace

// 用当前工具链生成入口，避免发行版静态入口的 LTO 版本冲突。
BENCHMARK_MAIN();
