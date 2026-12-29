#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <cstddef>
#include <iomanip>
#include <iostream>
#include <limits>

namespace
{
constexpr std::size_t kDelay = 960; // 20 ms at 48 kHz
constexpr std::size_t kRepeats = 1600; // 32 s of silence following the burst
constexpr float kThreshold = 0.001f; // -60 dBFS amplitude
constexpr float kCeiling = 0.94f;
constexpr float kAdaptiveCeiling = 0.995f;

enum class Stimulus
{
    DcBurst,
    SineBurst,
};

enum class Policy
{
    FixedCeiling,
    HardClip,
    SoftClip,
    AdaptiveGain,
};

const char* Name(Policy policy)
{
    switch (policy)
    {
        case Policy::FixedCeiling: return "fixed-ceiling";
        case Policy::HardClip: return "hard-clip";
        case Policy::SoftClip: return "soft-clip";
        case Policy::AdaptiveGain: return "adaptive-gain";
    }
    return "";
}

// Isolated fixed integer delay. The filter update matches the production
// topology. Alpha = 1 bypasses filtering to isolate the feedback law.
class FeedbackLoop
{
  public:
    FeedbackLoop(Policy policy, float requested_gain, float alpha)
        : policy_(policy), gain_(requested_gain), alpha_(alpha)
    {
    }

    float Process(float input)
    {
        filtered_ += alpha_ * (history_[write_] - filtered_);
        float effective_gain = gain_;
        if (policy_ == Policy::FixedCeiling)
            effective_gain = std::min(gain_, kCeiling);
        if (policy_ == Policy::AdaptiveGain)
        {
            // Apply instantaneous gain reduction only above a moderate level.
            // The strict small-signal ceiling guarantees decay even near zero.
            const float excess = std::max(0.0f, std::fabs(filtered_) - 0.35f);
            effective_gain = std::min(gain_, kAdaptiveCeiling) / (1.0f + 2.0f * excess);
        }
        const float write = input + effective_gain * filtered_;
        if (policy_ == Policy::SoftClip)
            history_[write_] = std::tanh(write);
        else
            history_[write_] = std::clamp(write, -1.0f, 1.0f);
        if (++write_ == history_.size())
            write_ = 0;
        return filtered_;
    }

  private:
    Policy policy_;
    float gain_;
    float alpha_;
    std::array<float, kDelay> history_{};
    std::size_t write_ = 0;
    float filtered_ = 0.0f;
};

struct Result
{
    float first_peak = 0.0f;
    float maximum_peak = 0.0f;
    float last_peak = 0.0f;
    double last_rms = 0.0;
    double last_mean = 0.0;
    std::size_t last_above_threshold = 0;
};

Result Run(Policy policy, float gain, float alpha, Stimulus stimulus)
{
    FeedbackLoop loop(policy, gain, alpha);
    // A nonzero constant burst probes the near-DC loop mode, including
    // the case where the tone low-pass has unity gain at DC.
    for (std::size_t i = 0; i < kDelay; ++i)
    {
        float input = 0.5f;
        if (stimulus == Stimulus::SineBurst)
        {
            // 1 kHz, exactly 20 periods per delay with symmetric samples.
            const auto phase = i % 48;
            constexpr double pi = 3.141592653589793;
            const auto half_phase = static_cast<double>(phase % 24);
            input = 0.5f * static_cast<float>(std::sin(pi * half_phase / 24.0));
            if (phase >= 24)
                input = -input;
        }
        loop.Process(input);
    }

    Result result;
    for (std::size_t repeat = 1; repeat <= kRepeats; ++repeat)
    {
        float peak = 0.0f;
        double sum = 0.0;
        double sum_of_squares = 0.0;
        for (std::size_t i = 0; i < kDelay; ++i)
        {
            const float output = loop.Process(0.0f);
            assert(std::isfinite(output));
            assert(std::fabs(output) <= 1.0f + 0.000001f);
            peak = std::max(peak, std::fabs(output));
            sum += output;
            sum_of_squares += static_cast<double>(output) * output;
        }
        if (repeat == 1)
            result.first_peak = peak;
        result.maximum_peak = std::max(result.maximum_peak, peak);
        result.last_peak = peak;
        result.last_rms = std::sqrt(sum_of_squares / static_cast<double>(kDelay));
        result.last_mean = sum / static_cast<double>(kDelay);
        if (peak >= kThreshold)
            result.last_above_threshold = repeat;
    }
    return result;
}

void CheckAndReport(Policy policy, float gain, float alpha,
                    Stimulus stimulus = Stimulus::DcBurst)
{
    const auto result = Run(policy, gain, alpha, stimulus);
    const bool contractive = policy == Policy::FixedCeiling
                             || policy == Policy::AdaptiveGain || gain < 1.0f;
    // With zero input and all loop coefficients in [0,1), the fixed-delay
    // model must decay. Saturating a gain at or above unity may leave a
    // persistent signal. At exactly unity tanh decays very slowly.
    assert(result.first_peak > 0.4f);
    if (contractive)
        assert(result.last_peak < kThreshold);
    else if (gain > 1.0f)
        assert(result.last_peak > 0.1f);
    else if (policy == Policy::HardClip)
        assert(result.last_peak > 0.3f);

    if (stimulus == Stimulus::SineBurst && gain > 1.0f && !contractive)
    {
        assert(result.last_rms > 0.1);
        assert(std::fabs(result.last_mean) < 0.005);
    }

    const double below_ms = result.last_above_threshold == kRepeats
                            ? std::numeric_limits<double>::infinity()
                            : static_cast<double>(result.last_above_threshold) * 20.0;
    std::cout << (stimulus == Stimulus::DcBurst ? "dc" : "1kHz") << ','
              << Name(policy) << ',' << gain << ',' << alpha << ','
              << result.first_peak << ',' << result.maximum_peak << ','
              << result.last_peak << ',' << result.last_rms << ',' << result.last_mean
              << ',' << below_ms << '\n';
}
} // namespace

int main()
{
    constexpr std::array<Policy, 4> policies{Policy::FixedCeiling, Policy::HardClip,
                                              Policy::SoftClip, Policy::AdaptiveGain};
    std::cout << std::setprecision(8);
    std::cout << "stimulus,policy,requested_gain,tone_alpha,first_peak,max_peak,last_peak,"
                 "last_rms,last_mean,ms_until_below_minus60_dbfs\n";
    for (float gain : {0.94f, 1.0f, 1.05f})
    {
        for (Policy policy : policies)
            CheckAndReport(policy, gain, 1.0f);
    }
    for (float alpha : {0.0875f, 0.6536f})
    {
        for (Policy policy : policies)
            CheckAndReport(policy, 1.05f, alpha);
    }
    for (Policy policy : policies)
        CheckAndReport(policy, 1.05f, 1.0f, Stimulus::SineBurst);
    std::cout << "PASS: bounded amplitudes, decay for contractive loops, and sustained "
                 "feedback for above-unity saturating loops\n";
}
