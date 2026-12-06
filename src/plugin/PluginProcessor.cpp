#include "PluginProcessor.h"
#include "PluginEditor.h"
#include "../auto_slicing/NativeConservative.h"
#include "../dsp/FxEngineSchema.h"
#include "../dsp/FxChainRuntime.h"
#include "../dsp/FxFactoryPresets.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <new>

namespace
{
constexpr juce::uint64 maximumEmbeddedPcmBytes = juce::uint64 { 48 } * 1024 * 1024;
constexpr int maximumPluginStateBytes = 72 * 1024 * 1024;

int factoryChoiceForPreset(const std::string& id)
{
    if (id == "legacy-basic-v0") return 0;
    for (std::size_t i = 0; i < fx::factoryPresets().size(); ++i)
        if (id == fx::factoryPresets()[i].id) return static_cast<int>(i + 1);
    return -1;
}

int currentFactoryChoice(const juce::AudioProcessorValueTreeState& state,
                         const std::atomic<float>* rawValue) noexcept
{
    if (rawValue == nullptr)
        return 0;
    auto* parameter = dynamic_cast<juce::RangedAudioParameter*>(state.getParameter("fx_preset"));
    if (parameter == nullptr)
        return 0;
    // APVTS raw values are denormalised choice indices.
    return static_cast<int>(std::lround(rawValue->load(std::memory_order_relaxed)));
}

juce::ValueTree serializeSlicePlan(const juce::Identifier& type, const SliceEngine& engine)
{
    juce::ValueTree plan(type);
    plan.setProperty("sampleFrames", static_cast<juce::int64>(engine.sampleCount()), nullptr);
    plan.setProperty("revision", static_cast<juce::int64>(engine.revision()), nullptr);
    for (const auto& slice : engine.slices())
    {
        juce::ValueTree node("SLICE");
        node.setProperty("id", juce::String(std::to_string(slice.id)), nullptr);
        node.setProperty("start", static_cast<juce::int64>(slice.startSample), nullptr);
        node.setProperty("end", static_cast<juce::int64>(slice.endSample), nullptr);
        node.setProperty("midiNote", slice.midiNote, nullptr);
        node.setProperty("volume", slice.parameters.volume, nullptr);
        node.setProperty("pan", slice.parameters.pan, nullptr);
        node.setProperty("pitchSemitones", slice.parameters.pitchSemitones, nullptr);
        node.setProperty("attackSeconds", slice.parameters.envelope.attackSeconds, nullptr);
        node.setProperty("decaySeconds", slice.parameters.envelope.decaySeconds, nullptr);
        node.setProperty("sustainLevel", slice.parameters.envelope.sustainLevel, nullptr);
        node.setProperty("releaseSeconds", slice.parameters.envelope.releaseSeconds, nullptr);
        plan.addChild(node, -1, nullptr);
    }
    return plan;
}

bool parseUnsignedId(const juce::var& value, std::uint64_t& output)
{
    const auto text = value.toString().toStdString();
    if (text.empty() || text.size() > 20)
        return false;
    char* end = nullptr;
    const auto parsed = std::strtoull(text.c_str(), &end, 10);
    if (end == text.c_str() || *end != '\0' || parsed == 0)
        return false;
    output = static_cast<std::uint64_t>(parsed);
    return true;
}

bool parseSlicePlan(const juce::ValueTree& plan, std::int64_t sampleFrames,
                    std::vector<Slice>& output)
{
    if (!plan.isValid() || sampleFrames <= 0 || plan.getNumChildren() > 4096)
        return false;
    if (static_cast<std::int64_t>(plan.getProperty("sampleFrames", -1)) != sampleFrames)
        return false;
    try
    {
        std::vector<Slice> staged;
        staged.reserve(static_cast<std::size_t>(plan.getNumChildren()));
        for (int i = 0; i < plan.getNumChildren(); ++i)
        {
            const auto node = plan.getChild(i);
            if (!node.hasType("SLICE"))
                return false;
            Slice slice;
            std::uint64_t id = 0;
            if (!parseUnsignedId(node.getProperty("id"), id))
                return false;
            slice.id = id;
            slice.startSample = static_cast<std::int64_t>(node.getProperty("start", -1));
            slice.endSample = static_cast<std::int64_t>(node.getProperty("end", -1));
            slice.midiNote = static_cast<int>(node.getProperty("midiNote", -1));
            slice.parameters.volume = static_cast<float>(node.getProperty("volume", -1.0));
            slice.parameters.pan = static_cast<float>(node.getProperty("pan", 2.0));
            slice.parameters.pitchSemitones = static_cast<float>(node.getProperty("pitchSemitones", 100.0));
            slice.parameters.envelope.attackSeconds = static_cast<float>(node.getProperty("attackSeconds", -1.0));
            slice.parameters.envelope.decaySeconds = static_cast<float>(node.getProperty("decaySeconds", -1.0));
            slice.parameters.envelope.sustainLevel = static_cast<float>(node.getProperty("sustainLevel", -1.0));
            slice.parameters.envelope.releaseSeconds = static_cast<float>(node.getProperty("releaseSeconds", -1.0));
            if (slice.startSample < 0 || slice.endSample <= slice.startSample
                || slice.endSample > sampleFrames || !slice.parameters.isValid())
                return false;
            staged.push_back(slice);
        }
        output = std::move(staged);
        return true;
    }
    catch (const std::bad_alloc&)
    {
        return false;
    }
}

bool writeEmbeddedPcm(const SampleStorage& sample, juce::String& encoded)
{
    const auto& audio = sample.audio();
    const auto frames = audio.getNumSamples();
    const auto channels = audio.getNumChannels();
    if (frames <= 0 || channels < 1 || channels > 2)
        return false;
    const auto byteCount = static_cast<juce::uint64>(frames)
        * static_cast<juce::uint64>(channels) * sizeof(float);
    if (byteCount > maximumEmbeddedPcmBytes)
        return false;
    try
    {
        juce::MemoryOutputStream bytes;
        for (int frame = 0; frame < frames; ++frame)
            for (int channel = 0; channel < channels; ++channel)
            {
                const auto value = audio.getSample(channel, frame);
                if (!std::isfinite(value))
                    return false;
                bytes.writeFloat(value);
            }
        encoded = bytes.getMemoryBlock().toBase64Encoding();
        return true;
    }
    catch (const std::bad_alloc&)
    {
        return false;
    }
}
}

CreativeSamplerAudioProcessor::CreativeSamplerAudioProcessor()
    : AudioProcessor(BusesProperties().withOutput("Output", juce::AudioChannelSet::stereo(), true)),
      parameters(*this, nullptr, "PARAMETERS", createParameterLayout()),
      bpmAnalyzer(std::make_shared<BPMAnalyzer>()),
      keyAnalyzer(std::make_shared<KeyAnalyzer>()),
      transientAnalyzer(std::make_shared<TransientAnalyzer>()),
      importService([this](AudioImportResult result) { handleImportResult(std::move(result)); })
{
    volumeParameter = parameters.getRawParameterValue("volume");
    basicFxParameterValues = { parameters.getRawParameterValue("fx_tone"),
        parameters.getRawParameterValue("fx_drive"), parameters.getRawParameterValue("fx_echo"),
        parameters.getRawParameterValue("fx_blend") };
    for (std::size_t i = 0; i < fxMacroParameterValues.size(); ++i)
        fxMacroParameterValues[i] = parameters.getRawParameterValue("fx_macro_" + juce::String(static_cast<int>(i + 1)));
    fxPresetParameter = parameters.getRawParameterValue("fx_preset");
    activeFactoryChain = fx::migrateLegacyBasicFx(1.0, 0.0, 0.0, 0.0);
    startTimerHz(30);
}

CreativeSamplerAudioProcessor::~CreativeSamplerAudioProcessor()
{
    // Timer::stopTimer removes future ticks but does not join a callback that is
    // already running on the message thread. Hold the manager lock through teardown.
    juce::MessageManagerLock messageManagerLock;
    stopTimer();
    cancelAutoSlice();
    if (autoSliceWorker.valid())
        autoSliceWorker.wait();
    if (factoryFxWorker.valid())
        factoryFxWorker.wait();
    importService.shutdown();
    analysisCoordinator.shutdown();
    playbackEngine.reclaimRetired();
    slicePlaybackEngine.reclaimRetired();
    fxChainRuntime.reclaimRetired();
    currentSample.reset();
}

