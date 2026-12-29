# Feedback loop study (2026-12-29)

Tracking issue: [#6](https://github.com/rhdghcks/stm32-dsp-delay-effect/issues/6).

The STM32H750 delay currently uses a single recursive ring buffer, a one-pole
low-pass in the feedback path, a maximum feedback coefficient of 0.94 and a
hard clamp on the buffer write. Increasing feedback toward unity extends the
tail dramatically. The questions are how much computation recursion saves and
whether saturation alone can suppress self-sustained repeats.

## 1. Direct echo summation versus recursion

Hypothesis: for fixed integer delay D and gain g, the recursive representation
reduces the per-sample work and stored history as the number of audible repeats
increases.

For a zero-initialized system and wet-only output,

```text
finite:     yK[n] = sum(k=1..K, g^(k-1) * x[n-kD])
recursive:  y[n]  = x[n-D] + g*y[n-D]
```

The latter can be computed by reading one ring entry and writing
`x[n] + g * wet`. The finite output equals the recursive output for
`0 <= n < (K+1)D`, because all later terms still refer to zero initial history.
For bounded input magnitude A and |g| < 1, the omitted infinite tail is bounded
by `A * |g|^K / (1-|g|)`. Beyond that early horizon the two systems have
different impulse responses by construction.

The benchmark uses 48 kHz, D = 960 (20 ms), g = 0.85, deterministic
pseudorandom input with A = 0.1, and 32-bit float buffers. Echo weights are
precomputed. Both implementations read before writing and use a circular
buffer. It also checks an impulse at the first omitted echo.

Measured on an x86-64 host reporting AMD EPYC 9V74, GCC 14.2.0, C++17, -O2.
The median of five 480,000-sample timings follows one warm-up pass for each
implementation. The timed loop includes absolute-value accumulation for its
output checksum. Float payload excludes allocation/container overhead and
includes the finite sum's K weights.

| K | Direct bytes | Recursive bytes | Max error in equal horizon | Max error after horizon | Tail bound | Direct ns/sample | Recursive ns/sample |
| ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 4 | 15,376 | 3,840 | 2.98e-8 | 0.142915 | 0.348004 | 3.18 | 0.86 |
| 16 | 61,504 | 3,840 | 8.94e-8 | 0.020329 | 0.049501 | 13.35 | 0.96 |
| 64 | 246,016 | 3,840 | 2.09e-7 | 8.34e-6 | 2.03e-5 | 58.12 | 0.85 |
| 128 | 492,032 | 3,840 | 2.68e-7 | 2.38e-7 | 6.16e-10 | 112.67 | 0.82 |

At K=128 the theoretical tail bound is smaller than accumulated floating-point
roundoff. The comparison allows 2e-6 absolute numerical tolerance in addition
to the analytical tail bound. The direct algorithm performs K delayed reads
and K multiply-add terms per sample, holding KD samples and K weights.
The recursive algorithm performs one delayed read and one multiply-add,
holding D samples. Work scales as O(K) versus O(1). The host result at
K=128 corresponds to about 138x elapsed-time speedup in this simplified model.

The production buffer reserves 96,002 floats (384,008 bytes) to support
up to two seconds plus interpolation. Its filter, time modulation, parameter
smoothing and other controls add work. The measured timings are host-only,
and the model cannot establish the actual Cortex-M7 callback timing or SDRAM
access cost. The target audio deadline is 1 ms for 48 frames.

## 2. High-feedback stability

Hypothesis: with requested feedback at or above unity, clipping bounds
amplitude but can preserve a nonzero periodic signal. A strictly sub-unity
effective gain produces decay, with a slower decay as the small-signal gain
approaches one.

The simplified fixed-delay loop uses the same feedback-filter topology as
the firmware: wet = low-pass(delayed sample), followed by a buffer write
from input and feedback. The initial experiment uses alpha = 1 (filter
bypassed), then repeats the near-DC test with the firmware's alpha endpoints.

Four policies are exercised:

- Fixed ceiling: effective gain = min(requested gain, 0.94), with a hard write clamp.
- Hard clip: apply requested gain and clamp the complete write to [-1, 1].
- Soft clip: apply requested gain and tanh to the complete write.
- Adaptive gain: effective gain = min(requested gain, 0.995) /
  (1 + 2 * max(0, abs(wet) - 0.35)), with a hard write clamp.
  This instantaneous amplitude-dependent law is an exploratory comparator.

Input is a 20 ms DC or 1 kHz sinusoidal burst of peak 0.5, followed by 32 s of
zero input. Each repeat window is 20 ms. The experiment tracks peak, last
window RMS and mean, and the first window boundary after the last peak at or
above 0.001 FS (-60 dBFS). This threshold is relative to full scale.
The checks test boundedness, decay and persistence. The DC stimulus probes
the maximum low-pass gain, and the sine stimulus checks sustained AC output.

### Measured decay at requested gain 1.05

| Stimulus, alpha | Policy | Maximum peak | Last peak (32 s) | Last RMS | Time below -60 dBFS |
| --- | --- | ---: | ---: | ---: | ---: |
| DC, 1 | Fixed ceiling | 0.500 | 5.32e-44 | 5.32e-44 | 2.02 s |
| DC, 1 | Hard clip | 1.000 | 1.000 | 1.000 | >32 s |
| DC, 1 | Soft clip | 0.462 | 0.371 | 0.371 | >32 s |
| DC, 1 | Adaptive gain | 0.500 | 1.17e-4 | 1.17e-4 | 23.44 s |
| 1 kHz, 1 | Fixed ceiling | 0.500 | 5.32e-44 | 3.82e-44 | 2.02 s |
| 1 kHz, 1 | Hard clip | 1.000 | 1.000 | 0.979 | >32 s |
| 1 kHz, 1 | Soft clip | 0.462 | 0.371 | 0.363 | >32 s |
| 1 kHz, 1 | Adaptive gain | 0.500 | 1.17e-4 | 9.68e-5 | 23.44 s |

All four sine rows have zero last-window mean in this simulation. The two
above-unity clipping-only rows therefore contain sustained AC output.
At gain 1.0, hard clipping retains the DC burst amplitude 0.5 and tanh
decays much more slowly (last peak 0.0306), remaining above the threshold
at 32 s. At requested gain 0.94 every policy decays below the threshold
within 2.02 s with the filter bypassed.

### Measured effect of the tone filter, near-DC at gain 1.05

| Alpha | Fixed ceiling time | Hard clip last peak | Soft clip last peak | Adaptive time |
| ---: | ---: | ---: | ---: | ---: |
| 0.0875 | 2.04 s | 1.000 | 0.371 | 23.70 s |
| 0.6536 | 2.04 s | 1.000 | 0.371 | 23.46 s |

The production one-pole transfer function is
`H(z) = alpha / (1 - (1-alpha)z^(-1))`. With fixed delay D, the linearized
loop transfer is `L(z) = g * H(z) * z^(-D)`. A sufficient small-gain
stability condition is `sup_w |g H(exp(j*w))| < 1`. Its maximum magnitude
is at DC, where the low-pass gain is one. For example, at 1 kHz the
calculated filter magnitudes are 0.574 and 0.993 for the two alpha endpoints.
The filter progressively attenuates high frequencies on each repeat, yet
a loop with g = 1.05 still has above-unity gain near DC.

The hard clamp is locally linear below its knee. Likewise tanh has a
unit derivative at zero, so its small-signal feedback gain is still g.
At g=1.05 the unfiltered soft-clip recurrence has a nonzero equilibrium
satisfying `a = tanh(1.05*a)`, approximately 0.371. This explains why
bounded output and decay are distinct engineering requirements.

For an ideal linear delay, relative amplitude decays as g^m after m
round trips. Its analytical T60 is `D_seconds * log(0.001)/log(g)`.
At 20 ms this is 2.23 s for g=0.94 and 27.56 s for g=0.995.
At 2 s the corresponding values are 223.28 s and 2,756.19 s.
The adaptive law lowers high-level gain while retaining a near-unity
small-signal ceiling, so long tails depend strongly on delay time.
These theoretical relative T60 values use a different reference from
the measured absolute -60 dBFS threshold.

## 3. Decision and next experiment

The current 0.94 ceiling is the conservative production baseline. The
adaptive candidate gives a much longer tail while restoring decay, but the
instantaneous gain change affects waveform shape, and its near-unity
small-signal gain can create impractically long tails at long delay times.
The next design comparison should use a delay-time-dependent gain ceiling
derived from a desired T60, compare instantaneous versus envelope-smoothed
gain reduction, and measure harmonic distortion and spectrum with sinusoidal
and multitone stimuli. Evaluate noise and timing on actual hardware before
selecting the feedback policy for the pedal.

## 4. Questions for Multimedia Signal Processing faculty

These are questions for a future discussion. Faculty advice is pending.

1. For a variable-delay feedback loop with interpolation and a one-pole
   low-pass, is a worst-case loop-gain bound sufficient for designing
   decay, or would a more useful analysis include the time-varying reads?
2. If we want long repeats near unity without persistent oscillation,
   would a desired-T60 gain law and envelope-controlled gain reduction
   be appropriate? How should the attack and release relate to delay
   time and the musical signal?
3. What metrics would best compare the candidates: decay time, output
   spectrum, harmonic distortion and transient preservation? In particular,
   how should a low-frequency sustained mode be detected and controlled
   without excessively shortening the tail?

## Reproduction

From the repository root:

```sh
make -C tests check
make -C tests benchmark
```

The first command runs the existing firmware regression checks and the
deterministic comparisons in both study executables. The second prints
the host benchmark results; timings are expected to vary by machine.
The study executables use synthetic test signals and a separate
fixed-delay model. Hardware measurements and listening tests are pending.
