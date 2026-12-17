#include "raw_capture.hpp"

#include <array>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "board/pins.hpp"
#include "driver/usb_serial_jtag.h"
#include "drivers/i2s_mic.hpp"
#include "drivers/imu.hpp"
#include "drivers/ntc.hpp"
#include "esp_err.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "mc/core/raw_protocol.hpp"

namespace mc::raw_capture {
namespace {

constexpr const char* kTag = "mc-raw";
constexpr std::size_t kCommandLineMax = 64;
constexpr std::uint32_t kMaxSessionSeconds = 3600;
constexpr std::size_t kAudioFrames = drivers::I2sMicrophone::kBlockFrames;
constexpr std::size_t kMaxImuSamples = 170;
constexpr TickType_t kLinkTimeout = pdMS_TO_TICKS(1000);

class LineReader {
  public:
    bool poll(TickType_t wait, char* line, std::size_t line_size) {
        std::uint8_t byte = 0;
        const int received = usb_serial_jtag_read_bytes(&byte, 1, wait);
        if (received != 1) {
            return false;
        }

        if (byte == '\n' || byte == '\r') {
            if (length_ == 0) {
                return false;
            }
            const std::size_t copy_length =
                length_ < line_size - 1 ? length_ : line_size - 1;
            std::memcpy(line, buffer_.data(), copy_length);
            line[copy_length] = '\0';
            length_ = 0;
            return true;
        }

        if (length_ < sizeof(buffer_)) {
            buffer_[length_++] = static_cast<char>(byte);
        }
        // A line that overflows the buffer is truncated; its terminator still
        // releases the reader and the parser reports an unknown command.
        return false;
    }

  private:
    std::array<char, kCommandLineMax> buffer_{};
    std::size_t length_ = 0;
};

class RawCapture {
  public:
    void run();

  private:
    bool initialize();
    bool initialize_link();
    bool initialize_sensors();
    bool ready() const noexcept { return ready_; }
    void send_line(const char* format, ...);
    bool send_block(mc::raw::BlockType type, std::uint32_t sample_count,
                    const std::uint8_t* payload, std::uint32_t payload_bytes);
    bool send_session_end(mc::raw::SessionEndReason reason);
    void run_session(std::uint32_t seconds);
    bool poll_stop();
    void handle_idle_command(const char* line);

    bool ready_ = false;
    LineReader reader_;
    drivers::I2sMicrophone mic_;
    drivers::Mpu6050 imu_;
    drivers::Ntc machine_ntc_;
    drivers::Ntc ambient_ntc_;
    adc_oneshot_unit_handle_t adc_ = nullptr;