void CreativeSamplerAudioProcessor::prepareToPlay(double sampleRate, int samplesPerBlock)
{
    std::lock_guard<std::mutex> fxControlLock(fxControlMutex);
    playbackEngine.prepare(sampleRate);
    slicePlaybackEngine.prepare(sampleRate);
    basicFxProcessor.prepare(sampleRate, getTotalNumOutputChannels());
    fxRuntimePrepared = fxChainRuntime.prepare(sampleRate, getTotalNumOutputChannels(),
                                                std::max(1, samplesPerBlock));
    fxPreparedSampleRate = sampleRate;
    fxPreparedChannels = getTotalNumOutputChannels();
    fxPreparedMaximumBlock = std::max(1, samplesPerBlock);
    if (fxRuntimePrepared)
    {
        std::string error;
        const auto* definition = fx::findFactoryPreset(activeFactoryPresetId);
        auto initial = fx::dsp::FxChainRuntime::prepareSnapshot(activeFactoryChain, sampleRate,
            getTotalNumOutputChannels(), std::max(1, samplesPerBlock), 1, error, definition);
        fxRuntimePrepared = initial != nullptr && fxChainRuntime.publish(std::move(initial));
        activeFactoryRevision = fxRuntimePrepared ? 1 : 0;
        const auto requestedChoice = currentFactoryChoice(parameters, fxPresetParameter);
        if (fxRuntimePrepared && requestedChoice != lastAppliedFactoryChoice)
            (void) activateFactoryPreset(requestedChoice, error);
        publishedFxLatency = -1;
    }
    const auto& activeSlices = workspaceSlices.active();
    if (currentSample != nullptr && activeSlices.sampleId() != 0
        && activeSlices.sampleId() == currentSampleIdentity
        && activeSlices.sampleCount() == currentSample->audio().getNumSamples())
    {
        auto snapshot = SlicePlaybackSnapshot::create(currentSample, activeSlices.sampleId(),
            activeSlices, activeSliceFxConfig.nodes.empty() ? nullptr : &activeSliceFxConfig,
            sampleRate, nullptr, activeSliceFxRevision,
            workspaceSlices.mode() == WorkspaceMode::basic
                ? SlicePlaybackSnapshot::RevisionDomain::basic
                : SlicePlaybackSnapshot::RevisionDomain::advanced,
            workspaceSlices.mode() == WorkspaceMode::basic
                ? std::optional<ADSRParameters>(basicEnvelopeParameters()) : std::nullopt);
        if (snapshot != nullptr && slicePlaybackEngine.publishSnapshot(std::move(snapshot)))
        {
            publishedSliceRevision = activeSlices.revision();
            publishedWorkspaceMode = workspaceSlices.mode();
        }
    }
}

bool CreativeSamplerAudioProcessor::prepareAndPublishFxChain(const fx::ChainState& state,
    std::uint64_t revision, std::string& error)
{
    std::lock_guard<std::mutex> fxControlLock(fxControlMutex);
    error.clear();
    if (!fxRuntimePrepared || fxPreparedSampleRate <= 0.0 || fxPreparedChannels <= 0
        || fxPreparedMaximumBlock <= 0)
    {
        error = "The FX runtime is not prepared by the host yet.";
        return false;
    }
    auto snapshot = fx::dsp::FxChainRuntime::prepareSnapshot(state, fxPreparedSampleRate,
        fxPreparedChannels, fxPreparedMaximumBlock, revision, error);
    if (snapshot == nullptr)
        return false;
    if (!fxChainRuntime.publish(std::move(snapshot)))
    {
        error = "The FX chain revision is stale or the runtime is not prepared.";
        return false;
    }
    return true;
}

bool CreativeSamplerAudioProcessor::prepareAndPublishSliceFxChain(
    const fx::ChainState& state, std::string& error)
{
    error.clear();
    if (!juce::MessageManager::existsAndIsCurrentThread())
    {
        error = "Slice FX snapshots must be prepared from the control thread.";
        return false;
    }
    if (!fxRuntimePrepared || currentSample == nullptr || fxPreparedSampleRate <= 0.0)
    {
        error = "A current sample and prepared playback rate are required.";
        return false;
    }
    const auto validation = state.nodes.empty() ? fx::Validation {} : fx::validate(state, true);
    if (!validation.valid())
    {
        error = validation.issues.front().detail;
        return false;
    }
    for (const auto& node : state.nodes)
        if (node.scope != fx::Scope::slice)
        {
            error = "Only slice-scoped nodes can be published to the voice pool.";
            return false;
        }

    auto& activeSlices = workspaceSlices.active();
    if (activeSlices.sampleId() == 0 || activeSlices.sampleId() != currentSampleIdentity
        || activeSlices.sampleCount() != currentSample->audio().getNumSamples())
    {
        error = "The active Slice Plan does not belong to the current sample.";
        return false;
    }
    try
    {
        auto stagedConfig = state;
        if (activeSliceFxRevision == std::numeric_limits<std::uint64_t>::max())
        {
            error = "Slice FX revision counter is exhausted.";
            return false;
        }
        const auto nextFxRevision = activeSliceFxRevision + 1;
        auto snapshot = SlicePlaybackSnapshot::create(currentSample, activeSlices.sampleId(),
            activeSlices, stagedConfig.nodes.empty() ? nullptr : &stagedConfig,
            fxPreparedSampleRate, &error, nextFxRevision,
            workspaceSlices.mode() == WorkspaceMode::basic
                ? SlicePlaybackSnapshot::RevisionDomain::basic
                : SlicePlaybackSnapshot::RevisionDomain::advanced,
            workspaceSlices.mode() == WorkspaceMode::basic
                ? std::optional<ADSRParameters>(basicEnvelopeParameters()) : std::nullopt);
        if (snapshot == nullptr)
        {
            if (error.empty()) error = "Could not prepare the slice FX playback snapshot.";
            return false;
        }
        if (!slicePlaybackEngine.publishSnapshot(std::move(snapshot)))
        {
            error = "The slice FX playback snapshot is stale or could not be published.";
            return false;
        }
        activeSliceFxConfig = std::move(stagedConfig);
        activeSliceFxRevision = nextFxRevision;
        publishedSliceRevision = activeSlices.revision();
        publishedWorkspaceMode = workspaceSlices.mode();
        return true;
    }
    catch (const std::bad_alloc&)
    {
        error = "Not enough memory to prepare the slice FX snapshot.";
        return false;
    }
}

void CreativeSamplerAudioProcessor::releaseResources()
{
    playbackEngine.stop();
    slicePlaybackEngine.stopVoices();
}

bool CreativeSamplerAudioProcessor::isBusesLayoutSupported(const BusesLayout& layouts) const
{
    const auto output = layouts.getMainOutputChannelSet();
    return output == juce::AudioChannelSet::mono() || output == juce::AudioChannelSet::stereo();
}

void CreativeSamplerAudioProcessor::processBlock(juce::AudioBuffer<float>& buffer,
                                                  juce::MidiBuffer& midiMessages)
{
    juce::ScopedNoDenormals noDenormals;
    const auto baseWasPlaying = playbackEngine.isPlaying();
    playbackEngine.setVolume(volumeValue());
    slicePlaybackEngine.setVolume(volumeValue());
    playbackEngine.process(buffer);
    slicePlaybackEngine.process(buffer, midiMessages,
                                baseWasPlaying || playbackEngine.isPlaying());
    if (fxRuntimePrepared)
    {
        fx::MacroValues macros {};
        for (std::size_t i = 0; i < macros.size(); ++i)
            macros[i] = fxMacroParameterValues[i] != nullptr
                ? fxMacroParameterValues[i]->load(std::memory_order_relaxed) : 0.0;
        fxChainRuntime.process(buffer, basicFxParameters(), macros);
    }
    else
        basicFxProcessor.process(buffer, basicFxParameters());
    midiMessages.clear();
}

juce::AudioProcessorEditor* CreativeSamplerAudioProcessor::createEditor()
{
    return new CreativeSamplerAudioProcessorEditor(*this);
}

