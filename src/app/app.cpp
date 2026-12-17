#include "app.hpp"

#if defined(MC_RAW_MODE)
#include "raw/raw_capture.hpp"
#else
#include "esp_dsp.h"
#include "esp_log.h"
#include "mc/core/state_machine.hpp"
#endif

namespace mc::app {

void run() {
#if defined(MC_RAW_MODE)
    mc::raw_capture::run();
#else
    constexpr const char* kTag = "mc-app";
    const mc::StateMachine machine;

    ESP_LOGI(kTag, "boot: skeleton ready");
    ESP_LOGI(kTag, "machine state: %s", mc::to_string(machine.state()));
    ESP_LOGI(kTag, "sensor and decision tasks are not implemented yet");

    // ESP-DSP is available through src/idf_component.yml. FFT processing is
    // added in MC-C3.
#endif
}

}  // namespace mc::app
