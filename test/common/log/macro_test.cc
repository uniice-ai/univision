#include <gtest/gtest.h>

#define UNIVISION_LOG_MODULE "camera"
#define UNIVISION_LOG_DISABLE_SHORT_MACROS
#define LOG_INFO(...) 42
#include "univision/common/log/log.h"

TEST(LogMacros, LeavesHostMacroIntact) {
  EXPECT_EQ(LOG_INFO("host"), 42);
  int calls = 0;
  UV_LOG_INFO("ignored {}", ++calls);
  EXPECT_EQ(calls, 0);
}
