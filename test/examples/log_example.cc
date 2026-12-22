#ifdef UNIVISION_WITH_CONFIG
#include "univision/univision.h"
#else
#include "univision/common/log/log.h"
#endif

int main(int argc, char** argv) {
#ifdef UNIVISION_WITH_CONFIG
  if (argc > 2) return 2;
  return uniice::vision::UniVision{}.Run(argc == 2 ? argv[1] : "");
#else
  if (argc != 1) return 2;
  using uniice::vision::core::Logger;
  if (!Logger::Init()) return 1;
  LOG_INFO("UniVision started");
  LOG_DEBUG("Frame sequence: {}", 42);
  LOG_INFO("UniVision stopped");
  Logger::Shutdown();
  return Logger::GetStats().errors == 0 ? 0 : 1;
#endif
}
