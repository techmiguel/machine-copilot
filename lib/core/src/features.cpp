#include "mc/core/features.hpp"

namespace mc {

std::size_t feature_count(SignalKind kind) noexcept {
    switch (kind) {
        case SignalKind::Audio:
            return kAudioFeatureCount;
        case SignalKind::Vibration:
            return kVibrationFeatureCount;
        case SignalKind::Temperature:
            return kTemperatureFeatureCount;
    }
    return 0;
}

}  // namespace mc
