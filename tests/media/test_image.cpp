#include "../test_harness.hpp"
#include "../../src/media/process.hpp"
#include "clipforge/media/image_converter.hpp"

#include <array>
#include <fstream>
#include <initializer_list>
#include <iterator>
#include <random>

namespace clipforge::tests {
namespace {

namespace fs = std::filesystem;
using namespace media;
using namespace media::detail;

std::string vips_output(const fs::path& program, std::initializer_list<fs::path> args) {
    Arguments native;
    for (const auto& arg : args) native.push_back(arg.native());
    std::string output;
    const auto status = run_process(program, native, [&](std::string_view line) {
        output += line;
        output += '\n';
    });
    if (!status) throw TestFailure(status.error().message);
    return output;
}

struct ImageFixture {
    fs::path root;

    ImageFixture() {
        std::random_device random;
        const auto temp = fs::temp_directory_path();
        for (int i = 0; i < 16; ++i) {
            auto dir = temp / ("clipforge image " + std::to_string(random()));
            if (fs::create_directory(dir)) {
                root = std::move(dir);
                return;
            }
        }
        throw TestFailure("Cannot reserve temporary image test directory.");
    }

    ~ImageFixture() {
        std::error_code ec;
        fs::remove_all(root, ec);
    }
};

void check(Status status) {
    if (!status) throw TestFailure(status.error().message);
}

} // namespace

bool run_image_integration_tests() {
#ifdef _WIN32
    const auto vips = find_program(L"vips.exe");
    const fs::path header_name = L"vipsheader.exe";
#else
    const auto vips = find_program("vips");
    const fs::path header_name = "vipsheader";
#endif
    if (vips.empty()) return false;
    const auto header = vips.parent_path() / header_name;
    CF_REQUIRE(fs::is_regular_file(header));

    ImageFixture fixture;
    const auto source = fixture.root / "input" / "nested" / "photo & [literal].png";
    fs::create_directories(source.parent_path());
    vips_output(vips, {"black", source, "120", "80", "--bands=3"});
    const auto out = fixture.root / "out [literal]";
    ImageOptions options;
    options.max_dimension = 60;
    const std::array codecs{
        std::pair{".jpg", "jpegload"}, std::pair{".webp", "webpload"},
        std::pair{".avif", "heifload"}, std::pair{".png", "pngload"}
    };
    for (const auto& [suffix, loader] : codecs) {
        const auto output = out / (std::string("scaled") + suffix);
        if (std::string_view(suffix) != ".png") options.quality = 65;
        else options.quality.reset();
        check(convert_image(source, output, options));
        CF_REQUIRE(vips_output(header, {"-f", "width", output}).ends_with("60\n"));
        CF_REQUIRE(vips_output(header, {"-f", "height", output}).ends_with("40\n"));
        CF_REQUIRE(vips_output(header, {"-f", "vips-loader", output}).ends_with(std::string(loader) + '\n'));
        if (std::string_view(suffix) == ".avif") {
            std::ifstream avif(output, std::ios::binary);
            std::array<char, 12> signature{};
            CF_REQUIRE(avif.read(signature.data(), signature.size()));
            CF_REQUIRE(std::string_view(signature.data() + 4, 8) == "ftypavif");
        }
    }

    const auto original = fixture.root / "original.jpg";
    check(convert_image(source, original));
    std::ifstream jpeg(original, std::ios::binary);
    const std::vector<char> bytes{std::istreambuf_iterator<char>(jpeg), {}};
    CF_REQUIRE(bytes.size() > 2);
    // EXIF Make=Cam, Orientation=6 (90 degrees clockwise).
    constexpr unsigned char exif[]{
        0xff, 0xe1, 0x00, 0x2e, 'E', 'x', 'i', 'f', 0, 0,
        'I', 'I', 42, 0, 8, 0, 0, 0, 2, 0,
        0x0f, 0x01, 2, 0, 4, 0, 0, 0, 'C', 'a', 'm', 0,
        0x12, 0x01, 3, 0, 1, 0, 0, 0, 6, 0, 0, 0,
        0, 0, 0, 0
    };
    const auto tagged = fixture.root / "tagged.jpg[option=literal]";
    {
        std::ofstream file(tagged, std::ios::binary);
        file.write(bytes.data(), 2);
        file.write(reinterpret_cast<const char*>(exif), sizeof(exif));
        file.write(bytes.data() + 2, static_cast<std::streamsize>(bytes.size() - 2));
        CF_REQUIRE(file.good());
    }
    const auto stripped = out / "stripped.jpg";
    const auto kept = out / "kept.jpg";
    options.max_dimension = 200;
    check(convert_image(tagged, stripped, options));
    options.strip_metadata = false;
    check(convert_image(tagged, kept, options));
    CF_REQUIRE(vips_output(header, {"-f", "width", stripped}) == "80\n");
    CF_REQUIRE(vips_output(header, {"-f", "height", stripped}) == "120\n");
    CF_REQUIRE(vips_output(header, {"-a", stripped}).find("exif-ifd0-Make") == std::string::npos);
    CF_REQUIRE(vips_output(header, {"-a", kept}).find("exif-ifd0-Make: Cam") != std::string::npos);

    const auto occupied = convert_image(source, kept);
    CF_REQUIRE(!occupied && occupied.error().code == ErrorCode::TargetExists);
    options.overwrite_existing = true;
    const auto collision = convert_image(source, source, options);
    CF_REQUIRE(!collision && collision.error().code == ErrorCode::PathCollision);
    const auto invalid = fixture.root / "not an image.png";
    std::ofstream(invalid) << "invalid image";
    CF_REQUIRE(!convert_image(invalid, kept, options));
    CF_REQUIRE(vips_output(header, {"-a", kept}).find("exif-ifd0-Make: Cam") != std::string::npos);
    check(convert_image(source, kept, options));
    CF_REQUIRE(vips_output(header, {"-f", "width", kept}) == "120\n");
    for (const auto& entry : fs::directory_iterator(out)) CF_REQUIRE(!entry.is_directory());

    const auto batch_out = fixture.root / "input" / "converted";
    ImageBatchRequest batch{fixture.root / "input", batch_out, ImageFormat::Webp, {}, true, true};
    const auto plan = convert_image_batch(batch);
    CF_REQUIRE(plan && plan->size() == 1 && plan->front().status && !fs::exists(batch_out));
    batch.dry_run = false;
    const auto converted = convert_image_batch(batch);
    CF_REQUIRE(converted && converted->size() == 1 && converted->front().status);
    CF_REQUIRE(fs::is_regular_file(batch_out / "nested" / "photo & [literal].webp"));
    return true;
}

} // namespace clipforge::tests
