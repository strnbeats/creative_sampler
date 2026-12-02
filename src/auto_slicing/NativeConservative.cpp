#include "NativeConservative.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <compare>
#include <numbers>
#include <numeric>
#include <set>

namespace auto_slicing::conservative
{
namespace
{
constexpr int size = 2048;
constexpr int bins = size / 2;
constexpr double epsilon = 1e-18;

bool stopped(const AnalysisCancellationToken* token)
{
    return token && token->isCancellationRequested();
}

double roundEven(double x)
{
    const auto lower = std::floor(x);
    const auto rest = x - lower;
    return lower + (rest > .5 || (rest == .5 && std::fmod(lower, 2.) != 0.));
}

double rounded(double x, double scale)
{
    return roundEven(x * scale) / scale;
}

// Double precision avoids the noise floor introduced by a float FFT for
// near-silent windows. Reuse fixed twiddles across every frame of this sample.
class Spectrum
{
public:
    Spectrum()
    {
        for (std::size_t i = 0; i < size; ++i)
        {
            window[i] = .5 - .5 * std::cos(2. * std::numbers::pi * static_cast<double>(i) / (size - 1));
            if (i < bins)
                rotation[i] = std::polar(1., -2. * std::numbers::pi * static_cast<double>(i) / size);
        }
    }

    double transform(const std::vector<double>& mono, std::int64_t center)
    {
        double energy = 0.;
        for (std::size_t i = 0, reversed = 0; i < size; ++i)
        {
            const auto frame = center + static_cast<Frame>(i) - bins;
            const auto x = frame >= 0 && frame < static_cast<std::int64_t>(mono.size())
                ? mono[static_cast<std::size_t>(frame)] : 0.;
            data[reversed] = x * window[i];
            energy += x * x;
            std::size_t bit = bins;
            while (bit != 0 && (reversed & bit) != 0)
            {
                reversed ^= bit;
                bit >>= 1;
            }
            reversed ^= bit;
        }
        for (std::size_t length = 2; length <= size; length *= 2)
            for (std::size_t start = 0; start < size; start += length)
                for (std::size_t j = 0; j < length / 2; ++j)
                {
                    const auto a = data[start + j];
                    const auto b = data[start + j + length / 2] * rotation[j * size / length];
                    data[start + j] = a + b;
                    data[start + j + length / 2] = a - b;
                }
        return 20. * std::log10(std::max(std::sqrt(energy / size + epsilon), 1e-12));
    }

