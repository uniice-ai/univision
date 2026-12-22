#include "univision/common/fault/fault_codes.h"

#include <fmt/format.h>

#include <algorithm>
#include <iterator>

namespace uniice::vision::core {
namespace {
using namespace fault_codes;

// 按完整编号升序登记，定义和查找使用同一份静态表。
constexpr FaultCodeDefinition kDefinitions[] = {
    {kConfigReadFailed, FaultLevel::kFailure, "配置文件读取失败",
     "配置文件不存在或无法读取", "检查配置文件路径和访问权限"},
    {kConfigInvalid, FaultLevel::kFailure, "配置解析或校验失败",
     "配置格式错误或参数超出范围", "检查 YAML 字段、类型和取值范围"},
    {kLoggingInitFailed, FaultLevel::kFailure, "日志初始化失败",
     "日志配置冲突或资源无法创建", "检查初始化顺序、配置和系统资源"},
    {kLogDirectoryUnavailable, FaultLevel::kWarn, "日志目录不可用",
     "无法打开主日志目录或文件", "检查挂载、写权限及备用目录"},
    {kLogWriteFailed, FaultLevel::kError, "日志写入失败",
     "日志出口写入或刷新失败", "检查存储空间和日志出口状态"},
    {kLogQueueOverflow, FaultLevel::kWarn, "日志队列溢出",
     "异步队列已覆盖旧记录", "检查日志频率、出口吞吐及队列容量"},
    {kBufferPoolExhausted, FaultLevel::kWarn, "缓冲池耗尽",
     "当前没有空闲缓冲区", "检查消费者持有时间及池容量"},
    {kBufferAllocationFailed, FaultLevel::kFailure, "缓冲区分配失败",
     "无法分配所需内存", "检查缓冲区尺寸及容器内存限制"},
    {kQueueOverflow, FaultLevel::kWarn, "业务队列溢出",
     "业务队列达到容量上限", "检查消费速率及丢弃策略"},
    {kInvalidFrame, FaultLevel::kError, "图像帧数据无效",
     "帧格式或平面范围无效", "核对图像尺寸、步长和缓冲长度"},
    {kInvalidArgument, FaultLevel::kError, "无效参数",
     "调用参数不满足接口约束", "核对调用参数及单位"},
    {kInternalException, FaultLevel::kFailure, "内部异常",
     "模块内部出现异常", "按模块和时间检查相关日志"},
    {kUnknownCoreFault, FaultLevel::kError, "未知核心模块故障",
     "核心模块无法细分故障原因", "核对故障来源和调用路径"},
};

constexpr bool ValidCatalog() {
  FaultCode previous = 0;
  for (const auto& item : kDefinitions) {
    const auto parts = SplitFaultCode(item.code);
    const auto module = static_cast<FaultModule>(parts.id / kSegmentSize);
    if (item.code <= previous || item.name.empty() || item.reason.empty() ||
        item.suggestion.empty() ||
        item.code != MakeFaultCode(module, parts.id % kSegmentSize)) {
      return false;
    }
    previous = item.code;
  }
  return true;
}
static_assert(ValidCatalog(), "Invalid, duplicate or unsorted fault code");

}  // namespace

std::string FormatFaultCode(FaultCode code) {
  return fmt::format("0x{:08X}", code);
}

const FaultCodeDefinition* FaultCodeCatalog::FindFaultCode(FaultCode code) const noexcept {
  const auto* end = std::end(kDefinitions);
  const auto* it = std::lower_bound(
      std::begin(kDefinitions), end, code,
      [](const FaultCodeDefinition& item, FaultCode key) { return item.code < key; });
  return it != end && it->code == code ? it : nullptr;
}

const FaultCodeCatalog& ProjectFaultCodeCatalog() noexcept {
  static constexpr FaultCodeCatalog catalog{};
  return catalog;
}

const FaultCodeDefinition& GetFaultCodeInfo(FaultCode code) noexcept {
  if (const auto* item = ProjectFaultCodeCatalog().FindFaultCode(code)) return *item;
  static constexpr FaultCodeDefinition unknown{
      0, FaultLevel::kError, "未知内部故障", "故障码未登记", "核对故障编号及目录版本"};
  return unknown;
}

}  // namespace uniice::vision::core
