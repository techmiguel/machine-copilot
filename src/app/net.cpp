#include "app/net.hpp"

#include <atomic>
#include <cstdio>
#include <cstring>

#include "esp_event.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_netif.h"
#include "esp_netif_sntp.h"
#include "esp_timer.h"
#include "esp_wifi.h"

namespace mc::app {
namespace {

constexpr const char* kTag = "mc-net";
constexpr std::int64_t kFallbackAfterUs = 30LL * 1000000LL;

std::atomic<bool> g_connected{false};
std::atomic<bool> g_ap_on{false};
std::atomic<std::uint32_t> g_ip{0};
bool g_station = false;
esp_timer_handle_t g_fallback_timer = nullptr;
char g_ap_ssid[33] = {};

void enable_access_point() {
    if (g_ap_on.exchange(true)) {
        return;
    }
    wifi_mode_t mode = WIFI_MODE_NULL;
    esp_wifi_get_mode(&mode);
    esp_wifi_set_mode(mode == WIFI_MODE_STA ? WIFI_MODE_APSTA : WIFI_MODE_AP);
    ESP_LOGW(kTag, "setup access point %s is on: http://192.168.4.1/", g_ap_ssid);
}

void fallback_timeout(void*) {
    if (!g_connected.load()) {
        ESP_LOGW(kTag, "station not connected after 30 s");
        enable_access_point();
    }
}

void on_event(void*, esp_event_base_t base, std::int32_t id, void* data) {
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        esp_wifi_connect();
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        g_connected.store(false);
        g_ip.store(0);
        // The station keeps retrying; the driver paces it with its own scan.
        esp_wifi_connect();
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        const auto* event = static_cast<ip_event_got_ip_t*>(data);
        g_ip.store(event->ip_info.ip.addr);
        g_connected.store(true);
        ESP_LOGI(kTag, "connected, panel at http://" IPSTR "/",
                 IP2STR(&event->ip_info.ip));
    }
}

}  // namespace

bool start_network(const Config& config) {
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_create_default_wifi_sta();
    esp_netif_create_default_wifi_ap();

    wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
    if (esp_wifi_init(&init) != ESP_OK) {
        return false;
    }
    esp_wifi_set_storage(WIFI_STORAGE_RAM);
    esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, on_event, nullptr);
    esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, on_event, nullptr);

    std::uint8_t mac[6] = {};
    esp_read_mac(mac, ESP_MAC_WIFI_SOFTAP);
    std::snprintf(g_ap_ssid, sizeof(g_ap_ssid), "machine-copilot-%02X%02X",
                  mac[4], mac[5]);

    wifi_config_t ap{};
    std::strncpy(reinterpret_cast<char*>(ap.ap.ssid), g_ap_ssid, sizeof(ap.ap.ssid));
    ap.ap.ssid_len = static_cast<std::uint8_t>(std::strlen(g_ap_ssid));
    std::strncpy(reinterpret_cast<char*>(ap.ap.password),
                 config.ap_password.c_str(), sizeof(ap.ap.password) - 1);
    ap.ap.authmode = WIFI_AUTH_WPA2_PSK;
    ap.ap.max_connection = 2;
    ap.ap.channel = 1;
    // The key is printed once per boot on the UART log, which needs the
    // board in hand: that is the proof of ownership for the first setup.
    ESP_LOGW(kTag, "setup AP %s key: %s", g_ap_ssid, config.ap_password.c_str());

    g_station = !config.wifi_ssid.empty();
    if (g_station) {
        wifi_config_t station{};
        std::strncpy(reinterpret_cast<char*>(station.sta.ssid),
                     config.wifi_ssid.c_str(), sizeof(station.sta.ssid));
        std::strncpy(reinterpret_cast<char*>(station.sta.password),
                     config.wifi_password.c_str(), sizeof(station.sta.password));
        station.sta.threshold.authmode =
            config.wifi_password.empty() ? WIFI_AUTH_OPEN : WIFI_AUTH_WPA2_PSK;
        esp_wifi_set_mode(WIFI_MODE_STA);
        esp_wifi_set_config(WIFI_IF_STA, &station);
        esp_wifi_set_config(WIFI_IF_AP, &ap);

        esp_timer_create_args_t timer{};
        timer.callback = fallback_timeout;
        timer.name = "wifi_fallback";
        esp_timer_create(&timer, &g_fallback_timer);
        esp_timer_start_once(g_fallback_timer, kFallbackAfterUs);

        esp_sntp_config_t sntp = ESP_NETIF_SNTP_DEFAULT_CONFIG("pool.ntp.org");
        esp_netif_sntp_init(&sntp);
    } else {
        esp_wifi_set_mode(WIFI_MODE_AP);
        esp_wifi_set_config(WIFI_IF_AP, &ap);
        g_ap_on.store(true);
        ESP_LOGW(kTag, "no Wi-Fi configured: join %s and open http://192.168.4.1/",
                 g_ap_ssid);
    }
    return esp_wifi_start() == ESP_OK;
}

std::string device_id() {
    std::uint8_t mac[6] = {};
    esp_read_mac(mac, ESP_MAC_WIFI_SOFTAP);
    char text[8];
    std::snprintf(text, sizeof(text), "%02X%02X", mac[4], mac[5]);
    return text;
}

bool network_connected() {
    return g_connected.load();
}

std::string network_summary() {
    char text[192];
    const std::uint32_t ip = g_ip.load();
    std::snprintf(text, sizeof(text),
                  "{\"station\":%s,\"connected\":%s,\"ip\":\"%u.%u.%u.%u\",\"ap\":%s,\"ap_ssid\":\"%s\"}",
                  g_station ? "true" : "false", g_connected.load() ? "true" : "false",
                  static_cast<unsigned>(ip & 0xFF), static_cast<unsigned>((ip >> 8) & 0xFF),
                  static_cast<unsigned>((ip >> 16) & 0xFF), static_cast<unsigned>(ip >> 24),
                  g_ap_on.load() ? "true" : "false", g_ap_ssid);
    return text;
}

}  // namespace mc::app
