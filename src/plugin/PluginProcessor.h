#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include "../analysis/AnalysisCoordinator.h"
#include "../analysis/BPMAnalyzer.h"
#include "../analysis/KeyAnalyzer.h"
#include "../analysis/TransientAnalyzer.h"
#include "../import/AudioImportService.h"
#include "../playback/SamplePlaybackEngine.h"
#include "../playback/SlicePlaybackEngine.h"
#include "../slice/SliceEngine.h"
#include "../auto_slicing/AutoSliceSession.h"
#include "../dsp/BasicFxProcessor.h"
#include <future>
#include <optional>
#include <limits>
#include <string>

class CreativeSamplerAudioProcessor final : public juce::AudioProcessor, private juce::Timer
{
public:
    enum class ImportStatus { idle, loading, ready, failed };
    enum class AutoSliceStatus { idle, waitingForAnalysis, planning, ready, fallback, failed, stale };

    CreativeSamplerAudioProcessor();
    ~CreativeSamplerAudioProcessor() override;

    void prepareToPlay(double sampleRate, int samplesPerBlock) override;
    void releaseResources() override;
    bool isBusesLayoutSupported(const BusesLayout& layouts) const override;
    void processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midiMessages) override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return JucePlugin_Name; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 1.5; }

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram(int) override {}
    const juce::String getProgramName(int) override { return {}; }
    void changeProgramName(int, const juce::String&) override {}

    void getStateInformation(juce::MemoryBlock& destinationData) override;
    void setStateInformation(const void* data, int sizeInBytes) override;

    void importFile(const juce::File& file);
    // Explicit internal message-thread entry point. Import/UI do not call it.
    bool requestConditionalAutoSlice();
    void playSample() noexcept { playbackEngine.play(); }
    void stopSample() noexcept { playbackEngine.stop(); slicePlaybackEngine.stopVoices(); }
    juce::AudioProcessorValueTreeState& parameterState() noexcept { return parameters; }
    double playbackPositionSeconds() const noexcept { return playbackEngine.positionSeconds(); }
    bool isBaseSamplePlaying() const noexcept { return playbackEngine.isPlaying(); }
    bool isSamplePlaying() const noexcept
    {
        return playbackEngine.isPlaying() || slicePlaybackEngine.activeVoiceCount() != 0;
    }
    bool hasSample() const noexcept { return sampleMetadata.has_value(); }
    const std::optional<SampleMetadata>& currentSampleMetadata() const noexcept { return sampleMetadata; }
    std::shared_ptr<const WaveformData> currentWaveform() const noexcept { return waveform; }
    // Message-thread only. The audio callback never reads or mutates the editable model.
    SliceEngine& sliceEngineForUi() noexcept { return sliceEngine; }
    const SliceEngine& sliceEngineForUi() const noexcept { return sliceEngine; }
    AnalysisResult currentAnalysisResult() const { return analysisCoordinator.latestResult(); }
    AnalysisResultStamp currentAnalysisStamp() const { return analysisCoordinator.latestStamp(); }
    const juce::String& importStatus() const noexcept { return currentImportStatus; }
    ImportStatus importStatusKind() const noexcept { return currentImportStatusKind; }
    AutoSliceStatus autoSliceStatusKind() const noexcept { return currentAutoSliceStatus; }
    const juce::String& autoSliceStatus() const noexcept { return currentAutoSliceMessage; }
    float volumeValue() const noexcept;
    BasicFxParameters basicFxParameters() const noexcept;
    bool setBasicFxParameter(const juce::String& parameter, float normalizedValue) noexcept;
    bool applyBasicFxPreset(const juce::String& presetId) noexcept;
    juce::String basicFxPresetName() const;

private:
    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();
    void handleImportResult(AudioImportResult result);
    void publishSliceSnapshotIfNeeded();
    void timerCallback() override;
    void pollAutoSlice();
    void cancelAutoSlice() noexcept;
    auto_slicing::Source autoSliceSource(AnalysisIdentity identity) const noexcept;

    struct AutoSliceJob
    {
        auto_slicing::AutoSliceSession::Ticket ticket;
        SampleHandle sample;
        AnalysisResult analysis;
        auto_slicing::Config config;
    };
    struct AutoSliceCompletion
    {
        auto_slicing::AutoSliceSession::Ticket ticket;
        std::optional<auto_slicing::Plan> plan;
        std::string reason;
    };
    auto_slicing::AutoSliceSession autoSliceSession;
    std::uint64_t autoSliceSourceRevision = 0;
    std::uint64_t autoSliceRequestedGeneration = 0;
    std::optional<AutoSliceJob> queuedAutoSlice;
    std::shared_ptr<AnalysisCancellationToken> autoSliceCancellation;
    std::future<AutoSliceCompletion> autoSliceWorker;

    juce::AudioProcessorValueTreeState parameters;
    std::atomic<float>* volumeParameter = nullptr;
    std::array<std::atomic<float>*, 4> basicFxParameterValues {};
    BasicFxProcessor basicFxProcessor;
    SamplePlaybackEngine playbackEngine;
    SlicePlaybackEngine slicePlaybackEngine;
    SliceEngine sliceEngine;
    std::uint64_t publishedSliceRevision = std::numeric_limits<std::uint64_t>::max();
    SampleHandle currentSample;
    AnalysisCoordinator analysisCoordinator;
    std::shared_ptr<const BPMAnalyzer> bpmAnalyzer;
    std::shared_ptr<const KeyAnalyzer> keyAnalyzer;
    std::shared_ptr<const TransientAnalyzer> transientAnalyzer;
    AudioImportService importService;
    std::optional<SampleMetadata> sampleMetadata;
    std::shared_ptr<const WaveformData> waveform;
    juce::String currentImportStatus { "Choose WAV or AIFF (CAF on macOS) to begin." };
    ImportStatus currentImportStatusKind = ImportStatus::idle;
    AutoSliceStatus currentAutoSliceStatus = AutoSliceStatus::idle;
    juce::String currentAutoSliceMessage { "No sample prepared." };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(CreativeSamplerAudioProcessor)
};
