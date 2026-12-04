#pragma once

#include "../sample/SampleStorage.h"
#include "../slice/SliceEngine.h"
#include "../dsp/FxVoicePool.h"
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

struct SlicePlaybackRegion
{
    SliceId id = 0;
    std::int64_t startSample = 0;
    std::int64_t endSample = 0;
    int midiNote = 60;
    SliceParameters parameters {};
};

// Built on a control thread and immutable once returned. It owns only a shared handle
// to the source SampleStorage, never a copy of the audio buffer.
class SlicePlaybackSnapshot final
{
public:
    // Independent editable workspaces may have unrelated revision counters.
    // Domain 0 remains the compatibility domain for standalone callers/tests.
    enum class RevisionDomain : std::uint8_t { shared = 0, basic = 1, advanced = 2 };
    static constexpr int midiNoteCount = 128;
    static constexpr int pitchReferenceNote = 60;

    static std::unique_ptr<const SlicePlaybackSnapshot> create(
        SampleHandle sample, std::uint64_t expectedSampleId, const SliceEngine& sliceEngine,
        const fx::ChainState* sliceFx = nullptr, double outputSampleRate = 44100.0,
        std::string* error = nullptr, std::uint64_t sliceFxRevision = 0,
        RevisionDomain revisionDomain = RevisionDomain::shared,
        std::optional<ADSRParameters> voiceEnvelope = std::nullopt);

    std::uint64_t sampleId() const noexcept { return sourceSampleId; }
    std::uint64_t revision() const noexcept { return sourceRevision; }
    RevisionDomain revisionDomain() const noexcept { return sourceRevisionDomain; }
    const std::optional<ADSRParameters>& voiceEnvelope() const noexcept { return sourceVoiceEnvelope; }
    std::uint64_t sliceFxRevision() const noexcept { return sourceFxRevision; }
    const SampleStorage& sample() const noexcept { return *sourceSample; }
    const SampleHandle& sampleHandle() const noexcept { return sourceSample; }
    const std::vector<SlicePlaybackRegion>& regions() const noexcept { return sliceRegions; }
    const std::vector<std::size_t>& regionsForNote(int midiNote) const noexcept;
    void processVoiceFx(std::size_t voiceSlot, float& left, float& right) const noexcept;
    void resetVoiceFx(std::size_t voiceSlot) const noexcept;
    int sliceFxLatencySamples() const noexcept;
    bool hasSliceFx() const noexcept { return sliceFxRuntime != nullptr; }
    bool isValid() const noexcept;

private:
    SlicePlaybackSnapshot(SampleHandle sample, std::uint64_t sampleId, std::uint64_t revision,
                          std::uint64_t fxRevision,
                          RevisionDomain revisionDomain,
                          std::optional<ADSRParameters> voiceEnvelope,
                          std::vector<SlicePlaybackRegion> regions,
                          std::array<std::vector<std::size_t>, midiNoteCount> noteMap,
                          std::unique_ptr<fx::dsp::FxVoicePoolSnapshot> fxRuntime);

    const SampleHandle sourceSample;
    const std::uint64_t sourceSampleId;
    const std::uint64_t sourceRevision;
    const std::uint64_t sourceFxRevision;
    const RevisionDomain sourceRevisionDomain;
    const std::optional<ADSRParameters> sourceVoiceEnvelope;
    const std::vector<SlicePlaybackRegion> sliceRegions;
    const std::array<std::vector<std::size_t>, midiNoteCount> noteRegions;
    const std::vector<std::size_t> emptyRegions;
    mutable std::unique_ptr<fx::dsp::FxVoicePoolSnapshot> sliceFxRuntime;
};
