#include "launch_mode.h"

#include <gtest/gtest.h>

#include <string>

namespace openvpn_flutter_windows {
namespace test {
namespace {

// Direct mode needs the app's consent, the bundled openvpn.exe and an
// elevated app; anything else keeps the Interactive Service.
TEST(LaunchMode, DirectOnlyWithConsentBundledExeAndElevation) {
  for (int bits = 0; bits < 8; ++bits) {
    const bool allow = (bits & 1) != 0;
    const bool bundled = (bits & 2) != 0;
    const bool elevated = (bits & 4) != 0;
    const LaunchMode expected =
        bits == 7 ? LaunchMode::kDirect : LaunchMode::kService;
    EXPECT_EQ(ChooseLaunchMode(allow, bundled, elevated), expected)
        << "allow=" << allow << " bundled=" << bundled
        << " elevated=" << elevated;
  }
}

TEST(LaunchMode, Names) {
  EXPECT_EQ(std::string(LaunchModeName(LaunchMode::kService)), "service");
  EXPECT_EQ(std::string(LaunchModeName(LaunchMode::kDirect)), "direct");
}

}  // namespace
}  // namespace test
}  // namespace openvpn_flutter_windows
