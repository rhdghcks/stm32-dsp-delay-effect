#include <algorithm>
#include <array>
#include <cassert>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iomanip>
#include <iostream>
#include <string_view>
#include <vector>

namespace
{
constexpr std::size_t kDelay = 960; // 20 ms at 48 kHz
constexpr float kGain = 0.85f;
constexpr float kInputPeak = 0.1f;

class DirectEchoes
{
  public:
    explicit DirectEchoes(std::size_t taps)
        : history_(taps * kDelay), gains_(taps)
    {
        float gain = 1.0f;
        for (float& weight : gains_)
        {
            weight = gain;
            gain *= kGain;
        }
    }

    float Process(float input)
    {
        float wet = 0.0f;
        std::size_t read = write_;
        for (float gain : gains_)
        {
            read = read >= kDelay ? read - kDelay : read + history_.size() - kDelay;
            wet += gain * history_[read];
        }
        history_[write_] = input;
        if (++write_ == history_.size())
            write_ = 0;
        return wet;
    }

    std::size_t PayloadBytes() const
    {
        return (history_.size() + gains_.size()) * sizeof(float);
    }

  private:
    std::vector<float> history_;
    std::vector<float> gains_;
    std::size_t write_ = 0;
};

class RecursiveEchoes
{
  public:
    float Process(float input)
    {
        const float wet = history_[write_];
        history_[write_] = input + kGain * wet;
        if (++write_ == history_.size())
            write_ = 0;
        return wet;
    }

    std::size_t PayloadBytes() const
    {
        return history_.size() * sizeof(float);
    }

  private:
    std::array<float, kDelay> history_{};
    std::size_t write_ = 0;
};

std::vector<float> MakeInput(std::size_t samples)
{
    std::vector<float> input(samples);
    std::uint32_t state = 123456789u;
    for (float& sample : input)
    {
        state = state * 1664525u + 1013904223u;
        sample = kInputPeak * (static_cast<float>(state >> 8) / 8388608.0f - 1.0f);
    }
    return input;
}

void CheckAgreement(std::size_t taps)
{
    DirectEchoes direct(taps);
    RecursiveEchoes recursive;
    const std::size_t equal_samples = (taps + 1) * kDelay;
    const auto input = MakeInput(equal_samples + 4 * kDelay);
    const double tail_bound = kInputPeak * std::pow(static_cast<double>(kGain), taps)
                              / (1.0 - kGain);
    double equal_error = 0.0;
    double tail_error = 0.0;
    for (std::size_t i = 0; i < input.size(); ++i)
    {
        const double error = std::fabs(static_cast<double>(direct.Process(input[i]))
                                       - recursive.Process(input[i]));
        if (i < equal_samples)
            equal_error = std::max(equal_error, error);
        else
            tail_error = std::max(tail_error, error);
    }
    // The finite sum and recursive implementation have the same first K echoes.
    // Beyond that horizon the recursive implementation retains its IIR tail.
    constexpr double tolerance = 0.000002;
    assert(equal_error < tolerance);
    assert(tail_error <= tail_bound + tolerance);

    DirectEchoes impulse_direct(taps);
    RecursiveEchoes impulse_recursive;
    for (std::size_t i = 0; i <= equal_samples; ++i)
    {
        const float input_sample = i == 0 ? 0.1f : 0.0f;
        const float finite = impulse_direct.Process(input_sample);
        const float infinite = impulse_recursive.Process(input_sample);
        if (i == equal_samples)
        {
            assert(finite == 0.0f);
            assert(std::fabs(infinite - 0.1 * std::pow(static_cast<double>(kGain), taps))
                   < tolerance);
        }
        else
            assert(std::fabs(finite - infinite) < tolerance);
    }

    std::cout << taps << ',' << direct.PayloadBytes() << ',' << recursive.PayloadBytes()
              << ',' << equal_error << ',' << tail_error << ',' << tail_bound << '\n';
}

struct Measurement
{
    double ns_per_sample;
    double checksum;
};

template <typename Echo>
Measurement Measure(Echo& echo, const std::vector<float>& input)
{
    const auto start = std::chrono::steady_clock::now();
    double checksum = 0.0;
    for (float sample : input)
        checksum += std::fabs(echo.Process(sample));
    const auto end = std::chrono::steady_clock::now();
    const double ns = std::chrono::duration<double, std::nano>(end - start).count();
    return {ns / static_cast<double>(input.size()), checksum};
}

void Benchmark(std::size_t taps, const std::vector<float>& input)
{
    DirectEchoes direct(taps);
    RecursiveEchoes recursive;
    // Warm both histories before timing. Print checksums to consume outputs.
    Measure(direct, input);
    Measure(recursive, input);
    std::array<double, 5> direct_times{};
    std::array<double, 5> recursive_times{};
    double checksum = 0.0;
    for (std::size_t i = 0; i < direct_times.size(); ++i)
    {
        const auto d = Measure(direct, input);
        const auto r = Measure(recursive, input);
        direct_times[i] = d.ns_per_sample;
        recursive_times[i] = r.ns_per_sample;
        checksum += d.checksum + r.checksum;
    }
    std::sort(direct_times.begin(), direct_times.end());
    std::sort(recursive_times.begin(), recursive_times.end());
    std::cout << taps << ',' << direct_times[2] << ',' << recursive_times[2]
              << ',' << checksum << '\n';
}
} // namespace

int main(int argc, char** argv)
{
    constexpr std::array<std::size_t, 4> taps{4, 16, 64, 128};
    std::cout << std::setprecision(9);
    std::cout << "taps,direct_float_bytes,recursive_float_bytes,"
                 "max_equal_error,max_tail_error,tail_bound\n";
    for (std::size_t count : taps)
        CheckAgreement(count);
    std::cout << "PASS: finite/recursive echo equivalence and omitted-tail bound\n";
    if (argc == 2 && std::string_view(argv[1]) == "--benchmark")
    {
        const auto input = MakeInput(480000);
        std::cout << "taps,direct_median_ns_per_sample,recursive_median_ns_per_sample,checksum\n";
        for (std::size_t count : taps)
            Benchmark(count, input);
    }
}
