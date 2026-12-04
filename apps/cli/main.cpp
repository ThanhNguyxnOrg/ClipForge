#include "clipforge/media/image_converter.hpp"
#include "clipforge/media/video_converter.hpp"
#include "clipforge/services/engine_facade.hpp"

#include <charconv>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <iomanip>
#include <iostream>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace {

enum ExitCode : int {
    kExitOk = 0,
    kExitUsageError = 2,
    kExitProcessingError = 3,
    kExitBatchPartialFailure = 4
};

void print_help() {
    std::cout <<
R"(ClipForge CLI — Offline Audio, Video, and Image Toolkit

Usage:
  clipforge-cli image <input> --output <output.jpg|webp|avif|png> [image options]
  clipforge-cli image-batch <input_dir> --output-dir <output_dir> \
      [--format jpeg|webp|avif|png] [--recursive] [--dry-run] [image options]

  clipforge-cli video <input> --output <output.mp4|mkv|webm> [video options]
  clipforge-cli video-batch <input_dir> --output-dir <output_dir> \
      [--container mp4|mkv|webm] [--recursive] [--dry-run] [video options]

  clipforge-cli voice-denoise <input.wav> --output <cleaned.wav> [--mix <0-1>]

  clipforge-cli analyze <input.wav> [--backend auto|cpp|asm]

  clipforge-cli normalize <input.wav> \
      [--target-dbfs <float> | --loudness | --target-lufs <float>] \
      [--true-peak-dbtp <float>] [--max-gain-db <float>] \
      --output <output.wav> \
      [--backend auto|cpp|asm]

  clipforge-cli trim <input.wav> \
      --threshold-dbfs <float> \
      [--tail-ms <float>] \
      [--head-ms <float>] \
      [--min-audio-ms <float>] \
      [--legacy-peak] \
      --output <trimmed.wav>

  clipforge-cli dehum <input.wav> --output <filtered.wav> \
      [--hum auto|50|60|off] [--harmonics 1-8] [--high-pass-hz <float>]

  clipforge-cli denoise <input.wav> --output <cleaned.wav> [--strength <0-1>]

  clipforge-cli batch <input_dir> \
      --operation normalize|trim|both|dehum|denoise|voice-denoise \
      --output-dir <output_dir> \
      [--mix <0-1>] \
      [--target-dbfs <float> | --loudness | --target-lufs <float>] \
      [--true-peak-dbtp <float>] [--max-gain-db <float>] \
      [--threshold-dbfs <float>] \
      [--tail-ms <float>] \
      [--legacy-peak] \
      [--hum auto|50|60|off] [--harmonics 1-8] [--high-pass-hz <float>] \
      [--strength <0-1>] \
      [--recursive] \
      [--report <summary.csv>] \
      [--overwrite] \
      [--backend auto|cpp|asm] \
      [--dry-run]

Options:
  --codec h264|h265|av1|copy   Video codec (default: h264).
  --quality high|balanced|small   Video CRF preset (default: balanced).
  --target-size-mb <MB>       Estimate target size using average video bitrate instead of CRF.
  --audio encode|copy        Audio mode (default: encode; AAC, or Opus for WebM).
  --ffmpeg <path>            Use this FFmpeg executable; look for ffprobe alongside it, then on PATH.
  --overwrite                Replace existing media outputs (never the source).
  --quality <1-100>          Image encoder quality (JPEG, WebP, AVIF only).
  --max-dimension <pixels>   Fit the image within a square without enlarging.
  --strip-metadata           Strip image metadata where supported (default).
  --keep-metadata            Ask the image encoder to preserve supported metadata.
  --hum              Select mains frequency (default: auto). Batch dehum only.
  --harmonics        Number of notches including the fundamental (default: 4).
  --high-pass-hz     Butterworth cutoff, 0 to disable (default: 0). Try 80 Hz for rumble.
  --strength         Denoise strength: 0 bypasses, 1 is strongest (default).
                     In batch mode, requires --operation denoise.
  --mix              RNNoise wet mix: 0 bypasses, 1 is fully wet (default).
                     Requires voice-denoise and a build with CLIPFORGE_ENABLE_RNNOISE=ON.
  --help, -h         Show this help message and exit.
  --legacy-peak      Use sample-peak trim detection instead of adaptive RMS.
  --loudness         Normalize to -16 LUFS unless --target-lufs is specified.
  --target-lufs      Select loudness normalization with a custom target.
  --true-peak-dbtp   Loudness-mode limiter ceiling (default: -1 dBTP).
  --max-gain-db      Maximum boost in either normalize mode (default: 20 dB).
)";
}

