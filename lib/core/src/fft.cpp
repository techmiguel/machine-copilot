#include "mc/core/fft.hpp"

// The firmware defines MC_FFT_EXTERNAL and links an esp-dsp backend instead
// (src/drivers/fft_esp.cpp). Host builds and tests use this implementation.
#if !defined(MC_FFT_EXTERNAL)

#include <array>
#include <cmath>
#include <utility>

namespace mc::dsp {
namespace {

constexpr double kPi = 3.14159265358979323846;
using Complex = std::complex<double>;

struct TwiddleTable {
    std::array<Complex, kFftSize / 2> values{};
};

const TwiddleTable& twiddles() {
    static const TwiddleTable table = [] {
        TwiddleTable result;
        for (std::size_t index = 0; index < result.values.size(); ++index) {
            const double angle =
                -2.0 * kPi * static_cast<double>(index) /
                static_cast<double>(kFftSize);
            result.values[index] = Complex(std::cos(angle), std::sin(angle));
        }
        return result;
    }();
    return table;
}

}  // namespace

void fft_1024(std::complex<double>* data) noexcept {
    if (data == nullptr) {
        return;
    }

    const std::size_t size = kFftSize;
    for (std::size_t index = 1, reversed = 0; index < size; ++index) {
        std::size_t bit = size >> 1;
        for (; (reversed & bit) != 0U; bit >>= 1) {
            reversed ^= bit;
        }
        reversed ^= bit;
        if (index < reversed) {
            std::swap(data[index], data[reversed]);
        }
    }

    const auto& twiddle = twiddles().values;
    for (std::size_t length = 2; length <= size; length <<= 1) {
        const std::size_t half = length >> 1;
        const std::size_t step = size / length;
        for (std::size_t start = 0; start < size; start += length) {
            for (std::size_t offset = 0; offset < half; ++offset) {
                const Complex even = data[start + offset];
                const Complex odd =
                    data[start + offset + half] * twiddle[offset * step];
                data[start + offset] = even + odd;
                data[start + offset + half] = even - odd;
            }
        }
    }
}

}  // namespace mc::dsp

#endif  // !MC_FFT_EXTERNAL
