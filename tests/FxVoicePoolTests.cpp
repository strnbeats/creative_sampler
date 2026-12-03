#include "../src/dsp/FxVoicePool.h"
#include "../src/playback/SlicePlaybackEngine.h"
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>

void fxTestBeginAllocationTracking() noexcept;
void fxTestEndAllocationTracking() noexcept;
unsigned fxTestAllocationCount() noexcept;
juce::UnitTest* getFxVoicePoolTest();

namespace
{
SampleHandle makePoolSample(int frames, int channels, double sampleRate)
{
    juce::AudioBuffer<float> audio(channels, frames);
    for (int channel = 0; channel < channels; ++channel)
        for (int frame = 0; frame < frames; ++frame)
            audio.setSample(channel, frame, 0.62f * std::sin(
                static_cast<float>(frame) * 0.031f + static_cast<float>(channel) * 0.23f));
    SampleMetadata metadata;
    metadata.fileName = "fx-voice-pool-test.wav";
    metadata.sampleRate = sampleRate;
    metadata.channelCount = channels;
    metadata.sampleCount = frames;
    return std::make_shared<const SampleStorage>(std::move(audio), std::move(metadata));
}

fx::ChainState sliceChain()
{
    fx::ChainState state;
    state.presetId = "slice-runtime-test";
    state.nodes = {
        { "mod", "Modulation", fx::Scope::slice, true, 0.8,
          { { "mode", 0.0 }, { "rateHz", 1.4 }, { "depthMs", 7.0 },
            { "feedback", 0.0 }, { "phaseDeg", 90.0 }, { "mix", 0.8 } } },
        { "filter", "Filter", fx::Scope::slice, true, 0.75,
          { { "mode", 0.0 }, { "cutoffHz", 9000.0 }, { "resonanceQ", 0.707 }, { "mix", 0.8 } } },
        { "crush", "Bitcrush", fx::Scope::slice, true, 0.65,
          { { "bitDepth", 12.0 }, { "holdRateHz", 12000.0 }, { "jitter", 0.0 },
            { "ditherEnabled", 0.0 }, { "mix", 0.8 } } },
        { "stutter", "StutterGate", fx::Scope::slice, true, 0.5,
          { { "rateHz", 2.0 }, { "duty", 0.6 }, { "repeatWindowMs", 180.0 },
            { "repeatCount", 1.0 }, { "gateDepth", 0.2 }, { "mix", 0.5 } } }
    };
    return state;
}

bool finite(const juce::AudioBuffer<float>& buffer)
{
    for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
        for (int frame = 0; frame < buffer.getNumSamples(); ++frame)
            if (!std::isfinite(buffer.getSample(channel, frame))) return false;
    return true;
}

bool makeSixteenSlices(SliceEngine& model, std::uint64_t sampleId, int frames)
{
    if (!model.setSample(sampleId, frames)) return false;
    std::array<std::int64_t, SlicePlaybackEngine::maximumVoices + 1> boundaries {};
    for (std::size_t i = 0; i < boundaries.size(); ++i)
        boundaries[i] = static_cast<std::int64_t>(i) * frames
            / static_cast<std::int64_t>(SlicePlaybackEngine::maximumVoices);
    if (!model.replaceAll(sampleId, model.revision(), boundaries)) return false;
    for (const auto& region : model.slices())
        if (region.midiNote != 60 && !model.setMidiNote(region.id, 60)) return false;
    for (const auto& region : model.slices())
    {
        auto parameters = region.parameters;
        parameters.envelope = { 0.0f, 0.0f, 1.0f, 0.001f };
        if (!model.setParameters(region.id, parameters)) return false;
    }
    return model.slices().size() == SlicePlaybackEngine::maximumVoices;
}

class FxVoicePoolTests final : public juce::UnitTest
{
public:
    FxVoicePoolTests() : UnitTest("FX-4 Per-Voice Slice FX Pool", "DSP") {}

