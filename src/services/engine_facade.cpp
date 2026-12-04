#include "clipforge/services/engine_facade.hpp"
#include "clipforge/audio/wav_reader.hpp"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <iomanip>
#include <set>
#include <sstream>

#ifdef _WIN32
#include <process.h>
#else
#include <unistd.h>
#endif

namespace clipforge::services {

namespace {

[[nodiscard]] bool has_wav_extension(const std::filesystem::path& p) {
    auto ext = p.extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return ext == ".wav";
}

[[nodiscard]] std::string escape_csv(std::string_view field) {
    bool needs_quotes = false;
    for (char c : field) {
        if (c == ',' || c == '"' || c == '\n' || c == '\r') {
            needs_quotes = true;
            break;
        }
    }
    if (!needs_quotes) {
        return std::string(field);
    }
    std::string out = "\"";
    for (char c : field) {
        if (c == '"') {
            out += "\"\"";
        } else {
            out += c;
        }
    }
    out += '"';
    return out;
}

[[nodiscard]] bool paths_refer_to_same_target(
    const std::filesystem::path& a,
    const std::filesystem::path& b
) noexcept {
    std::error_code ec1;
    std::error_code ec2;
    if (std::filesystem::exists(a, ec1) && !ec1 &&
        std::filesystem::exists(b, ec2) && !ec2) {
        std::error_code eq_ec;
        if (std::filesystem::equivalent(a, b, eq_ec) && !eq_ec) {
            return true;
        }
    }
    ec1.clear();
    ec2.clear();
    const auto norm_a = std::filesystem::weakly_canonical(a, ec1);
    const auto norm_b = std::filesystem::weakly_canonical(b, ec2);
    if (!ec1 && !ec2) {
        return norm_a == norm_b;
    }
    return a.lexically_normal() == b.lexically_normal();
}

[[nodiscard]] bool path_exists_or_is_symlink(
    const std::filesystem::path& p,
    std::error_code& ec
) noexcept {
    ec.clear();
    const auto st = std::filesystem::symlink_status(p, ec);
    if (ec) {
        if (ec == std::errc::no_such_file_or_directory || ec == std::errc::not_a_directory) {
            ec.clear();
            return false;
        }
        return false;
    }
    return st.type() != std::filesystem::file_type::not_found;
}

[[nodiscard]] std::filesystem::path planned_output_path(
    const std::filesystem::path& in_file,
    const BatchRequest& request
) {
    std::error_code ec;
    std::filesystem::path rel_path =
        request.recursive ? std::filesystem::relative(in_file, request.input_dir, ec)
                          : in_file.filename();
    if (ec || rel_path.empty()) {
        rel_path = in_file.filename();
    }
    return request.output_dir / rel_path;
}

} // namespace

Status EngineFacade::voice_denoise_file(
    const std::filesystem::path& input_path,
    const std::filesystem::path& output_path,
    const processing::VoiceDenoiseOptions& options,
    bool overwrite_existing
) {
    const auto available = processing::VoiceDenoiser::check_available();
    if (!available) {
        return available;
    }
    auto buffer = audio::WavReader::read_file(input_path);
    if (!buffer) {
        return std::unexpected(buffer.error());
    }
    const auto status = processing::VoiceDenoiser::apply_in_place(*buffer, options);
    if (!status) {
        return status;
    }
    audio::WavWriteOptions write_options{};
    write_options.overwrite_existing = overwrite_existing;
    write_options.source_path_guard = input_path;
    return audio::WavWriter::write_file(output_path, *buffer, write_options);
}

Result<processing::AudioAnalysisReport> EngineFacade::inspect_file(
    const std::filesystem::path& input_path,
    const processing::AnalysisOptions& options
) {
    auto buf = audio::WavReader::read_file(input_path);
    if (!buf.has_value()) {
        return std::unexpected(buf.error());
    }
    return processing::Analyzer::analyze(*buf, options);
}

Result<processing::NormalizeResult> EngineFacade::normalize_file(
    const std::filesystem::path& input_path,
    const std::filesystem::path& output_path,
    const processing::NormalizeOptions& options,
    bool overwrite_existing
) {
    auto buf = audio::WavReader::read_file(input_path);
    if (!buf.has_value()) {
        return std::unexpected(buf.error());
    }

    auto norm_res = processing::Normalizer::normalize_in_place(*buf, options);
    if (!norm_res.has_value()) {
        return std::unexpected(norm_res.error());
    }

    audio::WavWriteOptions write_opts{};
    write_opts.overwrite_existing = overwrite_existing;
    write_opts.source_path_guard = input_path;

    auto write_status = audio::WavWriter::write_file(output_path, *buf, write_opts);
    if (!write_status.has_value()) {
        return std::unexpected(write_status.error());
    }

    return norm_res;
}

Result<processing::SilenceTrimResult> EngineFacade::trim_file(
    const std::filesystem::path& input_path,
    const std::filesystem::path& output_path,
    const processing::SilenceTrimOptions& options,
    bool overwrite_existing
) {
    auto buf = audio::WavReader::read_file(input_path);
    if (!buf.has_value()) {
        return std::unexpected(buf.error());
    }

    auto trim_res = processing::SilenceTrimmer::trim(*buf, options);
    if (!trim_res.has_value()) {
        return std::unexpected(trim_res.error());
    }

    audio::WavWriteOptions write_opts{};
    write_opts.overwrite_existing = overwrite_existing;
    write_opts.source_path_guard = input_path;

    auto write_status = audio::WavWriter::write_file(output_path, trim_res->buffer, write_opts);
    if (!write_status.has_value()) {
        return std::unexpected(write_status.error());
    }

    return trim_res;
}

Result<processing::DehumResult> EngineFacade::dehum_file(
    const std::filesystem::path& input_path,
    const std::filesystem::path& output_path,
    const processing::DehumOptions& options,
    bool overwrite_existing
) {
    auto buf = audio::WavReader::read_file(input_path);
    if (!buf.has_value()) {
        return std::unexpected(buf.error());
    }
    auto dehum_result = processing::DehumFilter::apply_in_place(*buf, options);
    if (!dehum_result.has_value()) {
        return std::unexpected(dehum_result.error());
    }

    audio::WavWriteOptions write_opts{};
    write_opts.overwrite_existing = overwrite_existing;
    write_opts.source_path_guard = input_path;
    auto write_status = audio::WavWriter::write_file(output_path, *buf, write_opts);
    if (!write_status.has_value()) {
        return std::unexpected(write_status.error());
    }
    return dehum_result;
}

Status EngineFacade::denoise_file(
    const std::filesystem::path& input_path,
    const std::filesystem::path& output_path,
    const processing::DenoiseOptions& options,
    bool overwrite_existing
) {
    auto buffer = audio::WavReader::read_file(input_path);
    if (!buffer) {
        return std::unexpected(buffer.error());
    }
    auto status = processing::SpectralDenoiser::apply_in_place(*buffer, options);
    if (!status) {
        return status;
    }
    audio::WavWriteOptions write_options{};
    write_options.overwrite_existing = overwrite_existing;
    write_options.source_path_guard = input_path;
    return audio::WavWriter::write_file(output_path, *buffer, write_options);
}

Result<std::vector<std::filesystem::path>> EngineFacade::discover_wav_files(
    const std::filesystem::path& input_dir,
    bool recursive,
    const std::filesystem::path& excluded_dir
) {
    std::error_code ec;
    if (!std::filesystem::is_directory(input_dir, ec)) {
        return make_error(
            ErrorCode::IoError,
            "Batch input directory does not exist: " + input_dir.string()
        );
    }

    const auto canon_out = excluded_dir.empty() ? excluded_dir : std::filesystem::weakly_canonical(excluded_dir, ec);
    if (ec) {
        return make_error(ErrorCode::IoError, "Cannot resolve batch output directory: " + ec.message());
    }
    const bool output_exists = !canon_out.empty() && std::filesystem::exists(canon_out, ec);
    if (output_exists && std::filesystem::equivalent(input_dir, canon_out, ec)) {
        return make_error(
            ErrorCode::PathCollision,
            "Batch output directory must be distinct from the input directory."
        );
    }
    if (ec) {
        return make_error(ErrorCode::IoError, "Cannot inspect batch output directory: " + ec.message());
    }

    std::vector<std::filesystem::path> wav_files;
    for (std::filesystem::recursive_directory_iterator it(input_dir, ec), end;
         !ec && it != end; it.increment(ec)) {
        const auto status = it->status(ec);
        if (status.type() == std::filesystem::file_type::not_found) {
            continue;
        }
        if (ec) {
            break;
        }
        if (std::filesystem::is_directory(status)) {
            if (!recursive || (output_exists && std::filesystem::equivalent(it->path(), canon_out, ec))) {
                it.disable_recursion_pending();
            }
            if (ec) {
                break;
            }
        } else if (std::filesystem::is_regular_file(status) && has_wav_extension(it->path())) {
            wav_files.push_back(it->path());
        }
    }
    if (ec) {
        return make_error(ErrorCode::IoError, "Directory traversal error: " + ec.message());
    }

    std::sort(wav_files.begin(), wav_files.end());
    return wav_files;
}

Result<BatchSummary> EngineFacade::run_batch(
    const BatchRequest& request,
    const ProgressCallback& on_progress,
    const std::atomic<bool>* cancel_token
) {
    if (request.operation == BatchOperation::VoiceDenoise) {
        const auto available = processing::VoiceDenoiser::check_available();
        if (!available) {
            return std::unexpected(available.error());
        }
    }
    if (request.output_dir.empty()) {
        return make_error(ErrorCode::InvalidParameter, "Batch output directory cannot be empty.");
    }
    auto inputs = discover_wav_files(request.input_dir, request.recursive, request.output_dir);
    if (!inputs) {
        return std::unexpected(inputs.error());
    }
    const auto& wav_files = *inputs;
    std::error_code ec;

    std::vector<std::filesystem::path> output_paths;
    output_paths.reserve(wav_files.size());
    for (const auto& in_file : wav_files) {
        output_paths.push_back(planned_output_path(in_file, request));
    }

    if (request.csv_report_path.has_value()) {
        const auto& report_path = *request.csv_report_path;
        if (report_path.empty()) {
            return make_error(ErrorCode::InvalidParameter, "CSV report path cannot be empty.");
        }

        for (std::size_t idx = 0; idx < wav_files.size(); ++idx) {
            if (paths_refer_to_same_target(report_path, wav_files[idx])) {
                return make_error(
                    ErrorCode::PathCollision,
                    "Refusing to write CSV report over input audio file: " + report_path.string()
                );
            }
            if (paths_refer_to_same_target(report_path, output_paths[idx])) {
                return make_error(
                    ErrorCode::PathCollision,
                    "Refusing to write CSV report over planned batch output file: " + report_path.string()
                );
            }
        }

        if (std::filesystem::is_directory(report_path, ec) && !ec) {
            return make_error(
                ErrorCode::IoError,
                "CSV report path refers to an existing directory: " + report_path.string()
            );
        }
        ec.clear();

        if (!request.overwrite_existing) {
            const bool exists = path_exists_or_is_symlink(report_path, ec);
            if (ec) {
                return make_error(
                    ErrorCode::IoError,
                    "Cannot inspect CSV report path '" + report_path.string() + "': " + ec.message()
                );
            }
            if (exists) {
                return make_error(
                    ErrorCode::TargetExists,
                    "CSV report path already exists (overwrite disabled): " + report_path.string()
                );
            }
        }
    }

    BatchSummary summary{};
    summary.total_discovered = wav_files.size();
    std::set<std::filesystem::path> planned_outputs;

    for (std::size_t idx = 0; idx < wav_files.size(); ++idx) {
        if (cancel_token != nullptr && cancel_token->load(std::memory_order_relaxed)) {
            return make_error(ErrorCode::Cancelled, "Batch operation cancelled by caller.");
        }

        const auto& in_file = wav_files[idx];
        if (on_progress) {
            on_progress(idx, wav_files.size(), in_file.string());
        }

        const auto& out_file = output_paths[idx];
        const auto norm_out = std::filesystem::weakly_canonical(out_file, ec);
        const auto norm_in = std::filesystem::weakly_canonical(in_file, ec);

        BatchItemRecord record{};
        record.input_path = in_file;
        record.output_path = out_file;
        record.dry_run = request.dry_run;

        if (norm_in == norm_out) {
            record.succeeded = false;
            record.status_message = "PathCollision: Output resolves to input file";
            ++summary.failed_count;
            summary.records.push_back(std::move(record));
            continue;
        }

        if (!planned_outputs.insert(norm_out).second) {
            record.succeeded = false;
            record.status_message = "PathCollision: Duplicate target path in batch";
            ++summary.failed_count;
            summary.records.push_back(std::move(record));
            continue;
        }

        if (!request.overwrite_existing && std::filesystem::exists(out_file, ec)) {
            record.succeeded = false;
            record.status_message = "TargetExists: Output file already exists";
            ++summary.failed_count;
            summary.records.push_back(std::move(record));
            continue;
        }

        auto buf_res = audio::WavReader::read_file(in_file);
        if (!buf_res.has_value()) {
            record.succeeded = false;
            record.status_message = std::string(to_string(buf_res.error().code)) + ": " + buf_res.error().message;
            ++summary.failed_count;
            summary.records.push_back(std::move(record));
            continue;
        }

        audio::AudioBuffer working_buf = std::move(*buf_res);
        record.input_duration_sec = working_buf.duration_seconds();
        record.input_peak_linear = dsp::peak_abs_f32(
            working_buf.data(),
            static_cast<std::uint64_t>(working_buf.sample_count()),
            request.backend
        );

        if (request.operation == BatchOperation::VoiceDenoise) {
            const auto status = processing::VoiceDenoiser::apply_in_place(working_buf, request.voice_denoise_options);
            if (!status) {
                record.succeeded = false;
                record.status_message = std::string(to_string(status.error().code)) + ": " + status.error().message;
                ++summary.failed_count;
                summary.records.push_back(std::move(record));
                continue;
            }
        }

        if (request.operation == BatchOperation::Trim ||
            request.operation == BatchOperation::NormalizeAndTrim) {
            auto trim_res = processing::SilenceTrimmer::trim(working_buf, request.trim_options);
            if (!trim_res.has_value()) {
                record.succeeded = false;
                record.status_message = std::string(to_string(trim_res.error().code)) + ": " + trim_res.error().message;
                ++summary.failed_count;
                summary.records.push_back(std::move(record));
                continue;
            }
            working_buf = std::move(trim_res->buffer);
        }

        if (request.operation == BatchOperation::Normalize ||
            request.operation == BatchOperation::NormalizeAndTrim) {
            processing::NormalizeOptions norm_opts = request.normalize_options;
            norm_opts.backend = request.backend;
            auto norm_res = processing::Normalizer::normalize_in_place(working_buf, norm_opts);
            if (!norm_res.has_value()) {
                record.succeeded = false;
                record.status_message = std::string(to_string(norm_res.error().code)) + ": " + norm_res.error().message;
                ++summary.failed_count;
                summary.records.push_back(std::move(record));
                continue;
            }
            if (norm_opts.target_lufs) {
                record.loudness_normalization = *norm_res;
            }
        }

        if (request.operation == BatchOperation::Dehum) {
            const auto dehum_result = processing::DehumFilter::apply_in_place(working_buf, request.dehum_options);
            if (!dehum_result.has_value()) {
                record.succeeded = false;
                record.status_message = std::string(to_string(dehum_result.error().code)) + ": " + dehum_result.error().message;
                ++summary.failed_count;
                summary.records.push_back(std::move(record));
                continue;
            }
        }

        if (request.operation == BatchOperation::Denoise) {
            const auto status = processing::SpectralDenoiser::apply_in_place(working_buf, request.denoise_options);
            if (!status) {
                record.succeeded = false;
                record.status_message = std::string(to_string(status.error().code)) + ": " + status.error().message;
                ++summary.failed_count;
                summary.records.push_back(std::move(record));
                continue;
            }
        }

        record.output_duration_sec = working_buf.duration_seconds();
        record.output_peak_linear = dsp::peak_abs_f32(
            working_buf.data(),
            static_cast<std::uint64_t>(working_buf.sample_count()),
            request.backend
        );

        if (request.dry_run) {
            record.succeeded = true;
            record.status_message = "OK (Dry-Run)";
            ++summary.succeeded_count;
            ++summary.skipped_dry_run_count;
            summary.records.push_back(std::move(record));
            continue;
        }

        audio::WavWriteOptions write_opts{};
        write_opts.overwrite_existing = request.overwrite_existing;
        write_opts.source_path_guard = in_file;

        auto write_status = audio::WavWriter::write_file(out_file, working_buf, write_opts);
        if (!write_status.has_value()) {
            record.succeeded = false;
            record.status_message =
                std::string(to_string(write_status.error().code)) + ": " + write_status.error().message;
            ++summary.failed_count;
            summary.records.push_back(std::move(record));
            continue;
        }

        record.succeeded = true;
        record.status_message = "OK";
        ++summary.succeeded_count;
        summary.records.push_back(std::move(record));
    }

    if (on_progress) {
        on_progress(wav_files.size(), wav_files.size(), "");
    }

    if (request.csv_report_path.has_value()) {
        auto csv_status = write_batch_csv(*request.csv_report_path, summary, request.overwrite_existing);
        if (!csv_status.has_value()) {
            return std::unexpected(csv_status.error());
        }
    }

    return summary;
}

Status EngineFacade::write_batch_csv(
    const std::filesystem::path& csv_path,
    const BatchSummary& summary,
    bool overwrite_existing
) {
    if (csv_path.empty()) {
        return make_error(ErrorCode::InvalidParameter, "CSV report path cannot be empty.");
    }

    std::error_code ec;
    if (std::filesystem::is_directory(csv_path, ec) && !ec) {
        return make_error(
            ErrorCode::IoError,
            "CSV report path refers to an existing directory: " + csv_path.string()
        );
    }
    ec.clear();

    if (!overwrite_existing) {
        const bool exists = path_exists_or_is_symlink(csv_path, ec);
        if (ec) {
            return make_error(
                ErrorCode::IoError,
                "Cannot inspect CSV report path '" + csv_path.string() + "': " + ec.message()
            );
        }
        if (exists) {
            return make_error(
                ErrorCode::TargetExists,
                "CSV report path already exists (overwrite disabled): " + csv_path.string()
            );
        }
    }

    const auto parent = csv_path.parent_path();
    if (!parent.empty() && !std::filesystem::exists(parent, ec)) {
        if (!std::filesystem::create_directories(parent, ec) && ec) {
            return make_error(
                ErrorCode::IoError,
                "Failed to create CSV report directory '" + parent.string() + "': " + ec.message()
            );
        }
    }
    ec.clear();

    static std::atomic<std::uint64_t> temp_counter{0};
#ifdef _WIN32
    const auto pid = _getpid();
#else
    const auto pid = getpid();
#endif
    const auto temp_suffix = ".clipforge." + std::to_string(pid) + ".";
    std::filesystem::path temp_path;

    {
        std::ofstream out;
        while (true) {
            const auto seq = temp_counter.fetch_add(1, std::memory_order_relaxed);
            temp_path = csv_path;
            temp_path += temp_suffix + std::to_string(seq) + ".tmp";
            out.open(temp_path, std::ios::binary | std::ios::noreplace);
            if (out) {
                break;
            }
            if (!path_exists_or_is_symlink(temp_path, ec)) {
                return make_error(
                    ErrorCode::IoError,
                    "Failed to open temporary CSV report file: " + temp_path.string()
                );
            }
            out.clear();
        }

        out << "input_path,output_path,succeeded,dry_run,input_duration_sec,output_duration_sec,"
               "input_peak_linear,output_peak_linear,status_message,"
               "pre_normalize_lufs,output_lufs,pre_normalize_dbtp,output_dbtp\n";
        out << std::fixed << std::setprecision(6);

        for (const auto& rec : summary.records) {
            out << escape_csv(rec.input_path.string()) << ','
                << escape_csv(rec.output_path.string()) << ','
                << (rec.succeeded ? "true" : "false") << ','
                << (rec.dry_run ? "true" : "false") << ','
                << rec.input_duration_sec << ','
                << rec.output_duration_sec << ','
                << rec.input_peak_linear << ','
                << rec.output_peak_linear << ','
                << escape_csv(rec.status_message);
            if (const auto& loudness = rec.loudness_normalization) {
                for (double level : {loudness->input_lufs, loudness->output_lufs,
                                     loudness->input_true_peak_dbtp, loudness->output_true_peak_dbtp}) {
                    out << ',';
                    if (std::isfinite(level)) {
                        out << level;
                    }
                }
            } else {
                out << ",,,,";
            }
            out << '\n';
        }

        out.close();
        if (!out) {
            std::error_code rm_ec;
            std::filesystem::remove(temp_path, rm_ec);
            return make_error(
                ErrorCode::IoError,
                "Failed to flush CSV report to disk: " + temp_path.string()
            );
        }
    }

    if (overwrite_existing) {
        // Rename over the destination directly so a failed replacement leaves it intact.
        std::filesystem::rename(temp_path, csv_path, ec);
        if (ec) {
            std::error_code rm_ec;
            std::filesystem::remove(temp_path, rm_ec);
            return make_error(
                ErrorCode::IoError,
                "Failed to finalize CSV report '" + csv_path.string() + "': " + ec.message()
            );
        }
        return {};
    }

    // Atomically create the destination without clobbering an existing file.
    std::filesystem::create_hard_link(temp_path, csv_path, ec);
    std::error_code rm_ec;
    std::filesystem::remove(temp_path, rm_ec);
    if (!ec) {
        return {};
    }
    if (ec == std::errc::file_exists) {
        return make_error(
            ErrorCode::TargetExists,
            "CSV report path already exists (overwrite disabled): " + csv_path.string()
        );
    }

    return make_error(
        ErrorCode::IoError,
        "Failed to finalize CSV report '" + csv_path.string() + "': " + ec.message()
    );
}

} // namespace clipforge::services
