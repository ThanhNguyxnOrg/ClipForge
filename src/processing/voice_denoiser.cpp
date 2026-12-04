#include "clipforge/processing/voice_denoiser.hpp"

#include <rnnoise.h>
#include <samplerate.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <limits>
#include <memory>
#include <vector>

namespace clipforge::processing {

namespace {

constexpr unsigned kModelRate = 48000;
constexpr std::size_t kBlock = 480;
constexpr std::size_t kLatency = 2 * kBlock;
constexpr float kPcmScale = 32768.0f;

[[nodiscard]] Result<std::vector<float>> resample(
    std::span<const float> input, double ratio, std::size_t output_frames
) {
    const auto max_frames = static_cast<std::size_t>(std::numeric_limits<long>::max());
    if (input.size() > max_frames || output_frames > max_frames) {
        return make_error(ErrorCode::InvalidParameter, "Voice denoise input is too long to resample.");
    }
    std::vector<float> output(output_frames);
    SRC_DATA settings{};
    settings.data_in = input.data();
    settings.data_out = output.data();
    settings.input_frames = static_cast<long>(input.size());
    settings.output_frames = static_cast<long>(output.size());
    settings.src_ratio = ratio;
    const int error = src_simple(&settings, SRC_SINC_MEDIUM_QUALITY, 1);
    if (error != 0) {
        return make_error(ErrorCode::InvalidParameter, std::string("Voice resampling failed: ") + src_strerror(error));
    }
    return output;
}

[[nodiscard]] Status denoise_at_48k(std::vector<float>& samples) {
    const auto free_state = [](DenoiseState* state) { std::free(state); };
    const auto state_size = static_cast<std::size_t>(rnnoise_get_size());
    std::unique_ptr<DenoiseState, decltype(free_state)> state(
        static_cast<DenoiseState*>(std::malloc(state_size)), free_state
    );
    if (!state || rnnoise_init(state.get(), nullptr) != 0) {
        return make_error(ErrorCode::InvalidParameter, "Failed to initialize the RNNoise model.");
    }

    // v0.2 synthesizes the preceding analysis window: discard and flush two blocks.
    const std::size_t blocks = (samples.size() + kBlock - 1) / kBlock;
    for (std::size_t offset = 0; offset < blocks * kBlock + kLatency; offset += kBlock) {
        float input[kBlock]{};
        float output[kBlock]{};
        for (std::size_t i = 0; i < kBlock && offset + i < samples.size(); ++i) {
            input[i] = std::clamp(samples[offset + i], -1.0f, 1.0f) * kPcmScale;
        }
        rnnoise_process_frame(state.get(), output, input);
        if (offset < kLatency) {
            continue;
        }
        const std::size_t start = offset - kLatency;
        for (std::size_t i = 0; i < kBlock && start + i < samples.size(); ++i) {
            if (!std::isfinite(output[i])) {
                return make_error(ErrorCode::InvalidSampleValue, "RNNoise produced a non-finite sample.");
            }
            samples[start + i] = output[i] / kPcmScale;
        }
    }
    return {};
}

} // namespace

Status VoiceDenoiser::apply_in_place(audio::AudioBuffer& buffer, const VoiceDenoiseOptions& options) {
    if (!std::isfinite(options.mix) || options.mix < 0.0 || options.mix > 1.0) {
        return make_error(ErrorCode::InvalidParameter, "Voice denoise mix must be finite and between 0 and 1.");
    }
    auto samples = buffer.samples();
    for (const float sample : samples) {
        if (!std::isfinite(sample)) {
            return make_error(ErrorCode::InvalidSampleValue, "Cannot denoise audio containing NaN or Infinity.");
        }
    }

    const std::size_t frames = buffer.frame_count();
    const std::size_t channels = buffer.channels();
    if (options.mix == 0.0 || frames == 0) {
        return {};
    }

    const double to_model = static_cast<double>(kModelRate) / buffer.sample_rate();
    if (!src_is_valid_ratio(to_model) || !src_is_valid_ratio(1.0 / to_model)) {
        return make_error(ErrorCode::InvalidParameter, "Sample rate is outside the supported RNNoise resampling range.");
    }
    const double model_frames = std::ceil(frames * to_model);
    if (frames > static_cast<std::size_t>(std::numeric_limits<long>::max()) ||
        model_frames >= static_cast<double>(std::numeric_limits<long>::max())) {
        return make_error(ErrorCode::InvalidParameter, "Voice denoise input is too long.");
    }

    for (std::size_t c = 0; c < channels; ++c) {
        std::vector<float> wet(frames);
        for (std::size_t f = 0; f < frames; ++f) {
            wet[f] = std::clamp(samples[f * channels + c], -1.0f, 1.0f);
        }
        if (buffer.sample_rate() != kModelRate) {
            auto model_input = resample(wet, to_model, static_cast<std::size_t>(model_frames));
            if (!model_input) {
                return std::unexpected(model_input.error());
            }
            wet = std::move(*model_input);
        }
        const auto status = denoise_at_48k(wet);
        if (!status) {
            return status;
        }
        if (buffer.sample_rate() != kModelRate) {
            auto restored = resample(wet, 1.0 / to_model, frames);
            if (!restored) {
                return std::unexpected(restored.error());
            }
            wet = std::move(*restored);
        }
        for (std::size_t f = 0; f < frames; ++f) {
            auto& dry = samples[f * channels + c];
            dry = static_cast<float>(std::lerp(static_cast<double>(dry), static_cast<double>(wet[f]), options.mix));
        }
    }
    return {};
}

} // namespace clipforge::processing
