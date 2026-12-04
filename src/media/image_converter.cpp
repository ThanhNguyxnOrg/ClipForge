#include "clipforge/media/image_converter.hpp"

#include "media_output.hpp"
#include "process.hpp"

namespace clipforge::media {
namespace {

using namespace detail;

std::optional<ImageFormat> image_format(const fs::path& path) {
    const auto ext = extension(path);
    if (ext == ".jpg" || ext == ".jpeg") return ImageFormat::Jpeg;
    if (ext == ".webp") return ImageFormat::Webp;
    if (ext == ".avif") return ImageFormat::Avif;
    if (ext == ".png") return ImageFormat::Png;
    return {};
}

fs::path image_suffix(ImageFormat format) {
    switch (format) {
        case ImageFormat::Jpeg: return ".jpg";
        case ImageFormat::Webp: return ".webp";
        case ImageFormat::Avif: return ".avif";
        case ImageFormat::Png: return ".png";
    }
    return {};
}

bool is_image_file(const fs::path& path) {
    const auto ext = extension(path);
    return image_format(path).has_value() || ext == ".gif" || ext == ".tif" ||
           ext == ".tiff" || ext == ".heif" || ext == ".heic" || ext == ".bmp";
}

Status validate(ImageFormat format, const ImageOptions& options) {
    if (options.quality && (*options.quality < 1 || *options.quality > 100)) {
        return make_error(ErrorCode::InvalidParameter, "Image quality must be between 1 and 100.");
    }
    if (options.quality && format == ImageFormat::Png) {
        return make_error(ErrorCode::InvalidParameter, "PNG is lossless; omit --quality.");
    }
    if (options.max_dimension && (*options.max_dimension < 1 || *options.max_dimension > 100000)) {
        return make_error(ErrorCode::InvalidParameter, "Maximum image dimension must be between 1 and 100000.");
    }
    return {};
}

std::string save_options(ImageFormat format, const ImageOptions& options) {
    std::string result = "[";
    switch (format) {
        case ImageFormat::Jpeg: result += "interlace,Q=" + std::to_string(options.quality.value_or(80)); break;
        case ImageFormat::Webp: result += "Q=" + std::to_string(options.quality.value_or(80)); break;
        case ImageFormat::Avif: result += "compression=av1,Q=" + std::to_string(options.quality.value_or(55)); break;
        case ImageFormat::Png:  result += "compression=9"; break;
    }
    if (options.strip_metadata) result += ",strip";
    return result + ']';
}

fs::path vips_program() {
#ifdef _WIN32
    return find_program(L"vips.exe");
#else
    return find_program("vips");
#endif
}

Status convert_with(const fs::path& vips, const fs::path& input_path, const fs::path& output_path,
                    ImageFormat format, const ImageOptions& options) {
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
    if (vips.empty()) return make_error(ErrorCode::IoError, "Install the libvips CLI (vips) and put it on PATH.");

    StagingDirectory staging;
    const auto staged = create_stage(output.parent_path(), staging, ".clipforge-image-");
    if (!staged) return staged;

    auto source = input;
    if (input.native().back() == ']') {
        // libvips interprets trailing brackets as loader options.
        source = staging.path / "source";
        fs::copy_file(input, source, ec);
        if (ec) return std::unexpected(filesystem_error("Cannot stage image input", input, ec));
    }
    auto temporary = staging.path / "output";
    temporary += image_suffix(format);
    auto destination = temporary;
    destination += save_options(format, options);
    Arguments args;
    const auto append = [&](const fs::path& value) { args.push_back(value.native()); };
    if (options.max_dimension) {
        append("thumbnail");
        append(source);
        append(destination);
        const auto size = std::to_string(*options.max_dimension);
        append(size);
        append("--height=" + size);
        append("--size=down");
    } else {
        append("autorot");
        append(source);
        append(destination);
    }
    const auto encoded = run_process(vips, args);
    if (!encoded) return encoded;
    const auto recheck = check_target(input, output, options.overwrite_existing);
    if (!recheck) return recheck;
    return publish(temporary, output, options.overwrite_existing);
}

} // namespace

Status convert_image(const fs::path& input, const fs::path& output, const ImageOptions& options) {
    const auto format = image_format(output);
    if (!format) return make_error(ErrorCode::InvalidParameter, "Use a .jpg, .jpeg, .webp, .avif or .png output file.");
    const auto valid = validate(*format, options);
    if (!valid) return valid;
    return convert_with(vips_program(), input, output, *format, options);
}

Result<std::vector<ImageBatchItem>> convert_image_batch(const ImageBatchRequest& request) {
    const auto valid = validate(request.format, request.options);
    if (!valid) return std::unexpected(valid.error());
    auto items = plan_batch<ImageBatchItem>(request.input_dir, request.output_dir, image_suffix(request.format),
                                            request.recursive, request.options.overwrite_existing, is_image_file);
    if (!items || request.dry_run) return items;
    const auto vips = vips_program();
    for (auto& item : *items) {
        if (item.status) item.status = convert_with(vips, item.input, item.output, request.format, request.options);
    }
    return items;
}

} // namespace clipforge::media
