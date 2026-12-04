#include "clipforge/processing/silence_trimmer.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <vector>

namespace clipforge::processing {

namespace {

struct ActiveRange {
    std::size_t start;
    std::size_t end;
};

struct HighPassState {
    double x1 = 0.0;
    double x2 = 0.0;
    double y1 = 0.0;
    double y2 = 0.0;
};

[[nodiscard]] ActiveRange find_peak_range(
    const audio::AudioBuffer& input, double threshold, std::size_t min_frames
) {
    const auto samples = input.samples();
    const std::size_t channels = input.channels();
    const std::size_t frames = input.frame_count();
    ActiveRange range{frames, frames};
    for (std::size_t frame = 0; frame < frames; ++frame) {
        for (std::size_t c = 0; c < channels; ++c) {
            if (std::fabs(samples[frame * channels + c]) > threshold) {
                range.start = std::min(range.start, frame);
                range.end = frame + 1;
                break;
            }
        }
    }
    return range.end - range.start >= min_frames ? range : ActiveRange{frames, frames};
}

[[nodiscard]] std::vector<double> measure_window_powers(
    const audio::AudioBuffer& input, std::size_t window_frames
) {
    const auto samples = input.samples();
    const std::size_t channels = input.channels();
    const std::size_t frames = input.frame_count();
    const double sample_rate = input.sample_rate();
    const double cutoff = std::min(125.0, sample_rate * 0.25);
    const double omega = 2.0 * std::numbers::pi * cutoff / sample_rate;
    const double cos_omega = std::cos(omega);
    const double alpha = std::sin(omega) / std::numbers::sqrt2;
    const double b0 = (1.0 + cos_omega) / (2.0 * (1.0 + alpha));
    const double a1 = -2.0 * cos_omega / (1.0 + alpha);
    const double a2 = (1.0 - alpha) / (1.0 + alpha);

    std::vector<HighPassState> states(channels);
    for (std::size_t c = 0; c < channels; ++c) {
        states[c].x1 = states[c].x2 = samples[c];
    }

    std::vector<double> powers;
    powers.reserve(1 + (frames - 1) / window_frames);
    for (std::size_t start = 0; start < frames;) {
        const std::size_t count = std::min(window_frames, frames - start);
        double sum = 0.0;
        for (std::size_t f = start; f < start + count; ++f) {
            for (std::size_t c = 0; c < channels; ++c) {
                auto& state = states[c];
                const double x = samples[f * channels + c];
                const double y = b0 * ((x - state.x1) - (state.x1 - state.x2))
                    - a1 * state.y1 - a2 * state.y2;
                state.x2 = state.x1;
                state.x1 = x;
                state.y2 = state.y1;
                state.y1 = y;
                sum += y * y;
            }
        }
        powers.push_back(sum / static_cast<double>(count * channels));
        start += count;
    }
    return powers;
}

[[nodiscard]] ActiveRange find_rms_range(
    const audio::AudioBuffer& input, double threshold, std::size_t min_frames
) {
    const std::size_t frames = input.frame_count();
    const std::size_t window_frames = std::max<std::size_t>(1, (input.sample_rate() + 50ULL) / 100);
    const std::size_t required_frames = std::max(4 * window_frames, min_frames);
    if (required_frames > frames) {
        return {frames, frames};
    }

    const auto powers = measure_window_powers(input, window_frames);
    const double noise_floor = [&powers, frames, window_frames] {
        auto sorted = powers;
        if (frames % window_frames != 0) {
            sorted.pop_back();
        }
        const auto percentile = sorted.begin() + (sorted.size() - 1) / 5;
        std::nth_element(sorted.begin(), percentile, sorted.end());
        return *percentile;
    }();
    const double enter_power = std::max(threshold * threshold, noise_floor * std::pow(10.0, 6.0 / 10.0));
    const double exit_power = enter_power * std::pow(10.0, -3.0 / 10.0);

    ActiveRange range{frames, frames};
    std::size_t candidate_start = frames;
    std::size_t start = 0;
    for (double power : powers) {
        const std::size_t end = start + std::min(window_frames, frames - start);
        if (candidate_start == frames && power > enter_power) {
            candidate_start = start;
        } else if (power <= exit_power) {
            candidate_start = frames;
        }
        if (candidate_start != frames && end - candidate_start >= required_frames) {
            range.start = std::min(range.start, candidate_start);
            range.end = end;
        }
        start = end;
    }
    return range;
}

} // namespace

Result<SilenceTrimResult> SilenceTrimmer::trim(
    const audio::AudioBuffer& input,
    const SilenceTrimOptions& options
) {
    if (!std::isfinite(options.threshold_dbfs) || options.threshold_dbfs >= 0.0f ||
        options.threshold_dbfs < -140.0f) {
        return make_error(
            ErrorCode::InvalidParameter,
            "Silence threshold must be finite and within [-140.0, 0.0) dBFS."
        );
    }
    if (!std::isfinite(options.head_pad_ms) || options.head_pad_ms < 0.0 ||
        !std::isfinite(options.tail_pad_ms) || options.tail_pad_ms < 0.0 ||
        !std::isfinite(options.min_non_silent_ms) || options.min_non_silent_ms < 0.0) {
        return make_error(
            ErrorCode::InvalidParameter,
            "Padding and minimum duration values must be finite and non-negative."
        );
    }

    const auto samples = input.samples();
    for (float s : samples) {
        if (!std::isfinite(s)) {
            return make_error(
                ErrorCode::InvalidSampleValue,
                "Cannot trim audio buffer containing NaN or Infinity."
            );
        }
    }

    const std::size_t channels = input.channels();
    const std::size_t total_frames = input.frame_count();
    const std::uint32_t sr = input.sample_rate();

    if (channels == 0 || sr == 0 || total_frames == 0) {
        SilenceTrimResult empty_res{};
        empty_res.buffer = input;
        empty_res.original_frames = total_frames;
        empty_res.trimmed_frames = total_frames;
        empty_res.all_silent = true;
        return empty_res;
    }

    const auto ms_to_frames = [sr, total_frames](double ms) -> std::size_t {
        const double frames = std::round((ms / 1000.0) * static_cast<double>(sr));
        return frames > static_cast<double>(total_frames) ? total_frames + 1 : static_cast<std::size_t>(frames);
    };

    const std::size_t min_active_frames = ms_to_frames(options.min_non_silent_ms);
    const double threshold = std::pow(10.0, static_cast<double>(options.threshold_dbfs) / 20.0);
    const auto range = options.legacy_peak
        ? find_peak_range(input, static_cast<float>(threshold), min_active_frames)
        : find_rms_range(input, threshold, min_active_frames);

    if (range.start == total_frames) {
        std::vector<float> minimal_frame(channels, 0.0f);
        SilenceTrimResult res{};
        res.buffer = audio::AudioBuffer(input.format(), std::move(minimal_frame));
        res.original_frames = total_frames;
        res.trimmed_frames = 1;
        res.removed_leading_frames = total_frames - 1;
        res.removed_trailing_frames = 0;
        res.all_silent = true;
        return res;
    }

    const std::size_t head_pad_frames = ms_to_frames(options.head_pad_ms);
    const std::size_t tail_pad_frames = ms_to_frames(options.tail_pad_ms);

    const std::size_t start_frame = range.start - std::min(range.start, head_pad_frames);
    const std::size_t end_frame = range.end + std::min(total_frames - range.end, tail_pad_frames);

    const std::size_t kept_frames = end_frame - start_frame;
    std::vector<float> trimmed_samples(kept_frames * channels);

    const auto begin_it = samples.begin() + static_cast<std::ptrdiff_t>(start_frame * channels);
    const auto end_it = begin_it + static_cast<std::ptrdiff_t>(kept_frames * channels);
    std::copy(begin_it, end_it, trimmed_samples.begin());

    SilenceTrimResult res{};
    res.buffer = audio::AudioBuffer(input.format(), std::move(trimmed_samples));
    res.original_frames = total_frames;
    res.trimmed_frames = kept_frames;
    res.removed_leading_frames = start_frame;
    res.removed_trailing_frames = total_frames - end_frame;
    res.all_silent = false;
    return res;
}

} // namespace clipforge::processing