[[nodiscard]] std::optional<double> parse_double(std::string_view sv) {
    try {
        std::size_t idx = 0;
        const std::string s(sv);
        const double val = std::stod(s, &idx);
        if (idx != s.size() || !std::isfinite(val)) {
            return std::nullopt;
        }
        return val;
    } catch (...) {
        return std::nullopt;
    }
}

[[nodiscard]] std::optional<clipforge::dsp::Backend> parse_backend(std::string_view sv) {
    if (sv == "auto") return clipforge::dsp::Backend::Auto;
    if (sv == "cpp")  return clipforge::dsp::Backend::Cpp;
    if (sv == "asm")  return clipforge::dsp::Backend::Asm;
    return std::nullopt;
}

std::string format_level(double level, std::string_view unit) {
    if (!std::isfinite(level)) {
        return "-inf " + std::string(unit);
    }
    std::ostringstream oss;
    oss << std::fixed << std::setprecision(2) << level << ' ' << unit;
    return oss.str();
}

struct NormalizeFlags {
    bool peak_target = false;
    bool true_peak_ceiling = false;

    static bool recognizes(std::string_view arg) {
        return arg == "--loudness" || arg == "--target-lufs" || arg == "--true-peak-dbtp" ||
            arg == "--target-dbfs" || arg == "--max-gain-db";
    }

    bool parse(
        const std::vector<std::string_view>& args, std::size_t& i,
        clipforge::processing::NormalizeOptions& options
    ) {
        const auto arg = args[i];
        if (arg == "--loudness") {
            if (!options.target_lufs) {
                options.target_lufs = -16.0;
            }
            return true;
        }
        const auto value = i + 1 < args.size() ? parse_double(args[++i]) : std::nullopt;
        if (!value) {
            std::cerr << "Error: Invalid or missing numeric value for " << arg << ".\n";
            return false;
        }
        if (arg == "--target-lufs") {
            options.target_lufs = *value;
        } else if (arg == "--target-dbfs") {
            peak_target = true;
            options.target_dbfs = static_cast<float>(*value);
        } else if (arg == "--true-peak-dbtp") {
            true_peak_ceiling = true;
            options.true_peak_dbtp = *value;
        } else if (arg == "--max-gain-db") {
            options.max_gain_db = *value;
        }
        return true;
    }

    bool compatible(const clipforge::processing::NormalizeOptions& options) const {
        if (options.target_lufs && peak_target) {
            std::cerr << "Error: --target-dbfs cannot be combined with --loudness or --target-lufs.\n";
            return false;
        }
        if (!options.target_lufs && true_peak_ceiling) {
            std::cerr << "Error: --true-peak-dbtp requires --loudness or --target-lufs.\n";
            return false;
        }
        return true;
    }
};

[[nodiscard]] bool parse_voice_mix(std::string_view value, clipforge::processing::VoiceDenoiseOptions& options) {
    const auto mix = parse_double(value);
    if (!mix || *mix < 0.0 || *mix > 1.0) {
        std::cerr << "Error: --mix must be between 0 and 1.\n";
        return false;
    }
    options.mix = *mix;
    return true;
}

int cmd_voice_denoise(const std::vector<std::string_view>& args) {
    if (args.empty()) {
        std::cerr << "Error: 'voice-denoise' requires an <input.wav> path.\n";
        return kExitUsageError;
    }

    const std::filesystem::path input_path(args[0]);
    std::filesystem::path output_path;
    clipforge::processing::VoiceDenoiseOptions options{};
    for (std::size_t i = 1; i < args.size(); ++i) {
        if (args[i] == "--output" && i + 1 < args.size()) {
            output_path = std::filesystem::path(args[++i]);
        } else if (args[i] == "--mix" && i + 1 < args.size()) {
            if (!parse_voice_mix(args[++i], options)) return kExitUsageError;
        } else {
            std::cerr << "Error: Unknown or incomplete argument '" << args[i] << "'.\n";
            return kExitUsageError;
        }
    }
    if (output_path.empty()) {
        std::cerr << "Error: --output <cleaned.wav> is required for voice-denoise.\n";
        return kExitUsageError;
    }

    const auto status = clipforge::services::EngineFacade::voice_denoise_file(input_path, output_path, options);
    if (!status) {
        std::cerr << "Error [" << clipforge::to_string(status.error().code) << "]: "
                  << status.error().message << "\n";
        return kExitProcessingError;
    }
    std::cout << "Voice denoised '" << input_path.string() << "' -> '" << output_path.string() << "'\n"
              << "  Mix: " << options.mix << "\n";
    return kExitOk;
}

