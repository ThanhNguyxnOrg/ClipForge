#include "../test_harness.hpp"
#include "clipforge/services/engine_facade.hpp"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <limits>
#include <numbers>
#include <random>
#include <vector>

namespace clipforge::tests {

namespace {

audio::AudioBuffer sine(
    std::uint16_t channels, std::uint32_t rate, double frequency, double peak, std::size_t frames
) {
    audio::WavFormatInfo format{};
    format.sample_format = audio::SampleFormat::Float32;
    format.num_channels = channels;
    format.sample_rate = rate;
    format.bits_per_sample = 32;
    format.block_align = 4 * channels;
    format.byte_rate = rate * format.block_align;

    std::vector<float> samples(frames * channels);
    for (std::size_t f = 0; f < frames; ++f) {
        const auto sample = static_cast<float>(peak * std::sin(
            std::numbers::pi * (2.0 * frequency * f / rate + 0.25)));
        for (std::size_t c = 0; c < channels; ++c) {
            samples[f * channels + c] = sample;
        }
    }
    return {format, std::move(samples)};
}

} // namespace

namespace {

double tone_phase(std::size_t frame, double hz, double rate) {
    return 2.0 * std::numbers::pi * hz * frame / rate;
}

double tone_amplitude(const audio::AudioBuffer& buffer, double hz, std::size_t channel) {
    const auto start = buffer.sample_rate();
    double sine = 0.0;
    double cosine = 0.0;
    for (std::size_t f = start; f < buffer.frame_count(); ++f) {
        const double phase = tone_phase(f, hz, buffer.sample_rate());
        const double value = buffer.samples()[f * buffer.channels() + channel];
        sine += std::sin(phase) * value;
        cosine += std::cos(phase) * value;
    }
    return 2.0 * std::hypot(sine, cosine) / (buffer.frame_count() - start);
}

} // namespace

namespace {

void check_spectral_denoise(audio::WavFormatInfo format) {
    using namespace processing;
    constexpr std::size_t rate = 16000;
    const std::size_t channels = format.num_channels;
    format.sample_rate = rate;
    format.byte_rate = format.sample_rate * format.block_align;
    const std::size_t frames = 3 * rate + 33;
    std::vector<float> clean(frames * channels);
    std::vector<float> noisy(clean.size());
    std::mt19937 rng(731);
    for (std::size_t i = 0; i < frames; ++i) {
        const double time = static_cast<double>(i) / rate;
        const double within = time - std::floor(time);
        const double envelope = std::clamp(std::min(within - 0.25, 0.85 - within) / 0.045, 0.0, 1.0);
        for (std::size_t channel = 0; channel < channels; ++channel) {
            const double hz = channel == 0 ? 173.0 : 311.0;
            const double angle = 2.0 * std::numbers::pi * hz * time;
            const double voice = 0.21 * std::sin(angle) + 0.115 * std::sin(2 * angle) +
                                 0.068 * std::sin(3 * angle) + 0.036 * std::sin(5 * angle);
            const auto j = i * channels + channel;
            clean[j] = static_cast<float>(envelope * voice);
            const double noise = 0.15 * (2.0 * rng() / std::mt19937::max() - 1.0);
            noisy[j] = static_cast<float>(clean[j] + noise);
        }
    }

    audio::AudioBuffer bypass(format, noisy);
    CF_REQUIRE(SpectralDenoiser::apply_in_place(bypass, {0.0}));
    CF_REQUIRE(std::equal(noisy.begin(), noisy.end(), bypass.samples().begin()));
    CF_REQUIRE(!SpectralDenoiser::apply_in_place(bypass, {1.01}));

    audio::AudioBuffer strong(format, noisy);
    audio::AudioBuffer mild(format, noisy);
    CF_REQUIRE(SpectralDenoiser::apply_in_place(strong));
    CF_REQUIRE(SpectralDenoiser::apply_in_place(mild, {0.4}));
    CF_REQUIRE(strong.frame_count() == frames);
    CF_REQUIRE(strong.channels() == channels);
    CF_REQUIRE(strong.sample_rate() == rate);

    for (std::size_t channel = 0; channel < channels; ++channel) {
        double before_error = 0.0;
        double after_error = 0.0;
        double signal_power = 0.0;
        double signal_dot = 0.0;
        double before_quiet = 0.0;
        double mild_quiet = 0.0;
        double strong_quiet = 0.0;
        for (std::size_t i = 0; i < frames; ++i) {
            const auto j = i * channels + channel;
            const auto within = i % rate;
            const double reference = clean[j];
            const double input = noisy[j];
            const double wet = strong.samples()[j];
            if (within >= 3 * rate / 10 && within < 8 * rate / 10) {
                const double before = input - reference;
                const double after = wet - reference;
                before_error += before * before;
                after_error += after * after;
                signal_power += reference * reference;
                signal_dot += wet * reference;
            } else if (within < rate / 5) {
                const double mixed = mild.samples()[j];
                before_quiet += input * input;
                mild_quiet += mixed * mixed;
                strong_quiet += wet * wet;
            }
        }
        CF_REQUIRE(10.0 * std::log10(before_error / after_error) > 4.0);
        CF_REQUIRE_NEAR(signal_dot / signal_power, 1.0, 0.08);
        CF_REQUIRE(strong_quiet < 0.2 * before_quiet);
        CF_REQUIRE(strong_quiet < mild_quiet);
        CF_REQUIRE(mild_quiet < before_quiet);
    }

    audio::AudioBuffer silence(format, std::vector<float>(2 * rate * channels));
    CF_REQUIRE(SpectralDenoiser::apply_in_place(silence));
    CF_REQUIRE(std::all_of(silence.samples().begin(), silence.samples().end(), [](float s) { return s == 0.0f; }));
    silence.samples().front() = std::numeric_limits<float>::quiet_NaN();
    const auto invalid = SpectralDenoiser::apply_in_place(silence);
    CF_REQUIRE(!invalid && invalid.error().code == ErrorCode::InvalidSampleValue);
}

} // namespace

namespace {

void check_voice_denoise(audio::WavFormatInfo stereo) {
    using processing::VoiceDenoiser;
#ifdef CLIPFORGE_HAS_RNNOISE
    CF_REQUIRE(VoiceDenoiser::check_available());
    for (const unsigned rate : {16000u, 44100u, 48000u}) {
        stereo.sample_rate = rate;
        stereo.byte_rate = stereo.sample_rate * stereo.block_align;
        const std::size_t frames = static_cast<std::size_t>(rate) + 37;
        const std::size_t channels = stereo.num_channels;
        std::vector<float> reference(frames);
        std::vector<float> input(frames * channels);
        std::mt19937 generator(7654);
        for (std::size_t i = 0; i < frames; ++i) {
            const double time = static_cast<double>(i) / rate;
            const double noise = 0.075 * (2.0 * generator() / std::mt19937::max() - 1.0);
            if (time >= 0.5) {
                const double phase = 2.0 * std::numbers::pi * 197.0 * time;
                reference[i] = static_cast<float>(0.37 * std::sin(phase) + 0.20 * std::sin(2 * phase) +
                                                  0.09 * std::sin(3 * phase) + 0.04 * std::sin(6 * phase));
            }
            input[i * channels] = static_cast<float>(reference[i] + noise);
        }
        audio::AudioBuffer wet(stereo, input);
        audio::AudioBuffer mixed(stereo, input);
        audio::AudioBuffer bypass(stereo, input);
        CF_REQUIRE(VoiceDenoiser::apply_in_place(wet));
        CF_REQUIRE(VoiceDenoiser::apply_in_place(mixed, {0.5}));
        CF_REQUIRE(VoiceDenoiser::apply_in_place(bypass, {0.0}));
        CF_REQUIRE(!VoiceDenoiser::apply_in_place(bypass, {-0.1}));
        CF_REQUIRE(wet.sample_rate() == rate);
        CF_REQUIRE(wet.frame_count() == frames);
        CF_REQUIRE(wet.channels() == channels);

        double quiet_in = 0.0;
        double quiet_out = 0.0;
        double voice_dot = 0.0;
        double voice_power = 0.0;
        for (std::size_t i = 0; i < frames; ++i) {
            const auto j = i * channels;
            const double dry = input[j];
            const double cleaned = wet.samples()[j];
            CF_REQUIRE(std::isfinite(cleaned));
            CF_REQUIRE_NEAR(wet.samples()[j + 1], 0.0, 1e-10);
            CF_REQUIRE(bypass.samples()[j] == input[j]);
            CF_REQUIRE_NEAR(mixed.samples()[j], (dry + cleaned) / 2.0, 1e-7);
            if (i >= rate / 5 && i < 2 * rate / 5) {
                quiet_in += dry * dry;
                quiet_out += cleaned * cleaned;
            }
            if (i >= 4 * rate / 5) {
                const double signal = reference[i];
                voice_dot += signal * cleaned;
                voice_power += signal * signal;
            }
        }
        CF_REQUIRE(quiet_out < 0.5 * quiet_in);
        CF_REQUIRE(voice_dot > 0.35 * voice_power);
    }
#else
    audio::AudioBuffer buffer(stereo, {0.1f, 0.0f});
    const auto unavailable = VoiceDenoiser::apply_in_place(buffer);
    CF_REQUIRE(!unavailable);
    CF_REQUIRE(unavailable.error().message.find("CLIPFORGE_ENABLE_RNNOISE=ON") != std::string::npos);
#endif
}

} // namespace

void run_processing_tests() {
    using namespace clipforge;
    using namespace clipforge::audio;
    using namespace clipforge::processing;

    WavFormatInfo stereo_fmt{};
    stereo_fmt.sample_format = SampleFormat::Float32;
    stereo_fmt.num_channels = 2;
    stereo_fmt.sample_rate = 1000;
    stereo_fmt.bits_per_sample = 32;
    stereo_fmt.block_align = 8;
    stereo_fmt.byte_rate = 8000;

    check_voice_denoise(stereo_fmt);

    // 1. Silent input normalization safety
    {
        AudioBuffer silent_buf(stereo_fmt, std::vector<float>(200, 0.0f));
        auto norm_res = Normalizer::normalize_in_place(silent_buf, {-1.0f, dsp::Backend::Cpp});
        CF_REQUIRE(norm_res.has_value());
        CF_REQUIRE(norm_res->was_silent);
        CF_REQUIRE_NEAR(norm_res->output_peak_linear, 0.0, 1e-9);
    }

    // 2. Peak normalization to -6.0206 dBFS (~0.5 linear)
    {
        AudioBuffer buf(stereo_fmt, {0.1f, -0.25f, 0.2f, -0.1f});
        const float target_dbfs = -6.0205999f;
        auto norm_res = Normalizer::normalize_in_place(buf, {target_dbfs, dsp::Backend::Auto});
        CF_REQUIRE(norm_res.has_value());
        CF_REQUIRE(!norm_res->was_silent);
        CF_REQUIRE_NEAR(norm_res->output_peak_linear, 0.5, 1e-4);
    }

    // 3. Silence trimming at frame level
    {
        std::vector<float> samples(20, 0.0f);
        for (std::size_t f = 2; f <= 5; ++f) {
            samples[f * 2 + 1] = 0.5f;
        }
        AudioBuffer buf(stereo_fmt, samples);

        SilenceTrimOptions opts_no_pad{-40.0f, 0.0, 0.0, 0.0};
        opts_no_pad.legacy_peak = true;
        auto trimmed_no_pad = SilenceTrimmer::trim(buf, opts_no_pad);
        CF_REQUIRE(trimmed_no_pad.has_value());
        CF_REQUIRE(trimmed_no_pad->trimmed_frames == 4);
        CF_REQUIRE(trimmed_no_pad->removed_leading_frames == 2);
        CF_REQUIRE(trimmed_no_pad->removed_trailing_frames == 4);

        SilenceTrimOptions opts_tail{-40.0f, 0.0, 2.0, 0.0};
        opts_tail.legacy_peak = true;
        auto trimmed_tail = SilenceTrimmer::trim(buf, opts_tail);
        CF_REQUIRE(trimmed_tail.has_value());
        CF_REQUIRE(trimmed_tail->trimmed_frames == 6);
        CF_REQUIRE(trimmed_tail->removed_leading_frames == 2);
        CF_REQUIRE(trimmed_tail->removed_trailing_frames == 2);
    }

    // 4. Protection against overwriting the source file
    {
        const auto tmp_dir = std::filesystem::temp_directory_path() / "clipforge_test_safety";
        std::error_code ec;
        std::filesystem::remove_all(tmp_dir, ec);
        std::filesystem::create_directories(tmp_dir, ec);

        const auto src_file = tmp_dir / "source.wav";
        AudioBuffer buf(stereo_fmt, {0.25f, -0.25f, 0.5f, -0.5f});
        CF_REQUIRE(WavWriter::write_file(src_file, buf).has_value());

        auto overwrite_attempt = services::EngineFacade::normalize_file(
            src_file, src_file, {-1.0f, dsp::Backend::Auto}, false
        );
        CF_REQUIRE(!overwrite_attempt.has_value());
        CF_REQUIRE(overwrite_attempt.error().code == ErrorCode::PathCollision);

        std::filesystem::remove_all(tmp_dir, ec);
    }

    // 5. All-silent input trims to a single retained frame
    {
        AudioBuffer buf(stereo_fmt, std::vector<float>(20, 0.0f));
        SilenceTrimOptions opts{-40.0f, 0.0, 0.0, 0.0};
        auto res = SilenceTrimmer::trim(buf, opts);
        CF_REQUIRE(res.has_value());
        CF_REQUIRE(res->all_silent);
        CF_REQUIRE(res->original_frames == 10);
        CF_REQUIRE(res->trimmed_frames == 1);
    }

    // 6. Minimum non-silent duration filters out short blips
    {
        std::vector<float> samples(20, 0.0f);
        samples[4] = 0.5f; // single active frame in the left channel
        AudioBuffer buf(stereo_fmt, samples);

        SilenceTrimOptions strict{-40.0f, 0.0, 0.0, 5.0}; // 5 ms at 1000 Hz
        strict.legacy_peak = true;
        auto res = SilenceTrimmer::trim(buf, strict);
        CF_REQUIRE(res.has_value());
        CF_REQUIRE(res->all_silent);

        SilenceTrimOptions lax{-40.0f, 0.0, 0.0, 1.0}; // 1 ms: the blip survives
        lax.legacy_peak = true;
        auto kept = SilenceTrimmer::trim(buf, lax);
        CF_REQUIRE(kept.has_value());
        CF_REQUIRE(!kept->all_silent);
        CF_REQUIRE(kept->trimmed_frames == 1);
    }

    // 7. Head padding retains leading frames
    {
        std::vector<float> samples(20, 0.0f);
        for (std::size_t f = 4; f <= 5; ++f) {
            samples[f * 2] = 0.5f;
        }
        AudioBuffer buf(stereo_fmt, samples);

        SilenceTrimOptions opts{-40.0f, 2.0, 0.0, 0.0}; // 2 ms head pad
        opts.legacy_peak = true;
        auto res = SilenceTrimmer::trim(buf, opts);
        CF_REQUIRE(res.has_value());
        CF_REQUIRE(res->trimmed_frames == 4);
        CF_REQUIRE(res->removed_leading_frames == 2);
        CF_REQUIRE(res->removed_trailing_frames == 4);
    }

    // 8. Analyzer reports peak, clipping, RMS, and silence on known input
    {
        // 4 stereo frames at 1000 Hz: active, silent, active, silent.
        AudioBuffer buf(stereo_fmt, {
            0.5f, -0.5f,
            0.0f, 0.0f,
            0.25f, 0.125f,
            0.0f, 0.0f,
        });
        AnalysisOptions opts{0.5f, -50.0f, dsp::Backend::Cpp};
        auto res = Analyzer::analyze(buf, opts);
        CF_REQUIRE(res.has_value());
        CF_REQUIRE_NEAR(res->peak_linear, 0.5, 1e-6);
        CF_REQUIRE_NEAR(res->peak_dbfs, -6.0205999, 1e-4);
        CF_REQUIRE(res->clipped_sample_count == 2); // +0.5 and -0.5
        CF_REQUIRE(res->rms_linear > 0.0);
        CF_REQUIRE(!res->all_silent);
        CF_REQUIRE(res->total_frames == 4);
        CF_REQUIRE(res->total_samples == 8);
        CF_REQUIRE_NEAR(res->duration_seconds, 0.004, 1e-9);
    }

    // 9. Analyzer on empty input returns a zeroed report
    {
        AudioBuffer buf(stereo_fmt, {});
        auto res = Analyzer::analyze(buf, {});
        CF_REQUIRE(res.has_value());
        CF_REQUIRE(res->all_silent);
        CF_REQUIRE_NEAR(res->peak_linear, 0.0, 1e-9);
        CF_REQUIRE(res->total_frames == 0);
    }

    // 10. Invalid parameters are rejected with InvalidParameter
    {
        AudioBuffer buf(stereo_fmt, {0.25f, -0.25f});
        auto over = Normalizer::normalize_in_place(buf, {1.0f, dsp::Backend::Cpp});
        CF_REQUIRE(!over.has_value());
        CF_REQUIRE(over.error().code == ErrorCode::InvalidParameter);

        auto under = Normalizer::normalize_in_place(buf, {-121.0f, dsp::Backend::Cpp});
        CF_REQUIRE(!under.has_value());
        CF_REQUIRE(under.error().code == ErrorCode::InvalidParameter);

        SilenceTrimOptions bad_thresh{5.0f, 0.0, 0.0, 0.0};
        auto trim_bad = SilenceTrimmer::trim(buf, bad_thresh);
        CF_REQUIRE(!trim_bad.has_value());
        CF_REQUIRE(trim_bad.error().code == ErrorCode::InvalidParameter);

        AnalysisOptions bad_clip{-1.0f, -50.0f, dsp::Backend::Cpp};
        auto analyze_bad = Analyzer::analyze(buf, bad_clip);
        CF_REQUIRE(!analyze_bad.has_value());
        CF_REQUIRE(analyze_bad.error().code == ErrorCode::InvalidParameter);
    }

    // 11. NaN buffers are rejected, never processed
    {
        const float nan = std::numeric_limits<float>::quiet_NaN();
        AudioBuffer nan_buf(stereo_fmt, {nan, 0.1f});
        auto norm_res = Normalizer::normalize_in_place(nan_buf, {-1.0f, dsp::Backend::Cpp});
        CF_REQUIRE(!norm_res.has_value());
        CF_REQUIRE(norm_res.error().code == ErrorCode::InvalidSampleValue);

        auto trim_res = SilenceTrimmer::trim(nan_buf, {});
        CF_REQUIRE(!trim_res.has_value());
        CF_REQUIRE(trim_res.error().code == ErrorCode::InvalidSampleValue);

        auto analyze_res = Analyzer::analyze(nan_buf, {});
        CF_REQUIRE(!analyze_res.has_value());
        CF_REQUIRE(analyze_res.error().code == ErrorCode::InvalidSampleValue);
    }

    // 12. Sustained activity survives white noise, either mains hum frequency, and isolated clicks.
    {
        auto format = stereo_fmt;
        format.sample_rate = 16000;
        format.byte_rate = format.sample_rate * format.block_align;
        constexpr std::size_t window = 160;
        constexpr std::size_t speech_start = 40 * window;
        constexpr std::size_t speech_end = 80 * window;
        constexpr std::size_t frames = 120 * window;
        const SilenceTrimOptions opts{-45.0f, 20.0, 30.0, 0.0};

        for (double hum_hz : {0.0, 50.0, 60.0}) {
            std::mt19937 rng(42);
            std::uniform_real_distribution<float> noise(-0.05f, 0.05f);
            std::vector<float> samples(2 * frames);
            for (std::size_t f = 0; f < frames; ++f) {
                const double t = static_cast<double>(f) / format.sample_rate;
                const float background = hum_hz == 0.0 ? noise(rng)
                    : static_cast<float>(0.06 * std::sin(2.0 * std::numbers::pi * hum_hz * t));
                samples[2 * f] = 0.12f + background;
                samples[2 * f + 1] = -0.08f - background;
            }
            samples[2 * 10 * window] += 0.8f;
            samples[2 * 110 * window + 1] -= 0.8f;

            const auto noise_only = SilenceTrimmer::trim(AudioBuffer(format, samples), opts);
            CF_REQUIRE(noise_only.has_value());
            CF_REQUIRE(noise_only->all_silent);
            CF_REQUIRE(noise_only->buffer.sample_count() == 2);
            CF_REQUIRE(noise_only->buffer.samples()[0] == 0.0f);
            CF_REQUIRE(noise_only->buffer.samples()[1] == 0.0f);

            for (std::size_t f = speech_start; f < speech_end; ++f) {
                const double phase = 2.0 * std::numbers::pi * (f - speech_start) / format.sample_rate;
                samples[2 * f + 1] += static_cast<float>(
                    0.26 * std::sin(230.0 * phase) + 0.10 * std::sin(690.0 * phase));
            }
            AudioBuffer buf(format, samples);
            const auto res = SilenceTrimmer::trim(buf, opts);
            CF_REQUIRE(res.has_value());
            CF_REQUIRE(!res->all_silent);
            const std::size_t retained_start = res->removed_leading_frames;
            const std::size_t retained_end = frames - res->removed_trailing_frames;
            CF_REQUIRE(retained_start >= speech_start - 3 * window);
            CF_REQUIRE(retained_start <= speech_start - 2 * window);
            CF_REQUIRE(retained_end >= speech_end + 3 * window);
            CF_REQUIRE(retained_end <= speech_end + 4 * window);
            CF_REQUIRE(res->trimmed_frames == retained_end - retained_start);
            CF_REQUIRE(std::ranges::equal(buf.samples(), samples));
            CF_REQUIRE(std::ranges::equal(res->buffer.samples(), buf.samples().subspan(
                2 * retained_start, 2 * res->trimmed_frames)));

            auto strict = opts;
            strict.min_non_silent_ms = 500.0;
            const auto short_activity = SilenceTrimmer::trim(buf, strict);
            CF_REQUIRE(short_activity.has_value());
            CF_REQUIRE(short_activity->all_silent);
        }
    }

    // 13. Intermittent hum does not open the detector even with a quiet noise floor.
    {
        auto format = stereo_fmt;
        format.sample_rate = 8000;
        format.byte_rate = format.sample_rate * format.block_align;
        for (double hum_hz : {50.0, 60.0}) {
            std::vector<float> samples(2 * format.sample_rate, 0.0f);
            for (std::size_t f = 0; f < format.sample_rate / 2; ++f) {
                const double phase = 2.0 * std::numbers::pi * f / format.sample_rate;
                samples[2 * f] = samples[2 * f + 1] = static_cast<float>(0.019 * std::sin(hum_hz * phase));
            }
            const auto res = SilenceTrimmer::trim(AudioBuffer(format, std::move(samples)));
            CF_REQUIRE(res.has_value());
            CF_REQUIRE(res->all_silent);
        }
    }

    // 12. The BS.1770 reference level is consistent across common sample rates and channels.
    {
        for (std::uint32_t rate : {44100u, 48000u, 96000u}) {
            const auto mono = Analyzer::analyze(sine(1, rate, 1000.0, 0.1 * std::numbers::sqrt2, rate));
            const auto stereo = Analyzer::analyze(sine(2, rate, 1000.0, 0.1 * std::numbers::sqrt2, rate));
            CF_REQUIRE(mono.has_value());
            CF_REQUIRE(stereo.has_value());
            CF_REQUIRE_NEAR(mono->integrated_lufs, -20.0, 0.1);
            CF_REQUIRE_NEAR(stereo->integrated_lufs - mono->integrated_lufs, 3.0103, 0.001);
            CF_REQUIRE_NEAR(mono->rms_dbfs, -20.0, 0.01);
            CF_REQUIRE_NEAR(mono->true_peak_dbtp, -16.9897, 0.1);
        }
    }

    // 13. Both loudness gates reject material that should not set the integrated level.
    {
        constexpr std::uint32_t rate = 48000;
        auto mixed = sine(1, rate, 1000.0, 0.1 * std::numbers::sqrt2, rate * 4);
        for (std::size_t f = 2 * rate; f < mixed.frame_count(); ++f) {
            mixed.samples()[f] *= 0.0316227766f;
        }
        const auto mixed_report = Analyzer::analyze(mixed);
        CF_REQUIRE(mixed_report.has_value());
        CF_REQUIRE_NEAR(mixed_report->integrated_lufs, -20.0, 0.5);
        const auto quiet = Analyzer::analyze(sine(1, rate, 1000.0, 0.0001, rate));
        const auto short_clip = Analyzer::analyze(sine(1, rate, 1000.0, 0.1, rate / 4));
        CF_REQUIRE(quiet.has_value());
        CF_REQUIRE(short_clip.has_value());
        CF_REQUIRE(quiet->integrated_lufs == -HUGE_VAL);
        CF_REQUIRE(short_clip->integrated_lufs == -HUGE_VAL);
    }

    // 14. The normalization target is reached when no gain cap or limiting is needed.
    {
        auto buf = sine(1, 48000, 1000.0, 0.1 * std::numbers::sqrt2, 48000);
        NormalizeOptions opts{};
        opts.target_lufs = -16.0;
        const auto norm = Normalizer::normalize_in_place(buf, opts);
        CF_REQUIRE(norm.has_value());
        CF_REQUIRE_NEAR(norm->applied_gain_db, 4.0, 0.1);
        CF_REQUIRE_NEAR(norm->output_lufs, -16.0, 0.01);
    }

    // 15. True-peak limiting operates between samples and links channels, even at 192 kHz.
    {
        constexpr std::uint32_t rate = 192000;
        auto buf = sine(2, rate, rate / 4.0, 0.99, rate);
        for (std::size_t f = 0; f < buf.frame_count(); ++f) {
            const float envelope = f >= rate / 2 && f < 3 * rate / 4 ? 1.0f : 0.2f;
            buf.samples()[2 * f] *= envelope;
            buf.samples()[2 * f + 1] = buf.samples()[2 * f] * 0.5f;
        }
        const auto input_report = Analyzer::analyze(buf);
        CF_REQUIRE(input_report.has_value());
        CF_REQUIRE(input_report->peak_dbfs < -1.0);
        CF_REQUIRE(input_report->true_peak_dbtp > -0.5);

        NormalizeOptions opts{};
        opts.target_lufs = 0.0;
        opts.max_gain_db = 0.0;
        const auto norm = Normalizer::normalize_in_place(buf, opts);
        CF_REQUIRE(norm.has_value());
        const auto output_report = Analyzer::analyze(buf);
        CF_REQUIRE(output_report.has_value());
        CF_REQUIRE(output_report->true_peak_dbtp <= -1.0);
        CF_REQUIRE(output_report->true_peak_dbtp > -1.3);
        const double ceiling = std::pow(10.0, -1.0 / 20.0);
        for (std::size_t f = rate * 5 / 8; f < rate * 5 / 8 + 100; ++f) {
            CF_REQUIRE(std::hypot(buf.samples()[2 * f], buf.samples()[2 * (f + 1)]) <= ceiling);
            CF_REQUIRE_NEAR(buf.samples()[2 * f + 1], 0.5 * buf.samples()[2 * f], 1e-7);
        }
        CF_REQUIRE(std::abs(buf.samples()[rate - 2]) < 0.135);
        CF_REQUIRE(std::abs(buf.samples()[rate / 2]) > 0.137);
    }

    // 16. Quiet signals are never boosted past the configured maximum.
    {
        NormalizeOptions opts{};
        auto peak_input = sine(1, 48000, 1000.0, 0.00031622777, 48000);
        const auto peak_norm = Normalizer::normalize_in_place(peak_input, opts);
        CF_REQUIRE(peak_norm.has_value());
        CF_REQUIRE_NEAR(peak_norm->applied_gain_db, 20.0, 1e-5);
        CF_REQUIRE_NEAR(peak_norm->output_peak_linear, 0.0031622777, 1e-6);

        opts.target_lufs = -16.0;
        opts.max_gain_db = 12.0;
        auto loudness_input = sine(1, 48000, 1000.0, 0.01 * std::numbers::sqrt2, 48000);
        const auto loudness_norm = Normalizer::normalize_in_place(loudness_input, opts);
        CF_REQUIRE(loudness_norm.has_value());
        CF_REQUIRE_NEAR(loudness_norm->applied_gain_db, 12.0, 1e-5);
        CF_REQUIRE_NEAR(loudness_norm->output_lufs, -28.0, 0.1);

        auto gated_input = sine(1, 48000, 1000.0, 0.0001, 48000);
        const auto gated_norm = Normalizer::normalize_in_place(gated_input, opts);
        CF_REQUIRE(gated_norm.has_value());
        CF_REQUIRE_NEAR(gated_norm->applied_gain_db, 0.0, 1e-5);
        CF_REQUIRE(gated_norm->input_peak_linear == gated_norm->output_peak_linear);
    }

    for (const double mains : {50.0, 60.0}) {
        auto fmt = stereo_fmt;
        fmt.sample_rate = 16000;
        fmt.byte_rate = fmt.sample_rate * fmt.block_align;
        std::vector<float> samples(std::size_t{3} * fmt.sample_rate * fmt.num_channels);
        for (std::size_t f = 0; f < samples.size() / 2; ++f) {
            const auto tone = [&](double hz) { return std::sin(tone_phase(f, hz, fmt.sample_rate)); };
            const double hum = 0.1 * tone(mains) + 0.07 * tone(2 * mains) +
                               0.04 * tone(3 * mains) + 0.03 * tone(4 * mains);
            samples[2 * f] = static_cast<float>(hum + 0.22 * tone(300) + 0.30 * tone(1000));
            samples[2 * f + 1] = static_cast<float>(-hum + 0.17 * tone(700));
        }

        for (const auto mode : {HumFrequency::Auto, mains == 50 ? HumFrequency::Hz50 : HumFrequency::Hz60}) {
            AudioBuffer buffer(fmt, samples);
            const auto result = DehumFilter::apply_in_place(buffer, {mode, 4, 0.0});
            CF_REQUIRE(result.has_value());
            CF_REQUIRE(result->hum_hz == mains);
            CF_REQUIRE(result->notches == 4);
            CF_REQUIRE(buffer.sample_count() == samples.size());
            for (int h = 1; h <= 4; ++h) {
                CF_REQUIRE(tone_amplitude(buffer, h * mains, 0) < 0.001);
                CF_REQUIRE(tone_amplitude(buffer, h * mains, 1) < 0.001);
            }
            CF_REQUIRE_NEAR(tone_amplitude(buffer, 300, 0), 0.22, 0.003);
            CF_REQUIRE_NEAR(tone_amplitude(buffer, 1000, 0), 0.30, 0.003);
            CF_REQUIRE_NEAR(tone_amplitude(buffer, 700, 1), 0.17, 0.003);
        }
    }

    {
        std::vector<float> samples(std::size_t{3} * stereo_fmt.sample_rate * stereo_fmt.num_channels);
        for (std::size_t f = 0; f < samples.size() / 2; ++f) {
            samples[2 * f] = static_cast<float>(0.15 + 0.22 * std::sin(tone_phase(f, 20, 1000)) +
                                                0.30 * std::sin(tone_phase(f, 250, 1000)));
        }
        AudioBuffer clean(stereo_fmt, samples);
        const auto auto_result = DehumFilter::apply_in_place(clean);
        CF_REQUIRE(auto_result.has_value());
        CF_REQUIRE(auto_result->notches == 0);
        CF_REQUIRE(std::equal(samples.begin(), samples.end(), clean.samples().begin()));

        CF_REQUIRE(!DehumFilter::apply_in_place(clean, {HumFrequency::Off, 4, 500.0}));
        CF_REQUIRE(!DehumFilter::apply_in_place(clean, {HumFrequency::Off, 9, 80.0}));
        const auto rumble_result = DehumFilter::apply_in_place(clean, {HumFrequency::Off, 4, 80.0});
        CF_REQUIRE(rumble_result.has_value());
        CF_REQUIRE(rumble_result->notches == 0);
        CF_REQUIRE(rumble_result->high_pass_hz == 80.0);
        CF_REQUIRE_NEAR(clean.samples().front(), 0.0, 1e-9);
        CF_REQUIRE(tone_amplitude(clean, 20, 0) < 0.015);
        CF_REQUIRE_NEAR(tone_amplitude(clean, 250, 0), 0.30, 0.003);
        CF_REQUIRE_NEAR(tone_amplitude(clean, 250, 1), 0.0, 1e-9);
    }

    check_spectral_denoise(stereo_fmt);
}

} // namespace clipforge::tests
