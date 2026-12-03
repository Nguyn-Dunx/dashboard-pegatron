#pragma once

#include "sorter_core.h"

#include <cstddef>
#include <cstdint>

namespace sorter_core {

enum class SpeedSource : std::uint8_t { Stopped = 0, Waiting = 1, TofLm393 = 2, TofPair = 3 };

struct BeltSpeedConfig {
    double tof_distance_mm = 290.0;
    double initial_lm_eff_mm = 95.0;
    double min_lm_eff_mm = 50.0;
    double max_lm_eff_mm = 160.0;
    double min_speed_mm_s = 20.0;
    double max_speed_mm_s = 600.0;
    double height_match_tol_mm = 12.0;
    std::uint32_t double_trigger_guard_ms = 250;
    double fast_ema_alpha = 0.40;
    double ref_ema_alpha = 0.50;
    double eff_ema_alpha = 0.30;
};

struct BeltSpeedSnapshot {
    bool speed_known = false;
    double speed_mm_s = 0.0;
    bool last_known = false;
    double last_mm_s = 0.0;
    bool calibrated = false;
    SpeedSource source = SpeedSource::Waiting;
    double distance_mm = 290.0;
    double effective_lm_mm = 95.0;
    std::uint32_t sample_count = 0;
};

// Hybrid belt speed estimator:
// - Fast updates on every item (S/M/L) via ToF 1 -> LM393 1 using effective distance d_eff.
// - Authoritative reference updates on S/M items via ToF 1 -> ToF 2 (290 mm) that also
//   cross-calibrate d_eff in place.
class BeltSpeedEstimator {
public:
    static constexpr std::size_t QUEUE_CAP = 8;

    constexpr explicit BeltSpeedEstimator(const BeltSpeedConfig& cfg = {}) noexcept
        : cfg_(cfg), d_eff_mm_(cfg.initial_lm_eff_mm) {}

    constexpr void on_belt_stopped() noexcept {
        lm_head_ = lm_count_ = 0;
        pass_head_ = pass_count_ = 0;
        recent_lm_head_ = recent_lm_count_ = 0;
        has_active_tof1_ = false;
        has_tof1_end_ = false;
        has_tof2_end_ = false;
        raw_ring_idx_ = raw_ring_count_ = 0;
        has_speed_ = false;
    }

    constexpr void on_tof1_start(std::uint32_t t0_ms) noexcept {
        if (has_tof1_end_ && static_cast<std::uint32_t>(t0_ms - last_tof1_end_ms_) < cfg_.double_trigger_guard_ms) {
            return;
        }
        if (lm_count_ == QUEUE_CAP) pop_lm_();
        const std::uint32_t seq = ++next_seq_;
        const std::size_t idx = (lm_head_ + lm_count_) % QUEUE_CAP;
        lm_queue_[idx] = LmEntry{seq, t0_ms, true};
        ++lm_count_;
        has_active_tof1_ = true;
        active_tof1_seq_ = seq;
        active_tof1_t0_ = t0_ms;
    }

    constexpr void on_tof1_ready(std::uint32_t t0_ms, std::uint32_t end_ms, bool valid,
                                 bool pass_to_tof2, double height_mm) noexcept {
        last_tof1_end_ms_ = end_ms;
        has_tof1_end_ = true;

        if (!has_active_tof1_ || t0_ms != active_tof1_t0_) return;
        const std::uint32_t seq = active_tof1_seq_;
        has_active_tof1_ = false;

        if (!valid) {
            invalidate_lm_(seq);
            return;
        }
        if (!pass_to_tof2 || !is_finite(height_mm)) return;

        const std::uint32_t dt_lm = take_recent_lm_(seq);
        if (pass_count_ == QUEUE_CAP) pop_pass_();
        const std::size_t idx = (pass_head_ + pass_count_) % QUEUE_CAP;
        pass_queue_[idx] = PassEntry{seq, t0_ms, height_mm, dt_lm};
        ++pass_count_;
    }

    constexpr bool on_lm393_1_trigger(std::uint32_t lm_ms) noexcept {
        const std::uint32_t max_dt = max_dt_for_(d_eff_mm_);
        while (lm_count_ > 0) {
            const LmEntry& head = lm_queue_[lm_head_];
            if (!head.valid || static_cast<std::uint32_t>(lm_ms - head.t0_ms) > max_dt) {
                pop_lm_();
                continue;
            }
            break;
        }
        if (lm_count_ == 0) return false;

        const LmEntry entry = lm_queue_[lm_head_];
        pop_lm_();

        const std::uint32_t dt_ms = lm_ms - entry.t0_ms;
        if (dt_ms == 0) return false;
        const double speed = (d_eff_mm_ * 1000.0) / static_cast<double>(dt_ms);
        if (!speed_in_range_(speed)) return false;

        attach_lm_to_pass_(entry.seq, dt_ms);
        push_recent_lm_(entry.seq, dt_ms);
        push_speed_sample_(speed, cfg_.fast_ema_alpha, SpeedSource::TofLm393);
        return true;
    }