int cmd_analyze(const std::vector<std::string_view>& args) {
    if (args.empty()) {
        std::cerr << "Error: 'analyze' requires an <input.wav> path.\n";
        return kExitUsageError;
    }

    std::filesystem::path input_path(args[0]);
    clipforge::processing::AnalysisOptions opts{};

    for (std::size_t i = 1; i < args.size(); ++i) {
        if (args[i] == "--backend" && i + 1 < args.size()) {
            auto b = parse_backend(args[++i]);
            if (!b) {
                std::cerr << "Error: Invalid backend '" << args[i] << "'. Expected auto|cpp|asm.\n";
                return kExitUsageError;
            }
            opts.backend = *b;
        } else {
            std::cerr << "Error: Unknown or incomplete argument '" << args[i] << "'.\n";
            return kExitUsageError;
        }
    }

    auto res = clipforge::services::EngineFacade::inspect_file(input_path, opts);
    if (!res.has_value()) {
        std::cerr << "Error [" << clipforge::to_string(res.error().code) << "]: "
                  << res.error().message << "\n";
        return kExitProcessingError;
    }

    const auto& r = *res;
    std::cout << std::fixed << std::setprecision(4);
    std::cout << "File:               " << input_path.string() << "\n"
              << "Format:             " << clipforge::audio::to_string(r.sample_format) << "\n"
              << "Bit Depth:          " << r.bits_per_sample << "-bit\n"
              << "Channels:           " << r.num_channels << "\n"
              << "Sample Rate:        " << r.sample_rate << " Hz\n"
              << "Frames:             " << r.total_frames << "\n"
              << "Duration:           " << r.duration_seconds << " s\n"
              << "Peak Linear:        " << r.peak_linear << "\n"
              << "Peak Level:         " << format_level(r.peak_dbfs, "dBFS") << "\n"
              << "RMS Level:          " << format_level(r.rms_dbfs, "dBFS") << "\n"
              << "Integrated Loudness:" << ' ' << format_level(r.integrated_lufs, "LUFS") << "\n"
              << "True Peak:          " << format_level(r.true_peak_dbtp, "dBTP") << "\n"
              << "Clipped Samples:    " << r.clipped_sample_count << "\n"
              << "Leading Silence:    " << r.leading_silence_seconds << " s\n"
              << "Trailing Silence:   " << r.trailing_silence_seconds << " s\n"
              << "DSP Backend Used:   " << clipforge::dsp::to_string(r.active_backend) << "\n";
    return kExitOk;
}

int cmd_normalize(const std::vector<std::string_view>& args) {
    if (args.empty()) {
        std::cerr << "Error: 'normalize' requires an <input.wav> path.\n";
        return kExitUsageError;
    }

    std::filesystem::path input_path(args[0]);
    std::filesystem::path output_path;
    clipforge::processing::NormalizeOptions opts{};
    NormalizeFlags flags;

    for (std::size_t i = 1; i < args.size(); ++i) {
        if (NormalizeFlags::recognizes(args[i])) {
            if (!flags.parse(args, i, opts)) {
                return kExitUsageError;
            }
        } else if (args[i] == "--output" && i + 1 < args.size()) {
            output_path = std::filesystem::path(args[++i]);
        } else if (args[i] == "--backend" && i + 1 < args.size()) {
            auto b = parse_backend(args[++i]);
            if (!b) {
                std::cerr << "Error: Invalid backend '" << args[i] << "'.\n";
                return kExitUsageError;
            }
            opts.backend = *b;
        } else {
            std::cerr << "Error: Unknown or incomplete argument '" << args[i] << "'.\n";
            return kExitUsageError;
        }
    }

    if (!flags.compatible(opts)) {
        return kExitUsageError;
    }
    if (output_path.empty()) {
        std::cerr << "Error: --output <output.wav> is required for normalize.\n";
        return kExitUsageError;
    }

    auto res = clipforge::services::EngineFacade::normalize_file(input_path, output_path, opts, false);
    if (!res.has_value()) {
        std::cerr << "Error [" << clipforge::to_string(res.error().code) << "]: "
                  << res.error().message << "\n";
        return kExitProcessingError;
    }

    std::cout << std::fixed << std::setprecision(4)
              << "Normalized '" << input_path.string() << "' -> '" << output_path.string() << "'\n"
              << "  Input Peak:     " << res->input_peak_linear << "\n"
              << "  Output Peak:    " << res->output_peak_linear << "\n";
    if (opts.target_lufs) {
        std::cout << "  Input Loudness:  " << format_level(res->input_lufs, "LUFS") << "\n"
                  << "  Output Loudness: " << format_level(res->output_lufs, "LUFS") << "\n"
                  << "  Input True Peak: " << format_level(res->input_true_peak_dbtp, "dBTP") << "\n"
                  << "  Output True Peak:" << ' ' << format_level(res->output_true_peak_dbtp, "dBTP") << "\n"
                  << "  Pre-limiter Gain: " << res->applied_gain_db << " dB\n";
    } else {
        std::cout << "  Applied Gain:   " << res->applied_gain_db << " dB\n";
    }
    std::cout << "  Backend Used:   " << clipforge::dsp::to_string(res->active_backend) << "\n";
    return kExitOk;
}

