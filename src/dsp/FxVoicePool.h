#pragma once

#include "FxEngineSchema.h"
#include "FxModules.h"
#include <array>
#include <atomic>
#include <memory>
#include <string>
#include <vector>

namespace fx::dsp
{
// Prepared on a worker/control thread and owned by one immutable playback snapshot.
// Each voice slot has private processor state; processVoice() is audio-thread safe.
class FxVoicePoolSnapshot final
{
public:
    static constexpr std::size_t maximumVoices = 16;
    static constexpr std::size_t maximumNodesPerVoice = 4;

    static std::unique_ptr<FxVoicePoolSnapshot> prepareSnapshot(
        const fx::ChainState& state, double sampleRate, int maximumChannels,
        std::string& error, std::uint64_t revision = 0);

    FxVoicePoolSnapshot(const FxVoicePoolSnapshot&) = delete;
    FxVoicePoolSnapshot& operator=(const FxVoicePoolSnapshot&) = delete;
    ~FxVoicePoolSnapshot();

    void processVoice(std::size_t voiceSlot, float& left, float& right) noexcept;
    void resetVoice(std::size_t voiceSlot) noexcept;
    int latencySamples() const noexcept { return 0; }
    std::uint64_t revision() const noexcept { return chainRevision; }
    static int liveSnapshotCountForTests() noexcept;

private:
    struct Node
    {
        std::unique_ptr<ModuleProcessor> processor;
        ParameterBlock parameters;
        float mix = 1.0f;
        bool enabled = true;
    };
    struct Voice
    {
        std::array<Node, maximumNodesPerVoice> nodes;
        juce::AudioBuffer<float> frame;
    };

    FxVoicePoolSnapshot(int channels, std::uint64_t revision);
    int preparedChannels = 0;
    std::uint64_t chainRevision = 0;
    std::size_t nodeCount = 0;
    std::array<Voice, maximumVoices> voices;
    static std::atomic<int> liveCount;
};
} // namespace fx::dsp
