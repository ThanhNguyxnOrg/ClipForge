#pragma once

#include "clipforge/core/result.hpp"

#include <filesystem>
#include <functional>
#include <optional>
#include <vector>

namespace clipforge::media {

enum class VideoContainer { Mp4, Mkv, Webm };
enum class VideoCodec { H264, H265, Av1, Copy };
enum class VideoQuality { High, Balanced, Small };
enum class AudioMode { Encode, Copy };

struct VideoOptions {
    VideoCodec codec = VideoCodec::H264;
    VideoQuality quality = VideoQuality::Balanced;
    AudioMode audio = AudioMode::Encode;
    std::optional<double> target_size_mb;
    std::filesystem::path ffmpeg_path;
    bool overwrite_existing = false;
};

struct VideoProgress {
    double seconds = 0.0;
    std::optional<double> duration;
};

using VideoProgressCallback = std::function<void(const VideoProgress&)>;

struct VideoBatchRequest {
    std::filesystem::path input_dir;
    std::filesystem::path output_dir;
    VideoContainer container = VideoContainer::Mp4;
    VideoOptions options;
    bool recursive = false;
    bool dry_run = false;
};

struct VideoBatchItem {
    std::filesystem::path input;
    std::filesystem::path output;
    Status status;
};

[[nodiscard]] std::optional<VideoContainer> video_container(const std::filesystem::path& path);

[[nodiscard]] Status convert_video(
    const std::filesystem::path& input, const std::filesystem::path& output,
    const VideoOptions& options = {}, const VideoProgressCallback& on_progress = {}
);

[[nodiscard]] Result<std::vector<VideoBatchItem>> convert_video_batch(const VideoBatchRequest& request);

} // namespace clipforge::media
