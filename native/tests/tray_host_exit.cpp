#include "shell/tray_host.h"

#include <gtest/gtest.h>

#include <chrono>

using namespace atrium;

namespace {

TEST(TrayHostExitTest, StartAllBackYieldPolicy)
{
    EXPECT_FALSE(ShouldYieldToStartAllBack(false, false)) << "ShouldYieldToStartAllBack truth table mismatch";
    EXPECT_FALSE(ShouldYieldToStartAllBack(false, true)) << "ShouldYieldToStartAllBack truth table mismatch";
    EXPECT_FALSE(ShouldYieldToStartAllBack(true, true)) << "ShouldYieldToStartAllBack truth table mismatch";
    EXPECT_TRUE(ShouldYieldToStartAllBack(true, false)) << "ShouldYieldToStartAllBack truth table mismatch";

    TrayHostYieldPolicy policy;
    EXPECT_FALSE(policy.OnShellPid(100, true, true)) << "OnShellPid(100, true, true) should not yield when disabled for current user";
    EXPECT_TRUE(policy.hasStartAllBackModule) << "OnShellPid(100, true, true) should not yield when disabled for current user";
    EXPECT_FALSE(policy.hasStartAllBack) << "OnShellPid(100, true, true) should not yield when disabled for current user";
    EXPECT_FALSE(policy.Yielded()) << "OnShellPid(100, true, true) should not yield when disabled for current user";
    EXPECT_EQ(policy.Reason(), TrayHostYieldReason::None) << "OnShellPid(100, true, true) should not yield when disabled for current user";

    EXPECT_FALSE(policy.OnStartAllBackActive(false)) << "OnStartAllBackActive(false) should be a no-op when already inactive";

    EXPECT_FALSE(policy.OnStartAllBackActive(true)) << "OnStartAllBackActive(true) should yield without changing shellPid";
    EXPECT_EQ(policy.shellPid, 100u) << "OnStartAllBackActive(true) should yield without changing shellPid";
    EXPECT_TRUE(policy.hasStartAllBack) << "OnStartAllBackActive(true) should yield without changing shellPid";
    EXPECT_TRUE(policy.Yielded()) << "OnStartAllBackActive(true) should yield without changing shellPid";
    EXPECT_EQ(policy.Reason(), TrayHostYieldReason::StartAllBack) << "OnStartAllBackActive(true) should yield without changing shellPid";

    EXPECT_FALSE(policy.OnStartAllBackActive(true)) << "OnStartAllBackActive(true) should be a no-op when already active";

    EXPECT_TRUE(policy.OnStartAllBackActive(false)) << "OnStartAllBackActive(false) should clear StartAllBack yield without changing shellPid";
    EXPECT_EQ(policy.shellPid, 100u) << "OnStartAllBackActive(false) should clear StartAllBack yield without changing shellPid";
    EXPECT_FALSE(policy.hasStartAllBack) << "OnStartAllBackActive(false) should clear StartAllBack yield without changing shellPid";
    EXPECT_FALSE(policy.Yielded()) << "OnStartAllBackActive(false) should clear StartAllBack yield without changing shellPid";
    EXPECT_EQ(policy.Reason(), TrayHostYieldReason::None) << "OnStartAllBackActive(false) should clear StartAllBack yield without changing shellPid";

    EXPECT_FALSE(policy.OnShellPid(200, true)) << "2-arg OnShellPid(200, true) should yield";
    EXPECT_TRUE(policy.hasStartAllBackModule) << "2-arg OnShellPid(200, true) should yield";
    EXPECT_TRUE(policy.hasStartAllBack) << "2-arg OnShellPid(200, true) should yield";
    EXPECT_TRUE(policy.Yielded()) << "2-arg OnShellPid(200, true) should yield";
    EXPECT_EQ(policy.Reason(), TrayHostYieldReason::StartAllBack) << "2-arg OnShellPid(200, true) should yield";

    EXPECT_TRUE(policy.OnShellPid(300, true, true)) << "OnShellPid(300, true, true) should resume when disabled for current user";
    EXPECT_TRUE(policy.hasStartAllBackModule) << "OnShellPid(300, true, true) should resume when disabled for current user";
    EXPECT_FALSE(policy.hasStartAllBack) << "OnShellPid(300, true, true) should resume when disabled for current user";
    EXPECT_FALSE(policy.Yielded()) << "OnShellPid(300, true, true) should resume when disabled for current user";
    EXPECT_EQ(policy.Reason(), TrayHostYieldReason::None) << "OnShellPid(300, true, true) should resume when disabled for current user";
}

TEST(TrayHostExitTest, RapidLossYieldPolicy)
{
    TrayHostYieldPolicy policy;
    bool newlyYielded = false;

    // 100ms bursts within kLossSampleMs (400ms) must not increment rapidLosses.
    EXPECT_TRUE(policy.OnExplorerFirst(1000, newlyYielded)) << "first loss should record rapidLosses=1";
    EXPECT_FALSE(newlyYielded) << "first loss should record rapidLosses=1";
    EXPECT_EQ(policy.rapidLosses, 1) << "first loss should record rapidLosses=1";
    EXPECT_EQ(policy.lastLossAt, 1000ULL) << "first loss should record rapidLosses=1";
    for (ULONGLONG t : {1100ULL, 1200ULL, 1399ULL}) {
        EXPECT_TRUE(policy.OnExplorerFirst(t, newlyYielded)) << "sub-sample burst at " << t << " should be debounced";
        EXPECT_FALSE(newlyYielded) << "sub-sample burst at " << t << " should be debounced";
        EXPECT_EQ(policy.rapidLosses, 1) << "sub-sample burst at " << t << " should be debounced";
        EXPECT_EQ(policy.lastLossAt, 1000ULL) << "sub-sample burst at " << t << " should be debounced";
    }

    // Samples >= 400ms apart accumulate to kRapidLossLimit (6) -> 10s backoff (step 0 -> 1).
    ULONGLONG t = 1400;
    for (int i = 2; i < TrayHostYieldPolicy::kRapidLossLimit; ++i, t += 400) {
        EXPECT_TRUE(policy.OnExplorerFirst(t, newlyYielded)) << "expected rapidLosses=" << i << " at " << t;
        EXPECT_FALSE(newlyYielded) << "expected rapidLosses=" << i << " at " << t;
        EXPECT_EQ(policy.rapidLosses, i) << "expected rapidLosses=" << i << " at " << t;
    }
    EXPECT_FALSE(policy.OnExplorerFirst(t, newlyYielded)) << "6th sampled loss should trigger 10s RapidLoss backoff";
    EXPECT_TRUE(newlyYielded) << "6th sampled loss should trigger 10s RapidLoss backoff";
    EXPECT_EQ(policy.Reason(), TrayHostYieldReason::RapidLoss) << "6th sampled loss should trigger 10s RapidLoss backoff";
    EXPECT_EQ(policy.retryAt, t + 10000) << "6th sampled loss should trigger 10s RapidLoss backoff";
    EXPECT_EQ(policy.backoffStep, 1) << "6th sampled loss should trigger 10s RapidLoss backoff";
    EXPECT_FALSE(policy.OnExplorerFirst(t + 9999, newlyYielded)) << "should stay yielded during 10s backoff";
    EXPECT_FALSE(newlyYielded) << "should stay yielded during 10s backoff";

    // Cycle 2 after 10s expiry without OnFirst(): escalates to 30s backoff (step 1 -> 2).
    t += 10000;
    EXPECT_TRUE(policy.OnExplorerFirst(t, newlyYielded)) << "post-10s recovery should keep backoffStep=1";
    EXPECT_FALSE(newlyYielded) << "post-10s recovery should keep backoffStep=1";
    EXPECT_EQ(policy.rapidLosses, 1) << "post-10s recovery should keep backoffStep=1";
    EXPECT_EQ(policy.backoffStep, 1) << "post-10s recovery should keep backoffStep=1";
    for (int i = 2; i < TrayHostYieldPolicy::kRapidLossLimit; ++i) {
        t += 400;
        EXPECT_TRUE(policy.OnExplorerFirst(t, newlyYielded)) << "cycle 2 sample " << i << " failed";
        EXPECT_FALSE(newlyYielded) << "cycle 2 sample " << i << " failed";
    }
    t += 400;
    EXPECT_FALSE(policy.OnExplorerFirst(t, newlyYielded)) << "cycle 2 should escalate to 30s backoff";
    EXPECT_TRUE(newlyYielded) << "cycle 2 should escalate to 30s backoff";
    EXPECT_EQ(policy.Reason(), TrayHostYieldReason::RapidLoss) << "cycle 2 should escalate to 30s backoff";
    EXPECT_EQ(policy.retryAt, t + 30000) << "cycle 2 should escalate to 30s backoff";
    EXPECT_EQ(policy.backoffStep, 2) << "cycle 2 should escalate to 30s backoff";

    // Cycle 3 after 30s expiry without OnFirst(): escalates to 60s backoff (capped at step 2).
    t += 30000;
    EXPECT_TRUE(policy.OnExplorerFirst(t, newlyYielded)) << "post-30s recovery failed";
    EXPECT_FALSE(newlyYielded) << "post-30s recovery failed";
    EXPECT_EQ(policy.rapidLosses, 1) << "post-30s recovery failed";
    for (int i = 2; i < TrayHostYieldPolicy::kRapidLossLimit; ++i) {
        t += 400;
        EXPECT_TRUE(policy.OnExplorerFirst(t, newlyYielded)) << "cycle 3 sample " << i << " failed";
        EXPECT_FALSE(newlyYielded) << "cycle 3 sample " << i << " failed";
    }
    t += 400;
    EXPECT_FALSE(policy.OnExplorerFirst(t, newlyYielded)) << "cycle 3 should escalate to 60s backoff";
    EXPECT_TRUE(newlyYielded) << "cycle 3 should escalate to 60s backoff";
    EXPECT_EQ(policy.Reason(), TrayHostYieldReason::RapidLoss) << "cycle 3 should escalate to 60s backoff";
    EXPECT_EQ(policy.retryAt, t + TrayHostYieldPolicy::kRapidBackoffMs) << "cycle 3 should escalate to 60s backoff";
    EXPECT_EQ(policy.backoffStep, 2) << "cycle 3 should escalate to 60s backoff";

    // OnFirst() resets backoffStep and rapid-loss state back to 10s on future cycles.
    EXPECT_TRUE(policy.OnFirst()) << "OnFirst() should reset RapidLoss backoff state";
    EXPECT_FALSE(policy.Yielded()) << "OnFirst() should reset RapidLoss backoff state";
    EXPECT_EQ(policy.backoffStep, 0) << "OnFirst() should reset RapidLoss backoff state";
    EXPECT_EQ(policy.lastLossAt, 0ULL) << "OnFirst() should reset RapidLoss backoff state";
    EXPECT_EQ(policy.rapidLosses, 0) << "OnFirst() should reset RapidLoss backoff state";
    t += 70000;
    for (int i = 1; i < TrayHostYieldPolicy::kRapidLossLimit; ++i, t += 400) {
        EXPECT_TRUE(policy.OnExplorerFirst(t, newlyYielded)) << "post-OnFirst sample " << i << " failed";
        EXPECT_FALSE(newlyYielded) << "post-OnFirst sample " << i << " failed";
    }
    EXPECT_FALSE(policy.OnExplorerFirst(t, newlyYielded)) << "after OnFirst() reset, backoff should start at 10s again";
    EXPECT_TRUE(newlyYielded) << "after OnFirst() reset, backoff should start at 10s again";
    EXPECT_EQ(policy.retryAt, t + 10000) << "after OnFirst() reset, backoff should start at 10s again";
    EXPECT_EQ(policy.backoffStep, 1) << "after OnFirst() reset, backoff should start at 10s again";
}

TEST(TrayHostExitTest, DelayedStartStopCyclesExitQuickly)
{
    const auto start = std::chrono::steady_clock::now();
    for (int i = 0; i < 20; ++i) {
        TrayHost host(nullptr, WM_APP, 0, 60000);
        EXPECT_FALSE(host.Running()) << "host reported Running() before delayed start finished";
    }
    const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
    EXPECT_LE(elapsed, 5000) << "start/stop loop took too long (" << elapsed << " ms)";
}

} // namespace
