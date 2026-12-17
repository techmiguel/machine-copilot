#include "mc/core/scorer.hpp"

#include <algorithm>
#include <cmath>

namespace mc {

Scorer::Scorer(ScorerConfig config) noexcept : config_(config) {}

ScoreResult Scorer::score(const Signature& signature,
                          const FeatureVector& features) const noexcept {
    ScoreResult result;
    const double floor = config_.variance_floor > 0.0
                             ? config_.variance_floor
                             : 0.0;
    double distance_sum = 0.0;

    for (std::size_t index = 0; index < kFeatureCount; ++index) {
        const FeatureStats& stats = signature.features[index];
        const double variance = std::max(stats.variance, floor);
        const double z =
            variance > 0.0 ? (features[index] - stats.mean) /
                                 std::sqrt(variance)
                           : 0.0;
        result.z[index] = z;
        distance_sum += z * z;
    }

    result.distance = distance_sum / static_cast<double>(kFeatureCount);
    return result;
}

const ScorerConfig& Scorer::config() const noexcept {
    return config_;
}

}  // namespace mc
