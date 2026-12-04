#include "AutoSliceSession.h"
#include "../playback/SlicePlaybackEngine.h"

#include <array>
#include <compare>
#include <limits>
#include <type_traits>

namespace auto_slicing
{
std::optional<AutoSliceSession::Ticket> AutoSliceSession::begin(const Source& source,
                                                              const SliceEngine& engine) noexcept
{
    if (source.sampleId == 0 || source.sampleId != engine.sampleId()
        || source.totalFrames != engine.sampleCount() || source.sampleRevision == 0
        || source.analysisGeneration == 0 || serial == std::numeric_limits<std::uint64_t>::max())
        return std::nullopt;
    latest = Ticket {source, engine.revision(), ++serial};
    return latest;
}

bool AutoSliceSession::apply(const Ticket& ticket, const Source& expected, const Plan& plan,
                             SampleHandle sample, SliceEngine& engine, SlicePlaybackEngine& playback)
{
    return applyToModel(ticket, expected, plan, std::move(sample), engine, &playback);
}

bool AutoSliceSession::applyToModel(const Ticket& ticket, const Source& expected, const Plan& plan,
                                    SampleHandle sample, SliceEngine& engine,
                                    SlicePlaybackEngine* activePlayback,
                                    const fx::ChainState* sliceFx, double outputSampleRate,
                                    std::uint64_t sliceFxRevision,
                                    SlicePlaybackSnapshot::RevisionDomain revisionDomain,
                                    std::optional<ADSRParameters> voiceEnvelope)
{
    if (!latest || *latest != ticket || expected != ticket.source
        || engine.revision() != ticket.sliceRevision || engine.sampleId() != expected.sampleId
        || !sample || sample->metadata().sampleCount != expected.totalFrames
        || !std::is_eq(sample->metadata().sampleRate <=> expected.sampleRate)
        || validatePlan(plan, expected, plan.config))
        return false;

    std::array<Frame, Config::maximumAutoSlices + 1> boundaries {};
    for (std::size_t i = 0; i < plan.boundaries.size(); ++i)
        boundaries[i] = plan.boundaries[i].frame;

    try
    {
        auto staged = engine;
        if (!staged.replaceAll(ticket.source.sampleId, ticket.sliceRevision,
                               std::span(boundaries).first(plan.boundaries.size())))
            return false;
        if (activePlayback != nullptr)
        {
            auto snapshot = SlicePlaybackSnapshot::create(std::move(sample), expected.sampleId,
                                                          staged, sliceFx, outputSampleRate,
                                                          nullptr, sliceFxRevision, revisionDomain,
                                                          voiceEnvelope);
            if (!activePlayback->publishSnapshot(std::move(snapshot)))
                return false;
        }

        // Snapshot and model are built before publication. No callback/message
        // can observe the control model here. After accepted publication the
        // final model move cannot fail. Audio sees only immutable snapshots.
        static_assert(std::is_nothrow_move_assignable_v<SliceEngine>);
        engine = std::move(staged);
        latest.reset();
        return true;
    }
    catch (const std::bad_alloc&)
    {
        return false;
    }
}
}
