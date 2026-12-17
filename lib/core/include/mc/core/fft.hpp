#pragma once

#include <complex>
#include <cstddef>

namespace mc::dsp {

inline constexpr std::size_t kFftSize = 1024;

// In-place forward radix-2 DFT. The input is a 1024-sample time-domain buffer;
// after the call data[k] is the complex bin k. The implementation is portable
// C++ and is used by the host feature tests; the ESP32 build is expected to
// provide an esp-dsp backend for the final timing measurement.
void fft_1024(std::complex<double>* data) noexcept;

}  // namespace mc::dsp
