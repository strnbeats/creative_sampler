#pragma once

#include "ConservativePrototype.h"
#include "../analysis/AnalysisTypes.h"

namespace auto_slicing::conservative
{
struct NativeResult
{
    Result baseline;
    Outcome selection;
    std::vector<Evidence> evidence;
};

// Worker only. An empty vector is a valid result for silence or insufficient
// PCM. nullopt indicates invalid PCM, cancellation or a resource limit.
std::optional<std::vector<Evidence>> extractFeatures(
    const SampleStorage& sample, const AnalysisCancellationToken* cancellation = nullptr);

// Builds the exact native Transient baseline first. Beat assistance is outside
// this experimental policy. Baseline is retained if feature extraction fails.
NativeResult makeNativePlan(const Source& source, const SampleStorage& sample,
                            const AnalysisResult& analysis, const Config& config = {},
                            bool inspectUnconditionally = false,
                            const AnalysisCancellationToken* cancellation = nullptr);
}
