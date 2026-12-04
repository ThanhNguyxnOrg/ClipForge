#include "clipforge/processing/normalizer.hpp"
#include "loudness.hpp"

#include <algorithm>
#include <cmath>

namespace clipforge::processing {

Result<NormalizeResult> Normalizer::normalize_in_place(
    audio::AudioBuffer& buffer,
    const NormalizeOptions& options
) {
    if (!options.target_lufs &&
        (!std::isfinite(options.target_dbfs) || options.target_dbfs > 0.0f || options.target_dbfs < -120.0f)) {
        return make_error(
            ErrorCode::InvalidParameter,
            "Target dBFS must be finite and within [-120.0, 0.0] dBFS."
        );
    }
    if (options.target_lufs && (!std::isfinite(*options.target_lufs) ||
        *options.target_lufs < -70.0 || *options.target_lufs > 0.0)) {
        return make_error(ErrorCode::InvalidParameter, "Target LUFS must be finite and within [-70.0, 0.0].");
    }
    if (options.target_lufs && (!std::isfinite(options.true_peak_dbtp) ||
        options.true_peak_dbtp < -20.0 || options.true_peak_dbtp > 0.0)) {
        return make_error(ErrorCode::InvalidParameter, "True-peak ceiling must be finite and within [-20.0, 0.0] dBTP.");
    }
    if (!std::isfinite(options.max_gain_db) || options.max_gain_db < 0.0 || options.max_gain_db > 60.0) {
        return make_error(ErrorCode::InvalidParameter, "Maximum gain must be finite and within [0.0, 60.0] dB.");
    }

    auto samples = buffer.samples();
    for (float s : samples) {
        if (!std::isfinite(s)) {
            return make_error(
                ErrorCode::InvalidSampleValue,
                "Cannot normalize buffer containing NaN or Infinity."
            );
        }
    }

    const dsp::Backend resolved = dsp::resolve_backend(options.backend);
    const double ceiling_db = options.target_lufs ? options.true_peak_dbtp : options.target_dbfs;
    const float target_linear =
        static_cast<float>(std::pow(10.0, ceiling_db / 20.0));

    NormalizeResult result{};
    result.target_ceiling_linear = target_linear;
    result.active_backend = resolved;

    if (samples.empty()) {
        result.was_silent = true;
        return result;
    }

    const float input_peak = dsp::peak_abs_f32(
        samples.data(),
        static_cast<std::uint64_t>(samples.size()),
        resolved
    );
    result.input_peak_linear = input_peak;

    if (options.target_lufs) {
        const auto lufs = detail::integrated_loudness(buffer);
        if (!lufs.has_value()) {
            return std::unexpected(lufs.error());
        }
        result.input_lufs = *lufs;
        result.was_silent = input_peak == 0.0f;
        result.applied_gain_db = std::isfinite(*lufs) ? std::min(*options.target_lufs - *lufs, options.max_gain_db) : 0.0;
        const double gain = std::pow(10.0, result.applied_gain_db / 20.0);
        result.applied_gain_linear = static_cast<float>(gain);
        const auto peaks = detail::apply_true_peak_limiter(buffer, gain, std::pow(10.0, ceiling_db / 20.0));
        result.input_true_peak_dbtp = 20.0 * std::log10(peaks.input);
        result.output_true_peak_dbtp = 20.0 * std::log10(peaks.output);
        const auto output_lufs = detail::integrated_loudness(buffer);
        if (!output_lufs.has_value()) {
            return std::unexpected(output_lufs.error());
        }
        result.output_lufs = *output_lufs;
        result.output_peak_linear = dsp::peak_abs_f32(samples.data(), samples.size(), resolved);
        return result;
    }

    constexpr float kSilenceEpsilon = 1.0e-12f;
    if (input_peak <= kSilenceEpsilon) {
        result.was_silent = true;
        result.output_peak_linear = input_peak;
        result.applied_gain_linear = 1.0f;
        result.applied_gain_db = 0.0;
        return result;
    }

    const float gain = std::min(target_linear / input_peak, static_cast<float>(std::pow(10.0, options.max_gain_db / 20.0)));
    if (!std::isfinite(gain) || gain <= 0.0f) {
        return make_error(ErrorCode::InvalidParameter, "Computed normalization gain is non-finite.");
    }

    dsp::apply_gain_clamp_f32(
        samples.data(),
        static_cast<std::uint64_t>(samples.size()),
        gain,
        target_linear,
        resolved
    );

    result.output_peak_linear = dsp::peak_abs_f32(
        samples.data(),
        static_cast<std::uint64_t>(samples.size()),
        resolved
    );
    result.applied_gain_linear = gain;
    result.applied_gain_db = 20.0 * std::log10(static_cast<double>(gain));
    result.was_silent = false;

    return result;
}

} // namespace clipforge::processing