    void runTest() override
    {
        beginTest("Only implemented zero-latency slice modules are admitted to a bounded pool");
        {
            std::string error;
            const auto state = sliceChain();
            expect(fx::validate(state, true).valid());
            auto prepared = fx::dsp::FxVoicePoolSnapshot::prepareSnapshot(state, 48000.0, 2, error);
            expect(prepared != nullptr, juce::String(error));
            expectEquals(prepared != nullptr ? prepared->latencySamples() : -1, 0);

            auto invalidScope = state;
            invalidScope.nodes[0].scope = fx::Scope::global;
            expect(fx::dsp::FxVoicePoolSnapshot::prepareSnapshot(invalidScope, 48000.0, 2, error) == nullptr);
            auto unsupportedLatency = fx::ChainState {};
            unsupportedLatency.nodes.push_back({ "tape", "TapeSat", fx::Scope::slice, true, 1.0,
                { { "driveDb", 0.0 }, { "bias", 0.0 }, { "toneHz", 12000.0 }, { "mix", 1.0 } } });
            expect(fx::dsp::FxVoicePoolSnapshot::prepareSnapshot(unsupportedLatency, 48000.0, 2, error) == nullptr);
            auto tooMany = state;
            tooMany.nodes.push_back(tooMany.nodes.front());
            tooMany.nodes.back().nodeId = "fifth";
            expect(fx::dsp::FxVoicePoolSnapshot::prepareSnapshot(tooMany, 48000.0, 2, error) == nullptr);
        }

        beginTest("Voice state is independent and reset clears only the selected slot");
        {
            auto state = fx::ChainState {};
            state.nodes.push_back({ "crush", "Bitcrush", fx::Scope::slice, true, 1.0,
                { { "bitDepth", 8.0 }, { "holdRateHz", 4000.0 }, { "jitter", 0.0 },
                  { "ditherEnabled", 0.0 }, { "mix", 1.0 } } });
            std::string error;
            auto pool = fx::dsp::FxVoicePoolSnapshot::prepareSnapshot(state, 44100.0, 1, error);
            expect(pool != nullptr, juce::String(error));
            if (pool != nullptr)
            {
                float aL = 0.23f, aR = 0.23f, bL = 0.23f, bR = 0.23f;
                pool->processVoice(0, aL, aR);
                pool->processVoice(1, bL, bR);
                expectWithinAbsoluteError(aL, bL, 1.0e-7f);
                expectWithinAbsoluteError(aR, bR, 1.0e-7f);
                for (int i = 0; i < 20; ++i)
                {
                    aL = 0.23f + static_cast<float>(i) * 0.01f;
                    aR = aL;
                    pool->processVoice(0, aL, aR);
                }
                pool->resetVoice(0);
                float resetL = 0.23f, resetR = 0.23f, freshL = 0.23f, freshR = 0.23f;
                pool->processVoice(0, resetL, resetR);
                pool->processVoice(2, freshL, freshR);
                expectWithinAbsoluteError(resetL, freshL, 1.0e-7f);
                expectWithinAbsoluteError(resetR, freshR, 1.0e-7f);
                const auto beforeL = resetL;
                const auto beforeR = resetR;
                pool->processVoice(fx::dsp::FxVoicePoolSnapshot::maximumVoices, resetL, resetR);
                expectWithinAbsoluteError(resetL, beforeL, 0.0f);
                expectWithinAbsoluteError(resetR, beforeR, 0.0f);
            }
        }

        beginTest("Sixteen simultaneous voices run stereo slice FX without callback allocations");
        {
            constexpr std::uint64_t sampleId = 0xf204;
            constexpr int frames = 480000;
            auto sample = makePoolSample(frames, 2, 48000.0);
            SliceEngine model;
            expect(makeSixteenSlices(model, sampleId, frames));
            std::string error;
            const auto state = sliceChain();
            auto snapshot = SlicePlaybackSnapshot::create(sample, sampleId, model,
                &state, 48000.0, &error);
            expect(snapshot != nullptr, juce::String(error));
            expect(snapshot != nullptr && snapshot->hasSliceFx());
            expect(snapshot != nullptr && snapshot->sliceFxLatencySamples() == 0);
            SlicePlaybackEngine playback;
            playback.prepare(48000.0);
            playback.setCurrentSampleId(sampleId);
            expect(playback.publishSnapshot(std::move(snapshot)));
            juce::AudioBuffer<float> output(2, 64);
            juce::MidiBuffer noteOn;
            noteOn.addEvent(juce::MidiMessage::noteOn(1, 60, 1.0f), 0);
            fxTestBeginAllocationTracking();
            playback.process(output, noteOn, false);
            fxTestEndAllocationTracking();
            expectEquals(static_cast<int>(playback.activeVoiceCount()), 16);
            expectEquals(static_cast<int>(fxTestAllocationCount()), 0);
            expect(finite(output));

            juce::MidiBuffer noMidi;
            const auto start = std::chrono::steady_clock::now();
            for (int i = 0; i < 256; ++i)
            {
                output.clear();
                playback.process(output, noMidi, false);
            }
            const auto elapsed = std::chrono::duration<double>(
                std::chrono::steady_clock::now() - start).count();
            const auto audioSeconds = 256.0 * 64.0 / 48000.0;
            logMessage("FX-4 slice FX pool, 16 voices x 4 nodes: "
                + juce::String(100.0 * elapsed / audioSeconds, 4)
                + "% of realtime (single local run; not a minimum-machine budget).");
            expect(finite(output));
        }

        beginTest("Repeated notes on the same Slice ID receive separate voice-state slots");
        {
            constexpr std::uint64_t sampleId = 0xf208;
            auto sample = makePoolSample(65536, 2, 48000.0);
            SliceEngine model;
            expect(model.setSample(sampleId, 65536));
            const auto state = sliceChain();
            std::string error;
            auto snapshot = SlicePlaybackSnapshot::create(sample, sampleId, model,
                &state, 48000.0, &error, 1);
            expect(snapshot != nullptr, juce::String(error));
            SlicePlaybackEngine playback;
            playback.prepare(48000.0);
            playback.setCurrentSampleId(sampleId);
            expect(playback.publishSnapshot(std::move(snapshot)));
            juce::AudioBuffer<float> output(2, 64);
            juce::MidiBuffer repeatedNotes;
            for (int position = 0; position < 16; ++position)
                repeatedNotes.addEvent(juce::MidiMessage::noteOn(1, 60, 0.8f), position);
            playback.process(output, repeatedNotes, false);
            expectEquals(static_cast<int>(playback.activeVoiceCount()), 16);
            expect(finite(output));
        }

        beginTest("Mono pool processing and playback snapshot replacement retain active voice state safely");
        {
            constexpr std::uint64_t sampleId = 0xf205;
            constexpr int frames = 65536;
            auto sample = makePoolSample(frames, 1, 44100.0);
            SliceEngine model;
            expect(makeSixteenSlices(model, sampleId, frames));
            auto state = fx::ChainState {};
            state.nodes.push_back({ "crush", "Bitcrush", fx::Scope::slice, true, 1.0,
                { { "bitDepth", 8.0 }, { "holdRateHz", 4000.0 }, { "jitter", 0.0 },
                  { "ditherEnabled", 0.0 }, { "mix", 1.0 } } });
            std::string error;
            auto first = SlicePlaybackSnapshot::create(sample, sampleId, model, &state, 44100.0, &error);
            expect(first != nullptr, juce::String(error));
            SlicePlaybackEngine playback;
            playback.prepare(44100.0);
            playback.setCurrentSampleId(sampleId);
            expect(playback.publishSnapshot(std::move(first)));
            juce::AudioBuffer<float> output(1, 32);
            juce::MidiBuffer noteOn;
            noteOn.addEvent(juce::MidiMessage::noteOn(1, 60, 1.0f), 0);
            playback.process(output, noteOn, false);
            const auto countWithOldSnapshot = fx::dsp::FxVoicePoolSnapshot::liveSnapshotCountForTests();
            expectEquals(static_cast<int>(playback.activeVoiceCount()), 16);
            auto replacement = SlicePlaybackSnapshot::create(sample, sampleId, model, &state, 44100.0, &error);
            expect(replacement != nullptr && playback.publishSnapshot(std::move(replacement)));
            output.clear();
            playback.process(output, juce::MidiBuffer {}, false);
            expect(finite(output));
            expect(fx::dsp::FxVoicePoolSnapshot::liveSnapshotCountForTests() >= countWithOldSnapshot);
            for (int i = 0; i < 400; ++i)
            {
                output.clear();
                playback.process(output, juce::MidiBuffer {}, false);
            }
            playback.reclaimRetired();
            expectEquals(static_cast<int>(playback.activeVoiceCount()), 0);
            juce::MidiBuffer retrigger;
            retrigger.addEvent(juce::MidiMessage::noteOn(1, 60, 0.9f), 0);
            output.clear();
            playback.process(output, retrigger, false);
            expectEquals(static_cast<int>(playback.activeVoiceCount()), 16);
            expect(finite(output));
        }

        beginTest("Playback snapshot rejects stale slice FX revisions and accepts newer configurations");
        {
            constexpr std::uint64_t sampleId = 0xf206;
            auto sample = makePoolSample(8192, 1, 48000.0);
            SliceEngine model;
            expect(model.setSample(sampleId, 8192));
            auto state = fx::ChainState {};
            state.nodes.push_back({ "filter", "Filter", fx::Scope::slice, true, 1.0,
                { { "mode", 0.0 }, { "cutoffHz", 8000.0 }, { "resonanceQ", 0.707 }, { "mix", 1.0 } } });
            auto first = SlicePlaybackSnapshot::create(sample, sampleId, model,
                &state, 48000.0, nullptr, 7);
            auto stale = SlicePlaybackSnapshot::create(sample, sampleId, model,
                &state, 48000.0, nullptr, 6);
            auto latest = SlicePlaybackSnapshot::create(sample, sampleId, model,
                &state, 48000.0, nullptr, 8);
            expect(first != nullptr && stale != nullptr && latest != nullptr);
            SlicePlaybackEngine playback;
            playback.prepare(48000.0);
            playback.setCurrentSampleId(sampleId);
            expect(playback.publishSnapshot(std::move(first)));
            expect(!playback.publishSnapshot(std::move(stale)));
            expect(playback.publishSnapshot(std::move(latest)));
            juce::AudioBuffer<float> output(2, 32);
            playback.process(output, juce::MidiBuffer {}, false);
            expect(finite(output));
        }

        beginTest("Slice FX output is invariant to playback block partitioning");
        {
            constexpr std::uint64_t sampleId = 0xf209;
            auto sample = makePoolSample(16384, 2, 48000.0);
            SliceEngine model;
            expect(model.setSample(sampleId, 16384));
            const auto state = sliceChain();
            const auto render = [&](bool splitBlocks)
            {
                SlicePlaybackEngine playback;
                playback.prepare(48000.0);
                playback.setCurrentSampleId(sampleId);
                auto snapshot = SlicePlaybackSnapshot::create(sample, sampleId, model,
                    &state, 48000.0, nullptr, 1);
                expect(snapshot != nullptr && playback.publishSnapshot(std::move(snapshot)));
                juce::AudioBuffer<float> rendered(2, 96);
                const std::array<int, 3> sizes { 32, 32, 32 };
                int offset = 0;
                const auto blocks = splitBlocks ? 3 : 1;
                for (int blockIndex = 0; blockIndex < blocks; ++blockIndex)
                {
                    const auto count = splitBlocks ? sizes[static_cast<std::size_t>(blockIndex)] : 96;
                    juce::AudioBuffer<float> block(2, count);
                    juce::MidiBuffer blockMidi;
                    if (blockIndex == 0)
                        blockMidi.addEvent(juce::MidiMessage::noteOn(1, 60, 0.75f), 0);
                    playback.process(block, blockMidi, false);
                    for (int channel = 0; channel < 2; ++channel)
                        rendered.copyFrom(channel, offset, block, channel, 0, count);
                    offset += count;
                }
                return rendered;
            };
            const auto split = render(true);
            const auto whole = render(false);
            expect(finite(split) && finite(whole));
            for (int channel = 0; channel < 2; ++channel)
                for (int frame = 0; frame < 96; ++frame)
                    expectWithinAbsoluteError(split.getSample(channel, frame),
                                              whole.getSample(channel, frame), 1.0e-6f);
        }

        beginTest("Retirement backpressure keeps slice FX snapshots alive until control-thread reclamation");
        {
            constexpr std::uint64_t sampleId = 0xf207;
            auto sample = makePoolSample(4096, 1, 48000.0);
            SliceEngine model;
            expect(model.setSample(sampleId, 4096));
            fx::ChainState state;
            state.nodes.push_back({ "filter", "Filter", fx::Scope::slice, true, 1.0,
                { { "mode", 0.0 }, { "cutoffHz", 6000.0 }, { "resonanceQ", 0.707 }, { "mix", 1.0 } } });
            SlicePlaybackEngine playback;
            playback.prepare(48000.0);
            playback.setCurrentSampleId(sampleId);
            juce::AudioBuffer<float> output(2, 32);
            juce::MidiBuffer noMidi;
            std::string error;
            expect(playback.publishSnapshot(SlicePlaybackSnapshot::create(sample, sampleId, model,
                &state, 48000.0, &error, 1)));
            playback.process(output, noMidi, false);
            for (std::uint64_t revision = 2; revision < 145; ++revision)
            {
                auto next = SlicePlaybackSnapshot::create(sample, sampleId, model,
                    &state, 48000.0, &error, revision);
                expect(next != nullptr && playback.publishSnapshot(std::move(next)));
                output.clear();
                playback.process(output, noMidi, false);
            }
            const auto snapshotsBeforeDrain = fx::dsp::FxVoicePoolSnapshot::liveSnapshotCountForTests();
            expect(snapshotsBeforeDrain > 1, "Audio processing must not destroy retired FX snapshots.");
            playback.reclaimRetired();
            for (int i = 0; i < 4; ++i)
            {
                output.clear();
                playback.process(output, noMidi, false);
                playback.reclaimRetired();
            }
            expectEquals(fx::dsp::FxVoicePoolSnapshot::liveSnapshotCountForTests(), 1);
        }
    }
};
}

juce::UnitTest* getFxVoicePoolTest()
{
    static FxVoicePoolTests test;
    return &test;
}
