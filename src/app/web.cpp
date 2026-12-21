#include "app/web.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

#include "app/alert.hpp"
#include "app/decision.hpp"
#include "app/net.hpp"
#include "app/notify.hpp"
#include "app/power.hpp"
#include "app/shared.hpp"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "mbedtls/base64.h"

namespace mc::app {
namespace {

constexpr const char* kTag = "mc-web";
constexpr std::size_t kMaxBody = 1024;
constexpr std::size_t kMaxChartPoints = 720;
constexpr int kMaxHistoryHours = 168;

SemaphoreHandle_t g_config_mutex = nullptr;
Config g_config;

Config config_copy() {
    xSemaphoreTake(g_config_mutex, portMAX_DELAY);
    Config copy = g_config;
    xSemaphoreGive(g_config_mutex);
    return copy;
}

void config_store(const Config& config) {
    xSemaphoreTake(g_config_mutex, portMAX_DELAY);
    g_config = config;
    xSemaphoreGive(g_config_mutex);
}

// JSON number, or null for NaN/inf.
std::string num(double value) {
    if (!std::isfinite(value)) {
        return "null";
    }
    char text[32];
    std::snprintf(text, sizeof(text), "%.6g", value);
    return text;
}

// Quoted JSON string with the characters JSON requires escaped.
std::string quoted(const std::string& text) {
    std::string out = "\"";
    for (const char character : text) {
        const auto byte = static_cast<unsigned char>(character);
        if (character == '"' || character == '\\') {
            out.push_back('\\');
            out.push_back(character);
        } else if (byte < 0x20) {
            char escape[8];
            std::snprintf(escape, sizeof(escape), "\\u%04x", byte);
            out += escape;
        } else {
            out.push_back(character);
        }
    }
    return out + "\"";
}

const char* boolean(bool value) {
    return value ? "true" : "false";
}

esp_err_t send_json(httpd_req_t* request, const std::string& body) {
    httpd_resp_set_type(request, "application/json");
    httpd_resp_set_hdr(request, "Cache-Control", "no-store");
    return httpd_resp_send(request, body.data(), static_cast<ssize_t>(body.size()));
}

esp_err_t send_error(httpd_req_t* request, const char* status, const char* message) {
    httpd_resp_set_status(request, status);
    return send_json(request, std::string("{\"error\":\"") + message + "\"}");
}

std::string url_decode(const char* text) {
    std::string out;
    for (const char* cursor = text; *cursor != '\0'; ++cursor) {
        if (*cursor == '+') {
            out.push_back(' ');
        } else if (*cursor == '%' && std::isxdigit(static_cast<unsigned char>(cursor[1])) &&
                   std::isxdigit(static_cast<unsigned char>(cursor[2]))) {
            const char hex[3] = {cursor[1], cursor[2], '\0'};
            out.push_back(static_cast<char>(std::strtol(hex, nullptr, 16)));
            cursor += 2;
        } else {
            out.push_back(*cursor);
        }
    }
    return out;
}

// Reads an application/x-www-form-urlencoded body.
bool read_form(httpd_req_t* request, std::string& body) {
    if (request->content_len > kMaxBody) {
        return false;
    }
    body.assign(request->content_len, '\0');
    std::size_t received = 0;
    while (received < body.size()) {
        const int chunk = httpd_req_recv(request, body.data() + received,
                                         body.size() - received);
        if (chunk <= 0) {
            return false;
        }
        received += static_cast<std::size_t>(chunk);
    }
    return true;
}

bool form_value(const std::string& body, const char* key, std::string& value) {
    char raw[256];
    if (httpd_query_key_value(body.c_str(), key, raw, sizeof(raw)) != ESP_OK) {
        return false;
    }
    value = url_decode(raw);
    return true;
}

bool query_value(httpd_req_t* request, const char* key, std::string& value) {
    char query[96];
    if (httpd_req_get_url_query_str(request, query, sizeof(query)) != ESP_OK) {
        return false;
    }
    return form_value(query, key, value);
}

bool authorized(httpd_req_t* request) {
    const Config config = config_copy();
    if (!config.admin_set()) {
        return false;
    }
    char header[160];
    if (httpd_req_get_hdr_value_str(request, "Authorization", header,
                                    sizeof(header)) != ESP_OK ||
        std::strncmp(header, "Basic ", 6) != 0) {
        return false;
    }
    unsigned char decoded[128];
    std::size_t length = 0;
    if (mbedtls_base64_decode(decoded, sizeof(decoded) - 1, &length,
                              reinterpret_cast<const unsigned char*>(header + 6),
                              std::strlen(header + 6)) != 0) {
        return false;
    }
    decoded[length] = '\0';
    const char* text = reinterpret_cast<const char*>(decoded);
    if (std::strncmp(text, "admin:", 6) != 0) {
        return false;
    }
    if (check_admin_password(config, text + 6)) {
        return true;
    }
    vTaskDelay(pdMS_TO_TICKS(500));  // slows down password guessing
    return false;
}

esp_err_t require_auth(httpd_req_t* request) {
    httpd_resp_set_status(request, "401 Unauthorized");
    httpd_resp_set_hdr(request, "WWW-Authenticate", "Basic realm=\"machine-copilot\"");
    return httpd_resp_send(request, nullptr, 0);
}

#define MC_REQUIRE_AUTH(request)        \
    do {                                \
        if (!authorized(request)) {     \
            return require_auth(request); \
        }                               \
    } while (false)

esp_err_t handle_root(httpd_req_t* request) {
    httpd_resp_set_type(request, "text/html; charset=utf-8");
    if (!config_copy().admin_set()) {
        return httpd_resp_sendstr(request, kSetupHtml);
    }
    MC_REQUIRE_AUTH(request);
    return httpd_resp_sendstr(request, kPanelHtml);
}

void restart_later() {
    xTaskCreate([](void*) {
        vTaskDelay(pdMS_TO_TICKS(1500));
        esp_restart();
    }, "restart", 2048, nullptr, 1, nullptr);
}

esp_err_t handle_setup(httpd_req_t* request) {
    Config config = config_copy();
    if (config.admin_set()) {
        return send_error(request, "403 Forbidden", "already_configured");
    }
    std::string body;
    std::string password;
    if (!read_form(request, body) || !form_value(body, "admin", password) ||
        !set_admin_password(config, password)) {
        return send_error(request, "400 Bad Request", "admin_password_8_to_64_chars");
    }
    form_value(body, "ssid", config.wifi_ssid);
    form_value(body, "wifi_pw", config.wifi_password);
    if (!config_save(config)) {
        return send_error(request, "500 Internal Server Error", "save_failed");
    }
    config_store(config);
    ESP_LOGI(kTag, "first setup done, restarting");
    send_json(request, "{\"ok\":true,\"restart\":true}");
    restart_later();
    return ESP_OK;
}

esp_err_t handle_now(httpd_req_t* request) {
    MC_REQUIRE_AUTH(request);
    const Status status = status_snapshot();
    std::string body = "{";
    body += "\"uptime_s\":" + num(status.uptime_s);
    body += ",\"decisions\":" + std::to_string(status.decisions);
    body += ",\"time\":" + std::to_string(unix_time_now());
    body += ",\"sensors_ok\":" + std::string(boolean(status.sensors_ok));
    body += ",\"model_ready\":" + std::string(boolean(status.model_ready));
    body += ",\"state\":\"" + std::string(to_string(status.state)) + "\"";
    body += ",\"distance\":" + num(status.distance);
    body += ",\"ewma\":" + num(status.ewma);
    body += ",\"threshold_on\":" + num(status.threshold_on);
    body += ",\"threshold_off\":" + num(status.threshold_off);
    body += ",\"alarm\":" + std::string(boolean(status.alarm));
    body += ",\"hint\":\"" + std::string(to_string(status.hint)) + "\"";
    body += ",\"top_feature\":\"" + std::string(feature_name(status.top_feature)) + "\"";
    body += ",\"top_z\":" + num(status.top_z);
    body += ",\"rotation_hz\":" + num(status.rotation_hz);
    body += ",\"machine_c\":" + num(status.machine_c);
    body += ",\"ambient_c\":" + num(status.ambient_c);
    body += ",\"battery_v\":" + (status.battery_v > 0.0F ? num(status.battery_v) : std::string("null"));
    body += ",\"learn\":{\"phase\":\"" + std::string(to_string(status.learn.phase)) + "\"";
    body += ",\"phase_s\":" + num(status.learn.phase_seconds);
    body += ",\"starts\":" + std::to_string(status.learn.starts);
    body += ",\"working_s\":" + num(status.learn.working_seconds);
    body += ",\"validation_s\":" + num(status.learn.validation_seconds);
    body += ",\"rotation_hz\":" + num(status.learn.rotation_hz) + "}";
    body += ",\"features\":{";
    for (std::size_t index = 0; index < kFeatureCount; ++index) {
        body += std::string(index == 0 ? "\"" : ",\"") + feature_name(index) +
                "\":" + num(status.features[index]);
    }
    body += "},\"network\":" + network_summary();
    body += ",\"notify\":" + notify_summary() + "}";
    return send_json(request, body);
}

struct ChartBuilder {
    std::size_t bucket = 1;
    std::size_t in_bucket = 0;
    HistoryEntry newest{};
    float peak = 0.0F;
    bool alarm = false;
    bool learning = false;
    std::string body;
    std::size_t points = 0;

