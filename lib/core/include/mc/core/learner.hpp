#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "mc/core/features.hpp"
#include "mc/core/model.hpp"
#include "mc/core/scorer.hpp"
#include "mc/core/state_machine.hpp"

namespace mc {

// Guided learning, one feature vector per second:
//
//   off_baseline  machine off for off_seconds -> off signature and the
//                 off/on thresholds
//   wait_start    waits for the first start
//   rotation      first run: skips rotation_skip_seconds, then takes the
//                 median of the per-second rotation estimates (skipped when
//                 fixed_rotation_hz > 0)
//   collecting    feature vectors with the learned rotation. The first
//                 start_window_seconds of every start are buffered; the rest
//                 is working data. Ends after min_starts recorded starts and
//                 min_working_seconds of working data. T_start is the last
//                 second, over the recorded starts, where the vibration RMS was
//                 more than tstart_sigma working standard deviations away from
//                 the working mean; buffered vectors before T_start feed the
//                 starting signature and the rest the working one.
//   validating    scores validation_seconds of on-time against the new model
//                 and sets T_on / T_off with derive_alarm_thresholds()
//   done          model() is ready to save
struct LearnerConfig {
    double off_seconds = 120.0;
    double rotation_skip_seconds = 10.0;
    double rotation_seconds = 30.0;
    double start_window_seconds = 60.0;
    double min_working_seconds = 1200.0;
    std::uint32_t min_starts = 3;
    double validation_seconds = 1800.0;
    double tstart_sigma = 3.0;
    double fixed_rotation_hz = 0.0;
    OffThresholdConfig off{};
    ScorerConfig scorer{};
};

enum class LearnPhase : std::uint8_t {
    Idle,
    OffBaseline,
    WaitStart,
    Rotation,
    Collecting,
    Validating,
    Done,
    Failed,
};

const char* to_string(LearnPhase phase) noexcept;

struct LearnInput {
    double timestamp_s = 0.0;
    FeatureVector features{};
    // True when the vibration features were computed with rotation_hz().
    bool rotation_valid = false;
    // Per-second estimate from estimate_rotation_hz(); <= 0 when unavailable.
    double rotation_estimate_hz = 0.0;
};

struct LearnProgress {
    LearnPhase phase = LearnPhase::Idle;
    double phase_seconds = 0.0;
    std::uint32_t starts = 0;
    double working_seconds = 0.0;
    double validation_seconds = 0.0;
    double rotation_hz = 0.0;
};

class Learner {
  public:
    explicit Learner(LearnerConfig config = {});

    void start(double timestamp_s);
    void cancel() noexcept;
    void add(const LearnInput& input);

    LearnPhase phase() const noexcept { return phase_; }
    bool active() const noexcept;
    // Rotation frequency to use for the vibration features; 0 until known.
    double rotation_hz() const noexcept { return rotation_hz_; }
    LearnProgress progress() const noexcept;
    const MachineModel& model() const noexcept { return model_; }
    const LearnerConfig& config() const noexcept { return config_; }

  private:
    struct StartRecord {
        std::vector<float> rms;
        std::vector<float> since_s;
        std::vector<std::array<float, kFeatureCount>> features;
    };

    void enter(LearnPhase phase, double timestamp_s);
    void finish_collecting(double timestamp_s);
    double estimate_t_start() const;
    void set_rotation(double hz, double timestamp_s);

    LearnerConfig config_;
    LearnPhase phase_ = LearnPhase::Idle;
    double phase_since_s_ = 0.0;
    double last_timestamp_s_ = 0.0;
    MachineModel model_;
    StateMachine detector_;
    bool on_ = false;
    double on_since_s_ = 0.0;
    bool start_recorded_ = false;
    double rotation_hz_ = 0.0;
    std::vector<double> rotation_estimates_;
    std::vector<StartRecord> starts_;
    std::uint32_t start_count_ = 0;
    double working_seconds_ = 0.0;
    std::vector<double> validation_scores_;
};

}  // namespace mc
