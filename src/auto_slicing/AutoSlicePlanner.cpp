#include "AutoSlicePlanner.h"
#include "BeatGridEstimator.h"
#include "../analysis/AnalysisTypes.h"

#include <algorithm>
#include <cmath>
#include <compare>
#include <limits>
#include <utility>

namespace auto_slicing
{
namespace
{
bool isUnit(float value) noexcept
{
    return std::isfinite(value) && value >= 0.0f && value <= 1.0f;
}

// Metadata and configuration come from the same source and policy, so exact
// numeric equality is intentional. An unordered comparison never matches.
bool sameValue(double left, double right) noexcept
{
    return std::is_eq(left <=> right);
}

std::optional<Error> validateSource(const Source& source) noexcept
{
    if (source.sampleId == 0 || source.sampleRevision == 0 || source.analysisGeneration == 0)
        return Error { ErrorKind::input, "Missing sample identity, revision or analysis generation" };
    if (source.totalFrames <= 0 || !std::isfinite(source.sampleRate) || source.sampleRate <= 0.0)
        return Error { ErrorKind::input, "Source requires positive PCM length and a finite positive sample rate" };
    return std::nullopt;
}

std::optional<Error> validateConfig(const Config& config, const Source& source) noexcept
{
    const auto musicalFrames = std::ceil(config.minimumSliceSeconds * source.sampleRate);
    // Exclusive upper bound is exactly representable even if double rounds INT64_MAX up.
    if (config.engineMinimumFrames <= 0 || config.minimumBoundaryDistanceFrames < 0
        || !std::isfinite(config.minimumSliceSeconds) || config.minimumSliceSeconds < 0.0
        || musicalFrames >= 0x1p63 || !isUnit(config.sensitivity) || !isUnit(config.minimumSignificance)
        || config.maximumSlices == 0 || config.maximumSlices > Config::maximumAutoSlices
        || !std::isfinite(config.gridAssistWeight) || config.gridAssistWeight < 0.0f
        || config.gridAssistWeight > 0.5f || !std::isfinite(config.gridMatchRadiusSeconds)
        || config.gridMatchRadiusSeconds <= 0.0 || config.gridMatchRadiusSeconds > 0.1
        || !std::isfinite(config.gridMatchRadiusBeatFraction)
        || config.gridMatchRadiusBeatFraction <= 0.0 || config.gridMatchRadiusBeatFraction > 0.25)
        return Error { ErrorKind::configuration, "Invalid slice, grid-assist, sensitivity, significance or count configuration" };
    return std::nullopt;
}

Frame minimumDuration(const Config& config, const Source& source) noexcept
{
    return std::max(config.engineMinimumFrames,
                    static_cast<Frame>(std::ceil(config.minimumSliceSeconds * source.sampleRate)));
}

bool isFallbackReason(FallbackReason reason) noexcept
{
    switch (reason)
    {
        case FallbackReason::noTransients:
        case FallbackReason::weakTransients:
        case FallbackReason::noFeasibleSplit:
        case FallbackReason::shortSource:
        case FallbackReason::sliceLimit:
        case FallbackReason::analysisFailed:
        case FallbackReason::truncatedAnalysis: return true;
        case FallbackReason::none: return false;
    }
    return false;
}

bool isCancelled(const AnalysisCancellationToken* token) noexcept
{
    return token != nullptr && token->isCancellationRequested();
}

Result cancelledResult() noexcept
{
    return { std::nullopt, Error { ErrorKind::cancelled, "Auto slicing cancelled" } };
}

struct Candidate
{
    Frame frame;
    double benefit;
};

std::optional<double> supportFromGrid(Frame frame, const beat_grid::BeatGrid& grid,
                                      const Config& config) noexcept
{
    if (!grid.beatPeriodFrames || !grid.phaseOffsetFrames
        || !std::isfinite(*grid.beatPeriodFrames) || *grid.beatPeriodFrames <= 0.0
        || !std::isfinite(*grid.phaseOffsetFrames) || !isUnit(grid.bpmConfidence)
        || !isUnit(grid.phaseConfidence))
        return std::nullopt;

    int divisor = 1;
    switch (grid.resolution)
    {
        case beat_grid::Resolution::beat: divisor = 1; break;
        case beat_grid::Resolution::halfBeat: divisor = 2; break;
        case beat_grid::Resolution::quarterBeat: divisor = 4; break;
        case beat_grid::Resolution::eighthBeat: divisor = 8; break;
        case beat_grid::Resolution::sixteenthBeat: divisor = 16; break;
        default: return std::nullopt;
    }

    const auto tick = *grid.beatPeriodFrames / static_cast<double>(divisor);
    const auto relative = (static_cast<long double>(frame)
                           - static_cast<long double>(*grid.phaseOffsetFrames))
                        / static_cast<long double>(tick);
    if (!std::isfinite(relative)
        || relative < static_cast<long double>(std::numeric_limits<std::int64_t>::min())
        || relative > static_cast<long double>(std::numeric_limits<std::int64_t>::max()))
        return 0.0;

    const auto nearestTick = std::round(relative);
    const auto nearestFrame = static_cast<long double>(*grid.phaseOffsetFrames)
                            + nearestTick * static_cast<long double>(tick);
    const auto distance = std::abs(static_cast<long double>(frame) - nearestFrame);
    const auto radius = std::min({ config.gridMatchRadiusSeconds * grid.sampleRate,
                                   config.gridMatchRadiusBeatFraction * *grid.beatPeriodFrames,
                                   tick * 0.5 });
    if (!std::isfinite(radius) || radius <= 0.0 || distance > radius)
        return 0.0;

    const auto proximity = 1.0 - static_cast<double>(distance / radius);
    return proximity * static_cast<double>(grid.bpmConfidence)
           * static_cast<double>(grid.phaseConfidence);
}

GridFallbackReason gridMismatch(const Source& source, const beat_grid::BeatGrid* grid) noexcept
{
    if (grid == nullptr)
        return GridFallbackReason::missingGrid;
    if (grid->sampleId != source.sampleId)
        return GridFallbackReason::sampleMismatch;
    if (grid->sampleRevision != source.sampleRevision)
        return GridFallbackReason::revisionMismatch;
    if (grid->analysisGeneration != source.analysisGeneration)
        return GridFallbackReason::generationMismatch;
    if (grid->totalFrames != source.totalFrames || !sameValue(grid->sampleRate, source.sampleRate))
        return GridFallbackReason::geometryMismatch;
    switch (grid->reliability)
    {
        case beat_grid::Reliability::reliable:
            if (!grid->phaseOffsetFrames || !grid->beatPeriodFrames)
                return GridFallbackReason::missingPhase;
            if (!grid->bpm || !std::isfinite(*grid->bpm) || *grid->bpm <= 0.0
                || !std::isfinite(*grid->beatPeriodFrames) || *grid->beatPeriodFrames <= 0.0
                || !std::isfinite(*grid->phaseOffsetFrames) || *grid->phaseOffsetFrames < 0.0
                || *grid->phaseOffsetFrames >= *grid->beatPeriodFrames
                || !isUnit(grid->bpmConfidence) || !isUnit(grid->phaseConfidence))
                return GridFallbackReason::invalidGrid;
            switch (grid->resolution)
            {
                case beat_grid::Resolution::beat:
                case beat_grid::Resolution::halfBeat:
                case beat_grid::Resolution::quarterBeat:
                case beat_grid::Resolution::eighthBeat:
                case beat_grid::Resolution::sixteenthBeat: break;
                default: return GridFallbackReason::invalidGrid;
            }
            return GridFallbackReason::none;
        case beat_grid::Reliability::ambiguous: return GridFallbackReason::ambiguous;
        case beat_grid::Reliability::unreliable: return GridFallbackReason::unreliable;
        case beat_grid::Reliability::insufficientData: return GridFallbackReason::insufficientData;
    }
    return GridFallbackReason::unreliable;
}

double eventSignificance(const Transient& event) noexcept
{
    // Strength and flux are normalized by the analyzer. Confidence, when supplied,
    // attenuates weak evidence. Missing confidence leaves that evidence unweighted.
    const auto confidenceWeight = event.confidence ? 0.35 + 0.65 * *event.confidence : 1.0;
    return event.strength * confidenceWeight * (0.85 + 0.15 * event.spectralFlux);
}

// Weighted interval selection by cut count. Each row gives the best total benefit
// for exactly k cuts in a prefix. The growing cost of each extra cut avoids filling
// the budget with marginal attacks. Equal scores keep the earlier prefix or fewer cuts.
std::optional<std::vector<Boundary>> chooseBoundaries(const std::vector<Candidate>& candidates,
                                                       Frame spacing, std::size_t maxCuts,
                                                       const AnalysisCancellationToken* cancellation)
{
    const auto count = candidates.size();
    maxCuts = std::min(maxCuts, count);
    std::vector<std::size_t> compatiblePrefix(count);
    std::size_t compatible = 0;
    for (std::size_t i = 0; i < count; ++i)
    {
        if (isCancelled(cancellation))
            return std::nullopt;
        while (compatible < i && candidates[i].frame - candidates[compatible].frame >= spacing)
            ++compatible;
        compatiblePrefix[i] = compatible;
    }

    constexpr double impossible = -std::numeric_limits<double>::infinity();
    constexpr double additionalCutCost = 0.015;
    std::vector<double> previous(count + 1, 0.0);
    std::vector<double> current(count + 1, impossible);
    std::vector<std::vector<bool>> selected(maxCuts, std::vector<bool>(count));
    std::size_t bestCuts = 0;
    double bestScore = 0.0;

    for (std::size_t cuts = 1; cuts <= maxCuts; ++cuts)
    {
        for (std::size_t i = 0; i < count; ++i)
        {
            if (isCancelled(cancellation))
                return std::nullopt;
            const auto take = previous[compatiblePrefix[i]] + candidates[i].benefit;
            selected[cuts - 1][i] = take > current[i];
            current[i + 1] = selected[cuts - 1][i] ? take : current[i];
        }

        const auto cutCost = additionalCutCost * static_cast<double>(cuts * (cuts - 1)) / 2.0;
        if (current.back() - cutCost > bestScore)
        {
            bestScore = current.back() - cutCost;
            bestCuts = cuts;
        }
        std::swap(previous, current);
        current.front() = impossible;
    }

    std::vector<Boundary> cuts;
    cuts.reserve(bestCuts);
    for (auto prefix = count; bestCuts > 0 && prefix > 0; )
    {
        const auto index = prefix - 1;
        if (selected[bestCuts - 1][index])
        {
            cuts.push_back({ candidates[index].frame, BoundaryOrigin::transient });
            --bestCuts;
            prefix = compatiblePrefix[index];
        }
        else
            --prefix;
    }
    std::reverse(cuts.begin(), cuts.end());
    return cuts;
}
}

bool Source::operator==(const Source& other) const noexcept
{
    return sampleId == other.sampleId && sampleRevision == other.sampleRevision
        && analysisGeneration == other.analysisGeneration && totalFrames == other.totalFrames
        && sameValue(sampleRate, other.sampleRate);
}

bool Config::operator==(const Config& other) const noexcept
{
    return engineMinimumFrames == other.engineMinimumFrames
        && sameValue(minimumSliceSeconds, other.minimumSliceSeconds)
        && minimumBoundaryDistanceFrames == other.minimumBoundaryDistanceFrames
        && sameValue(sensitivity, other.sensitivity)
        && sameValue(minimumSignificance, other.minimumSignificance)
        && maximumSlices == other.maximumSlices
        && sameValue(gridAssistWeight, other.gridAssistWeight)
        && sameValue(gridMatchRadiusSeconds, other.gridMatchRadiusSeconds)
        && sameValue(gridMatchRadiusBeatFraction, other.gridMatchRadiusBeatFraction);
}

std::optional<Slice> Plan::sliceAt(std::size_t index) const noexcept
{
    if (index >= sliceCount())
        return std::nullopt;
    return Slice { boundaries[index], boundaries[index + 1] };
}

std::optional<Error> validatePlan(const Plan& plan, const Source& expectedSource,
                                  const Config& expectedConfig) noexcept
{
    if (const auto error = validateSource(expectedSource))
        return error;
    if (plan.source != expectedSource)
        return Error { ErrorKind::input, "Plan source or revision differs from the expected source" };
    if (const auto error = validateConfig(expectedConfig, expectedSource))
        return error;
    if (plan.config != expectedConfig)
        return Error { ErrorKind::configuration, "Plan configuration differs from the expected configuration" };
    if (plan.algorithmVersion != Plan::currentAlgorithmVersion)
        return Error { ErrorKind::structure, "Unsupported planner algorithm version" };

    const auto& boundaries = plan.boundaries;
    const auto length = expectedSource.totalFrames;
    const auto duration = minimumDuration(expectedConfig, expectedSource);
    if (boundaries.size() < 2)
        return Error { ErrorKind::structure, "Plan contains no slice" };
    if (boundaries.front() != Boundary { 0, BoundaryOrigin::sourceEdge }
        || boundaries.back() != Boundary { length, BoundaryOrigin::sourceEdge })
        return Error { ErrorKind::structure, "Plan must cover both source edges" };
    if (plan.sliceCount() > expectedConfig.maximumSlices)
        return Error { ErrorKind::configuration, "Slice count exceeds the configured limit" };

    switch (plan.strategy)
    {
        case Strategy::wholeSample:
            if (plan.sliceCount() != 1 || !isFallbackReason(plan.diagnostics.fallback))
                return Error { ErrorKind::structure, "Whole-sample plan requires one slice and a fallback reason" };
            break;
        case Strategy::transient:
            if (plan.sliceCount() < 2 || plan.diagnostics.fallback != FallbackReason::none
                || plan.diagnostics.gridDisposition == GridDisposition::assisted
                || plan.diagnostics.gridSupportedEvents != 0)
                return Error { ErrorKind::structure, "Transient plan requires at least one cut and no fallback reason" };
            break;
        case Strategy::conservativePrototype:
            if (plan.sliceCount() < 2 || plan.diagnostics.fallback != FallbackReason::none
                || plan.diagnostics.gridDisposition != GridDisposition::notApplicable
                || plan.diagnostics.gridFallback != GridFallbackReason::none
                || plan.diagnostics.gridSupportedEvents != 0)
                return Error { ErrorKind::structure, "Conservative prototype requires cuts and no fallback or grid claim" };
            break;
        case Strategy::hybrid:
            if (plan.sliceCount() < 2 || plan.diagnostics.fallback != FallbackReason::none
                || plan.diagnostics.gridFallback != GridFallbackReason::none
                || plan.diagnostics.gridDisposition != GridDisposition::assisted
                || plan.diagnostics.gridSupportedEvents == 0)
                return Error { ErrorKind::structure, "Hybrid plan requires cuts supported by a matched reliable grid" };
            break;
        default:
            return Error { ErrorKind::structure, "Unknown slicing strategy" };
    }

    if (plan.diagnostics.belowEngineMinimum != (length < expectedConfig.engineMinimumFrames))
        return Error { ErrorKind::structure, "Incorrect engine minimum diagnostic" };

    for (std::size_t i = 1; i < boundaries.size(); ++i)
    {
        const auto& boundary = boundaries[i];
        const auto previous = boundaries[i - 1].frame;
        if (boundary.frame <= previous || boundary.frame > length)
            return Error { ErrorKind::structure, "Boundaries must increase strictly within the source" };
        if (i + 1 < boundaries.size())
        {
            const bool validOrigin = plan.strategy == Strategy::conservativePrototype
                ? boundary.origin == BoundaryOrigin::fusedCandidate
                : boundary.origin == BoundaryOrigin::transient || boundary.origin == BoundaryOrigin::gridAssisted;
            if (!validOrigin)
                return Error { ErrorKind::structure, "Interior boundary provenance does not match the strategy" };
        }
        if (plan.strategy == Strategy::transient && boundary.origin == BoundaryOrigin::gridAssisted)
            return Error { ErrorKind::structure, "Transient plan cannot claim grid-assisted provenance" };
        if (plan.strategy != Strategy::wholeSample && boundary.frame - previous < duration)
            return Error { ErrorKind::configuration, "Slice is shorter than the configured minimum" };
        if (plan.strategy != Strategy::wholeSample
            && boundary.frame - previous < expectedConfig.minimumBoundaryDistanceFrames)
            return Error { ErrorKind::configuration, "Boundaries are closer than the configured distance" };
    }
    return std::nullopt;
}

namespace
{
Result makePlanInternal(const Source& source, const AnalysisResult& analysis, const Config& config,
                        const AnalysisCancellationToken* cancellation,
                        const beat_grid::BeatGrid* matchedGrid, bool hybrid)
{
    if (const auto error = validateSource(source))
        return { std::nullopt, error };
    if (const auto error = validateConfig(config, source))
        return { std::nullopt, error };
    if (analysis.identity != AnalysisIdentity { source.sampleId, source.analysisGeneration })
        return { std::nullopt, Error { ErrorKind::input, "Analysis belongs to a different sample or generation" } };
    if (isCancelled(cancellation) || analysis.status == AnalysisStatus::cancelled)
        return cancelledResult();
    if (analysis.status != AnalysisStatus::completed && analysis.status != AnalysisStatus::failed)
        return { std::nullopt, Error { ErrorKind::input, "Analysis has not completed" } };

    Plan plan;
    plan.source = source;
    plan.config = config;
    plan.diagnostics.belowEngineMinimum = source.totalFrames < config.engineMinimumFrames;

    const auto finish = [&](FallbackReason reason, std::vector<Boundary> cuts = {}) -> Result
    {
        if (isCancelled(cancellation))
            return cancelledResult();
        plan.strategy = cuts.empty() ? Strategy::wholeSample
                       : hybrid ? Strategy::hybrid : Strategy::transient;
        plan.diagnostics.fallback = reason;
        plan.boundaries.reserve(cuts.size() + 2);
        plan.boundaries.push_back({ 0, BoundaryOrigin::sourceEdge });
        plan.boundaries.insert(plan.boundaries.end(), cuts.begin(), cuts.end());
        plan.boundaries.push_back({ source.totalFrames, BoundaryOrigin::sourceEdge });
        if (const auto error = validatePlan(plan, source, config))
            return { std::nullopt, error };
        return { std::move(plan), std::nullopt };
    };

    const auto duration = minimumDuration(config, source);
    if (analysis.status == AnalysisStatus::failed)
        return finish(FallbackReason::analysisFailed);

    const auto* transients = analysis.transients ? &*analysis.transients : nullptr;
    if (transients == nullptr)
        return finish(source.totalFrames / 2 < duration ? FallbackReason::shortSource
                                                       : FallbackReason::noTransients);

    plan.diagnostics.reportedEvents = transients->totalEventCount;
    const auto status = transients->detectionStatus;
    const auto stored = transients->positions.size();
    if (transients->sampleCount != source.totalFrames || !sameValue(transients->sampleRate, source.sampleRate)
        || (status == TransientDetectionStatus::detected && stored != transients->totalEventCount)
        || (status == TransientDetectionStatus::insufficientData && (stored != 0 || transients->totalEventCount != 0))
        || (status == TransientDetectionStatus::truncated && stored >= transients->totalEventCount)
        || (status != TransientDetectionStatus::detected && status != TransientDetectionStatus::insufficientData
            && status != TransientDetectionStatus::truncated))
        return { std::nullopt, Error { ErrorKind::input, "Transient analysis has inconsistent geometry or event counts" } };

    const auto spacing = std::max(duration, config.minimumBoundaryDistanceFrames);
    const auto windowWidth = std::max<Frame>(1, spacing / 4);
    const auto threshold = config.minimumSignificance
                         + (1.0 - config.sensitivity) * (1.0 - config.minimumSignificance) * 0.30;
    std::vector<Candidate> candidates;
    Frame previous = -1;
    bool hasSignificantEvent = false;
    for (const auto& event : transients->positions)
    {
        if (isCancelled(cancellation))
            return cancelledResult();
        const auto frame = static_cast<Frame>(event.samplePosition);
        if (frame <= previous || frame >= source.totalFrames || !isUnit(event.strength)
            || !isUnit(event.spectralFlux) || (event.confidence && !isUnit(*event.confidence)))
            return { std::nullopt, Error { ErrorKind::input, "Invalid or unordered transient position or score" } };
        previous = frame;

        const auto benefit = eventSignificance(event) - threshold;
        if (benefit <= 0.0)
            continue;
        hasSignificantEvent = true;
        if (frame < spacing || source.totalFrames - frame < spacing)
            continue;
        ++plan.diagnostics.eligibleEvents;

        // Retain the strongest attack in each small time window. Use sparse windows
        // so a long source with few attacks never allocates by PCM length.
        auto supportValue = 0.0;
        if (matchedGrid != nullptr)
        {
            const auto support = supportFromGrid(frame, *matchedGrid, config);
            if (!support)
                return { std::nullopt, Error { ErrorKind::input, "Reliable beat grid has invalid phase geometry" } };
            supportValue = *support;
        }
        const auto totalBenefit = benefit + config.gridAssistWeight * supportValue;
        // Grid evidence only breaks close calls; a stronger attack outside the
        // match window receives no grid penalty or artificial displacement.
        if (candidates.empty() || candidates.back().frame / windowWidth != frame / windowWidth)
            candidates.push_back({ frame, totalBenefit });
        else if (totalBenefit > candidates.back().benefit)
            candidates.back() = { frame, totalBenefit };
    }

    plan.diagnostics.retainedCandidates = candidates.size();
    if (source.totalFrames / 2 < duration)
        return finish(FallbackReason::shortSource);
    if (status == TransientDetectionStatus::truncated)
        return finish(FallbackReason::truncatedAnalysis);
    if (stored == 0)
        return finish(FallbackReason::noTransients);
    if (!hasSignificantEvent)
        return finish(FallbackReason::weakTransients);
    if (candidates.empty())
        return finish(FallbackReason::noFeasibleSplit);
    if (config.maximumSlices == 1)
        return finish(FallbackReason::sliceLimit);

    auto cuts = chooseBoundaries(candidates, spacing, config.maximumSlices - 1, cancellation);
    if (!cuts)
        return cancelledResult();
    for (auto& cut : *cuts)
    {
        if (matchedGrid != nullptr)
        {
            const auto support = supportFromGrid(cut.frame, *matchedGrid, config);
            if (support && *support > 0.0 && config.gridAssistWeight > 0.0f)
            {
                cut.origin = BoundaryOrigin::gridAssisted;
                ++plan.diagnostics.gridSupportedEvents;
            }
        }
    }
    if (matchedGrid != nullptr)
    {
        plan.diagnostics.gridDisposition = plan.diagnostics.gridSupportedEvents > 0
            ? GridDisposition::assisted : GridDisposition::reliableNoMatch;
        hybrid = plan.diagnostics.gridSupportedEvents > 0;
    }
    return finish(FallbackReason::none, std::move(*cuts));
}
}

Result makePlan(const Source& source, const AnalysisResult& analysis, const Config& config,
                const AnalysisCancellationToken* cancellation)
{
    return makePlanInternal(source, analysis, config, cancellation, nullptr, false);
}

Result makeHybridPlan(const Source& source, const AnalysisResult& analysis,
                      const beat_grid::BeatGrid* grid, const Config& config,
                      const AnalysisCancellationToken* cancellation)
{
    const auto rejection = gridMismatch(source, grid);
    if (rejection != GridFallbackReason::none)
    {
        auto result = makePlanInternal(source, analysis, config, cancellation, nullptr, false);
        if (result.plan)
        {
            result.plan->diagnostics.gridFallback = rejection;
            result.plan->diagnostics.gridDisposition = GridDisposition::transientFallback;
        }
        return result;
    }

    auto result = makePlanInternal(source, analysis, config, cancellation, grid, true);
    if (result.plan && result.plan->strategy == Strategy::wholeSample)
        result.plan->diagnostics.gridDisposition = GridDisposition::reliableNoMatch;
    return result;
}
}
