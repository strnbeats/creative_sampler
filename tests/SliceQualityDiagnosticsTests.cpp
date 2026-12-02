#include "auto_slicing/SliceQualityDiagnostics.h"
#include <cmath>
#include <limits>
#include <stdexcept>

using namespace auto_slicing;

namespace
{
void check(bool condition)
{
    if (!condition)
        throw std::runtime_error("Slice quality diagnostics assertion failed");
}
}

int main()
{
    juce::AudioBuffer<float> pcm(1, 1000);
    pcm.clear();
    for (int i = 500; i < 900; ++i) pcm.setSample(0, i, 0.25f);
    Plan plan;
    plan.source.totalFrames = 1000;
    plan.boundaries = {{0, BoundaryOrigin::sourceEdge}, {1000, BoundaryOrigin::sourceEdge}};
    QualityConfig oneShotConfig;
    oneShotConfig.shortSliceFrames = 1000;
    oneShotConfig.shortEdgeFrames = 1000;
    const auto oneShot = diagnosePlan(plan, pcm, 1000.0, oneShotConfig);
    check(!oneShot.hardFailure && oneShot.coverageComplete && oneShot.sliceCount == 1);
    check(oneShot.slices.size() == 1 && oneShot.slices[0].warnings.empty());
    check(std::abs(oneShot.slices[0].rms - std::sqrt(0.025)) < 1.0e-5);
    check(oneShot.musicalSuitability == Suitability::needsReview);

    plan.boundaries = {{0, BoundaryOrigin::sourceEdge}, {500, BoundaryOrigin::transient},
                       {1000, BoundaryOrigin::sourceEdge}};
    const auto split = diagnosePlan(plan, pcm, 1000.0);
    check(!split.hardFailure && split.sliceCount == 2 && split.coverageComplete);
    check(split.slices[0].nearSilenceFraction == 1.0);
    check(split.slices[1].nearSilenceFraction == 0.0);

    plan.boundaries = {{0, BoundaryOrigin::sourceEdge}, {250, BoundaryOrigin::transient},
                       {500, BoundaryOrigin::transient}, {1000, BoundaryOrigin::sourceEdge}};
    const auto uneven = diagnosePlan(plan, pcm, 1000.0);
    check(!uneven.hardFailure && uneven.sliceCount == 3 && uneven.shortSliceFraction > 0.0);
    const auto unchanged = pcm.getSample(0, 750);
    const auto repeated = diagnosePlan(plan, pcm, 1000.0);
    check(repeated.slices[2].rms == diagnosePlan(plan, pcm, 1000.0).slices[2].rms);
    check(pcm.getSample(0, 750) == unchanged && plan.boundaries[1].frame == 250);

    QualityConfig edgeConfig;
    edgeConfig.shortEdgeFrames = 300;
    plan.boundaries = {{0, BoundaryOrigin::sourceEdge}, {200, BoundaryOrigin::transient},
                       {800, BoundaryOrigin::transient}, {1000, BoundaryOrigin::sourceEdge}};
    const auto shortEdges = diagnosePlan(plan, pcm, 1000.0, edgeConfig);
    check(!shortEdges.hardFailure && !shortEdges.slices.front().warnings.empty()
          && !shortEdges.slices.back().warnings.empty());

    juce::AudioBuffer<float> stereo(2, 1000);
    stereo.clear();
    stereo.setSample(0, 2, 0.00001f);
    stereo.setSample(1, 2, 0.00001f);
    plan.boundaries = {{0, BoundaryOrigin::sourceEdge}, {10, BoundaryOrigin::sourceEdge}};
    const auto quiet = diagnosePlan(plan, stereo, 1000.0);
    check(quiet.slices.size() == 1 && quiet.slices[0].rms > 0.0
          && quiet.slices[0].nearSilenceFraction == 1.0);
    check(diagnosePlan(plan, stereo, std::numeric_limits<double>::quiet_NaN()).hardFailure);
    juce::AudioBuffer<float> empty(1, 0);
    check(diagnosePlan(plan, empty, 1000.0).hardFailure);

    plan.boundaries = {{0, BoundaryOrigin::sourceEdge}, {0, BoundaryOrigin::transient},
                       {1000, BoundaryOrigin::sourceEdge}};
    check(diagnosePlan(plan, pcm, 1000.0).hardFailure);
    plan.boundaries = {{0, BoundaryOrigin::sourceEdge}, {1001, BoundaryOrigin::sourceEdge}};
    check(diagnosePlan(plan, pcm, 1000.0).hardFailure);
    check(diagnosePlan(plan, pcm, 0.0).hardFailure);
    plan.boundaries = {{0, BoundaryOrigin::sourceEdge}, {700, BoundaryOrigin::transient},
                       {600, BoundaryOrigin::transient}, {1000, BoundaryOrigin::sourceEdge}};
    check(diagnosePlan(plan, pcm, 1000.0).hardFailure);
    return 0;
}
