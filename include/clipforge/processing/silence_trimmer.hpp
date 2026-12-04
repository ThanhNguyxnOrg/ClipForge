#pragma once

#include "clipforge/audio/audio_buffer.hpp"
#include "clipforge/core/result.hpp"

#include <cstddef>

namespace clipforge::processing {

struct SilenceTrimOptions {
    float threshold_dbfs = -45.0f;
    double head_pad_ms = 0.0;
    double tail_pad_ms = 100.0;
    double min_non_silent_ms = 0.0;
    bool legacy_peak = false;
};

struct SilenceTrimResult {
    audio::AudioBuffer buffer;
    std::size_t original_frames = 0;
    std::size_t trimmed_frames = 0;
    std::size_t removed_leading_frames = 0;
    std::size_t removed_trailing_frames = 0;
    bool all_silent = false;
};

class SilenceTrimmer {
public:
    // Trims leading and trailing silence without filtering the retained samples.
    [[nodiscard]] static Result<SilenceTrimResult> trim(
        const audio::AudioBuffer& input,
        const SilenceTrimOptions& options = {}
    );
};

} // namespace clipforge::processing
