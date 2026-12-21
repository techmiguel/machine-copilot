#include "app/storage.hpp"

#include <array>
#include <cstring>
#include <vector>

#include "esp_log.h"
#include "esp_partition.h"
#include "esp_random.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "mbedtls/sha256.h"
#include "nvs.h"
#include "nvs_flash.h"

namespace mc::app {
namespace {

constexpr const char* kTag = "mc-storage";
constexpr const char* kConfigNamespace = "cfg";
constexpr const char* kModelNamespace = "model";
constexpr const char* kModelKey = "v1";
// Data partition subtypes from partitions.csv.
constexpr auto kHistorySubtype = static_cast<esp_partition_subtype_t>(0x40);
constexpr auto kEventsSubtype = static_cast<esp_partition_subtype_t>(0x41);

class PartitionFlash : public FlashStorage {
  public:
    explicit PartitionFlash(const esp_partition_t* partition)
        : partition_(partition) {}

    std::size_t size() const override { return partition_->size; }
    bool read(std::size_t offset, std::uint8_t* data,
              std::size_t length) override {
        return esp_partition_read(partition_, offset, data, length) == ESP_OK;
    }
    bool write(std::size_t offset, const std::uint8_t* data,
               std::size_t length) override {
        return esp_partition_write(partition_, offset, data, length) == ESP_OK;
    }
    bool erase_sector(std::size_t sector) override {
        return esp_partition_erase_range(partition_, sector * kFlashSectorSize,
                                         kFlashSectorSize) == ESP_OK;
    }

