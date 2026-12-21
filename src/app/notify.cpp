#include "app/notify.hpp"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <iterator>
#include <utility>
#include <cstdio>
#include <vector>

#include "app/net.hpp"
#include "app/shared.hpp"
#include "esp_crt_bundle.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "mc/core/alert_text.hpp"
#include "mqtt_client.h"

namespace mc::app {
namespace {

constexpr const char* kTag = "mc-notify";
constexpr TickType_t kLoopPeriod = pdMS_TO_TICKS(2000);
constexpr std::uint32_t kStateEveryLoops = 5;  // MQTT state every 10 s
constexpr std::size_t kMaxBatch = 32;
constexpr const char* kTelegramCursor = "telegram";
constexpr const char* kMqttCursor = "mqtt";

SemaphoreHandle_t g_mutex = nullptr;
Config g_config;
std::atomic<bool> g_test_requested{false};
std::atomic<bool> g_mqtt_connected{false};
esp_mqtt_client_handle_t g_mqtt = nullptr;
std::string g_mqtt_started_uri;
std::string g_mqtt_key = "\n\n";  // matches an empty configuration
std::string g_base;  // machine-copilot/<id>
std::string g_node;  // mc_<id>
char g_telegram_result[48] = "off";

Config config_copy() {
    xSemaphoreTake(g_mutex, portMAX_DELAY);
    Config copy = g_config;
    xSemaphoreGive(g_mutex);
    return copy;
}

void set_telegram_result(const char* text) {
    xSemaphoreTake(g_mutex, portMAX_DELAY);
    std::snprintf(g_telegram_result, sizeof(g_telegram_result), "%s", text);
    xSemaphoreGive(g_mutex);
}

std::string url_encode(const std::string& text) {
    std::string out;
    char escape[4];
    for (const char character : text) {
        const auto byte = static_cast<unsigned char>(character);
        if (std::isalnum(byte) || character == '-' || character == '_' ||
            character == '.' || character == '~') {
            out.push_back(character);
        } else {
            std::snprintf(escape, sizeof(escape), "%%%02X", byte);
            out += escape;
        }
    }
    return out;
}

enum class SendResult { Sent, Retry, Drop };

SendResult telegram_send(const Config& config, const std::string& text) {
    const std::string url =
        "https://api.telegram.org/bot" + config.telegram_token + "/sendMessage";
    const std::string body = "chat_id=" + url_encode(config.telegram_chat) +
                             "&text=" + url_encode(text);
    esp_http_client_config_t http{};
    http.url = url.c_str();
    http.method = HTTP_METHOD_POST;
    http.timeout_ms = 10000;
    http.crt_bundle_attach = esp_crt_bundle_attach;
    esp_http_client_handle_t client = esp_http_client_init(&http);
    if (client == nullptr) {
        return SendResult::Retry;
    }
    esp_http_client_set_header(client, "Content-Type",
                               "application/x-www-form-urlencoded");
    esp_http_client_set_post_field(client, body.c_str(),
                                   static_cast<int>(body.size()));
    const esp_err_t error = esp_http_client_perform(client);
    const int status = esp_http_client_get_status_code(client);
    esp_http_client_cleanup(client);

    char result[48];
    if (error != ESP_OK) {
        std::snprintf(result, sizeof(result), "error %s", esp_err_to_name(error));
        set_telegram_result(result);
        return SendResult::Retry;
    }
    std::snprintf(result, sizeof(result), "http %d", status);
    set_telegram_result(status == 200 ? "ok" : result);
    if (status == 200) {
        return SendResult::Sent;
    }
    // 429 and 5xx are worth retrying; other 4xx (bad token or chat) are not.
    return status == 429 || status >= 500 ? SendResult::Retry : SendResult::Drop;
}

bool collect_event(const RecordBytes& record, void* context) {
    auto& events = *static_cast<std::vector<EventEntry>*>(context);
    EventEntry event;
    if (decode_event(record, event)) {
        events.push_back(event);
    }
    return true;
}

// Events with sequence >= cursor, oldest first.
std::vector<EventEntry> pending_events(std::uint32_t cursor) {
    std::vector<EventEntry> events;
    const std::uint32_t next = events_next_sequence();
    if (next <= cursor) {
        return events;
    }
    const std::size_t wanted = std::min<std::size_t>(next - cursor, kMaxBatch);
    events_latest(wanted, collect_event, &events);
    events.erase(std::remove_if(events.begin(), events.end(),
                                [cursor](const EventEntry& event) {
                                    return event.sequence < cursor;
                                }),
                 events.end());
    std::reverse(events.begin(), events.end());
    return events;
}

std::uint32_t load_cursor(const char* channel) {
    std::uint32_t cursor = 0;
    if (!delivery_cursor_load(channel, cursor)) {
        // First time this channel is on: do not replay the whole log.
        cursor = events_next_sequence();
        delivery_cursor_save(channel, cursor);
    }
    return cursor;
}

double current_threshold() {
    return status_snapshot().threshold_on;
}

void deliver_telegram(const Config& config) {
    if (config.telegram_token.empty() || config.telegram_chat.empty()) {
        set_telegram_result("off");
        return;
    }
    if (!network_connected()) {
        return;
    }
    std::uint32_t cursor = load_cursor(kTelegramCursor);
    for (const EventEntry& event : pending_events(cursor)) {
        if (event_is_alert(event.type)) {
            const SendResult result = telegram_send(
                config, alert_text(event, device_id(), current_threshold()));
            if (result == SendResult::Retry) {
                break;
            }
            if (result == SendResult::Drop) {
                ESP_LOGW(kTag, "Telegram rejected event %lu; check token and chat id",
                         static_cast<unsigned long>(event.sequence));
            }
        }
        cursor = event.sequence + 1;
        delivery_cursor_save(kTelegramCursor, cursor);
    }
}

std::string discovery(const char* object, const char* name,
                      const char* template_text, const char* extra) {
    return std::string("{\"name\":\"") + name + "\",\"unique_id\":\"" + g_node + "_" +
           object + "\",\"state_topic\":\"" + g_base + "/state\",\"value_template\":\"" +
           template_text + "\",\"availability_topic\":\"" + g_base +
           "/availability\",\"device\":{\"identifiers\":[\"" + g_node +
           "\"],\"name\":\"machine-copilot " + device_id() +
           "\",\"model\":\"machine-copilot v1\"}" + extra + "}";
}

void publish_discovery() {
    struct Entity {
        const char* component;
        const char* object;
        const char* name;
        const char* value;
        const char* extra;
    };
    const Entity entities[] = {
        {"sensor", "drift", "Drift score", "{{ value_json.ewma }}",
         ",\"state_class\":\"measurement\""},
        {"binary_sensor", "alarm", "Alarm",
         "{{ 'ON' if value_json.alarm else 'OFF' }}", ",\"device_class\":\"problem\""},
        {"sensor", "state", "Machine state", "{{ value_json.state }}", ""},
        {"sensor", "hint", "Hint", "{{ value_json.hint }}", ""},
        {"sensor", "machine_temp", "Machine temperature", "{{ value_json.machine_c }}",
         ",\"device_class\":\"temperature\",\"unit_of_measurement\":\"°C\",\"state_class\":\"measurement\""},
        {"sensor", "ambient_temp", "Ambient temperature", "{{ value_json.ambient_c }}",
         ",\"device_class\":\"temperature\",\"unit_of_measurement\":\"°C\",\"state_class\":\"measurement\""},
    };
    const Entity battery = {"sensor", "battery", "Battery", "{{ value_json.battery_v }}",
                            ",\"device_class\":\"voltage\",\"unit_of_measurement\":\"V\","
                            "\"state_class\":\"measurement\""};
    std::vector<Entity> all(std::begin(entities), std::end(entities));
    if (config_copy().battery_adc) {
        all.push_back(battery);  // only when the divider is fitted
    }
    for (const Entity& entity : all) {
        const std::string topic = std::string("homeassistant/") + entity.component +
                                  "/" + g_node + "/" + entity.object + "/config";
        const std::string payload =
            discovery(entity.object, entity.name, entity.value, entity.extra);
        esp_mqtt_client_publish(g_mqtt, topic.c_str(), payload.c_str(),
                                static_cast<int>(payload.size()), 1, 1);
    }
    esp_mqtt_client_publish(g_mqtt, (g_base + "/availability").c_str(), "online", 0, 1, 1);
}

void on_mqtt_event(void*, esp_event_base_t, std::int32_t id, void*) {
    if (id == MQTT_EVENT_CONNECTED) {
        g_mqtt_connected.store(true);
        ESP_LOGI(kTag, "MQTT connected");
        publish_discovery();
    } else if (id == MQTT_EVENT_DISCONNECTED) {
        g_mqtt_connected.store(false);
    }
}

void ensure_mqtt(const Config& config) {
    // Any change of broker or credentials restarts the client.
    const std::string key =
        config.mqtt_uri + "\n" + config.mqtt_user + "\n" + config.mqtt_password;
    if (key == g_mqtt_key) {
        return;
    }
    g_mqtt_key = key;
    if (g_mqtt != nullptr) {
        esp_mqtt_client_destroy(g_mqtt);
        g_mqtt = nullptr;
        g_mqtt_connected.store(false);
    }
    g_mqtt_started_uri = config.mqtt_uri;
    if (config.mqtt_uri.empty()) {
        return;
    }
    static std::string will_topic;
    will_topic = g_base + "/availability";
    esp_mqtt_client_config_t mqtt{};
    mqtt.broker.address.uri = g_mqtt_started_uri.c_str();
    if (g_mqtt_started_uri.rfind("mqtts://", 0) == 0) {
        mqtt.broker.verification.crt_bundle_attach = esp_crt_bundle_attach;
    }
    static std::string user;
    static std::string password;
    user = config.mqtt_user;
    password = config.mqtt_password;
    if (!user.empty()) {
        mqtt.credentials.username = user.c_str();
        mqtt.credentials.authentication.password = password.c_str();
    }
    mqtt.credentials.client_id = g_node.c_str();
    mqtt.session.last_will.topic = will_topic.c_str();
    mqtt.session.last_will.msg = "offline";
    mqtt.session.last_will.qos = 1;
    mqtt.session.last_will.retain = 1;
    g_mqtt = esp_mqtt_client_init(&mqtt);
    if (g_mqtt == nullptr) {
        ESP_LOGE(kTag, "MQTT client init failed");
        return;
    }
    esp_mqtt_client_register_event(g_mqtt, MQTT_EVENT_ANY, on_mqtt_event, nullptr);
    esp_mqtt_client_start(g_mqtt);
}

void publish_state() {
    const Status status = status_snapshot();
    char payload[256];
    std::snprintf(payload, sizeof(payload),
                  "{\"state\":\"%s\",\"alarm\":%s,\"ewma\":%.3f,\"distance\":%.3f,"
                  "\"threshold_on\":%.3f,\"hint\":\"%s\",\"machine_c\":%.2f,"
                  "\"ambient_c\":%.2f,\"battery_v\":%.2f,\"model_ready\":%s,"
                  "\"learn_phase\":\"%s\"}",
                  to_string(status.state), status.alarm ? "true" : "false",
                  status.ewma, status.distance, status.threshold_on,
                  to_string(status.hint), status.machine_c, status.ambient_c,
                  status.battery_v,
                  status.model_ready ? "true" : "false", to_string(status.learn.phase));
    esp_mqtt_client_publish(g_mqtt, (g_base + "/state").c_str(), payload, 0, 0, 0);
}

void deliver_mqtt() {
    if (g_mqtt == nullptr || !g_mqtt_connected.load()) {
        return;
    }
    std::uint32_t cursor = load_cursor(kMqttCursor);
    const std::string topic = g_base + "/event";
    for (const EventEntry& event : pending_events(cursor)) {
        if (event_is_alert(event.type)) {
            const std::string payload = alert_json(event);
            if (esp_mqtt_client_publish(g_mqtt, topic.c_str(), payload.c_str(),
                                        static_cast<int>(payload.size()), 1, 0) < 0) {
                break;
            }
        }
        cursor = event.sequence + 1;
        delivery_cursor_save(kMqttCursor, cursor);
    }
}

void send_test(const Config& config) {
    const std::string text = "machine-copilot " + device_id() + ": test alert";
    if (!config.telegram_token.empty() && !config.telegram_chat.empty()) {
        if (network_connected()) {
            telegram_send(config, text);
        } else {
            set_telegram_result("no network");
        }
    }
    if (g_mqtt != nullptr && g_mqtt_connected.load()) {
        const std::string payload = "{\"type\":\"test\"}";
        esp_mqtt_client_publish(g_mqtt, (g_base + "/event").c_str(), payload.c_str(),
                                static_cast<int>(payload.size()), 1, 0);
    }
}

void notify_task(void*) {
    std::uint32_t loops = 0;
    for (;;) {
        vTaskDelay(kLoopPeriod);
        const Config config = config_copy();
        if (network_connected()) {
            ensure_mqtt(config);
        }
        if (g_test_requested.exchange(false)) {
            send_test(config);
        }
        deliver_telegram(config);
        deliver_mqtt();
        if (g_mqtt != nullptr && g_mqtt_connected.load() &&
            ++loops % kStateEveryLoops == 0) {
            publish_state();
        }
    }
}

}  // namespace

bool start_notify(const Config& config) {
    g_mutex = xSemaphoreCreateMutex();
    g_config = config;
    g_base = "machine-copilot/" + device_id();
    g_node = "mc_" + device_id();
    // TLS handshakes need a large stack.
    return xTaskCreatePinnedToCore(notify_task, "notify", 10240, nullptr, 2,
                                   nullptr, 0) == pdPASS;
}

void notify_update_config(const Config& config) {
    xSemaphoreTake(g_mutex, portMAX_DELAY);
    g_config = config;
    xSemaphoreGive(g_mutex);
}

void notify_request_test() {
    g_test_requested.store(true);
}

bool notify_has_pending(const Config& config) {
    const bool telegram = !config.telegram_token.empty() && !config.telegram_chat.empty();
    const bool mqtt = !config.mqtt_uri.empty();
    for (const auto& [enabled, channel] :
         {std::pair<bool, const char*>{telegram, kTelegramCursor},
          std::pair<bool, const char*>{mqtt, kMqttCursor}}) {
        std::uint32_t cursor = 0;
        if (!enabled || !delivery_cursor_load(channel, cursor)) {
            continue;
        }
        for (const EventEntry& event : pending_events(cursor)) {
            if (event_is_alert(event.type)) {
                return true;
            }
        }
    }
    return false;
}

std::string notify_summary() {
    xSemaphoreTake(g_mutex, portMAX_DELAY);
    const std::string telegram = g_telegram_result;
    const bool mqtt_on = !g_config.mqtt_uri.empty();
    xSemaphoreGive(g_mutex);
    return "{\"telegram\":\"" + telegram + "\",\"mqtt\":\"" +
           (mqtt_on ? (g_mqtt_connected.load() ? "connected" : "disconnected") : "off") +
           "\"}";
}

}  // namespace mc::app