void CreativeSamplerAudioProcessor::getStateInformation(juce::MemoryBlock& destinationData)
{
    auto state = parameters.copyState();
    std::lock_guard<std::mutex> fxControlLock(fxControlMutex);
    if (auto existing = state.getChildWithName("FX_ENGINE_STATE"); existing.isValid())
        state.removeChild(existing, nullptr);
    if (auto existing = state.getChildWithName("FX_FACTORY_STATE"); existing.isValid())
        state.removeChild(existing, nullptr);
    if (auto existing = state.getChildWithName("SLICE_FX_STATE"); existing.isValid())
        state.removeChild(existing, nullptr);
    if (auto existing = state.getChildWithName("CREATIVE_SAMPLER_STATE"); existing.isValid())
        state.removeChild(existing, nullptr);
    fx::ChainState chainState;
    if (fx::readLegacyBasicFx(state, chainState))
        state.addChild(fx::toValueTree(chainState), -1, nullptr);
    state.addChild(fx::toFactoryPresetValueTree(activeFactoryPresetId, activeFactoryChain), -1, nullptr);
    if (!activeSliceFxConfig.nodes.empty())
    {
        juce::ValueTree sliceFxState("SLICE_FX_STATE");
        sliceFxState.addChild(fx::toValueTree(activeSliceFxConfig), -1, nullptr);
        state.addChild(sliceFxState, -1, nullptr);
    }

    juce::ValueTree samplerState("CREATIVE_SAMPLER_STATE");
    samplerState.setProperty("schemaVersion", 1, nullptr);
    samplerState.addChild(serializeSlicePlan("BASIC_SLICE_PLAN", workspaceSlices.basic()), -1, nullptr);
    samplerState.addChild(serializeSlicePlan("ADVANCED_SLICE_PLAN", workspaceSlices.advanced()), -1, nullptr);
    juce::ValueTree sampleState("SAMPLE_STORAGE");
    sampleState.setProperty("present", currentSample != nullptr, nullptr);
    if (currentSample != nullptr)
    {
        const auto& metadata = currentSample->metadata();
        sampleState.setProperty("fileName", metadata.fileName, nullptr);
        sampleState.setProperty("filePath", metadata.filePath, nullptr);
        sampleState.setProperty("sampleRate", metadata.sampleRate, nullptr);
        sampleState.setProperty("channels", metadata.channelCount, nullptr);
        sampleState.setProperty("bitDepth", metadata.bitDepth, nullptr);
        sampleState.setProperty("frames", metadata.sampleCount, nullptr);
        juce::String embeddedPcm;
        if (writeEmbeddedPcm(*currentSample, embeddedPcm))
        {
            sampleState.setProperty("storageMode", "embedded-f32", nullptr);
            sampleState.setProperty("pcmBase64", embeddedPcm, nullptr);
        }
        else
        {
            sampleState.setProperty("storageMode", "external-reference", nullptr);
        }
    }
    else
        sampleState.setProperty("storageMode", "none", nullptr);
    samplerState.addChild(sampleState, -1, nullptr);
    state.addChild(samplerState, -1, nullptr);
    if (parameters.getParameter("fx_preset") != nullptr)
        if (auto presetValue = state.getChildWithProperty("id", "fx_preset"); presetValue.isValid())
            presetValue.setProperty("value", static_cast<float>(lastAppliedFactoryChoice), nullptr);
    if (auto xml = state.createXml())
    {
        xml->setAttribute("workspaceMode", workspaceSlices.mode() == WorkspaceMode::advanced
            ? "advanced" : "basic");
        copyXmlToBinary(*xml, destinationData);
    }
}

