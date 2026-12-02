#include "ConservativePrototype.h"
#include "../analysis/AnalysisTypes.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <tuple>

namespace auto_slicing::conservative
{
namespace
{
constexpr double minSeconds = .16;
constexpr int maxSlices = 16;
constexpr double shortSeconds = .28;
constexpr double shortWeight = .30;
constexpr double balanceWeight = .12;

double supportOf(const Candidate& candidate)
{
    // Exact C.19 family order: beat, energy, spectral, transient.
    std::array<double, 4> scores {};
    std::array<bool, 4> seen {};
    for (const auto& event : candidate.evidence)
    {
        const auto confidence = std::clamp(event.confidence, 0., 1.);
        const auto family = event.kind == Kind::beat ? 0u
            : event.kind == Kind::energy || event.kind == Kind::reentry ? 1u
            : event.kind == Kind::transient ? 3u : 2u;
        // C.18 stores threshold at the representative's top level; C.19
        // reads evidence elements, which have no threshold. Preserve that
        // effective denominator for parity, even though we retain the source value.
        const auto value = family == 3u
            ? .55 * std::clamp(event.score / 1e-12, 0., 1.) + .45 * confidence : confidence;
        seen[family] = true;
        scores[family] = std::max(scores[family], value);
    }
    const auto count = static_cast<double>(std::count(seen.begin(), seen.end(), true));
    return std::min(1., .75 * *std::max_element(scores.begin(), scores.end())
                        + .25 * (((scores[0] + scores[1]) + scores[2]) + scores[3]) / count);
}

struct Path
{
    double support = 0;
    double balanceLoss = 0;
    double shortLoss = 0;
    std::array<Frame, maxSlices - 1> frames {};

