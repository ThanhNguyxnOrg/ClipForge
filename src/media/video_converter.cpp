#include "video_arguments.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <initializer_list>
#include <random>
#include <set>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace clipforge::media {
namespace {

namespace fs = std::filesystem;

std::string extension(const fs::path& path) {
    auto ext = path.extension().string();
    for (auto& c : ext) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return ext;
}

fs::path container_extension(VideoContainer container) {
    switch (container) {
        case VideoContainer::Mp4: return ".mp4";
        case VideoContainer::Mkv: return ".mkv";
        case VideoContainer::Webm: return ".webm";
    }
    return {};
}

std::optional<double> positive_number(std::string_view text) {
    if (text.empty()) return {};
    double number{};
    const auto [end, ec] = std::from_chars(text.data(), text.data() + text.size(), number);
    if (ec != std::errc{} || end != text.data() + text.size() || !std::isfinite(number) || number <= 0) return {};
    return number;
}

Error filesystem_error(std::string_view message, const fs::path& path, std::error_code ec) {
    return {ErrorCode::IoError, std::string(message) + " '" + path.string() + "': " + ec.message()};
}

Status check_target(const fs::path& input, const fs::path& output, bool overwrite) {
    std::error_code ec;
    const auto input_key = fs::weakly_canonical(input, ec);
    if (ec) return std::unexpected(filesystem_error("Cannot resolve input", input, ec));
    const auto output_key = fs::weakly_canonical(output, ec);
    if (ec) return std::unexpected(filesystem_error("Cannot resolve output", output, ec));
    const auto target = fs::symlink_status(output, ec);
    if (ec && target.type() != fs::file_type::not_found) {
        return std::unexpected(filesystem_error("Cannot inspect output", output, ec));
    }
    const bool target_exists = fs::exists(target);
    const bool equivalent = fs::exists(output, ec) && fs::equivalent(input, output, ec);
    if (ec && ec != std::errc::no_such_file_or_directory) {
        return std::unexpected(filesystem_error("Cannot compare output and input", output, ec));
    }
    if (equivalent || input_key == output_key) {
        return make_error(ErrorCode::PathCollision, "Refusing to overwrite input file: " + output.string());
    }
    if (target_exists && !overwrite) {
        return make_error(ErrorCode::TargetExists, "Destination file already exists: " + output.string());
    }
    if (target_exists && !fs::is_regular_file(target)) {
        return make_error(ErrorCode::IoError, "Destination is not a regular file: " + output.string());
    }
    return {};
}

struct StagingDirectory {
    fs::path path;

