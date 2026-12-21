#pragma once

#include "app/storage.hpp"

namespace mc::app {

bool start_decision(const Config& config);
// Applies a new mains frequency / fixed rotation to the next learning run.
void decision_update_config(const Config& config);

}  // namespace mc::app
