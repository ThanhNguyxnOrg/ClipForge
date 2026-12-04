#pragma once

#include "clipforge/audio/audio_buffer.hpp"
#include "clipforge/core/result.hpp"

namespace clipforge::processing {

enum class HumFrequency {
    Auto,
    Off,
    Hz50,
    Hz60
};

struct DehumOptions {
    HumFrequency hum_frequency = HumFrequency::Auto;
    unsigned harmonics = 4;
    double high_pass_hz = 0.0;
};

struct DehumResult {
    unsigned hum_hz = 0;
    unsigned notches = 0;
    double high_pass_hz = 0.0;
};

class DehumFilter {
public:
    [[nodiscard]] static Result<DehumResult> apply_in_place(
        audio::AudioBuffer& buffer,
        const DehumOptions& options = {}
    );
};

} // namespace clipforge::processing
