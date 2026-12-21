#pragma once

#include "app/storage.hpp"

namespace mc::app {

// Panel and JSON API. Until an admin password exists only the setup page
// and POST /api/setup answer; after that every route needs HTTP Basic auth
// (user "admin").
bool start_web(const Config& config);

extern const char kPanelHtml[];
extern const char kSetupHtml[];

}  // namespace mc::app
