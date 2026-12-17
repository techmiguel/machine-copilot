#pragma once

#include <cstdint>

namespace mc {

enum class MachineState : std::uint8_t {
    Off,
    Starting,
    Working,
};

const char* to_string(MachineState state) noexcept;

struct StateMachineConfig {
    double t_start_seconds = 0.0;
    double vibration_off_threshold_g = 0.0;
    double sound_off_threshold_dbfs = 0.0;
};

// The machine is off when both vibration RMS and sound level are below their
// learned thresholds. After off -> on it stays in starting for T_start
// seconds, then enters working. The thresholds and T_start are learned model
// parameters; the state machine itself does not adapt them.
class StateMachine {
  public:
    StateMachine() noexcept = default;
    explicit StateMachine(StateMachineConfig config) noexcept;

    void configure(StateMachineConfig config) noexcept;
    const StateMachineConfig& config() const noexcept;

    MachineState update(double vibration_rms_g, double sound_level_dbfs,
                        double timestamp_s) noexcept;
    void reset() noexcept;

    MachineState state() const noexcept;

  private:
    StateMachineConfig config_{};
    MachineState state_ = MachineState::Off;
    double starting_since_s_ = 0.0;
};

}  // namespace mc
