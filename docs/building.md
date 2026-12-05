# Building ClipForge 🔧

## 1. Toolchains

| Path | Compiler | CMake | NASM | Output |
|---|---|---|---|---|
| 🅰️ VSCode quick (g++) | `C:\msys64\ucrt64\bin\g++.exe` 13+ | ❌ not needed | ❌ ASM off | `build/vscode/*.exe` |
| 🅱️ Full (MSVC) | VS 2022 19.38+ | 3.25+ | 2.16+ optional | `build/release/*`, `build/debug/*` |

> The C++ DSP backend is always available. NASM only unlocks the ASM fast path; absence falls back cleanly to C++ (`CLIPFORGE_HAS_NASM_X64=0`).

## 2. Option A — VSCode + g++ (no CMake) ✅

Prerequisites: [MSYS2 UCRT64](https://www.msys2.org/) with `mingw-w64-ucrt-x86_64-gcc` (tested: GCC 16.1).

```powershell
# Build + test from VSCode:
#   Ctrl+Shift+B            -> build: tests (g++)
#   Terminal > Run Task     -> test: run all
```

Manual equivalent:

```powershell
New-Item -ItemType Directory -Force build/vscode | Out-Null
C:\msys64\ucrt64\bin\g++.exe -std=c++23 -DCLIPFORGE_HAS_NASM_X64=0 -Iinclude -Ithird_party/libebur128 `
  third_party/libebur128/ebur128.c `
  src/dsp/cpp/kernels_cpp.cpp src/dsp/dispatch.cpp `
  src/audio/wav_reader.cpp src/audio/wav_writer.cpp `
  src/media/image_converter.cpp src/media/process.cpp src/media/video_converter.cpp `
  src/processing/analyzer.cpp src/processing/dehum_filter.cpp src/processing/loudness.cpp src/processing/normalizer.cpp src/processing/silence_trimmer.cpp `
  src/processing/spectral_denoiser.cpp src/services/engine_facade.cpp `
  tests/test_main.cpp tests/audio/test_wav_io.cpp tests/processing/test_processing.cpp tests/dsp/test_dsp_differential.cpp tests/services/test_batch.cpp `
  tests/media/test_image.cpp tests/media/test_video.cpp `
  -o build/vscode/clipforge-tests.exe
.\build\vscode\clipforge-tests.exe all
```

IntelliSense is preconfigured in `.vscode/c_cpp_properties.json` (C++23, UCRT64).

The video CLI does not require FFmpeg headers or libraries at build time.
Install both executables on `PATH` to run the `clipforge.video_ffmpeg`
integration test; it is skipped when either tool is missing.

The image CLI likewise has no compile-time dependency on libvips. Use a
libvips CLI installation with JPEG, WebP, AVIF, and PNG support to run
`clipforge.image_vips`. It is skipped when `vips` is missing from `PATH`.

## 3. Option B — CMake (MSVC + optional NASM) 🏢

```powershell
# One-time MSYS2 packages (UCRT64 shell):
pacman -S mingw-w64-ucrt-x86_64-cmake mingw-w64-ucrt-x86_64-ninja mingw-w64-ucrt-x86_64-nasm

# Open "x64 Native Tools Command Prompt for VS 2022":
cmake --preset windows-x64-release
cmake --build --preset windows-x64-release
ctest --preset windows-x64-release --output-on-failure
.\build\release\clipforge-bench.exe --csv benchmark_results.csv
```

### Optional RNNoise Voice Denoising

RNNoise is disabled by default. Enable it at CMake configure time, for example
on Windows with the same MSVC and NASM preset:

```powershell
cmake --preset windows-x64-release -DCLIPFORGE_ENABLE_RNNOISE=ON
cmake --build --preset windows-x64-release
ctest --preset windows-x64-release --output-on-failure
```

The opt-in build requires a C compiler and downloads checksum-pinned RNNoise
v0.2 source, its matching Xiph model archive (`0b50c45`), and libsamplerate
0.2.2 for band-limited sample-rate conversion. The dependencies are linked
statically; there are no runtime downloads. The direct g++ tasks and the
default CMake build need neither dependency and report that the operation
is unavailable. See [LICENSE](../LICENSE) for the third-party notices.

### Qt 6 Quick

The native UI requires Qt 6.8 with Quick, Quick Controls, SVG, Concurrent and Test modules. Windows CI installs `win64_msvc2022_64` and `qtshadertools`; the `build-test-qt` job (release commits/tags, or dispatch with `run_qt=true`) builds `clipforge-ui`, runs `qmllint` and offscreen `CTest` (`clipforge.qt_bridge`, `clipforge.qt_smoke`), packages with `windeployqt` plus the official `vc_redist`, and uploads the ZIP artifact.

#### Local Linux development

With GCC 12 and CMake installed, the following was verified on Ubuntu with Qt 6.8.3. The UI remains optional; core-only builds do not need Qt.

```sh
python3 -m pip install --user 'aqtinstall==3.3.0'
python3 -m aqt install-qt linux desktop 6.8.3 linux_gcc_64 -O "$HOME/.local/Qt" -m qtshadertools
CXX=g++-12 cmake -S . -B build-qt -DCLIPFORGE_BUILD_QT_UI=ON -DCLIPFORGE_BUILD_BENCH=OFF -DCMAKE_PREFIX_PATH="$HOME/.local/Qt/6.8.3/gcc_64"
cmake --build build-qt -j4
./build-qt/clipforge-ui
```

Run the native tests without a display and lint the QML:

```sh
QT_QPA_PLATFORM=offscreen QT_QUICK_BACKEND=software ctest --test-dir build-qt --output-on-failure
"$HOME/.local/Qt/6.8.3/gcc_64/bin/qmllint" apps/qt/qml/Theme.qml apps/qt/qml/Main.qml --unqualified disable
```

### CMake options

| Option | Default | Meaning |
|---|---|---|
| `CLIPFORGE_ENABLE_ASM` | `ON` | Enable NASM SSE2 when `nasm` + Win64 is detected |
| `CLIPFORGE_BUILD_CLI` | `ON` | Build `clipforge-cli` |
| `CLIPFORGE_BUILD_TESTS` | `ON` | Build `clipforge-tests` + CTest entries |
| `CLIPFORGE_BUILD_BENCH` | `ON` | Build `clipforge-bench` |
| `CLIPFORGE_BUILD_QT_UI` | `OFF` | Build Qt 6 Quick batch UI (slice 1) |

## 4. Troubleshooting 🩹

| Symptom | Fix |
|---|---|
| `cmake: command not found` | Install CMake (MSYS2 package above or `winget install Kitware.CMake`) and reopen the terminal |
| `NASM not found; falling back to C++` | Expected without NASM — ASM backend reports `NO`, everything else works |
| `MSVC ... does not support /std:c++23` | Update to VS 2022 17.8+ and use the x64 Native Tools prompt |
| `PathCollision` on first run | You pointed `--output` at the input file or into the input dir — pick a distinct `--output-dir` |
| PowerShell shows mojibake for emoji | Cosmetic console-font issue — output files (WAV/CSV) are unaffected; use Windows Terminal + UTF-8 (`chcp 65001`) |
