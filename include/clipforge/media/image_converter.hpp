#pragma once

#include "clipforge/core/result.hpp"

#include <filesystem>
#include <optional>
#include <vector>

namespace clipforge::media {

enum class ImageFormat { Jpeg, Webp, Avif, Png };

struct ImageOptions {
    std::optional<int> quality;
    std::optional<int> max_dimension;
    bool strip_metadata = true;
    bool overwrite_existing = false;
};

struct ImageBatchRequest {
    std::filesystem::path input_dir;
    std::filesystem::path output_dir;
    ImageFormat format = ImageFormat::Webp;
    ImageOptions options;
    bool recursive = false;
    bool dry_run = false;
};

struct ImageBatchItem {
    std::filesystem::path input;
    std::filesystem::path output;
    Status status;
};

[[nodiscard]] Status convert_image(const std::filesystem::path& input, const std::filesystem::path& output,
                                   const ImageOptions& options = {});

[[nodiscard]] Result<std::vector<ImageBatchItem>> convert_image_batch(const ImageBatchRequest& request);

} // namespace clipforge::media
