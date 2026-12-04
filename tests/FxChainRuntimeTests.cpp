#include "../src/dsp/FxChainRuntime.h"
#include "../src/dsp/FxFactoryPresets.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <initializer_list>

void fxTestBeginAllocationTracking() noexcept;
void fxTestEndAllocationTracking() noexcept;
unsigned fxTestAllocationCount() noexcept;
juce::UnitTest* getFxChainRuntimeTest();

namespace
{
fx::Node makeNode(const char* id, const char* type, std::initializer_list<fx::ParameterValue> values,
                  double mix = 1.0)
{
    return { id, type, fx::Scope::global, true, mix, values };
}

fx::ChainState filterState(double cutoff, std::uint64_t = 0)
{
    fx::ChainState state;
    state.presetId = "runtime-filter";
    state.nodes.push_back(makeNode("filter", "Filter", {
        { "mode", 0.0 }, { "cutoffHz", cutoff }, { "resonanceQ", 0.707 }, { "mix", 1.0 } }));
    return state;
}

std::unique_ptr<fx::dsp::FxChainSnapshot> snapshot(const fx::ChainState& state,
    double rate, int channels, int blockSize, std::uint64_t revision, juce::String& error)
{
    std::string message;
    auto result = fx::dsp::FxChainRuntime::prepareSnapshot(state, rate, channels, blockSize,
                                                            revision, message);
    error = juce::String::fromUTF8(message.c_str());
    return result;
}

bool finite(const juce::AudioBuffer<float>& buffer)
{
    for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
        for (int frame = 0; frame < buffer.getNumSamples(); ++frame)
            if (!std::isfinite(buffer.getSample(channel, frame))) return false;
    return true;
}

class FxChainRuntimeTests final : public juce::UnitTest
{
public:
    FxChainRuntimeTests() : UnitTest("FX Immutable Chain Runtime", "DSP") {}