void CreativeSamplerAudioProcessor::setStateInformation(const void* data, int sizeInBytes)
{
    pendingPluginRestore.reset();
    importService.cancelPending();
    const auto failRestore = [this](const juce::String& reason)
    {
        currentImportStatusKind = ImportStatus::failed;
        currentImportStatus = "Could not restore project state: " + reason;
    };
    if (data == nullptr || sizeInBytes <= 0 || sizeInBytes > maximumPluginStateBytes)
    {
        failRestore("the data is empty or exceeds the safe 72 MiB limit.");
        return;
    }
    auto xml = getXmlFromBinary(data, sizeInBytes);
    if (xml == nullptr || !xml->hasTagName(parameters.state.getType()))
    {
        failRestore("the serialized format is damaged or unsupported.");
        return;
    }

    auto restoredState = juce::ValueTree::fromXml(*xml);
    fx::ChainState chainState;
    fx::Validation validation;
    const auto schemaState = restoredState.getChildWithName("FX_ENGINE_STATE");
    if (schemaState.isValid())
    {
        if (!fx::fromValueTree(schemaState, chainState, validation))
        {
            const auto detail = validation.issues.empty() ? juce::String{}
                : ": " + juce::String::fromUTF8(validation.issues.front().detail.c_str());
            failRestore("the saved global FX chain is invalid" + detail);
            return;
        }
        validation = fx::validate(chainState, true);
        if (!validation.valid())
        {
            const auto detail = validation.issues.empty() ? juce::String{}
                : ": " + juce::String::fromUTF8(validation.issues.front().detail.c_str());
            failRestore("the saved global FX chain is invalid" + detail);
            return;
        }
        fx::ChainState legacyMirror;
        if (!fx::readLegacyBasicFx(restoredState, legacyMirror)
            || !fx::toValueTree(legacyMirror).isEquivalentTo(schemaState))
        {
            failRestore("the saved legacy FX mirror does not match the FX chain.");
            return;
        }
    }
    else
    {
        if (!fx::readLegacyBasicFx(restoredState, chainState))
        {
            failRestore("the legacy FX state is invalid.");
            return;
        }
        restoredState.addChild(fx::toValueTree(chainState), -1, nullptr);
    }
    auto restoredFactoryId = std::string("legacy-basic-v0");
    auto restoredFactoryChain = chainState;
    const auto factoryState = restoredState.getChildWithName("FX_FACTORY_STATE");
    if (factoryState.isValid())
    {
        std::string factoryStateError;
        if (!fx::fromFactoryPresetValueTree(factoryState, restoredFactoryId,
                restoredFactoryChain, factoryStateError))
        {
            failRestore("the saved factory preset is invalid: " + factoryStateError);
            return;
        }
    }
    const auto restoredChoice = factoryChoiceForPreset(restoredFactoryId);
    if (restoredChoice < 0)
    {
        failRestore("the saved factory preset is unknown.");
        return;
    }
    if (parameters.getParameter("fx_preset") != nullptr)
        if (auto presetValue = restoredState.getChildWithProperty("id", "fx_preset"); presetValue.isValid())
            presetValue.setProperty("value", static_cast<float>(restoredChoice), nullptr);

    auto restoredSliceChain = fx::ChainState {};
    const auto sliceFxTree = restoredState.getChildWithName("SLICE_FX_STATE");
    if (sliceFxTree.isValid())
    {
        if (!fx::fromValueTree(sliceFxTree.getChildWithName("FX_ENGINE_STATE"), restoredSliceChain, validation))
        {
            const auto detail = validation.issues.empty() ? juce::String{}
                : ": " + juce::String::fromUTF8(validation.issues.front().detail.c_str());
            failRestore("the saved slice FX chain is invalid" + detail);
            return;
        }
        validation = fx::validate(restoredSliceChain, true);
        if (!validation.valid())
        {
            const auto detail = validation.issues.empty() ? juce::String{}
                : ": " + juce::String::fromUTF8(validation.issues.front().detail.c_str());
            failRestore("the saved slice FX chain is invalid" + detail);
            return;
        }
    }

    const auto modeText = xml->getStringAttribute("workspaceMode", "basic");
    const auto restoredMode = modeText == "advanced" ? WorkspaceMode::advanced : WorkspaceMode::basic;
    const auto customState = restoredState.getChildWithName("CREATIVE_SAMPLER_STATE");
    if (!customState.isValid())
    {
        // Legacy projects contain APVTS/FX only. Preserve their migration path.
        workspaceSlices.setMode(restoredMode);
        publishedSliceRevision = std::numeric_limits<std::uint64_t>::max();
        parameters.replaceState(restoredState);
        {
            std::lock_guard<std::mutex> fxControlLock(fxControlMutex);
            if (fxRuntimePrepared)
            {
                std::string restoreError;
                queueFactoryChain(std::move(restoredFactoryChain), std::move(restoredFactoryId), restoredChoice,
                                  false, restoreError);
                if (!restoreError.empty()) factoryPresetError = std::move(restoreError);
            }
            else
            {
                activeFactoryPresetId = std::move(restoredFactoryId);
                activeFactoryChain = std::move(restoredFactoryChain);
                lastAppliedFactoryChoice = restoredChoice;
            }
        }
        currentImportStatusKind = sampleMetadata.has_value() ? ImportStatus::failed : ImportStatus::idle;
        currentImportStatus = sampleMetadata.has_value()
            ? "Legacy project restored; it did not contain sample audio, so the existing sample was kept."
            : "Legacy project restored; this project format did not store sample audio.";
        return;
    }

    if (static_cast<int>(customState.getProperty("schemaVersion", 0)) != 1)
    {
        failRestore("the state schema version is unknown.");
        return;
    }
    const auto sampleState = customState.getChildWithName("SAMPLE_STORAGE");
    if (!sampleState.isValid())
    {
        failRestore("the sample storage record is missing.");
        return;
    }

    PendingPluginRestore pending;
    pending.parameterState = restoredState;
    pending.mode = restoredMode;
    pending.factoryPresetId = restoredFactoryId;
    pending.factoryChain = restoredFactoryChain;
    pending.sliceChain = restoredSliceChain;
    pending.factoryChoice = restoredChoice;
    const auto hasSavedSample = static_cast<bool>(sampleState.getProperty("present", false));
    if (!hasSavedSample)
    {
        importService.cancelPending();
        cancelAutoSlice();
        ++autoSliceSourceRevision;
        if (!playbackEngine.clearSample())
        {
            currentImportStatusKind = ImportStatus::failed;
            currentImportStatus = "Could not safely clear the previous sample while restoring this project.";
            return;
        }
        slicePlaybackEngine.setCurrentSampleId(0);
        slicePlaybackEngine.stopVoices();
        analysisCoordinator.setCurrentSample(0);
        workspaceSlices.clear();
        currentSample.reset();
        sampleMetadata.reset();
        waveform.reset();
        currentSampleIdentity = 0;
        autoSliceRequestedGeneration = 0;
        currentAutoSliceStatus = AutoSliceStatus::idle;
        currentAutoSliceMessage = "No sample loaded.";
        currentImportStatusKind = ImportStatus::idle;
        currentImportStatus = "No sample loaded.";
        publishedSliceRevision = std::numeric_limits<std::uint64_t>::max();
        hasPublishedBasicEnvelope = false;
        workspaceSlices.setMode(restoredMode);
        activeSliceFxConfig = std::move(pending.sliceChain);
        parameters.replaceState(restoredState);
        {
            std::lock_guard<std::mutex> fxControlLock(fxControlMutex);
            if (fxRuntimePrepared)
            {
                std::string restoreError;
                queueFactoryChain(std::move(pending.factoryChain), std::move(pending.factoryPresetId),
                                  pending.factoryChoice, false, restoreError);
                if (!restoreError.empty())
                    factoryPresetError = std::move(restoreError);
            }
            else
            {
                activeFactoryPresetId = std::move(pending.factoryPresetId);
                activeFactoryChain = std::move(pending.factoryChain);
                lastAppliedFactoryChoice = pending.factoryChoice;
            }
        }
        publishSliceSnapshotIfNeeded();
        return;
    }

    SampleMetadata metadata;
    metadata.fileName = sampleState.getProperty("fileName").toString();
    metadata.filePath = sampleState.getProperty("filePath").toString();
    metadata.sampleRate = static_cast<double>(sampleState.getProperty("sampleRate", 0.0));
    metadata.channelCount = static_cast<int>(sampleState.getProperty("channels", 0));
    metadata.bitDepth = static_cast<int>(sampleState.getProperty("bitDepth", 0));
    metadata.sampleCount = static_cast<juce::int64>(sampleState.getProperty("frames", 0));
    if (metadata.sampleCount <= 0 || metadata.sampleCount > std::numeric_limits<int>::max()
        || metadata.channelCount < 1 || metadata.channelCount > 2
        || !std::isfinite(metadata.sampleRate) || metadata.sampleRate <= 0.0)
    {
        failRestore("the saved sample metadata is invalid.");
        return;
    }
    pending.sampleFrames = metadata.sampleCount;
    pending.sampleRate = metadata.sampleRate;
    pending.sampleChannels = metadata.channelCount;
    if (!parseSlicePlan(customState.getChildWithName("BASIC_SLICE_PLAN"), pending.sampleFrames,
                        pending.basicSlices)
        || !parseSlicePlan(customState.getChildWithName("ADVANCED_SLICE_PLAN"), pending.sampleFrames,
                           pending.advancedSlices))
    {
        failRestore("a saved Basic or Advanced slice plan is invalid.");
        return;
    }
    SliceEngine basicValidation;
    SliceEngine advancedValidation;
    if (!basicValidation.restoreSerializedState(1, pending.sampleFrames, pending.basicSlices)
        || !advancedValidation.restoreSerializedState(1, pending.sampleFrames, pending.advancedSlices))
    {
        failRestore("the saved slice plan geometry is invalid.");
        return;
    }

    const auto storageMode = sampleState.getProperty("storageMode").toString();
    pendingPluginRestore = std::move(pending);
    cancelAutoSlice();
    autoSliceRequestedGeneration = 0;
    currentImportStatusKind = ImportStatus::loading;
    currentImportStatus = "Restoring " + metadata.fileName + "…";
    currentAutoSliceStatus = AutoSliceStatus::waitingForAnalysis;
    currentAutoSliceMessage = "Restoring the saved sample and slice plans.";
    if (storageMode == "embedded-f32")
    {
        const auto encoded = sampleState.getProperty("pcmBase64").toString();
        if (encoded.isEmpty() || encoded.length() > 64 * 1024 * 1024)
        {
            pendingPluginRestore.reset();
            currentImportStatusKind = ImportStatus::failed;
            currentImportStatus = "The embedded sample data is missing or exceeds the safe limit.";
            return;
        }
        importService.loadEmbeddedAsync(std::move(metadata), encoded);
    }
    else if (storageMode == "external-reference")
    {
        const juce::File sourceFile(metadata.filePath);
        if (!sourceFile.existsAsFile())
        {
            pendingPluginRestore.reset();
            currentImportStatusKind = ImportStatus::failed;
            currentImportStatus = "The saved sample was too large to embed and its source file is unavailable: "
                + metadata.filePath;
            return;
        }
        importService.loadAsync(sourceFile);
    }
    else
    {
        pendingPluginRestore.reset();
        currentImportStatusKind = ImportStatus::failed;
        currentImportStatus = "The saved sample uses an unknown storage format.";
    }
}

juce::AudioProcessorValueTreeState::ParameterLayout
CreativeSamplerAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;
    layout.add(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID { "volume", 1 }, "Volume",
        juce::NormalisableRange<float> { 0.0f, 1.0f, 0.001f }, 0.8f));
    layout.add(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID { "basic_env_attack", 1 },
        "Basic Envelope Attack", juce::NormalisableRange<float> { 0.0f, 1.0f, 0.001f }, 0.0f));
    layout.add(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID { "basic_env_decay", 1 },
        "Basic Envelope Decay", juce::NormalisableRange<float> { 0.0f, 1.0f, 0.001f }, 0.0f));
    layout.add(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID { "basic_env_sustain", 1 },
        "Basic Envelope Sustain", juce::NormalisableRange<float> { 0.0f, 1.0f, 0.001f }, 1.0f));
    layout.add(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID { "basic_env_release", 1 },
        "Basic Envelope Release", juce::NormalisableRange<float> { 0.0f, 1.0f, 0.001f }, 0.0f));
    layout.add(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID { "fx_tone", 1 },
        "FX Tone", juce::NormalisableRange<float> { 0.0f, 1.0f, 0.001f }, 1.0f));
    layout.add(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID { "fx_drive", 1 },
        "FX Drive", juce::NormalisableRange<float> { 0.0f, 1.0f, 0.001f }, 0.0f));
    layout.add(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID { "fx_echo", 1 },
        "FX Echo", juce::NormalisableRange<float> { 0.0f, 1.0f, 0.001f }, 0.0f));
    layout.add(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID { "fx_blend", 1 },
        "FX Blend", juce::NormalisableRange<float> { 0.0f, 1.0f, 0.001f }, 0.0f));
    juce::StringArray presetNames { "Legacy Basic" };
    for (const auto& preset : fx::factoryPresets())
        presetNames.add(preset.name);
    layout.add(std::make_unique<juce::AudioParameterChoice>(juce::ParameterID { "fx_preset", 1 },
        "FX Preset", presetNames, 0));
    for (int i = 1; i <= 6; ++i)
        layout.add(std::make_unique<juce::AudioParameterFloat>(
            juce::ParameterID { "fx_macro_" + juce::String(i), 1 }, "FX Macro " + juce::String(i),
            juce::NormalisableRange<float> { 0.0f, 1.0f, 0.001f }, 0.0f));
    return layout;
}