    constexpr bool on_tof2_ready(std::uint32_t t0_ms, std::uint32_t end_ms, bool valid,
                                 double height_mm) noexcept {
        if (has_tof2_end_ && static_cast<std::uint32_t>(t0_ms - last_tof2_end_ms_) < cfg_.double_trigger_guard_ms) {
            last_tof2_end_ms_ = end_ms;
            return false;
        }
        last_tof2_end_ms_ = end_ms;
        has_tof2_end_ = true;
        if (!valid || !is_finite(height_mm)) return false;

        const std::uint32_t max_dt = max_dt_for_(cfg_.tof_distance_mm);
        const std::uint32_t min_dt = min_dt_for_(cfg_.tof_distance_mm);
        while (pass_count_ > 0 && static_cast<std::uint32_t>(t0_ms - pass_queue_[pass_head_].t0_ms) > max_dt) {
            pop_pass_();
        }

        for (std::size_t offset = 0; offset < pass_count_; ++offset) {
            const PassEntry& candidate = pass_queue_[(pass_head_ + offset) % QUEUE_CAP];
            const std::uint32_t dt_ms = t0_ms - candidate.t0_ms;
            if (dt_ms < min_dt) continue;
            const double dh = height_mm - candidate.height_mm;
            const double abs_dh = dh < 0.0 ? -dh : dh;
            if (abs_dh > cfg_.height_match_tol_mm) continue;

            const double ref_speed = (cfg_.tof_distance_mm * 1000.0) / static_cast<double>(dt_ms);
            if (!speed_in_range_(ref_speed)) continue;

            for (std::size_t k = 0; k <= offset; ++k) pop_pass_();

            if (candidate.dt_lm_ms > 0) {
                const double d_sample = ref_speed * (static_cast<double>(candidate.dt_lm_ms) / 1000.0);
                if (d_sample >= cfg_.min_lm_eff_mm && d_sample <= cfg_.max_lm_eff_mm) {
                    if (!calibrated_) {
                        d_eff_mm_ = d_sample;
                        calibrated_ = true;
                    } else {
                        d_eff_mm_ = (1.0 - cfg_.eff_ema_alpha) * d_eff_mm_ + cfg_.eff_ema_alpha * d_sample;
                    }
                }
            }

            push_speed_sample_(ref_speed, cfg_.ref_ema_alpha, SpeedSource::TofPair);
            return true;
        }
        return false;
    }

    constexpr BeltSpeedSnapshot snapshot(bool belt_running) const noexcept {
        BeltSpeedSnapshot out{};
        out.calibrated = calibrated_;
        out.distance_mm = cfg_.tof_distance_mm;
        out.effective_lm_mm = d_eff_mm_;
        out.sample_count = sample_count_;
        out.last_known = has_last_speed_;
        out.last_mm_s = last_speed_mm_s_;
        if (!belt_running) {
            out.speed_known = true;
            out.speed_mm_s = 0.0;
            out.source = SpeedSource::Stopped;
            return out;
        }
        if (!has_speed_) {
            out.speed_known = false;
            out.speed_mm_s = 0.0;
            out.source = SpeedSource::Waiting;
            return out;
        }
        out.speed_known = true;
        out.speed_mm_s = current_speed_mm_s_;
        out.source = source_;
        return out;
    }

private:
    struct LmEntry {
        std::uint32_t seq = 0;
        std::uint32_t t0_ms = 0;
        bool valid = true;
    };

    struct PassEntry {
        std::uint32_t seq = 0;
        std::uint32_t t0_ms = 0;
        double height_mm = 0.0;
        std::uint32_t dt_lm_ms = 0;
    };

    struct RecentLm {
        std::uint32_t seq = 0;
        std::uint32_t dt_ms = 0;
    };

    constexpr std::uint32_t min_dt_for_(double dist_mm) const noexcept {
        return static_cast<std::uint32_t>((dist_mm * 1000.0) / cfg_.max_speed_mm_s);
    }

    constexpr std::uint32_t max_dt_for_(double dist_mm) const noexcept {
        return static_cast<std::uint32_t>((dist_mm * 1000.0) / cfg_.min_speed_mm_s);
    }

    constexpr bool speed_in_range_(double v) const noexcept {
        return is_finite(v) && v >= cfg_.min_speed_mm_s && v <= cfg_.max_speed_mm_s;
    }

