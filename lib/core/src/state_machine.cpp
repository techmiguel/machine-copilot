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

MachineState StateMachine::state() const noexcept {
    return state_;
}

}  // namespace mc
