#include "../test_harness.hpp"
#include "clipforge/audio/wav_reader.hpp"
#include "clipforge/services/engine_facade.hpp"

#include <cmath>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <latch>
#include <numbers>
#include <string>
#include <thread>
#include <vector>

namespace clipforge::tests {

namespace {

clipforge::audio::WavFormatInfo mono_fmt() {
    clipforge::audio::WavFormatInfo fmt{};
    fmt.sample_format = clipforge::audio::SampleFormat::Float32;
    fmt.num_channels = 1;
    fmt.sample_rate = 1000;
    fmt.bits_per_sample = 32;
    fmt.block_align = 4;
    fmt.byte_rate = 4000;
    return fmt;
}

void write_test_wav(const std::filesystem::path& path, float level = 0.25f) {
    clipforge::audio::AudioBuffer buf(mono_fmt(), std::vector<float>(100, level));
    auto st = clipforge::audio::WavWriter::write_file(path, buf);
    CF_REQUIRE(st.has_value());
}

clipforge::services::BatchRequest make_request(
    const std::filesystem::path& in_dir,
    const std::filesystem::path& out_dir
) {
    clipforge::services::BatchRequest req{};
    req.input_dir = in_dir;
    req.output_dir = out_dir;
    req.operation = clipforge::services::BatchOperation::Normalize;
    req.normalize_options.target_dbfs = -1.0f;
    req.normalize_options.backend = clipforge::dsp::Backend::Cpp;
    return req;
}

} // namespace

void run_batch_tests() {
    using namespace clipforge;
    using namespace clipforge::services;

    {
        const auto base = std::filesystem::temp_directory_path() / "clipforge_test_batch_voice_denoise";
        auto request = make_request(base / "in", base / "out");
        request.operation = BatchOperation::VoiceDenoise;
#ifdef CLIPFORGE_HAS_RNNOISE
        const auto input_path = request.input_dir / "noise.wav";
        std::error_code ec;
        std::filesystem::remove_all(base, ec);
        std::filesystem::create_directories(request.input_dir, ec);
        write_test_wav(input_path);
        const auto result = EngineFacade::run_batch(request);
        CF_REQUIRE(result.has_value());
        CF_REQUIRE(result->succeeded_count == 1);
        const auto output = audio::WavReader::read_file(request.output_dir / input_path.filename());
        CF_REQUIRE(output.has_value());
        CF_REQUIRE(output->sample_rate() == 1000);
        CF_REQUIRE(output->frame_count() == 100);
        CF_REQUIRE(result->records.front().output_peak_linear < 0.25f);

        const auto overwrite = EngineFacade::voice_denoise_file(input_path, input_path, {}, true);
        CF_REQUIRE(!overwrite && overwrite.error().code == ErrorCode::PathCollision);
        std::filesystem::remove_all(base, ec);
#else
        const auto unavailable = EngineFacade::run_batch(request);
        CF_REQUIRE(!unavailable);
        CF_REQUIRE(unavailable.error().message.find("CLIPFORGE_ENABLE_RNNOISE=ON") != std::string::npos);
#endif
    }

    // 1. Dry-run normalize: counted as success, nothing written
    {
        const auto base = std::filesystem::temp_directory_path() / "clipforge_test_batch_dry";
        std::error_code ec;
        std::filesystem::remove_all(base, ec);
        std::filesystem::create_directories(base / "in", ec);
        write_test_wav(base / "in" / "a.wav");

        auto req = make_request(base / "in", base / "out");
        req.dry_run = true;
        auto res = EngineFacade::run_batch(req);
        CF_REQUIRE(res.has_value());
        CF_REQUIRE(res->total_discovered == 1);
        CF_REQUIRE(res->succeeded_count == 1);
        CF_REQUIRE(res->failed_count == 0);
        CF_REQUIRE(res->skipped_dry_run_count == 1);
        CF_REQUIRE(!std::filesystem::exists(base / "out" / "a.wav", ec));

        std::filesystem::remove_all(base, ec);
    }

    // 2. Real normalize writes output and preserves count
    {
        const auto base = std::filesystem::temp_directory_path() / "clipforge_test_batch_real";
        std::error_code ec;
        std::filesystem::remove_all(base, ec);
        std::filesystem::create_directories(base / "in", ec);
        write_test_wav(base / "in" / "a.wav");
        write_test_wav(base / "in" / "b.wav", 0.1f);

        auto req = make_request(base / "in", base / "out");
        auto res = EngineFacade::run_batch(req);
        CF_REQUIRE(res.has_value());
        CF_REQUIRE(res->total_discovered == 2);
        CF_REQUIRE(res->succeeded_count == 2);
        CF_REQUIRE(std::filesystem::exists(base / "out" / "a.wav", ec));
        CF_REQUIRE(std::filesystem::exists(base / "out" / "b.wav", ec));

        std::filesystem::remove_all(base, ec);
    }

    // 3. Missing input directory
    {
        auto req = make_request(
            std::filesystem::temp_directory_path() / "clipforge_no_such_dir_xyz",
            std::filesystem::temp_directory_path() / "clipforge_test_batch_out");
        auto res = EngineFacade::run_batch(req);
        CF_REQUIRE(!res.has_value());
        CF_REQUIRE(res.error().code == ErrorCode::IoError);
    }

    // 4. Identical input/output directory is a collision
    {
        const auto base = std::filesystem::temp_directory_path() / "clipforge_test_batch_same";
        std::error_code ec;
        std::filesystem::remove_all(base, ec);
        std::filesystem::create_directories(base / "io", ec);
        write_test_wav(base / "io" / "a.wav");

        auto req = make_request(base / "io", base / "io");
        auto res = EngineFacade::run_batch(req);
        CF_REQUIRE(!res.has_value());
        CF_REQUIRE(res.error().code == ErrorCode::PathCollision);

        std::filesystem::remove_all(base, ec);
    }

    // 5. Existing target without overwrite records TargetExists
    {
        const auto base = std::filesystem::temp_directory_path() / "clipforge_test_batch_exist";
        std::error_code ec;
        std::filesystem::remove_all(base, ec);
        std::filesystem::create_directories(base / "in", ec);
        std::filesystem::create_directories(base / "out", ec);
        write_test_wav(base / "in" / "a.wav");
        write_test_wav(base / "out" / "a.wav");

        auto req = make_request(base / "in", base / "out");
        req.overwrite_existing = false;
        auto res = EngineFacade::run_batch(req);
        CF_REQUIRE(res.has_value());
        CF_REQUIRE(res->succeeded_count == 0);
        CF_REQUIRE(res->failed_count == 1);
        CF_REQUIRE(res->records.size() == 1);
        CF_REQUIRE(!res->records[0].succeeded);

        std::filesystem::remove_all(base, ec);
    }

    // 6. CSV report is written with a header row
    {
        const auto base = std::filesystem::temp_directory_path() / "clipforge_test_batch_csv";
        std::error_code ec;
        std::filesystem::remove_all(base, ec);
        std::filesystem::create_directories(base / "in", ec);
        write_test_wav(base / "in" / "a.wav");

        auto req = make_request(base / "in", base / "out");
        req.dry_run = true;
        req.csv_report_path = base / "report.csv";
        auto res = EngineFacade::run_batch(req);
        CF_REQUIRE(res.has_value());
        CF_REQUIRE(std::filesystem::exists(base / "report.csv", ec));

        std::ifstream csv(base / "report.csv");
        std::string header;
        std::getline(csv, header);
        CF_REQUIRE(header.find("input_path") != std::string::npos);
        CF_REQUIRE(header.find("status_message") != std::string::npos);
        std::string row;
        std::getline(csv, row);
        CF_REQUIRE(!row.empty());

        std::filesystem::remove_all(base, ec);
    }

    // 7. Trim operation in dry-run keeps batch green
    {
        const auto base = std::filesystem::temp_directory_path() / "clipforge_test_batch_trim";
        std::error_code ec;
        std::filesystem::remove_all(base, ec);
        std::filesystem::create_directories(base / "in", ec);
        write_test_wav(base / "in" / "a.wav");

        auto req = make_request(base / "in", base / "out");
        req.operation = BatchOperation::Trim;
        req.dry_run = true;
        auto res = EngineFacade::run_batch(req);
        CF_REQUIRE(res.has_value());
        CF_REQUIRE(res->succeeded_count == 1);

        std::filesystem::remove_all(base, ec);
    }

    // 8. A recursive rerun skips its nested output, not similarly named input directories.
    {
        const auto base = std::filesystem::temp_directory_path() / "clipforge_test_batch_recursive";
        const auto source = base / "out-takes" / "a.wav";
        std::error_code ec;
        std::filesystem::remove_all(base, ec);
        std::filesystem::create_directories(source.parent_path(), ec);
        write_test_wav(source);

        auto req = make_request(base, base / "." / "out");
        req.recursive = true;
        req.overwrite_existing = true;
        for (int run = 0; run < 2; ++run) {
            auto res = EngineFacade::run_batch(req);
            CF_REQUIRE(res.has_value());
            CF_REQUIRE(res->total_discovered == 1);
            CF_REQUIRE(res->succeeded_count == 1);
            CF_REQUIRE(res->records.size() == 1);
            CF_REQUIRE(res->records.front().input_path == source);
            CF_REQUIRE(std::filesystem::exists(base / "out" / "out-takes" / "a.wav"));
        }
        CF_REQUIRE(!std::filesystem::exists(base / "out" / "out"));

        std::filesystem::remove_all(base, ec);
    }

    // 9. Report path colliding with an input WAV is rejected before processing (even in dry-run and with overwrite)
    {
        const auto base = std::filesystem::temp_directory_path() / "clipforge_test_batch_report_input_collision";
        std::error_code ec;
        std::filesystem::remove_all(base, ec);
        std::filesystem::create_directories(base / "in", ec);
        const auto input_wav = base / "in" / "a.wav";
        write_test_wav(input_wav, 0.25f);

        auto req = make_request(base / "in", base / "out");
        req.dry_run = true;
        req.overwrite_existing = true;
        req.csv_report_path = base / "in" / "." / "a.wav";
        auto res = EngineFacade::run_batch(req);
        CF_REQUIRE(!res.has_value());
        CF_REQUIRE(res.error().code == ErrorCode::PathCollision);

        const auto decoded = clipforge::audio::WavReader::read_file(input_wav);
        CF_REQUIRE(decoded.has_value());
        CF_REQUIRE(decoded->sample_count() == 100);
        CF_REQUIRE_NEAR(decoded->samples()[0], 0.25f, 1.0e-6);

        // Non-dry-run must also abort before writing any outputs.
        req.dry_run = false;
        auto res_real = EngineFacade::run_batch(req);
        CF_REQUIRE(!res_real.has_value());
        CF_REQUIRE(res_real.error().code == ErrorCode::PathCollision);
        CF_REQUIRE(!std::filesystem::exists(base / "out" / "a.wav", ec));

        std::filesystem::remove_all(base, ec);
    }

    // 10. Report path colliding with a planned output WAV is rejected before processing
    {
        const auto base = std::filesystem::temp_directory_path() / "clipforge_test_batch_report_output_collision";
        std::error_code ec;
        std::filesystem::remove_all(base, ec);
        std::filesystem::create_directories(base / "in", ec);
        write_test_wav(base / "in" / "a.wav", 0.25f);

        auto req = make_request(base / "in", base / "out");
        req.overwrite_existing = true;
        req.csv_report_path = base / "out" / "." / "a.wav";
        auto res = EngineFacade::run_batch(req);
        CF_REQUIRE(!res.has_value());
        CF_REQUIRE(res.error().code == ErrorCode::PathCollision);
        CF_REQUIRE(!std::filesystem::exists(base / "out" / "a.wav", ec));

        std::filesystem::remove_all(base, ec);
    }

    // 11. Report overwrite policy: refuse existing report by default, atomically replace when enabled
    {
        const auto base = std::filesystem::temp_directory_path() / "clipforge_test_batch_report_overwrite";
        std::error_code ec;
        std::filesystem::remove_all(base, ec);
        std::filesystem::create_directories(base / "in", ec);
        write_test_wav(base / "in" / "a.wav", 0.25f);

        const auto report_path = base / "report.csv";
        {
            std::ofstream seed(report_path, std::ios::binary | std::ios::trunc);
            seed << "SENTINEL_CONTENT\n";
        }

        auto req = make_request(base / "in", base / "out");
        req.overwrite_existing = false;
        req.csv_report_path = report_path;
        auto refused = EngineFacade::run_batch(req);
        CF_REQUIRE(!refused.has_value());
        CF_REQUIRE(refused.error().code == ErrorCode::TargetExists);
        CF_REQUIRE(!std::filesystem::exists(base / "out" / "a.wav", ec));

        {
            std::ifstream check(report_path, std::ios::binary);
            const std::string content((std::istreambuf_iterator<char>(check)), {});
            CF_REQUIRE(content == "SENTINEL_CONTENT\n");
        }

        req.overwrite_existing = true;
        auto replaced = EngineFacade::run_batch(req);
        CF_REQUIRE(replaced.has_value());
        CF_REQUIRE(replaced->succeeded_count == 1);
        CF_REQUIRE(std::filesystem::exists(base / "out" / "a.wav", ec));

        {
            std::ifstream check(report_path);
            std::string header;
            std::getline(check, header);
            CF_REQUIRE(header.find("input_path") != std::string::npos);
        }

        // Direct write_batch_csv enforces overwrite policy and cleans up temp files on failure.
        BatchSummary empty_summary{};
        auto direct_refused = EngineFacade::write_batch_csv(report_path, empty_summary);
        CF_REQUIRE(!direct_refused.has_value());
        CF_REQUIRE(direct_refused.error().code == ErrorCode::TargetExists);

        const auto dir_target = base / "report_dir";
        std::filesystem::create_directory(dir_target, ec);
        auto dir_failed = EngineFacade::write_batch_csv(dir_target, empty_summary, true);
        CF_REQUIRE(!dir_failed.has_value());
        CF_REQUIRE(dir_failed.error().code == ErrorCode::IoError);
        CF_REQUIRE(std::filesystem::is_directory(dir_target, ec));

        for (const auto& entry : std::filesystem::directory_iterator(base, ec)) {
            CF_REQUIRE(entry.path().extension() != ".tmp");
        }

        std::filesystem::remove_all(base, ec);
    }

    {
        const auto base = std::filesystem::temp_directory_path() / "clipforge_test_batch_report_race";
        std::error_code ec;
        std::filesystem::remove_all(base, ec);
        CF_REQUIRE(std::filesystem::create_directory(base, ec));
        const auto report_path = base / "report.csv";
        BatchSummary first_summary{};
        first_summary.records.resize(100);
        for (auto& record : first_summary.records) {
            record.status_message = "first";
        }
        auto second_summary = first_summary;
        for (auto& record : second_summary.records) {
            record.status_message = "second";
        }

        std::latch start(2);
        Status first_status;
        Status second_status;
        auto publish = [&](const BatchSummary& summary, Status& status) {
            start.arrive_and_wait();
            status = EngineFacade::write_batch_csv(report_path, summary);
        };
        std::jthread first([&] { publish(first_summary, first_status); });
        std::jthread second([&] { publish(second_summary, second_status); });
        first.join();
        second.join();

        CF_REQUIRE(first_status.has_value() != second_status.has_value());
        const auto& loser = first_status ? second_status : first_status;
        CF_REQUIRE(loser.error().code == ErrorCode::TargetExists);

        std::ifstream csv(report_path);
        std::string row;
        CF_REQUIRE(static_cast<bool>(std::getline(csv, row)));
        CF_REQUIRE(row.starts_with("input_path,"));
        const std::string suffix = first_status ? ",first,,,," : ",second,,,,";
        for (std::size_t i = 0; i < first_summary.records.size(); ++i) {
            CF_REQUIRE(static_cast<bool>(std::getline(csv, row)));
            CF_REQUIRE(row.ends_with(suffix));
        }
        CF_REQUIRE(!std::getline(csv, row));
        csv.close();

        for (const auto& entry : std::filesystem::directory_iterator(base)) {
            CF_REQUIRE(entry.path() == report_path);
        }
        std::filesystem::remove_all(base, ec);
    }

    // Batch trims isolated clicks before applying normalization.
    {
        const auto base = std::filesystem::temp_directory_path() / "clipforge_test_batch_both";
        std::error_code ec;
        std::filesystem::remove_all(base, ec);
        std::filesystem::create_directories(base / "in", ec);
        std::vector<float> samples(400, 0.0f);
        samples[10] = samples[390] = 0.95f;
        for (std::size_t f = 150; f < 250; ++f) {
            samples[f] = f % 2 == 0 ? 0.25f : -0.25f;
        }
        CF_REQUIRE(audio::WavWriter::write_file(base / "in" / "a.wav", {mono_fmt(), samples}).has_value());

        auto req = make_request(base / "in", base / "out");
        req.operation = BatchOperation::NormalizeAndTrim;
        req.trim_options.tail_pad_ms = 0.0;
        auto res = EngineFacade::run_batch(req);
        CF_REQUIRE(res.has_value());
        CF_REQUIRE(res->succeeded_count == 1);
        CF_REQUIRE_NEAR(res->records[0].input_peak_linear, 0.95f, 1e-6);
        CF_REQUIRE_NEAR(res->records[0].output_peak_linear, 0.8912509f, 1e-6);
        CF_REQUIRE(res->records[0].output_duration_sec >= 0.10);
        CF_REQUIRE(res->records[0].output_duration_sec <= 0.12);

        std::filesystem::remove_all(base, ec);
    }

    // Loudness normalization reports levels for the audio after trimming.
    {
        const auto base = std::filesystem::temp_directory_path() / "clipforge_test_batch_loudness";
        std::error_code ec;
        std::filesystem::remove_all(base, ec);
        std::filesystem::create_directories(base / "in", ec);
        auto format = mono_fmt();
        format.sample_rate = 48000;
        format.byte_rate = format.sample_rate * format.block_align;
        std::vector<float> samples(2 * format.sample_rate, 0.0f);
        for (std::size_t f = format.sample_rate / 2; f < format.sample_rate * 3 / 2; ++f) {
            samples[f] = static_cast<float>(0.1 * std::numbers::sqrt2 * std::cos(
                2.0 * std::numbers::pi * 1000.0 * f / format.sample_rate));
        }
        CF_REQUIRE(audio::WavWriter::write_file(base / "in" / "tone.wav", {format, std::move(samples)}).has_value());

        auto req = make_request(base / "in", base / "out");
        req.operation = BatchOperation::NormalizeAndTrim;
        req.trim_options.tail_pad_ms = 0.0;
        req.normalize_options.target_lufs = -16.0;
        req.csv_report_path = base / "report.csv";
        const auto res = EngineFacade::run_batch(req);
        CF_REQUIRE(res.has_value());
        CF_REQUIRE(res->succeeded_count == 1);
        CF_REQUIRE(res->records[0].loudness_normalization.has_value());
        CF_REQUIRE_NEAR(res->records[0].loudness_normalization->input_lufs, -20.0, 0.1);
        CF_REQUIRE_NEAR(res->records[0].loudness_normalization->output_lufs, -16.0, 0.01);
        CF_REQUIRE_NEAR(res->records[0].output_duration_sec, 1.0, 0.001);

        std::ifstream csv(*req.csv_report_path);
        std::string header;
        std::getline(csv, header);
        CF_REQUIRE(header.ends_with("pre_normalize_lufs,output_lufs,pre_normalize_dbtp,output_dbtp"));
        std::string row;
        std::getline(csv, row);
        CF_REQUIRE(row.find(",-16.000000,") != std::string::npos);

        csv.close();
        std::filesystem::remove_all(base, ec);
    }

    {
        const auto base = std::filesystem::temp_directory_path() / "clipforge_test_batch_dehum";
        const auto source = base / "in" / "a.wav";
        std::error_code ec;
        std::filesystem::remove_all(base, ec);
        std::filesystem::create_directories(source.parent_path(), ec);
        write_test_wav(source);

        auto req = make_request(base / "in", base / "out");
        req.operation = BatchOperation::Dehum;
        req.dehum_options.hum_frequency = processing::HumFrequency::Off;
        req.dehum_options.high_pass_hz = 80.0;
        const auto res = EngineFacade::run_batch(req);
        CF_REQUIRE(res.has_value());
        CF_REQUIRE(res->succeeded_count == 1);
        CF_REQUIRE(res->failed_count == 0);
        const auto output = audio::WavReader::read_file(base / "out" / "a.wav");
        CF_REQUIRE(output.has_value());
        CF_REQUIRE(output->frame_count() == 100);
        for (const float value : output->samples()) {
            CF_REQUIRE_NEAR(value, 0.0, 1e-7);
        }
        const auto overwrite = EngineFacade::dehum_file(source, source, req.dehum_options, true);
        CF_REQUIRE(!overwrite.has_value());
        CF_REQUIRE(overwrite.error().code == ErrorCode::PathCollision);

        std::filesystem::remove_all(base, ec);
    }

    {
        const auto base = std::filesystem::temp_directory_path() / "clipforge_test_batch_denoise";
        const auto source = base / "in" / "noise.wav";
        std::error_code ec;
        std::filesystem::remove_all(base, ec);
        std::filesystem::create_directories(source.parent_path(), ec);

        std::vector<float> samples(1000);
        for (std::size_t i = 0; i < samples.size(); ++i) {
            samples[i] = i % 2 == 0 ? 0.2f : -0.2f;
        }
        const audio::AudioBuffer input(mono_fmt(), samples);
        CF_REQUIRE(audio::WavWriter::write_file(source, input).has_value());

        auto request = make_request(base / "in", base / "out");
        request.operation = BatchOperation::Denoise;
        const auto result = EngineFacade::run_batch(request);
        CF_REQUIRE(result.has_value());
        CF_REQUIRE(result->succeeded_count == 1);
        const auto output = audio::WavReader::read_file(base / "out" / source.filename());
        CF_REQUIRE(output.has_value());
        CF_REQUIRE(output->frame_count() == input.frame_count());
        double output_power = 0.0;
        for (std::size_t i = 100; i < 900; ++i) {
            const double value = output->samples()[i];
            output_power += value * value;
        }
        CF_REQUIRE(output_power / 800 < 0.01);

        const auto overwrite = EngineFacade::denoise_file(source, source, request.denoise_options, true);
        CF_REQUIRE(!overwrite && overwrite.error().code == ErrorCode::PathCollision);
        std::filesystem::remove_all(base, ec);
    }
}

} // namespace clipforge::tests
