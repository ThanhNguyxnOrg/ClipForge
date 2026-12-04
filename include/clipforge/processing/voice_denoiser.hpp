#pragma once

#include "clipforge/audio/audio_buffer.hpp"
#include "clipforge/core/result.hpp"

namespace clipforge::processing {

struct VoiceDenoiseOptions {
    double mix = 1.0;
};

class VoiceDenoiser {
public:
    [[nodiscard]] static Status check_available() {
#ifdef CLIPFORGE_HAS_RNNOISE
        return {};
#else
        return make_error(ErrorCode::InvalidParameter,
                          "RNNoise is unavailable; rebuild with -DCLIPFORGE_ENABLE_RNNOISE=ON.");
#endif
    }

#ifdef CLIPFORGE_HAS_RNNOISE
    [[nodiscard]] static Status apply_in_place(audio::AudioBuffer& buffer, const VoiceDenoiseOptions& options = {});
#else
    [[nodiscard]] static Status apply_in_place(audio::AudioBuffer&, const VoiceDenoiseOptions& = {}) {
        return check_available();
    }
#endif
};

} // namespace clipforge::processing