int cmd_trim(const std::vector<std::string_view>& args) {
    if (args.empty()) {
        std::cerr << "Error: 'trim' requires an <input.wav> path.\n";
        return kExitUsageError;
    }

    std::filesystem::path input_path(args[0]);
    std::filesystem::path output_path;
    clipforge::processing::SilenceTrimOptions opts{};

    for (std::size_t i = 1; i < args.size(); ++i) {
        if (args[i] == "--threshold-dbfs" && i + 1 < args.size()) {
            auto v = parse_double(args[++i]);
            if (!v) {
                std::cerr << "Error: Invalid numeric value for --threshold-dbfs.\n";
                return kExitUsageError;
            }
            opts.threshold_dbfs = static_cast<float>(*v);
        } else if (args[i] == "--tail-ms" && i + 1 < args.size()) {
            auto v = parse_double(args[++i]);
            if (!v) {
                std::cerr << "Error: Invalid numeric value for --tail-ms.\n";
                return kExitUsageError;
            }
            opts.tail_pad_ms = *v;
        } else if (args[i] == "--head-ms" && i + 1 < args.size()) {
            auto v = parse_double(args[++i]);
            if (!v) {
                std::cerr << "Error: Invalid numeric value for --head-ms.\n";
                return kExitUsageError;
            }
            opts.head_pad_ms = *v;
        } else if (args[i] == "--min-audio-ms" && i + 1 < args.size()) {
            auto v = parse_double(args[++i]);
            if (!v) {
                std::cerr << "Error: Invalid numeric value for --min-audio-ms.\n";
                return kExitUsageError;
            }
            opts.min_non_silent_ms = *v;
        } else if (args[i] == "--legacy-peak") {
            opts.legacy_peak = true;
        } else if (args[i] == "--output" && i + 1 < args.size()) {
            output_path = std::filesystem::path(args[++i]);
        } else {
            std::cerr << "Error: Unknown or incomplete argument '" << args[i] << "'.\n";
            return kExitUsageError;
        }
    }

    if (output_path.empty()) {
        std::cerr << "Error: --output <trimmed.wav> is required for trim.\n";
        return kExitUsageError;
    }

    auto res = clipforge::services::EngineFacade::trim_file(input_path, output_path, opts, false);
    if (!res.has_value()) {
        std::cerr << "Error [" << clipforge::to_string(res.error().code) << "]: "
                  << res.error().message << "\n";
        return kExitProcessingError;
    }

    std::cout << "Trimmed '" << input_path.string() << "' -> '" << output_path.string() << "'\n"
              << "  Original Frames: " << res->original_frames << "\n"
              << "  Trimmed Frames:  " << res->trimmed_frames << "\n"
              << "  Removed Lead:    " << res->removed_leading_frames << " frames\n"
              << "  Removed Trail:   " << res->removed_trailing_frames << " frames\n";
    return kExitOk;
}

[[nodiscard]] bool is_dehum_option(std::string_view name) {
    return name == "--hum" || name == "--harmonics" || name == "--high-pass-hz";
}

[[nodiscard]] bool parse_dehum_option(
    std::string_view name,
    std::string_view value,
    clipforge::processing::DehumOptions& options
) {
    using clipforge::processing::HumFrequency;
    if (name == "--hum") {
        if (value == "auto")     options.hum_frequency = HumFrequency::Auto;
        else if (value == "50")  options.hum_frequency = HumFrequency::Hz50;
        else if (value == "60")  options.hum_frequency = HumFrequency::Hz60;
        else if (value == "off") options.hum_frequency = HumFrequency::Off;
        else return false;
    } else if (name == "--harmonics") {
        unsigned n = 0;
        const auto parsed = std::from_chars(value.data(), value.data() + value.size(), n);
        if (parsed.ec != std::errc{} || parsed.ptr != value.data() + value.size() || n < 1 || n > 8) {
            return false;
        }
        options.harmonics = n;
    } else {
        const auto hz = parse_double(value);
        if (!hz || (*hz != 0.0 && *hz < 1.0)) {
            return false;
        }
        options.high_pass_hz = *hz;
    }
    return true;
}

