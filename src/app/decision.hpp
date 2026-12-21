#pragma once

#include "app/storage.hpp"

namespace mc::app {

// log_boot: false after a deep-sleep wake, so cycle mode does not log (and
// send) a boot event every few minutes.
bool start_decision(const Config& config, bool log_boot);
// Applies a new mains frequency / fixed rotation to the next learning run.
void decision_update_config(const Config& config);
// Writes the pending history record now (cycle mode, before deep sleep).
void decision_flush_history();

}  // namespace mc::app
