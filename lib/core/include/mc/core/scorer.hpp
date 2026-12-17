#pragma once

#include <array>

#include "mc/core/features.hpp"
#include "mc/core/signature.hpp"

namespace mc {

struct ScorerConfig {
    // Design starting value; tune it with healthy validation data.
    double variance_floor = 1e-6;
};

struct ScoreResult {
    double distance = 0.0;
    std::array<double, kFeatureCount> z{};
};

// Scores a feature vector against a learned signature:
// z = (x - mean) / sqrt(max(variance, variance_floor)),
// D = mean(z^2) over all v1 features.
class Scorer {
  public:
    explicit Scorer(ScorerConfig config = {}) noexcept;

    ScoreResult score(const Signature& signature,
                      const FeatureVector& features) const noexcept;

    const ScorerConfig& config() const noexcept;

  private:
    ScorerConfig config_{};
};

}  // namespace mc
