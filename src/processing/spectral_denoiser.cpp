#include "clipforge/processing/spectral_denoiser.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <complex>
#include <limits>
#include <numbers>
#include <vector>

namespace clipforge::processing {

namespace {

using Complex = std::complex<double>;

class Fft {
public:
    explicit Fft(std::size_t size) : reverse_(size), twiddles_(size / 2) {
        for (std::size_t i = 1; i < size; ++i) {
            reverse_[i] = (reverse_[i / 2] >> 1) | (i % 2 == 0 ? 0 : size / 2);
        }
        for (std::size_t k = 0; k < twiddles_.size(); ++k) {
            twiddles_[k] = std::polar(1.0, -2.0 * std::numbers::pi * k / size);
        }
    }

    void transform(std::vector<Complex>& data, bool inverse = false) const {
        const std::size_t size = data.size();
        for (std::size_t i = 0; i < size; ++i) {
            if (i < reverse_[i]) {
                std::swap(data[i], data[reverse_[i]]);
            }
        }
        for (std::size_t half = 1; half < size; half *= 2) {
            const std::size_t width = 2 * half;
            for (std::size_t start = 0; start < size; start += width) {
                for (std::size_t j = 0; j < half; ++j) {
                    const auto factor = twiddles_[j * (size / width)];
                    const auto even = data[start + j];
                    const auto odd = data[start + j + half] * (inverse ? std::conj(factor) : factor);
                    data[start + j] = even + odd;
                    data[start + j + half] = even - odd;
                }
            }
        }
        if (inverse) {
            for (auto& value : data) {
                value /= static_cast<double>(size);
            }
        }
    }

private:
    std::vector<std::size_t> reverse_;
    std::vector<Complex> twiddles_;
};

struct FrameEnergy {
    std::size_t start;
    double power;
};

class DenoiseStft {
public:
    DenoiseStft(std::size_t hop, double strength)
        : hop_(hop), window_(4 * hop), spectrum_(std::bit_ceil(window_.size())),
          fft_(spectrum_.size()), bins_(spectrum_.size() / 2 + 1),
          strength_(strength), gain_floor_(std::pow(10.0, -18.0 * strength / 20.0)) {
        for (std::size_t i = 0; i < window_.size(); ++i) {
            window_[i] = 0.5 - 0.5 * std::cos(2.0 * std::numbers::pi * i / window_.size());
        }
    }

    [[nodiscard]] Status process_channel(
        std::span<float> samples, std::size_t frames, std::size_t channels, std::size_t channel
    ) {
        std::vector<FrameEnergy> energies;
        for (std::size_t start = 0; start <= frames - window_.size(); start += hop_) {
            double power = 0.0;
            for (std::size_t i = 0; i < window_.size(); ++i) {
                const double value = samples[(start + i) * channels + channel] * window_[i];
                power += value * value;
            }
            energies.push_back({start, power});
        }
        const std::size_t profile_count = std::max<std::size_t>(1, energies.size() / 5);
        std::nth_element(energies.begin(), energies.begin() + profile_count, energies.end(),
                         [](const auto& a, const auto& b) {
                             return a.power == b.power ? a.start < b.start : a.power < b.power;
                         });

        const std::size_t padding = window_.size() - hop_;
        auto analyze_frame = [&](std::size_t start) {
            std::fill(spectrum_.begin(), spectrum_.end(), Complex{});
            for (std::size_t i = 0; i < window_.size(); ++i) {
                const std::size_t pos = start + i;
                if (pos >= padding && pos - padding < frames) {
                    spectrum_[i] = samples[(pos - padding) * channels + channel] * window_[i];
                }
            }
            fft_.transform(spectrum_);
        };

        std::vector<double> noise(bins_);
        for (std::size_t f = 0; f < profile_count; ++f) {
            analyze_frame(energies[f].start + padding);
            for (std::size_t k = 0; k < bins_; ++k) {
                noise[k] += std::norm(spectrum_[k]) / profile_count;
            }
        }
        if (std::none_of(noise.begin(), noise.end(), [](double power) { return power > 0.0; })) {
            return {};
        }

        std::vector<double> output(frames);
        std::vector<double> gain(bins_);
        std::vector<double> previous(bins_, 1.0);
        for (std::size_t start = 0; start < frames + padding; start += hop_) {
            analyze_frame(start);
            for (std::size_t k = 0; k < bins_; ++k) {
                const double power = std::norm(spectrum_[k]);
                gain[k] = power > 0.0
                    ? std::max(gain_floor_, 1.0 - 2.0 * strength_ * (noise[k] / power))
                    : gain_floor_;
            }
            for (std::size_t k = 0; k < bins_; ++k) {
                const double adjacent = gain[k == 0 ? k : k - 1] + gain[std::min(k + 1, bins_ - 1)];
                const double smoothed = 0.8 * gain[k] + 0.1 * adjacent;
                const double alpha = smoothed > previous[k] ? 0.85 : 0.35;
                previous[k] = start == 0 ? smoothed : std::lerp(previous[k], smoothed, alpha);
                spectrum_[k] *= previous[k];
                if (k != 0 && k != bins_ - 1) {
                    spectrum_[spectrum_.size() - k] = std::conj(spectrum_[k]);
                }
            }
            fft_.transform(spectrum_, true);
            for (std::size_t i = 0; i < window_.size(); ++i) {
                const std::size_t pos = start + i;
                if (pos >= padding && pos - padding < frames) {
                    output[pos - padding] += spectrum_[i].real() * window_[i];
                }
            }
        }

        constexpr double overlap_weight = 1.5;
        for (std::size_t i = 0; i < frames; ++i) {
            const double value = output[i] / overlap_weight;
            if (!std::isfinite(value) || std::abs(value) > std::numeric_limits<float>::max()) {
                return make_error(ErrorCode::InvalidSampleValue, "Denoising produced a sample outside the float range.");
            }
            samples[i * channels + channel] = static_cast<float>(value);
        }
        return {};
    }

private:
    std::size_t hop_;
    std::vector<double> window_;
    std::vector<Complex> spectrum_;
    Fft fft_;
    std::size_t bins_;
    double strength_;
    double gain_floor_;
};

} // namespace

Status SpectralDenoiser::apply_in_place(audio::AudioBuffer& buffer, const DenoiseOptions& options) {
    if (!std::isfinite(options.strength) || options.strength < 0.0 || options.strength > 1.0) {
        return make_error(ErrorCode::InvalidParameter, "Denoise strength must be finite and between 0 and 1.");
    }
    auto samples = buffer.samples();
    for (float value : samples) {
        if (!std::isfinite(value)) {
            return make_error(ErrorCode::InvalidSampleValue, "Cannot denoise audio containing NaN or Infinity.");
        }
    }

    const auto channels = buffer.channels();
    const std::size_t frames = buffer.frame_count();
    const std::size_t hop = std::max<std::size_t>(2, buffer.sample_rate() / 160);
    if (options.strength == 0.0 || buffer.sample_rate() == 0 || frames < 8 * hop) {
        return {};
    }
    DenoiseStft stft(hop, options.strength);
    for (std::size_t channel = 0; channel < channels; ++channel) {
        const auto status = stft.process_channel(samples, frames, channels, channel);
        if (!status) {
            return status;
        }
    }
    return {};
}

} // namespace clipforge::processing