void CreativeSamplerAudioProcessor::importFile(const juce::File& file)
{
    pendingPluginRestore.reset();
    cancelAutoSlice();
    autoSliceRequestedGeneration = 0;
    currentAutoSliceStatus = AutoSliceStatus::waitingForAnalysis;
    currentAutoSliceMessage = "Waiting for sample analysis before slicing.";
    currentImportStatusKind = ImportStatus::loading;
    currentImportStatus = "Loading " + file.getFileName() + "…";
    importService.loadAsync(file);
}

float CreativeSamplerAudioProcessor::volumeValue() const noexcept
{
    return volumeParameter != nullptr ? volumeParameter->load(std::memory_order_relaxed) : 0.8f;
}

bool CreativeSamplerAudioProcessor::setWorkspaceMode(WorkspaceMode mode) noexcept
{
    if (!juce::MessageManager::existsAndIsCurrentThread())
        return false;
    const auto& targetSlices = mode == WorkspaceMode::basic
        ? workspaceSlices.basic() : workspaceSlices.advanced();
    if (currentSample != nullptr && targetSlices.sampleId() != 0
        && targetSlices.sampleId() != currentSampleIdentity)
        return false;
    if (currentSample != nullptr && targetSlices.sampleId() != 0
        && targetSlices.sampleId() == currentSampleIdentity)
    {
        auto snapshot = SlicePlaybackSnapshot::create(currentSample, targetSlices.sampleId(), targetSlices,
            activeSliceFxConfig.nodes.empty() ? nullptr : &activeSliceFxConfig, fxPreparedSampleRate,
            nullptr, activeSliceFxRevision, mode == WorkspaceMode::basic
                ? SlicePlaybackSnapshot::RevisionDomain::basic
                : SlicePlaybackSnapshot::RevisionDomain::advanced,
            mode == WorkspaceMode::basic
                ? std::optional<ADSRParameters>(basicEnvelopeParameters()) : std::nullopt);
        if (!slicePlaybackEngine.publishSnapshot(std::move(snapshot)))
            return false;
        publishedSliceRevision = targetSlices.revision();
    }
    else
    {
        publishedSliceRevision = std::numeric_limits<std::uint64_t>::max();
    }
    workspaceSlices.setMode(mode);
    publishedWorkspaceMode = mode;
    return true;
}

BasicFxParameters CreativeSamplerAudioProcessor::basicFxParameters() const noexcept
{
    auto read = [this](std::size_t index, float fallback)
    {
        return basicFxParameterValues[index] != nullptr
            ? basicFxParameterValues[index]->load(std::memory_order_relaxed) : fallback;
    };
    return { read(0, 1.0f), read(1, 0.0f), read(2, 0.0f), read(3, 0.0f) };
}

bool CreativeSamplerAudioProcessor::setBasicFxParameter(const juce::String& parameter,
                                                          float normalizedValue) noexcept
{
    if (!std::isfinite(normalizedValue) || normalizedValue < 0.0f || normalizedValue > 1.0f)
        return false;
    const auto id = "fx_" + parameter;
    auto* control = parameters.getParameter(id);
    if (control == nullptr)
        return false;
    control->beginChangeGesture();
    control->setValueNotifyingHost(normalizedValue);
    control->endChangeGesture();
    return true;
}

bool CreativeSamplerAudioProcessor::applyBasicFxPreset(const juce::String& presetId) noexcept
{
    const auto found = std::find_if(basicFxPresets.begin(), basicFxPresets.end(),
        [&presetId](const auto& preset) { return presetId == preset.id; });
    if (found == basicFxPresets.end())
        return false;
    return setBasicFxParameter("tone", found->values.tone)
        && setBasicFxParameter("drive", found->values.drive)
        && setBasicFxParameter("echo", found->values.echo)
        && setBasicFxParameter("blend", found->values.blend);
}

juce::String CreativeSamplerAudioProcessor::basicFxPresetName() const
{
    const auto values = basicFxParameters();
    for (const auto& preset : basicFxPresets)
        if (std::abs(values.tone - preset.values.tone) < 0.0011f
            && std::abs(values.drive - preset.values.drive) < 0.0011f
            && std::abs(values.echo - preset.values.echo) < 0.0011f
            && std::abs(values.blend - preset.values.blend) < 0.0011f)
            return preset.name;
    return "Custom";
}

bool CreativeSamplerAudioProcessor::setFactoryPreset(const juce::String& presetId) noexcept
{
    const auto choice = factoryChoiceForPreset(presetId.toStdString());
    if (choice < 0) return false;
    auto* parameter = dynamic_cast<juce::RangedAudioParameter*>(parameters.getParameter("fx_preset"));
    if (parameter == nullptr) return false;
    parameter->beginChangeGesture();
    parameter->setValueNotifyingHost(parameter->convertTo0to1(static_cast<float>(choice)));
    parameter->endChangeGesture();
    return true;
}

bool CreativeSamplerAudioProcessor::setFactoryMacroParameter(int slot, float normalizedValue) noexcept
{
    if (slot < 0 || slot >= 6 || !std::isfinite(normalizedValue)
        || normalizedValue < 0.0f || normalizedValue > 1.0f)
        return false;
    auto* parameter = parameters.getParameter("fx_macro_" + juce::String(slot + 1));
    if (parameter == nullptr)
        return false;
    parameter->beginChangeGesture();
    parameter->setValueNotifyingHost(normalizedValue);
    parameter->endChangeGesture();
    return true;
}

FxMacroDisplaySnapshot CreativeSamplerAudioProcessor::factoryMacroDisplaySnapshot() const
{
    std::lock_guard<std::mutex> fxControlLock(fxControlMutex);
    FxMacroDisplaySnapshot result;
    result.presetId = activeFactoryPresetId;
    result.revision = activeFactoryRevision;
    const auto requestedChoice = currentFactoryChoice(parameters, fxPresetParameter);
    result.pending = pendingFactoryChoice >= 0 || requestedChoice != lastAppliedFactoryChoice;
    result.error = factoryPresetError;
    if (const auto* preset = fx::findFactoryPreset(activeFactoryPresetId))
    {
        result.presetName = preset->name;
        result.macrosEnabled = preset->macrosEnabled;
        for (std::size_t i = 0; i < preset->macros.size(); ++i)
        {
            auto& target = result.macros[i];
            const auto& source = preset->macros[i];
            target.label = source.label;
            target.hint = source.hint;
            target.material = source.material;
            target.initialValue = source.initialValue;
            for (std::size_t targetIndex = 0;
                 targetIndex < std::min<std::size_t>(source.targets.size(), target.targets.size());
                 ++targetIndex)
            {
                const auto& mapping = source.targets[targetIndex];
                target.targets[targetIndex] = mapping.effectType + " · " + mapping.parameterId;
            }
            if (const auto* parameter = parameters.getRawParameterValue(
                    "fx_macro_" + juce::String(static_cast<int>(i + 1))))
                target.value = std::clamp(static_cast<double>(parameter->load(std::memory_order_relaxed)), 0.0, 1.0);
        }
    }
    else
        result.presetName = "Legacy Basic";
    return result;
}

