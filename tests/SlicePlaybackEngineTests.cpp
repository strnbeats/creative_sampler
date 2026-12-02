#include "SlicePlaybackEngineTests.h"
#include "../src/ui/SliceParameterBinding.h"
#include "../src/playback/SlicePlaybackEngine.h"
#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_core/juce_core.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdlib>
#include <limits>
#include <thread>

namespace
{
SampleHandle makeSample(int frames, int channels = 1, float value = 0.25f,
                        double sampleRate = 48000.0)
{
    juce::AudioBuffer<float> audio(channels, frames);
    for (int channel = 0; channel < channels; ++channel)
        audio.clear(channel, 0, frames);
    for (int channel = 0; channel < channels; ++channel)
        for (int frame = 0; frame < frames; ++frame)
            audio.setSample(channel, frame, value * static_cast<float>(channel + 1));
    SampleMetadata metadata;
    metadata.fileName = "fixture.wav";
    metadata.sampleRate = sampleRate;
    metadata.channelCount = channels;
    metadata.sampleCount = frames;
    return std::make_shared<const SampleStorage>(std::move(audio), std::move(metadata));
}

bool writeDiagnosticWav(const juce::File& file, const juce::AudioBuffer<float>& audio,
                        double sampleRate, int frames)
{
    if (file.existsAsFile())
        return false;
    auto stream = file.createOutputStream();
    if (stream == nullptr)
        return false;
    std::unique_ptr<juce::OutputStream> output = std::move(stream);
    auto options = juce::AudioFormatWriterOptions().withSampleRate(sampleRate)
        .withNumChannels(audio.getNumChannels()).withBitsPerSample(24);
    auto writer = juce::WavAudioFormat().createWriterFor(output, options);
    return writer != nullptr && writer->writeFromAudioSampleBuffer(audio, 0, frames);
}

bool renderProductionCapture(const SampleHandle& sample, std::int64_t startFrame,
                             std::int64_t endFrame, int noteOffFrame,
                             const juce::File& destination, int retriggerFrame = -1)
{
    if (sample == nullptr || startFrame < 0 || endFrame <= startFrame
        || endFrame > sample->audio().getNumSamples())
        return false;

    constexpr std::uint64_t sampleId = 0xc071;
    constexpr int playbackNote = 60;
    constexpr int blockSize = 512;
    const auto totalFrames = static_cast<int>(endFrame - startFrame
        + static_cast<std::int64_t>(sample->metadata().sampleRate * 0.25));
    SliceEngine model;
    if (!model.setSample(sampleId, sample->metadata().sampleCount))
        return false;
    const auto selectedSliceId = model.createSlice(startFrame, endFrame);
    if (!selectedSliceId)
        return false;
    for (const auto& slice : model.slices())
    {
        const auto note = slice.id == *selectedSliceId ? playbackNote : 40;
        if (slice.midiNote != note && !model.setMidiNote(slice.id, note))
            return false;
    }

    auto snapshot = SlicePlaybackSnapshot::create(sample, sampleId, model);
    if (snapshot == nullptr)
        return false;
    SlicePlaybackEngine playback;
    playback.prepare(sample->metadata().sampleRate);
    playback.setCurrentSampleId(sampleId);
    if (!playback.publishSnapshot(std::move(snapshot)))
        return false;

    juce::AudioBuffer<float> rendered(sample->audio().getNumChannels(), totalFrames);
    rendered.clear();
    juce::AudioBuffer<float> block(sample->audio().getNumChannels(), blockSize);
    juce::MidiBuffer midi;
    auto renderedFrames = 0;
    auto noteStarted = false;
    while (renderedFrames < totalFrames)
    {
        const auto frames = std::min(blockSize, totalFrames - renderedFrames);
        block.clear();
        midi.clear();
        if (!noteStarted)
        {
            midi.addEvent(juce::MidiMessage::noteOn(1, playbackNote,
                static_cast<juce::uint8>(127)), 0);
            noteStarted = true;
        }
        if (noteOffFrame >= renderedFrames && noteOffFrame < renderedFrames + frames)
            midi.addEvent(juce::MidiMessage::noteOff(1, playbackNote), noteOffFrame - renderedFrames);
        if (retriggerFrame >= renderedFrames && retriggerFrame < renderedFrames + frames)
            midi.addEvent(juce::MidiMessage::noteOn(1, playbackNote,
                static_cast<juce::uint8>(127)), retriggerFrame - renderedFrames);
        playback.process(block, midi, false);
        for (int channel = 0; channel < block.getNumChannels(); ++channel)
            rendered.copyFrom(channel, renderedFrames, block, channel, 0, frames);
        renderedFrames += frames;
        if (playback.activeVoiceCount() == 0 && noteStarted
            && renderedFrames >= static_cast<int>(sample->metadata().sampleRate * 0.01))
            break;
    }
    return writeDiagnosticWav(destination, rendered, sample->metadata().sampleRate, renderedFrames);
}

SampleHandle loadDiagnosticSample(const juce::File& file)
{
    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> reader(formats.createReaderFor(file));
    if (reader == nullptr || reader->lengthInSamples <= 0
        || reader->lengthInSamples > std::numeric_limits<int>::max()
        || reader->numChannels < 1 || reader->numChannels > 2)
        return {};
    const auto frames = static_cast<int>(reader->lengthInSamples);
    juce::AudioBuffer<float> audio(static_cast<int>(reader->numChannels), frames);
    if (!reader->read(&audio, 0, frames, 0, true, true))
        return {};
    SampleMetadata metadata;
    metadata.fileName = file.getFileName();
    metadata.filePath = file.getFullPathName();
    metadata.sampleRate = reader->sampleRate;
    metadata.channelCount = static_cast<int>(reader->numChannels);
    metadata.bitDepth = static_cast<int>(reader->bitsPerSample);
    metadata.sampleCount = frames;
    return std::make_shared<const SampleStorage>(std::move(audio), std::move(metadata));
}

class SlicePlaybackEngineUnitTest final : public juce::UnitTest
{
public:
    SlicePlaybackEngineUnitTest() : UnitTest("Creative Sampler Slice Playback", "Slice Playback") {}

