#include "test_harness.hpp"

#include <exception>
#include <iostream>
#include <string_view>

int main(int argc, char* argv[]) {
    const std::string_view filter = (argc > 1) ? std::string_view(argv[1]) : "all";

    try {
        if (filter == "all" || filter == "wav") {
            clipforge::tests::run_wav_io_tests();
            std::cout << "[PASS] WAV I/O & RIFF validation tests\n";
        }
        if (filter == "all" || filter == "processing") {
            clipforge::tests::run_processing_tests();
            std::cout << "[PASS] Audio processing & batch safety tests\n";
        }
        if (filter == "all" || filter == "dsp") {
            clipforge::tests::run_dsp_differential_tests();
            std::cout << "[PASS] DSP C++ vs NASM SSE2 differential tests\n";
        }
        if (filter == "all" || filter == "batch") {
            clipforge::tests::run_batch_tests();
            std::cout << "[PASS] Batch service & safety tests\n";
        }
        if (filter == "all" || filter == "video") {
            clipforge::tests::run_video_argument_tests();
            std::cout << "[PASS] Video argument planning and Windows quoting\n";
        }
        if (filter == "all" || filter == "video-ffmpeg") {
            if (clipforge::tests::run_video_integration_tests()) {
                std::cout << "[PASS] FFmpeg conversion, progress, and guarded output\n";
            } else {
                std::cout << "[SKIP] ffmpeg or ffprobe not found on PATH\n";
                if (filter == "video-ffmpeg") return 77;
            }
        }
        if (filter == "all" || filter == "image-vips") {
            if (clipforge::tests::run_image_integration_tests()) {
                std::cout << "[PASS] libvips formats, resize, metadata, and guarded output\n";
            } else {
                std::cout << "[SKIP] vips not found on PATH\n";
                if (filter == "image-vips") return 77;
            }
        }
    } catch (const std::exception& ex) {
        std::cerr << "[FAIL] " << ex.what() << "\n";
        return 1;
    }

    return 0;
}
