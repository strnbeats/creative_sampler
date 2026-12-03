#include "FxVoicePool.h"

#include <algorithm>
#include <cmath>
#include <new>

namespace fx::dsp
{
std::atomic<int> FxVoicePoolSnapshot::liveCount { 0 };

FxVoicePoolSnapshot::FxVoicePoolSnapshot(int channels, std::uint64_t revision)
    : preparedChannels(channels), chainRevision(revision)
{
    ++liveCount;
}

FxVoicePoolSnapshot::~FxVoicePoolSnapshot()
{
    --liveCount;
}

std::unique_ptr<FxVoicePoolSnapshot> FxVoicePoolSnapshot::prepareSnapshot(
    const fx::ChainState& state, double sampleRate, int maximumChannels, std::string& error,
    std::uint64_t revision)
{
    error.clear();
    if (!std::isfinite(sampleRate) || sampleRate < 2000.0 || sampleRate > 768000.0
        || maximumChannels < 1 || maximumChannels > 2)
    {
        error = "Invalid sample rate or channel count for slice FX.";
        return nullptr;
    }
    if (state.nodes.empty())
    {
        error = "A slice FX pool requires at least one configured node.";
        return nullptr;
    }
    if (state.nodes.size() > maximumNodesPerVoice)
    {
        error = "Slice FX chains support at most four nodes per voice.";
        return nullptr;
    }
    for (const auto& node : state.nodes)
        if (node.scope != fx::Scope::slice)
        {
            error = "Every node in a slice FX pool must have slice scope.";
            return nullptr;
        }

    const auto validation = fx::validate(state, true);
    if (!validation.valid())
    {
        error = validation.issues.front().detail;
        return nullptr;
    }

    try
    {
        auto result = std::unique_ptr<FxVoicePoolSnapshot>(
            new FxVoicePoolSnapshot(maximumChannels, revision));
        result->nodeCount = state.nodes.size();
        for (auto& voice : result->voices)
            voice.frame.setSize(maximumChannels, 1, false, true, false);

        for (std::size_t nodeIndex = 0; nodeIndex < state.nodes.size(); ++nodeIndex)
        {
            const auto& spec = state.nodes[nodeIndex];
            ParameterBlock parameters;
            if (!makeParameterBlock(spec, parameters))
            {
                error = "Could not map validated parameters for " + spec.effectType + ".";
                return nullptr;
            }
            for (auto& voice : result->voices)
            {
                auto& node = voice.nodes[nodeIndex];
                node.processor = createModuleProcessor(spec.effectType);
                if (!node.processor)
                {
                    error = "No real DSP processor is registered for " + spec.effectType + ".";
                    return nullptr;
                }
                node.processor->prepare(sampleRate, maximumChannels);
                if (node.processor->latencySamples() != 0)
                {
                    error = "Slice-scoped latency is not supported by the voice playback path.";
                    return nullptr;
                }
                node.parameters = parameters;
                node.mix = static_cast<float>(spec.mix);
                node.enabled = spec.enabled;
            }
        }
        return result;
    }
    catch (const std::bad_alloc&)
    {
        error = "Not enough memory to prepare the bounded 16-voice slice FX pool.";
        return nullptr;
    }
}

void FxVoicePoolSnapshot::processVoice(std::size_t voiceSlot, float& left, float& right) noexcept
{
    if (voiceSlot >= maximumVoices || nodeCount == 0)
        return;
    auto& voice = voices[voiceSlot];
    const auto originalLeft = std::isfinite(left) ? left : 0.0f;
    const auto originalRight = std::isfinite(right) ? right : 0.0f;
    voice.frame.setSample(0, 0, originalLeft);
    if (preparedChannels > 1)
        voice.frame.setSample(1, 0, originalRight);

    for (std::size_t i = 0; i < nodeCount; ++i)
    {
        auto& node = voice.nodes[i];
        if (!node.enabled || node.mix <= 0.0f)
            continue;
        const auto dryLeft = voice.frame.getSample(0, 0);
        const auto dryRight = preparedChannels > 1 ? voice.frame.getSample(1, 0) : dryLeft;
        node.processor->process(voice.frame, node.parameters);
        const auto wetLeft = voice.frame.getSample(0, 0);
        const auto wetRight = preparedChannels > 1 ? voice.frame.getSample(1, 0) : wetLeft;
        voice.frame.setSample(0, 0, dryLeft + (wetLeft - dryLeft) * node.mix);
        if (preparedChannels > 1)
            voice.frame.setSample(1, 0, dryRight + (wetRight - dryRight) * node.mix);
    }
    left = voice.frame.getSample(0, 0);
    right = preparedChannels > 1 ? voice.frame.getSample(1, 0) : left;
}

void FxVoicePoolSnapshot::resetVoice(std::size_t voiceSlot) noexcept
{
    if (voiceSlot >= maximumVoices)
        return;
    auto& voice = voices[voiceSlot];
    for (std::size_t i = 0; i < nodeCount; ++i)
        if (voice.nodes[i].processor)
            voice.nodes[i].processor->reset();
    voice.frame.clear();
}

int FxVoicePoolSnapshot::liveSnapshotCountForTests() noexcept
{
    return liveCount.load(std::memory_order_relaxed);
}
} // namespace fx::dsp