    void runTest() override
    {
        beginTest("Master gain and slice volume independently scale rendered voice RMS");
        {
            struct RenderResult { double rms; float sliceVolume; std::uint64_t snapshotRevision; };
            const auto render = [](float masterVolume, float sliceVolume)
            {
                constexpr std::uint64_t sampleId = 899;
                constexpr int frames = 8192;
                SliceEngine model;
                model.setSample(sampleId, frames);
                const auto sliceId = model.slices().front().id;
                auto parameters = model.find(sliceId)->parameters;
                parameters.volume = sliceVolume;
                parameters.envelope = { 0.0f, 0.0f, 1.0f, 0.01f };
                model.setParameters(sliceId, parameters);
                auto snapshot = SlicePlaybackSnapshot::create(makeSample(frames, 1, 0.25f), sampleId, model);
                const auto revision = snapshot->revision();
                SlicePlaybackEngine playback;
                playback.setVolume(masterVolume);
                playback.prepare(48000.0);
                playback.setCurrentSampleId(sampleId);
                playback.publishSnapshot(std::move(snapshot));
                juce::AudioBuffer<float> output(2, frames);
                juce::MidiBuffer midi;
                midi.addEvent(juce::MidiMessage::noteOn(1, 60, 1.0f), 0);
                playback.process(output, midi, false);
                double energy = 0.0;
                constexpr int first = 1024;
                constexpr int last = 4096;
                for (int frame = first; frame < last; ++frame)
                {
                    const auto sample = static_cast<double>(output.getSample(0, frame));
                    energy += sample * sample;
                }
                const auto rms = std::sqrt(energy / static_cast<double>(last - first));
                return RenderResult { rms, model.find(sliceId)->parameters.volume, revision };
            };

            const auto baseline = render(0.8f, 0.5f);
            const auto masterChanged = render(0.4f, 0.5f);
            const auto sliceChanged = render(0.8f, 0.25f);
            expect(baseline.rms > 0.0);
            expectWithinAbsoluteError(masterChanged.rms / baseline.rms, 0.5, 0.015);
            expectWithinAbsoluteError(sliceChanged.rms / baseline.rms, 0.5, 0.015);
            expectWithinAbsoluteError(baseline.sliceVolume, 0.5f, 1.0e-6f);
            expectWithinAbsoluteError(masterChanged.sliceVolume, 0.5f, 1.0e-6f);
            expectWithinAbsoluteError(sliceChanged.sliceVolume, 0.25f, 1.0e-6f);
            expect(baseline.snapshotRevision != 0 && masterChanged.snapshotRevision != 0
                   && sliceChanged.snapshotRevision != 0);
        }

        beginTest("Panel edits preserve other fields and only new notes adopt the published pan");
        {
            SliceEngine model;
            expect(model.setSample(801, 8192));
            const auto id = model.slices().front().id;
            expect(editSliceField(model, 801, id, SliceField::attack, 0));
            expect(editSliceField(model, 801, id, SliceField::pan, -1));
            const auto sample = makeSample(8192);
            SlicePlaybackEngine engine;
            engine.prepare(48000);
            engine.setCurrentSampleId(801);
            expect(engine.publishSnapshot(SlicePlaybackSnapshot::create(sample, 801, model)));
            juce::AudioBuffer<float> output(2, 64);
            juce::MidiBuffer midi;
            midi.addEvent(juce::MidiMessage::noteOn(1, 60, 1.0f), 0);
            output.clear();
            engine.process(output, midi, false);
            expect(output.getSample(0, 63) > 0.24f);
            expect(editSliceField(model, 801, id, SliceField::pan, 1));
            expect(!editSliceField(model, 802, id, SliceField::volume, 0));
            expectWithinAbsoluteError(model.find(id)->parameters.envelope.attackSeconds, 0.0f, 1.e-6f);
            expect(engine.publishSnapshot(SlicePlaybackSnapshot::create(sample, 801, model)));
            output.clear();
            engine.process(output, midi, false);
            expectWithinAbsoluteError(output.getSample(0, 63), 0.125f, 0.001f);
            expectWithinAbsoluteError(output.getSample(1, 63), 0.125f, 0.001f);
        }

        beginTest("Snapshot pins the immutable sample, maps notes, and rejects stale identity");
        {
            auto sample = makeSample(1024);
            SliceEngine editable;
            expect(editable.setSample(501, 1024));
            const auto firstId = editable.slices().front().id;
            expect(editable.setMidiNote(firstId, 64));
            auto parameters = SliceParameters {};
            parameters.volume = 1.75f;
            parameters.pan = -0.4f;
            parameters.pitchSemitones = 12.0f;
            parameters.envelope = { 0.02f, 0.3f, 0.7f, 0.5f };
            expect(editable.setParameters(firstId, parameters));
            auto snapshot = SlicePlaybackSnapshot::create(sample, 501, editable);
            expect(snapshot != nullptr);
            if (snapshot != nullptr)
            {
                expect(snapshot->sampleHandle().get() == sample.get());
                expect(snapshot->regionsForNote(64).size() == 1);
                expect(snapshot->regionsForNote(60).empty());
                expect(snapshot->regions().front().parameters == parameters);
                const auto snapshotRevision = snapshot->revision();
                expect(!SlicePlaybackSnapshot::create(sample, 500, editable));
                expect(editable.setMidiNote(firstId, 65));
                auto changedParameters = parameters;
                changedParameters.pan = 0.8f;
                expect(editable.setParameters(firstId, changedParameters));
                expect(snapshot->revision() == snapshotRevision);
                expect(snapshot->regionsForNote(64).size() == 1);
                expect(snapshot->regionsForNote(65).empty());
                expect(snapshot->regions().front().parameters == parameters);
            }
        }

        beginTest("Voice reads only its half-open range and handles mono and stereo");
        {
            auto monoSample = makeSample(512, 1, 0.3f);
            SliceEngine monoModel;
            expect(monoModel.setSample(511, 512));
            auto monoParameters = SliceParameters {};
            monoParameters.envelope = { 0.0f, 0.0f, 1.0f, 0.01f };
            expect(monoModel.setParameters(monoModel.slices().front().id, monoParameters));
            auto monoSnapshot = SlicePlaybackSnapshot::create(monoSample, 511, monoModel);
            expect(monoSnapshot != nullptr);
            if (monoSnapshot != nullptr)
            {
                SliceVoice monoVoice;
                expect(monoVoice.start(monoSnapshot.get(), 0, 60, 127, 48000.0, 0));
                float left = 0.0f;
                float right = 0.0f;
                auto largestChannelDifference = 0.0f;
                auto maximumMonoOutput = 0.0f;
                for (int i = 0; i < 512 && monoVoice.isActive(); ++i)
                {
                    monoVoice.renderFrame(left, right);
                    largestChannelDifference = std::max(largestChannelDifference, std::abs(left - right));
                    maximumMonoOutput = std::max(maximumMonoOutput, std::abs(left));
                }
                expect(largestChannelDifference <= 1.0e-6f);
                expect(maximumMonoOutput > 0.20f && maximumMonoOutput < 0.22f);
                expect(!monoVoice.isActive());
            }

            juce::AudioBuffer<float> audio(2, 512);
            audio.clear();
            for (int i = 0; i < 512; ++i)
            {
                audio.setSample(0, i, i < 128 || i >= 384 ? 0.9f : 0.2f);
                audio.setSample(1, i, i < 128 || i >= 384 ? -0.9f : -0.4f);
            }
            SampleMetadata metadata;
            metadata.sampleRate = 48000.0;
            metadata.channelCount = 2;
            metadata.sampleCount = 512;
            auto sample = std::make_shared<const SampleStorage>(std::move(audio), metadata);
            SliceEngine model;
            expect(model.setSample(502, 512));
            const auto id = model.slices().front().id;
            expect(model.moveBoundary(id, SliceBoundary::start, 128));
            expect(model.moveBoundary(id, SliceBoundary::end, 384));
            auto parameters = SliceParameters {};
            parameters.envelope = { 0.0f, 0.0f, 1.0f, 0.1f };
            expect(model.setParameters(id, parameters));
            auto snapshot = SlicePlaybackSnapshot::create(sample, 502, model);
            expect(snapshot != nullptr);
            if (snapshot != nullptr)
            {
                SliceVoice voice;
                expect(voice.start(snapshot.get(), 0, 60, 127, 48000.0, 0));
                float left = 0.0f;
                float right = 0.0f;
                auto maximumLeft = 0.0f;
                auto maximumRight = 0.0f;
                for (int i = 0; i < 256 && voice.isActive(); ++i)
                {
                    voice.renderFrame(left, right);
                    maximumLeft = std::max(maximumLeft, std::abs(left));
                    maximumRight = std::max(maximumRight, std::abs(right));
                }
                expect(maximumLeft > 0.19f && maximumLeft < 0.21f);
                expect(maximumRight > 0.39f && maximumRight < 0.41f);
                expect(!voice.isActive());
            }
        }

        beginTest("MIDI offsets, unknown notes, velocity, polyphony, and note-off are respected");
        {
            SliceEngine model;
            auto sample = makeSample(24000, 2, 0.2f, 48000.0);
            expect(model.setSample(503, 24000));
            const auto first = model.slices().front().id;
            auto parameters = SliceParameters {};
            parameters.envelope.releaseSeconds = 0.005f;
            expect(model.setParameters(first, parameters));
            const auto second = model.splitSlice(first, 12000);
            expect(second.has_value());
            if (second)
                expect(model.setMidiNote(*second, 62));
            auto snapshot = SlicePlaybackSnapshot::create(sample, 503, model);
            expect(snapshot != nullptr);
            if (snapshot != nullptr)
            {
                SlicePlaybackEngine engine;
                engine.prepare(48000.0);
                expect(engine.publishSnapshot(std::move(snapshot)));
                juce::AudioBuffer<float> output(2, 512);
                output.clear();
                juce::MidiBuffer midi;
                midi.addEvent(juce::MidiMessage::noteOn(1, 91, static_cast<juce::uint8>(100)), 32);
                midi.addEvent(juce::MidiMessage::noteOn(1, 70, static_cast<juce::uint8>(96)), 160);
                midi.addEvent(juce::MidiMessage::noteOn(1, 60, static_cast<juce::uint8>(100)), 200);
                midi.addEvent(juce::MidiMessage::noteOff(1, 60), 300);
                engine.process(output, midi, false);
                expect(engine.activeVoiceCount() == 1);
                expect(output.getMagnitude(0, 0, 200) == 0.0f);
                expect(output.getMagnitude(0, 200, 100) > 0.0f);
                expect(output.getMagnitude(0, 400, 112) < output.getMagnitude(0, 200, 100));

                juce::MidiBuffer repeated;
                repeated.addEvent(juce::MidiMessage::noteOn(1, 60, static_cast<juce::uint8>(127)), 0);
                repeated.addEvent(juce::MidiMessage::noteOn(1, 62, static_cast<juce::uint8>(127)), 0);
                output.clear();
                engine.process(output, repeated, false);
                expect(engine.activeVoiceCount() == 2);
            }
        }

        beginTest("Per-slice Volume, Pan, Pitch, and Velocity alter the rendered voice");
        {
            auto sample = makeSample(4096, 2, 0.2f);
            SliceEngine model;
            expect(model.setSample(512, 4096));
            auto parameters = SliceParameters {};
            parameters.volume = 1.5f;
            parameters.pan = 0.5f;
            parameters.envelope = { 0.0f, 0.0f, 1.0f, 0.01f };
            expect(model.setParameters(model.slices().front().id, parameters));
            auto snapshot = SlicePlaybackSnapshot::create(sample, 512, model);
            expect(snapshot != nullptr);
            if (snapshot != nullptr)
            {
                SliceVoice voice;
                expect(voice.start(snapshot.get(), 0, 60, 64, 48000.0, 0));
                float left = 0.0f;
                float right = 0.0f;
                expect(voice.renderFrame(left, right));
                const auto velocity = 64.0f / 127.0f;
                expectWithinAbsoluteError(left, 0.2f * 1.5f * velocity * 0.70710678f, 1.0e-4f);
                expectWithinAbsoluteError(right, 0.4f * 1.5f * velocity, 1.0e-4f);
            }

            auto monoSample = makeSample(2048, 1, 0.3f);
            SliceEngine hardPanModel;
            expect(hardPanModel.setSample(513, 2048));
            auto hardPan = SliceParameters {};
            hardPan.volume = 2.0f;
            hardPan.pan = -1.0f;
            hardPan.envelope = { 0.0f, 0.0f, 1.0f, 0.01f };
            expect(hardPanModel.setParameters(hardPanModel.slices().front().id, hardPan));
            auto hardPanSnapshot = SlicePlaybackSnapshot::create(monoSample, 513, hardPanModel);
            expect(hardPanSnapshot != nullptr);
            if (hardPanSnapshot != nullptr)
            {
                SliceVoice voice;
                expect(voice.start(hardPanSnapshot.get(), 0, 60, 127, 48000.0, 0));
                float left = 0.0f;
                float right = 0.0f;
                expect(voice.renderFrame(left, right));
                expectWithinAbsoluteError(left, 0.6f, 1.0e-4f);
                expectWithinAbsoluteError(right, 0.0f, 1.0e-6f);
            }
        }

        beginTest("Slice Attack, Decay, Sustain, and Release alter rendered voice amplitude");
        {
            constexpr auto sampleId = std::uint64_t { 516 };
            constexpr auto sampleRate = 48000.0;
            const auto render = [&](ADSRParameters envelopeParameters, int frameCount,
                                    int noteOffAt = -1)
            {
                auto sample = makeSample(frameCount + 4096, 1, 0.5f, sampleRate);
                SliceEngine model;
                expect(model.setSample(sampleId, sample->metadata().sampleCount));
                auto parameters = SliceParameters {};
                parameters.envelope = envelopeParameters;
                expect(model.setParameters(model.slices().front().id, parameters));
                const auto snapshot = SlicePlaybackSnapshot::create(sample, sampleId, model);
                expect(snapshot != nullptr);
                SliceVoice voice;
                expect(voice.start(snapshot.get(), 0, 60, 127, sampleRate, 0));
                std::vector<float> output(static_cast<std::size_t>(frameCount));
                for (int frame = 0; frame < frameCount; ++frame)
                {
                    if (frame == noteOffAt)
                        voice.noteOff();
                    float left = 0.0f;
                    float right = 0.0f;
                    if (!voice.renderFrame(left, right))
                        break;
                    output[static_cast<std::size_t>(frame)] = left;
                }
                return output;
            };

            const auto flatSignal = render({ 0.0f, 0.0f, 1.0f, 0.1f }, 1200);
            const auto slowAttack = render({ 0.01f, 0.0f, 1.0f, 0.1f }, 1200);
            expect(flatSignal[240] > slowAttack[240] * 1.8f);

            const auto immediateDecay = render({ 0.0f, 0.0f, 0.2f, 0.1f }, 1600);
            const auto slowDecay = render({ 0.0f, 0.02f, 0.2f, 0.1f }, 1600);
            expect(immediateDecay[480] < slowDecay[480]);
            expect(slowDecay[480] < slowDecay[0]);

            const auto lowSustain = render({ 0.0f, 0.0f, 0.25f, 0.1f }, 1600);
            const auto highSustain = render({ 0.0f, 0.0f, 0.75f, 0.1f }, 1600);
            expectWithinAbsoluteError(highSustain[1000] / lowSustain[1000], 3.0f, 1.0e-4f);

            const auto shortRelease = render({ 0.0f, 0.0f, 1.0f, 0.01f }, 900, 100);
            const auto longRelease = render({ 0.0f, 0.0f, 1.0f, 0.1f }, 900, 100);
            expectWithinAbsoluteError(shortRelease[700], 0.0f, 1.0e-6f);
            expect(longRelease[700] > 0.05f);
        }

        beginTest("Note Off follows the slice ADSR, while Slice End forces a bounded safety fade");
        {
            auto sample = makeSample(48000, 1, 0.5f);
            SliceEngine noteOffModel;
            expect(noteOffModel.setSample(514, 48000));
            auto parameters = SliceParameters {};
            parameters.envelope = { 0.0f, 0.0f, 0.8f, 0.02f };
            expect(noteOffModel.setParameters(noteOffModel.slices().front().id, parameters));
            auto noteOffSnapshot = SlicePlaybackSnapshot::create(sample, 514, noteOffModel);
            expect(noteOffSnapshot != nullptr);
            if (noteOffSnapshot != nullptr)
            {
                SliceVoice voice;
                expect(voice.start(noteOffSnapshot.get(), 0, 60, 127, 48000.0, 0));
                float left = 0.0f;
                float right = 0.0f;
                for (int i = 0; i < 100; ++i)
                    voice.renderFrame(left, right);
                voice.noteOff();
                for (int i = 0; i < 500; ++i)
                    voice.renderFrame(left, right);
                expect(voice.isActive());
                for (int i = 0; i < 500; ++i)
                    voice.renderFrame(left, right);
                expect(!voice.isActive());
            }

            juce::AudioBuffer<float> boundaryAudio(1, 2048);
            for (int i = 0; i < 2048; ++i)
                boundaryAudio.setSample(0, i, i >= 128 && i < 1152 ? 0.5f : 50.0f);
            SampleMetadata metadata;
            metadata.sampleRate = 48000.0;
            metadata.channelCount = 1;
            metadata.sampleCount = 2048;
            auto boundarySample = std::make_shared<const SampleStorage>(
                std::move(boundaryAudio), metadata);
            SliceEngine boundaryModel;
            expect(boundaryModel.setSample(515, 2048));
            const auto sliceId = boundaryModel.slices().front().id;
            expect(boundaryModel.moveBoundary(sliceId, SliceBoundary::start, 128));
            expect(boundaryModel.moveBoundary(sliceId, SliceBoundary::end, 1152));
            auto boundaryParameters = SliceParameters {};
            boundaryParameters.envelope = { 0.0f, 0.0f, 1.0f, 10.0f };
            expect(boundaryModel.setParameters(sliceId, boundaryParameters));
            auto boundarySnapshot = SlicePlaybackSnapshot::create(
                boundarySample, 515, boundaryModel);
            expect(boundarySnapshot != nullptr);
            if (boundarySnapshot != nullptr)
            {
                SliceVoice voice;
                expect(voice.start(boundarySnapshot.get(), 0, 60, 127, 48000.0, 0));
                auto renderedFrames = 0;
                auto maximum = 0.0f;
                auto last = 0.0f;
                float left = 0.0f;
                float right = 0.0f;
                while (voice.isActive() && renderedFrames < 1200)
                {
                    voice.renderFrame(left, right);
                    maximum = std::max(maximum, std::abs(left));
                    last = left;
                    ++renderedFrames;
                }
                expect(renderedFrames == 1024);
                expect(maximum > 0.34f && maximum < 0.36f);
                expect(std::abs(last) < 1.0e-6f);
                expect(!voice.isActive());
            }
        }

        beginTest("Pitch and source-rate conversion preserve the intended output durations");
        {
            constexpr int sourceFrames = 48000;
            juce::AudioBuffer<float> audio(1, sourceFrames);
            for (int i = 0; i < sourceFrames; ++i)
                audio.setSample(0, i, static_cast<float>(std::sin(
                    2.0 * juce::MathConstants<double>::pi * 440.0
                    * static_cast<double>(i) / 48000.0)));
            SampleMetadata metadata;
            metadata.sampleRate = 48000.0;
            metadata.channelCount = 1;
            metadata.sampleCount = sourceFrames;
            auto sample = std::make_shared<const SampleStorage>(std::move(audio), metadata);
            SliceEngine model;
            expect(model.setSample(507, sourceFrames));
            auto snapshot = SlicePlaybackSnapshot::create(sample, 507, model);
            expect(snapshot != nullptr);
            if (snapshot != nullptr)
            {
                const auto countPositiveCrossings = [](const SlicePlaybackSnapshot* source,
                                                       int note)
                {
                    SliceVoice voice;
                    if (!voice.start(source, 0, note, 127, 48000.0, 0))
                        return -1;
                    int crossings = 0;
                    float previous = 0.0f;
                    for (int frame = 0; frame < 6000; ++frame)
                    {
                        float left = 0.0f;
                        float right = 0.0f;
                        voice.renderFrame(left, right);
                        if (frame >= 1000 && frame < 5000 && previous <= 0.0f && left > 0.0f)
                            ++crossings;
                        previous = left;
                    }
                    return crossings;
                };
                const auto octaveUp = countPositiveCrossings(snapshot.get(), 72);
                const auto octaveDown = countPositiveCrossings(snapshot.get(), 48);
                expect(octaveUp >= 70 && octaveUp <= 76);
                expect(octaveDown >= 17 && octaveDown <= 20);

                SliceEngine slicePitchModel;
                expect(slicePitchModel.setSample(508, sourceFrames));
                auto pitchParameters = SliceParameters {};
                pitchParameters.pitchSemitones = 12.0f;
                pitchParameters.envelope = { 0.0f, 0.0f, 1.0f, 0.1f };
                expect(slicePitchModel.setParameters(
                    slicePitchModel.slices().front().id, pitchParameters));
                auto pitchSnapshot = SlicePlaybackSnapshot::create(
                    sample, 508, slicePitchModel);
                expect(pitchSnapshot != nullptr);
                if (pitchSnapshot != nullptr)
                {
                    const auto slicePitch = countPositiveCrossings(pitchSnapshot.get(), 60);
                    expect(slicePitch >= 70 && slicePitch <= 76);
                }
            }

            juce::AudioBuffer<float> convertedAudio(1, sourceFrames);
            for (int i = 0; i < sourceFrames; ++i)
                convertedAudio.setSample(0, i, static_cast<float>(std::sin(
                    2.0 * juce::MathConstants<double>::pi * 440.0
                    * static_cast<double>(i) / 44100.0)));
            auto convertedMetadata = SampleMetadata {};
            convertedMetadata.sampleRate = 44100.0;
            convertedMetadata.channelCount = 1;
            convertedMetadata.sampleCount = sourceFrames;
            auto convertedSample = std::make_shared<const SampleStorage>(
                std::move(convertedAudio), convertedMetadata);
            SliceEngine convertedModel;
            expect(convertedModel.setSample(509, sourceFrames));
            auto convertedSnapshot = SlicePlaybackSnapshot::create(
                convertedSample, 509, convertedModel);
            expect(convertedSnapshot != nullptr);
            if (convertedSnapshot != nullptr)
            {
                SliceVoice voice;
                expect(voice.start(convertedSnapshot.get(), 0, 60, 127, 48000.0, 0));
                int crossings = 0;
                float previous = 0.0f;
                for (int frame = 0; frame < 6000; ++frame)
                {
                    float left = 0.0f;
                    float right = 0.0f;
                    voice.renderFrame(left, right);
                    if (frame >= 1000 && frame < 5000 && previous <= 0.0f && left > 0.0f)
                        ++crossings;
                    previous = left;
                }
                expect(crossings >= 35 && crossings <= 38);
            }
        }

        beginTest("Sample replacement releases old voices and stale snapshots are rejected");
        {
            SliceEngine modelA;
            auto sampleA = makeSample(12000, 1, 0.3f);
            expect(modelA.setSample(504, 12000));
            auto parameters = SliceParameters {};
            parameters.envelope.releaseSeconds = 0.005f;
            expect(modelA.setParameters(modelA.slices().front().id, parameters));
            auto snapshotA = SlicePlaybackSnapshot::create(sampleA, 504, modelA);
            SlicePlaybackEngine engine;
            engine.prepare(48000.0);
            expect(engine.publishSnapshot(std::move(snapshotA)));
            juce::AudioBuffer<float> output(2, 128);
            output.clear();
            juce::MidiBuffer on;
            on.addEvent(juce::MidiMessage::noteOn(1, 60, static_cast<juce::uint8>(127)), 0);
            engine.process(output, on, false);
            expect(engine.activeVoiceCount() == 1);

            engine.setCurrentSampleId(505);
            SliceEngine modelB;
            auto sampleB = makeSample(12000, 1, 0.1f);
            expect(modelB.setSample(505, 12000));
            expect(!engine.publishSnapshot(SlicePlaybackSnapshot::create(sampleA, 504, modelA)));
            expect(engine.publishSnapshot(SlicePlaybackSnapshot::create(sampleB, 505, modelB)));
            juce::MidiBuffer empty;
            output.clear();
            engine.process(output, empty, false);
            expect(engine.activeVoiceCount() == 1); // Old voice is in its short release.
            engine.reclaimRetired();
            output.clear();
            engine.process(output, empty, false);
            expect(engine.activeVoiceCount() == 0);
        }

        beginTest("Voice pool is bounded and repeated notes are deterministic");
        {
            SliceEngine model;
            auto sample = makeSample(4096);
            expect(model.setSample(506, 4096));
            const auto first = model.slices().front().id;
            expect(model.deleteSlice(first));
            for (int i = 0; i < 17; ++i)
                expect(model.createSlice(i * 128, (i + 1) * 128).has_value());
            auto snapshot = SlicePlaybackSnapshot::create(sample, 506, model);
            expect(snapshot != nullptr);
            if (snapshot != nullptr)
            {
                SlicePlaybackEngine engine;
                engine.prepare(48000.0);
                expect(engine.publishSnapshot(std::move(snapshot)));
                juce::MidiBuffer midi;
                for (int note = 61; note < 78; ++note)
                    midi.addEvent(juce::MidiMessage::noteOn(1, note, static_cast<juce::uint8>(127)), 0);
                juce::AudioBuffer<float> output(2, 32);
                output.clear();
                engine.process(output, midi, false);
                expect(engine.activeVoiceCount() == SlicePlaybackEngine::maximumVoices);
                expect(output.getMagnitude(0, 0, output.getNumSamples()) <= 0.26f);
            }
        }

        beginTest("Snapshot publication remains safe while the audio thread renders");
        {
            SliceEngine model;
            auto sample = makeSample(4096);
            expect(model.setSample(508, 4096));
            SlicePlaybackEngine engine;
            engine.prepare(48000.0);
            auto initial = SlicePlaybackSnapshot::create(sample, 508, model);
            expect(initial != nullptr && engine.publishSnapshot(std::move(initial)));

            std::atomic<bool> done { false };
            std::atomic<bool> audioThreadOkay { true };
            std::thread audioThread([&]
            {
                juce::AudioBuffer<float> output(2, 64);
                const juce::MidiBuffer noMidi;
                while (!done.load(std::memory_order_acquire))
                {
                    output.clear();
                    engine.process(output, noMidi, false);
                    if (output.getMagnitude(0, 0, output.getNumSamples()) != 0.0f)
                        audioThreadOkay.store(false, std::memory_order_relaxed);
                }
                for (int i = 0; i < 4; ++i)
                {
                    output.clear();
                    engine.process(output, noMidi, false);
                }
            });

            bool everyRequestAccepted = true;
            for (int i = 0; i < 500; ++i)
            {
                const auto note = 60 + (i % 12);
                if (note != model.slices().front().midiNote)
                    (void) model.setMidiNote(model.slices().front().id, note);
                auto snapshot = SlicePlaybackSnapshot::create(sample, 508, model);
                everyRequestAccepted = everyRequestAccepted && snapshot != nullptr
                    && engine.publishSnapshot(std::move(snapshot));
                engine.reclaimRetired();
            }
            done.store(true, std::memory_order_release);
            audioThread.join();
            engine.reclaimRetired();
            expect(everyRequestAccepted);
            expect(audioThreadOkay.load(std::memory_order_relaxed));
            expect(engine.activeVoiceCount() == 0);
        }

        beginTest("Retirement queue backpressure retains the newest mapping without freeing on audio thread");
        {
            SliceEngine model;
            auto sample = makeSample(4096);
            expect(model.setSample(510, 4096));
            SlicePlaybackEngine engine;
            engine.prepare(48000.0);
            juce::AudioBuffer<float> output(2, 32);
            juce::MidiBuffer noMidi;
            expect(engine.publishSnapshot(SlicePlaybackSnapshot::create(sample, 510, model)));
            output.clear();
            engine.process(output, noMidi, false);

            for (int i = 0; i < 140; ++i)
            {
                const auto note = 60 + (i % 2);
                const auto id = model.slices().front().id;
                if (model.slices().front().midiNote != note)
                    (void) model.setMidiNote(id, note);
                auto snapshot = SlicePlaybackSnapshot::create(sample, 510, model);
                expect(snapshot != nullptr && engine.publishSnapshot(std::move(snapshot)));
                output.clear();
                engine.process(output, noMidi, false);
            }
            engine.reclaimRetired();
            for (int i = 0; i < 3; ++i)
            {
                output.clear();
                engine.process(output, noMidi, false);
                engine.reclaimRetired();
            }
            juce::MidiBuffer finalNote;
            finalNote.addEvent(juce::MidiMessage::noteOn(1, model.slices().front().midiNote,
                                                          static_cast<juce::uint8>(127)), 0);
            output.clear();
            engine.process(output, finalNote, false);
            expect(engine.activeVoiceCount() == 1);
            expect(output.getMagnitude(0, 0, output.getNumSamples()) > 0.0f);
        }

        const auto* oneShotPath = std::getenv("CREATIVE_SAMPLER_C23_ONE_SHOT");
        const auto* oneShotWav = std::getenv("CREATIVE_SAMPLER_C23_CAPTURE_WAV");
        if (oneShotPath != nullptr && oneShotPath[0] != '\0')
        {
            beginTest("C.23 optional whole-sample MIDI capture for a local one-shot");
            const auto oneShot = loadDiagnosticSample(juce::File(oneShotPath));
            expect(oneShot != nullptr && oneShotWav != nullptr && oneShotWav[0] != '\0',
                   "Provide a decodable source and a fresh output WAV path.");
            if (oneShot != nullptr && oneShotWav != nullptr && oneShotWav[0] != '\0')
            {
                const juce::File destination(oneShotWav);
                const bool fresh = !destination.exists();
                expect(fresh, "Capture must not overwrite an existing file.");
                if (fresh)
                    expect(renderProductionCapture(oneShot, 0, oneShot->metadata().sampleCount,
                                                   -1, destination));
            }
        }

        const auto* captureDirectoryEnv = std::getenv("CREATIVE_SAMPLER_C7_1_CAPTURE_DIR");
        if (captureDirectoryEnv != nullptr && captureDirectoryEnv[0] != '\0')
        {
            beginTest("C.7.1 optional production playback capture for mel-02");
            const auto* sourcePathEnv = std::getenv("CREATIVE_SAMPLER_C7_1_SOURCE");
            const juce::File source(sourcePathEnv != nullptr ? sourcePathEnv : "");
            const juce::File destination(captureDirectoryEnv);
            expect(source.existsAsFile(), "Set CREATIVE_SAMPLER_C7_1_SOURCE to the local mel-02 PCM WAV");
            expect(!destination.exists(), "Capture directory must be new; existing evidence is never overwritten");
            if (source.existsAsFile() && !destination.exists() && destination.createDirectory())
            {
                constexpr std::int64_t selectedStartFrame = 291144;
                constexpr std::int64_t selectedEndFrame = 296424;
                constexpr std::int64_t shiftedEndFrame = 296257;
                constexpr int noteOffFrame = 2640;
                constexpr int retriggerFrame = 3000;
                const auto sample = loadDiagnosticSample(source);
                expect(sample != nullptr, "mel-02 PCM WAV must decode through JUCE AudioFormatReader");
                if (sample != nullptr)
                {
                    expect(sample->metadata().sampleRate == 44100.0);
                    expect(sample->metadata().channelCount == 2);
                    expect(sample->metadata().sampleCount == 338688);
                    expect(selectedEndFrame <= sample->metadata().sampleCount);

                    juce::AudioBuffer<float> rawSlice(sample->audio().getNumChannels(),
                        static_cast<int>(selectedEndFrame - selectedStartFrame));
                    for (int channel = 0; channel < rawSlice.getNumChannels(); ++channel)
                        rawSlice.copyFrom(channel, 0, sample->audio(), channel,
                            static_cast<int>(selectedStartFrame), rawSlice.getNumSamples());
                    expect(writeDiagnosticWav(destination.getChildFile("B_raw_slice.wav"), rawSlice,
                        sample->metadata().sampleRate, rawSlice.getNumSamples()));
                    expect(renderProductionCapture(sample, selectedStartFrame, selectedEndFrame, -1,
                        destination.getChildFile("C_production_engine_slice.wav")));
                    expect(renderProductionCapture(sample, selectedStartFrame, shiftedEndFrame, -1,
                        destination.getChildFile("D_production_shifted_boundary.wav")));
                    expect(renderProductionCapture(sample, selectedStartFrame, selectedEndFrame, noteOffFrame,
                        destination.getChildFile("E_production_noteoff_midway.wav")));
                    expect(renderProductionCapture(sample, selectedStartFrame, selectedEndFrame, noteOffFrame,
                        destination.getChildFile("F_production_noteoff_and_retrigger.wav"), retriggerFrame));
                    logMessage("Captured mel-02 [291144, 296424) through SlicePlaybackEngine/SliceVoice; "
                        "the shifted-boundary, MIDI note-off, and retrigger captures are diagnostic controls only.");
                }
            }
        }
    }
};

SlicePlaybackEngineUnitTest slicePlaybackEngineUnitTest;
}

juce::UnitTest* getSlicePlaybackEngineTest()
{
    return &slicePlaybackEngineUnitTest;
}
