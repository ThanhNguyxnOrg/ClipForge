#pragma once

#include "clipforge/core/result.hpp"

#include <algorithm>
#include <filesystem>
#include <random>
#include <set>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace clipforge::media::detail {

namespace fs = std::filesystem;

inline std::string extension(const fs::path& path) {
    auto ext = path.extension().string();
    for (auto& c : ext) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return ext;
}

inline Error filesystem_error(std::string_view message, const fs::path& path, std::error_code ec) {
    return {ErrorCode::IoError, std::string(message) + " '" + path.string() + "': " + ec.message()};
}

inline Status check_target(const fs::path& input, const fs::path& output, bool overwrite) {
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

inline Status create_stage(const fs::path& parent, StagingDirectory& staging, std::string_view prefix) {
    std::error_code ec;
    fs::create_directories(parent, ec);
    if (ec) return std::unexpected(filesystem_error("Cannot create output directory", parent, ec));
    std::random_device random;
    for (int i = 0; i < 16; ++i) {
        const auto candidate = parent / (std::string(prefix) + std::to_string(random()));
        if (fs::create_directory(candidate, ec)) {
            staging.path = candidate;
            return {};
        }
        if (ec && ec != std::errc::file_exists) {
            return std::unexpected(filesystem_error("Cannot create temporary directory", candidate, ec));
        }
    }
    return make_error(ErrorCode::IoError, "Cannot reserve a temporary media directory.");
}

inline Status publish(const fs::path& staged, const fs::path& output, bool overwrite) {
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
    return std::unexpected(filesystem_error("Cannot finalize media output", output, ec));
}

template <typename Item, typename Filter>
Result<std::vector<Item>> plan_batch(
    const fs::path& input_dir, const fs::path& output_dir, const fs::path& suffix,
    bool recursive, bool overwrite, Filter accepts
) {
    if (input_dir.empty() || output_dir.empty()) {
        return make_error(ErrorCode::InvalidParameter, "Media batch requires input and output directories.");
    }
    std::error_code ec;
    const auto root = fs::canonical(input_dir, ec);
    if (ec) return std::unexpected(filesystem_error("Cannot resolve input directory", input_dir, ec));
    const auto absolute_output = fs::absolute(output_dir, ec);
    if (ec) return std::unexpected(filesystem_error("Cannot resolve output directory", output_dir, ec));
    const auto destination = fs::weakly_canonical(absolute_output, ec);
    if (ec) return std::unexpected(filesystem_error("Cannot resolve output directory", output_dir, ec));
    if (root == destination || (fs::exists(destination, ec) && fs::equivalent(root, destination, ec))) {
        return make_error(ErrorCode::PathCollision, "Batch output directory must be distinct from input.");
    }
    if (ec) return std::unexpected(filesystem_error("Cannot inspect directory", destination, ec));
    std::vector<fs::path> files;
    for (fs::recursive_directory_iterator it(root, ec), end; !ec && it != end; it.increment(ec)) {
        if (it->is_directory(ec)) {
            if (!recursive || it->path() == destination) it.disable_recursion_pending();
        } else if (!ec && it->is_regular_file(ec) && accepts(it->path())) {
            files.push_back(it->path());
        }
    }
    if (ec) return std::unexpected(filesystem_error("Cannot list media inputs", root, ec));
    std::ranges::sort(files);
    std::vector<Item> items;
    std::set<fs::path, PathLess> sources;
    for (const auto& input : files) {
        auto key = fs::canonical(input, ec);
        if (ec) return std::unexpected(filesystem_error("Cannot resolve batch source", input, ec));
        sources.insert(std::move(key));
    }
    std::set<fs::path, PathLess> targets;
    for (const auto& input : files) {
        auto output = destination / input.lexically_relative(root);
        output.replace_extension(suffix);
        const auto key = fs::weakly_canonical(output, ec);
        if (ec) return std::unexpected(filesystem_error("Cannot resolve batch target", output, ec));
        if (sources.contains(key)) {
            items.push_back({input, output, make_error(ErrorCode::PathCollision, "Output resolves to a media batch source.")});
        } else if (!targets.insert(key).second) {
            items.push_back({input, output, make_error(ErrorCode::PathCollision, "Duplicate media batch destination.")});
        } else {
            items.push_back({input, output, check_target(input, output, overwrite)});
        }
    }
    return items;
}

} // namespace clipforge::media::detail
