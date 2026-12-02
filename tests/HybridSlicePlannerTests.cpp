#include "HybridSlicePlannerTests.h"
#include "analysis/AnalysisTypes.h"
#include "auto_slicing/AutoSlicePlanner.h"
#include "auto_slicing/BeatGridEstimator.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace
{
using namespace auto_slicing;
using namespace auto_slicing::beat_grid;

constexpr double sampleRate = 48000.0;
constexpr Frame totalFrames = 480000;
const Source source { 31, 5, 12, totalFrames, sampleRate };

struct Attack { Frame frame; float strength = 0.95f; float confidence = 0.95f; float flux = 0.8f; };

AnalysisResult analysis(std::initializer_list<Attack> attacks)
{
    AnalysisResult result;
    result.identity = { source.sampleId, source.analysisGeneration };
    result.status = AnalysisStatus::completed;
    auto& transients = result.transients.emplace();
    transients.sampleRate = sampleRate;
    transients.sampleCount = totalFrames;
    transients.totalEventCount = attacks.size();
    transients.detectionStatus = attacks.size() == 0 ? TransientDetectionStatus::insufficientData
                                                      : TransientDetectionStatus::detected;
    for (const auto& attack : attacks)
        transients.positions.push_back({ static_cast<double>(attack.frame) / sampleRate,
            attack.strength, attack.confidence, attack.frame,
            static_cast<double>(attack.frame) / static_cast<double>(totalFrames - 1), attack.flux });
    return result;
}

BeatGrid reliableGrid(Frame phase = 6000)
{
    BeatGrid grid;
    grid.sampleId = source.sampleId;
    grid.sampleRevision = source.sampleRevision;
    grid.analysisGeneration = source.analysisGeneration;
    grid.totalFrames = source.totalFrames;
    grid.sampleRate = source.sampleRate;
    grid.bpm = 120.0;
    grid.beatPeriodFrames = 24000.0;
    grid.phaseOffsetFrames = static_cast<double>(phase);
    grid.bpmConfidence = 0.94f;
    grid.phaseConfidence = 0.92f;
    grid.reliability = Reliability::reliable;
    grid.reason = Reason::none;
    grid.resolution = Resolution::beat;
    return grid;
}

std::vector<Frame> cuts(const Plan& plan)
{
    std::vector<Frame> result;
    for (std::size_t i = 1; i + 1 < plan.boundaries.size(); ++i)
        result.push_back(plan.boundaries[i].frame);
    return result;
}

class HybridSlicePlannerTests final : public juce::UnitTest
{
public:
    HybridSlicePlannerTests() : UnitTest("Hybrid Slice Planner", "Auto Slicing") {}

    void runTest() override
    {
        auto grid = reliableGrid();
        beginTest("Reliable on-beat transients retain exact frames and record grid assistance");
        auto data = analysis({ { 30000 }, { 54000 }, { 78000 }, { 102000 } });
        auto result = makeHybridPlan(source, data, &grid);
        expect(result.plan.has_value());
        if (result.plan)
        {
            expect(result.plan->strategy == Strategy::hybrid);
            expect(cuts(*result.plan) == std::vector<Frame>({ 30000, 54000, 78000, 102000 }));
            expect(result.plan->diagnostics.gridDisposition == GridDisposition::assisted);
            expect(result.plan->diagnostics.gridSupportedEvents == 4);
            expect(std::all_of(result.plan->boundaries.begin() + 1, result.plan->boundaries.end() - 1,
                [](const auto& boundary) { return boundary.origin == BoundaryOrigin::gridAssisted; }));
            expect(!validatePlan(*result.plan, source));
        }

        beginTest("Near-beat transients are preferred within the bounded match window without moving attacks");
        data = analysis({ { 30200 }, { 54200 }, { 78200 }, { 102200 } });
        result = makeHybridPlan(source, data, &grid);
        expect(result.plan && cuts(*result.plan) == std::vector<Frame>({ 30200, 54200, 78200, 102200 }));
        if (result.plan)
            expect(result.plan->boundaries[1].frame == 30200);

        beginTest("Strong off-grid attacks survive; grid alignment only breaks comparable candidates");
        data = analysis({ { 30000, 0.99f, 0.98f }, { 54000, 0.99f, 0.98f },
                          { 78000, 0.99f, 0.98f }, { 102000, 0.99f, 0.98f } });
        // Shift phase enough that the strong attacks fall outside the matching radius.
        grid = reliableGrid(18000);
        result = makeHybridPlan(source, data, &grid);
        const auto transient = makePlan(source, data);
        expect(result.plan && transient.plan && cuts(*result.plan) == cuts(*transient.plan));
        if (result.plan)
            expect(result.plan->diagnostics.gridDisposition == GridDisposition::reliableNoMatch);

        beginTest("A reliable grid with no selected in-radius transient yields a valid transient-preserving plan");
        data = analysis({ { 30000, 0.99f, 0.98f }, { 54000, 0.99f, 0.98f },
                          { 78000, 0.99f, 0.98f }, { 102000, 0.99f, 0.98f } });
        grid = reliableGrid(18000);
        result = makeHybridPlan(source, data, &grid);
        const auto transientBaseline = makePlan(source, data);
        expect(result.plan && transientBaseline.plan);
        if (result.plan && transientBaseline.plan)
        {
            expect(result.plan->strategy == Strategy::transient);
            expect(result.plan->diagnostics.gridDisposition == GridDisposition::reliableNoMatch);
            expect(result.plan->diagnostics.gridFallback == GridFallbackReason::none);
            expect(result.plan->diagnostics.gridSupportedEvents == 0);
            expect(result.plan->boundaries == transientBaseline.plan->boundaries);
            expect(std::none_of(result.plan->boundaries.begin() + 1,
                                result.plan->boundaries.end() - 1,
                [](const auto& boundary) { return boundary.origin == BoundaryOrigin::gridAssisted; }));
            expect(!validatePlan(*result.plan, source));
        }

        beginTest("Weak near-grid events can beat slightly stronger off-grid events when evidence is comparable");
        grid = reliableGrid(6000);
        data = analysis({ { 30200, 0.82f, 0.95f }, { 42000, 0.88f, 0.95f },
                          { 78200, 0.82f, 0.95f }, { 90000, 0.88f, 0.95f } });
        auto_slicing::Config closeCandidates;
        closeCandidates.minimumBoundaryDistanceFrames = 12000;
        result = makeHybridPlan(source, data, &grid, closeCandidates);
        const auto supportedCuts = result.plan ? cuts(*result.plan) : std::vector<Frame> {};
        expect(result.plan && std::find(supportedCuts.begin(), supportedCuts.end(), 30200)
                                      != supportedCuts.end());
        if (result.plan)
            expect(std::find(supportedCuts.begin(), supportedCuts.end(), 42000) == supportedCuts.end());

        beginTest("Nearby competing transients choose deterministically using strength and grid support");
        data = analysis({ { 30000, 0.85f, 0.95f }, { 30100, 0.855f, 0.95f },
                          { 54000, 0.85f, 0.95f }, { 54100, 0.855f, 0.95f },
                          { 78000, 0.85f, 0.95f }, { 78100, 0.855f, 0.95f } });
        grid = reliableGrid(30000);
        const auto first = makeHybridPlan(source, data, &grid);
        const auto second = makeHybridPlan(source, data, &grid);
        expect(first.plan && second.plan && *first.plan == *second.plan);
        if (first.plan)
        {
            const std::vector<Frame> sourceEvents { 30000, 30100, 54000, 54100, 78000, 78100 };
            for (const auto frame : cuts(*first.plan))
                expect(std::find(sourceEvents.begin(), sourceEvents.end(), frame) != sourceEvents.end());
        }

        beginTest("Pickup before the first grid line is preserved as a transient boundary");
        data = analysis({ { 9000 }, { 30000 }, { 54000 }, { 78000 }, { 102000 } });
        grid = reliableGrid(12000);
        result = makeHybridPlan(source, data, &grid);
        const auto pickupCuts = result.plan ? cuts(*result.plan) : std::vector<Frame> {};
        expect(result.plan && std::find(pickupCuts.begin(), pickupCuts.end(), 9000) != pickupCuts.end());

        beginTest("Non-zero phase and subdivisions are used without cumulative frame rounding");
        data = analysis({ { 30200 }, { 42200 }, { 54200 }, { 66200 }, { 78200 } });
        grid = reliableGrid(6000);
        grid.resolution = Resolution::halfBeat;
        result = makeHybridPlan(source, data, &grid);
        expect(result.plan.has_value());
        if (result.plan)
        {
            for (std::size_t i = 1; i < result.plan->boundaries.size(); ++i)
            {
                expect(result.plan->boundaries[i].frame > result.plan->boundaries[i - 1].frame);
                expect(result.plan->boundaries[i].frame <= totalFrames);
            }
            expect(cuts(*result.plan) == std::vector<Frame>({ 30200, 42200, 54200, 66200, 78200 }));
        }

        beginTest("Ambiguous, unreliable, insufficient and absent grids exactly preserve Transient boundaries");
        data = analysis({ { 13000 }, { 36000 }, { 61000 }, { 90000 }, { 121000 } });
        for (const auto reliability : { Reliability::ambiguous, Reliability::unreliable,
                                        Reliability::insufficientData })
        {
            auto rejected = reliableGrid();
            rejected.reliability = reliability;
            const auto hybrid = makeHybridPlan(source, data, &rejected);
            const auto baseline = makePlan(source, data);
            expect(hybrid.plan && baseline.plan && cuts(*hybrid.plan) == cuts(*baseline.plan));
            if (hybrid.plan)
            {
                expect(hybrid.plan->strategy == Strategy::transient);
                expect(hybrid.plan->diagnostics.gridDisposition == GridDisposition::transientFallback);
                expect(hybrid.plan->diagnostics.gridFallback != GridFallbackReason::none);
            }
        }
        const auto absent = makeHybridPlan(source, data, nullptr);
        const auto baseline = makePlan(source, data);
        expect(absent.plan && baseline.plan && cuts(*absent.plan) == cuts(*baseline.plan));
        expect(absent.plan && absent.plan->diagnostics.gridFallback == GridFallbackReason::missingGrid);

        beginTest("Stale sample, revision, generation and mismatched geometry fall back safely");
        data = analysis({ { 12000 }, { 36000 }, { 60000 }, { 84000 } });
        const auto assertFallback = [&](BeatGrid rejected, GridFallbackReason expected)
        {
            const auto rejectedPlan = makeHybridPlan(source, data, &rejected);
            const auto transientPlan = makePlan(source, data);
            expect(rejectedPlan.plan && transientPlan.plan
                   && cuts(*rejectedPlan.plan) == cuts(*transientPlan.plan));
            expect(rejectedPlan.plan && rejectedPlan.plan->diagnostics.gridFallback == expected);
        };
        grid = reliableGrid(); grid.sampleId++;
        assertFallback(grid, GridFallbackReason::sampleMismatch);
        grid = reliableGrid(); grid.sampleRevision++;
        assertFallback(grid, GridFallbackReason::revisionMismatch);
        grid = reliableGrid(); grid.analysisGeneration++;
        assertFallback(grid, GridFallbackReason::generationMismatch);
        grid = reliableGrid(); grid.totalFrames--;
        assertFallback(grid, GridFallbackReason::geometryMismatch);
        grid = reliableGrid(); grid.phaseOffsetFrames = *grid.beatPeriodFrames;
        assertFallback(grid, GridFallbackReason::invalidGrid);

        beginTest("Short source and silence retain existing one-slice fallback");
        auto shortSource = source;
        shortSource.totalFrames = 2000;
        auto shortAnalysis = analysis({ { 1000 } });
        auto* shortTransients = &*shortAnalysis.transients;
        shortTransients->sampleCount = shortSource.totalFrames;
        shortTransients->positions[0].samplePosition = 1000;
        shortTransients->positions[0].timeSeconds = 1000.0 / sampleRate;
        grid = reliableGrid(); grid.totalFrames = shortSource.totalFrames;
        result = makeHybridPlan(shortSource, shortAnalysis, &grid);
        expect(result.plan && result.plan->strategy == Strategy::wholeSample
               && result.plan->sliceCount() == 1);
        data = analysis({});
        grid = reliableGrid();
        result = makeHybridPlan(source, data, &grid);
        expect(result.plan && result.plan->strategy == Strategy::wholeSample
               && result.plan->diagnostics.fallback == FallbackReason::noTransients);

        beginTest("Dense events and maximum slice count obey planner constraints");
        data = analysis({});
        auto& events = data.transients->positions;
        for (Frame frame = 3000; frame < totalFrames - 3000; frame += 45)
            events.push_back({ static_cast<double>(frame) / sampleRate, .96f, .95f, frame,
                static_cast<double>(frame) / static_cast<double>(totalFrames - 1), .9f });
        data.transients->totalEventCount = events.size();
        data.transients->detectionStatus = TransientDetectionStatus::detected;
        auto_slicing::Config config; config.maximumSlices = 7;
        grid = reliableGrid();
        result = makeHybridPlan(source, data, &grid, config);
        expect(result.plan && result.plan->sliceCount() <= 7);
        if (result.plan)
        {
            expect(!validatePlan(*result.plan, source, config));
            for (const auto& boundary : result.plan->boundaries)
                expect(boundary.frame >= 0 && boundary.frame <= totalFrames);
        }

        beginTest("Large frame spans preserve deterministic, strictly ordered frame boundaries");
        auto longSource = source;
        longSource.totalFrames = std::numeric_limits<Frame>::max();
        auto longAnalysis = analysis({ { 12000 }, { 24000 }, { 36000 } });
        longAnalysis.transients->sampleCount = longSource.totalFrames;
        for (auto& event : longAnalysis.transients->positions)
            event.normalizedPosition = static_cast<double>(event.samplePosition)
                                     / static_cast<double>(longSource.totalFrames - 1);
        grid = reliableGrid();
        grid.totalFrames = longSource.totalFrames;
        result = makeHybridPlan(longSource, longAnalysis, &grid);
        expect(result.plan.has_value());
        if (result.plan)
        {
            expect(!validatePlan(*result.plan, longSource));
            expect(std::is_sorted(result.plan->boundaries.begin(), result.plan->boundaries.end(),
                [](const auto& a, const auto& b) { return a.frame < b.frame; }));
        }
    }
};
}

juce::UnitTest* getHybridSlicePlannerTest()
{
    static HybridSlicePlannerTests test;
    return &test;
}
