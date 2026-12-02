#include "SliceQualityDiagnostics.h"

#include <algorithm>
#include <cmath>

namespace auto_slicing
{
SliceQualityReport diagnosePlan(const Plan& plan, const juce::AudioBuffer<float>& pcm,
                                double sampleRate, const QualityConfig& config)
{
    SliceQualityReport report;
    report.sliceCount = plan.sliceCount();
    const auto frames = pcm.getNumSamples();
    if (pcm.getNumChannels() <= 0 || frames <= 0 || !std::isfinite(sampleRate) || sampleRate <= 0.0
        || !std::isfinite(config.nearSilenceRms) || config.nearSilenceRms < 0.0
        || !std::isfinite(config.nearSilencePeak) || config.nearSilencePeak < 0.0
        || config.shortSliceFrames < 0 || config.shortEdgeFrames < 0)
    {
        report.hardFailure = true;
        report.failures.emplace_back("PCM geometry, sample rate or diagnostic configuration is invalid");
        return report;
    }
    const auto addFailure = [&report](const char* reason)
    {
        report.hardFailure = true;
        report.failures.emplace_back(reason);
    };
    std::vector<double> durations;
    std::int64_t silentFrames = 0;
    std::int64_t previousEnd = 0;
    for (std::size_t i = 0; i < plan.sliceCount(); ++i)
    {
        const auto slice = plan.sliceAt(i);
        if (!slice) { addFailure("Plan boundaries are missing"); break; }
        const auto start = slice->start.frame;
        const auto end = slice->end.frame;
        if (start < 0 || end > frames) { addFailure("Slice boundary is outside PCM"); continue; }
        if (end <= start) { addFailure("Slice has zero or negative duration"); continue; }
        if (start != previousEnd) addFailure(start < previousEnd ? "Plan has overlapping slices" : "Plan has a gap");

        SliceQuality item;
        item.startFrame = start;
        item.endFrame = end;
        const auto count = end - start;
        item.durationMilliseconds = 1000.0 * static_cast<double>(count) / sampleRate;
        double sumSquares = 0.0;
        for (int channel = 0; channel < pcm.getNumChannels(); ++channel)
            for (auto frame = start; frame < end; ++frame)
            {
                const auto value = static_cast<double>(pcm.getSample(channel, static_cast<int>(frame)));
                sumSquares += value * value;
                item.peak = std::max(item.peak, std::abs(value));
            }
        item.rms = std::sqrt(sumSquares / (static_cast<double>(count) * pcm.getNumChannels()));
        item.crestFactor = item.rms > 0.0 ? item.peak / item.rms : 0.0;
        item.nearSilenceFraction = item.rms <= config.nearSilenceRms && item.peak <= config.nearSilencePeak ? 1.0 : 0.0;
        if (item.nearSilenceFraction > 0.0)
        {
            item.warnings.emplace_back("Slice is near-silent by configured RMS and peak thresholds");
            silentFrames += count;
        }
        if (count < config.shortSliceFrames) item.warnings.emplace_back("Slice is shorter than the configured review threshold");
        if (i == 0 && count < config.shortEdgeFrames) item.warnings.emplace_back("Initial slice is a short edge fragment");
        if (i + 1 == plan.sliceCount() && count < config.shortEdgeFrames) item.warnings.emplace_back("Final slice is a short edge fragment");
        durations.push_back(item.durationMilliseconds);
        report.coveredFrames += count;
        previousEnd = end;
        report.slices.push_back(std::move(item));
    }
    if (plan.boundaries.empty() || plan.boundaries.front().frame != 0 || plan.boundaries.back().frame != frames)
        addFailure("Plan does not cover the full PCM duration");
    report.coverageComplete = !report.hardFailure && report.coveredFrames == frames;
    report.nearSilencePcmFraction = report.coveredFrames > 0
        ? static_cast<double>(silentFrames) / static_cast<double>(report.coveredFrames) : 0.0;
    if (!durations.empty())
    {
        std::sort(durations.begin(), durations.end());
        report.minimumDurationMilliseconds = durations.front();
        report.maximumDurationMilliseconds = durations.back();
        const auto mid = durations.size() / 2;
        report.medianDurationMilliseconds = durations.size() % 2 == 0
            ? (durations[mid - 1] + durations[mid]) / 2.0 : durations[mid];
        const auto shortCount = std::count_if(report.slices.begin(), report.slices.end(),
            [&](const SliceQuality& slice) { return slice.endFrame - slice.startFrame < config.shortSliceFrames; });
        report.shortSliceFraction = static_cast<double>(shortCount) / static_cast<double>(report.slices.size());
    }
    if (!report.hardFailure) report.musicalSuitability = Suitability::needsReview;
    return report;
}
}
