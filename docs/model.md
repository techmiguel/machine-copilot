# Portable signature, scoring and state model

Status: the portable C++ logic and the Python reference are implemented and
covered by synthetic tests. The real MC-T1 alarms, the NVS/HTTP integration,
the automatic estimation of `T_start` from the three learning starts and the
failure-mode hint classification are still pending the prototype.

## Welford signature

Each state has a `Signature` with one `FeatureStats` per v1 feature. The
statistics are the population mean and variance, updated with Welford's
algorithm:

```text
n  = n + 1
d  = x - mean
mean = mean + d / n
d2 = x - mean
M2 = variance * (n - 1) + d * d2
variance = M2 / n
```

The first sample leaves the variance at zero. A signature is complete when
every one of the 20 features has at least one sample. The state and the learned
rotation frequency are stored in each signature.

The learning session, the "20 minutes in working" minimum, the three starts and
the button/API trigger are application-level orchestration. The portable core
provides `signature_add()` for each feature vector.

## Scoring

```text
z[i] = (x[i] - mean[i]) / sqrt(max(variance[i], variance_floor))
D    = mean(z[i]^2 over all 20 v1 features)
```

`variance_floor` is configurable, with a design starting value of `1e-6`. A
healthy machine is expected to produce D around 1. The floor is a starting
design value, not a measured calibration.

## Hysteresis

`Hysteresis` defaults to alpha 0.1, `threshold_on` 3.0, `threshold_off` 1.8,
10 consecutive decisions to raise and 30 consecutive decisions to clear. The
first update initializes the EWMA to the first distance; subsequent updates use
the usual EWMA recurrence.

While clear, the alarm is raised when the EWMA stays strictly above
`threshold_on` for `raise_count` decisions. While raised, it is cleared when
the EWMA stays strictly below `threshold_off` for `clear_count` decisions.

## Alarm thresholds from validation

After healthy validation, `derive_alarm_thresholds()` applies:

```text
T_on  = max(3, 1.5 * percentile_99.9(validation D))
T_off = 0.6 * T_on
```

The percentile uses linear interpolation, matching NumPy's default linear
percentile. The function is in `lib/core/model.*`.

## Off/on boundary and state machine

The off state means both vibration RMS and sound total level are below their
learned thresholds. The portable helper derives each threshold as:

```text
threshold = off_state_mean + sigma_margin * sqrt(max(off_state_variance, floor))
```

The design starting values are `sigma_margin = 3` and `floor = 1e-6`. These are
design defaults, not measurements.

`StateMachine` reads `vibration_rms_g`, `sound_level_dbfs` and a monotonic
timestamp. It transitions:

```text
both below thresholds           -> off
off -> either metric above       -> starting, then working after T_start seconds
working with both below          -> off
```

`T_start` is a model parameter. The three learning starts can measure it, but
the automatic extraction rule has not been implemented yet.

## Portable persistence

`encode_model()` returns the v1 blob for NVS storage. The blob contains:

- three signature blocks in `off`, `starting`, `working` order;
- state, rotation frequency, and mean/variance/sample count for every feature;
- `T_start`, off thresholds, `T_on` and `T_off`;
- a CRC-32 over every preceding byte.

All multi-byte fields are little endian. Version is 1; the magic is `MCM`.
`decode_model()` validates the length, magic version, feature count, states,
finite values and CRC. The model type is statically checked to stay at or below
2 KB, and the encoded model is tested to fit in 2 KB.

The blob is not yet written to NVS and there are no HTTP endpoints yet. Those
are firmware integration work for the next stage.

## Python reference

`tools/ref/model.py` mirrors Welford, scoring, hysteresis, the state machine,
the off-threshold derivation and the validation threshold derivation. Tests
cover Welford against NumPy, healthy D near 1, the 5-second spike and sustained
drift cases, state transitions, thresholds and variance-floor scoring.

The binary model serialization is currently a C++-only persistence format; the
Python reference covers the alarm logic, not NVS codec parity.

Failure-mode hints (1x imbalance, 2x misalignment, harmonics/looseness, bearing
bands and thermal drift) are left for the presentation layer: the signed z
vector is available, but the hint thresholds and messages have not been
implemented.
