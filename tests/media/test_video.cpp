#include "../test_harness.hpp"
#include "../../src/media/video_arguments.hpp"

#include <algorithm>
#include <fstream>
#include <initializer_list>
#include <random>

namespace clipforge::tests {
namespace {

namespace fs = std::filesystem;
using namespace media;
using namespace media::detail;

bool has_option(const Arguments& args, const fs::path& flag, const fs::path& value) {
    const auto it = std::ranges::find(args, flag.native());
    return it != args.end() && it + 1 != args.end() && *(it + 1) == value.native();
}

void run_checked(const fs::path& command, std::initializer_list<fs::path> args,
                 const LineCallback& on_line = {}) {
    Arguments native;
    for (const auto& arg : args) native.push_back(arg.native());
    const auto status = run_process(command, native, on_line);
    if (!status) throw TestFailure(status.error().message);
}

struct Fixture {
    fs::path root;

    Fixture() {
        std::random_device random;
        const auto base = fs::temp_directory_path();
        for (int i = 0; i < 16; ++i) {
            auto candidate = base / ("clipforge video " + std::to_string(random()));
            if (fs::create_directory(candidate)) {
                root = std::move(candidate);
                return;
            }
        }
        throw TestFailure("Cannot reserve temporary video test directory.");
    }
    ~Fixture() {
        std::error_code ec;
        fs::remove_all(root, ec);
    }
};

} // namespace

void run_video_argument_tests() {
    const fs::path input = "input & space.mov", output = "output space.mp4";
    const auto standard = video_arguments(input, output, VideoContainer::Mp4, {}, {});
    CF_REQUIRE(standard);
    CF_REQUIRE(has_option(*standard, "-i", input));
    CF_REQUIRE(standard->back() == output.native());
    CF_REQUIRE(has_option(*standard, "-c:v", "libx264"));
    CF_REQUIRE(has_option(*standard, "-crf", "23"));
    CF_REQUIRE(has_option(*standard, "-c:a", "aac"));
    CF_REQUIRE(has_option(*standard, "-movflags", "+faststart"));
    CF_REQUIRE(has_option(*standard, "-progress", "pipe:1"));

    VideoOptions options;
    options.codec = VideoCodec::H265;
    options.quality = VideoQuality::High;
    const auto hevc = video_arguments(input, output, VideoContainer::Mkv, options, {});
    CF_REQUIRE(hevc && has_option(*hevc, "-c:v", "libx265") && has_option(*hevc, "-crf", "23"));
    CF_REQUIRE(has_option(*hevc, "-f", "matroska"));
    CF_REQUIRE(!video_arguments(input, output, VideoContainer::Webm, options, {}));

    options.codec = VideoCodec::Av1;
    options.quality = VideoQuality::Small;
    const auto av1 = video_arguments(input, output, VideoContainer::Webm, options, {});
    CF_REQUIRE(av1 && has_option(*av1, "-c:v", "libaom-av1") && has_option(*av1, "-crf", "39"));
    CF_REQUIRE(has_option(*av1, "-c:a", "libopus"));
    CF_REQUIRE(has_option(*av1, "-b:v", "0"));
    CF_REQUIRE(has_option(*av1, "-f", "webm"));

    options.target_size_mb = 25;
    const auto estimate = video_arguments(input, output, VideoContainer::Mp4, options, 100.0);
    CF_REQUIRE(estimate && has_option(*estimate, "-b:v", "1812k"));
    CF_REQUIRE(std::ranges::find(*estimate, fs::path("-crf").native()) == estimate->end());
    CF_REQUIRE(!video_arguments(input, output, VideoContainer::Mp4, options, {}));
    options.audio = AudioMode::Copy;
    CF_REQUIRE(!video_arguments(input, output, VideoContainer::Mp4, options, 100.0));
    options.target_size_mb.reset();
    options.codec = VideoCodec::Copy;
    const auto remux = video_arguments(input, output, VideoContainer::Mkv, options, {});
    CF_REQUIRE(remux && has_option(*remux, "-c:v", "copy") && has_option(*remux, "-c:a", "copy"));

    CF_REQUIRE(video_container("example.MKV") == VideoContainer::Mkv);
    CF_REQUIRE(progress_seconds("out_time_us=1250000") == 1.25);
    CF_REQUIRE(progress_seconds("out_time_us=0") == 0.0);
    CF_REQUIRE(!progress_seconds("out_time_us=N/A"));
    CF_REQUIRE(!progress_seconds("out_time_us=50garbage"));
    CF_REQUIRE(!progress_seconds("progress=end"));
    CF_REQUIRE(quote_windows_argument(L"") == L"\"\"");
    CF_REQUIRE(quote_windows_argument(L"a b") == L"\"a b\"");
    CF_REQUIRE(quote_windows_argument(LR"(C:\space path\)") == LR"("C:\space path\\")");
    CF_REQUIRE(quote_windows_argument(LR"(a\"b)") == LR"("a\\\"b")");
}

bool run_video_integration_tests() {
#ifdef _WIN32
    const auto ffmpeg = find_program(L"ffmpeg.exe");
    const auto ffprobe = find_program(L"ffprobe.exe");
#else
    const auto ffmpeg = find_program("ffmpeg");
    const auto ffprobe = find_program("ffprobe");
#endif
    if (ffmpeg.empty() || ffprobe.empty()) return false;

    Fixture fixture;
    const auto input_dir = fixture.root / "in";
    fs::create_directories(input_dir / "nested");
    const auto source = input_dir / "nested" / "input & (literal).mp4";
    run_checked(ffmpeg, {"-v", "error", "-nostdin", "-f", "lavfi", "-i", "testsrc2=s=64x48:r=10:d=1",
                         "-f", "lavfi", "-i", "sine=d=1", "-c:v", "mpeg4", "-c:a", "aac", "-shortest", source});
    const auto output = fixture.root / "out" / "remux.mkv";
    VideoOptions options;
    options.ffmpeg_path = ffmpeg;
    options.codec = VideoCodec::Copy;
    options.audio = AudioMode::Copy;
    double progress = 0;
    const auto converted = convert_video(source, output, options, [&](const VideoProgress& update) {
        CF_REQUIRE(update.duration && *update.duration > 0);
        progress = std::max(progress, update.seconds);
    });
    if (!converted) throw TestFailure(converted.error().message);
    CF_REQUIRE(progress > 0);
    bool detected_container = false;
    run_checked(ffprobe, {"-v", "error", "-show_entries", "format=format_name", "-of", "default=nw=1:nk=1", output},
                [&](std::string_view line) { detected_container |= line.starts_with("matroska"); });
    CF_REQUIRE(detected_container);
    const auto exists = convert_video(source, output, options);
    CF_REQUIRE(!exists && exists.error().code == ErrorCode::TargetExists);
    options.overwrite_existing = true;
    CF_REQUIRE(convert_video(source, output, options));
    const auto same = convert_video(source, source, options);
    CF_REQUIRE(!same && same.error().code == ErrorCode::PathCollision);
    const auto incompatible = fixture.root / "out" / "incompatible.webm";
    {
        std::ofstream(incompatible) << "existing destination";
    }
    CF_REQUIRE(!convert_video(source, incompatible, options));
    {
        std::ifstream existing(incompatible);
        std::string line;
        std::getline(existing, line);
        CF_REQUIRE(line == "existing destination");
    }
    for (const auto& entry : fs::directory_iterator(output.parent_path())) {
        CF_REQUIRE(!entry.is_directory());
    }

    VideoBatchRequest batch{input_dir, input_dir / "converted", VideoContainer::Mkv, options, true, true};
    const auto dry = convert_video_batch(batch);
    CF_REQUIRE(dry && dry->size() == 1 && dry->front().status);
    CF_REQUIRE(!fs::exists(batch.output_dir));
    const auto duplicate = source.parent_path() / "input & (literal).mov";
    fs::copy_file(source, duplicate);
    batch.dry_run = false;
    const auto converted_batch = convert_video_batch(batch);
    CF_REQUIRE(converted_batch && converted_batch->size() == 2 && converted_batch->front().status);
    const auto& collision = converted_batch->back().status;
    CF_REQUIRE(!collision && collision.error().code == ErrorCode::PathCollision);
    fs::remove(duplicate);
    batch.dry_run = true;
    const auto again = convert_video_batch(batch);
    CF_REQUIRE(again && again->size() == 1);

    const auto nested = input_dir / "nested" / "nested" / source.filename();
    fs::create_directories(nested.parent_path());
    fs::copy_file(source, nested);
    VideoBatchRequest overlap{source.parent_path(), input_dir, VideoContainer::Mp4, options, true, true};
    const auto collisions = convert_video_batch(overlap);
    CF_REQUIRE(collisions && collisions->size() == 2);
    CF_REQUIRE(std::ranges::any_of(*collisions, [](const VideoBatchItem& item) {
        return !item.status && item.status.error().code == ErrorCode::PathCollision;
    }));
    return true;
}

} // namespace clipforge::tests