    constexpr void pop_lm_() noexcept {
        if (lm_count_ == 0) return;
        lm_head_ = (lm_head_ + 1) % QUEUE_CAP;
        --lm_count_;
    }

    constexpr void pop_pass_() noexcept {
        if (pass_count_ == 0) return;
        pass_head_ = (pass_head_ + 1) % QUEUE_CAP;
        --pass_count_;
    }

    constexpr void invalidate_lm_(std::uint32_t seq) noexcept {
        for (std::size_t i = 0; i < lm_count_; ++i) {
            LmEntry& e = lm_queue_[(lm_head_ + i) % QUEUE_CAP];
            if (e.seq == seq) e.valid = false;
        }
    }

    constexpr void attach_lm_to_pass_(std::uint32_t seq, std::uint32_t dt_ms) noexcept {
        for (std::size_t i = 0; i < pass_count_; ++i) {
            PassEntry& e = pass_queue_[(pass_head_ + i) % QUEUE_CAP];
            if (e.seq == seq) {
                e.dt_lm_ms = dt_ms;
                return;
            }
        }
    }

    constexpr void push_recent_lm_(std::uint32_t seq, std::uint32_t dt_ms) noexcept {
        if (recent_lm_count_ == QUEUE_CAP) {
            recent_lm_head_ = (recent_lm_head_ + 1) % QUEUE_CAP;
            --recent_lm_count_;
        }
        const std::size_t idx = (recent_lm_head_ + recent_lm_count_) % QUEUE_CAP;
        recent_lm_[idx] = RecentLm{seq, dt_ms};
        ++recent_lm_count_;
    }

    constexpr std::uint32_t take_recent_lm_(std::uint32_t seq) noexcept {
        for (std::size_t i = 0; i < recent_lm_count_; ++i) {
            const RecentLm& e = recent_lm_[(recent_lm_head_ + i) % QUEUE_CAP];
            if (e.seq == seq) return e.dt_ms;
        }
        return 0;
    }

    constexpr void push_speed_sample_(double raw_mm_s, double alpha, SpeedSource src) noexcept {
        const bool first_ref = (src == SpeedSource::TofPair && !had_ref_);
        if (first_ref) {
            had_ref_ = true;
            raw_ring_[0] = raw_mm_s;
            raw_ring_idx_ = 1;
            raw_ring_count_ = 1;
            current_speed_mm_s_ = raw_mm_s;
            has_speed_ = true;
        } else {
            raw_ring_[raw_ring_idx_] = raw_mm_s;
            raw_ring_idx_ = (raw_ring_idx_ + 1) % 3;
            if (raw_ring_count_ < 3) ++raw_ring_count_;

            double filtered = raw_mm_s;
            if (raw_ring_count_ == 3) {
                double tmp[3] = {raw_ring_[0], raw_ring_[1], raw_ring_[2]};
                filtered = median_of(tmp, 3);
            }

            if (!has_speed_) {
                current_speed_mm_s_ = filtered;
                has_speed_ = true;
            } else {
                current_speed_mm_s_ = (1.0 - alpha) * current_speed_mm_s_ + alpha * filtered;
            }
        }
        last_speed_mm_s_ = current_speed_mm_s_;
        has_last_speed_ = true;
        source_ = src;
        ++sample_count_;
    }

    BeltSpeedConfig cfg_;
    double d_eff_mm_;
    bool calibrated_ = false;
    bool had_ref_ = false;
    std::uint32_t next_seq_ = 0;

    LmEntry lm_queue_[QUEUE_CAP]{};
    std::size_t lm_head_ = 0;
    std::size_t lm_count_ = 0;

    PassEntry pass_queue_[QUEUE_CAP]{};
    std::size_t pass_head_ = 0;
    std::size_t pass_count_ = 0;

    RecentLm recent_lm_[QUEUE_CAP]{};
    std::size_t recent_lm_head_ = 0;
    std::size_t recent_lm_count_ = 0;

    bool has_active_tof1_ = false;
    std::uint32_t active_tof1_seq_ = 0;
    std::uint32_t active_tof1_t0_ = 0;
    bool has_tof1_end_ = false;
    std::uint32_t last_tof1_end_ms_ = 0;
    bool has_tof2_end_ = false;
    std::uint32_t last_tof2_end_ms_ = 0;

    double raw_ring_[3]{};
    std::size_t raw_ring_idx_ = 0;
    std::size_t raw_ring_count_ = 0;

    bool has_speed_ = false;
    double current_speed_mm_s_ = 0.0;
    bool has_last_speed_ = false;
    double last_speed_mm_s_ = 0.0;
    SpeedSource source_ = SpeedSource::Waiting;
    std::uint32_t sample_count_ = 0;
};

}  // namespace sorter_core
