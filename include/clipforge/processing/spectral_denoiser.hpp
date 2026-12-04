#pragma once

#include "clipforge/audio/audio_buffer.hpp"
#include "clipforge/core/result.hpp"

namespace clipforge::processing {

struct DenoiseOptions {
    double strength = 1.0;
};

class SpectralDenoiser {
public:
    [[nodiscard]] static Status apply_in_place(
        audio::AudioBuffer& buffer,
        const DenoiseOptions& options = {}
    );
};

} // namespace clipforge::processing
