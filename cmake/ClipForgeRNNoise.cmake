include(FetchContent)

function(clipforge_add_voice_denoise target)
    FetchContent_Declare(clipforge_rnnoise_source
        URL https://codeload.github.com/xiph/rnnoise/tar.gz/904a876dce1f9ab8860c0a5000ed151f9f6eef58
        URL_HASH SHA256=975488a6b6ed404b176f9e7a72b418470e50b1e7596f875eb7799f5b785e3ebf
        DOWNLOAD_EXTRACT_TIMESTAMP FALSE
    )
    FetchContent_Declare(clipforge_rnnoise_model
        URL https://media.xiph.org/rnnoise/models/rnnoise_data-0b50c45.tar.gz
        URL_HASH SHA256=4ac81c5c0884ec4bd5907026aaae16209b7b76cd9d7f71af582094a2f98f4b43
        DOWNLOAD_EXTRACT_TIMESTAMP FALSE
    )
    FetchContent_Declare(clipforge_samplerate
        URL https://codeload.github.com/libsndfile/libsamplerate/tar.gz/refs/tags/0.2.2
        URL_HASH SHA256=16e881487f184250deb4fcb60432d7556ab12cb58caea71ef23960aec6c0405a
        DOWNLOAD_EXTRACT_TIMESTAMP FALSE
    )
    set(CMAKE_POLICY_DEFAULT_CMP0077 NEW)
    set(BUILD_TESTING OFF)
    set(BUILD_SHARED_LIBS OFF)
    set(LIBSAMPLERATE_EXAMPLES OFF)
    set(LIBSAMPLERATE_INSTALL OFF)
    FetchContent_MakeAvailable(clipforge_rnnoise_source clipforge_rnnoise_model clipforge_samplerate)

    set(rnnoise_src "${clipforge_rnnoise_source_SOURCE_DIR}/src")
    set(rnnoise_model "${clipforge_rnnoise_model_SOURCE_DIR}/src")
    add_library(clipforge_rnnoise STATIC
        "${rnnoise_src}/denoise.c"
        "${rnnoise_src}/rnn.c"
        "${rnnoise_src}/pitch.c"
        "${rnnoise_src}/kiss_fft.c"
        "${rnnoise_src}/celt_lpc.c"
        "${rnnoise_src}/nnet.c"
        "${rnnoise_src}/nnet_default.c"
        "${rnnoise_src}/parse_lpcnet_weights.c"
        "${rnnoise_src}/rnnoise_tables.c"
        "${rnnoise_model}/rnnoise_data.c"
    )
    set_target_properties(clipforge_rnnoise PROPERTIES C_STANDARD 17 C_STANDARD_REQUIRED TRUE)
    target_include_directories(clipforge_rnnoise
        PUBLIC "${clipforge_rnnoise_source_SOURCE_DIR}/include"
        PRIVATE "${rnnoise_src}" "${rnnoise_model}" "${CMAKE_CURRENT_FUNCTION_LIST_DIR}"
    )
    if(MSVC AND CMAKE_C_COMPILER_ARCHITECTURE_ID MATCHES "^[xX]64$")
        target_compile_definitions(clipforge_rnnoise PRIVATE OPUS_X86_MAY_HAVE_SSE2)
    endif()
    if(UNIX)
        target_link_libraries(clipforge_rnnoise PRIVATE m)
    endif()

    target_sources(${target} PRIVATE src/processing/voice_denoiser.cpp)
    target_compile_definitions(${target} PUBLIC CLIPFORGE_HAS_RNNOISE=1)
    target_link_libraries(${target} PRIVATE clipforge_rnnoise SampleRate::samplerate)
endfunction()