int cmd_dehum(const std::vector<std::string_view>& args) {
    if (args.empty()) {
        std::cerr << "Error: 'dehum' requires an <input.wav> path.\n";
        return kExitUsageError;
    }

    const std::filesystem::path input_path(args[0]);
    std::filesystem::path output_path;
    clipforge::processing::DehumOptions options{};
    for (std::size_t i = 1; i < args.size(); ++i) {
        const auto name = args[i];
        if (name == "--output" && i + 1 < args.size()) {
            output_path = std::filesystem::path(args[++i]);
        } else if (is_dehum_option(name) && i + 1 < args.size() &&
                   parse_dehum_option(name, args[++i], options)) {
            continue;
        } else {
            std::cerr << "Error: Unknown, invalid, or incomplete argument '" << name << "'.\n";
            return kExitUsageError;
        }
    }
    if (output_path.empty()) {
        std::cerr << "Error: --output <filtered.wav> is required for dehum.\n";
        return kExitUsageError;
    }

    const auto res = clipforge::services::EngineFacade::dehum_file(input_path, output_path, options);
    if (!res.has_value()) {
        std::cerr << "Error [" << clipforge::to_string(res.error().code) << "]: "
                  << res.error().message << "\n";
        return kExitProcessingError;
    }
    std::cout << "Filtered '" << input_path.string() << "' -> '" << output_path.string() << "'\n";
    if (res->notches != 0) {
        std::cout << "  Hum:       " << res->hum_hz << " Hz (" << res->notches << " notches)\n";
    } else {
        std::cout << "  Hum:       " << (options.hum_frequency == clipforge::processing::HumFrequency::Off
                                       ? "off" : "not detected") << "\n";
    }
    if (res->high_pass_hz != 0.0) {
        std::cout << "  High-pass: " << res->high_pass_hz << " Hz\n";
    }
    return kExitOk;
}

[[nodiscard]] bool parse_denoise_strength(std::string_view value, clipforge::processing::DenoiseOptions& options) {
    const auto strength = parse_double(value);
    if (!strength || *strength < 0.0 || *strength > 1.0) {
        std::cerr << "Error: --strength must be between 0 and 1.\n";
        return false;
    }
    options.strength = *strength;
    return true;
}

int cmd_denoise(const std::vector<std::string_view>& args) {
    if (args.empty()) {
        std::cerr << "Error: 'denoise' requires an <input.wav> path.\n";
        return kExitUsageError;
    }

    const std::filesystem::path input_path(args[0]);
    std::filesystem::path output_path;
    clipforge::processing::DenoiseOptions options{};
    for (std::size_t i = 1; i < args.size(); ++i) {
        if (args[i] == "--output" && i + 1 < args.size()) {
            output_path = std::filesystem::path(args[++i]);
        } else if (args[i] == "--strength" && i + 1 < args.size()) {
            if (!parse_denoise_strength(args[++i], options)) return kExitUsageError;
        } else {
            std::cerr << "Error: Unknown or incomplete argument '" << args[i] << "'.\n";
            return kExitUsageError;
        }
    }
    if (output_path.empty()) {
        std::cerr << "Error: --output <cleaned.wav> is required for denoise.\n";
        return kExitUsageError;
    }

    const auto status = clipforge::services::EngineFacade::denoise_file(input_path, output_path, options);
    if (!status) {
        std::cerr << "Error [" << clipforge::to_string(status.error().code) << "]: "
                  << status.error().message << "\n";
        return kExitProcessingError;
    }
    std::cout << "Denoised '" << input_path.string() << "' -> '" << output_path.string() << "'\n"
              << "  Strength: " << options.strength << "\n";
    return kExitOk;
}

