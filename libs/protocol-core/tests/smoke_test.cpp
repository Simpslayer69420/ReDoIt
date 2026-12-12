#include <gtest/gtest.h>

#include "protocol_core/version.hpp"

TEST(ProtocolCoreSmokeTest, VersionMatchesSpec) {
    EXPECT_EQ(redoit::protocol_core::kProtocolVersion, 1U);
    EXPECT_EQ(redoit::protocol_core::version_string(), "0.1.0");
}