bool CreativeSamplerAudioProcessor::activateFactoryPreset(int choiceIndex, std::string& error)
{
    error.clear();
    if (!fxRuntimePrepared)
    {
        error = "The FX runtime is not prepared by the host yet.";
        return false;
    }
    if (choiceIndex < 0 || choiceIndex > static_cast<int>(fx::factoryPresets().size()))
    {
        error = "The selected FX factory preset index is invalid.";
        return false;
    }
    fx::ChainState chain;
    bool resetMacroValues = false;
    std::string presetId = "legacy-basic-v0";
    if (choiceIndex == 0)
        chain = fx::migrateLegacyBasicFx(basicFxParameters().tone, basicFxParameters().drive,
                                         basicFxParameters().echo, basicFxParameters().blend);
    else
    {
        const auto* definition = &fx::factoryPresets()[static_cast<std::size_t>(choiceIndex - 1)];
        presetId = definition->id;
        chain = definition->chain;
        resetMacroValues = true;
    }
    queueFactoryChain(std::move(chain), std::move(presetId), choiceIndex,
                      resetMacroValues, error);
    return error.empty();
}

void CreativeSamplerAudioProcessor::queueFactoryChain(fx::ChainState chain,
    std::string presetId, int choiceIndex, bool resetMacroValues, std::string& error)
{
    error.clear();
    if (!fxRuntimePrepared)
    {
        error = "The FX runtime is not prepared by the host yet.";
        return;
    }
    if (factoryFxWorker.valid())
    {
        factoryFxWorker.wait();
        (void) factoryFxWorker.get();
    }
    const auto* definition = fx::findFactoryPreset(presetId);
    if (presetId != "legacy-basic-v0" && definition == nullptr)
    {
        error = "Unknown factory preset ID.";
        return;
    }
    const auto latest = std::max(activeFactoryRevision, fxChainRuntime.latestPublishedRevision());
    if (latest == std::numeric_limits<std::uint64_t>::max())
    {
        error = "FX factory revision counter is exhausted.";
        return;
    }
    const auto revision = latest + 1;
    const auto sampleRate = fxPreparedSampleRate;
    const auto channels = fxPreparedChannels;
    const auto maximumBlock = fxPreparedMaximumBlock;
    pendingFactoryChoice = choiceIndex;
    try
    {
        factoryFxWorker = std::async(std::launch::async,
            [preparedChain = std::move(chain), preparedPresetId = std::move(presetId), choiceIndex,
             revision, sampleRate, channels, maximumBlock, resetMacroValues, definition]() mutable
            {
                FactoryFxCompletion completion;
                completion.choiceIndex = choiceIndex;
                completion.revision = revision;
                completion.resetMacroValues = resetMacroValues;
                completion.chain = std::move(preparedChain);
                completion.presetId = std::move(preparedPresetId);
                completion.snapshot = fx::dsp::FxChainRuntime::prepareSnapshot(
                    completion.chain, sampleRate, channels, maximumBlock, revision,
                    completion.error, definition);
                return completion;
            });
    }
    catch (const std::exception& exception)
    {
        pendingFactoryChoice = -1;
        error = exception.what();
    }
}

void CreativeSamplerAudioProcessor::pollFactoryPreset()
{
    if (!fxRuntimePrepared) return;
    if (factoryFxWorker.valid()
        && factoryFxWorker.wait_for(std::chrono::seconds(0)) == std::future_status::ready)
    {
        std::lock_guard<std::mutex> fxControlLock(fxControlMutex);
        auto completion = factoryFxWorker.get();
        pendingFactoryChoice = -1;
        const auto requested = currentFactoryChoice(parameters, fxPresetParameter);
        if (completion.choiceIndex == requested && completion.snapshot != nullptr)
        {
            std::array<float, 6> previousMacroValues {};
            if (completion.resetMacroValues)
                if (const auto* definition = fx::findFactoryPreset(completion.presetId))
                    for (std::size_t slot = 0; slot < definition->macros.size(); ++slot)
                        if (auto* parameter = dynamic_cast<juce::RangedAudioParameter*>(parameters.getParameter(
                                "fx_macro_" + juce::String(static_cast<int>(slot + 1)))))
                        {
                            previousMacroValues[slot] = fxMacroParameterValues[slot] != nullptr
                                ? fxMacroParameterValues[slot]->load(std::memory_order_relaxed) : 0.0f;
                            parameter->setValueNotifyingHost(parameter->convertTo0to1(
                                static_cast<float>(definition->macros[slot].initialValue)));
                        }
            if (fxChainRuntime.publish(std::move(completion.snapshot)))
            {
                activeFactoryChain = std::move(completion.chain);
                activeFactoryPresetId = std::move(completion.presetId);
                activeFactoryRevision = completion.revision;
                lastAppliedFactoryChoice = completion.choiceIndex;
                factoryPresetError.clear();
            }
            else
            {
                factoryPresetError = "Prepared factory snapshot could not be published.";
                if (completion.resetMacroValues)
                    for (std::size_t slot = 0; slot < previousMacroValues.size(); ++slot)
                        if (auto* parameter = dynamic_cast<juce::RangedAudioParameter*>(parameters.getParameter(
                                "fx_macro_" + juce::String(static_cast<int>(slot + 1)))))
                            parameter->setValueNotifyingHost(parameter->convertTo0to1(previousMacroValues[slot]));
                if (auto* parameter = dynamic_cast<juce::RangedAudioParameter*>(parameters.getParameter("fx_preset")))
                    parameter->setValueNotifyingHost(parameter->convertTo0to1(
                        static_cast<float>(lastAppliedFactoryChoice)));
            }
        }
        else if (completion.choiceIndex == requested)
        {
            factoryPresetError = completion.error.empty()
                ? "Factory snapshot preparation failed." : std::move(completion.error);
            if (auto* parameter = dynamic_cast<juce::RangedAudioParameter*>(parameters.getParameter("fx_preset")))
                parameter->setValueNotifyingHost(parameter->convertTo0to1(
                    static_cast<float>(lastAppliedFactoryChoice)));
        }
    }
    const auto requestedChoice = currentFactoryChoice(parameters, fxPresetParameter);
    if (factoryFxWorker.valid() || requestedChoice == lastAppliedFactoryChoice
        || requestedChoice == pendingFactoryChoice)
        return;
    std::lock_guard<std::mutex> fxControlLock(fxControlMutex);
    std::string error;
    if (!activateFactoryPreset(requestedChoice, error))
    {
        factoryPresetError = std::move(error);
        if (auto* parameter = dynamic_cast<juce::RangedAudioParameter*>(parameters.getParameter("fx_preset")))
            parameter->setValueNotifyingHost(parameter->convertTo0to1(
                static_cast<float>(lastAppliedFactoryChoice)));
    }
}

