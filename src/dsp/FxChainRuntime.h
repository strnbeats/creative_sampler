#pragma once

#include "BasicFxProcessor.h"
#include "FxEngineSchema.h"
#include "FxFactoryPresets.h"
#include "FxModules.h"
#include "../realtime/SpscPointerQueue.h"

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace fx::dsp
{
class FxChainSnapshot final
{
public:
    static std::unique_ptr<FxChainSnapshot> prepareSnapshot(
        const fx::ChainState& state, double sampleRate, int maximumChannels,
        int maximumBlockSize, std::uint64_t revision, std::string& error,
        const fx::FactoryPresetDefinition* factoryPreset = nullptr);

    ~FxChainSnapshot();
    FxChainSnapshot(const FxChainSnapshot&) = delete;
    FxChainSnapshot& operator=(const FxChainSnapshot&) = delete;

    std::uint64_t revision() const noexcept { return chainRevision; }
    int latencySamples() const noexcept { return chainLatency; }
    static int liveSnapshotCountForTests() noexcept;

private:
    friend class FxChainRuntime;
    struct NodeRuntime
    {
        std::unique_ptr<ModuleProcessor> processor;
        ParameterBlock baseParameters;
        ParameterBlock neutralParameters;
        ParameterBlock parameters;
        juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> wet;
        bool legacy = false;
    };

    struct MacroBinding
    {
        MacroTarget target;
        std::size_t nodeIndex = 0;
        std::size_t parameterIndex = 0;
        std::size_t slot = 0;
        double initialValue = 0.0;
        double minimum = 0.0;
        double maximum = 1.0;
        double step = 0.0;
    };

    FxChainSnapshot(double sampleRate, int channels, int maximumBlockSize,
                    std::uint64_t revision);
    bool process(juce::AudioBuffer<float>& buffer, BasicFxParameters legacyParameters,
                 fx::MacroValues macroValues) noexcept;

    double rate = 44100.0;
    int preparedChannels = 0;
    int maximumFrames = 0;
    int chainLatency = 0;
    std::uint64_t chainRevision = 0;
    std::vector<NodeRuntime> nodes;
    std::array<MacroBinding, 12> macroBindings {};
    std::size_t macroBindingCount = 0;
    juce::AudioBuffer<float> dryScratch;
};

// Single producer (worker/control thread), single audio-thread consumer.
// Prepared snapshots are immutable except for audio-owned DSP state and smoothers.
class FxChainRuntime final
{
public:
    static constexpr std::size_t retirementCapacity = 128;
    static constexpr int maximumNodes = 8;
    static constexpr int maximumModuleLatency = 15;
    static constexpr int maximumCompensationFrames = maximumNodes * maximumModuleLatency;

    FxChainRuntime() = default;
    ~FxChainRuntime();
    FxChainRuntime(const FxChainRuntime&) = delete;
    FxChainRuntime& operator=(const FxChainRuntime&) = delete;

    // Call while processing is stopped. All workspaces and transition tables are prepared here.
    bool prepare(double sampleRate, int maximumChannels, int maximumBlockSize) noexcept;
    static std::unique_ptr<FxChainSnapshot> prepareSnapshot(
        const fx::ChainState& state, double sampleRate, int maximumChannels,
        int maximumBlockSize, std::uint64_t revision, std::string& error,
        const fx::FactoryPresetDefinition* factoryPreset = nullptr)
    {
        return FxChainSnapshot::prepareSnapshot(state, sampleRate, maximumChannels,
                                                maximumBlockSize, revision, error, factoryPreset);
    }

    // Transfers ownership on success. Replaced pending snapshots are destroyed by this caller.
    bool publish(std::unique_ptr<FxChainSnapshot> snapshot) noexcept;
    void process(juce::AudioBuffer<float>& buffer, BasicFxParameters legacyParameters,
                 fx::MacroValues macroValues = {}) noexcept;
    // Drain only on a control/worker thread, never from process().
    void reclaimRetired() noexcept;

    std::uint64_t activeRevision() const noexcept { return activeRevisionAtomic.load(std::memory_order_acquire); }
    std::uint64_t latestPublishedRevision() const noexcept { return latestPublishedRevisionAtomic.load(std::memory_order_acquire); }
    int latencySamples() const noexcept { return latencySamplesAtomic.load(std::memory_order_acquire); }
    std::uint64_t processedCallbacks() const noexcept { return callbackCount.load(std::memory_order_relaxed); }
    std::uint64_t rejectedOversizeCallbacks() const noexcept { return oversizeCount.load(std::memory_order_relaxed); }

private:
    void serviceTransitionRetirement() noexcept;
    void acquireAndInstallPending() noexcept;
    void beginTransition(FxChainSnapshot* next) noexcept;
    float alignmentSample(int path, int channel, float input, int delayFrames) noexcept;

    std::atomic<FxChainSnapshot*> pendingSnapshot { nullptr };
    SpscPointerQueue<FxChainSnapshot, retirementCapacity> retiredSnapshots;
    FxChainSnapshot* activeSnapshot = nullptr;
    FxChainSnapshot* transitioningOut = nullptr;
    bool transitionComplete = false;

    double rate = 44100.0;
    int preparedChannels = 0;
    int maximumFrames = 0;
    int fadePosition = 0;
    int fadeFrames = 0;
    int transitionLatency = 0;
    std::array<int, 2> alignmentDelay {};
    std::array<std::array<int, 2>, 2> alignmentWrite {};
    std::array<std::array<int, 2>, 2> alignmentValid {};
    std::array<std::array<std::array<float, maximumCompensationFrames + 1>, 2>, 2> alignmentRings {};
    fx::MacroValues lastMacroValues {};
    fx::MacroValues macroValuesBeforeCallback {};
    fx::MacroValues transitionOutMacroValues {};
    juce::AudioBuffer<float> oldWork;
    juce::AudioBuffer<float> newWork;
    std::vector<std::array<float, 2>> fadeGains;
    std::atomic<std::uint64_t> latestPublishedRevisionAtomic { 0 };
    std::atomic<std::uint64_t> activeRevisionAtomic { 0 };
    std::atomic<int> latencySamplesAtomic { 0 };
    std::atomic<std::uint64_t> callbackCount { 0 };
    std::atomic<std::uint64_t> oversizeCount { 0 };
};
} // namespace fx::dsp
