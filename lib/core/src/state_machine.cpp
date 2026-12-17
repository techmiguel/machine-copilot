#include "mc/core/state_machine.hpp"

namespace mc {

const char* to_string(MachineState state) noexcept {
    switch (state) {
        case MachineState::Off:
            return "off";
        case MachineState::Starting:
            return "starting";
        case MachineState::Working:
            return "working";
    }
    return "unknown";
}

StateMachine::StateMachine(StateMachineConfig config) noexcept
    : config_(config) {}

void StateMachine::configure(StateMachineConfig config) noexcept {
    config_ = config;
}

const StateMachineConfig& StateMachine::config() const noexcept {
    return config_;
}

MachineState StateMachine::update(double vibration_rms_g,
                                  double sound_level_dbfs,
                                  double timestamp_s) noexcept {
    const bool off =
        vibration_rms_g < config_.vibration_off_threshold_g &&
        sound_level_dbfs < config_.sound_off_threshold_dbfs;
    if (off) {
        state_ = MachineState::Off;
        starting_since_s_ = 0.0;
        return state_;
    }

    if (state_ == MachineState::Off) {
        if (config_.t_start_seconds <= 0.0) {
            state_ = MachineState::Working;
        } else {
            state_ = MachineState::Starting;
            starting_since_s_ = timestamp_s;
        }
    } else if (state_ == MachineState::Starting &&
               timestamp_s - starting_since_s_ >=
                   config_.t_start_seconds) {
        state_ = MachineState::Working;
    }
    return state_;
}

void StateMachine::reset() noexcept {
    state_ = MachineState::Off;
    starting_since_s_ = 0.0;
}

MachineState StateMachine::state() const noexcept {
    return state_;
}

}  // namespace mc