void CreativeSamplerAudioProcessor::handleImportResult(AudioImportResult result)
{
    if (!result.succeeded())
    {
        const auto wasRestoring = pendingPluginRestore.has_value();
        pendingPluginRestore.reset();
        currentImportStatusKind = ImportStatus::failed;
        currentImportStatus = wasRestoring ? "Could not restore saved sample: " : "";
        currentImportStatus += result.error.isEmpty() ? "Audio import failed." : result.error;
        currentAutoSliceStatus = AutoSliceStatus::failed;
        currentAutoSliceMessage = "Import failed: " + currentImportStatus;
        return;
    }

    SampleHandle sample;
    try
    {
        sample = SampleHandle(std::move(result.sample));
    }
    catch (const std::bad_alloc&)
    {
        currentImportStatusKind = ImportStatus::failed;
        currentImportStatus = "Not enough memory to share the imported Sample.";
        currentAutoSliceStatus = AutoSliceStatus::failed;
        currentAutoSliceMessage = currentImportStatus;
        return;
    }

    const auto sampleId = AnalysisCoordinator::createSampleId();
    WorkspaceSliceState stagedWorkspaces;
    try
    {
        stagedWorkspaces = workspaceSlices;
    }
    catch (const std::bad_alloc&)
    {
        currentImportStatusKind = ImportStatus::failed;
        currentImportStatus = "Not enough memory to stage the new sample workspaces.";
        currentAutoSliceStatus = AutoSliceStatus::failed;
        currentAutoSliceMessage = currentImportStatus;
        pendingPluginRestore.reset();
        return;
    }
    if (!stagedWorkspaces.bindSample(sampleId, sample->metadata().sampleCount))
    {
        currentImportStatusKind = ImportStatus::failed;
        currentImportStatus = "Could not initialize independent Basic and Advanced slice plans.";
        currentAutoSliceStatus = AutoSliceStatus::failed;
        currentAutoSliceMessage = currentImportStatus;
        pendingPluginRestore.reset();
        return;
    }
    if (pendingPluginRestore.has_value())
    {
        const auto& pending = *pendingPluginRestore;
        if (pending.sampleFrames != sample->metadata().sampleCount
            || std::abs(pending.sampleRate - sample->metadata().sampleRate) > 1.0e-6
            || pending.sampleChannels != sample->metadata().channelCount
            || !stagedWorkspaces.basic().restoreSerializedState(sampleId, pending.sampleFrames,
                                                                 pending.basicSlices)
            || !stagedWorkspaces.advanced().restoreSerializedState(sampleId, pending.sampleFrames,
                                                                    pending.advancedSlices))
        {
            currentImportStatusKind = ImportStatus::failed;
            currentImportStatus = "The saved slice plans could not be restored; the previous sample was kept.";
            currentAutoSliceStatus = AutoSliceStatus::failed;
            currentAutoSliceMessage = currentImportStatus;
            pendingPluginRestore.reset();
            return;
        }
        stagedWorkspaces.setMode(pending.mode);
    }
    if (!playbackEngine.submitSharedSample(sample))
    {
        currentImportStatusKind = ImportStatus::failed;
        currentImportStatus = "Not enough memory to prepare the Sample for playback.";
        currentAutoSliceStatus = AutoSliceStatus::failed;
        currentAutoSliceMessage = currentImportStatus;
        pendingPluginRestore.reset();
        return;
    }

    sampleMetadata = sample->metadata();
    waveform = std::move(result.waveform);
    currentSample = sample;
    workspaceSlices = std::move(stagedWorkspaces);
    ++autoSliceSourceRevision;
    currentSampleIdentity = sampleId;
    autoSliceRequestedGeneration = 0;
    currentAutoSliceStatus = AutoSliceStatus::waitingForAnalysis;
    currentAutoSliceMessage = "Waiting for sample analysis before slicing.";
    slicePlaybackEngine.setCurrentSampleId(sampleId);
    publishedSliceRevision = std::numeric_limits<std::uint64_t>::max();
    hasPublishedBasicEnvelope = false;
    publishSliceSnapshotIfNeeded();
    analysisCoordinator.setCurrentSample(sampleId);
    try
    {
        std::vector<std::shared_ptr<const Analyzer>> analyzers;
        analyzers.reserve(3);
        analyzers.push_back(bpmAnalyzer);
        analyzers.push_back(keyAnalyzer);
        analyzers.push_back(transientAnalyzer);
        (void) analysisCoordinator.requestAnalysis(sampleId, std::move(sample), std::move(analyzers));
    }
    catch (const std::bad_alloc&)
    {
        currentAutoSliceStatus = AutoSliceStatus::failed;
        currentAutoSliceMessage = "Sample analysis could not be scheduled; the whole sample remains playable.";
    }
    currentImportStatusKind = ImportStatus::ready;
    currentImportStatus = "Ready";
    const auto analysisStamp = analysisCoordinator.latestStamp();
    if (analysisStamp.identity.sampleId == sampleId && analysisStamp.status == AnalysisStatus::notAnalyzed)
    {
        currentAutoSliceStatus = AutoSliceStatus::failed;
        currentAutoSliceMessage = "Analysis could not be started; the whole sample remains playable.";
    }
    if (pendingPluginRestore.has_value())
        finishPendingPluginRestore();
}

void CreativeSamplerAudioProcessor::finishPendingPluginRestore()
{
    if (!pendingPluginRestore.has_value() || currentSample == nullptr)
        return;
    auto pending = std::move(*pendingPluginRestore);
    pendingPluginRestore.reset();
    parameters.replaceState(pending.parameterState);
    activeSliceFxConfig = std::move(pending.sliceChain);
    ++activeSliceFxRevision;
    workspaceSlices.setMode(pending.mode);
    currentAutoSliceStatus = AutoSliceStatus::ready;
    currentAutoSliceMessage = "Saved sample and independent slice plans restored; analysis refreshed.";
    publishedSliceRevision = std::numeric_limits<std::uint64_t>::max();
    publishSliceSnapshotIfNeeded();
    {
        std::lock_guard<std::mutex> fxControlLock(fxControlMutex);
        if (fxRuntimePrepared)
        {
            std::string restoreError;
            queueFactoryChain(std::move(pending.factoryChain), std::move(pending.factoryPresetId),
                              pending.factoryChoice, false, restoreError);
            if (!restoreError.empty())
                factoryPresetError = std::move(restoreError);
        }
        else
        {
            activeFactoryPresetId = std::move(pending.factoryPresetId);
            activeFactoryChain = std::move(pending.factoryChain);
            lastAppliedFactoryChoice = pending.factoryChoice;
        }
    }
}

void CreativeSamplerAudioProcessor::timerCallback()
{
    playbackEngine.reclaimRetired();
    slicePlaybackEngine.reclaimRetired();
    fxChainRuntime.reclaimRetired();
    if (fxRuntimePrepared)
    {
        pollFactoryPreset();
        const auto runtimeLatency = fxChainRuntime.latencySamples();
        if (runtimeLatency != publishedFxLatency)
        {
            setLatencySamples(runtimeLatency);
            publishedFxLatency = runtimeLatency;
        }
    }
    pollAutoSlice();
    if (currentSample != nullptr && currentImportStatusKind == ImportStatus::ready
        && currentAutoSliceStatus == AutoSliceStatus::waitingForAnalysis)
    {
        const auto stamp = analysisCoordinator.latestStamp();
        if (stamp.identity.sampleId == workspaceSlices.basic().sampleId())
        {
            if (stamp.status == AnalysisStatus::completed
                && autoSliceRequestedGeneration != stamp.identity.generation)
            {
                autoSliceRequestedGeneration = stamp.identity.generation;
                currentAutoSliceStatus = AutoSliceStatus::planning;
                currentAutoSliceMessage = "Building playable slices…";
                if (!requestConditionalAutoSlice())
                {
                    currentAutoSliceStatus = AutoSliceStatus::failed;
                    currentAutoSliceMessage = "Analysis completed, but slice planning could not be scheduled.";
                }
            }
            else if (stamp.status == AnalysisStatus::failed || stamp.status == AnalysisStatus::cancelled)
            {
                currentAutoSliceStatus = AutoSliceStatus::failed;
                const auto result = analysisCoordinator.latestResult();
                currentAutoSliceMessage = result.error.isNotEmpty()
                    ? "Analysis failed: " + result.error + ". The whole sample remains playable."
                    : "Analysis did not complete; the whole sample remains playable.";
            }
        }
    }
    publishSliceSnapshotIfNeeded();
}

void CreativeSamplerAudioProcessor::publishSliceSnapshotIfNeeded()
{
    const auto& activeSlices = workspaceSlices.active();
    const auto envelope = basicEnvelopeParameters();
    const auto basicEnvelopeChanged = workspaceSlices.mode() == WorkspaceMode::basic
        && (!hasPublishedBasicEnvelope || !(envelope == lastPublishedBasicEnvelope));
    if (currentSample == nullptr || activeSlices.sampleId() == 0
        || activeSlices.sampleId() != currentSampleIdentity
        || (publishedWorkspaceMode == workspaceSlices.mode()
            && publishedSliceRevision == activeSlices.revision() && !basicEnvelopeChanged))
        return;

    auto snapshot = SlicePlaybackSnapshot::create(currentSample, activeSlices.sampleId(), activeSlices,
        activeSliceFxConfig.nodes.empty() ? nullptr : &activeSliceFxConfig, fxPreparedSampleRate,
        nullptr, activeSliceFxRevision, workspaceSlices.mode() == WorkspaceMode::basic
            ? SlicePlaybackSnapshot::RevisionDomain::basic
            : SlicePlaybackSnapshot::RevisionDomain::advanced,
        workspaceSlices.mode() == WorkspaceMode::basic
            ? std::optional<ADSRParameters>(envelope) : std::nullopt);
    if (snapshot == nullptr)
    {
        currentImportStatusKind = ImportStatus::failed;
        currentImportStatus = "Could not prepare the slice map for playback.";
        currentAutoSliceStatus = AutoSliceStatus::failed;
        currentAutoSliceMessage = currentImportStatus;
        return;
    }
    if (!slicePlaybackEngine.publishSnapshot(std::move(snapshot)))
    {
        currentImportStatusKind = ImportStatus::failed;
        currentImportStatus = "Could not publish the slice map for playback.";
        currentAutoSliceStatus = AutoSliceStatus::failed;
        currentAutoSliceMessage = currentImportStatus;
        return;
    }
    publishedSliceRevision = activeSlices.revision();
    publishedWorkspaceMode = workspaceSlices.mode();
    if (workspaceSlices.mode() == WorkspaceMode::basic)
    {
        lastPublishedBasicEnvelope = envelope;
        hasPublishedBasicEnvelope = true;
    }
}