int cmd_batch(const std::vector<std::string_view>& args) {
    if (args.empty()) {
        std::cerr << "Error: 'batch' requires an <input_dir> path.\n";
        return kExitUsageError;
    }

    clipforge::services::BatchRequest req{};
    NormalizeFlags flags;
    req.input_dir = std::filesystem::path(args[0]);
    bool has_dehum_options = false;
    bool has_strength = false;
    bool has_voice_mix = false;

    for (std::size_t i = 1; i < args.size(); ++i) {
        const auto name = args[i];
        if (name == "--operation" && i + 1 < args.size()) {
            const auto op = args[++i];
            if (op == "voice-denoise") {
                req.operation = clipforge::services::BatchOperation::VoiceDenoise;
            } else if (op == "normalize") {
                req.operation = clipforge::services::BatchOperation::Normalize;
            } else if (op == "trim") {
                req.operation = clipforge::services::BatchOperation::Trim;
            } else if (op == "both" || op == "normalize+trim") {
                req.operation = clipforge::services::BatchOperation::NormalizeAndTrim;
            } else if (op == "dehum") {
                req.operation = clipforge::services::BatchOperation::Dehum;
            } else if (op == "denoise") {
                req.operation = clipforge::services::BatchOperation::Denoise;
            } else {
                std::cerr << "Error: Invalid --operation '" << op << "'.\n";
                return kExitUsageError;
            }
        } else if (is_dehum_option(name)) {
            if (i + 1 == args.size() || !parse_dehum_option(name, args[++i], req.dehum_options)) {
                std::cerr << "Error: Invalid or incomplete argument '" << name << "'.\n";
                return kExitUsageError;
            }
            has_dehum_options = true;
        } else if (args[i] == "--strength" && i + 1 < args.size()) {
            if (!parse_denoise_strength(args[++i], req.denoise_options)) return kExitUsageError;
            has_strength = true;
        } else if (args[i] == "--output-dir" && i + 1 < args.size()) {
            req.output_dir = std::filesystem::path(args[++i]);
        } else if (args[i] == "--mix" && i + 1 < args.size()) {
            if (!parse_voice_mix(args[++i], req.voice_denoise_options)) return kExitUsageError;
            has_voice_mix = true;
        } else if (NormalizeFlags::recognizes(args[i])) {
            if (!flags.parse(args, i, req.normalize_options)) {
                return kExitUsageError;
            }
        } else if (args[i] == "--threshold-dbfs" && i + 1 < args.size()) {
            auto v = parse_double(args[++i]);
            if (!v) return kExitUsageError;
            req.trim_options.threshold_dbfs = static_cast<float>(*v);
        } else if (args[i] == "--tail-ms" && i + 1 < args.size()) {
            auto v = parse_double(args[++i]);
            if (!v) return kExitUsageError;
            req.trim_options.tail_pad_ms = *v;
        } else if (args[i] == "--legacy-peak") {
            req.trim_options.legacy_peak = true;
        } else if (args[i] == "--report" && i + 1 < args.size()) {
            const auto report_arg = args[++i];
            if (report_arg.empty()) {
                std::cerr << "Error: --report requires a non-empty file path.\n";
                return kExitUsageError;
            }
            req.csv_report_path = std::filesystem::path(report_arg);
        } else if (args[i] == "--overwrite") {
            req.overwrite_existing = true;
        } else if (args[i] == "--backend" && i + 1 < args.size()) {
            auto b = parse_backend(args[++i]);
            if (!b) return kExitUsageError;
            req.backend = *b;
        } else if (args[i] == "--recursive") {
            req.recursive = true;
        } else if (args[i] == "--dry-run") {
            req.dry_run = true;
        } else {
            std::cerr << "Error: Unknown or incomplete argument '" << args[i] << "'.\n";
            return kExitUsageError;
        }
    }

    if (!flags.compatible(req.normalize_options)) {
        return kExitUsageError;
    }
    if (has_dehum_options && req.operation != clipforge::services::BatchOperation::Dehum) {
        std::cerr << "Error: Filter options require --operation dehum.\n";
        return kExitUsageError;
    }
    if (has_strength && req.operation != clipforge::services::BatchOperation::Denoise) {
        std::cerr << "Error: --strength requires --operation denoise.\n";
        return kExitUsageError;
    }
    if (req.output_dir.empty()) {
        std::cerr << "Error: --output-dir <output_dir> is required for batch.\n";
        return kExitUsageError;
    }

    if (has_voice_mix && req.operation != clipforge::services::BatchOperation::VoiceDenoise) {
        std::cerr << "Error: --mix requires --operation voice-denoise.\n";
        return kExitUsageError;
    }

    auto res = clipforge::services::EngineFacade::run_batch(req);
    if (!res.has_value()) {
        std::cerr << "Error [" << clipforge::to_string(res.error().code) << "]: "
                  << res.error().message << "\n";
        return kExitProcessingError;
    }

    std::cout << "Batch Summary:\n"
              << "  Discovered WAVs: " << res->total_discovered << "\n"
              << "  Succeeded:       " << res->succeeded_count << "\n"
              << "  Failed:          " << res->failed_count << "\n"
              << "  Dry-Run Mode:    " << (req.dry_run ? "yes" : "no") << "\n";

    for (const auto& rec : res->records) {
        std::cout << "  [" << (rec.succeeded ? "OK" : "FAIL") << "] "
                  << rec.input_path.filename().string() << " -> " << rec.status_message << "\n";
    }

    return (res->failed_count == 0) ? kExitOk : kExitBatchPartialFailure;
}

