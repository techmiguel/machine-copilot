#pragma once

#include <array>
#include <atomic>
#include <cstdint>

#include "mc/core/features.hpp"
#include "mc/core/hints.hpp"
#include "mc/core/learner.hpp"
#include "mc/core/model.hpp"
#include "mc/core/state_machine.hpp"

namespace mc::app {

// Latest decision, copied out under a mutex by the web server and alerts.
struct Status {
    std::uint32_t decisions = 0;
    double uptime_s = 0.0;
    bool sensors_ok = false;
    bool model_ready = false;
    MachineState state = MachineState::Off;
    double distance = 0.0;
    double ewma = 0.0;
    double threshold_on = 0.0;
    double threshold_off = 0.0;
    bool alarm = false;
    std::uint8_t top_feature = kNoFeature;
    double top_z = 0.0;
    Hint hint = Hint::None;
    double rotation_hz = 0.0;
    float machine_c = 0.0F;
    float ambient_c = 0.0F;
    float battery_v = 0.0F;  // 0 = not measured
    LearnProgress learn{};
    FeatureVector features{};
};

Status status_snapshot();
void publish_status(const Status& status);

// Commands from the web server or the button to the decision task.
enum class LearnCommand : int { None = 0, Start = 1, Cancel = 2 };
void request_learn(LearnCommand command);
LearnCommand take_learn_request();

// Copy of the learned model for /api/signature.
bool model_snapshot(MachineModel& model);
void publish_model(const MachineModel& model, bool ready);

void init_shared();

// Wall-clock seconds, or 0 while the clock has not been set by SNTP.
std::uint32_t unix_time_now();

}  // namespace mc::app
