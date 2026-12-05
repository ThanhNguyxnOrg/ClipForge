# Changelog 📝

All notable changes to this project will be documented in this file.

The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.1.0/),
and this project adheres to [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

## [Unreleased]

### Changed
- Redesign the native Qt batch workspace with a warm neutral palette, guided folder setup, a selectable file queue, and inline error details.
- Keep processing controls locked during a batch and decode folder-picker URLs as native paths.
- Make stopped-batch output retention explicit, preserve literal file paths in plain-text tooltips, and keep the workspace usable on smaller desktops.
- Add real native-app screenshots, a compressed walkthrough, and local Qt development instructions.

## [0.2.0] - 2026-10-16 ✨

First officially stable release: redesigned Qt app, fuller tests, bot-owned pipeline.

### Added
- 🎨 Full Qt visual restyle (dark DSP theme, styled controls, app window icon).
- 📂 Folder picker dialogs for input/output directories.
- 🖥️ GUI-subsystem link for `clipforge-ui.exe` (no console window) with a CI gate.
- 🧪 Batch service suite, WAV adversarial cases, processing edges, Analyzer vectors.
- 🔧 `tools/make_icon.py` (stdlib-only SVG→ICO generator) + `assets/clipforge.ico`.

## [0.1.1] - 2026-10-16 🖥️

Qt app joins the release assets.

### Added
- 🖥️ Release pipeline now builds the Qt 6 Quick app (`CLIPFORGE_BUILD_QT_UI=ON`),
  packages it with `windeployqt` plus the official `vc_redist`, and attaches
  `ClipForge-<ver>-windows-x64-qt.zip` to every GitHub Release.

## [0.1.0] - 2026-10-15 🎉

First public MVP release.

### Added
- 🎵 Strict RIFF/WAVE reader supporting PCM16, PCM24, IEEE Float32 (mono/stereo),
  arbitrary chunk order, odd-size padding, and `WAVE_FORMAT_EXTENSIBLE`.
- 🔍 `Analyzer`: duration, peak/RMS (linear + dBFS), clipped-sample count,
  leading/trailing silence detection.
- 🎚️ `Normalizer`: peak normalization to a dBFS target with silent-input guard.
- ✂️ `SilenceTrimmer`: frame-accurate leading/trailing trim with head/tail padding
  and minimum-speech guard.
- 🏭 `EngineFacade`: single-file + batch orchestration, collision detection,
  temp-file + atomic-rename writes, `--dry-run`, CSV reports, progress/cancel hooks.
- 💻 `clipforge-cli`: `analyze` / `normalize` / `trim` / `batch` with stable exit codes (0/2/3/4).
- ⚡ Dual DSP backends: portable C++23 reference + Windows x64 NASM SSE2
  (`cf_peak_abs_f32`, `cf_count_clipped_f32`, `cf_apply_gain_clamp_f32`),
  runtime-selectable via `--backend auto|cpp|asm`.
- 🧪 Test suite: WAV I/O, processing safety, C++ vs ASM differential
  (20 sizes × 4 misalignments × 6 thresholds, bit-exact).
- 📈 `clipforge-bench`: warmup + median timing + CSV output.
- 🏗️ CMake 3.25+ build with presets (`windows-x64-release` / `windows-x64-debug`),
  optional NASM auto-detection with clean C++ fallback.
- 📚 Docs: architecture, audio-format support, assembly design, building guide,
  release process, Qt slice-1 notes.
- 🖥️ Qt 6 Quick slice-1 desktop app: batch queue, per-file and overall progress,
  cancel, headless offscreen tests, and a `windeployqt` CI artifact.
- 🧪 Extended coverage: batch service suite (dry-run, collisions, CSV), WAV
  adversarial cases, processing edges, Analyzer vectors, `NaN` rejection.
- 🎨 Light-mode logo variant with drop shadow; README switches via `<picture>`.
- 🤖 Release-gated Qt CI job (release commits, tags, manual dispatch).

[Unreleased]: https://github.com/ThanhNguyxnOrg/ClipForge/compare/v0.2.0...HEAD
[0.2.0]: https://github.com/ThanhNguyxnOrg/ClipForge/releases/tag/v0.2.0
[0.1.1]: https://github.com/ThanhNguyxnOrg/ClipForge/releases/tag/v0.1.1
[0.1.0]: https://github.com/ThanhNguyxnOrg/ClipForge/releases/tag/v0.1.0

## [0.2.1] - 2026-11-10

### Bug Fixes and Performance

- grant artifact-read permissions to shared publisher ([33c8ef8](https://github.com/ThanhNguyxnOrg/ClipForge/commit/33c8ef8574f0fc50dfaff915d18cdbe2955fb315))

## [0.2.2] - 2026-11-21

### Bug Fixes and Performance

- preserve the destination if replacement fails ([c797234](https://github.com/ThanhNguyxnOrg/ClipForge/commit/c7972349056316f0447cd4d7b689688c064adf16))
- skip the output tree during recursive discovery ([fab527a](https://github.com/ThanhNguyxnOrg/ClipForge/commit/fab527a88f0b5b19362f19781579e34444d25f29))
- use batch discovery to populate the queue ([8414650](https://github.com/ThanhNguyxnOrg/ClipForge/commit/8414650dc4fc0ceee9c9de23c91ffb2d066ba81b))

## [0.2.3] - 2026-12-04

### Bug Fixes and Performance

- guard report paths against collisions and write reports atomically (#9) ([a3c501e](https://github.com/ThanhNguyxnOrg/ClipForge/commit/a3c501e0cf22a1e5108388c314a67ffe4ffcc195))

### Other changes

- chore(codeowners): fix invalid owner and request both maintainer and owner team (#10) ([c627473](https://github.com/ThanhNguyxnOrg/ClipForge/commit/c6274733ceb16da8de166216beb7d4e2f16a4aec))
- Make silence trimming resilient to background noise ([ad96e23](https://github.com/ThanhNguyxnOrg/ClipForge/commit/ad96e235976cb67b75a769eb436dab651ac66e01))
- Add LUFS normalization with a true-peak limiter ([552f98b](https://github.com/ThanhNguyxnOrg/ClipForge/commit/552f98bc896c779e04990b98445ef76c55d7b02a))
- Initialize the libebur128 replacement buffer at allocation ([e7832d9](https://github.com/ThanhNguyxnOrg/ClipForge/commit/e7832d97f50d018690ccaee6d7c4cf705d552ea8))
- Add mains hum removal and high-pass filtering ([dd9560d](https://github.com/ThanhNguyxnOrg/ClipForge/commit/dd9560df680acdd4810892107cb1c4e2360175d9))
- Add spectral noise reduction for WAV files ([5c76bb1](https://github.com/ThanhNguyxnOrg/ClipForge/commit/5c76bb1eff4ace4a1d0dce4647bd71639c08a924))
- Add optional RNNoise voice denoising ([aa5b920](https://github.com/ThanhNguyxnOrg/ClipForge/commit/aa5b920359053e175dcb15198e3f0939bc36a06a))
- Verify atomic batch reports with empty loudness fields ([efd7df7](https://github.com/ThanhNguyxnOrg/ClipForge/commit/efd7df7e62bc89f471d529ba48f7e6ebf6607ed5))
- Widen synthetic audio buffer size arithmetic ([8dbbd4f](https://github.com/ThanhNguyxnOrg/ClipForge/commit/8dbbd4ff5197f2108062b7239edbeaf21f1d6406))
- Evaluate spectral denoise test metrics in double precision ([336f1a3](https://github.com/ThanhNguyxnOrg/ClipForge/commit/336f1a3b4144f52dcd4a0bd73c7ef561b37433ae))
- List voice denoising in the stacked batch documentation ([7e8605a](https://github.com/ThanhNguyxnOrg/ClipForge/commit/7e8605acc34b7e371ab8f709b2eecaa614cf79b5))
- Add FFmpeg video conversion and compression ([450dca1](https://github.com/ThanhNguyxnOrg/ClipForge/commit/450dca19e72b154eab53a2e4e265d060e32571ad))
- Add libvips image compression and conversion ([f6e86ec](https://github.com/ThanhNguyxnOrg/ClipForge/commit/f6e86ec951e288caba6ae54c2f45bceb86fea39e))
- chore: sync centrally managed CODEOWNERS ([db135d2](https://github.com/ThanhNguyxnOrg/ClipForge/commit/db135d2212aaf4aa68b8027d652a5ff15e6e055e))
- chore: remove superseded CODEOWNERS ([9b3d3d0](https://github.com/ThanhNguyxnOrg/ClipForge/commit/9b3d3d0bb09e8d8621b884006d73007262fe4388))

## [0.3.0] - 2026-12-05

### Features

- redesign the native batch workspace ([56a5431](https://github.com/ThanhNguyxnOrg/ClipForge/commit/56a54313af3244ae329cfb3228ce0f8a8dc0c781))

### Bug Fixes and Performance

- restore theme loading and polish native layouts ([80bd5eb](https://github.com/ThanhNguyxnOrg/ClipForge/commit/80bd5eb60a756cd6418fd4c32f21adcdfa7590c7))
- keep batch actions visible on small desktops ([8df88c6](https://github.com/ThanhNguyxnOrg/ClipForge/commit/8df88c6f89be4034cc5d3989ab23a43dfbd9efe2))
- preserve selected folder whitespace ([83824f8](https://github.com/ThanhNguyxnOrg/ClipForge/commit/83824f886ce51af4689704911c9833631cca7f51))
- fit the actual launch screen work area ([9594a50](https://github.com/ThanhNguyxnOrg/ClipForge/commit/9594a502f74dd64f01d770c27642db3a5c27e033))
- make interrupted batch outcomes explicit ([f4ab63f](https://github.com/ThanhNguyxnOrg/ClipForge/commit/f4ab63fafd28da7679614405279f3bded708fa0e))
- retain full paths in stopped file tooltips ([22fc003](https://github.com/ThanhNguyxnOrg/ClipForge/commit/22fc003af7468fbf4e8b9206f80f3af6915cbdb4))
- render file paths as plain text ([f992912](https://github.com/ThanhNguyxnOrg/ClipForge/commit/f992912fcf45d24c482fbb048d624e2c6e4652d0))

### Other changes

- docs: showcase the native workspace with real app media ([62547fe](https://github.com/ThanhNguyxnOrg/ClipForge/commit/62547fea73b96a202ba8fe0fa13dc87a1c6f904e))

