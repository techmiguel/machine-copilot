#include "mc/core/learner.hpp"

#include <algorithm>
#include <cmath>

#include "mc/core/signature.hpp"

namespace mc {
namespace {

// Relative and absolute floors for the working RMS spread used by T_start,
// so a very steady machine does not turn every small wobble into "starting".
constexpr double kTStartRelativeSigmaFloor = 0.05;
constexpr double kTStartAbsoluteSigmaFloor = 1e-4;
// Starts buffered beyond the minimum, in case a start is aborted.
constexpr std::size_t kExtraStartSlots = 2;

FeatureVector to_vector(const std::array<float, kFeatureCount>& values) {
    FeatureVector vector{};
    for (std::size_t index = 0; index < kFeatureCount; ++index) {
        vector[index] = static_cast<double>(values[index]);
    }
    return vector;
}

}  // namespace

const char* to_string(LearnPhase phase) noexcept {
    switch (phase) {
        case LearnPhase::Idle:
            return "idle";
        case LearnPhase::OffBaseline:
            return "off_baseline";
        case LearnPhase::WaitStart:
            return "wait_start";
        case LearnPhase::Rotation:
            return "rotation";
        case LearnPhase::Collecting:
            return "collecting";
        case LearnPhase::Validating:
            return "validating";
        case LearnPhase::Done:
            return "done";
        case LearnPhase::Failed:
            return "failed";
    }
    return "idle";
}

Learner::Learner(LearnerConfig config) : config_(config) {}

bool Learner::active() const noexcept {
    return phase_ != LearnPhase::Idle && phase_ != LearnPhase::Done &&
           phase_ != LearnPhase::Failed;
}

void Learner::enter(LearnPhase phase, double timestamp_s) {
    phase_ = phase;
    phase_since_s_ = timestamp_s;
}

void Learner::start(double timestamp_s) {
    model_ = make_empty_model();
    detector_ = StateMachine();
    on_ = false;
    on_since_s_ = 0.0;
    start_recorded_ = false;
    rotation_hz_ = 0.0;
    rotation_estimates_.clear();
    starts_.clear();
    start_count_ = 0;
    working_seconds_ = 0.0;
    validation_scores_.clear();
    last_timestamp_s_ = timestamp_s;
    enter(LearnPhase::OffBaseline, timestamp_s);
}

void Learner::cancel() noexcept {
    starts_.clear();
    rotation_estimates_.clear();
    validation_scores_.clear();
    phase_ = LearnPhase::Idle;
}

void Learner::set_rotation(double hz, double timestamp_s) {
    rotation_hz_ = hz;
    for (Signature& signature : model_.signatures) {
        signature.rotation_frequency_hz = static_cast<float>(hz);
    }
    rotation_estimates_.clear();
    enter(LearnPhase::Collecting, timestamp_s);
}

LearnProgress Learner::progress() const noexcept {
    LearnProgress progress;
    progress.phase = phase_;
    progress.phase_seconds = last_timestamp_s_ - phase_since_s_;
    progress.starts = start_count_;
    progress.working_seconds = working_seconds_;
    progress.validation_seconds =
        static_cast<double>(validation_scores_.size());
    progress.rotation_hz = rotation_hz_;
    return progress;
}

void Learner::add(const LearnInput& input) {
    if (!active()) {
        return;
    }
    const double now = input.timestamp_s;
    last_timestamp_s_ = now;
    const FeatureVector& features = input.features;

    if (phase_ == LearnPhase::OffBaseline) {
        Signature& off = model_.signature(MachineState::Off);
        signature_add(off, features);
        if (static_cast<double>(off.features[0].samples) <
            config_.off_seconds) {
            return;
        }
        OffThresholds thresholds;
        if (!derive_off_thresholds(off, config_.off, thresholds)) {
            enter(LearnPhase::Failed, now);
            return;
        }
        model_.off_vibration_threshold_g = thresholds.vibration_g;
        model_.off_sound_threshold_dbfs = thresholds.sound_dbfs;
        StateMachineConfig detector_config;
        detector_config.vibration_off_threshold_g = thresholds.vibration_g;
        detector_config.sound_off_threshold_dbfs = thresholds.sound_dbfs;
        detector_.configure(detector_config);
        detector_.reset();
        enter(LearnPhase::WaitStart, now);
        return;
    }

    const MachineState state =
        detector_.update(features[kVibrationRmsFeature],
                         features[kAudioTotalLevelFeature], now);
    const bool now_on = state != MachineState::Off;
    if (now_on && !on_) {
        on_since_s_ = now;
        start_recorded_ = false;
        if (phase_ == LearnPhase::Collecting) {
            ++start_count_;
            if (starts_.size() < config_.min_starts + kExtraStartSlots) {
                starts_.emplace_back();
                start_recorded_ = true;
            }
        }
    }
    on_ = now_on;

    switch (phase_) {
        case LearnPhase::WaitStart:
            if (on_) {
                if (config_.fixed_rotation_hz > 0.0) {
                    set_rotation(config_.fixed_rotation_hz, now);
                } else {
                    enter(LearnPhase::Rotation, now);
                }
            }
            break;

        case LearnPhase::Rotation: {
            if (!on_) {
                rotation_estimates_.clear();
                enter(LearnPhase::WaitStart, now);
                break;
            }
            if (now - on_since_s_ >= config_.rotation_skip_seconds &&
                input.rotation_estimate_hz > 0.0) {
                rotation_estimates_.push_back(input.rotation_estimate_hz);
            }
            const double needed =
                config_.rotation_seconds - config_.rotation_skip_seconds;
            if (static_cast<double>(rotation_estimates_.size()) >= needed &&
                !rotation_estimates_.empty()) {
                std::vector<double> sorted = rotation_estimates_;
                std::nth_element(sorted.begin(),
                                 sorted.begin() + sorted.size() / 2,
                                 sorted.end());
                set_rotation(sorted[sorted.size() / 2], now);
            }
            break;
        }

        case LearnPhase::Collecting: {
            if (!input.rotation_valid) {
                break;
            }
            if (!on_) {
                signature_add(model_.signature(MachineState::Off), features);
                break;
            }
            const double since = now - on_since_s_;
            if (since < config_.start_window_seconds) {
                if (start_recorded_) {
                    StartRecord& record = starts_.back();
                    std::array<float, kFeatureCount> values{};
                    for (std::size_t index = 0; index < kFeatureCount;
                         ++index) {
                        values[index] = static_cast<float>(features[index]);
                    }
                    record.rms.push_back(
                        static_cast<float>(features[kVibrationRmsFeature]));
                    record.since_s.push_back(static_cast<float>(since));
                    record.features.push_back(values);
                }
            } else {
                signature_add(model_.signature(MachineState::Working),
                              features);
                working_seconds_ += 1.0;
            }
            if (start_count_ >= config_.min_starts &&
                working_seconds_ >= config_.min_working_seconds) {
                finish_collecting(now);
            }
            break;
        }

        case LearnPhase::Validating: {
            if (!input.rotation_valid || state == MachineState::Off) {
                break;
            }
            const Signature& signature = model_.signature(state);
            if (signature.features[0].samples == 0U) {
                break;
            }
            const Scorer scorer(config_.scorer);
            validation_scores_.push_back(
                scorer.score(signature, features).distance);
            if (static_cast<double>(validation_scores_.size()) >=
                config_.validation_seconds) {
                AlarmThresholds thresholds;
                if (!derive_alarm_thresholds(validation_scores_.data(),
                                             validation_scores_.size(),
                                             thresholds)) {
                    enter(LearnPhase::Failed, now);
                    break;
                }
                model_.threshold_on = thresholds.threshold_on;
                model_.threshold_off = thresholds.threshold_off;
                validation_scores_.clear();
                validation_scores_.shrink_to_fit();
                enter(LearnPhase::Done, now);
            }
            break;
        }

        default:
            break;
    }
}

double Learner::estimate_t_start() const {
    const FeatureStats& rms =
        model_.signature(MachineState::Working).features[kVibrationRmsFeature];
    const double sigma = std::max(
        {std::sqrt(rms.variance), kTStartRelativeSigmaFloor * std::abs(rms.mean),
         kTStartAbsoluteSigmaFloor});
    double t_start = 0.0;
    for (const StartRecord& record : starts_) {
        for (std::size_t index = 0; index < record.rms.size(); ++index) {
            if (std::abs(static_cast<double>(record.rms[index]) - rms.mean) >
                config_.tstart_sigma * sigma) {
                t_start = std::max(
                    t_start, static_cast<double>(record.since_s[index]) + 1.0);
            }
        }
    }
    return std::min(t_start, config_.start_window_seconds);
}

void Learner::finish_collecting(double timestamp_s) {
    const double t_start = estimate_t_start();
    for (const StartRecord& record : starts_) {
        for (std::size_t index = 0; index < record.features.size(); ++index) {
            const MachineState target =
                static_cast<double>(record.since_s[index]) < t_start
                    ? MachineState::Starting
                    : MachineState::Working;
            signature_add(model_.signature(target),
                          to_vector(record.features[index]));
        }
    }
    starts_.clear();
    starts_.shrink_to_fit();
    model_.t_start_seconds = t_start;

    StateMachineConfig detector_config = detector_.config();
    detector_config.t_start_seconds = t_start;
    // configure() keeps the current state, so a running machine stays in
    // working instead of replaying a start.
    detector_.configure(detector_config);
    validation_scores_.reserve(
        static_cast<std::size_t>(config_.validation_seconds));
    enter(LearnPhase::Validating, timestamp_s);
}

}  // namespace mc
