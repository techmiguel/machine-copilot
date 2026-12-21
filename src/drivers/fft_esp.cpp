// ESP32-S3 backend for mc::dsp::fft_1024 (lib/core builds its portable
// double-precision FFT only when MC_FFT_EXTERNAL is not defined). The S3 has
// no double-precision FPU, so the transform runs in float with esp-dsp and
// the rest of the feature code keeps its double arithmetic.
#if defined(MC_FFT_EXTERNAL)

#include <complex>

#include "dsps_fft2r.h"
#include "esp_log.h"
#include "mc/core/fft.hpp"

namespace mc::dsp {

void fft_1024(std::complex<double>* data) noexcept {
    static const bool initialized = [] {
        const esp_err_t error = dsps_fft2r_init_fc32(nullptr, kFftSize);
        if (error != ESP_OK) {
            ESP_LOGE("mc-fft", "dsps_fft2r_init_fc32 failed: %d", error);
        }
        return error == ESP_OK;
    }();
    if (data == nullptr || !initialized) {
        return;
    }
    // On the caller's stack so the audio and decision tasks can both use it.
    alignas(16) float buffer[2 * kFftSize];
    for (std::size_t index = 0; index < kFftSize; ++index) {
        buffer[2 * index] = static_cast<float>(data[index].real());
        buffer[2 * index + 1] = static_cast<float>(data[index].imag());
    }
    dsps_fft2r_fc32(buffer, kFftSize);
    dsps_bit_rev_fc32(buffer, kFftSize);
    for (std::size_t index = 0; index < kFftSize; ++index) {
        data[index] = std::complex<double>(buffer[2 * index],
                                           buffer[2 * index + 1]);
    }
}

}  // namespace mc::dsp

#endif  // MC_FFT_EXTERNAL