    void flush() {
        if (in_bucket == 0) {
            return;
        }
        body += points == 0 ? "[" : ",[";
        body += std::to_string(newest.sequence) + "," + std::to_string(newest.unix_time) +
                "," + num(peak) + "," +
                std::to_string(static_cast<int>(newest.state)) + "," +
                (alarm ? "1" : "0") + "," + (learning ? "1" : "0") + "]";
        ++points;
        in_bucket = 0;
        peak = 0.0F;
        alarm = false;
        learning = false;
    }
};

bool visit_history(const RecordBytes& record, void* context) {
    auto& chart = *static_cast<ChartBuilder*>(context);
    HistoryEntry entry;
    if (!decode_history(record, entry)) {
        return true;
    }
    if (chart.in_bucket == 0) {
        chart.newest = entry;
    }
    chart.peak = std::max(chart.peak, entry.ewma);
    chart.alarm = chart.alarm || entry.alarm;
    chart.learning = chart.learning || entry.learning;
    if (++chart.in_bucket == chart.bucket) {
        chart.flush();
    }
    return true;
}

esp_err_t handle_history(httpd_req_t* request) {
    MC_REQUIRE_AUTH(request);
    std::string value;
    int hours = 24;
    if (query_value(request, "hours", value)) {
        hours = std::clamp(std::atoi(value.c_str()), 1, kMaxHistoryHours);
    }
    const std::size_t minutes = static_cast<std::size_t>(hours) * 60U;
    ChartBuilder chart;
    chart.bucket = (minutes + kMaxChartPoints - 1) / kMaxChartPoints;
    chart.body.reserve(kMaxChartPoints * 32);
    chart.body = "{\"minutes_per_point\":" + std::to_string(chart.bucket) +
                 ",\"fields\":[\"sequence\",\"time\",\"ewma_max\",\"state\",\"alarm\",\"learning\"]" +
                 ",\"points\":[";
    history_latest(minutes, visit_history, &chart);
    chart.flush();
    chart.body += "]}";
    return send_json(request, chart.body);
}

bool visit_event(const RecordBytes& record, void* context) {
    auto& body = *static_cast<std::string*>(context);
    EventEntry event;
    if (!decode_event(record, event)) {
        return true;
    }
    body += body.back() == '[' ? "{" : ",{";
    body += "\"sequence\":" + std::to_string(event.sequence);
    body += ",\"time\":" + std::to_string(event.unix_time);
    body += ",\"type\":\"" + std::string(to_string(event.type)) + "\"";
    body += ",\"state\":\"" + std::string(to_string(event.state)) + "\"";
    body += ",\"ewma\":" + num(event.ewma);
    body += ",\"top_feature\":\"" + std::string(feature_name(event.top_feature)) + "\"";
    body += ",\"hint\":\"" +
            std::string(to_string(event.top_feature == kNoFeature
                                      ? Hint::None
                                      : hint_for_feature(event.top_feature))) + "\"";
    body += ",\"top_z\":" + num(event.top_z) + "}";
    return true;
}

esp_err_t handle_events(httpd_req_t* request) {
    MC_REQUIRE_AUTH(request);
    std::string value;
    int count = 50;
    if (query_value(request, "n", value)) {
        count = std::clamp(std::atoi(value.c_str()), 1, 500);
    }
    std::string body = "{\"events\":[";
    events_latest(static_cast<std::size_t>(count), visit_event, &body);
    body += "]}";
    return send_json(request, body);
}

esp_err_t handle_learn(httpd_req_t* request) {
    MC_REQUIRE_AUTH(request);
    std::string body;
    std::string action;
    if (!read_form(request, body) || !form_value(body, "action", action)) {
        query_value(request, "action", action);
    }
    if (action == "start") {
        request_learn(LearnCommand::Start);
    } else if (action == "cancel") {
        request_learn(LearnCommand::Cancel);
    } else {
        return send_error(request, "400 Bad Request", "action_start_or_cancel");
    }
    return send_json(request, "{\"ok\":true}");
}

esp_err_t handle_signature(httpd_req_t* request) {
    MC_REQUIRE_AUTH(request);
    auto model = std::make_unique<MachineModel>();
    const bool ready = model_snapshot(*model);
    std::string body = "{\"ready\":" + std::string(boolean(ready));
    body += ",\"format_version\":" + std::to_string(kModelFormatVersion);
    body += ",\"t_start_s\":" + num(model->t_start_seconds);
    body += ",\"off_vibration_g\":" + num(model->off_vibration_threshold_g);
    body += ",\"off_sound_dbfs\":" + num(model->off_sound_threshold_dbfs);
    body += ",\"threshold_on\":" + num(model->threshold_on);
    body += ",\"threshold_off\":" + num(model->threshold_off);
    body += ",\"states\":{";
    for (std::size_t state = 0; state < model->signatures.size(); ++state) {
        const Signature& signature = model->signatures[state];
        body += std::string(state == 0 ? "\"" : ",\"") + to_string(signature.state) + "\":{";
        body += "\"rotation_hz\":" + num(signature.rotation_frequency_hz) + ",\"features\":{";
        for (std::size_t index = 0; index < kFeatureCount; ++index) {
            const FeatureStats& stats = signature.features[index];
            body += std::string(index == 0 ? "\"" : ",\"") + feature_name(index) +
                    "\":[" + num(stats.mean) + "," + num(std::sqrt(stats.variance)) +
                    "," + std::to_string(stats.samples) + "]";
        }
        body += "}}";
    }
    body += "},\"feature_fields\":[\"mean\",\"std\",\"samples\"]}";
    return send_json(request, body);
}

std::string config_json(const Config& config) {
    return "{\"ssid\":" + quoted(config.wifi_ssid) + ",\"mains_hz\":" + num(config.mains_hz) +
           ",\"fixed_rotation_hz\":" + num(config.fixed_rotation_hz) +
           ",\"buzzer\":" + boolean(config.buzzer) +
           ",\"telegram_chat\":" + quoted(config.telegram_chat) +
           ",\"telegram_token_set\":" + boolean(!config.telegram_token.empty()) +
           ",\"mqtt_uri\":" + quoted(config.mqtt_uri) +
           ",\"mqtt_user\":" + quoted(config.mqtt_user) +
           ",\"power_cycle\":" + boolean(config.power_cycle) +
           ",\"cycle_s\":" + std::to_string(config.cycle_s) +
           ",\"measure_s\":" + std::to_string(config.measure_s) +
           ",\"battery_adc\":" + boolean(config.battery_adc) +
           ",\"motion_threshold\":" + std::to_string(config.motion_threshold) + "}";
}

esp_err_t handle_notify_test(httpd_req_t* request) {
    MC_REQUIRE_AUTH(request);
    notify_request_test();
    return send_json(request, "{\"ok\":true}");
}

esp_err_t handle_config_get(httpd_req_t* request) {
    MC_REQUIRE_AUTH(request);
    return send_json(request, config_json(config_copy()));
}

esp_err_t handle_config_post(httpd_req_t* request) {
    MC_REQUIRE_AUTH(request);
    Config config = config_copy();
    std::string body;
    std::string value;
    if (!read_form(request, body)) {
        return send_error(request, "400 Bad Request", "body");
    }
    bool restart = false;
    if (form_value(body, "mains_hz", value)) {
        const double mains = std::atof(value.c_str());
        if (mains != 50.0 && mains != 60.0) {
            return send_error(request, "400 Bad Request", "mains_hz_50_or_60");
        }
        config.mains_hz = mains;
    }
    if (form_value(body, "fixed_rotation_hz", value)) {
        const double rotation = std::atof(value.c_str());
        if (!(rotation == 0.0 || (rotation >= kRotationSearchLowHz &&
                                  rotation <= kRotationSearchHighHz))) {
            return send_error(request, "400 Bad Request", "rotation_0_or_5_to_200");
        }
        config.fixed_rotation_hz = rotation;
    }
    if (form_value(body, "buzzer", value)) {
        config.buzzer = value == "1" || value == "true" || value == "on";
    }
    if (form_value(body, "ssid", value) && value != config.wifi_ssid) {
        config.wifi_ssid = value;
        restart = true;
    }
    if (form_value(body, "wifi_pw", value) && !value.empty()) {
        config.wifi_password = value;
        restart = true;
    }
    if (form_value(body, "telegram_token", value)) {
        // "-" clears the token; an empty field keeps the stored one.
        if (value == "-") {
            config.telegram_token.clear();
        } else if (!value.empty()) {
            if (value.find(':') == std::string::npos || value.size() > 100) {
                return send_error(request, "400 Bad Request", "telegram_token_format");
            }
            config.telegram_token = value;
        }
    }
    if (form_value(body, "telegram_chat", value)) {
        config.telegram_chat = value.substr(0, 32);
    }
    if (form_value(body, "mqtt_uri", value)) {
        if (!value.empty() && value.rfind("mqtt://", 0) != 0 &&
            value.rfind("mqtts://", 0) != 0) {
            return send_error(request, "400 Bad Request", "mqtt_uri_mqtt_or_mqtts");
        }
        config.mqtt_uri = value;
    }
    if (form_value(body, "mqtt_user", value)) {
        config.mqtt_user = value.substr(0, 64);
    }
    if (form_value(body, "mqtt_pw", value) && !value.empty()) {
        config.mqtt_password = value == "-" ? std::string() : value.substr(0, 64);
    }
    if (form_value(body, "power_cycle", value)) {
        config.power_cycle = value == "1";
    }
    if (form_value(body, "cycle_s", value)) {
        const long seconds = std::atol(value.c_str());
        if (seconds < 60 || seconds > 3600) {
            return send_error(request, "400 Bad Request", "cycle_s_60_to_3600");
        }
        config.cycle_s = static_cast<std::uint32_t>(seconds);
    }
    if (form_value(body, "measure_s", value)) {
        const long seconds = std::atol(value.c_str());
        if (seconds < 5 || seconds > 60) {
            return send_error(request, "400 Bad Request", "measure_s_5_to_60");
        }
        config.measure_s = static_cast<std::uint32_t>(seconds);
    }
    if (form_value(body, "motion_threshold", value)) {
        const long threshold = std::atol(value.c_str());
        if (threshold < 1 || threshold > 255) {
            return send_error(request, "400 Bad Request", "motion_threshold_1_to_255");
        }
        config.motion_threshold = static_cast<std::uint8_t>(threshold);
    }
    if (form_value(body, "battery_adc", value)) {
        const bool battery = value == "1";
        restart = restart || battery != config.battery_adc;  // ADC set up at boot
        config.battery_adc = battery;
    }
    if (form_value(body, "admin", value) && !value.empty() &&
        !set_admin_password(config, value)) {
        return send_error(request, "400 Bad Request", "admin_password_8_to_64_chars");
    }
    if (!config_save(config)) {
        return send_error(request, "500 Internal Server Error", "save_failed");
    }
    config_store(config);
    set_buzzer_enabled(config.buzzer);
    decision_update_config(config);
    notify_update_config(config);
    power_update_config(config);
    send_json(request, "{\"ok\":true,\"restart\":" + std::string(boolean(restart)) +
                           ",\"config\":" + config_json(config) + "}");
    if (restart) {
        restart_later();
    }
    return ESP_OK;
}

}  // namespace

bool start_web(const Config& config) {
    g_config_mutex = xSemaphoreCreateMutex();
    g_config = config;

    httpd_config_t server_config = HTTPD_DEFAULT_CONFIG();
    server_config.stack_size = 8192;
    server_config.max_uri_handlers = 12;
    server_config.lru_purge_enable = true;
    server_config.core_id = 0;
    httpd_handle_t server = nullptr;
    if (httpd_start(&server, &server_config) != ESP_OK) {
        ESP_LOGE(kTag, "httpd_start failed");
        return false;
    }
    const httpd_uri_t routes[] = {
        {"/", HTTP_GET, handle_root, nullptr},
        {"/api/setup", HTTP_POST, handle_setup, nullptr},
        {"/api/now", HTTP_GET, handle_now, nullptr},
        {"/api/history", HTTP_GET, handle_history, nullptr},
        {"/api/events", HTTP_GET, handle_events, nullptr},
        {"/api/learn", HTTP_POST, handle_learn, nullptr},
        {"/api/signature", HTTP_GET, handle_signature, nullptr},
        {"/api/config", HTTP_GET, handle_config_get, nullptr},
        {"/api/config", HTTP_POST, handle_config_post, nullptr},
        {"/api/notify/test", HTTP_POST, handle_notify_test, nullptr},
    };
    for (const httpd_uri_t& route : routes) {
        httpd_register_uri_handler(server, &route);
    }
    return true;
}

}  // namespace mc::app
