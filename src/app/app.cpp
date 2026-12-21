#include "app.hpp"

#if defined(MC_RAW_MODE)
#include "raw/raw_capture.hpp"
#else
#include "app/alert.hpp"
#include "app/decision.hpp"
#include "app/net.hpp"
#include "app/notify.hpp"
#include "app/shared.hpp"
#include "app/storage.hpp"
#include "app/web.hpp"
#include "esp_log.h"
#endif

namespace mc::app {

void run() {
#if defined(MC_RAW_MODE)
    mc::raw_capture::run();
#else
    constexpr const char* kTag = "mc-app";
    init_shared();
    if (!storage_init()) {
        ESP_LOGE(kTag, "storage init failed: history and events are not kept");
    }
    const Config config = config_load();

    // Local decision and alerts first: they never wait for the network.
    if (!start_decision(config)) {
        ESP_LOGE(kTag, "decision pipeline failed to start");
    }
    if (!start_alerts(config.buzzer)) {
        ESP_LOGE(kTag, "alert task failed to start");
    }
    if (!start_network(config) || !start_web(config) || !start_notify(config)) {
        ESP_LOGE(kTag, "network, web server or alerts failed to start");
    }
    ESP_LOGI(kTag, "running");
#endif
}

}  // namespace mc::app