    ~StagingDirectory() {
        if (path.empty()) return;
        std::error_code ec;
        fs::remove_all(path, ec);
    }
};

struct PathLess {
    bool operator()(const fs::path& left, const fs::path& right) const {
#ifdef _WIN32
        return CompareStringOrdinal(left.c_str(), -1, right.c_str(), -1, TRUE) == CSTR_LESS_THAN;
#else
        return left < right;
#endif
    }
};

Status create_stage(const fs::path& parent, StagingDirectory& staging) {
    std::error_code ec;
    fs::create_directories(parent, ec);
    if (ec) return std::unexpected(filesystem_error("Cannot create output directory", parent, ec));
    std::random_device random;
    for (int i = 0; i < 16; ++i) {
        const auto candidate = parent / (".clipforge-video-" + std::to_string(random()));
        if (fs::create_directory(candidate, ec)) {
            staging.path = candidate;
            return {};
        }
        if (ec && ec != std::errc::file_exists) {
            return std::unexpected(filesystem_error("Cannot create temporary directory", candidate, ec));
        }
    }
    return make_error(ErrorCode::IoError, "Cannot reserve a temporary video directory.");
}

Status publish(const fs::path& staged, const fs::path& output, bool overwrite) {
    std::error_code ec;
#ifdef _WIN32
    if (MoveFileExW(staged.c_str(), output.c_str(), overwrite ? MOVEFILE_REPLACE_EXISTING : 0)) return {};
    ec = {static_cast<int>(GetLastError()), std::system_category()};
#else
    if (overwrite) {
        fs::rename(staged, output, ec);
    } else {
        fs::create_hard_link(staged, output, ec);
    }
    if (!ec) return {};
#endif
    if (!overwrite && ec == std::errc::file_exists) {
        return make_error(ErrorCode::TargetExists, "Destination file already exists: " + output.string());
    }
    return std::unexpected(filesystem_error("Cannot finalize video", output, ec));
}

struct Programs {
    fs::path ffmpeg;
    fs::path ffprobe;
};

Result<Programs> programs(const fs::path& override) {
#ifdef _WIN32
    const fs::path ffmpeg_name = L"ffmpeg.exe", ffprobe_name = L"ffprobe.exe";
#else
    const fs::path ffmpeg_name = "ffmpeg", ffprobe_name = "ffprobe";
#endif
    Programs paths;
    if (override.empty()) {
        paths = {detail::find_program(ffmpeg_name), detail::find_program(ffprobe_name)};
    } else {
        std::error_code ec;
        paths.ffmpeg = fs::absolute(override, ec);
        if (ec || !fs::is_regular_file(paths.ffmpeg, ec)) {
            return make_error(ErrorCode::InvalidParameter, "--ffmpeg must name an FFmpeg executable file.");
        }
        paths.ffprobe = paths.ffmpeg.parent_path() / ffprobe_name;
        if (!fs::is_regular_file(paths.ffprobe, ec)) paths.ffprobe = detail::find_program(ffprobe_name);
    }
    if (paths.ffmpeg.empty() || paths.ffprobe.empty()) {
        return make_error(ErrorCode::IoError, "Install ffmpeg and ffprobe on PATH, or pass --ffmpeg with a sibling ffprobe.");
    }
    return paths;
}

bool is_video_file(const fs::path& path) {
    const auto ext = extension(path);
    return video_container(path).has_value() || ext == ".mov" || ext == ".avi" || ext == ".wmv" ||
           ext == ".m4v" || ext == ".flv" || ext == ".mpeg" || ext == ".mpg" || ext == ".ts" || ext == ".m2ts";
}

Status check_options(VideoContainer container, const VideoOptions& options) {
    if (container == VideoContainer::Webm && (options.codec == VideoCodec::H264 || options.codec == VideoCodec::H265)) {
        return make_error(ErrorCode::InvalidParameter, "WebM requires --codec av1 or compatible streams with --codec copy.");
    }
    if (options.target_size_mb) {
        const auto size = *options.target_size_mb;
        if (!std::isfinite(size) || size <= 0.0 || options.audio == AudioMode::Copy || options.codec == VideoCodec::Copy) {
            return make_error(ErrorCode::InvalidParameter, "Target size requires positive MB and re-encoding video and audio.");
        }
    }
    return {};
}

} // namespace

std::optional<VideoContainer> video_container(const fs::path& path) {
    const auto ext = extension(path);
    if (ext == ".mp4") return VideoContainer::Mp4;
    if (ext == ".mkv") return VideoContainer::Mkv;
    if (ext == ".webm") return VideoContainer::Webm;
    return {};
}

