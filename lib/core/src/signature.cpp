#include "mc/core/signature.hpp"

namespace mc {

Signature make_empty_signature(MachineState state) {
    Signature signature;
    signature.state = state;
    return signature;
}

void welford_add(FeatureStats& stats, double value) noexcept {
    const double previous_samples = static_cast<double>(stats.samples);
    ++stats.samples;
    const double samples = static_cast<double>(stats.samples);

    const double delta = value - stats.mean;
    stats.mean += delta / samples;
    const double delta_after = value - stats.mean;
    const double previous_m2 = stats.variance * previous_samples;
    const double m2 = previous_m2 + delta * delta_after;
    stats.variance = m2 / samples;
}

void signature_add(Signature& signature, const FeatureVector& features) noexcept {
    for (std::size_t index = 0; index < kFeatureCount; ++index) {
        welford_add(signature.features[index], features[index]);
    }
}

bool signature_complete(const Signature& signature) noexcept {
    for (const FeatureStats& stats : signature.features) {
        if (stats.samples == 0U) {
            return false;
        }
    }
    return true;
}

}  // namespace mc
