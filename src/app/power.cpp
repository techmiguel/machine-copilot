#include "app/power.hpp"

#include <algorithm>

#include "app/decision.hpp"
#include "app/net.hpp"
#include "app/notify.hpp"
#include "app/sensing.hpp"
#include "app/shared.hpp"
#include "board/pins.hpp"
#include "esp_attr.h"
#include "esp_log.h"
#include "esp_sleep.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

namespace mc::app {
namespace {

constexpr const char* kTag = "mc-power";
constexpr std::int64_t kSetupWindowUs = 10LL * 60LL * 1000000LL;
constexpr std::int64_t kMeasureSlackUs = 5LL * 1000000LL;
constexpr std::int64_t kNetworkBudgetUs = 45LL * 1000000LL;
constexpr std::int64_t kMqttStateUs = 12LL * 1000000LL;  // one state publish
constexpr std::uint32_t kSyncPeriodS = 3600;

SemaphoreHandle_t g_mutex = nullptr;
Config g_config;
bool g_network_up = false;
RTC_DATA_ATTR std::uint32_t g_wakes_since_sync = 0;

Config config_copy() {
    xSemaphoreTake(g_mutex, portMAX_DELAY);
    Config copy = g_config;
    xSemaphoreGive(g_mutex);
    return copy;
}

bool learning(const Status& status) {
    return status.learn.phase != LearnPhase::Idle &&
           status.learn.phase != LearnPhase::Done &&
           status.learn.phase != LearnPhase::Failed;
}

void sleep_now(const Config& config, std::int64_t awake_since_us) {
    const Status status = status_snapshot();
    // A running machine keeps the motion interrupt asserted, so motion wake
    // is only armed when the machine was off: it then catches the next start.
    bool motion = status.model_ready && status.state == MachineState::Off;
    if (!sensing_prepare_sleep(motion, config.motion_threshold)) {
        ESP_LOGW(kTag, "IMU did not take its sleep setup; timer wake only");
        motion = false;
    }
    if (g_network_up) {
        esp_wifi_stop();
    }
    const std::int64_t awake_us = esp_timer_get_time() - awake_since_us;
    const std::int64_t period_us = static_cast<std::int64_t>(config.cycle_s) * 1000000LL;
    const std::int64_t sleep_us = std::max<std::int64_t>(1000000LL, period_us - awake_us);
    esp_sleep_enable_timer_wakeup(static_cast<std::uint64_t>(sleep_us));
    if (motion) {
        esp_sleep_enable_ext0_wakeup(board::kImuInt, 1);
    }
    ESP_LOGI(kTag, "deep sleep %lld s%s (awake %lld ms, state %s, alarm %d)",
             sleep_us / 1000000LL, motion ? " or motion" : "", awake_us / 1000LL,
             to_string(status.state), status.alarm ? 1 : 0);
    vTaskDelay(pdMS_TO_TICKS(50));  // let the log drain
    esp_deep_sleep_start();
}

void power_task(void* argument) {
    const bool woke = argument != nullptr;
    const std::int64_t start_us = esp_timer_get_time();

    if (!woke) {
        // Power-on: stay reachable for the setup window.
        while (esp_timer_get_time() - start_us < kSetupWindowUs) {
            vTaskDelay(pdMS_TO_TICKS(1000));
        }
    }

    for (;;) {
        const Config config = config_copy();
        if (!config.power_cycle) {
            vTaskDelay(pdMS_TO_TICKS(1000));  // switched to continuous meanwhile
            continue;
        }
        const Status status = status_snapshot();
        if (learning(status)) {
            vTaskDelay(pdMS_TO_TICKS(1000));  // learning needs continuous data
            continue;
        }
        const std::int64_t window_start = esp_timer_get_time();
        const std::uint32_t first_decision = status.decisions;
        while (status_snapshot().decisions - first_decision < config.measure_s &&
               esp_timer_get_time() - window_start <
                   static_cast<std::int64_t>(config.measure_s) * 1000000LL + kMeasureSlackUs) {
            vTaskDelay(pdMS_TO_TICKS(200));
        }
        if (learning(status_snapshot())) {
            continue;
        }
        decision_flush_history();
        vTaskDelay(pdMS_TO_TICKS(1500));  // one more decision writes it

        const std::uint32_t sync_every = std::max<std::uint32_t>(1, kSyncPeriodS / config.cycle_s);
        const bool sync_due = ++g_wakes_since_sync >= sync_every;
        if (notify_has_pending(config) || (sync_due && woke)) {
            if (!g_network_up) {
                g_network_up = start_network(config) && start_notify(config);
            }
            const std::int64_t net_start = esp_timer_get_time();
            while (esp_timer_get_time() - net_start < kNetworkBudgetUs) {
                const bool delivered = network_connected() && !notify_has_pending(config);
                const bool mqtt_done = config.mqtt_uri.empty() ||
                                       esp_timer_get_time() - net_start > kMqttStateUs;
                if (delivered && mqtt_done) {
                    break;
                }
                vTaskDelay(pdMS_TO_TICKS(500));
            }
            g_wakes_since_sync = 0;
        }
        sleep_now(config, woke ? 0 : window_start);
    }
}

}  // namespace

bool woke_from_deep_sleep() {
    const esp_sleep_wakeup_cause_t cause = esp_sleep_get_wakeup_cause();
    return cause == ESP_SLEEP_WAKEUP_TIMER || cause == ESP_SLEEP_WAKEUP_EXT0;
}

void power_update_config(const Config& config) {
    if (g_mutex == nullptr) {
        return;
    }
    xSemaphoreTake(g_mutex, portMAX_DELAY);
    g_config = config;
    xSemaphoreGive(g_mutex);
}

bool start_power(const Config& config, bool network_up) {
    g_mutex = xSemaphoreCreateMutex();
    g_config = config;
    g_network_up = network_up;
    const bool woke = woke_from_deep_sleep();
    if (woke) {
        ESP_LOGI(kTag, "woke by %s",
                 esp_sleep_get_wakeup_cause() == ESP_SLEEP_WAKEUP_EXT0 ? "motion" : "timer");
    }
    return xTaskCreatePinnedToCore(power_task, "power", 4096,
                                   woke ? reinterpret_cast<void*>(1) : nullptr, 2,
                                   nullptr, 0) == pdPASS;
}

}  // namespace mc::app
