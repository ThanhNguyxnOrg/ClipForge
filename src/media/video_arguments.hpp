#pragma once

#include "clipforge/media/video_converter.hpp"
#include "process.hpp"

namespace clipforge::media::detail {

[[nodiscard]] Result<Arguments> video_arguments(
    const std::filesystem::path& input, const std::filesystem::path& output,
    VideoContainer container, const VideoOptions& options, std::optional<double> duration
);

[[nodiscard]] std::optional<double> progress_seconds(std::string_view line);

} // namespace clipforge::media::detail
