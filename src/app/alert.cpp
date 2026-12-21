#include "app/alert.hpp"

#include <atomic>
#include <cstdint>

#include "app/shared.hpp"
#include "app/storage.hpp"
#include "board/pins.hpp"
#include "driver/gpio.h"
#include "esp_log.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

namespace mc::app {
namespace {

constexpr const char* kTag = "mc-alert";
constexpr std::uint32_t kTickMs = 50;
constexpr std::uint32_t kLearnHoldMs = 3000;
constexpr std::uint32_t kResetHoldMs = 10000;
constexpr std::uint32_t kReminderMs = 60000;

std::atomic<bool> g_buzzer_enabled{true};

void beep(int count) {
    if (!g_buzzer_enabled.load()) {
        return;
    }
    for (int index = 0; index < count; ++index) {
        gpio_set_level(board::kBuzzer, 1);
        vTaskDelay(pdMS_TO_TICKS(150));
        gpio_set_level(board::kBuzzer, 0);
        vTaskDelay(pdMS_TO_TICKS(150));
    }
}

void alert_task(void*) {
    bool was_alarm = false;
    std::uint32_t since_reminder_ms = 0;
    std::uint32_t phase_ms = 0;
    std::uint32_t pressed_ms = 0;

    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(kTickMs));
        phase_ms += kTickMs;
        const Status status = status_snapshot();

        bool led = false;
        if (status.alarm) {
            led = true;
        } else if (status.learn.phase != LearnPhase::Idle &&
                   status.learn.phase != LearnPhase::Done &&
                   status.learn.phase != LearnPhase::Failed) {
            led = (phase_ms / 500U) % 2U == 0U;
        } else if (!status.model_ready) {
            led = phase_ms % 3000U < 100U;
        }
        gpio_set_level(board::kStatusLed, led ? 1 : 0);

        if (status.alarm && !was_alarm) {
            beep(3);
            since_reminder_ms = 0;
        } else if (status.alarm) {
            since_reminder_ms += kTickMs;
            if (since_reminder_ms >= kReminderMs) {
                beep(1);
                since_reminder_ms = 0;
            }
        }
        was_alarm = status.alarm;

        if (gpio_get_level(board::kButton) == 0) {
            pressed_ms += kTickMs;
            if (pressed_ms == kResetHoldMs) {
                ESP_LOGW(kTag, "button held 10 s: forgetting Wi-Fi and admin password");
                beep(2);
                config_reset();
                esp_restart();
            }
        } else {
            if (pressed_ms >= kLearnHoldMs && pressed_ms < kResetHoldMs) {
                const bool learning = status.learn.phase != LearnPhase::Idle &&
                                      status.learn.phase != LearnPhase::Done &&
                                      status.learn.phase != LearnPhase::Failed;
                request_learn(learning ? LearnCommand::Cancel : LearnCommand::Start);
                ESP_LOGI(kTag, "button: %s learning", learning ? "cancel" : "start");
                beep(1);
            }
            pressed_ms = 0;
        }
    }
}

}  // namespace

void set_buzzer_enabled(bool enabled) {
    g_buzzer_enabled.store(enabled);
}

bool start_alerts(bool buzzer_enabled) {
    set_buzzer_enabled(buzzer_enabled);
    gpio_config_t outputs{};
    outputs.pin_bit_mask = (1ULL << board::kBuzzer) | (1ULL << board::kStatusLed);
    outputs.mode = GPIO_MODE_OUTPUT;
    gpio_config(&outputs);
    gpio_set_level(board::kBuzzer, 0);
    gpio_set_level(board::kStatusLed, 0);

    gpio_config_t button{};
    button.pin_bit_mask = 1ULL << board::kButton;
    button.mode = GPIO_MODE_INPUT;
    button.pull_up_en = GPIO_PULLUP_ENABLE;
    gpio_config(&button);

    return xTaskCreatePinnedToCore(alert_task, "alert", 4096, nullptr, 3,
                                   nullptr, 0) == pdPASS;
}

}  // namespace mc::app
