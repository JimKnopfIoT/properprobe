// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

#include "jlink_adapter.h"

#include <gtest/gtest.h>

using namespace properprobe;

TEST(Jlink, NeverExceedsRequestedFrequency)
{
    double hz = 0;
    EXPECT_EQ(jlinkSpeed(1e6, 60000000, 4, &hz), 1000);
    EXPECT_DOUBLE_EQ(hz, 1e6);
    EXPECT_EQ(jlinkSpeed(7e6, 60000000, 4, &hz), 6666);
    EXPECT_EQ(jlinkSpeed(1e9, 60000000, 4, &hz), 15000);
    EXPECT_EQ(jlinkSpeed(1e9, 4000000000u, 1, &hz), 65534); // 65535 means adaptive
    EXPECT_THROW(jlinkSpeed(0, 60000000, 4, &hz), TransportError);
}
