// Compile-time verification (works under Windows Application Control without running an EXE):
//   g++ -std=c++17 -Wall -Wextra -Werror -fsyntax-only tests/test_belt_speed.cpp
#include "../belt_speed.h"

namespace {

using namespace sorter_core;

constexpr bool approx(double a, double b, double eps = 1e-6) noexcept {
    const double d = a - b;
    return (d < 0.0 ? -d : d) <= eps;
}

constexpr bool test_stopped_and_waiting_states() noexcept {
    BeltSpeedEstimator est;
    const auto stopped = est.snapshot(false);
    if (!stopped.speed_known || !approx(stopped.speed_mm_s, 0.0) || stopped.last_known ||
        stopped.calibrated || stopped.source != SpeedSource::Stopped) {
        return false;
    }
    const auto waiting = est.snapshot(true);
    if (waiting.speed_known || waiting.last_known || waiting.calibrated ||
        waiting.source != SpeedSource::Waiting) {
        return false;
    }
    return true;
}

constexpr bool test_l_item_fast_update_then_sm_reference_cross_calibrates() noexcept {
    BeltSpeedEstimator est;

    // 1. Item L: passes ToF 1 + LM393 1, pushed off before ToF 2.
    est.on_tof1_start(1000);
    est.on_tof1_ready(1000, 1800, true, false /* L pushed at station 1 */, 32.0);
    if (!est.on_lm393_1_trigger(2300)) return false;

    const auto fast = est.snapshot(true);
    // Initial d_eff = 95 mm over 1300 ms -> 73.0769 mm/s, uncalibrated.
    if (!fast.speed_known || fast.calibrated || fast.source != SpeedSource::TofLm393 ||
        !approx(fast.speed_mm_s, 95000.0 / 1300.0, 1e-4) || fast.sample_count != 1) {
        return false;
    }

    // 2. Item S: passes ToF 1, LM393 1, and ToF 2 (290 mm in 4000 ms -> 72.5 mm/s).
    est.on_tof1_start(3000);
    est.on_tof1_ready(3000, 3600, true, true, 10.0);
    if (!est.on_lm393_1_trigger(4300)) return false;
    if (!est.on_tof2_ready(7000, 7600, true, 11.0)) return false;

    const auto ref = est.snapshot(true);
    // Reference 29 cm overrides uncalibrated initial fast estimates cleanly,
    // and cross-calibrates d_eff = 72.5 * 1.300 = 94.25 mm.
    if (!ref.speed_known || !ref.calibrated || ref.source != SpeedSource::TofPair ||
        !approx(ref.speed_mm_s, 72.5, 1e-4) || !approx(ref.effective_lm_mm, 94.25, 1e-4)) {
        return false;
    }
    return true;
}

constexpr bool test_early_finish_and_double_trigger_guard() noexcept {
    BeltSpeedEstimator est;

    // LM393 triggers before ToF 1 finishes (finish_early path), followed by a 40ms split glitch.
    est.on_tof1_start(1000);
    if (!est.on_lm393_1_trigger(2300)) return false;
    est.on_tof1_ready(1000, 2310, true, true, 10.0);

    // Split second half within guard (<250ms after 2310) must be ignored.
    est.on_tof1_start(2350);
    est.on_tof1_ready(2350, 2600, true, true, 10.0);

    if (!est.on_tof2_ready(5000, 5600, true, 11.5)) return false;
    const auto s = est.snapshot(true);
    return s.calibrated && approx(s.speed_mm_s, 72.5, 1e-4) && approx(s.effective_lm_mm, 94.25, 1e-4);
}

constexpr bool test_pipelined_items_skip_removed_item_by_height() noexcept {
    BeltSpeedEstimator est;

    // Two items in flight on 290 mm span; item 1 (S, h=10) is removed manually, item 2 (M, h=24) arrives.
    est.on_tof1_start(1000);
    est.on_tof1_ready(1000, 1500, true, true, 10.0);
    est.on_tof1_start(2500);
    est.on_tof1_ready(2500, 3100, true, true, 24.0);

    if (!est.on_tof2_ready(6500, 7100, true, 23.0)) return false;
    const auto s = est.snapshot(true);
    // Must match item 2 (6500 - 2500 = 4000 ms -> 72.5 mm/s), not item 1 (5500 ms).
    return s.source == SpeedSource::TofPair && !s.calibrated && approx(s.speed_mm_s, 72.5, 1e-4);
}

constexpr bool test_stopped_clears_inflight_but_keeps_calibration() noexcept {
    BeltSpeedEstimator est;
    est.on_tof1_start(1000);
    est.on_tof1_ready(1000, 1600, true, true, 10.0);
    if (!est.on_lm393_1_trigger(2300)) return false;
    if (!est.on_tof2_ready(5000, 5600, true, 10.5)) return false;

    est.on_tof1_start(6000);
    est.on_belt_stopped();

    const auto st = est.snapshot(false);
    if (!st.speed_known || !approx(st.speed_mm_s, 0.0) || !st.last_known ||
        !approx(st.last_mm_s, 72.5, 1e-4) || !st.calibrated) {
        return false;
    }
    // Stale ToF1 start before stop must not match after restart.
    if (est.on_lm393_1_trigger(7300)) return false;
    return true;
}

constexpr bool test_median_of_3_rejects_single_outlier() noexcept {
    BeltSpeedEstimator est;

    // Two clean 29 cm passes at 72.5 mm/s (4000 ms)
    est.on_tof1_start(1000);
    est.on_tof1_ready(1000, 1500, true, true, 10.0);
    if (!est.on_tof2_ready(5000, 5500, true, 10.0)) return false;

    est.on_tof1_start(6000);
    est.on_tof1_ready(6000, 6500, true, true, 10.0);
    if (!est.on_tof2_ready(10000, 10500, true, 10.0)) return false;

    // One single outlier pass (1933 ms -> 150 mm/s) should be absorbed by 3-sample median.
    est.on_tof1_start(12000);
    est.on_tof1_ready(12000, 12400, true, true, 10.0);
    if (!est.on_tof2_ready(13933, 14333, true, 10.0)) return false;

    const auto s = est.snapshot(true);
    return approx(s.speed_mm_s, 72.5, 1e-4);
}

static_assert(test_stopped_and_waiting_states(), "stopped and waiting states failed");
static_assert(test_l_item_fast_update_then_sm_reference_cross_calibrates(), "hybrid cross-calibration failed");
static_assert(test_early_finish_and_double_trigger_guard(), "early finish / double trigger guard failed");
static_assert(test_pipelined_items_skip_removed_item_by_height(), "pipelined height matching failed");
static_assert(test_stopped_clears_inflight_but_keeps_calibration(), "stopped cleanup failed");
static_assert(test_median_of_3_rejects_single_outlier(), "median-of-3 outlier rejection failed");

}  // namespace

int main() { return 0; }
