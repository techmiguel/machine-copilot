#include "app/shared.hpp"

#include <ctime>
#include <memory>

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

namespace mc::app {
namespace {

SemaphoreHandle_t g_mutex = nullptr;
Status g_status;
// Kept on the heap: the model is ~1.5 KB and only one copy is shared.
std::unique_ptr<MachineModel> g_model;
bool g_model_ready = false;
std::atomic<int> g_learn_request{0};

// 2025-01-01: anything earlier means SNTP has not set the clock yet.
constexpr std::time_t kClockValidAfter = 1735689600;

class Lock {
  public:
    Lock() { xSemaphoreTake(g_mutex, portMAX_DELAY); }
    ~Lock() { xSemaphoreGive(g_mutex); }
};

}  // namespace

void init_shared() {
    g_mutex = xSemaphoreCreateMutex();
    g_model = std::make_unique<MachineModel>();
}

Status status_snapshot() {
    Lock lock;
    return g_status;
}

void publish_status(const Status& status) {
    Lock lock;
    g_status = status;
}

void request_learn(LearnCommand command) {
    g_learn_request.store(static_cast<int>(command));
}

LearnCommand take_learn_request() {
    return static_cast<LearnCommand>(g_learn_request.exchange(0));
}

bool model_snapshot(MachineModel& model) {
    Lock lock;
    model = *g_model;
    return g_model_ready;
}

void publish_model(const MachineModel& model, bool ready) {
    Lock lock;
    *g_model = model;
    g_model_ready = ready;
}

std::uint32_t unix_time_now() {
    const std::time_t now = std::time(nullptr);
    return now >= kClockValidAfter ? static_cast<std::uint32_t>(now) : 0U;
}

}  // namespace mc::app
