#include "imu.hpp"

#include "board/pins.hpp"
#include "esp_err.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

namespace mc::drivers {
namespace {

constexpr const char* kTag = "mc-imu";
constexpr std::uint8_t kAddress = 0x68;
constexpr int kTimeoutMs = 50;

constexpr std::uint8_t kRegSampleRateDiv = 0x19;
constexpr std::uint8_t kRegConfig = 0x1A;
constexpr std::uint8_t kRegAccelConfig = 0x1C;
constexpr std::uint8_t kRegFifoEnable = 0x23;
constexpr std::uint8_t kRegIntStatus = 0x3A;
constexpr std::uint8_t kRegUserCtrl = 0x6A;
constexpr std::uint8_t kRegPowerMgmt1 = 0x6B;
constexpr std::uint8_t kRegFifoCountH = 0x72;
constexpr std::uint8_t kRegFifoCountL = 0x73;
constexpr std::uint8_t kRegFifoRead = 0x74;
constexpr std::uint8_t kRegWhoAmI = 0x75;

constexpr std::uint8_t kFifoEnableAccel = 0x08;
constexpr std::uint8_t kUserCtrlFifoReset = 0x04;
constexpr std::uint8_t kUserCtrlFifoEnable = 0x40;
constexpr std::uint8_t kFifoOverflowFlag = 0x10;

}  // namespace

Mpu6050::~Mpu6050() {
    shutdown();
}

bool Mpu6050::write_register(std::uint8_t reg, std::uint8_t value) {
    if (device_ == nullptr) {
        return false;
    }
    const std::uint8_t data[] = {reg, value};
    return i2c_master_transmit(device_, data, sizeof(data), kTimeoutMs) == ESP_OK;
}

bool Mpu6050::read_registers(std::uint8_t reg, std::uint8_t* data,
                             std::size_t size) {
    if (device_ == nullptr || data == nullptr || size == 0) {
        return false;
    }
    return i2c_master_transmit_receive(device_, &reg, 1, data, size,
                                       kTimeoutMs) == ESP_OK;
}

bool Mpu6050::initialize() {
    if (device_ != nullptr) {
        return true;
    }

    i2c_master_bus_config_t bus_config{};
    bus_config.i2c_port = I2C_NUM_0;
    bus_config.sda_io_num = board::kImuSda;
    bus_config.scl_io_num = board::kImuScl;
    bus_config.clk_source = I2C_CLK_SRC_DEFAULT;
    bus_config.glitch_ignore_cnt = 7;
    bus_config.flags.enable_internal_pullup = true;

    esp_err_t error = i2c_new_master_bus(&bus_config, &bus_);
    if (error != ESP_OK) {
        ESP_LOGE(kTag, "i2c_new_master_bus failed: %s", esp_err_to_name(error));
        bus_ = nullptr;
        return false;
    }

    i2c_device_config_t device_config{};
    device_config.dev_addr_length = I2C_ADDR_BIT_LEN_7;
    device_config.device_address = kAddress;
    device_config.scl_speed_hz = 400000;

    error = i2c_master_bus_add_device(bus_, &device_config, &device_);
    if (error != ESP_OK) {
        ESP_LOGE(kTag, "i2c_master_bus_add_device failed: %s",
                 esp_err_to_name(error));
        shutdown();
        return false;
    }

    std::uint8_t who_am_i = 0;
    if (!read_registers(kRegWhoAmI, &who_am_i, 1) || who_am_i != kAddress) {
        ESP_LOGE(kTag, "unexpected WHO_AM_I value: 0x%02X", who_am_i);
        shutdown();
        return false;
    }

    // Reset, wake with the X gyro PLL, 1 kHz sample rate, 260 Hz accel DLPF,
    // +/-4 g, accelerometer-only FIFO.
    if (!write_register(kRegPowerMgmt1, 0x80)) {
        shutdown();
        return false;
    }
    vTaskDelay(pdMS_TO_TICKS(100));
    if (!write_register(kRegPowerMgmt1, 0x01)) {
        shutdown();
        return false;
    }
    vTaskDelay(pdMS_TO_TICKS(10));

    struct RegisterValue {
        std::uint8_t reg;
        std::uint8_t value;
    };
    const RegisterValue config[] = {
        {kRegSampleRateDiv, 0x00},
        {kRegConfig, 0x00},
        {kRegAccelConfig, 0x08},
        {kRegFifoEnable, kFifoEnableAccel},
    };
    for (const auto& entry : config) {
        if (!write_register(entry.reg, entry.value)) {
            shutdown();
            return false;
        }
    }

    if (!write_register(kRegUserCtrl, kUserCtrlFifoReset)) {
        shutdown();
        return false;
    }
    vTaskDelay(pdMS_TO_TICKS(2));
    if (!write_register(kRegUserCtrl, kUserCtrlFifoEnable)) {
        shutdown();
        return false;
    }

    faulted_ = false;
    return true;
}

bool Mpu6050::reset_fifo() {
    if (device_ == nullptr) {
        return false;
    }
    if (!write_register(kRegUserCtrl,
                        kUserCtrlFifoEnable | kUserCtrlFifoReset)) {
        faulted_ = true;
        return false;
    }
    vTaskDelay(pdMS_TO_TICKS(2));
    std::uint8_t status = 0;
    if (!read_registers(kRegIntStatus, &status, 1)) {
        faulted_ = true;
        return false;
    }
    faulted_ = false;
    return true;
}

std::size_t Mpu6050::read_fifo(std::int16_t* samples,
                               std::size_t max_samples) {
    if (device_ == nullptr || samples == nullptr || max_samples == 0) {
        faulted_ = true;
        return 0;
    }

    std::uint8_t status = 0;
    if (!read_registers(kRegIntStatus, &status, 1)) {
        faulted_ = true;
        return 0;
    }
    if ((status & kFifoOverflowFlag) != 0) {
        faulted_ = true;
        return 0;
    }

    std::uint8_t count_bytes[2] = {0, 0};
    if (!read_registers(kRegFifoCountH, count_bytes, sizeof(count_bytes))) {
        faulted_ = true;
        return 0;
    }
    const std::size_t byte_count =
        (static_cast<std::size_t>(count_bytes[0]) << 8) | count_bytes[1];
    if (byte_count == 0) {
        return 0;
    }
    if ((byte_count % 6U) != 0U ||
        byte_count > fifo_buffer_.size() ||
        byte_count / 6U > max_samples) {
        faulted_ = true;
        return 0;
    }

    if (!read_registers(kRegFifoRead, fifo_buffer_.data(), byte_count)) {
        faulted_ = true;
        return 0;
    }

    const std::size_t sample_count = byte_count / 6U;
    for (std::size_t sample = 0; sample < sample_count; ++sample) {
        for (std::size_t axis = 0; axis < 3; ++axis) {
            const std::size_t offset = sample * 6U + axis * 2U;
            const std::uint16_t raw =
                (static_cast<std::uint16_t>(fifo_buffer_[offset]) << 8) |
                fifo_buffer_[offset + 1U];
            samples[sample * 3U + axis] = static_cast<std::int16_t>(raw);
        }
    }
    return sample_count;
}

bool Mpu6050::enable_motion_wake(std::uint8_t threshold) {
    struct RegisterValue {
        std::uint8_t reg;
        std::uint8_t value;
    };
    const RegisterValue sequence[] = {
        {kRegUserCtrl, 0x00},          // FIFO off
        {kRegFifoEnable, 0x00},
        {kRegAccelConfig, 0x09},       // +/-4 g, high-pass 5 Hz for motion
        {0x1F, threshold},             // MOT_THR
        {0x20, 0x01},                  // MOT_DUR: 1 ms
        {0x37, 0x20},                  // INT_PIN_CFG: active high, latched
        {0x38, 0x40},                  // INT_ENABLE: motion only
        {0x6C, 0x47},                  // PWR_MGMT_2: 5 Hz wake, gyros off
        {kRegPowerMgmt1, 0x28},        // cycle mode, temperature sensor off
    };
    for (const auto& entry : sequence) {
        if (!write_register(entry.reg, entry.value)) {
            return false;
        }
    }
    std::uint8_t status = 0;
    return read_registers(kRegIntStatus, &status, 1);  // clears a stale latch
}

bool Mpu6050::faulted() const noexcept {
    return faulted_;
}

void Mpu6050::shutdown() {
    if (device_ != nullptr) {
        (void)i2c_master_bus_rm_device(device_);
        device_ = nullptr;
    }
    if (bus_ != nullptr) {
        (void)i2c_del_master_bus(bus_);
        bus_ = nullptr;
    }
}

}  // namespace mc::drivers
