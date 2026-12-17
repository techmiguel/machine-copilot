#include "i2s_mic.hpp"

#include "board/pins.hpp"
#include "esp_err.h"
#include "esp_log.h"
#include "mc/core/features.hpp"

namespace mc::drivers {
namespace {

constexpr const char* kTag = "mc-i2s";

}  // namespace

I2sMicrophone::~I2sMicrophone() {
    shutdown();
}

bool I2sMicrophone::initialize() {
    if (rx_ != nullptr) {
        return true;
    }

    i2s_chan_config_t channel_config =
        I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
    channel_config.dma_desc_num = 8;
    channel_config.dma_frame_num = kBlockFrames;

    esp_err_t error = i2s_new_channel(&channel_config, nullptr, &rx_);
    if (error != ESP_OK) {
        ESP_LOGE(kTag, "i2s_new_channel failed: %s", esp_err_to_name(error));
        rx_ = nullptr;
        return false;
    }

    i2s_std_config_t std_config{};
    std_config.clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(mc::kAudioSampleRateHz);
    std_config.slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(
        I2S_DATA_BIT_WIDTH_32BIT, I2S_SLOT_MODE_STEREO);
    std_config.gpio_cfg.mclk = I2S_GPIO_UNUSED;
    std_config.gpio_cfg.bclk = board::kMicBclk;
    std_config.gpio_cfg.ws = board::kMicWs;
    std_config.gpio_cfg.dout = I2S_GPIO_UNUSED;
    std_config.gpio_cfg.din = board::kMicSd;

    error = i2s_channel_init_std_mode(rx_, &std_config);
    if (error != ESP_OK) {
        ESP_LOGE(kTag, "i2s_channel_init_std_mode failed: %s",
                 esp_err_to_name(error));
        shutdown();
        return false;
    }

    error = i2s_channel_enable(rx_);
    if (error != ESP_OK) {
        ESP_LOGE(kTag, "i2s_channel_enable failed: %s", esp_err_to_name(error));
        shutdown();
        return false;
    }

    enabled_ = true;
    return true;
}

bool I2sMicrophone::read(std::int32_t* destination, std::size_t frames) {
    if (rx_ == nullptr || !enabled_ || destination == nullptr || frames == 0 ||
        frames > kBlockFrames) {
        return false;
    }

    const std::size_t requested_bytes =
        frames * 2U * sizeof(std::int32_t);
    std::size_t bytes_read = 0;
    const esp_err_t error = i2s_channel_read(
        rx_, stereo_.data(), requested_bytes, &bytes_read, 100);
    if (error != ESP_OK || bytes_read != requested_bytes) {
        return false;
    }

    for (std::size_t index = 0; index < frames; ++index) {
        // INMP441 data is 24-bit and left-justified in the 32-bit left slot.
        destination[index] = stereo_[2U * index] >> 8;
    }
    return true;
}

void I2sMicrophone::shutdown() {
    if (rx_ == nullptr) {
        return;
    }
    if (enabled_) {
        (void)i2s_channel_disable(rx_);
        enabled_ = false;
    }
    (void)i2s_del_channel(rx_);
    rx_ = nullptr;
}

}  // namespace mc::drivers
