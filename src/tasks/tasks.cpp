#include "tasks.hpp"

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

namespace mc::tasks {
namespace {

constexpr const char* kTag = "mc-tasks";

[[noreturn]] void finish_unimplemented(const char* name) {
    ESP_LOGW(kTag, "%s is not implemented yet", name);
    vTaskDelete(nullptr);
}

}  // namespace

void audio_task(void* argument) {
    (void)argument;
    finish_unimplemented("audio_task");
}

void vib_task(void* argument) {
    (void)argument;
    finish_unimplemented("vib_task");
}

void temp_task(void* argument) {
    (void)argument;
    finish_unimplemented("temp_task");
}

void decision_task(void* argument) {
    (void)argument;
    finish_unimplemented("decision_task");
}

void storage_task(void* argument) {
    (void)argument;
    finish_unimplemented("storage_task");
}

void net_task(void* argument) {
    (void)argument;
    finish_unimplemented("net_task");
}

}  // namespace mc::tasks
