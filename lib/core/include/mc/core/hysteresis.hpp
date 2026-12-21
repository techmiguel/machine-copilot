#pragma once

#include <cstdint>

namespace mc {

struct HysteresisConfig {
    double alpha = 0.1;
    double threshold_on = 3.0;
    double threshold_off = 1.8;
    std::uint32_t raise_count = 10;
    std::uint32_t clear_count = 30;
};

// Everything update() remembers, so it can be kept across deep sleep.
struct HysteresisState {
    double ewma = 0.0;
    std::uint32_t above_count = 0;
    std::uint32_t below_count = 0;
    bool alarm = false;
    bool initialized = false;
};

// EWMA and counter hysteresis. update() is implemented in MC-C4; the
// defaults mirror the v1 design values.
class Hysteresis {
  public:
    explicit Hysteresis(HysteresisConfig config = {}) noexcept;

    // The first update initializes the EWMA to the first distance. The alarm
    // uses the configured threshold and consecutive-decision counts.
    bool update(double distance);
    void reset() noexcept;

    HysteresisState state() const noexcept;
    void restore(const HysteresisState& state) noexcept;

    double ewma() const noexcept;
    bool alarm() const noexcept;
    const HysteresisConfig& config() const noexcept;

  private:
    HysteresisConfig config_;
    double ewma_ = 0.0;
    std::uint32_t above_count_ = 0;
    std::uint32_t below_count_ = 0;
    bool alarm_ = false;
    bool initialized_ = false;
};

}  // namespace mc
