#include "PluginProcessor.h"
#include "PluginEditor.h"
#include "../auto_slicing/NativeConservative.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <new>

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
    importService.shutdown();
    analysisCoordinator.shutdown();
    playbackEngine.reclaimRetired();
    slicePlaybackEngine.reclaimRetired();
    currentSample.reset();
}

void CreativeSamplerAudioProcessor::prepareToPlay(double sampleRate, int)
{
    playbackEngine.prepare(sampleRate);
    slicePlaybackEngine.prepare(sampleRate);
    basicFxProcessor.prepare(sampleRate, getTotalNumOutputChannels());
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
    basicFxProcessor.process(buffer, basicFxParameters());
    midiMessages.clear();
}

juce::AudioProcessorEditor* CreativeSamplerAudioProcessor::createEditor()
{
    return new CreativeSamplerAudioProcessorEditor(*this);
}

void CreativeSamplerAudioProcessor::getStateInformation(juce::MemoryBlock& destinationData)
{
    if (const auto state = parameters.copyState(); auto xml = state.createXml())
        copyXmlToBinary(*xml, destinationData);
}

void CreativeSamplerAudioProcessor::setStateInformation(const void* data, int sizeInBytes)
{
    if (auto xml = getXmlFromBinary(data, sizeInBytes))
        if (xml->hasTagName(parameters.state.getType()))
            parameters.replaceState(juce::ValueTree::fromXml(*xml));
}

juce::AudioProcessorValueTreeState::ParameterLayout
CreativeSamplerAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;
    layout.add(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID { "volume", 1 }, "Volume",
        juce::NormalisableRange<float> { 0.0f, 1.0f, 0.001f }, 0.8f));
    layout.add(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID { "fx_tone", 1 },
        "FX Tone", juce::NormalisableRange<float> { 0.0f, 1.0f, 0.001f }, 1.0f));
    layout.add(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID { "fx_drive", 1 },
        "FX Drive", juce::NormalisableRange<float> { 0.0f, 1.0f, 0.001f }, 0.0f));
    layout.add(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID { "fx_echo", 1 },
        "FX Echo", juce::NormalisableRange<float> { 0.0f, 1.0f, 0.001f }, 0.0f));
    layout.add(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID { "fx_blend", 1 },
        "FX Blend", juce::NormalisableRange<float> { 0.0f, 1.0f, 0.001f }, 0.0f));
    return layout;
}

void CreativeSamplerAudioProcessor::importFile(const juce::File& file)
{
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

void CreativeSamplerAudioProcessor::handleImportResult(AudioImportResult result)
{
    if (!result.succeeded())
    {
        currentImportStatusKind = ImportStatus::failed;
        currentImportStatus = result.error.isEmpty() ? "Audio import failed." : result.error;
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

    if (!playbackEngine.submitSharedSample(sample))
    {
        currentImportStatusKind = ImportStatus::failed;
        currentImportStatus = "Not enough memory to prepare the Sample for playback.";
        currentAutoSliceStatus = AutoSliceStatus::failed;
        currentAutoSliceMessage = currentImportStatus;
        return;
    }

    sampleMetadata = sample->metadata();
    waveform = std::move(result.waveform);
    currentSample = sample;
    ++autoSliceSourceRevision;
    const auto sampleId = AnalysisCoordinator::createSampleId();
    autoSliceRequestedGeneration = 0;
    currentAutoSliceStatus = AutoSliceStatus::waitingForAnalysis;
    currentAutoSliceMessage = "Waiting for sample analysis before slicing.";
    (void) sliceEngine.setSample(sampleId, sample->metadata().sampleCount);
    slicePlaybackEngine.setCurrentSampleId(sampleId);
    publishedSliceRevision = std::numeric_limits<std::uint64_t>::max();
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
}

void CreativeSamplerAudioProcessor::timerCallback()
{
    playbackEngine.reclaimRetired();
    slicePlaybackEngine.reclaimRetired();
    pollAutoSlice();
    if (currentSample != nullptr && currentImportStatusKind == ImportStatus::ready
        && currentAutoSliceStatus == AutoSliceStatus::waitingForAnalysis)
    {
        const auto stamp = analysisCoordinator.latestStamp();
        if (stamp.identity.sampleId == sliceEngine.sampleId())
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
    if (currentSample == nullptr || sliceEngine.sampleId() == 0
        || publishedSliceRevision == sliceEngine.revision())
        return;

    auto snapshot = SlicePlaybackSnapshot::create(currentSample, sliceEngine.sampleId(), sliceEngine);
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
    publishedSliceRevision = sliceEngine.revision();
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new CreativeSamplerAudioProcessor();
}

auto_slicing::Source CreativeSamplerAudioProcessor::autoSliceSource(AnalysisIdentity identity) const noexcept
{
    if (!currentSample || identity.sampleId != sliceEngine.sampleId())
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
        const auto ticket = autoSliceSession.begin(source, sliceEngine);
        if (!ticket)
            return false;
        if (autoSliceCancellation)
            autoSliceCancellation->cancel();
        auto_slicing::Config config;
        config.engineMinimumFrames = sliceEngine.minimumSliceLength();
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
            const auto completionIsForCurrentSample = done.ticket.source.sampleId == sliceEngine.sampleId()
                && done.ticket.source.sampleRevision == autoSliceSourceRevision;
            if (!completionIsForCurrentSample)
            {
                // A previous import's worker may finish after a new sample has
                // already entered analysis. Do not overwrite that sample's UI
                // status with the old worker's stale/failure state.
            }
            else if (stamp.status != AnalysisStatus::completed
                || autoSliceSource(stamp.identity) != done.ticket.source
                || sliceEngine.revision() != done.ticket.sliceRevision)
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
            else if (!autoSliceSession.apply(done.ticket, autoSliceSource(stamp.identity), *done.plan,
                                             currentSample, sliceEngine, slicePlaybackEngine))
            {
                currentAutoSliceStatus = AutoSliceStatus::failed;
                currentAutoSliceMessage = "The slice plan could not be applied safely; current slices were preserved.";
            }
            else
            {
                publishedSliceRevision = sliceEngine.revision();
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
    if (sliceEngine.revision() != job.ticket.sliceRevision || stamp.status != AnalysisStatus::completed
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
