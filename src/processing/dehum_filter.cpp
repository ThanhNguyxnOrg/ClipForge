#include "clipforge/processing/dehum_filter.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <numbers>
#include <vector>

namespace clipforge::processing {

namespace {

constexpr unsigned kMaxHarmonics = 8;
constexpr unsigned kDetectionHarmonics = 3;
constexpr std::array<unsigned, 2> kMainsFrequencies{50, 60};
constexpr double kComparisonOffsetHz = 5.0;
constexpr double kNotchBandwidthHz = 4.0;

struct GoertzelBin {
    double coefficient;
    double previous = 0.0;
    double older = 0.0;

    void add(double input) {
        const double current = input + coefficient * previous - older;
        older = previous;
        previous = current;
    }

    [[nodiscard]] double power() const {
        return previous * previous + older * older - coefficient * previous * older;
    }
};

[[nodiscard]] unsigned detect_mains(const audio::AudioBuffer& buffer) {
    const std::size_t rate = buffer.sample_rate();
    const std::size_t frames = buffer.frame_count();
    const std::size_t channels = buffer.channels();
    const std::size_t length = std::min(rate, frames);
    if (rate <= 2.0 * (kDetectionHarmonics * kMainsFrequencies.back() + kComparisonOffsetHz) ||
        length < (rate + 1) / 2) {
        return 0;
    }

    std::vector<double> window(length);
    for (std::size_t i = 0; i < length; ++i) {
        window[i] = 0.5 - 0.5 * std::cos(2.0 * std::numbers::pi * i / length);
    }

    constexpr std::size_t bins_per_candidate = 3 * kDetectionHarmonics;
    std::array<GoertzelBin, kMainsFrequencies.size() * bins_per_candidate> bins{};
    for (std::size_t i = 0; i < bins.size(); ++i) {
        const unsigned harmonic = static_cast<unsigned>(i % bins_per_candidate / 3) + 1;
        const double offset = (static_cast<int>(i % 3) - 1) * kComparisonOffsetHz;
        const double frequency = kMainsFrequencies[i / bins_per_candidate] * harmonic + offset;
        bins[i].coefficient = 2.0 * std::cos(2.0 * std::numbers::pi * frequency / rate);
    }

    const auto samples = buffer.samples();
    const std::size_t window_count = std::min<std::size_t>(8, frames / length);
    std::array<std::size_t, kMainsFrequencies.size()> votes{};
    std::array<double, kMainsFrequencies.size()> scores{};
    const double absolute_floor = 1e-7 * length * length * channels / 16.0;
    for (std::size_t w = 0; w < window_count; ++w) {
        const std::size_t start = window_count == 1 ? 0 : w * (frames - length) / (window_count - 1);
        std::array<double, bins.size()> powers{};
        double window_power = 0.0;
        for (std::size_t c = 0; c < channels; ++c) {
            auto channel_bins = bins;
            for (std::size_t f = 0; f < length; ++f) {
                const double value = samples[(start + f) * channels + c] * window[f];
                window_power += value * value;
                for (auto& bin : channel_bins) {
                    bin.add(value);
                }
            }
            for (std::size_t i = 0; i < bins.size(); ++i) {
                powers[i] += std::max(0.0, channel_bins[i].power());
            }
        }

        const double floor = std::max(absolute_floor, 0.001 * window_power * length / 2.0);
        for (std::size_t candidate = 0; candidate < kMainsFrequencies.size(); ++candidate) {
            bool fundamental = false;
            unsigned prominent = 0;
            double score = 0.0;
            for (unsigned h = 0; h < kDetectionHarmonics; ++h) {
                const auto base = candidate * bins_per_candidate + h * 3;
                const double center = powers[base + 1];
                if (center > floor && center > 10.0 * std::max(powers[base], powers[base + 2])) {
                    fundamental = fundamental || h == 0;
                    ++prominent;
                    score += center;
                }
            }
            if (fundamental || prominent >= 2) {
                ++votes[candidate];
                scores[candidate] += score;
            }
        }
    }

    for (std::size_t i = 0; i < votes.size(); ++i) {
        const std::size_t other = 1 - i;
        if (votes[i] > window_count / 2 &&
            (votes[other] <= window_count / 2 || scores[i] > 4.0 * scores[other])) {
            return kMainsFrequencies[i];
        }
    }
    return 0;
}

struct Biquad {
    double b0;
    double b1;
    double b2;
    double a1;
    double a2;
    double dc_gain;
};

struct BiquadState {
    double z1 = 0.0;
    double z2 = 0.0;

