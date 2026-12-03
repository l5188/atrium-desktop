#include "ui/widget_refresh_policy.h"

#include <gtest/gtest.h>

using atrium::ShouldSampleDisk;
using atrium::WidgetKind;
using atrium::WidgetNeedsMinuteRefresh;

namespace {

TEST(WidgetRefreshTest, MinuteRefreshPolicy)
{
    struct Case {
        WidgetKind kind;
        bool expected;
        const char* name;
    };
    const Case cases[] = {
        {WidgetKind::Clock, true, "Clock needs minute refresh"},
        {WidgetKind::Digital, true, "Digital needs minute refresh"},
        {WidgetKind::Calendar, true, "Calendar needs minute refresh"},
        {WidgetKind::Battery, false, "Battery does not need minute refresh"},
        {WidgetKind::System, false, "System does not need minute refresh"},
        {WidgetKind::Notes, false, "Notes does not need minute refresh"},
        {WidgetKind::Reminders, false, "Reminders does not need minute refresh"},
        {WidgetKind::Photos, false, "Photos does not need minute refresh"},
        {WidgetKind::Weather, false, "Weather does not need minute refresh"},
        {WidgetKind::Bluetooth, false, "Bluetooth does not need minute refresh"},
        {WidgetKind::Network, false, "Network does not need minute refresh"},
    };
    for (const Case& c : cases)
        EXPECT_EQ(WidgetNeedsMinuteRefresh(c.kind), c.expected) << c.name;
}

TEST(WidgetRefreshTest, DiskSamplingCadence)
{
    EXPECT_TRUE(ShouldSampleDisk(false, 0, 0)) << "unsampled disk samples immediately at t=0";
    EXPECT_FALSE(ShouldSampleDisk(true, 2000, 0)) << "disk is not re-sampled at t=2000ms";
    EXPECT_FALSE(ShouldSampleDisk(true, 29999, 0)) << "disk is not re-sampled at t=29999ms";
    EXPECT_TRUE(ShouldSampleDisk(true, 30000, 0)) << "disk re-samples at t=30000ms";
    EXPECT_FALSE(ShouldSampleDisk(true, 30999, 1000)) << "disk respects non-zero baseline before 30000ms";
    EXPECT_TRUE(ShouldSampleDisk(true, 31000, 1000)) << "disk re-samples from non-zero baseline at 30000ms";
}

} // namespace
