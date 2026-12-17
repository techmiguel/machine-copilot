#include "app.hpp"

#include "esp_dsp.h"
#include "esp_log.h"
#include "mc/core/state_machine.hpp"

namespace mc::app {
namespace {

constexpr const char* kTag = "mc-app";

}  // namespace

void run() {
    const mc::StateMachine machine;

    ESP_LOGI(kTag, "boot: skeleton ready");
    ESP_LOGI(kTag, "machine state: %s", mc::to_string(machine.state()));
#if defined(MC_RAW_MODE)
    ESP_LOGI(kTag, "raw capture variant selected");
#else
    ESP_LOGI(kTag, "sensor and decision tasks are not implemented yet");
#endif

    // ESP-DSP is available through src/idf_component.yml. FFT processing is
    // added in MC-C3.
}

}  // namespace mc::app