  private:
    const esp_partition_t* partition_;
};

struct Log {
    PartitionFlash* flash = nullptr;
    RecordLog* log = nullptr;
    SemaphoreHandle_t mutex = nullptr;
};

Log g_history;
Log g_events;

bool open_log(Log& log, esp_partition_subtype_t subtype, const char* name) {
    const esp_partition_t* partition = esp_partition_find_first(
        ESP_PARTITION_TYPE_DATA, subtype, nullptr);
    if (partition == nullptr) {
        ESP_LOGE(kTag, "partition %s not found", name);
        return false;
    }
    log.flash = new PartitionFlash(partition);
    log.log = new RecordLog(*log.flash);
    log.mutex = xSemaphoreCreateMutex();
    if (!log.log->mount()) {
        ESP_LOGE(kTag, "%s log mount failed", name);
        return false;
    }
    ESP_LOGI(kTag, "%s log: %u slots, next sequence %lu", name,
             static_cast<unsigned>(log.log->capacity()),
             static_cast<unsigned long>(log.log->next_sequence()));
    return true;
}

bool append(Log& log, RecordBytes record) {
    if (log.log == nullptr) {
        return false;
    }
    xSemaphoreTake(log.mutex, portMAX_DELAY);
    const bool ok = log.log->append(record);
    xSemaphoreGive(log.mutex);
    return ok;
}

std::size_t latest(Log& log, std::size_t count, RecordLog::Visitor visit,
                   void* context) {
    if (log.log == nullptr) {
        return 0;
    }
    xSemaphoreTake(log.mutex, portMAX_DELAY);
    const std::size_t visited = log.log->read_latest(count, visit, context);
    xSemaphoreGive(log.mutex);
    return visited;
}

std::string get_string(nvs_handle_t handle, const char* key) {
    std::size_t length = 0;
    if (nvs_get_str(handle, key, nullptr, &length) != ESP_OK || length == 0) {
        return {};
    }
    std::string value(length, '\0');
    if (nvs_get_str(handle, key, value.data(), &length) != ESP_OK) {
        return {};
    }
    value.resize(length - 1);  // drop the terminator
    return value;
}

std::string to_hex(const std::uint8_t* data, std::size_t size) {
    static const char kDigits[] = "0123456789abcdef";
    std::string text;
    text.reserve(size * 2);
    for (std::size_t index = 0; index < size; ++index) {
        text.push_back(kDigits[data[index] >> 4]);
        text.push_back(kDigits[data[index] & 0x0F]);
    }
    return text;
}

std::string hash_password(const std::string& salt, const std::string& password) {
    std::array<std::uint8_t, 32> digest{};
    mbedtls_sha256_context context;
    mbedtls_sha256_init(&context);
    mbedtls_sha256_starts(&context, 0);
    mbedtls_sha256_update(&context,
                          reinterpret_cast<const unsigned char*>(salt.data()),
                          salt.size());
    mbedtls_sha256_update(
        &context, reinterpret_cast<const unsigned char*>(password.data()),
        password.size());
    mbedtls_sha256_finish(&context, digest.data());
    mbedtls_sha256_free(&context);
    return to_hex(digest.data(), digest.size());
}

std::string random_password(std::size_t length) {
    // No 0/O/1/l/I: the AP key is read from the serial log and typed by hand.
    static const char kAlphabet[] = "abcdefghjkmnpqrstuvwxyz23456789";
    std::string password;
    for (std::size_t index = 0; index < length; ++index) {
        password.push_back(
            kAlphabet[esp_random() % (sizeof(kAlphabet) - 1)]);
    }
    return password;
}

}  // namespace

bool storage_init() {
    esp_err_t error = nvs_flash_init();
    if (error == ESP_ERR_NVS_NO_FREE_PAGES ||
        error == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_LOGW(kTag, "NVS layout changed, erasing it");
        nvs_flash_erase();
        error = nvs_flash_init();
    }
    if (error != ESP_OK) {
        ESP_LOGE(kTag, "nvs_flash_init failed: %s", esp_err_to_name(error));
        return false;
    }
    const bool history = open_log(g_history, kHistorySubtype, "history");
    const bool events = open_log(g_events, kEventsSubtype, "events");
    return history && events;
}

Config config_load() {
    Config config;
    nvs_handle_t handle = 0;
    if (nvs_open(kConfigNamespace, NVS_READWRITE, &handle) != ESP_OK) {
        return config;
    }
    config.wifi_ssid = get_string(handle, "ssid");
    config.wifi_password = get_string(handle, "wifi_pw");
    config.ap_password = get_string(handle, "ap_pw");
    config.admin_salt = get_string(handle, "salt");
    config.admin_hash = get_string(handle, "admin");
    std::uint32_t value = 0;
    if (nvs_get_u32(handle, "mains_mhz", &value) == ESP_OK) {
        config.mains_hz = value / 1000.0;
    }
    if (nvs_get_u32(handle, "rot_mhz", &value) == ESP_OK) {
        config.fixed_rotation_hz = value / 1000.0;
    }
    config.telegram_token = get_string(handle, "tg_token");
    config.telegram_chat = get_string(handle, "tg_chat");
    config.mqtt_uri = get_string(handle, "mqtt_uri");
    config.mqtt_user = get_string(handle, "mqtt_user");
    config.mqtt_password = get_string(handle, "mqtt_pw");
    std::uint8_t flag = 0;
    if (nvs_get_u8(handle, "pw_cycle", &flag) == ESP_OK) {
        config.power_cycle = flag != 0;
    }
    if (nvs_get_u8(handle, "bat_adc", &flag) == ESP_OK) {
        config.battery_adc = flag != 0;
    }
    if (nvs_get_u8(handle, "mot_thr", &flag) == ESP_OK) {
        config.motion_threshold = flag;
    }
    nvs_get_u32(handle, "cycle_s", &config.cycle_s);
    nvs_get_u32(handle, "measure_s", &config.measure_s);
    std::uint8_t buzzer = 1;
    if (nvs_get_u8(handle, "buzzer", &buzzer) == ESP_OK) {
        config.buzzer = buzzer != 0;
    }
    if (config.ap_password.empty()) {
        config.ap_password = random_password(12);
        nvs_set_str(handle, "ap_pw", config.ap_password.c_str());
        nvs_commit(handle);
    }
    nvs_close(handle);
    return config;
}

bool config_save(const Config& config) {
    nvs_handle_t handle = 0;
    if (nvs_open(kConfigNamespace, NVS_READWRITE, &handle) != ESP_OK) {
        return false;
    }
    bool ok = nvs_set_str(handle, "ssid", config.wifi_ssid.c_str()) == ESP_OK &&
              nvs_set_str(handle, "wifi_pw", config.wifi_password.c_str()) == ESP_OK &&
              nvs_set_str(handle, "ap_pw", config.ap_password.c_str()) == ESP_OK &&
              nvs_set_str(handle, "salt", config.admin_salt.c_str()) == ESP_OK &&
              nvs_set_str(handle, "admin", config.admin_hash.c_str()) == ESP_OK &&
              nvs_set_u32(handle, "mains_mhz",
                          static_cast<std::uint32_t>(config.mains_hz * 1000.0 + 0.5)) == ESP_OK &&
              nvs_set_u32(handle, "rot_mhz",
                          static_cast<std::uint32_t>(config.fixed_rotation_hz * 1000.0 + 0.5)) == ESP_OK &&
              nvs_set_u8(handle, "buzzer", config.buzzer ? 1 : 0) == ESP_OK &&
              nvs_set_str(handle, "tg_token", config.telegram_token.c_str()) == ESP_OK &&
              nvs_set_str(handle, "tg_chat", config.telegram_chat.c_str()) == ESP_OK &&
              nvs_set_str(handle, "mqtt_uri", config.mqtt_uri.c_str()) == ESP_OK &&
              nvs_set_str(handle, "mqtt_user", config.mqtt_user.c_str()) == ESP_OK &&
              nvs_set_str(handle, "mqtt_pw", config.mqtt_password.c_str()) == ESP_OK &&
              nvs_set_u8(handle, "pw_cycle", config.power_cycle ? 1 : 0) == ESP_OK &&
              nvs_set_u8(handle, "bat_adc", config.battery_adc ? 1 : 0) == ESP_OK &&
              nvs_set_u8(handle, "mot_thr", config.motion_threshold) == ESP_OK &&
              nvs_set_u32(handle, "cycle_s", config.cycle_s) == ESP_OK &&
              nvs_set_u32(handle, "measure_s", config.measure_s) == ESP_OK;
    ok = ok && nvs_commit(handle) == ESP_OK;
    nvs_close(handle);
    return ok;
}

bool config_reset() {
    nvs_handle_t handle = 0;
    if (nvs_open(kConfigNamespace, NVS_READWRITE, &handle) != ESP_OK) {
        return false;
    }
    // The AP key stays: it is the one the owner already knows.
    for (const char* key : {"ssid", "wifi_pw", "salt", "admin"}) {
        nvs_erase_key(handle, key);
    }
    const bool ok = nvs_commit(handle) == ESP_OK;
    nvs_close(handle);
    return ok;
}

bool set_admin_password(Config& config, const std::string& password) {
    if (password.size() < 8 || password.size() > 64) {
        return false;
    }
    std::array<std::uint8_t, 16> salt{};
    esp_fill_random(salt.data(), salt.size());
    config.admin_salt = to_hex(salt.data(), salt.size());
    config.admin_hash = hash_password(config.admin_salt, password);
    return true;
}

bool check_admin_password(const Config& config, const std::string& password) {
    if (!config.admin_set()) {
        return false;
    }
    const std::string hash = hash_password(config.admin_salt, password);
    // Constant-time compare.
    if (hash.size() != config.admin_hash.size()) {
        return false;
    }
    unsigned char difference = 0;
    for (std::size_t index = 0; index < hash.size(); ++index) {
        difference |= static_cast<unsigned char>(hash[index] ^ config.admin_hash[index]);
    }
    return difference == 0;
}

bool model_load(MachineModel& model) {
    nvs_handle_t handle = 0;
    if (nvs_open(kModelNamespace, NVS_READONLY, &handle) != ESP_OK) {
        return false;
    }
    std::size_t length = 0;
    bool ok = nvs_get_blob(handle, kModelKey, nullptr, &length) == ESP_OK &&
              length > 0;
    if (ok) {
        std::vector<std::uint8_t> blob(length);
        ok = nvs_get_blob(handle, kModelKey, blob.data(), &length) == ESP_OK &&
             decode_model(blob.data(), length, model);
        if (!ok) {
            ESP_LOGW(kTag, "stored model rejected (version or CRC)");
        }
    }
    nvs_close(handle);
    return ok;
}

bool model_save(const MachineModel& model) {
    const std::vector<std::uint8_t> blob = encode_model(model);
    nvs_handle_t handle = 0;
    if (nvs_open(kModelNamespace, NVS_READWRITE, &handle) != ESP_OK) {
        return false;
    }
    const bool ok =
        nvs_set_blob(handle, kModelKey, blob.data(), blob.size()) == ESP_OK &&
        nvs_commit(handle) == ESP_OK;
    nvs_close(handle);
    return ok;
}

bool model_erase() {
    nvs_handle_t handle = 0;
    if (nvs_open(kModelNamespace, NVS_READWRITE, &handle) != ESP_OK) {
        return false;
    }
    nvs_erase_key(handle, kModelKey);
    const bool ok = nvs_commit(handle) == ESP_OK;
    nvs_close(handle);
    return ok;
}

bool history_append(const HistoryEntry& entry) {
    return append(g_history, encode_history(entry));
}

bool event_append(const EventEntry& entry) {
    return append(g_events, encode_event(entry));
}

std::size_t history_latest(std::size_t count, RecordLog::Visitor visit,
                           void* context) {
    return latest(g_history, count, visit, context);
}

std::size_t events_latest(std::size_t count, RecordLog::Visitor visit,
                          void* context) {
    return latest(g_events, count, visit, context);
}

std::size_t history_capacity() {
    return g_history.log == nullptr ? 0 : g_history.log->capacity();
}

std::uint32_t events_next_sequence() {
    if (g_events.log == nullptr) {
        return 0;
    }
    xSemaphoreTake(g_events.mutex, portMAX_DELAY);
    const std::uint32_t next = g_events.log->next_sequence();
    xSemaphoreGive(g_events.mutex);
    return next;
}

bool delivery_cursor_load(const char* channel, std::uint32_t& sequence) {
    nvs_handle_t handle = 0;
    if (nvs_open("notify", NVS_READONLY, &handle) != ESP_OK) {
        return false;
    }
    const bool ok = nvs_get_u32(handle, channel, &sequence) == ESP_OK;
    nvs_close(handle);
    return ok;
}

bool delivery_cursor_save(const char* channel, std::uint32_t sequence) {
    nvs_handle_t handle = 0;
    if (nvs_open("notify", NVS_READWRITE, &handle) != ESP_OK) {
        return false;
    }
    const bool ok = nvs_set_u32(handle, channel, sequence) == ESP_OK &&
                    nvs_commit(handle) == ESP_OK;
    nvs_close(handle);
    return ok;
}

}  // namespace mc::app