namespace detail {

Result<Arguments> video_arguments(const fs::path& input, const fs::path& output, VideoContainer container,
                                  const VideoOptions& options, std::optional<double> duration) {
    const auto valid = check_options(container, options);
    if (!valid) return std::unexpected(valid.error());
    Arguments args;
    const auto append = [&](std::initializer_list<fs::path> values) {
        for (const auto& value : values) args.push_back(value.native());
    };
    append({"-hide_banner", "-nostdin", "-nostats", "-v", "error", "-xerror", "-n", "-progress", "pipe:1",
            "-protocol_whitelist", "file", "-i", input, "-map", "0:V:0", "-map", "0:a:0?"});
    switch (options.codec) {
        case VideoCodec::H264: append({"-c:v", "libx264", "-preset", "medium", "-pix_fmt", "yuv420p"}); break;
        case VideoCodec::H265: append({"-c:v", "libx265", "-preset", "medium", "-pix_fmt", "yuv420p"}); break;
        case VideoCodec::Av1:  append({"-c:v", "libaom-av1", "-cpu-used", "6", "-pix_fmt", "yuv420p"}); break;
        case VideoCodec::Copy: append({"-c:v", "copy"}); break;
    }
    const bool webm = container == VideoContainer::Webm;
    const int audio_kbps = webm ? 96 : 128;
    if (options.target_size_mb) {
        if (!duration || !std::isfinite(*duration) || *duration <= 0.0) {
            return make_error(ErrorCode::InvalidParameter, "Target size requires a known positive media duration.");
        }
        const double kbps = (*options.target_size_mb * 8000.0 * 0.97) / *duration - audio_kbps;
        if (!std::isfinite(kbps) || kbps < 32.0 || kbps > 1000000.0) {
            return make_error(ErrorCode::InvalidParameter, "Target size implies an unsupported video bitrate (32–1000000 kb/s).");
        }
        append({"-b:v", std::to_string(static_cast<int>(kbps)) + 'k'});
    } else if (options.codec != VideoCodec::Copy) {
        const int balanced = options.codec == VideoCodec::H264 ? 23 : options.codec == VideoCodec::H265 ? 28 : 34;
        const int offset = options.quality == VideoQuality::High ? -5 : options.quality == VideoQuality::Small ? 5 : 0;
        append({"-crf", std::to_string(balanced + offset)});
        if (options.codec == VideoCodec::Av1) append({"-b:v", "0"});
    }
    if (options.audio == AudioMode::Copy) {
        append({"-c:a", "copy"});
    } else {
        append({"-c:a", webm ? "libopus" : "aac", "-b:a", std::to_string(audio_kbps) + 'k'});
    }
    if (container == VideoContainer::Mp4) {
        append({"-movflags", "+faststart"});
        if (options.codec == VideoCodec::H265) append({"-tag:v", "hvc1"});
    }
    append({"-f", webm ? "webm" : container == VideoContainer::Mp4 ? "mp4" : "matroska", output});
    return args;
}

std::optional<double> progress_seconds(std::string_view line) {
    constexpr std::string_view key = "out_time_us=";
    if (!line.starts_with(key)) return {};
    const auto number = positive_number(line.substr(key.size()));
    if (number) return *number / 1000000.0;
    if (line.substr(key.size()) == "0") return 0.0;
    return {};
}

} // namespace detail

Status convert_video(const fs::path& input_path, const fs::path& output_path,
                     const VideoOptions& options, const VideoProgressCallback& on_progress) {
    const auto container = video_container(output_path);
    if (!container) return make_error(ErrorCode::InvalidParameter, "Use an .mp4, .mkv or .webm output file.");
    const auto valid = check_options(*container, options);
    if (!valid) return valid;
    if (input_path.empty()) return make_error(ErrorCode::InvalidParameter, "Input path cannot be empty.");
    std::error_code ec;
    const auto input = fs::absolute(input_path, ec);
    if (ec || !fs::is_regular_file(input, ec)) {
        return make_error(ErrorCode::IoError, "Input must be a local regular file: " + input_path.string());
    }
    const auto output = fs::absolute(output_path, ec);
    if (ec) return std::unexpected(filesystem_error("Cannot resolve output", output_path, ec));
    const auto guarded = check_target(input, output, options.overwrite_existing);
    if (!guarded) return guarded;
    const auto tools = programs(options.ffmpeg_path);
    if (!tools) return std::unexpected(tools.error());
    std::optional<double> duration;
    const auto probe = detail::run_process(tools->ffprobe, {
        fs::path("-v").native(), fs::path("error").native(), fs::path("-protocol_whitelist").native(),
        fs::path("file").native(), fs::path("-show_entries").native(), fs::path("format=duration").native(),
        fs::path("-of").native(), fs::path("default=nw=1:nk=1").native(), input.native()
    }, [&](std::string_view line) {
        if (const auto seconds = positive_number(line)) duration = seconds;
    });
    if (!probe) return probe;
    StagingDirectory staging;
    const auto staged = create_stage(output.parent_path(), staging);
    if (!staged) return staged;
    const auto temporary = staging.path / "output";
    const auto args = detail::video_arguments(input, temporary, *container, options, duration);
    if (!args) return std::unexpected(args.error());
    const auto encoded = detail::run_process(tools->ffmpeg, *args, [&](std::string_view line) {
        if (on_progress) {
            if (const auto seconds = detail::progress_seconds(line)) on_progress({*seconds, duration});
        }
    });
    if (!encoded) return encoded;
    const auto recheck = check_target(input, output, options.overwrite_existing);
    if (!recheck) return recheck;
    return publish(temporary, output, options.overwrite_existing);
}