    double magnitude(std::size_t bin) const { return std::abs(data[bin]); }

private:
    std::array<double, size> window {};
    std::array<std::complex<double>, bins> rotation {};
    std::array<std::complex<double>, size> data {};
};

double median(std::vector<double> sorted)
{
    std::sort(sorted.begin(), sorted.end());
    return (sorted[sorted.size() / 2] + sorted[(sorted.size() - 1) / 2]) * .5;
}

void emitPeaks(const std::vector<double>& curve, Kind kind, double floor, int hop,
               std::size_t radius, std::vector<Evidence>& output)
{
    const auto center = median(curve);
    auto deviations = curve;
    for (auto& x : deviations)
        x = std::abs(x - center);
    const auto threshold = std::max(floor, center + 4. * 1.4826 * median(std::move(deviations)));
    std::vector<std::size_t> peaks;
    for (std::size_t i = 1; i + 1 < curve.size(); ++i)
        if (curve[i] >= threshold && curve[i] > curve[i - 1] && curve[i] >= curve[i + 1])
            peaks.push_back(i);
    std::stable_sort(peaks.begin(), peaks.end(), [&curve](std::size_t a, std::size_t b) { return curve[a] > curve[b]; });
    std::set<std::size_t> selected;
    for (auto i : peaks)
    {
        const auto next = selected.lower_bound(i);
        if ((next == selected.end() || *next - i >= radius)
            && (next == selected.begin() || i - *std::prev(next) >= radius))
            selected.insert(next, i);
    }
    for (auto i : selected)
        output.push_back({ static_cast<Frame>(i) * hop, kind, rounded(curve[i], 1e8),
            rounded(std::min(1., curve[i] / std::max(threshold * 2., epsilon)), 1e6),
            rounded(threshold, 1e8) });
}
}

std::optional<std::vector<Evidence>> extractFeatures(
    const SampleStorage& sample, const AnalysisCancellationToken* cancellation)
{
    const auto& pcm = sample.audio();
    const auto rate = sample.metadata().sampleRate;
    const auto frames = pcm.getNumSamples();
    if (stopped(cancellation) || frames <= 0 || pcm.getNumChannels() <= 0
        || !std::isfinite(rate) || rate < 1. || rate > 768000.)
        return std::nullopt;
    const auto hop = std::max(1, static_cast<int>(roundEven(rate * .01)));
    const auto count = static_cast<std::size_t>((frames - 1) / hop + 1);
    // Keep an explicit offline/worker budget. Very short PCM cannot establish
    // peaks and NumPy's same convolution may be longer than the input.
    if (count > 12000 || frames > 12000000)
        return std::nullopt;
    if (count < 3)
        return std::vector<Evidence> {};

    std::vector<double> mono(static_cast<std::size_t>(frames));
    bool hasSignal = false;
    for (int i = 0; i < frames; ++i)
    {
        if (i % 4096 == 0 && stopped(cancellation))
            return std::nullopt;
        double sum = 0;
        for (int ch = 0; ch < pcm.getNumChannels(); ++ch)
            sum += pcm.getReadPointer(ch)[i];
        if (!std::isfinite(sum))
            return std::nullopt;
        mono[static_cast<std::size_t>(i)] = sum / pcm.getNumChannels();
        hasSignal |= sum != 0.;
    }
    if (!hasSignal)
        return std::vector<Evidence> {};

    const std::array<double, 9> edges {40, 120, 250, 500, 1000, 2000, 4000, 8000, rate / 2 + 1};
    std::array<int, bins + 1> band;
    band.fill(-1);
    for (std::size_t k = 0; k <= bins; ++k)
        for (std::size_t b = 0; b < 8; ++b)
            if (const auto hz = static_cast<double>(k) * (1. / (size * (1. / rate))); hz >= edges[b] && hz < edges[b + 1])
                band[k] = static_cast<int>(b);

    std::vector<double> spectral(count), texture(count), energy(count), rms(count);
    std::array<double, bins> previousDistribution {};
    std::array<double, 8> previousTexture {};
    Spectrum fft;
    for (std::size_t i = 0; i < count; ++i)
    {
        if (stopped(cancellation))
            return std::nullopt;
        rms[i] = fft.transform(mono, static_cast<Frame>(i) * hop);
        std::array<double, bins> distribution {};
        std::array<double, 8> textureRow {};
        for (std::size_t k = 0; k <= bins; ++k)
        {
            const auto magnitude = fft.magnitude(k);
            if (k > 0)
                distribution[k - 1] = magnitude + epsilon;
            if (band[k] >= 0)
                textureRow[static_cast<std::size_t>(band[k])] += magnitude * magnitude;
        }
        const auto norm = std::accumulate(distribution.begin(), distribution.end(), 0.);
        for (auto& x : distribution)
            x /= norm;
        for (auto& x : textureRow)
            x = std::log(x + epsilon);
        const auto mean = std::accumulate(textureRow.begin(), textureRow.end(), 0.) / 8.;
        for (auto& x : textureRow)
            x -= mean;
        if (i != 0)
        {
            double left = 0., right = 0., distance = 0.;
            for (std::size_t k = 0; k < bins; ++k)
            {
                const auto a = previousDistribution[k];
                const auto b = distribution[k];
                const auto midpoint = .5 * (a + b);
                left += a * std::log(a / midpoint);
                right += b * std::log(b / midpoint);
            }
            for (std::size_t b = 0; b < 8; ++b)
            {
                const auto delta = textureRow[b] - previousTexture[b];
                distance += delta * delta;
            }
            spectral[i] = .5 * (left + right);
            texture[i] = std::sqrt(distance) / std::sqrt(8.);
            energy[i] = std::abs(rms[i] - rms[i - 1]);
        }
        previousDistribution = distribution;
        previousTexture = textureRow;
    }
    std::vector<Evidence> result;
    const auto radius = std::max<std::size_t>(1, static_cast<std::size_t>(roundEven(.05 * rate / hop)));
    emitPeaks(spectral, Kind::spectral, .012, hop, radius, result);
    emitPeaks(texture, Kind::bandTexture, .15, hop, radius, result);
    emitPeaks(energy, Kind::energy, 1.5, hop, radius, result);

    const auto smooth = std::max<std::size_t>(1, static_cast<std::size_t>(roundEven(.08 * rate / hop)));
    if (count >= smooth)
    {
        double previous = 0.;
        // The even-width kernel in numpy.convolve(mode="same") is left biased.
        for (std::size_t i = 0; i < count; ++i)
        {
            double current = 0.;
            const auto first = i < smooth / 2 ? 0 : i - smooth / 2;
            for (auto k = first; k < std::min(count, i + (smooth + 1) / 2); ++k)
                current += rms[k] / static_cast<double>(smooth);
            if (i > 0 && previous <= -38. && current > -34.)
                result.push_back({static_cast<Frame>(i) * hop, Kind::reentry,
                    rounded(current - previous, 1e6), .25, 4.});
            previous = current;
        }
    }
    if (stopped(cancellation))
        return std::nullopt;
    return result;
}

NativeResult makeNativePlan(const Source& source, const SampleStorage& sample,
                            const AnalysisResult& analysis, const Config& config,
                            bool inspectUnconditionally, const AnalysisCancellationToken* cancellation)
{
    NativeResult result;
    if (sample.metadata().sampleCount != source.totalFrames || !std::is_eq(sample.metadata().sampleRate <=> source.sampleRate))
    {
        result.baseline.error = Error { ErrorKind::input, "native PCM geometry mismatch" };
        return result;
    }
    result.baseline = makePlan(source, analysis, config, cancellation);
    if (!result.baseline.plan)
        return result;
    const auto& baseline = *result.baseline.plan;
    if (!inspectUnconditionally && baseline.sliceCount() > 2)
    {
        result.selection.chosen = baseline;
        result.selection.reason = "baseline_has_multiple_cuts";
        return result;
    }
    auto features = extractFeatures(sample, cancellation);
    if (!features)
    {
        if (!stopped(cancellation))
            result.selection.chosen = baseline;
        result.selection.reason = stopped(cancellation) ? "cancelled" : "native_features_unavailable";
        return result;
    }
    result.evidence = std::move(*features);
    if (analysis.transients)
        for (const auto& event : analysis.transients->positions)
        {
            if (event.samplePosition <= 0)
                continue; // An onset exactly at the source edge is not a cut.
            const auto weight = event.confidence ? .35 + .65 * *event.confidence : 1.;
            const auto significance = event.strength * weight * (.85 + .15 * event.spectralFlux);
            const auto threshold = config.minimumSignificance
                + (1. - config.sensitivity) * (1. - config.minimumSignificance) * .30;
            result.evidence.push_back({event.samplePosition, Kind::transient, significance,
                event.confidence.value_or(0.f), threshold});
        }
    result.selection = evaluate(source, baseline, source, result.evidence, inspectUnconditionally, cancellation);
    return result;
}
}
