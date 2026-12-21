# Portable signature, scoring and state model

Status: the portable C++ logic and the Python reference are implemented and
covered by synthetic tests. MC-C5 adds the guided learner (with the automatic
`T_start` and rotation estimates), the failure-mode hints and the NVS/HTTP
integration in the firmware. The real MC-T1 alarms are still pending the
prototype. The learner and the hints exist in C++ only; the Python reference
covers the alarm logic.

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

`T_start` is a model parameter, learned by the guided learner below.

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

The firmware stores the blob in NVS (namespace `model`, key `v1`) when
learning ends and loads it at boot; a blob with a wrong version or CRC is
rejected and the module asks to be learned again. `/api/signature` shows it.

## Python reference

`tools/ref/model.py` mirrors Welford, scoring, hysteresis, the state machine,
the off-threshold derivation and the validation threshold derivation. Tests
cover Welford against NumPy, healthy D near 1, the 5-second spike and sustained
drift cases, state transitions, thresholds and variance-floor scoring.

The binary model serialization is currently a C++-only persistence format; the
Python reference covers the alarm logic, not NVS codec parity.

## Guided learning

`Learner` (`lib/core/learner.*`) turns one feature vector per second into a
complete model. Defaults, all in `LearnerConfig`:

| Phase | Ends when | Produces |
|---|---|---|
| `off_baseline` | 120 vectors with the machine off | off signature; off/on thresholds (mean + 3σ of vibration RMS and sound level) |
| `wait_start` | the machine turns on | — |
| `rotation` | 20 per-second estimates after skipping the first 10 s of the run | rotation frequency (median) |
| `collecting` | ≥ 3 recorded starts and ≥ 1200 s of working data | `T_start`, starting and working signatures |
| `validating` | 1800 scored vectors with the machine on | `T_on`, `T_off` |

- The first start is spent on the rotation estimate; only the starts that
  begin once the rotation is known are "recorded". The first 60 s of every
  recorded start are buffered (up to five starts, as float); later vectors go
  straight to the working signature.
- `T_start` = the last second, over the recorded starts, where the vibration
  RMS was more than 3 working standard deviations from the working mean
  (σ floored at 5% of the mean and at 1e-4 g), capped at 60 s. Buffered vectors
  before `T_start` go to the starting signature, the rest to working.
- `fixed_rotation_hz > 0` skips the rotation phase.
- Vibration features that were computed before the rotation was known are not
  learned or scored.

### Rotation estimate

`estimate_rotation_hz()` takes the strongest 5-200 Hz bin of the selected axis,
skipping ±1 Hz around the mains frequency and its second harmonic. It then
looks for subharmonics f/k, k = 5..2, from the lowest up, and takes the first
one that still carries at least 20% of the peak, so a blade-pass tone at
N × 1x does not replace 1x. Parabolic interpolation refines the bin.

A healthy, well-balanced fan may have a 1x line below 20% of its blade-pass
tone; then the estimate is the blade-pass frequency. The panel shows the value
in Hz and rpm so it can be checked, and `fixed_rotation_hz` overrides it.

## Runtime decision

- Off is not scored: its signature describes the room, and a noisy room must
  not raise a machine alarm. The EWMA holds while the machine is off.
- In starting and working, D is scored against that state's signature and fed
  to the hysteresis with the learned `T_on` / `T_off`.
- Learning suspends alarms; a new model replaces the old one only when its
  validation ends.

## Failure-mode hints

`hint_for()` (`lib/core/hints.*`) names the feature group of the largest |z|,
only when |z| ≥ 3:

| Largest z magnitude in | Hint |
|---|---|
| rotation 1x | imbalance |
| rotation 2x | misalignment |
| rotation 3x, vibration bands | looseness |
| vibration RMS | vibration |
| 8-16 kHz bands, envelope kurtosis | bearing |
| sound total level | noise |
| ΔT, ΔT slope | thermal |

They are hints, never a diagnosis.
