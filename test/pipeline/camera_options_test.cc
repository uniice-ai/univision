#include "univision/pipeline/camera_options.h"

#include <gtest/gtest.h>

namespace uniice::vision::pipeline::internal {
namespace {

TEST(CameraOptions, PreserveDefaultsUnlessExplicitlySet) {
  camera::CameraConfig config;
  ReadDeviceOptions(YAML::Load("{}"), config);
  EXPECT_FALSE(config.exposure_100us);
  EXPECT_FALSE(config.gain);
  ReadDeviceOptions(YAML::Load("exposure_100us: 50\ngain: 0"), config);
  EXPECT_EQ(config.exposure_100us, 50);
  EXPECT_EQ(config.gain, 0);
}

TEST(CameraOptions, RejectInvalidControlValuesBeforeCapture) {
  for (const auto* yaml : {"exposure_100us: 0", "exposure_100us: -1",
                           "exposure_100us: 1.5", "gain: null",
                           "gain: 2147483648", "gain: auto"}) {
    camera::CameraConfig config;
    EXPECT_THROW(ReadDeviceOptions(YAML::Load(yaml), config), std::exception) << yaml;
  }
}

}  // namespace
}  // namespace uniice::vision::pipeline::internal