    void addSegment(double seconds, double target)
    {
        const auto logRatio = std::log(std::max(seconds, 1e-9) / target);
        const auto deficit = std::max(0., shortSeconds - seconds);
        balanceLoss += logRatio * logRatio;
        shortLoss += deficit * deficit;
    }
    double objective(double cost = 0) const
    {
        return support - cost - balanceWeight * balanceLoss - shortWeight * shortLoss;
    }
};
}

Outcome evaluate(const Source& expected, const Plan& baseline, const Source& candidateSource,
                 std::span<const Evidence> evidence, bool inspectUnconditionally,
                 const AnalysisCancellationToken* cancellation)
{
    Outcome out;
    const auto cancelled = [cancellation] { return cancellation && cancellation->isCancellationRequested(); };
    const auto fail = [&out](ErrorKind kind, std::string_view reason)
    {
        out.reason = reason;
        out.error = Error { kind, reason };
        out.chosen.reset();
        return std::move(out);
    };

    if (cancelled())
        return fail(ErrorKind::cancelled, "cancelled");
    if (const auto error = validatePlan(baseline, expected, baseline.config))
        return fail(error->kind, error->message);
    if (baseline.strategy != Strategy::transient && baseline.strategy != Strategy::wholeSample)
        return fail(ErrorKind::input, "expected_transient_baseline");
    if (candidateSource != expected)
        return fail(ErrorKind::input, "stale_candidate_source");
    if (std::ceil(minSeconds * expected.sampleRate) >= 0x1p63)
        return fail(ErrorKind::input, "prototype_spacing_out_of_range");
    out.chosen = baseline;

    Frame longestStart = 0;
    for (std::size_t i = 0; i < baseline.sliceCount(); ++i)
    {
        const auto slice = *baseline.sliceAt(i);
        const auto length = slice.end.frame - slice.start.frame;
        if (length > out.longestBaselineSlice)
        {
            out.longestBaselineSlice = length;
            longestStart = slice.start.frame;
        }
    }

    auto config = baseline.config;
    config.minimumSliceSeconds = minSeconds;
    config.maximumSlices = std::min<std::size_t>(config.maximumSlices, maxSlices);
    const auto spacing = std::max({ config.engineMinimumFrames, config.minimumBoundaryDistanceFrames,
        static_cast<Frame>(std::ceil(minSeconds * expected.sampleRate)) });
    // C.18 uses round-to-even. Rates ending in a half frame are uncommon
    // but an explicit tie rule avoids dependence on the process rounding mode.
    const auto window = .02 * expected.sampleRate;
    const auto lower = static_cast<Frame>(std::floor(window));
    const auto tolerance = std::max<Frame>(1, lower + (window - static_cast<double>(lower) > .5
        || (window - static_cast<double>(lower) == .5 && lower % 2 != 0)));

    if (evidence.size() > 4096)
    {
        out.reason = "evidence_budget";
        return out;
    }
    std::vector<Evidence> sorted(evidence.begin(), evidence.end());
    for (const auto& e : sorted)
        if (e.frame <= 0 || e.frame >= expected.totalFrames || e.kind < Kind::bandTexture || e.kind > Kind::transient
            || !std::isfinite(e.score) || !std::isfinite(e.confidence) || !std::isfinite(e.threshold))
            return fail(ErrorKind::input, "invalid_candidate_evidence");
    std::stable_sort(sorted.begin(), sorted.end(), [](const auto& a, const auto& b)
    {
        return std::tie(a.frame, a.kind) < std::tie(b.frame, b.kind);
    });
    for (const auto& e : sorted)
    {
        if (out.candidates.empty() || e.frame - out.candidates.back().frame > tolerance)
            out.candidates.push_back({ e.frame, e.score, {e} });
        else
        {
            auto& current = out.candidates.back();
            current.evidence.push_back(e);
            if (std::tie(e.score, e.frame) > std::tie(current.representativeScore, current.frame))
            {
                current.frame = e.frame;
                current.representativeScore = e.score;
            }
        }
    }

    std::vector<Candidate*> admitted;
    Frame lastSupported = longestStart;
    const auto longestEnd = longestStart + out.longestBaselineSlice;
    for (auto& candidate : out.candidates)
    {
        candidate.support = supportOf(candidate);
        if (candidate.frame < spacing || expected.totalFrames - candidate.frame < spacing)
            candidate.disposition = Disposition::edge;
        else if (candidate.support < .52)
            candidate.disposition = Disposition::belowSupport;
        else
        {
            admitted.push_back(&candidate);
            if (candidate.frame - lastSupported >= spacing && longestEnd - candidate.frame >= spacing)
            {
                ++out.supportedSplitsInLongest;
                lastSupported = candidate.frame;
            }
        }
    }

    const auto fallback = baseline.diagnostics.fallback;
    const bool usableAnalysis = fallback == FallbackReason::none || fallback == FallbackReason::weakTransients
        || fallback == FallbackReason::noTransients || fallback == FallbackReason::noFeasibleSplit;
    out.weakTransientPlan = usableAnalysis && baseline.sliceCount() <= 2
        && static_cast<double>(out.longestBaselineSlice) / expected.totalFrames >= 2. / 3.
        && static_cast<double>(out.longestBaselineSlice) / expected.sampleRate >= 4 * shortSeconds
        && out.supportedSplitsInLongest >= 2;
    out.reason = !usableAnalysis ? "baseline_analysis_or_policy_fallback"
        : baseline.sliceCount() > 2 ? "baseline_has_multiple_cuts"
        : static_cast<double>(out.longestBaselineSlice) / expected.totalFrames < 2. / 3.
            ? "no_dominant_interval"
        : static_cast<double>(out.longestBaselineSlice) / expected.sampleRate < 4 * shortSeconds
            ? "dominant_interval_too_short"
        : out.supportedSplitsInLongest < 2 ? "insufficient_support_inside_dominant_interval"
        : "sparse_baseline_with_supported_dominant_interval";
    if (!out.weakTransientPlan && !inspectUnconditionally)
        return out;
    if (admitted.size() > 512 || expected.totalFrames < spacing)
    {
        out.reason = admitted.size() > 512 ? "selection_budget" : "source_below_prototype_minimum";
        return out;
    }

    out.tried = true;
    Path best;
    const auto rate = expected.sampleRate;
    const auto maxCuts = std::min(admitted.size(), config.maximumSlices - 1);
    for (std::size_t cuts = 1; cuts <= maxCuts; ++cuts)
    {
        const auto target = (expected.totalFrames / rate) / static_cast<double>(cuts + 1);
        std::vector<std::optional<Path>> states(admitted.size()), next(admitted.size());
        for (std::size_t i = 0; i < admitted.size(); ++i)
        {
            Path path;
            path.support = admitted[i]->support;
            path.frames[0] = admitted[i]->frame;
            path.addSegment(admitted[i]->frame / rate, target);
            states[i] = path;
        }
        for (std::size_t count = 2; count <= cuts; ++count)
        {
            if (cancelled())
                return fail(ErrorKind::cancelled, "cancelled");
            std::fill(next.begin(), next.end(), std::nullopt);
            for (std::size_t i = 0; i < admitted.size(); ++i)
                for (std::size_t j = 0; j < i; ++j)
                {
                    const auto delta = admitted[i]->frame - admitted[j]->frame;
                    if (!states[j] || delta < spacing)
                        continue;
                    auto path = *states[j];
                    path.frames[count - 1] = admitted[i]->frame;
                    path.support += admitted[i]->support;
                    path.addSegment(delta / rate, target);
                    auto& current = next[i];
                    if (!current || path.objective() > current->objective()
                        || (path.objective() == current->objective() && path.frames < current->frames))
                        current = path;
                }
            states.swap(next);
        }
        for (std::size_t i = 0; i < admitted.size(); ++i)
        {
            if (!states[i])
                continue;
            auto path = *states[i];
            path.addSegment((expected.totalFrames - admitted[i]->frame) / rate, target);
            const auto cost = .08 * cuts * (cuts - 1) / 2.;
            const auto score = path.objective(cost);
            if (score > out.score + 1e-12
                || (std::abs(score - out.score) <= 1e-12 && path.frames < best.frames))
            {
                out.score = score;
                best = path;
            }
        }
    }

    if (cancelled())
        return fail(ErrorKind::cancelled, "cancelled");
    Plan plan;
    plan.source = expected;
    plan.config = config;
    plan.strategy = Strategy::conservativePrototype;
    plan.diagnostics.reportedEvents = evidence.size();
    plan.diagnostics.eligibleEvents = admitted.size();
    plan.diagnostics.retainedCandidates = admitted.size();
    plan.diagnostics.belowEngineMinimum = expected.totalFrames < config.engineMinimumFrames;
    plan.boundaries.push_back({ 0, BoundaryOrigin::sourceEdge });
    for (const auto frame : best.frames)
    {
        if (frame == 0)
            break;
        const auto it = std::lower_bound(admitted.begin(), admitted.end(), frame,
            [](const Candidate* candidate, Frame value) { return candidate->frame < value; });
        (*it)->disposition = Disposition::selected;
        plan.boundaries.push_back({ frame, BoundaryOrigin::fusedCandidate });
    }
    plan.boundaries.push_back({ expected.totalFrames, BoundaryOrigin::sourceEdge });
    if (plan.sliceCount() == 1)
    {
        plan.strategy = Strategy::wholeSample;
        plan.diagnostics.fallback = admitted.empty() ? FallbackReason::weakTransients : FallbackReason::noFeasibleSplit;
    }
    if (const auto error = validatePlan(plan, expected, config))
        return fail(error->kind, error->message);
    out.alternative = plan;
    if (out.weakTransientPlan)
    {
        Frame longestAlternative = 0;
        for (std::size_t i = 1; i < plan.boundaries.size(); ++i)
            longestAlternative = std::max(longestAlternative, plan.boundaries[i].frame - plan.boundaries[i - 1].frame);
        if (plan.strategy == Strategy::conservativePrototype && longestAlternative < out.longestBaselineSlice)
        {
            out.chosen = std::move(plan);
            out.reason = "alternative_reduces_dominant_interval";
        }
        else
            out.reason = "alternative_did_not_reduce_dominant_interval";
    }
    return out;
}
}
