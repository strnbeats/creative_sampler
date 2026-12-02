#pragma once

#include "AutoSlicePlanner.h"
#include <juce_audio_basics/juce_audio_basics.h>
#include <string>
#include <vector>

namespace auto_slicing
{
struct QualityConfig
{
    double nearSilenceRms = 0.0001;
    double nearSilencePeak = 0.001;
    Frame shortSliceFrames = 2205;
    Frame shortEdgeFrames = 2205;
};

enum class Suitability { unknown, needsReview };

struct SliceQuality
{
    Frame startFrame = 0;
    Frame endFrame = 0;
    double durationMilliseconds = 0.0;
    double rms = 0.0;
    double peak = 0.0;
    double crestFactor = 0.0;
    double nearSilenceFraction = 0.0;
    std::vector<std::string> warnings;
};

struct SliceQualityReport
{
    bool hardFailure = false;
    std::vector<std::string> failures;
    std::size_t sliceCount = 0;
    bool coverageComplete = false;
    Frame coveredFrames = 0;
    double minimumDurationMilliseconds = 0.0;
    double medianDurationMilliseconds = 0.0;
    double maximumDurationMilliseconds = 0.0;
    double shortSliceFraction = 0.0;
    double nearSilencePcmFraction = 0.0;
    Suitability musicalSuitability = Suitability::unknown;
    std::vector<SliceQuality> slices;
};

SliceQualityReport diagnosePlan(const Plan&, const juce::AudioBuffer<float>&,
                                double sampleRate, const QualityConfig& = {});
}