    [[nodiscard]] double apply(const Biquad& filter, double input) {
        const double output = filter.b0 * input + z1;
        z1 = filter.b1 * input - filter.a1 * output + z2;
        z2 = filter.b2 * input - filter.a2 * output;
        return output;
    }
};

[[nodiscard]] Biquad make_notch(double hz, double rate) {
    const double omega = 2.0 * std::numbers::pi * hz / rate;
    const double alpha = std::sin(omega) * kNotchBandwidthHz / (2.0 * hz);
    const double b0 = 1.0 / (1.0 + alpha);
    const double b1 = -2.0 * std::cos(omega) * b0;
    return {b0, b1, b0, b1, (1.0 - alpha) * b0, 1.0};
}

[[nodiscard]] Biquad make_high_pass(double hz, double rate) {
    const double omega = 2.0 * std::numbers::pi * hz / rate;
    const double cosine = std::cos(omega);
    const double alpha = std::sin(omega) / std::numbers::sqrt2;
    const double a0 = 1.0 + alpha;
    const double b0 = (1.0 + cosine) / (2.0 * a0);
    return {b0, -2.0 * b0, b0, -2.0 * cosine / a0, (1.0 - alpha) / a0, 0.0};
}

} // namespace

Result<DehumResult> DehumFilter::apply_in_place(audio::AudioBuffer& buffer, const DehumOptions& options) {
    const double rate = buffer.sample_rate();
    const double nyquist = rate / 2.0;
    if (options.harmonics == 0 || options.harmonics > kMaxHarmonics) {
        return make_error(ErrorCode::InvalidParameter, "Harmonic count must be between 1 and 8.");
    }
    if (options.high_pass_hz != 0.0 &&
        (!std::isfinite(options.high_pass_hz) || options.high_pass_hz < 1.0 || options.high_pass_hz >= nyquist)) {
        return make_error(ErrorCode::InvalidParameter, "High-pass cutoff must be 0 (off) or at least 1 Hz and below Nyquist.");
    }

    auto samples = buffer.samples();
    for (float sample : samples) {
        if (!std::isfinite(sample)) {
            return make_error(ErrorCode::InvalidSampleValue, "Cannot filter audio containing NaN or Infinity.");
        }
    }

    DehumResult result{};
    if (buffer.frame_count() == 0 || rate == 0.0) {
        return result;
    }

    switch (options.hum_frequency) {
        case HumFrequency::Auto: result.hum_hz = detect_mains(buffer); break;
        case HumFrequency::Off: break;
        case HumFrequency::Hz50: result.hum_hz = 50; break;
        case HumFrequency::Hz60: result.hum_hz = 60; break;
    }
    if (result.hum_hz != 0 && result.hum_hz >= nyquist) {
        return make_error(ErrorCode::InvalidParameter, "Hum frequency must be below Nyquist.");
    }

    std::array<Biquad, kMaxHarmonics + 1> filters{};
    std::size_t count = 0;
    for (unsigned h = 1; result.hum_hz != 0 && h <= options.harmonics; ++h) {
        const double hz = result.hum_hz * h;
        if (hz >= nyquist) {
            break;
        }
        filters[count++] = make_notch(hz, rate);
        ++result.notches;
    }
    if (options.high_pass_hz != 0.0) {
        filters[count++] = make_high_pass(options.high_pass_hz, rate);
        result.high_pass_hz = options.high_pass_hz;
    }
    if (count == 0) {
        return result;
    }

    const std::size_t channels = buffer.channels();
    const std::size_t frames = buffer.frame_count();
    for (std::size_t c = 0; c < channels; ++c) {
        std::array<BiquadState, filters.size()> states{};
        double initial = samples[c];
        for (std::size_t i = 0; i < count; ++i) {
            const auto& filter = filters[i];
            const double steady = initial * filter.dc_gain;
            states[i] = {steady - filter.b0 * initial, filter.b2 * initial - filter.a2 * steady};
            initial = steady;
        }
        for (std::size_t f = 0; f < frames; ++f) {
            auto& sample = samples[f * channels + c];
            double filtered = sample;
            for (std::size_t i = 0; i < count; ++i) {
                filtered = states[i].apply(filters[i], filtered);
            }
            if (!std::isfinite(filtered) || std::abs(filtered) > std::numeric_limits<float>::max()) {
                return make_error(ErrorCode::InvalidSampleValue, "Filtering produced a sample outside the float range.");
            }
            sample = static_cast<float>(filtered);
        }
    }
    return result;
}

} // namespace clipforge::processing