void print_media_error(const clipforge::Error& error) {
    std::cerr << "Error [" << clipforge::to_string(error.code) << "]: " << error.message << '\n';
}

template <typename Item>
int print_media_batch(const clipforge::Result<std::vector<Item>>& items, bool dry_run) {
    if (!items) {
        print_media_error(items.error());
        return kExitProcessingError;
    }
    std::size_t succeeded = 0;
    for (const auto& item : *items) {
        if (item.status) {
            ++succeeded;
            std::cout << (dry_run ? "Would convert " : "Converted ")
                      << item.input << " -> " << item.output << '\n';
        } else {
            std::cerr << item.input << " -> " << item.output << ": ";
            print_media_error(item.status.error());
        }
    }
    std::cout << (dry_run ? "Planned: " : "Succeeded: ") << succeeded << " of " << items->size() << '\n';
    return succeeded == items->size() ? kExitOk : kExitBatchPartialFailure;
}

int cmd_image(const std::vector<std::string_view>& args, bool batch) {
    namespace fs = std::filesystem;
    namespace media = clipforge::media;
    if (args.empty() || args.front().empty()) {
        std::cerr << "Error: An image input path is required.\n";
        return kExitUsageError;
    }
    const fs::path input(args.front());
    fs::path output;
    media::ImageBatchRequest request;
    for (std::size_t i = 1; i < args.size(); ++i) {
        const auto name = args[i];
        if (name == "--overwrite") {
            request.options.overwrite_existing = true;
        } else if (name == "--keep-metadata" || name == "--strip-metadata") {
            request.options.strip_metadata = name == "--strip-metadata";
        } else if (batch && name == "--recursive") {
            request.recursive = true;
        } else if (batch && name == "--dry-run") {
            request.dry_run = true;
        } else {
            const auto invalid = [&] {
                std::cerr << "Error: Invalid or incomplete image argument '" << name << "'.\n";
                return kExitUsageError;
            };
            if (++i == args.size()) return invalid();
            const auto value = args[i];
            if (name == (batch ? "--output-dir" : "--output")) {
                output = fs::path(value);
            } else if (name == "--quality" || name == "--max-dimension") {
                int number{};
                const auto [end, ec] = std::from_chars(value.data(), value.data() + value.size(), number);
                if (ec != std::errc{} || end != value.data() + value.size() || number < 1 ||
                    (name == "--quality" ? number > 100 : number > 100000)) return invalid();
                (name == "--quality" ? request.options.quality : request.options.max_dimension) = number;
            } else if (batch && name == "--format") {
                if (value == "jpeg" || value == "jpg") request.format = media::ImageFormat::Jpeg;
                else if (value == "webp") request.format = media::ImageFormat::Webp;
                else if (value == "avif") request.format = media::ImageFormat::Avif;
                else if (value == "png") request.format = media::ImageFormat::Png;
                else return invalid();
            } else {
                return invalid();
            }
        }
    }
    if (output.empty()) {
        std::cerr << "Error: " << (batch ? "--output-dir" : "--output") << " is required.\n";
        return kExitUsageError;
    }
    if (batch) {
        request.input_dir = input;
        request.output_dir = output;
        return print_media_batch(media::convert_image_batch(request), request.dry_run);
    }
    const auto status = media::convert_image(input, output, request.options);
    if (!status) {
        print_media_error(status.error());
        return kExitProcessingError;
    }
    std::cout << "Converted " << input << " -> " << output << '\n';
    return kExitOk;
}