    void runTest() override
    {
        beginTest("Empty chain is a valid transparent runtime snapshot; unsupported slice scope is rejected");
        {
            fx::ChainState empty;
            empty.presetId = "empty";
            empty.nodes.clear();
            juce::String error;
            auto emptySnapshot = snapshot(empty, 48000.0, 2, 128, 1, error);
            expect(emptySnapshot != nullptr, error);
            auto invalidEmpty = empty;
            invalidEmpty.schemaVersion = 2;
            std::string invalidError;
            expect(fx::dsp::FxChainRuntime::prepareSnapshot(invalidEmpty, 48000.0, 2, 128, 2,
                invalidError) == nullptr);

            auto sliceState = filterState(12000.0);
            sliceState.nodes.front().scope = fx::Scope::slice;
            std::string errorText;
            expect(fx::dsp::FxChainRuntime::prepareSnapshot(sliceState, 48000.0, 2, 128, 2,
                errorText) == nullptr);
            expect(errorText.find("per-voice") != std::string::npos);
        }

        beginTest("Ordered modules process real audio and chain order changes the output");
        {
            fx::ChainState first;
            first.presetId = "filter-bitcrush";
            first.nodes = {
                makeNode("filter", "Filter", { { "mode", 0.0 }, { "cutoffHz", 1800.0 },
                    { "resonanceQ", 0.707 }, { "mix", 1.0 } }),
                makeNode("crush", "Bitcrush", { { "bitDepth", 6.0 }, { "holdRateHz", 6000.0 },
                    { "jitter", 0.0 }, { "ditherEnabled", 0.0 }, { "mix", 1.0 } }) };
            auto second = first;
            std::reverse(second.nodes.begin(), second.nodes.end());
            second.presetId = "bitcrush-filter";
            fx::dsp::FxChainRuntime a, b;
            expect(a.prepare(48000.0, 2, 256));
            expect(b.prepare(48000.0, 2, 256));
            juce::String error;
            expect(a.publish(snapshot(first, 48000.0, 2, 256, 1, error)));
            expect(b.publish(snapshot(second, 48000.0, 2, 256, 1, error)));
            juce::AudioBuffer<float> inA(2, 256), inB(2, 256);
            for (int frame = 0; frame < 256; ++frame)
            {
                const auto sample = static_cast<float>(std::sin(frame * 0.21) * 0.8);
                inA.setSample(0, frame, sample); inA.setSample(1, frame, -sample);
                inB.setSample(0, frame, sample); inB.setSample(1, frame, -sample);
            }
            a.process(inA, {}); b.process(inB, {});
            expect(finite(inA) && finite(inB));
            double difference = 0.0;
            for (int frame = 0; frame < 256; ++frame)
                difference += std::abs(inA.getSample(0, frame) - inB.getSample(0, frame));
            expect(difference > 0.01);
        }

        beginTest("Legacy chain retains BasicFxProcessor behavior and dynamic APVTS values");
        {
            fx::dsp::FxChainRuntime runtime;
            expect(runtime.prepare(44100.0, 2, 64));
            auto legacy = fx::migrateLegacyBasicFx(1.0, 0.0, 0.0, 1.0);
            juce::String error;
            expect(runtime.publish(snapshot(legacy, 44100.0, 2, 64, 1, error)));
            juce::AudioBuffer<float> buffer(2, 64);
            buffer.clear(); buffer.setSample(0, 4, 0.8f); buffer.setSample(1, 4, -0.8f);
            runtime.process(buffer, { 1.0f, 0.0f, 0.0f, 0.0f });
            expect(finite(buffer));
            expect(std::abs(buffer.getSample(0, 4) - 0.8f) < 1.0e-5f);
            expect(runtime.activeRevision() == 1);
        }

        beginTest("Factory macro automation changes rendered audio without callback allocation");
        {
            const auto* preset = fx::findFactoryPreset("glass-vocal");
            expect(preset != nullptr);
            if (preset != nullptr)
            {
                fx::dsp::FxChainRuntime lowRuntime, highRuntime;
                expect(lowRuntime.prepare(48000.0, 2, 128));
                expect(highRuntime.prepare(48000.0, 2, 128));
                std::string error;
                auto lowSnapshot = fx::dsp::FxChainRuntime::prepareSnapshot(
                    preset->chain, 48000.0, 2, 128, 1, error, preset);
                expect(lowSnapshot != nullptr, juce::String::fromUTF8(error.c_str()));
                auto highSnapshot = fx::dsp::FxChainRuntime::prepareSnapshot(
                    preset->chain, 48000.0, 2, 128, 1, error, preset);
                expect(highSnapshot != nullptr, juce::String::fromUTF8(error.c_str()));
                expect(lowRuntime.publish(std::move(lowSnapshot)));
                expect(highRuntime.publish(std::move(highSnapshot)));
                auto lowMacros = fx::MacroValues {};
                auto highMacros = fx::MacroValues {};
                for (std::size_t i = 0; i < preset->macros.size(); ++i)
                    lowMacros[i] = highMacros[i] = preset->macros[i].initialValue;
                lowMacros[0] = 0.0;
                highMacros[0] = 1.0;
                juce::AudioBuffer<float> low(2, 128), high(2, 128);
                double difference = 0.0;
                fxTestBeginAllocationTracking();
                for (int block = 0; block < 40; ++block)
                {
                    for (int frame = 0; frame < 128; ++frame)
                    {
                        const auto absolute = block * 128 + frame;
                        const auto sample = static_cast<float>(std::sin(absolute * .071) * .5);
                        low.setSample(0, frame, sample); low.setSample(1, frame, sample);
                        high.setSample(0, frame, sample); high.setSample(1, frame, sample);
                    }
                    lowRuntime.process(low, {}, lowMacros);
                    highRuntime.process(high, {}, highMacros);
                    for (int frame = 0; frame < 128; ++frame)
                        difference += std::abs(low.getSample(0, frame) - high.getSample(0, frame));
                }
                fxTestEndAllocationTracking();
                expect(difference > .01);
                expectEquals(static_cast<int>(fxTestAllocationCount()), 0);
                expect(finite(low) && finite(high));

                const auto* nextPreset = fx::findFactoryPreset("digital-heartbeat");
                auto nextSnapshot = fx::dsp::FxChainRuntime::prepareSnapshot(
                    nextPreset->chain, 48000.0, 2, 128, 2, error, nextPreset);
                expect(nextSnapshot != nullptr, juce::String::fromUTF8(error.c_str()));
                expect(highRuntime.publish(std::move(nextSnapshot)));
                fxTestBeginAllocationTracking();
                for (int block = 0; block < 20; ++block)
                {
                    high.clear();
                    highRuntime.process(high, {}, highMacros);
                }
                fxTestEndAllocationTracking();
                expectEquals(static_cast<int>(fxTestAllocationCount()), 0);
                expectEquals(static_cast<int>(highRuntime.activeRevision()), 2);
                highRuntime.reclaimRetired();
            }
        }

        beginTest("All six zero factory macros produce bit-identical dry audio and suppress tails");
        {
            for (const auto sampleRate : { 44100.0, 48000.0, 96000.0 })
            for (const auto& preset : fx::factoryPresets())
            {
                std::string error;
                auto prepared = fx::dsp::FxChainRuntime::prepareSnapshot(
                    preset.chain, sampleRate, 2, 128, 1, error, &preset);
                expect(prepared != nullptr, juce::String(preset.name.c_str()) + ": "
                    + juce::String::fromUTF8(error.c_str()));
                if (prepared == nullptr) continue;
                fx::dsp::FxChainRuntime runtime;
                expect(runtime.prepare(sampleRate, 2, 128));
                expect(runtime.publish(std::move(prepared)));

                for (const auto channels : { 1, 2 })
                {
                    juce::AudioBuffer<float> block(channels, 128);
                    juce::AudioBuffer<float> expected(channels, 128);
                    for (int channel = 0; channel < channels; ++channel)
                        for (int frame = 0; frame < 128; ++frame)
                        {
                            const auto value = static_cast<float>(std::sin((frame + channel * 7) * .083) * .61);
                            block.setSample(channel, frame, value);
                            expected.setSample(channel, frame, value);
                        }
                    fxTestBeginAllocationTracking();
                    runtime.process(block, {}, {});
                    fxTestEndAllocationTracking();
                    expectEquals(static_cast<int>(fxTestAllocationCount()), 0,
                                 "All-zero factory processing must not allocate in the callback.");
                    bool exact = true;
                    for (int channel = 0; channel < channels; ++channel)
                        exact = exact && std::memcmp(block.getReadPointer(channel),
                            expected.getReadPointer(channel), sizeof(float) * 128) == 0;
                    expect(exact, juce::String(preset.name.c_str()) + " must be exactly dry at all-zero macros.");
                    expect(finite(block));
                }

                juce::AudioBuffer<float> transition(2, 128);
                for (int frame = 0; frame < transition.getNumSamples(); ++frame)
                {
                    const auto impulse = frame == 0 ? 0.8f : 0.0f;
                    transition.setSample(0, frame, impulse);
                    transition.setSample(1, frame, impulse);
                }
                fx::MacroValues active {};
                for (std::size_t slot = 0; slot < active.size(); ++slot)
                    active[slot] = preset.macros[slot].initialValue;
                runtime.process(transition, {}, active);
                for (int blockIndex = 0; blockIndex < 16; ++blockIndex)
                {
                    transition.clear();
                    runtime.process(transition, {}, {});
                    expect(transition.getMagnitude(0, 0, transition.getNumSamples()) == 0.0f);
                    expect(transition.getMagnitude(1, 0, transition.getNumSamples()) == 0.0f);
                }
                runtime.reclaimRetired();
            }
        }

        beginTest("Replacement crossfades at block boundaries and retires snapshots off callback");
        {
            fx::dsp::FxChainRuntime runtime;
            expect(runtime.prepare(48000.0, 2, 64));
            juce::String error;
            expect(runtime.publish(snapshot(filterState(18000.0), 48000.0, 2, 64, 1, error)));
            juce::AudioBuffer<float> block(2, 64);
            for (int i = 0; i < 32; ++i) { block.clear(); runtime.process(block, {}); }
            const auto before = fx::dsp::FxChainSnapshot::liveSnapshotCountForTests();
            expect(runtime.publish(snapshot(filterState(700.0), 48000.0, 2, 64, 2, error)));
            for (int i = 0; i < 30; ++i) { block.clear(); runtime.process(block, {}); }
            expect(runtime.activeRevision() == 2);
            expect(fx::dsp::FxChainSnapshot::liveSnapshotCountForTests() >= before);
            runtime.reclaimRetired();
            expect(fx::dsp::FxChainSnapshot::liveSnapshotCountForTests() < before + 1);
        }

        beginTest("Switching an active delay to Initial bypass removes the old FX tail");
        {
            fx::ChainState delayState;
            delayState.presetId = "tail-test";
            delayState.nodes.push_back(makeNode("delay", "Delay", {
                { "timeMs", 80.0 }, { "feedback", 0.85 }, { "toneHz", 12000.0 },
                { "stereoMode", 0.0 }, { "width", 0.0 }, { "mix", 1.0 } }));
            fx::ChainState initialState;
            initialState.presetId = "initial";
            juce::String error;
            fx::dsp::FxChainRuntime runtime;
            expect(runtime.prepare(48000.0, 2, 64));
            expect(runtime.publish(snapshot(delayState, 48000.0, 2, 64, 1, error)));
            juce::AudioBuffer<float> block(2, 64);
            block.clear();
            block.setSample(0, 0, 0.8f);
            block.setSample(1, 0, 0.8f);
            runtime.process(block, {});
            bool delayTailObserved = false;
            for (int i = 0; i < 80; ++i)
            {
                block.clear();
                runtime.process(block, {});
                delayTailObserved = delayTailObserved || block.getMagnitude(0, 0, 64) > 1.0e-5f;
            }
            expect(delayTailObserved, "The active delay should produce a measurable tail before preset change.");

            auto initialSnapshot = snapshot(initialState, 48000.0, 2, 64, 2, error);
            expect(initialSnapshot != nullptr, error);
            expect(runtime.publish(std::move(initialSnapshot)));
            float postTransitionPeak = 0.0f;
            for (int i = 0; i < 80; ++i)
            {
                block.clear();
                runtime.process(block, {});
                if (i >= 40)
                    postTransitionPeak = juce::jmax(postTransitionPeak, block.getMagnitude(0, 0, 64));
            }
            expect(postTransitionPeak < 1.0e-6f,
                "Once Initial is active, the outgoing delay must not keep rendering its tail.");
            runtime.reclaimRetired();
        }

        beginTest("All-zero macros drain stateful factory tails before FX is re-enabled");
        {
            const auto* preset = fx::findFactoryPreset("pink-meltdown");
            expect(preset != nullptr);
            if (preset != nullptr)
            {
                std::string error;
                fx::dsp::FxChainRuntime runtime;
                expect(runtime.prepare(48000.0, 2, 128));
                auto prepared = fx::dsp::FxChainRuntime::prepareSnapshot(
                    preset->chain, 48000.0, 2, 128, 1, error, preset);
                expect(prepared != nullptr, juce::String::fromUTF8(error.c_str()));
                expect(runtime.publish(std::move(prepared)));

                juce::AudioBuffer<float> block(2, 128);
                block.clear();
                block.setSample(0, 0, 0.8f);
                block.setSample(1, 0, 0.8f);
                fx::MacroValues active {};
                for (std::size_t slot = 0; slot < active.size(); ++slot)
                    active[slot] = preset->macros[slot].initialValue;
                runtime.process(block, {}, active);

                for (int frame = 0; frame < 900; ++frame)
                {
                    block.clear();
                    runtime.process(block, {}, {});
                }

                float reactivatedPeak = 0.0f;
                for (int frame = 0; frame < 8; ++frame)
                {
                    block.clear();
                    runtime.process(block, {}, active);
                    reactivatedPeak = juce::jmax(reactivatedPeak,
                        block.getMagnitude(0, 0, block.getNumSamples()));
                }
                expect(reactivatedPeak < 1.0e-6f,
                    "Stateful factory FX must not reveal a stale tail after a sustained zero-macro state.");
                runtime.reclaimRetired();
            }
        }

        beginTest("Callback processing performs no heap allocation and handles stereo/sample chunks");
        {
            for (const auto rate : { 44100.0, 48000.0, 96000.0 })
            {
                fx::dsp::FxChainRuntime runtime;
                expect(runtime.prepare(rate, 2, 64));
                fx::ChainState chain;
                chain.presetId = "runtime-stress";
                chain.nodes = {
                    makeNode("tape", "TapeSat", { { "driveDb", 12.0 }, { "bias", 0.1 },
                        { "toneHz", 9000.0 }, { "mix", 0.8 } }),
                    makeNode("space", "Space", { { "decaySec", 1.2 }, { "size", 1.0 },
                        { "preDelayMs", 20.0 }, { "dampingHz", 8000.0 },
                        { "stereoWidth", 0.8 }, { "mix", 0.15 } }),
                    makeNode("mod", "Modulation", { { "mode", 0.0 }, { "rateHz", 0.4 },
                        { "depthMs", 5.0 }, { "feedback", 0.0 }, { "phaseDeg", 90.0 },
                        { "mix", 0.2 } }) };
                juce::String error;
                expect(runtime.publish(snapshot(chain, rate, 2, 64, 1, error)));
                juce::AudioBuffer<float> block(2, 192); // runtime chunks oversize host blocks
                for (int frame = 0; frame < block.getNumSamples(); ++frame)
                {
                    block.setSample(0, frame, frame == 0 ? 1.0f : 0.0f);
                    block.setSample(1, frame, frame == 0 ? -1.0f : 0.0f);
                }
                fxTestBeginAllocationTracking();
                runtime.process(block, {});
                fxTestEndAllocationTracking();
                expectEquals(static_cast<int>(fxTestAllocationCount()), 0);
                expect(finite(block));
                expectEquals(runtime.latencySamples(), 15);
            }
        }

        beginTest("Invalid and non-monotonic configurations are rejected safely");
        {
            fx::dsp::FxChainRuntime runtime;
            expect(runtime.prepare(48000.0, 1, 64));
            fx::ChainState unknown;
            unknown.presetId = "unknown";
            unknown.nodes.push_back(makeNode("fake", "FakeModule", {}));
            std::string message;
            expect(fx::dsp::FxChainRuntime::prepareSnapshot(unknown, 48000.0, 1, 64, 1,
                message) == nullptr);
            expect(!runtime.prepare(0.0, 1, 64));
            juce::String error;
            expect(runtime.publish(snapshot(filterState(1000.0), 48000.0, 1, 64, 4, error)));
            expect(!runtime.publish(snapshot(filterState(800.0), 48000.0, 1, 64, 3, error)));
        }

        beginTest("Latest pending revision wins and a full retirement queue applies backpressure safely");
        {
            fx::ChainState empty;
            empty.presetId = "empty-runtime";
            empty.nodes.clear();
            fx::dsp::FxChainRuntime runtime;
            expect(runtime.prepare(48000.0, 1, 64));
            juce::String error;
            for (std::uint64_t revision = 1; revision <= 100; ++revision)
                expect(runtime.publish(snapshot(empty, 48000.0, 1, 64, revision, error)));
            juce::AudioBuffer<float> block(1, 64);
            fxTestBeginAllocationTracking();
            runtime.process(block, {});
            fxTestEndAllocationTracking();
            expectEquals(static_cast<int>(fxTestAllocationCount()), 0);
            expect(runtime.activeRevision() == 100);

            // Fill the fixed retirement queue with completed graph swaps without
            // draining it, then prove a further update waits until control drains it.
            for (std::uint64_t revision = 101; revision <= 229; ++revision)
            {
                expect(runtime.publish(snapshot(empty, 48000.0, 1, 64, revision, error)));
                fxTestBeginAllocationTracking();
                for (int callback = 0; callback < 24; ++callback)
                    runtime.process(block, {});
                fxTestEndAllocationTracking();
                expectEquals(static_cast<int>(fxTestAllocationCount()), 0);
            }
            expect(runtime.activeRevision() == 229);
            expect(runtime.publish(snapshot(empty, 48000.0, 1, 64, 230, error)));
            fxTestBeginAllocationTracking();
            for (int callback = 0; callback < 24; ++callback)
                runtime.process(block, {});
            fxTestEndAllocationTracking();
            expectEquals(static_cast<int>(fxTestAllocationCount()), 0);
            expect(runtime.activeRevision() == 229);
            runtime.reclaimRetired();
            for (int callback = 0; callback < 24; ++callback)
                runtime.process(block, {});
            expect(runtime.activeRevision() == 230);
            runtime.reclaimRetired();
            expectEquals(fx::dsp::FxChainSnapshot::liveSnapshotCountForTests(), 1);
        }

        beginTest("Split-block processing preserves deterministic DSP state");
        {
            auto state = filterState(3400.0);
            state.nodes.push_back(makeNode("crush", "Bitcrush", {
                { "bitDepth", 12.0 }, { "holdRateHz", 11000.0 }, { "jitter", 0.0 },
                { "ditherEnabled", 0.0 }, { "mix", 0.7 } }, 0.8));
            fx::dsp::FxChainRuntime small, large;
            expect(small.prepare(48000.0, 2, 64));
            expect(large.prepare(48000.0, 2, 256));
            juce::String error;
            expect(small.publish(snapshot(state, 48000.0, 2, 64, 1, error)));
            expect(large.publish(snapshot(state, 48000.0, 2, 256, 1, error)));
            juce::AudioBuffer<float> outSmall(2, 2048), outLarge(2, 2048);
            for (int frame = 0; frame < 2048; ++frame)
            {
                const auto sample = static_cast<float>(std::sin(frame * 0.037) * 0.7);
                outSmall.setSample(0, frame, sample); outSmall.setSample(1, frame, sample * 0.6f);
                outLarge.setSample(0, frame, sample); outLarge.setSample(1, frame, sample * 0.6f);
            }
            for (int offset = 0; offset < 2048; offset += 64)
            {
                juce::AudioBuffer<float> block(2, 64);
                for (int channel = 0; channel < 2; ++channel)
                    block.copyFrom(channel, 0, outSmall, channel, offset, 64);
                small.process(block, {});
                for (int channel = 0; channel < 2; ++channel)
                    outSmall.copyFrom(channel, offset, block, channel, 0, 64);
            }
            for (int offset = 0; offset < 2048; offset += 256)
            {
                juce::AudioBuffer<float> block(2, 256);
                for (int channel = 0; channel < 2; ++channel)
                    block.copyFrom(channel, 0, outLarge, channel, offset, 256);
                large.process(block, {});
                for (int channel = 0; channel < 2; ++channel)
                    outLarge.copyFrom(channel, offset, block, channel, 0, 256);
            }
            double maximumDifference = 0.0;
            for (int channel = 0; channel < 2; ++channel)
                for (int frame = 0; frame < 2048; ++frame)
                    maximumDifference = std::max(maximumDifference, std::abs(
                        static_cast<double>(outSmall.getSample(channel, frame)
                                          - outLarge.getSample(channel, frame))));
            expect(maximumDifference < 1.0e-5);
        }

        beginTest("TapeSat latency is summed and transition latency changes only at graph transitions");
        {
            auto twoTapes = filterState(20000.0);
            twoTapes.nodes.clear();
            twoTapes.presetId = "two-tapes";
            const auto tape = makeNode("tape-a", "TapeSat", {
                { "driveDb", 0.0 }, { "bias", 0.0 }, { "toneHz", 18000.0 }, { "mix", 1.0 } });
            auto tapeSecond = tape;
            tapeSecond.nodeId = "tape-b";
            twoTapes.nodes = { tape, tapeSecond };
            fx::dsp::FxChainRuntime runtime;
            expect(runtime.prepare(48000.0, 1, 64));
            juce::String error;
            auto prepared = snapshot(twoTapes, 48000.0, 1, 64, 1, error);
            expect(prepared != nullptr);
            if (prepared != nullptr)
                expectEquals(prepared->latencySamples(), 30);
            expect(runtime.publish(std::move(prepared)));
            juce::AudioBuffer<float> block(1, 64);
            runtime.process(block, {});
            expectEquals(runtime.latencySamples(), 30);

            fx::ChainState empty;
            empty.presetId = "empty";
            empty.nodes.clear();
            expect(runtime.publish(snapshot(empty, 48000.0, 1, 64, 2, error)));
            runtime.process(block, {});
            expectEquals(runtime.latencySamples(), 30);
            for (int callback = 0; callback < 24; ++callback)
                runtime.process(block, {});
            expectEquals(runtime.latencySamples(), 0);
            runtime.reclaimRetired();
        }

        beginTest("Full chain CPU measurement, stereo 48 kHz at 64 frames");
        {
            fx::dsp::FxChainRuntime runtime;
            expect(runtime.prepare(48000.0, 2, 64));
            fx::ChainState chain;
            chain.presetId = "fx4-max-chain";
            chain.nodes = {
                makeNode("filter", "Filter", { { "mode", 0.0 }, { "cutoffHz", 12000.0 },
                    { "resonanceQ", 1.0 }, { "mix", 0.8 } }),
                makeNode("crush", "Bitcrush", { { "bitDepth", 8.0 }, { "holdRateHz", 12000.0 },
                    { "jitter", 0.2 }, { "ditherEnabled", 0.0 }, { "mix", 0.5 } }),
                makeNode("tape", "TapeSat", { { "driveDb", 18.0 }, { "bias", 0.2 },
                    { "toneHz", 7000.0 }, { "mix", 0.7 } }),
                makeNode("mod", "Modulation", { { "mode", 1.0 }, { "rateHz", 3.0 },
                    { "depthMs", 12.0 }, { "feedback", 0.3 }, { "phaseDeg", 90.0 },
                    { "mix", 0.5 } }),
                makeNode("stutter", "StutterGate", { { "rateHz", 10.0 }, { "duty", 0.5 },
                    { "repeatWindowMs", 180.0 }, { "repeatCount", 4.0 },
                    { "gateDepth", 0.7 }, { "mix", 0.5 } }),
                makeNode("grain", "GranularTexture", { { "grainMs", 140.0 }, { "densityHz", 24.0 },
                    { "positionSprayMs", 180.0 }, { "pitchSemitones", 7.0 },
                    { "stereoSpread", 0.8 }, { "mix", 0.5 } }),
                makeNode("delay", "Delay", { { "timeMs", 430.0 }, { "feedback", 0.7 },
                    { "toneHz", 9000.0 }, { "stereoMode", 1.0 }, { "width", 0.8 }, { "mix", 0.5 } }),
                makeNode("space", "Space", { { "decaySec", 10.0 }, { "size", 1.8 },
                    { "preDelayMs", 80.0 }, { "dampingHz", 5000.0 },
                    { "stereoWidth", 1.0 }, { "mix", 0.5 } }) };
            juce::String error;
            expect(runtime.publish(snapshot(chain, 48000.0, 2, 64, 1, error)));
            juce::AudioBuffer<float> block(2, 64);
            for (int frame = 0; frame < 64; ++frame)
            {
                const auto sample = static_cast<float>(std::sin(frame * 0.13) * 0.4);
                block.setSample(0, frame, sample); block.setSample(1, frame, -sample);
            }
            for (int i = 0; i < 16; ++i) runtime.process(block, {});
            const auto start = std::chrono::steady_clock::now();
            for (int i = 0; i < 1000; ++i) runtime.process(block, {});
            const auto elapsed = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
            const auto audioSeconds = 1000.0 * 64.0 / 48000.0;
            logMessage("FX-4 8-node CPU: " + juce::String(100.0 * elapsed / audioSeconds, 4)
                + "% of realtime (single local run; not a minimum-machine budget).");
            expect(finite(block));
        }
    }
};
}

juce::UnitTest* getFxChainRuntimeTest()
{
    static FxChainRuntimeTests test;
    return &test;
}
