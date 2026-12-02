#include "auto_slicing/ConservativePrototype.h"
#include "analysis/AnalysisTypes.h"

#include <iomanip>
#include <iostream>
#include <stdexcept>
#include <string>

using namespace auto_slicing;
using namespace auto_slicing::conservative;

namespace
{
Plan baselineFor(Source source, std::vector<Frame> frames, FallbackReason fallback)
{
    Plan plan;
    plan.source = source;
    plan.strategy = frames.size() == 2 ? Strategy::wholeSample : Strategy::transient;
    plan.diagnostics.fallback = fallback;
    plan.diagnostics.belowEngineMinimum = source.totalFrames < plan.config.engineMinimumFrames;
    for (const auto frame : frames)
        plan.boundaries.push_back({ frame, frame == 0 || frame == source.totalFrames
            ? BoundaryOrigin::sourceEdge : BoundaryOrigin::transient });
    return plan;
}

void check(bool passed, const char* message)
{
    if (!passed)
        throw std::runtime_error(message);
}

void tests()
{
    const Source source { 1, 2, 3, 5000, 1000 };
    const auto sparse = baselineFor(source, {0, 5000}, FallbackReason::weakTransients);
    const auto strong = baselineFor(source, {0, 1000, 2000, 3000, 4000, 5000}, FallbackReason::none);
    const std::vector<Evidence> events {
        { 995, Kind::energy, 2., .9, .3 }, { 1000, Kind::transient, .9, .9, .4 },
        { 12, Kind::transient, 1., 1., .4 }, { 4988, Kind::spectral, 1., 1., .4 },
        { 1022, Kind::spectral, 1., .9, .4 }, { 2400, Kind::spectral, 1., .9, .4 },
        { 4020, Kind::transient, 1., .9, .4 }
    };
    const auto actual = evaluate(source, sparse, source, events);
    const auto again = evaluate(source, sparse, source, events);
    check(actual.weakTransientPlan && actual.tried && actual.alternative && actual.chosen == actual.alternative,
          "weak baseline activates and selects the alternative");
    check(actual.chosen == again.chosen && actual.candidates == again.candidates && actual.score == again.score,
          "determinism");
    check(actual.candidates[1].frame == 995 && actual.candidates[1].evidence.size() == 2
          && actual.candidates[1].evidence[1] == events[1], "fusion and provenance");
    check(actual.candidates.front().disposition == Disposition::edge
          && actual.candidates.back().disposition == Disposition::edge, "both edge guards");
    const auto& plan = *actual.chosen;
    check(!validatePlan(plan, source, plan.config), "valid plan");
    Frame next = 0;
    for (std::size_t i = 0; i < plan.sliceCount(); ++i)
    {
        const auto slice = *plan.sliceAt(i);
        check(slice.start.frame == next && slice.end.frame - slice.start.frame >= 160, "spacing and adjacency");
        next = slice.end.frame;
    }
    check(next == source.totalFrames, "full coverage");
    const auto retained = evaluate(source, strong, source, events);
    check(!retained.tried && retained.chosen == strong, "strong plan retained");
    const auto comparison = evaluate(source, strong, source, events, true);
    check(comparison.alternative && comparison.alternative != strong && comparison.chosen == strong,
          "different alternative cannot trigger gate");
    const auto noEvidence = evaluate(source, sparse, source, {}, true);
    check(!noEvidence.weakTransientPlan && noEvidence.chosen == sparse
          && noEvidence.alternative && noEvidence.alternative->strategy == Strategy::wholeSample,
          "fallback with no evidence");
    const Source shortSource {1, 2, 3, 50, 1000};
    const auto shortPlan = baselineFor(shortSource, {0, 50}, FallbackReason::shortSource);
    check(evaluate(shortSource, shortPlan, shortSource, {}, true).chosen == shortPlan, "short input retained");
    std::vector<Evidence> dense;
    for (Frame frame = 160; frame < 4841; frame += 160)
        dense.push_back({frame, Kind::transient, 1., 1., .3});
    const auto fullBudget = evaluate(source, sparse, source, dense, true);
    check(fullBudget.alternative && fullBudget.alternative->sliceCount() <= 16, "prototype slice cap");
    auto limited = sparse;
    limited.config.maximumSlices = 3;
    const auto limitedBudget = evaluate(source, limited, source, dense, true);
    check(limitedBudget.alternative && limitedBudget.alternative->sliceCount() == 3, "caller slice cap");
    auto broken = plan;
    broken.boundaries[1].origin = BoundaryOrigin::transient;
    check(validatePlan(broken, source, broken.config).has_value(), "wrong provenance rejected");
    auto stale = source;
    ++stale.analysisGeneration;
    check(!evaluate(stale, sparse, stale, events).chosen && !evaluate(source, sparse, stale, events).chosen,
          "stale baseline and evidence");
    auto invalid = events;
    invalid[0].frame = 5000;
    check(!evaluate(source, sparse, source, invalid).chosen, "invalid candidates");
    AnalysisCancellationToken token;
    token.cancel();
    check(!evaluate(source, sparse, source, events, true, &token).chosen, "cancelled request");
}

void emitFrames(const std::optional<Plan>& plan)
{
    if (!plan)
    {
        std::cout << "null";
        return;
    }
    std::cout << '[';
    for (std::size_t i = 0; i < plan->boundaries.size(); ++i)
        std::cout << (i ? "," : "") << plan->boundaries[i].frame;
    std::cout << ']';
}

void replay()
{
    int fallback = 0;
    std::size_t frameCount = 0, eventCount = 0;
    Source source;
    if (!(std::cin >> source.sampleId >> source.sampleRevision >> source.analysisGeneration
          >> source.totalFrames >> source.sampleRate >> fallback >> frameCount >> eventCount)
        || fallback < 0 || fallback > static_cast<int>(FallbackReason::truncatedAnalysis)
        || frameCount < 2 || frameCount > 33 || eventCount > 4096)
        throw std::runtime_error("invalid replay header");
    std::vector<Frame> frames(frameCount);
    for (auto& f : frames)
        if (!(std::cin >> f))
            throw std::runtime_error("invalid replay boundaries");
    std::vector<Evidence> events(eventCount);
    for (auto& e : events)
    {
        int kind = 0;
        if (!(std::cin >> e.frame >> kind >> e.score >> e.confidence >> e.threshold)
            || kind < 0 || kind > static_cast<int>(Kind::transient))
            throw std::runtime_error("invalid replay evidence");
        e.kind = static_cast<Kind>(kind);
    }
    const auto baseline = baselineFor(source, frames, static_cast<FallbackReason>(fallback));
    const auto out = evaluate(source, baseline, source, events, true);
    const auto conditional = evaluate(source, baseline, source, events);
    if (out.error || conditional.error)
        throw std::runtime_error(std::string(out.error ? out.reason : conditional.reason));
    check(out.chosen == conditional.chosen && out.weakTransientPlan == conditional.weakTransientPlan,
          "unconditional inspection changed the conditional decision");
    std::cout << std::boolalpha << std::setprecision(17)
              << "{\"weakTransientPlan\":" << conditional.weakTransientPlan
              << ",\"conditionalTried\":" << conditional.tried
              << ",\"reason\":\"" << conditional.reason << "\""
              << ",\"longestBaselineFrames\":" << conditional.longestBaselineSlice
              << ",\"supportedSplitsInLongest\":" << conditional.supportedSplitsInLongest
              << ",\"score\":" << out.score
              << ",\"alternativeFallback\":";
    if (out.alternative)
        std::cout << static_cast<int>(out.alternative->diagnostics.fallback);
    else
        std::cout << "null";
    std::cout << ",\"alternative\":";
    emitFrames(out.alternative);
    std::cout << ",\"chosen\":";
    emitFrames(conditional.chosen);
    std::cout << ",\"fusion\":[";
    bool first = true;
    for (const auto& candidate : out.candidates)
    {
        std::cout << (first ? "" : ",") << "{\"frame\":" << candidate.frame << ",\"support\":" << candidate.support
                  << ",\"disposition\":" << static_cast<int>(candidate.disposition) << ",\"evidence\":[";
        first = false;
        for (std::size_t i = 0; i < candidate.evidence.size(); ++i)
        {
            const auto& e = candidate.evidence[i];
            std::cout << (i ? "," : "") << '[' << e.frame << ',' << static_cast<int>(e.kind)
                      << ',' << e.score << ',' << e.confidence << ']';
        }
        std::cout << "]}";
    }
    std::cout << "]}\n";
}
}

int main(int argc, char** argv)
{
    try
    {
        if (argc == 2 && std::string(argv[1]) == "--self-test")
            tests();
        else if (argc == 1)
            replay();
        else
            throw std::runtime_error("expected --self-test or replay input on stdin");
    }
    catch (const std::exception& error)
    {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return 0;
}
