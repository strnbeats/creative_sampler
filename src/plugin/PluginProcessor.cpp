#include "PluginProcessor.h"
#include "PluginEditor.h"
#include "../auto_slicing/NativeConservative.h"
#include <chrono>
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
    return layout;
}

void CreativeSamplerAudioProcessor::importFile(const juce::File& file)
{
    cancelAutoSlice();
    currentImportStatusKind = ImportStatus::loading;
    currentImportStatus = "Loading " + file.getFileName() + "…";
    importService.loadAsync(file);
}

float CreativeSamplerAudioProcessor::volumeValue() const noexcept
{
    return volumeParameter != nullptr ? volumeParameter->load(std::memory_order_relaxed) : 0.8f;
}

void CreativeSamplerAudioProcessor::handleImportResult(AudioImportResult result)
{
    if (!result.succeeded())
    {
        currentImportStatusKind = ImportStatus::failed;
        currentImportStatus = result.error.isEmpty() ? "Audio import failed." : result.error;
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
        return;
    }

    if (!playbackEngine.submitSharedSample(sample))
    {
        currentImportStatusKind = ImportStatus::failed;
        currentImportStatus = "Not enough memory to prepare the Sample for playback.";
        return;
    }

    sampleMetadata = sample->metadata();
    waveform = std::move(result.waveform);
    currentSample = sample;
    ++autoSliceSourceRevision;
    const auto sampleId = AnalysisCoordinator::createSampleId();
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
        // Playback remains available even if the background analysis request cannot be allocated.
    }
    currentImportStatusKind = ImportStatus::ready;
    currentImportStatus = "Ready";
}

void CreativeSamplerAudioProcessor::timerCallback()
{
    playbackEngine.reclaimRetired();
    slicePlaybackEngine.reclaimRetired();
    pollAutoSlice();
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
        return;
    }
    if (!slicePlaybackEngine.publishSnapshot(std::move(snapshot)))
    {
        currentImportStatusKind = ImportStatus::failed;
        currentImportStatus = "Could not publish the slice map for playback.";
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
            if (done.plan && stamp.status == AnalysisStatus::completed
                && autoSliceSession.apply(done.ticket, autoSliceSource(stamp.identity), *done.plan,
                                          currentSample, sliceEngine, slicePlaybackEngine))
                publishedSliceRevision = sliceEngine.revision();
        }
        catch (const std::exception&)
        {
            // Failure leaves all existing slices and playback intact.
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
        return;
    try
    {
        autoSliceCancellation = std::make_shared<AnalysisCancellationToken>();
        autoSliceWorker = std::async(std::launch::async,
            [work = std::move(job), token = autoSliceCancellation]
            {
                auto result = auto_slicing::conservative::makeNativePlan(
                    work.ticket.source, *work.sample, work.analysis, work.config, false, token.get());
                return AutoSliceCompletion { work.ticket, std::move(result.selection.chosen) };
            });
    }
    catch (const std::exception&)
    {
        autoSliceCancellation.reset();
    }
}