int cmd_video(const std::vector<std::string_view>& args, bool batch) {
    namespace fs = std::filesystem;
    namespace media = clipforge::media;
    if (args.empty()) {
        std::cerr << "Error: A video input path is required.\n";
        return kExitUsageError;
    }

    media::VideoBatchRequest request;
    const fs::path input(args[0]);
    fs::path output;
    bool has_quality = false;
    for (std::size_t i = 1; i < args.size(); ++i) {
        const auto name = args[i];
        if (name == "--overwrite") {
            request.options.overwrite_existing = true;
            continue;
        }
        if (batch && name == "--recursive") {
            request.recursive = true;
            continue;
        }
        if (batch && name == "--dry-run") {
            request.dry_run = true;
            continue;
        }
        const auto invalid = [&] {
            std::cerr << "Error: Invalid or incomplete video argument '" << name << "'.\n";
            return kExitUsageError;
        };
        if (++i == args.size()) return invalid();
        const auto value = args[i];
        if (name == (batch ? "--output-dir" : "--output")) {
            output = fs::path(value);
        } else if (name == "--ffmpeg" && !value.empty()) {
            request.options.ffmpeg_path = fs::path(value);
        } else if (name == "--codec") {
            if (value == "h264") request.options.codec = media::VideoCodec::H264;
            else if (value == "h265") request.options.codec = media::VideoCodec::H265;
            else if (value == "av1") request.options.codec = media::VideoCodec::Av1;
            else if (value == "copy") request.options.codec = media::VideoCodec::Copy;
            else return invalid();
        } else if (name == "--audio") {
            if (value == "encode") request.options.audio = media::AudioMode::Encode;
            else if (value == "copy") request.options.audio = media::AudioMode::Copy;
            else return invalid();
        } else if (name == "--quality") {
            has_quality = true;
            if (value == "high") request.options.quality = media::VideoQuality::High;
            else if (value == "balanced") request.options.quality = media::VideoQuality::Balanced;
            else if (value == "small") request.options.quality = media::VideoQuality::Small;
            else return invalid();
        } else if (name == "--target-size-mb") {
            request.options.target_size_mb = parse_double(value);
            if (!request.options.target_size_mb || *request.options.target_size_mb <= 0.0) return invalid();
        } else if (batch && name == "--container") {
            if (value == "mp4") request.container = media::VideoContainer::Mp4;
            else if (value == "mkv") request.container = media::VideoContainer::Mkv;
            else if (value == "webm") request.container = media::VideoContainer::Webm;
            else return invalid();
        } else {
            return invalid();
        }
    }

    if (output.empty() || input.empty()) {
        std::cerr << "Error: Input and " << (batch ? "--output-dir" : "--output") << " are required.\n";
        return kExitUsageError;
    }
    if (has_quality && (request.options.target_size_mb || request.options.codec == media::VideoCodec::Copy)) {
        std::cerr << "Error: --quality requires CRF encoding and cannot be used with --target-size-mb or --codec copy.\n";
        return kExitUsageError;
    }

    if (!batch) {
        const auto status = media::convert_video(input, output, request.options, [](const media::VideoProgress& progress) {
            std::cerr << "Encoded " << progress.seconds << " s";
            if (progress.duration) std::cerr << " / " << *progress.duration << " s";
            std::cerr << '\n';
        });
        if (!status) {
            print_media_error(status.error());
            return kExitProcessingError;
        }
        std::cout << "Converted " << input << " -> " << output << '\n';
        return kExitOk;
    }
    request.input_dir = input;
    request.output_dir = output;
    return print_media_batch(media::convert_video_batch(request), request.dry_run);
}

} // namespace

int main(int argc, char* argv[]) {
    if (argc < 2) {
        print_help();
        return kExitUsageError;
    }

    const std::string_view subcommand(argv[1]);
    if (subcommand == "--help" || subcommand == "-h" || subcommand == "help") {
        print_help();
        return kExitOk;
    }

    std::vector<std::string_view> sub_args;
    for (int i = 2; i < argc; ++i) {
        if (std::string_view(argv[i]) == "--help" || std::string_view(argv[i]) == "-h") {
            print_help();
            return kExitOk;
        }
        sub_args.emplace_back(argv[i]);
    }

    if (subcommand == "image" || subcommand == "image-batch") return cmd_image(sub_args, subcommand == "image-batch");
    if (subcommand == "video" || subcommand == "video-batch") return cmd_video(sub_args, subcommand == "video-batch");
    if (subcommand == "voice-denoise") return cmd_voice_denoise(sub_args);
    if (subcommand == "analyze")   return cmd_analyze(sub_args);
    if (subcommand == "normalize") return cmd_normalize(sub_args);
    if (subcommand == "trim")      return cmd_trim(sub_args);
    if (subcommand == "dehum")     return cmd_dehum(sub_args);
    if (subcommand == "denoise")   return cmd_denoise(sub_args);
    if (subcommand == "batch")     return cmd_batch(sub_args);

    std::cerr << "Error: Unknown command '" << subcommand << "'. Run with --help for usage.\n";
    return kExitUsageError;
}
