#pragma once

#include <array>
#include <cstdint>

#include "mc/core/features.hpp"
#include "mc/core/state_machine.hpp"

namespace mc {

// Per-feature running moments. The learning update uses Welford's algorithm
// in MC-C4; the fields are intentionally simple so the signature can be
// persisted with a version and CRC later.
struct FeatureStats {
    double mean = 0.0;
    double variance = 0.0;
    std::uint64_t samples = 0;
};

// A v1 signature belongs to one machine state. The rotation frequency is
// learned from vibration and is stored so 1x, 2x and 3x remain comparable.
struct Signature {
    MachineState state = MachineState::Off;
    float rotation_frequency_hz = 0.0F;
    std::array<FeatureStats, kFeatureCount> features{};
};

Signature make_empty_signature(MachineState state = MachineState::Off);

// Online population mean/variance update (Welford). The first sample leaves
// the variance at zero until a second sample is added.
void welford_add(FeatureStats& stats, double value) noexcept;

// Adds one flattened feature vector to a signature.
void signature_add(Signature& signature, const FeatureVector& features) noexcept;

// True when every feature has at least one sample.
bool signature_complete(const Signature& signature) noexcept;

}  // namespace mc
