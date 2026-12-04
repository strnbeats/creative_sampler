#include "FxChainRuntime.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <new>

namespace fx::dsp
{
static_assert(std::atomic<FxChainSnapshot*>::is_always_lock_free,
              "FX snapshot publication must remain lock-free.");
namespace
{
constexpr double minimumRate = 2000.0;
constexpr double maximumRate = 768000.0;
constexpr int maximumSupportedChannels = 2;
constexpr int transitionMilliseconds = 30;

bool validPreparation(double rate, int channels, int blockSize) noexcept
{
    return std::isfinite(rate) && rate >= minimumRate && rate <= maximumRate
        && channels >= 1 && channels <= maximumSupportedChannels && blockSize > 0;
}
}

namespace
{
std::atomic<int> liveSnapshots { 0 };
}

FxChainSnapshot::FxChainSnapshot(double sampleRate, int channels, int blockSize,
                                 std::uint64_t revision)
    : rate(sampleRate), preparedChannels(channels), maximumFrames(blockSize), chainRevision(revision)
{
    liveSnapshots.fetch_add(1, std::memory_order_relaxed);
}

FxChainSnapshot::~FxChainSnapshot()
{
    liveSnapshots.fetch_sub(1, std::memory_order_relaxed);
}

int FxChainSnapshot::liveSnapshotCountForTests() noexcept
{
    return liveSnapshots.load(std::memory_order_relaxed);
}

bool FxChainSnapshot::process(juce::AudioBuffer<float>& buffer,
                              BasicFxParameters legacyParameters,
                              fx::MacroValues macroValues) noexcept
{
    if (buffer.getNumChannels() <= 0 || buffer.getNumChannels() > preparedChannels
        || buffer.getNumSamples() > maximumFrames)
        return false;

    const auto allFactoryMacrosAtZero = macroBindingCount > 0
        && std::all_of(macroValues.begin(), macroValues.end(), [](double value)
        {
            return std::isfinite(value) && value <= 0.0;
        });
    if (allFactoryMacrosAtZero)
    {
        // Keep the factory chain's state moving toward silence while its wet
        // output is suppressed. This gives exact dry output at zero and lets
        // delay/reverb/granular buffers drain, without allocating or clearing
        // potentially large DSP buffers on the audio thread.
        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
            dryScratch.copyFrom(channel, 0, buffer, channel, 0, buffer.getNumSamples());
        buffer.clear();
        for (auto& node : nodes)
        {
            node.parameters = node.neutralParameters;
            node.processor->process(buffer, node.parameters);
            buffer.clear(); // discard each node's tail before it reaches the next node
        }
        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
            buffer.copyFrom(channel, 0, dryScratch, channel, 0, buffer.getNumSamples());
        return true;
    }

    for (auto& node : nodes)
    {
        node.parameters = node.baseParameters;
        if (node.legacy)
        {
            node.parameters.values[0] = legacyParameters.tone;
            node.parameters.values[1] = legacyParameters.drive;
            node.parameters.values[2] = legacyParameters.echo;
            node.parameters.values[3] = legacyParameters.blend;
        }

    }
    for (std::size_t bindingIndex = 0; bindingIndex < macroBindingCount; ++bindingIndex)
    {
        const auto& binding = macroBindings[bindingIndex];
        if (binding.nodeIndex >= nodes.size() || binding.parameterIndex >= nodes[binding.nodeIndex].parameters.values.size())
            continue;
        const auto current = std::isfinite(macroValues[binding.slot])
            ? std::clamp(macroValues[binding.slot], 0.0, 1.0) : binding.initialValue;
        nodes[binding.nodeIndex].parameters.values[binding.parameterIndex] +=
            fx::evaluateMacroTarget(binding.target, current)
            - fx::evaluateMacroTarget(binding.target, binding.initialValue);
    }
    for (std::size_t bindingIndex = 0; bindingIndex < macroBindingCount; ++bindingIndex)
    {
        const auto& binding = macroBindings[bindingIndex];
        if (binding.nodeIndex >= nodes.size() || binding.parameterIndex >= nodes[binding.nodeIndex].parameters.values.size())
            continue;
        auto& value = nodes[binding.nodeIndex].parameters.values[binding.parameterIndex];
        value = std::clamp(value, binding.minimum, binding.maximum);
        if (binding.step > 0.0)
            value = binding.minimum + std::round((value - binding.minimum) / binding.step) * binding.step;
    }
    for (auto& node : nodes)
    {
        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
            dryScratch.copyFrom(channel, 0, buffer, channel, 0, buffer.getNumSamples());

        node.processor->process(buffer, node.parameters);
        for (int frame = 0; frame < buffer.getNumSamples(); ++frame)
        {
            const auto wet = node.wet.getNextValue();
            const auto dryGain = std::sqrt(std::max(0.0f, 1.0f - wet));
            const auto wetGain = std::sqrt(std::max(0.0f, wet));
            for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
            {
                const auto dry = dryScratch.getSample(channel, frame);
                const auto wetSample = buffer.getSample(channel, frame);
                buffer.setSample(channel, frame, dry * dryGain + wetSample * wetGain);
            }
        }
    }
    return true;
}

std::unique_ptr<FxChainSnapshot> FxChainSnapshot::prepareSnapshot(
    const fx::ChainState& state, double sampleRate, int maximumChannels,
    int maximumBlockSize, std::uint64_t revision, std::string& error,
    const fx::FactoryPresetDefinition* factoryPreset)
{
    error.clear();
    if (!validPreparation(sampleRate, maximumChannels, maximumBlockSize))
    {
        error = "Invalid FX runtime preparation geometry.";
        return {};
    }
    if (state.nodes.size() > static_cast<std::size_t>(FxChainRuntime::maximumNodes))
    {
        error = "FX chain exceeds the eight-node runtime limit.";
        return {};
    }
    if (state.schemaVersion != 1 || state.presetId.empty())
    {
        error = "FX chain schema version or preset identifier is invalid.";
        return {};
    }
    if (!state.nodes.empty())
    {
        const auto validation = fx::validate(state, false);
        if (!validation.valid())
        {
            error = validation.issues.front().code + ": " + validation.issues.front().detail;
            return {};
        }
    }

    try
    {
        auto snapshot = std::unique_ptr<FxChainSnapshot>(
            new FxChainSnapshot(sampleRate, maximumChannels, maximumBlockSize, revision));
        snapshot->dryScratch.setSize(maximumChannels, maximumBlockSize, false, true, true);
        snapshot->nodes.reserve(state.nodes.size());
        for (const auto& node : state.nodes)
        {
            if (node.scope != fx::Scope::global)
            {
                error = "Per-slice nodes require the bounded per-voice FX pool, which is not yet available.";
                return {};
            }
            const auto* effect = fx::findEffect(node.effectType);
            if (effect == nullptr || !effect->chainRuntimeIntegrated)
            {
                error = "FX node is not integrated into the global chain runtime.";
                return {};
            }
            auto processor = createModuleProcessor(node.effectType);
            ParameterBlock parameters;
            if (processor == nullptr || !makeParameterBlock(node, parameters))
            {
                error = "FX node does not have a supported executable processor.";
                return {};
            }
            processor->prepare(sampleRate, maximumChannels);
            snapshot->chainLatency += processor->latencySamples();
            if (snapshot->chainLatency > FxChainRuntime::maximumCompensationFrames)
            {
                error = "FX chain latency exceeds the prepared compensation capacity.";
                return {};
            }
            FxChainSnapshot::NodeRuntime runtime;
            runtime.processor = std::move(processor);
            runtime.baseParameters = parameters;
            runtime.neutralParameters = parameters;
            for (std::size_t parameterIndex = 0;
                 parameterIndex < effect->parameters.size()
                    && parameterIndex < runtime.neutralParameters.values.size();
                 ++parameterIndex)
            {
                const auto& spec = effect->parameters[parameterIndex];
                auto& value = runtime.neutralParameters.values[parameterIndex];
                if (spec.id == "mix" || spec.id == "feedback" || spec.id == "driveDb"
                    || spec.id == "bias" || spec.id == "depthMs" || spec.id == "jitter"
                    || spec.id == "ditherEnabled" || spec.id == "gateDepth"
                    || spec.id == "positionSprayMs" || spec.id == "stereoSpread")
                    value = 0.0;
                else if (spec.id == "repeatCount")
                    value = 1.0;
                else if (spec.id == "decaySec")
                    value = spec.minimum;
                else if (spec.id == "pitchSemitones")
                    value = 0.0;
            }
            runtime.parameters = parameters;
            runtime.legacy = node.effectType == "legacy-basic";
            runtime.wet.reset(sampleRate, 0.010);
            runtime.wet.setCurrentAndTargetValue(node.enabled ? static_cast<float>(node.mix) : 0.0f);
            snapshot->nodes.push_back(std::move(runtime));
        }
        if (factoryPreset != nullptr)
        {
            if (factoryPreset->id != state.presetId)
            {
                error = "Factory preset ID does not match the prepared chain.";
                return {};
            }
            for (std::size_t slot = 0; slot < factoryPreset->macros.size(); ++slot)
                for (const auto& mapping : factoryPreset->macros[slot].targets)
                {
                    std::size_t nodeIndex = snapshot->nodes.size();
                    std::size_t parameterIndex = 0;
                    const ParameterSpec* targetSpec = nullptr;
                    for (std::size_t candidateIndex = 0; candidateIndex < state.nodes.size(); ++candidateIndex)
                    {
                        if (state.nodes[candidateIndex].effectType != mapping.effectType) continue;
                        const auto* effect = fx::findEffect(mapping.effectType);
                        if (effect == nullptr) continue;
                        for (std::size_t paramIndex = 0; paramIndex < effect->parameters.size(); ++paramIndex)
                            if (effect->parameters[paramIndex].id == mapping.parameterId)
                            {
                                nodeIndex = candidateIndex;
                                parameterIndex = paramIndex;
                                targetSpec = &effect->parameters[paramIndex];
                                break;
                            }
                        if (targetSpec != nullptr) break;
                    }
                    if (targetSpec == nullptr || snapshot->macroBindingCount >= snapshot->macroBindings.size())
                    {
                        error = "Factory macro target could not be resolved within fixed runtime capacity.";
                        return {};
                    }
                    auto& binding = snapshot->macroBindings[snapshot->macroBindingCount++];
                    binding.target = mapping;
                    binding.nodeIndex = nodeIndex;
                    binding.parameterIndex = parameterIndex;
                    binding.slot = slot;
                    binding.initialValue = factoryPreset->macros[slot].initialValue;
                    binding.minimum = targetSpec->minimum;
                    binding.maximum = targetSpec->maximum;
                    binding.step = targetSpec->step;
                }
        }
        return snapshot;
    }
    catch (const std::bad_alloc&)
    {
        error = "Insufficient memory while preparing the FX chain off the audio thread.";
        return {};
    }
}

FxChainRuntime::~FxChainRuntime()
{
    // Destruction is only valid after the host has stopped process(). The audio
    // callback never owns the final release of a graph.
    delete pendingSnapshot.exchange(nullptr, std::memory_order_acq_rel);
    delete activeSnapshot;
    delete transitioningOut;
    while (auto* retired = retiredSnapshots.pop())
        delete retired;
}

bool FxChainRuntime::prepare(double sampleRate, int maximumChannels, int maximumBlockSize) noexcept
{
    if (!validPreparation(sampleRate, maximumChannels, maximumBlockSize))
        return false;
    rate = sampleRate;
    preparedChannels = maximumChannels;
    maximumFrames = maximumBlockSize;
    delete pendingSnapshot.exchange(nullptr, std::memory_order_acq_rel);
    delete activeSnapshot;
    delete transitioningOut;
    activeSnapshot = nullptr;
    transitioningOut = nullptr;
    transitionComplete = false;
    while (auto* retired = retiredSnapshots.pop())
        delete retired;
    activeRevisionAtomic.store(0, std::memory_order_release);
    latestPublishedRevisionAtomic.store(0, std::memory_order_release);
    try
    {
        oldWork.setSize(maximumChannels, maximumBlockSize, false, true, true);
        newWork.setSize(maximumChannels, maximumBlockSize, false, true, true);
        const auto count = std::max(2, static_cast<int>(std::ceil(
            rate * static_cast<double>(transitionMilliseconds) / 1000.0)));
        fadeGains.resize(static_cast<std::size_t>(count));
        for (int i = 0; i < count; ++i)
        {
            const auto t = static_cast<double>(i) / static_cast<double>(count - 1);
            fadeGains[static_cast<std::size_t>(i)] = {
                static_cast<float>(std::cos(t * juce::MathConstants<double>::halfPi)),
                static_cast<float>(std::sin(t * juce::MathConstants<double>::halfPi)) };
        }
        fadeFrames = count;
    }
    catch (...)
    {
        return false;
    }
    alignmentRings = {};
    alignmentWrite = {};
    alignmentValid = {};
    lastMacroValues = {};
    macroValuesBeforeCallback = {};
    transitionOutMacroValues = {};
    latencySamplesAtomic.store(activeSnapshot != nullptr ? activeSnapshot->latencySamples() : 0,
                               std::memory_order_release);
    return true;
}

bool FxChainRuntime::publish(std::unique_ptr<FxChainSnapshot> snapshot) noexcept
{
    if (snapshot == nullptr || maximumFrames <= 0
        || snapshot->preparedChannels != preparedChannels
        || std::abs(snapshot->rate - rate) > 0.001)
        return false;
    const auto revision = snapshot->revision();
    auto latest = latestPublishedRevisionAtomic.load(std::memory_order_acquire);
    while (revision > latest)
    {
        if (latestPublishedRevisionAtomic.compare_exchange_weak(latest, revision,
                std::memory_order_acq_rel, std::memory_order_acquire))
            break;
    }
    if (revision <= latest)
        return false;
    auto* raw = snapshot.release();
    auto* superseded = pendingSnapshot.exchange(raw, std::memory_order_acq_rel);
    delete superseded; // still producer-owned and never observed by audio
    return true;
}

void FxChainRuntime::serviceTransitionRetirement() noexcept
{
    if (transitioningOut == nullptr || !transitionComplete)
        return;
    if (retiredSnapshots.push(transitioningOut))
    {
        transitioningOut = nullptr;
        transitionComplete = false;
    }
}

void FxChainRuntime::acquireAndInstallPending() noexcept
{
    serviceTransitionRetirement();
    if (transitioningOut != nullptr)
        return;
    auto* next = pendingSnapshot.exchange(nullptr, std::memory_order_acq_rel);
    if (next == nullptr)
        return;
    const auto activeRevision = activeSnapshot != nullptr ? activeSnapshot->revision() : 0;
    if (next->revision() <= activeRevision)
    {
        // Keep ownership in the normal retirement path; never destroy on audio.
        transitioningOut = next;
        transitionComplete = true;
        serviceTransitionRetirement();
        return;
    }
    if (activeSnapshot == nullptr)
    {
        activeSnapshot = next;
        activeRevisionAtomic.store(next->revision(), std::memory_order_release);
        latencySamplesAtomic.store(next->latencySamples(), std::memory_order_release);
        return;
    }
    beginTransition(next);
}

void FxChainRuntime::beginTransition(FxChainSnapshot* next) noexcept
{
    transitioningOut = activeSnapshot;
    transitionOutMacroValues = macroValuesBeforeCallback;
    activeSnapshot = next;
    fadePosition = 0;
    transitionComplete = false;
    const auto oldLatency = transitioningOut->latencySamples();
    const auto newLatency = activeSnapshot->latencySamples();
    transitionLatency = std::max(oldLatency, newLatency);
    alignmentDelay = { transitionLatency - oldLatency, transitionLatency - newLatency };
    alignmentWrite = {};
    alignmentValid = {};
    latencySamplesAtomic.store(transitionLatency, std::memory_order_release);
    activeRevisionAtomic.store(next->revision(), std::memory_order_release);
}

float FxChainRuntime::alignmentSample(int path, int channel, float input, int delayFrames) noexcept
{
    if (delayFrames <= 0)
        return input;
    const auto p = static_cast<std::size_t>(path);
    const auto c = static_cast<std::size_t>(channel);
    auto& write = alignmentWrite[p][c];
    const auto capacity = maximumCompensationFrames + 1;
    const auto read = (write - delayFrames + capacity) % capacity;
    const auto output = alignmentValid[p][c] >= delayFrames
        ? alignmentRings[p][c][static_cast<std::size_t>(read)] : 0.0f;
    alignmentRings[p][c][static_cast<std::size_t>(write)] = input;
    alignmentValid[p][c] = std::min(capacity, alignmentValid[p][c] + 1);
    alignmentWrite[p][c] = (write + 1) % capacity;
    return output;
}

void FxChainRuntime::process(juce::AudioBuffer<float>& buffer,
                             BasicFxParameters legacyParameters,
                             fx::MacroValues macroValues) noexcept
{
    macroValuesBeforeCallback = lastMacroValues;
    lastMacroValues = macroValues;
    callbackCount.fetch_add(1, std::memory_order_relaxed);
    if (maximumFrames <= 0 || preparedChannels <= 0 || buffer.getNumChannels() <= 0
        || buffer.getNumChannels() > preparedChannels)
    {
        oversizeCount.fetch_add(1, std::memory_order_relaxed);
        return;
    }

    const auto totalFrames = buffer.getNumSamples();
    int offset = 0;
    while (offset < totalFrames)
    {
        if (offset == 0)
            acquireAndInstallPending();
        const auto frames = std::min(maximumFrames, totalFrames - offset);
        oldWork.setSize(buffer.getNumChannels(), frames, false, false, true);
        newWork.setSize(buffer.getNumChannels(), frames, false, false, true);
        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
        {
            oldWork.copyFrom(channel, 0, buffer, channel, offset, frames);
            newWork.copyFrom(channel, 0, buffer, channel, offset, frames);
        }

        if (transitioningOut != nullptr && !transitionComplete)
        {
            transitioningOut->process(oldWork, legacyParameters, transitionOutMacroValues);
            activeSnapshot->process(newWork, legacyParameters, macroValues);
            int frame = 0;
            for (; frame < frames; ++frame)
            {
                const auto gains = fadeGains[static_cast<std::size_t>(std::min(fadePosition, fadeFrames - 1))];
                for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
                {
                    const auto oldSample = alignmentSample(0, channel, oldWork.getSample(channel, frame),
                                                           alignmentDelay[0]);
                    const auto newSample = alignmentSample(1, channel, newWork.getSample(channel, frame),
                                                           alignmentDelay[1]);
                    buffer.setSample(channel, offset + frame,
                                     oldSample * gains[0] + newSample * gains[1]);
                }
                if (++fadePosition >= fadeFrames)
                {
                    transitionComplete = true;
                    latencySamplesAtomic.store(activeSnapshot->latencySamples(), std::memory_order_release);
                    ++frame;
                    break;
                }
            }
            if (transitionComplete)
            {
                for (; frame < frames; ++frame)
                    for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
                        buffer.setSample(channel, offset + frame, newWork.getSample(channel, frame));
                serviceTransitionRetirement();
            }
        }
        else if (activeSnapshot != nullptr)
        {
            activeSnapshot->process(newWork, legacyParameters, macroValues);
            for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
                buffer.copyFrom(channel, offset, newWork, channel, 0, frames);
        }
        offset += frames;
    }
    serviceTransitionRetirement();
}

void FxChainRuntime::reclaimRetired() noexcept
{
    while (auto* snapshot = retiredSnapshots.pop())
        delete snapshot;
}
} // namespace fx::dsp
