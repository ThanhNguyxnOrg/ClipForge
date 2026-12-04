#pragma once

#include "clipforge/audio/audio_buffer.hpp"
#include "clipforge/core/result.hpp"
#include "clipforge/dsp/kernels.hpp"

#include <cmath>
#include <optional>

namespace clipforge::processing {

struct NormalizeOptions {
    float target_dbfs = -1.0f;
    dsp::Backend backend = dsp::Backend::Auto;
    std::optional<double> target_lufs;
    double true_peak_dbtp = -1.0;
    double max_gain_db = 20.0;
};

struct NormalizeResult {
    float input_peak_linear = 0.0f;
    float output_peak_linear = 0.0f;
    float target_ceiling_linear = 0.0f;
    float applied_gain_linear = 1.0f;
    double applied_gain_db = 0.0;
    bool was_silent = false;
    dsp::Backend active_backend = dsp::Backend::Cpp;
    double input_lufs = -HUGE_VAL;
    double output_lufs = -HUGE_VAL;
    double input_true_peak_dbtp = -HUGE_VAL;
    double output_true_peak_dbtp = -HUGE_VAL;
};

class Normalizer {
public:
    // Normalizes in place to a sample-peak or integrated loudness target.
    [[nodiscard]] static Result<NormalizeResult> normalize_in_place(
        audio::AudioBuffer& buffer,
        const NormalizeOptions& options = {}
    );
};

} // namespace clipforge::processing
