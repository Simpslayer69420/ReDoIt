#include <gtest/gtest.h>

#include "sync/sync.hpp"

TEST(SyncSmokeTest, ProtocolVersionMatchesCore) {
    EXPECT_EQ(redoit::sync::protocol_version(), 1U);
}