Result<std::vector<VideoBatchItem>> convert_video_batch(const VideoBatchRequest& request) {
    const auto valid = check_options(request.container, request.options);
    if (!valid) return std::unexpected(valid.error());
    if (request.input_dir.empty() || request.output_dir.empty()) {
        return make_error(ErrorCode::InvalidParameter, "Video batch requires input and output directories.");
    }
    std::error_code ec;
    const auto root = fs::canonical(request.input_dir, ec);
    if (ec) return std::unexpected(filesystem_error("Cannot resolve input directory", request.input_dir, ec));
    const auto absolute_output = fs::absolute(request.output_dir, ec);
    if (ec) return std::unexpected(filesystem_error("Cannot resolve output directory", request.output_dir, ec));
    const auto destination = fs::weakly_canonical(absolute_output, ec);
    if (ec) return std::unexpected(filesystem_error("Cannot resolve output directory", request.output_dir, ec));
    if (root == destination || (fs::exists(destination, ec) && fs::equivalent(root, destination, ec))) {
        return make_error(ErrorCode::PathCollision, "Batch output directory must be distinct from input.");
    }
    if (ec) return std::unexpected(filesystem_error("Cannot inspect directory", destination, ec));
    std::vector<fs::path> files;
    for (fs::recursive_directory_iterator it(root, ec), end; !ec && it != end; it.increment(ec)) {
        if (it->is_directory(ec)) {
            if (!request.recursive || it->path() == destination) it.disable_recursion_pending();
        } else if (!ec && it->is_regular_file(ec) && is_video_file(it->path())) {
            files.push_back(it->path());
        }
    }
    if (ec) return std::unexpected(filesystem_error("Cannot list video inputs", root, ec));
    std::ranges::sort(files);
    std::vector<VideoBatchItem> items;
    std::set<fs::path, PathLess> sources;
    for (const auto& input : files) {
        auto key = fs::canonical(input, ec);
        if (ec) return std::unexpected(filesystem_error("Cannot resolve batch source", input, ec));
        sources.insert(std::move(key));
    }
    std::set<fs::path, PathLess> targets;
    for (const auto& input : files) {
        auto output = destination / input.lexically_relative(root);
        output.replace_extension(container_extension(request.container));
        const auto key = fs::weakly_canonical(output, ec);
        if (ec) return std::unexpected(filesystem_error("Cannot resolve batch target", output, ec));
        if (sources.contains(key)) {
            items.push_back({input, output, make_error(ErrorCode::PathCollision, "Output resolves to a video batch source.")});
        } else if (!targets.insert(key).second) {
            items.push_back({input, output, make_error(ErrorCode::PathCollision, "Duplicate video batch destination.")});
        } else {
            items.push_back({input, output, check_target(input, output, request.options.overwrite_existing)});
        }
    }
    if (!request.dry_run) {
        for (auto& item : items) {
            if (item.status) item.status = convert_video(item.input, item.output, request.options);
        }
    }
    return items;
}

} // namespace clipforge::media
