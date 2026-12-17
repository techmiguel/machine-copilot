#pragma once

#include <array>

#include "mc/core/features.hpp"
#include "mc/core/signature.hpp"

namespace mc {

struct ScoreResult {
    double distance = 0.0;
    std::array<double, kFeatureCount> z{};
};

// Computes D from the learned signature. The implementation and the variance
// floor are part of MC-C4.
class Scorer {
  public:
    static ScoreResult score(const Signature& signature,
                             const std::array<double, kFeatureCount>& features);
};

}  // namespace mc
