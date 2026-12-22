#include "univision/common/fault/fault_codes.h"

#include <gtest/gtest.h>

#include <set>
#include <stdexcept>
#include <string_view>

namespace uniice::vision::core {
namespace {

TEST(FaultCodeTest, PacksProjectSubmoduleAndDecimalModuleRange) {
  EXPECT_EQ(MakeFaultCode(FaultModule::kCore, 1), 0x010103E9u);
  EXPECT_EQ(FormatFaultCode(0x010103E9u), "0x010103E9");
  for (unsigned module = 1; module <= 12; ++module) {
    const auto value = static_cast<FaultModule>(module);
    for (unsigned index : {1u, 999u}) {
      const auto code = MakeFaultCode(value, index);
      const auto id = module * 1000 + index;
      EXPECT_EQ(code, 0x01010000u + id);
      const auto parts = SplitFaultCode(code);
      EXPECT_EQ(parts.project, 1);
      EXPECT_EQ(parts.submodule, 1);
      EXPECT_EQ(parts.id, id);
    }
    EXPECT_THROW(MakeFaultCode(value, 0), std::invalid_argument);
    EXPECT_THROW(MakeFaultCode(value, 1000), std::invalid_argument);
  }
  EXPECT_THROW(MakeFaultCode(static_cast<FaultModule>(0), 1),
               std::invalid_argument);
  EXPECT_THROW(MakeFaultCode(static_cast<FaultModule>(13), 1),
               std::invalid_argument);
}

TEST(FaultCodeTest, CoreCatalogHasUniqueCodesAndActionableMetadata) {
  using namespace fault_codes;
  EXPECT_EQ(kUnknownCoreFault, 0x010107CFu);
  std::set<FaultCode> seen;
  for (const auto code : {kConfigReadFailed, kConfigInvalid, kLoggingInitFailed,
                          kLogDirectoryUnavailable, kLogWriteFailed,
                          kLogQueueOverflow, kBufferPoolExhausted,
                          kBufferAllocationFailed, kQueueOverflow, kInvalidFrame,
                          kInvalidArgument, kInternalException, kUnknownCoreFault}) {
    EXPECT_TRUE(seen.insert(code).second);
    const auto* entry = ProjectFaultCodeCatalog().FindFaultCode(code);
    ASSERT_NE(entry, nullptr);
    EXPECT_EQ(entry->code, code);
    const auto& info = GetFaultCodeInfo(code);
    EXPECT_EQ(info.code, code);
    EXPECT_FALSE(std::string_view(info.name).empty());
    EXPECT_FALSE(std::string_view(info.reason).empty());
    EXPECT_FALSE(std::string_view(info.suggestion).empty());
  }
}

TEST(FaultCodeTest, UnknownProjectDoesNotAliasKnownLocalId) {
  constexpr FaultCode code = 0x020103E9u;
  EXPECT_EQ(ProjectFaultCodeCatalog().FindFaultCode(code), nullptr);
  EXPECT_EQ(GetFaultCodeInfo(code).code, 0u);
  EXPECT_EQ(FormatFaultCode(code), "0x020103E9");
}

}  // namespace
}  // namespace uniice::vision::core