ADSRParameters CreativeSamplerAudioProcessor::basicEnvelopeParameters() const noexcept
{
    const auto read = [this](const char* id, float fallback)
    {
        const auto* value = parameters.getRawParameterValue(id);
        return value != nullptr ? value->load(std::memory_order_relaxed) : fallback;
    };
    return { read("basic_env_attack", 0.0f), read("basic_env_decay", 0.0f),
             read("basic_env_sustain", 1.0f), read("basic_env_release", 0.0f) };
}

bool CreativeSamplerAudioProcessor::setBasicEnvelopeParameter(const juce::String& parameter,
                                                                float normalizedValue) noexcept
{
    if (!std::isfinite(normalizedValue) || normalizedValue < 0.0f || normalizedValue > 1.0f)
        return false;
    const auto id = "basic_env_" + parameter;
    auto* control = parameters.getParameter(id);
    if (control == nullptr)
        return false;
    control->beginChangeGesture();
    control->setValueNotifyingHost(normalizedValue);
    control->endChangeGesture();
    return true;
}

bool CreativeSamplerAudioProcessor::queueUiMidiNote(int note, int velocity, bool noteOn) noexcept
{
    return slicePlaybackEngine.queueUiNote(note, velocity, noteOn);
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new CreativeSamplerAudioProcessor();
}

auto_slicing::Source CreativeSamplerAudioProcessor::autoSliceSource(AnalysisIdentity identity) const noexcept
{
    if (!currentSample || identity.sampleId != workspaceSlices.basic().sampleId())
        return {};
    const auto& metadata = currentSample->metadata();
    return { identity.sampleId, autoSliceSourceRevision, identity.generation,
             metadata.sampleCount, metadata.sampleRate };
}

void CreativeSamplerAudioProcessor::cancelAutoSlice() noexcept
{
    autoSliceSession.invalidate();
    queuedAutoSlice.reset();
    if (autoSliceCancellation)
        autoSliceCancellation->cancel();
}

bool CreativeSamplerAudioProcessor::requestConditionalAutoSlice()
{
    if (!juce::MessageManager::existsAndIsCurrentThread() || currentImportStatusKind != ImportStatus::ready)
        return false;
    try
    {
        auto analysis = analysisCoordinator.latestResult();
        if (analysis.status != AnalysisStatus::completed)
            return false;
        const auto source = autoSliceSource(analysis.identity);
        auto& basicSlices = workspaceSlices.basic();
        const auto ticket = autoSliceSession.begin(source, basicSlices);
        if (!ticket)
            return false;
        if (autoSliceCancellation)
            autoSliceCancellation->cancel();
        auto_slicing::Config config;
        config.engineMinimumFrames = basicSlices.minimumSliceLength();
        queuedAutoSlice = AutoSliceJob { *ticket, currentSample, std::move(analysis), config };
        return true;
    }
    catch (const std::bad_alloc&)
    {
        return false;
    }
}

void CreativeSamplerAudioProcessor::pollAutoSlice()
{
    if (autoSliceWorker.valid())
    {
        if (autoSliceWorker.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
            return;
        try
        {
            auto done = autoSliceWorker.get();
            const auto stamp = analysisCoordinator.latestStamp();
            auto& basicSlices = workspaceSlices.basic();
            const auto completionIsForCurrentSample = done.ticket.source.sampleId == basicSlices.sampleId()
                && done.ticket.source.sampleRevision == autoSliceSourceRevision;
            if (!completionIsForCurrentSample)
            {
                // A previous import's worker may finish after a new sample has
                // already entered analysis. Do not overwrite that sample's UI
                // status with the old worker's stale/failure state.
            }
            else if (stamp.status != AnalysisStatus::completed
                || autoSliceSource(stamp.identity) != done.ticket.source
                || basicSlices.revision() != done.ticket.sliceRevision)
            {
                currentAutoSliceStatus = AutoSliceStatus::stale;
                currentAutoSliceMessage = "The sample or slice edits changed before planning; current slices were preserved.";
            }
            else if (!done.plan)
            {
                currentAutoSliceStatus = AutoSliceStatus::failed;
                currentAutoSliceMessage = "Slice planning returned no valid plan: "
                    + juce::String(done.reason.empty() ? "unknown planner failure" : done.reason)
                    + ". Existing slices were preserved.";
            }
            else if (!autoSliceSession.applyToModel(done.ticket, autoSliceSource(stamp.identity), *done.plan,
                currentSample, basicSlices,
                workspaceSlices.mode() == WorkspaceMode::basic ? &slicePlaybackEngine : nullptr,
                activeSliceFxConfig.nodes.empty() ? nullptr : &activeSliceFxConfig,
                fxPreparedSampleRate, activeSliceFxRevision,
                SlicePlaybackSnapshot::RevisionDomain::basic,
                basicEnvelopeParameters()))
            {
                currentAutoSliceStatus = AutoSliceStatus::failed;
                currentAutoSliceMessage = "The slice plan could not be applied safely; current slices were preserved.";
            }
            else
            {
                if (workspaceSlices.mode() == WorkspaceMode::basic)
                    publishedSliceRevision = basicSlices.revision();
                if (done.plan->sliceCount() > 1)
                {
                    currentAutoSliceStatus = AutoSliceStatus::ready;
                    currentAutoSliceMessage = "Ready to play · "
                        + juce::String(static_cast<int>(done.plan->sliceCount())) + " slices.";
                }
                else
                {
                    currentAutoSliceStatus = AutoSliceStatus::fallback;
                    currentAutoSliceMessage = done.reason.empty()
                        ? "No useful split was found; the whole sample remains one playable slice."
                        : "No useful split was found (" + juce::String(done.reason)
                            + "); the whole sample remains one playable slice.";
                }
            }
        }
        catch (const std::exception&)
        {
            currentAutoSliceStatus = AutoSliceStatus::failed;
            currentAutoSliceMessage = "Slice planning failed; current slices were preserved.";
        }
        autoSliceCancellation.reset();
    }
    if (!queuedAutoSlice)
        return;
    auto job = std::move(*queuedAutoSlice);
    queuedAutoSlice.reset();
    const auto stamp = analysisCoordinator.latestStamp();
    if (workspaceSlices.basic().revision() != job.ticket.sliceRevision || stamp.status != AnalysisStatus::completed
        || autoSliceSource(stamp.identity) != job.ticket.source)
    {
        currentAutoSliceStatus = AutoSliceStatus::stale;
        currentAutoSliceMessage = "The sample or slice edits changed before planning; current slices were preserved.";
        return;
    }
    try
    {
        autoSliceCancellation = std::make_shared<AnalysisCancellationToken>();
        autoSliceWorker = std::async(std::launch::async,
            [work = std::move(job), token = autoSliceCancellation]
            {
                try
                {
                    auto result = auto_slicing::conservative::makeNativePlan(
                        work.ticket.source, *work.sample, work.analysis, work.config, false, token.get());
                    auto reason = std::string(result.selection.reason);
                    if (reason.empty() && result.selection.error)
                        reason = std::string(result.selection.error->message);
                    return AutoSliceCompletion { work.ticket, std::move(result.selection.chosen),
                                                 std::move(reason) };
                }
                catch (const std::exception& error)
                {
                    return AutoSliceCompletion { work.ticket, std::nullopt, error.what() };
                }
                catch (...)
                {
                    return AutoSliceCompletion { work.ticket, std::nullopt, "unknown planner exception" };
                }
            });
    }
    catch (const std::exception&)
    {
        autoSliceCancellation.reset();
        currentAutoSliceStatus = AutoSliceStatus::failed;
        currentAutoSliceMessage = "Slice planning could not start; the whole sample remains playable.";
    }
}