    std::array<std::int32_t, kAudioFrames> audio_{};
    std::array<std::int16_t, kMaxImuSamples * 3U> imu_samples_{};
    std::array<std::uint8_t, mc::raw::kMaxFrameSize> frame_{};
    std::uint32_t sequence_ = 0;
};

bool RawCapture::initialize_link() {
    if (usb_serial_jtag_is_driver_installed()) {
        return true;
    }
    usb_serial_jtag_driver_config_t config =
        USB_SERIAL_JTAG_DRIVER_CONFIG_DEFAULT();
    config.tx_buffer_size = 16384;
    config.rx_buffer_size = 512;
    const esp_err_t error = usb_serial_jtag_driver_install(&config);
    if (error != ESP_OK) {
        ESP_LOGE(kTag, "USB Serial/JTAG driver install failed: %s",
                 esp_err_to_name(error));
        return false;
    }
    return true;
}

bool RawCapture::initialize_sensors() {
    bool initialized = true;

    if (!mic_.initialize()) {
        ESP_LOGE(kTag, "I2S microphone initialization failed");
        initialized = false;
    }
    if (!imu_.initialize()) {
        ESP_LOGE(kTag, "MPU6050 initialization failed");
        initialized = false;
    }

    adc_oneshot_unit_init_cfg_t adc_config{};
    adc_config.unit_id = ADC_UNIT_1;
    adc_config.clk_src = ADC_RTC_CLK_SRC_DEFAULT;
    adc_config.ulp_mode = ADC_ULP_MODE_DISABLE;
    esp_err_t error = adc_oneshot_new_unit(&adc_config, &adc_);
    if (error != ESP_OK) {
        ESP_LOGE(kTag, "ADC unit initialization failed: %s",
                 esp_err_to_name(error));
        adc_ = nullptr;
        initialized = false;
    }

    if (adc_ != nullptr) {
        if (!machine_ntc_.initialize(adc_, board::kMachineNtcChannel)) {
            ESP_LOGE(kTag, "machine NTC initialization failed");
            initialized = false;
        }
        if (!ambient_ntc_.initialize(adc_, board::kAmbientNtcChannel)) {
            ESP_LOGE(kTag, "ambient NTC initialization failed");
            initialized = false;
        }
    }

    return initialized;
}

bool RawCapture::initialize() {
    if (!initialize_link()) {
        return false;
    }
    ready_ = initialize_sensors();
    send_line("MC_RAW_READY %d", ready_ ? 1 : 0);
    return true;
}

void RawCapture::send_line(const char* format, ...) {
    char line[kCommandLineMax];
    va_list arguments;
    va_start(arguments, format);
    const int length = std::vsnprintf(line, sizeof(line), format, arguments);
    va_end(arguments);
    if (length <= 0 || static_cast<std::size_t>(length) >= sizeof(line)) {
        return;
    }
    line[length] = '\n';
    const std::uint8_t* data = reinterpret_cast<const std::uint8_t*>(line);
    std::size_t remaining = static_cast<std::size_t>(length) + 1U;
    while (remaining > 0) {
        const int written = usb_serial_jtag_write_bytes(data, remaining,
                                                        kLinkTimeout);
        if (written <= 0) {
            return;
        }
        data += written;
        remaining -= static_cast<std::size_t>(written);
    }
}

bool RawCapture::send_block(mc::raw::BlockType type,
                            std::uint32_t sample_count,
                            const std::uint8_t* payload,
                            std::uint32_t payload_bytes) {
    mc::raw::BlockHeader header;
    header.type = type;
    header.sequence = sequence_++;
    header.timestamp_us =
        static_cast<std::uint64_t>(esp_timer_get_time());
    header.sample_count = sample_count;
    header.payload_bytes = payload_bytes;

    const std::size_t frame_size = mc::raw::encode_block(
        header, payload, frame_.data(), frame_.size());
    if (frame_size == 0) {
        ESP_LOGE(kTag, "failed to encode raw frame");
        return false;
    }

    const std::uint8_t* data = frame_.data();
    std::size_t remaining = frame_size;
    while (remaining > 0) {
        const int written = usb_serial_jtag_write_bytes(data, remaining,
                                                        kLinkTimeout);
        if (written <= 0) {
            ESP_LOGE(kTag, "USB write failed");
            return false;
        }
        data += written;
        remaining -= static_cast<std::size_t>(written);
    }
    return true;
}

bool RawCapture::send_session_end(mc::raw::SessionEndReason reason) {
    const std::uint8_t payload[] = {static_cast<std::uint8_t>(reason)};
    return send_block(mc::raw::BlockType::SessionEnd, 0, payload, 1);
}

bool RawCapture::poll_stop() {
    char line[kCommandLineMax];
    if (!reader_.poll(0, line, sizeof(line))) {
        return false;
    }
    return std::strcmp(line, "STOP") == 0;
}

void RawCapture::run_session(std::uint32_t seconds) {
    const std::int64_t start_us = esp_timer_get_time();
    const std::int64_t end_us =
        start_us + static_cast<std::int64_t>(seconds) * 1000000LL;
    std::int64_t next_temperature_us = start_us;
    std::uint32_t audio_blocks = 0;
    std::uint32_t imu_blocks = 0;
    std::uint32_t temperature_blocks = 0;
    std::uint64_t imu_samples_total = 0;

    sequence_ = 0;
    if (!send_block(mc::raw::BlockType::SessionStart, 0, nullptr, 0)) {
        ESP_LOGE(kTag, "failed to send session start");
        return;
    }
    if (!imu_.reset_fifo()) {
        ESP_LOGE(kTag, "MPU6050 FIFO reset failed");
        (void)send_session_end(mc::raw::SessionEndReason::SensorError);
        return;
    }

    mc::raw::SessionEndReason reason = mc::raw::SessionEndReason::Duration;
    for (;;) {
        if (poll_stop()) {
            reason = mc::raw::SessionEndReason::StopCommand;
            break;
        }

        const std::int64_t now = esp_timer_get_time();
        if (now >= end_us) {
            reason = mc::raw::SessionEndReason::Duration;
            break;
        }

        if (!mic_.read(audio_.data(), kAudioFrames)) {
            reason = mc::raw::SessionEndReason::SensorError;
            break;
        }
        if (!send_block(mc::raw::BlockType::Audio,
                        static_cast<std::uint32_t>(kAudioFrames),
                        reinterpret_cast<const std::uint8_t*>(audio_.data()),
                        static_cast<std::uint32_t>(
                            kAudioFrames * sizeof(std::int32_t)))) {
            reason = mc::raw::SessionEndReason::LinkError;
            break;
        }
        ++audio_blocks;

        const std::size_t imu_count =
            imu_.read_fifo(imu_samples_.data(), kMaxImuSamples);
        if (imu_.faulted()) {
            reason = mc::raw::SessionEndReason::SensorError;
            break;
        }
        if (imu_count > 0) {
            if (!send_block(
                    mc::raw::BlockType::Imu,
                    static_cast<std::uint32_t>(imu_count),
                    reinterpret_cast<const std::uint8_t*>(imu_samples_.data()),
                    static_cast<std::uint32_t>(
                        imu_count * 3U * sizeof(std::int16_t)))) {
                reason = mc::raw::SessionEndReason::LinkError;
                break;
            }
            ++imu_blocks;
            imu_samples_total += imu_count;
        }

        if (now >= next_temperature_us) {
            float temperature[2] = {0.0F, 0.0F};
            if (!machine_ntc_.read_temperature_c(temperature[0]) ||
                !ambient_ntc_.read_temperature_c(temperature[1])) {
                reason = mc::raw::SessionEndReason::SensorError;
                break;
            }
            if (!send_block(
                    mc::raw::BlockType::Temperature, 1,
                    reinterpret_cast<const std::uint8_t*>(temperature),
                    static_cast<std::uint32_t>(sizeof(temperature)))) {
                reason = mc::raw::SessionEndReason::LinkError;
                break;
            }
            ++temperature_blocks;
            next_temperature_us += 1000000LL;
            if (next_temperature_us <= now) {
                next_temperature_us = now + 1000000LL;
            }
        }
    }

    const bool sent_end =
        send_session_end(reason);
    if (sent_end) {
        (void)usb_serial_jtag_wait_tx_done(pdMS_TO_TICKS(1000));
    }
    ESP_LOGI(kTag,
             "session %u s: audio_blocks=%u imu_blocks=%u "
             "imu_samples=%llu temperature_blocks=%u reason=%u end=%d",
             static_cast<unsigned>(seconds), static_cast<unsigned>(audio_blocks),
             static_cast<unsigned>(imu_blocks),
             static_cast<unsigned long long>(imu_samples_total),
             static_cast<unsigned>(temperature_blocks),
             static_cast<unsigned>(reason), sent_end ? 1 : 0);
}

void RawCapture::handle_idle_command(const char* line) {
    if (std::strcmp(line, "PING") == 0) {
        send_line("PONG MC_RAW 1 READY %d", ready() ? 1 : 0);
        return;
    }
    if (std::strcmp(line, "HELP") == 0) {
        send_line("COMMANDS PING START STOP");
        return;
    }
    if (std::strncmp(line, "START ", 6) == 0) {
        char* end = nullptr;
        const unsigned long seconds = std::strtoul(line + 6, &end, 10);
        if (end == line + 6 || *end != '\0' || seconds < 1 ||
            seconds > kMaxSessionSeconds) {
            send_line("ERR invalid_duration");
            return;
        }
        if (!ready()) {
            send_line("ERR sensors_not_ready");
            return;
        }
        run_session(static_cast<std::uint32_t>(seconds));
        return;
    }
    send_line("ERR unknown_command");
}

void RawCapture::run() {
    if (!initialize()) {
        return;
    }

    for (;;) {
        char line[kCommandLineMax];
        if (!reader_.poll(pdMS_TO_TICKS(100), line, sizeof(line))) {
            continue;
        }
        handle_idle_command(line);
    }
}

}  // namespace

void run() {
    static RawCapture capture;
    capture.run();
}

}  // namespace mc::raw_capture
