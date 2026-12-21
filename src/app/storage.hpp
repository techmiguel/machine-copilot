#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

#include "mc/core/model.hpp"
#include "mc/core/record_log.hpp"

namespace mc::app {

struct Config {
    std::string wifi_ssid;
    std::string wifi_password;
    std::string ap_password;     // per device, generated on first boot
    std::string admin_salt;      // hex
    std::string admin_hash;      // hex SHA-256(salt || password)
    double mains_hz = 50.0;
    double fixed_rotation_hz = 0.0;  // 0 = learn it
    bool buzzer = true;
    // Alerts (MC-C6). Empty = channel off.
    std::string telegram_token;
    std::string telegram_chat;
    std::string mqtt_uri;  // mqtt://host:1883 or mqtts://host:8883
    std::string mqtt_user;
    std::string mqtt_password;
    // Energy (MC-C7).
    bool power_cycle = false;          // false = continuous
    std::uint32_t cycle_s = 300;       // wake period in cycle mode
    std::uint32_t measure_s = 10;      // decisions per wake
    bool battery_adc = false;          // divider fitted on GPIO10
    std::uint8_t motion_threshold = 20;

    bool admin_set() const { return !admin_hash.empty(); }
};

bool storage_init();

Config config_load();
bool config_save(const Config& config);
bool config_reset();  // forgets Wi-Fi and admin password, keeps the model
bool set_admin_password(Config& config, const std::string& password);
bool check_admin_password(const Config& config, const std::string& password);

bool model_load(MachineModel& model);
bool model_save(const MachineModel& model);
bool model_erase();

// Thread-safe wrappers around the two record logs.
bool history_append(const HistoryEntry& entry);
bool event_append(const EventEntry& entry);
std::size_t history_latest(std::size_t count, RecordLog::Visitor visit,
                           void* context);
std::size_t events_latest(std::size_t count, RecordLog::Visitor visit,
                          void* context);
std::size_t history_capacity();
std::uint32_t events_next_sequence();

// Next event sequence each alert channel still has to deliver.
bool delivery_cursor_load(const char* channel, std::uint32_t& sequence);
bool delivery_cursor_save(const char* channel, std::uint32_t sequence);

}  // namespace mc::app
