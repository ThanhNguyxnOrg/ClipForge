<div align="center">

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="assets/clipforge-logo.svg">
  <img src="assets/clipforge-logo-light.svg" width="128" alt="ClipForge logo">
</picture>

# ClipForge

### Your audio. Your machine. A clearer workflow.

Offline audio inspection and batch processing, with a native Qt desktop workspace and a C++23 command-line toolkit.

[![Build](https://github.com/ThanhNguyxnOrg/ClipForge/actions/workflows/ci.yml/badge.svg)](https://github.com/ThanhNguyxnOrg/ClipForge/actions/workflows/ci.yml)
![C++23](https://img.shields.io/badge/C%2B%2B-23-4B6584)
![Qt 6.8](https://img.shields.io/badge/Qt-6.8-6A865A)
[![MIT License](https://img.shields.io/badge/License-MIT-8A785C)](LICENSE)

Normalize levels and trim silence across interviews, podcasts and voice recordings. Audio stays on your computer.

[Desktop demo](#native-desktop-workspace) · [Download](https://github.com/ThanhNguyxnOrg/ClipForge/releases) · [Build](docs/building.md) · [CLI reference](#-cli-reference) · [Contribute](CONTRIBUTING.md)

</div>

---

## 📋 Table of Contents

- [Native desktop workspace](#native-desktop-workspace)
- [🎯 Why ClipForge?](#-why-clipforge)
- [✨ Features](#-features)
- [🚀 Quick Start](#-quick-start)
- [💻 CLI Reference](#-cli-reference)
- [🧪 Testing](#-testing)
- [⚡ Benchmarks](#-benchmarks)
- [🏗️ Architecture](#️-architecture)
- [📚 Documentation](#-documentation)
- [🗺️ Roadmap](#️-roadmap)
- [🤝 Contributing](#-contributing)
- [🔒 Security](#-security)
- [📄 License](#-license)

---

## Native desktop workspace

![ClipForge native Qt workspace with a completed batch and selected recording](docs/media/workspace.png)

The redesigned workspace puts folder setup, processing choices and a selectable file queue in one place. A persistent action bar keeps progress and Cancel within reach, including at the compact 760 × 520 window size.

### See it in action

[![Short walkthrough of configuring folders, processing WAVs and inspecting the queue](docs/media/workspace-demo.gif)](docs/media/clipforge-walkthrough.mp4)

[Watch the compressed MP4 walkthrough](docs/media/clipforge-walkthrough.mp4)

1. Choose an input folder and a separate output folder; include subfolders when needed.
2. Select **Normalize levels**, **Trim silence**, or **Normalize + trim**. Scroll the setup pane for **Dry run**, which previews without writing files.
3. Run the batch, then select a queue row with the mouse or arrow keys to inspect its path or error. Hover a row for the full path.

Cancellation stops between files, not in the middle of writing one. Completed outputs are kept. A stopped batch has no final per-file summary, so check the output folder before running it again; the workspace marks these results **Stopped** rather than claiming no files were written.

The desktop workspace currently exposes peak normalization and silence trimming. Denoising, hum removal and advanced loudness options remain available through the CLI.

<details>
<summary>Empty workspace</summary>

![ClipForge empty workspace with guided folder setup](docs/media/workspace-empty.png)

</details>

*Development preview captured from the real Qt 6.8.3 app on Linux using generated WAV fixtures. Native fonts and folder dialogs vary by platform; released Windows packages may show the previous UI until this redesign ships.*

---

## 🎯 Why ClipForge?

| 😩 Problem | ✨ ClipForge Solution |
|---|---|
| 🎤 Ten recordings, ten different loudness levels | 🎚️ `normalize --target-dbfs -1.0` — uniform peak, every file |
| 😴 Dead air at the start/end of every take | ✂️ `trim --threshold-dbfs -45` — noise-aware silence trimming |
| 🔥 Clipping goes unnoticed until publishing | 🔍 `analyze` — peak, RMS, clipped-sample count, silence map |
| ☁️ Voice data must not leave the machine | 🔒 Fully offline batch processing with CSV audit reports 📊 |
| 🐌 DSP hot loops need to be fast | ⚡ Dual **C++23 ↔ NASM SSE2** backends, `--backend auto\|cpp\|asm` |

---

## ✨ Features

### 🎵 Strict RIFF/WAVE Parser & Safe Writer 🛡️
- ✅ **PCM Signed 16-bit** 🟦, **PCM Signed 24-bit** 🟨, **IEEE Float 32-bit** 🟥 — mono & stereo
- 🧩 Tolerates real-world chunks (`JUNK`, `LIST`, `bext`, `data`-before-`fmt `), odd-size padding bytes
- 🧬 Supports standard `WAVE_FORMAT_EXTENSIBLE` GUIDs
- 🚫 Rejects truncated files, inconsistent `blockAlign`/`byteRate`, and non-finite (`NaN`/`Infinity`) samples
- 💾 Writes use a **temp file + atomic rename**: if replacement fails, the previous WAV stays in place. Source-overwrite guard (`PathCollision`), no-overwrite-by-default (`TargetExists`).

### 🔍 Audio Analysis 📊
`clipforge-cli analyze input.wav`
- ⏱️ Duration, 🔢 sample rate, 🔊 channels, 💽 format & bit depth
- 📈 Peak (linear + dBFS), 📉 RMS (dBFS), 🚨 clipped-sample count
- Integrated loudness (LUFS) and four-times-oversampled true peak (dBTP) for mono and stereo WAVs
- 🤫 Leading / trailing silence in seconds (frame-accurate)

### 🎚️ Peak and Loudness Normalization
`normalize --target-dbfs -1.0`
- Peak mode remains the default: it adjusts the highest sample toward the target dBFS.
- Use `--loudness` for the default −16 LUFS target, or `--target-lufs` for a custom target (for example −14 for music or −23 for EBU R128).
- Loudness mode measures ITU-R BS.1770 integrated loudness (K-weighting and absolute/relative gating), then applies a look-ahead true-peak limiter at −1 dBTP by default. Set `--true-peak-dbtp` to change the ceiling.
- Both modes cap positive gain at +20 dB by default; override with `--max-gain-db`. The cap or limiter can leave the output below the requested target.
- LUFS is reported as `-inf` for inputs below the loudness gate, shorter than 400 ms, or below 8 kHz. Loudness mode does not boost these inputs, but still limits peaks.

### ✂️ Adaptive Silence Trimming
`trim --threshold-dbfs -45 --head-ms 0 --tail-ms 100`
- Measures channel-combined RMS in 10 ms windows. A 125 Hz high-pass removes DC and reduces hum for detection only; retained audio is not filtered.
- Activity starts above the higher of `--threshold-dbfs` and the 20th-percentile RMS plus 6 dB, and ends 3 dB below that threshold. Activity must last about 40 ms so isolated clicks do not set trim boundaries.
- Head and tail padding apply after detection. `--min-audio-ms` can raise the minimum sustained duration for `trim`.
- Use `--legacy-peak` on `trim` or `batch` for the original sample-peak behavior, including exact boundaries and the original minimum-span check. This is useful for very short clips, low-frequency material, or steady signals with no quiet interval to estimate the noise floor.
- 🍼 All-silent input yields a 1-frame silent buffer — downstream writers never see a 0-byte chunk

### Hum and Rumble Removal

`dehum input.wav --output filtered.wav` detects sustained 50 or 60 Hz mains hum
and applies narrow notches at the fundamental and its next three harmonics.
If the recording is too short (under half a second) or there is no clear match,
auto mode leaves hum filtering off. Use `--hum 50` or `--hum 60` to select
the frequency explicitly, and `--harmonics 1-8` to set the number of notches,
including the fundamental. Harmonics at or above Nyquist are skipped.

For rumble or DC offset, add `--high-pass-hz 80`. The second-order Butterworth
high-pass is off by default; try 60–100 Hz, noting that it also attenuates
wanted bass below the cutoff. Use `--hum off` for high-pass filtering alone.
Neither filter changes the recording length or channel count.

### Spectral Noise Reduction

`denoise input.wav --output cleaned.wav --strength 0.7` reduces steady noise
such as room hiss or a fan. It estimates the noise spectrum from the quietest
20% of overlapping Hann windows in each channel, then attenuates bins near the
noise floor. Smoothing across time and frequency reduces isolated tonal artifacts
(often called musical noise).

`--strength` ranges from 0 (bypass) to 1 (default, up to 18 dB of per-bin
attenuation). Start lower if the recording has no quiet gaps: wanted sound can
be mistaken for noise, and a fixed profile does not track changing noise.
The sample rate, channel count, and frame count are preserved. Clips shorter
than approximately 50 ms pass through without filtering.

### 📦 Safe Batch Processing 🏭
`batch <input_dir> --operation normalize|trim|both|dehum|denoise|voice-denoise --output-dir <out> --report summary.csv`
- `--operation dehum` accepts the same filter options as the single-file command. Auto detection runs independently for each WAV.
- `--operation denoise` accepts `--strength` and estimates the noise profile separately for each WAV.
- 📁 `--recursive` preserves the input tree and skips the output directory if it is inside the input tree
- 👀 `--dry-run` for safe previews
- 🚧 Collision detection (input == output, duplicate targets, existing files)
- 📊 Machine-readable **CSV** report + progress callback + cooperative cancel token (surfaced in the Qt slice-1 app 🖥️)
- Loudness-mode batch reports append LUFS and dBTP before normalization (after trim when enabled) and after limiting; unavailable values are blank.

### Video Compression and Conversion

Install FFmpeg and FFprobe separately and put them on `PATH`, or use
`--ffmpeg <path>` to select the executable. ClipForge looks for FFprobe beside
that executable first, then on `PATH`.

```text
clipforge-cli video input.mov --output compressed.mp4 --quality balanced
clipforge-cli video input.mp4 --output web.webm --codec av1 --quality small
clipforge-cli video input.mp4 --output same-streams.mkv --codec copy --audio copy
clipforge-cli video input.mov --output compact.mp4 --target-size-mb 25
clipforge-cli video-batch ./videos --output-dir ./converted --container mkv --recursive --dry-run
```

MP4 and MKV support H.264, H.265 and AV1 encoding; WebM requires AV1 encoding
or compatible streams in copy mode. The command maps the first video stream
(excluding attached pictures) and the first audio stream, if present. By default
it encodes audio as AAC at 128 kb/s (MP4/MKV) or Opus at 96 kb/s (WebM).
`--audio copy` keeps the selected audio stream unchanged if the destination
container accepts it.

| Video codec | FFmpeg encoder | High / Balanced / Small CRF |
|---|---|---|
| H.264 (default) | `libx264` | 18 / 23 / 28 |
| H.265 | `libx265` | 23 / 28 / 33 |
| AV1 | `libaom-av1` | 29 / 34 / 39 |

`--target-size-mb` is a single-pass bitrate estimate in decimal MB, **not a
size ceiling**. It reserves the default audio bitrate and 3% container
overhead; encoders and short clips can deviate from the estimate. It requires
a known duration and cannot be combined with stream copy or `--quality`.
Encoding uses 8-bit 4:2:0 and does not tone-map HDR; use stream copy to
preserve source pixel format when the output container supports the stream.

Single-file conversions print progress during encoding. Batch conversion
preserves relative directories with `--recursive`; omit `--dry-run` to write
outputs. Both commands stage output on the destination filesystem and publish
it only after successful encoding. Overwriting requires `--overwrite`, and
the source is always protected. On POSIX the no-overwrite publication requires
a filesystem that supports hard links.

**Licensing:** ClipForge launches FFmpeg and FFprobe as separate processes,
does not link their libraries, and does not distribute either binary. FFmpeg
builds may be LGPL or GPL depending on their configuration; builds enabling
`libx264` or `libx265` include GPL encoders. The installed build must provide
the selected encoder. If bundling is considered later, prefer an LGPL FFmpeg
configuration with compatible encoders (e.g. libaom or SVT-AV1 for AV1, and
libvpx for VP9), and check distribution and patent obligations separately.

### Image Compression and Conversion

Install the [libvips CLI](https://www.libvips.org/) (`libvips-tools` on
Ubuntu) and put `vips` on `PATH`. Your installation must include the
optional codecs you want, notably libheif with an AV1 encoder for AVIF.

```text
clipforge-cli image photo.png --output photo.webp --quality 78 --max-dimension 1600
clipforge-cli image photo.jpeg --output photo.avif --strip-metadata
clipforge-cli image-batch ./photos --output-dir ./web --format jpeg --recursive --dry-run
```

JPEG (progressive) and WebP default to quality 80; AVIF defaults to 55.
PNG uses lossless compression and does not accept `--quality`. Conversion
honors EXIF orientation. `--max-dimension` preserves the aspect ratio and never
upscales. The default is to strip metadata, including GPS/EXIF and embedded
color profiles; use `--keep-metadata` to retain what the destination encoder
supports. This is a still-image pipeline; only the first page/frame is used
for multi-page or animated sources. Converting to JPEG discards transparency.

Batch defaults to WebP. As with video, `--recursive` preserves the input tree,
`--dry-run` lists output plans without writing, and `--overwrite` is required
to replace an existing destination. Images use the same guarded, atomic
publication as video.

**Licensing:** libvips is LGPL-2.1-or-later. ClipForge runs the separately
installed CLI as a subprocess; it does not link or distribute libvips or its
codecs. Optional codec dependencies have their own licenses and distribution
terms (for example, libheif is LGPL-3.0-or-later).

### ⚡ Dual DSP Backend: C++23 ↔ NASM SSE2 🥊
| Kernel | C++23 reference | NASM Win64 SSE2 |
|---|---|---|
| `cf_peak_abs_f32` | `src/dsp/cpp/kernels_cpp.cpp` | `movups` / `maxps` + horizontal reduction |
| `cf_count_clipped_f32` | portable loop | `cmpnltps` / `psubd`, 0x3FFFFFFF-vector chunking (no uint32 overflow) |
| `cf_apply_gain_clamp_f32` | `clamp` | `mulps` / `maxps` / `minps` |
- 🔀 `resolve_backend(Auto)` → ASM when compiled in, otherwise C++
- 📏 Alignment-free (`movups`), 1–3 sample scalar tails, nullptr-safe 🛡️

---

## 🚀 Quick Start

### ✅ Prerequisites
| Tool | Version | Notes |
|---|---|---|
| 🪟 Windows | 10 / 11 x64 | Primary target |
| 🧰 MSVC | VS 2022 19.38+ | C++23 (`/std:c++latest`) + Ninja — full build |
| 🔧 CMake | 3.25+ | Presets in `CMakePresets.json` |
| 🐝 NASM | 2.16+ | Optional — auto-fallback to C++ backend |
| 🐧 g++ | 13+ (tested 16.1 MSYS2) | VSCode quick build, no CMake needed |

### 🅰️ Option A — VSCode + g++ (fastest, no CMake)
This repo ships ready-to-use VSCode tasks (`.vscode/tasks.json`):

```powershell
# Open D:\Code\clipforge in VSCode, then:
Ctrl+Shift+B          # 👷 build: tests (g++) — default task
# or: Terminal > Run Task > test: run all 🧪
```

Artifacts land in `build/vscode/`:
- 🎯 `clipforge-tests.exe`
- 💻 `clipforge-cli.exe`
- 📈 `clipforge-bench.exe`

### 🅱️ Option B — Full CMake build (MSVC + NASM)
```powershell
# One-time MSYS2 install (UCRT64):
C:\msys64\usr\bin\pacman.exe -S mingw-w64-ucrt-x86_64-cmake mingw-w64-ucrt-x86_64-ninja mingw-w64-ucrt-x86_64-nasm

# Open "x64 Native Tools Command Prompt for VS 2022", then:
cmake --preset windows-x64-release        # ⚙️ configure
cmake --build --preset windows-x64-release   # 🔨 build core + CLI + tests + bench
ctest --preset windows-x64-release        # 🧪 run all tests
.\build\release\clipforge-bench.exe --csv benchmark_results.csv  # ⚡ benchmark
```

---

## 💻 CLI Reference

> ⚠️ `clipforge-cli.exe` is a command-line tool: **open a terminal first** (Win+R → `powershell`, then `cd` to the folder with the `.exe`), paste a command below, and press Enter. Double-clicking it just flashes a window that closes immediately — that is normal, not a bug. Want a window you can click? Use the Qt app instead ([Qt Desktop App](#-qt-desktop-app-slice-1)).

```powershell
# 🔍 Inspect a single file
clipforge-cli.exe analyze input.wav [--backend auto|cpp|asm]

# 🎚️ Normalize to -1.0 dBFS peak
clipforge-cli.exe normalize input.wav --target-dbfs -1.0 --output output.wav [--backend auto|cpp|asm]

# Normalize spoken audio to -16 LUFS with a -1 dBTP ceiling
clipforge-cli.exe normalize input.wav --loudness --true-peak-dbtp -1 --output output.wav

# Normalize a batch to -14 LUFS and limit boosts to 15 dB
clipforge-cli.exe batch "D:\Recordings" --operation normalize --target-lufs -14 --max-gain-db 15 --output-dir "D:\Processed"

# ✂️ Trim with a minimum activity threshold of -45 dBFS and 100 ms tail padding
clipforge-cli.exe trim input.wav --threshold-dbfs -45 --tail-ms 100 --head-ms 0 --min-audio-ms 0 --output trimmed.wav

# Remove 50 Hz hum and low-frequency rumble
clipforge-cli.exe dehum input.wav --hum 50 --high-pass-hz 80 --output filtered.wav

# Detect mains hum separately in every WAV
clipforge-cli.exe batch "D:\Recordings" --operation dehum --output-dir "D:\Filtered"

# Reduce steady background noise
clipforge-cli.exe denoise input.wav --output cleaned.wav --strength 0.7
clipforge-cli.exe batch "D:\Recordings" --operation denoise --output-dir "D:\Cleaned" --strength 0.7

# 🏭 Batch a directory (preview first 👀)
clipforge-cli.exe batch "D:\Recordings" --operation normalize --target-dbfs -1.0 --output-dir "D:\Processed" --report summary.csv --dry-run

# 🏭 Real batch: normalize + trim, recursive
clipforge-cli.exe batch "D:\Recordings" --operation both --target-dbfs -1.0 --threshold-dbfs -45 --output-dir "D:\Processed" --report summary.csv --recursive
```

### Optional RNNoise Voice Denoising

Use `voice-denoise` for speech recordings with background noise such as fans
or room noise. This mode is trained for speech, not music. Build with
`-DCLIPFORGE_ENABLE_RNNOISE=ON` to enable it (see [Building](docs/building.md)).

```powershell
clipforge-cli.exe voice-denoise input.wav --output cleaned.wav --mix 0.75
clipforge-cli.exe batch "D:\Recordings" --operation voice-denoise --output-dir "D:\Cleaned" --mix 0.75
```

`--mix` blends the original and cleaned audio: 0 bypasses processing and 1
(the default) outputs only the cleaned audio. RNNoise works on 10 ms frames
at 48 kHz, with a separate model state per channel. Other rates from 188 Hz
up are resampled for processing and restored on output. The original sample
rate, channel count, and frame count are preserved. At rates above 48 kHz the
wet path does not preserve content above 24 kHz.

### 🚦 Exit Codes
| Code | Meaning |
|---|---|
| `0` | ✅ Success |
| `2` | ⚠️ Usage error (unknown command, missing/invalid flag) |
| `3` | ❌ Processing error (`IoError`, `PathCollision`, `InvalidParameter`, …) |
| `4` | ⚠️ Batch completed with partial failures (see per-row CSV status) |

### 📊 Example Session (including legacy peak trim)
```text
$ clipforge-cli.exe analyze a_sine.wav --backend cpp
File:               a_sine.wav
Format:             PCM Signed 16-bit 💽
Channels:           2 🔊  Sample Rate: 48000 Hz
Duration:           1.0000 s ⏱️
Peak Linear:        0.2500  Peak Level: -12.04 dBFS 📈
RMS Level:          -15.05 dBFS 📉  Clipped Samples: 0 ✅
DSP Backend Used:   cpp ⚙️

$ clipforge-cli.exe normalize a_sine.wav --target-dbfs -1.0 --output a_norm.wav
Normalized 'a_sine.wav' -> 'a_norm.wav' 🎚️
  Input Peak:  0.2500 → Output Peak: 0.8913 (-1.00 dBFS) 🎯
  Applied Gain: 11.04 dB 📢

$ clipforge-cli.exe trim c_sil.wav --legacy-peak --threshold-dbfs -45 --tail-ms 100 --output c_trim.wav
Trimmed 'c_sil.wav' -> 'c_trim.wav' ✂️
  Original: 8000 → Trimmed: 4799 frames
  Removed Lead: 2001 | Trail: 1200 🧹
```

---

## 🧪 Testing

```powershell
# VSCode task (g++):
.\build\vscode\clipforge-tests.exe all

# CMake + CTest (MSVC):
ctest --preset windows-x64-release --output-on-failure
```

| Suite | File | Coverage |
|---|---|---|
| 🎵 `wav` | `tests/audio/test_wav_io.cpp` | PCM16/24/Float32 round-trip (mono+stereo), odd-size `JUNK` + `data`-before-`fmt `, `NaN`/`Inf` rejection, truncation rejection, duplicate-chunk + inconsistent-metadata + unsupported-format adversarial cases, valid/rejected `WAVE_FORMAT_EXTENSIBLE` |
| 🏭 `processing` | `tests/processing/test_processing.cpp` | Silent-norm safety, −6.02 dBFS → 0.5 linear, adaptive trim with noise, hum, and clicks, frame-exact legacy trim (no-pad / tail-pad / head-pad), all-silent → 1 frame, min-duration filtering, Analyzer peak/RMS/clip/silence + empty report, invalid-parameter and `NaN` rejection, source-overwrite `PathCollision` |
| 🥊 `dsp` | `tests/dsp/test_dsp_differential.cpp` | 20 sizes (0 → 65537) × 4 misalignments × 6 thresholds, bit-exact `float` equality, canary guards, nullptr safety |
| 📦 `batch` | `tests/services/test_batch.cpp` | Dry-run counting without writes, real multi-file writes, missing input dir, input==output collision, existing-target refusal, CSV report content, trim operation |

**Last verified:** 2026-10-16 — Windows x64, g++ 16.1 (MSYS2 UCRT64), C++ backend — **4/4 suites PASS** ✅✅✅✅ · CI: MSVC+NASM core 4/4 + Qt 6/6 (`qt_bridge`, `qt_smoke`) ✅

---

## ⚡ Benchmarks

`clipforge-bench` validates C++ vs ASM equivalence, then times 5 warmup + 25 measured iterations (`steady_clock`, volatile sinks, fresh copies per gain iteration) and writes CSV.

**Reference machine:** Windows x64 · g++ 16.1 `-O2` · C++ backend (`ASM: NO` — install NASM for the ASM comparison):

| Kernel | Samples | Median | Throughput |
|---|---|---|---|
| `cf_peak_abs_f32` | 256 | 0.90 µs | 284 MS/s 🚀 |
| `cf_count_clipped_f32` | 256 | 0.50 µs | 512 MS/s 🚀 |
| `cf_apply_gain_clamp_f32` | 256 | 0.30 µs | 853 MS/s ⚡ |
| `cf_peak_abs_f32` | 4,096 | 13.7 µs | 299 MS/s |
| `cf_apply_gain_clamp_f32` | 4,096 | 1.8 µs | 2,275 MS/s ⚡ |
| `cf_peak_abs_f32` | 65,536 | 125 µs | 523 MS/s |
| `cf_apply_gain_clamp_f32` | 65,536 | 31.6 µs | 2,073 MS/s ⚡ |
| `cf_peak_abs_f32` | 1,048,576 | 940 µs | 1,115 MS/s |
| `cf_apply_gain_clamp_f32` | 1,048,576 | 323 µs | 3,240 MS/s ⚡⚡ |
| `cf_peak_abs_f32` | 16,777,216 | 15.7 ms | 1,063 MS/s |
| `cf_apply_gain_clamp_f32` | 16,777,216 | 7.1 ms | 2,343 MS/s ⚡⚡ |

```powershell
.\build\vscode\clipforge-bench.exe --csv bench.csv   # 📁 full machine-readable report
```

> 🥊 For the ASM vs C++ shootout, build with NASM via the `windows-x64-release` preset — the bench asserts bit-exact equivalence before timing.

---

## 🏗️ Architecture

```text
ClipForge/
├── include/clipforge/
│   ├── core/result.hpp            # 📦 Result<T> = std::expected<T, Error>
│   ├── dsp/kernels.hpp            # ⚡ Backend Auto/Cpp/Asm + dispatch API
│   ├── audio/                     # 🎵 wav_types, audio_buffer, reader/writer
│   ├── processing/                # 🔍 analyzer, 🎚️ normalizer, ✂️ trimmer
│   └── services/engine_facade.hpp # 🏭 Qt-ready facade, batch, CSV, cancel
├── src/                           # C++ impl + dsp/asm/win64/kernels_sse2.asm
├── apps/cli/main.cpp              # analyze | normalize | trim | dehum | denoise | batch
├── apps/qt/                       # 🖥️ Qt 6 Quick slice 1: bridge, queue model, QML, headless tests
├── tests/                         # wav + processing + dsp-differential + batch
├── benchmarks/main_bench.cpp
├── docs/                          # architecture, formats, assembly, building, release
└── CMakeLists.txt + CMakePresets.json
```

**Data flow:** 📂 WAV → `WavReader` → `AudioBuffer<float>` → `Analyzer` / `Normalizer` / `Trimmer` (via `dsp::*`) → `WavWriter` (tmp + rename) → 📂 clean WAV + 📊 CSV

See [docs/architecture.md](docs/architecture.md) for the full layered-design writeup.

---

## 📚 Documentation

| Doc | Description |
|---|---|
| [📐 docs/architecture.md](docs/architecture.md) | Layered design, module responsibilities, threading model |
| [🎵 docs/audio-format-support.md](docs/audio-format-support.md) | Supported encodings, validation & rejection policy |
| [⚙️ docs/assembly-design.md](docs/assembly-design.md) | Win64 ABI mapping, register discipline, SIMD strategy |
| [🔧 docs/building.md](docs/building.md) | CMake presets, VSCode tasks, NASM setup, troubleshooting |
| [📦 docs/release-process.md](docs/release-process.md) | Release triggers, version gates, ASM gate, API verification |
| [📝 CHANGELOG.md](CHANGELOG.md) | Release history (Keep a Changelog) |
| [🤝 CONTRIBUTING.md](CONTRIBUTING.md) | Workflow, coding standards, PR checklist |
| [🔒 SECURITY.md](SECURITY.md) | Supported versions & disclosure policy |

---

## 🗺️ Roadmap

- [x] ✅ **Phase 1 (MVP):** parser/writer, analyze, normalize, trim, batch, dual DSP, CLI, tests, bench
- [x] 🖥️ **Phase 2 slice 1:** Qt 6 Quick batch app — queue, progress/cancel, theme, headless tests, `windeployqt` CI artifact
- [ ] 🌊 **Phase 2 slice 2:** waveform preview, DSP parameter fields, CSV toggle
- [ ] ⚡ AVX2 backend (after SSE2 baseline on target hardware)
- [ ] 🎧 FLAC / MP3 / OGG decode
- [x] 🤖 Automation: Dependabot + auto-merge + CI + Windows release (see [📦 docs/release-process.md](docs/release-process.md))

---

## 🤖 Automation

| Workflow | File | What it proves |
|---|---|---|
| 🧪 CI | `.github/workflows/ci.yml` | Ubuntu g++ + Windows MSVC/NASM build, core CTest 4/4, **ASM gate** (`ASM Backend Compiled: YES`), version check, Qt 6.8 job (release/tag/dispatch-gated) with `qmllint` + offscreen CTest 6/6 + `windeployqt` artifact. No `continue-on-error` on gates. |
| 📦 Release | `.github/workflows/release.yml` | `Release: vX.Y.Z` / tag / dispatch → rebuild + retest + ASM gate **in the same job** → `vX.Y.Z` tag + ZIP/EXE assets + CHANGELOG notes. |
| 📌 Dependabot | `.github/dependabot.yml` | `github-actions` weekly (Mon 06:00 Asia/Ho_Chi_Minh), cooldown 7d. |

Required configuration: `BOT_APP_ID` (organization variable; numeric GitHub App ID) and `BOT_PRIVATE_KEY` (organization secret) for `ThanhNguyxnAgent[bot]`.

---

## 🖥️ Qt Desktop App (Slice 1)

A Qt 6 Quick batch GUI ships alongside the CLI. See the [native workspace demo](#native-desktop-workspace) for the redesigned folder setup, file queue, progress and cancellation states. Audio processing uses the same local `EngineFacade` and collision guards as the CLI; waveform preview is not implemented yet.

For the packaged Windows app, download `ClipForge-<ver>-windows-x64-qt.zip` from [GitHub Releases](https://github.com/ThanhNguyxnOrg/ClipForge/releases), extract it and open `clipforge-ui.exe`. Qt and the Visual C++ runtime installer are bundled. To build the development UI locally, follow [Building](docs/building.md#qt-6-quick).

---

## 🤝 Contributing

Contributions are welcome! 🎉 Please read [CONTRIBUTING.md](CONTRIBUTING.md) and the [Code of Conduct](CODE_OF_CONDUCT.md) first.

Quick version: 🍴 fork → 🌿 branch → ✅ `clipforge-tests.exe all` green → 📬 PR with CLI output + bench CSV (for DSP changes).

---

## 🔒 Security

See [SECURITY.md](SECURITY.md) for supported versions and how to report vulnerabilities privately. Please do **not** open public issues for security reports.

---

## 📄 License

MIT © 2026 ClipForge Contributors 💖 — see [LICENSE](LICENSE).

---

<div align="center">

### 💖 Built with C++23 + Assembly for offline audio 💖
### ⭐ Star the repo if it helps your workflow! ⭐🚀🎉

`#cpp23` `#dsp` `#audio` `#nasm` `#sse2` `#offline-first` `#clipforge` 🎬🎧⚡

</div>
