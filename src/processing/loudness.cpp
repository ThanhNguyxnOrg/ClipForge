#include "loudness.hpp"

#include <ebur128.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <memory>
#include <mutex>
#include <numbers>
#include <vector>

namespace clipforge::processing::detail {

namespace {

constexpr int kTaps = 32;
constexpr int kHalfTaps = kTaps / 2;
constexpr int kOversampling = 4;

struct PolyphaseFilter {
    std::array<std::array<double, kTaps>, kOversampling - 1> phases{};
    double peak_error_bound = 1.0;

    PolyphaseFilter() {
        for (int p = 1; p < kOversampling; ++p) {
            auto& phase = phases[p - 1];
            double sum = 0.0;
            for (int i = 0; i < kTaps; ++i) {
                const double x = i - (kHalfTaps - 1) - static_cast<double>(p) / kOversampling;
                const double angle = std::numbers::pi * x;
                const double window = 0.42 + 0.5 * std::cos(angle / kHalfTaps)
                    + 0.08 * std::cos(2.0 * angle / kHalfTaps);
                phase[i] = std::sin(angle) / angle * window;
                sum += phase[i];
            }
            double abs_sum = 0.0;
            for (double& tap : phase) {
                tap /= sum;
                abs_sum += std::abs(tap);
            }
            peak_error_bound = std::max(peak_error_bound, abs_sum);
        }
    }
};

[[nodiscard]] const PolyphaseFilter& peak_filter() {
    static const PolyphaseFilter filter;
    return filter;
}

template <typename Visitor>
void visit_true_peaks(const audio::AudioBuffer& buffer, Visitor visit) {
    const auto samples = buffer.samples();
    const std::size_t channels = buffer.channels();
    const auto frames = static_cast<std::ptrdiff_t>(buffer.frame_count());
    if (frames == 0) {
        return;
    }
    const auto& phases = peak_filter().phases;
    for (std::ptrdiff_t f = -kHalfTaps; f < frames + kHalfTaps - 1; ++f) {
        const auto first = f - (kHalfTaps - 1);
        const int lo = static_cast<int>(std::max<std::ptrdiff_t>(0, -first));
        const int hi = static_cast<int>(std::min<std::ptrdiff_t>(kTaps, frames - first));
        double peak = 0.0;
        for (std::size_t c = 0; c < channels; ++c) {
            if (f >= 0 && f < frames) {
                peak = std::max(peak, std::abs(static_cast<double>(samples[f * channels + c])));
            }
            for (const auto& phase : phases) {
                double interpolated = 0.0;
                for (int i = lo; i < hi; ++i) {
                    interpolated += phase[i] * samples[(first + i) * channels + c];
                }
                peak = std::max(peak, std::abs(interpolated));
            }
        }
        visit(static_cast<std::size_t>(std::clamp<std::ptrdiff_t>(f, 0, frames - 1)), peak);
    }
}

[[nodiscard]] double peak_ceiling(const audio::AudioBuffer& buffer, double ceiling) {
    double rounding_error = 0.0;
    switch (buffer.sample_format()) {
        case audio::SampleFormat::Pcm16: rounding_error = 0x1p-16; break;
        case audio::SampleFormat::Pcm24: rounding_error = 0x1p-24; break;
        case audio::SampleFormat::Float32: break;
    }
    return ceiling * (1.0 - 1e-6) - peak_filter().peak_error_bound * rounding_error;
}

} // namespace

Result<double> integrated_loudness(const audio::AudioBuffer& buffer) {
    const auto rate = buffer.sample_rate();
    const auto frames = buffer.frame_count();
    if (rate < 8000 || frames < 4 * ((rate + 5ULL) / 10) || buffer.channels() > 2) {
        return -std::numeric_limits<double>::infinity();
    }

    // libebur128 1.2.6 rewrites shared gating constants when a state is created.
    static std::mutex meter_mutex;
    const std::lock_guard lock(meter_mutex);
    const auto destroy = [](ebur128_state* state) { ebur128_destroy(&state); };
    const std::unique_ptr<ebur128_state, decltype(destroy)> meter(
        ebur128_init(buffer.channels(), rate, EBUR128_MODE_I), destroy);
    if (!meter || ebur128_add_frames_float(meter.get(), buffer.data(), frames) != EBUR128_SUCCESS) {
        return make_error(ErrorCode::IoError, "Unable to measure integrated loudness.");
    }
    double lufs = 0.0;
    if (ebur128_loudness_global(meter.get(), &lufs) != EBUR128_SUCCESS) {
        return make_error(ErrorCode::IoError, "Unable to calculate integrated loudness.");
    }
    return lufs;
}

double true_peak(const audio::AudioBuffer& buffer) {
    double peak = 0.0;
    visit_true_peaks(buffer, [&peak](std::size_t, double level) { peak = std::max(peak, level); });
    return peak;
}

TruePeakLevels apply_true_peak_limiter(audio::AudioBuffer& buffer, double gain, double ceiling) {
    constexpr double kLookaheadMs = 5.0;
    constexpr double kReleaseMs = 50.0;
    const double safe_ceiling = peak_ceiling(buffer, ceiling);
    const std::size_t frames = buffer.frame_count();
    if (frames == 0) {
        return {0.0, 0.0};
    }
    const std::size_t block_frames = std::max<std::size_t>(1, (buffer.sample_rate() + 500ULL) / 1000);
    std::vector<double> gains(1 + (frames - 1) / block_frames, 0.0);
    double input_peak = 0.0;
    visit_true_peaks(buffer, [&](std::size_t frame, double level) {
        auto& peak = gains[frame / block_frames];
        peak = std::max(peak, level);
        input_peak = std::max(input_peak, level);
    });

    const std::size_t channels = buffer.channels();
    auto samples = buffer.samples();
    if (input_peak * gain <= safe_ceiling) {
        for (float& sample : samples) {
            sample = static_cast<float>(sample * gain);
        }
        return {input_peak, input_peak * gain};
    }

    for (double& peak : gains) {
        peak = peak * gain > safe_ceiling ? safe_ceiling / (peak * gain) : 1.0;
    }
    for (std::size_t i = gains.size() - 1; i > 0; --i) {
        gains[i - 1] = std::min(gains[i - 1], gains[i] + 1.0 / kLookaheadMs);
    }

    const double release = 1.0 - std::exp(-1.0 / kReleaseMs);
    double previous = gains.front();
    for (std::size_t i = 0; i < gains.size(); ++i) {
        const double start_gain = std::min(previous, gains[i]);
        double end_gain = start_gain + release * (gains[i] - start_gain);
        if (i + 1 < gains.size()) {
            end_gain = std::min(end_gain, gains[i + 1]);
        }
        const std::size_t start = i * block_frames;
        const std::size_t count = std::min(block_frames, frames - start);
        for (std::size_t f = 0; f < count; ++f) {
            const double scale = gain * std::lerp(start_gain, end_gain, static_cast<double>(f) / count);
            for (std::size_t c = 0; c < channels; ++c) {
                auto& sample = samples[(start + f) * channels + c];
                sample = static_cast<float>(sample * scale);
            }
        }
        previous = end_gain;
    }

    // The envelope can change inter-sample peaks. Re-meter before applying the final safety gain.
    const double limited_peak = true_peak(buffer);
    if (limited_peak > safe_ceiling) {
        const double correction = safe_ceiling / limited_peak;
        for (float& sample : samples) {
            sample = static_cast<float>(sample * correction);
        }
        return {input_peak, safe_ceiling};
    }
    return {input_peak, limited_peak};
}

} // namespace clipforge::processing::detail
