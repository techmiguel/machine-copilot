#pragma once

#include <cstdint>

namespace mc {

enum class MachineState : std::uint8_t {
    Off,
    Starting,
    Working,
};

const char* to_string(MachineState state) noexcept;

// Holds the current machine state. The transition rules are implemented in
// MC-C4; the skeleton starts in the off state.
class StateMachine {
  public:
    StateMachine() noexcept = default;

    MachineState state() const noexcept;

  private:
    MachineState state_ = MachineState::Off;
};

}  // namespace mc
