#pragma once

#include "clipforge/audio/audio_buffer.hpp"
#include "clipforge/core/result.hpp"

namespace clipforge::processing::detail {

struct TruePeakLevels {
    double input;
    double output;
};

[[nodiscard]] Result<double> integrated_loudness(const audio::AudioBuffer& buffer);
[[nodiscard]] double true_peak(const audio::AudioBuffer& buffer);
[[nodiscard]] TruePeakLevels apply_true_peak_limiter(audio::AudioBuffer& buffer, double gain, double ceiling);

} // namespace clipforge::processing::detail
