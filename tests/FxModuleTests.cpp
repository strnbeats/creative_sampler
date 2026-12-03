#include "../src/dsp/FxEngineSchema.h"
#include "../src/dsp/FxModules.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <new>
#include <set>
#include <vector>

juce::UnitTest* getFxModuleTest();

namespace
{
thread_local bool watchFxAllocations = false;
thread_local unsigned fxAllocations = 0;
}

void fxTestBeginAllocationTracking() noexcept;
void fxTestEndAllocationTracking() noexcept;
unsigned fxTestAllocationCount() noexcept;

void fxTestBeginAllocationTracking() noexcept { fxAllocations = 0; watchFxAllocations = true; }
void fxTestEndAllocationTracking() noexcept { watchFxAllocations = false; }
unsigned fxTestAllocationCount() noexcept { return fxAllocations; }

void* operator new(std::size_t bytes)
{
    if (watchFxAllocations) ++fxAllocations;
    if (auto* memory = std::malloc(bytes == 0 ? 1 : bytes)) return memory;
    throw std::bad_alloc();
}
void* operator new[](std::size_t bytes) { return ::operator new(bytes); }
void operator delete(void* memory) noexcept { std::free(memory); }
void operator delete[](void* memory) noexcept { std::free(memory); }
void operator delete(void* memory, std::size_t) noexcept { std::free(memory); }
void operator delete[](void* memory, std::size_t) noexcept { std::free(memory); }

namespace
{
using fx::dsp::ModuleProcessor;
using fx::dsp::ParameterBlock;
constexpr double testTwoPi = 6.283185307179586476925286766559;

juce::AudioBuffer<float> renderChunked(ModuleProcessor& processor,
                                      const juce::AudioBuffer<float>& input,
                                      const ParameterBlock& parameters, int blockSize)
{
    juce::AudioBuffer<float> output(input.getNumChannels(), input.getNumSamples());
    for (int start = 0; start < input.getNumSamples(); start += blockSize)
    {
        const auto count = std::min(blockSize, input.getNumSamples() - start);
        juce::AudioBuffer<float> block(input.getNumChannels(), count);
        for (int channel = 0; channel < input.getNumChannels(); ++channel)
            block.copyFrom(channel, 0, input, channel, start, count);
        processor.process(block, parameters);
        for (int channel = 0; channel < input.getNumChannels(); ++channel)
            output.copyFrom(channel, start, block, channel, 0, count);
    }
    return output;
}

double rms(const juce::AudioBuffer<float>& buffer, int channel, int beginFrame = 0)
{
    double sum = 0.0;
    const auto count = std::max(0, buffer.getNumSamples() - beginFrame);
    for (int frame = beginFrame; frame < buffer.getNumSamples(); ++frame)
        sum += static_cast<double>(buffer.getSample(channel, frame)) * buffer.getSample(channel, frame);
    return count == 0 ? 0.0 : std::sqrt(sum / count);
}

bool allFinite(const juce::AudioBuffer<float>& buffer)
{
    for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
        for (int frame = 0; frame < buffer.getNumSamples(); ++frame)
            if (!std::isfinite(buffer.getSample(channel, frame))) return false;
    return true;
}

juce::AudioBuffer<float> sineBuffer(int channels, int frames, double sampleRate,
                                    double frequency, double amplitude)
{
    juce::AudioBuffer<float> audio(channels, frames);
    for (int channel = 0; channel < channels; ++channel)
        for (int frame = 0; frame < frames; ++frame)
            audio.setSample(channel, frame, static_cast<float>(amplitude * std::sin(
                2.0 * juce::MathConstants<double>::pi * frequency * frame / sampleRate)));
    return audio;
}

class FxModuleTests final : public juce::UnitTest
{
public:
    FxModuleTests() : UnitTest("FX DSP Modules", "DSP") {}

    void runTest() override
    {
        beginTest("Registry exposes executable modules integrated by FX-4 global runtime");
        {
            for (const auto* type : { "Filter", "Bitcrush", "TapeSat", "Delay", "Space",
                                      "Modulation", "StutterGate", "GranularTexture" })
            {
                const auto* spec = fx::findEffect(type);
                expect(spec != nullptr);
                expect(spec->processorImplemented);
                expect(spec->chainRuntimeIntegrated);
                expect(fx::dsp::createModuleProcessor(type) != nullptr);
            }
            expect(fx::dsp::createModuleProcessor("unknown") == nullptr);
        }

        beginTest("Validated schema values map to the module's fixed parameter block");
        {
            fx::Node node { "filter-1", "Filter", fx::Scope::global, true, 1.0,
                { { "mode", 2.0 }, { "cutoffHz", 1400.0 },
                  { "resonanceQ", 2.5 }, { "mix", 0.7 } } };
            ParameterBlock parameters;
            expect(fx::dsp::makeParameterBlock(node, parameters));
            expectWithinAbsoluteError(parameters.values[0], 2.0, 0.0);
            expectWithinAbsoluteError(parameters.values[1], 1400.0, 0.0);
            expectWithinAbsoluteError(parameters.values[2], 2.5, 0.0);
            expectWithinAbsoluteError(parameters.values[3], 0.7, 1.0e-12);
            node.parameters[1].value = 30000.0;
            expect(!fx::dsp::makeParameterBlock(node, parameters));
        }

        beginTest("Filter low-pass attenuates upper spectrum and all modes remain finite");
        {
            auto low = fx::dsp::createModuleProcessor("Filter");
            auto high = fx::dsp::createModuleProcessor("Filter");
            low->prepare(48000.0, 1);
            high->prepare(48000.0, 1);
            const auto input = sineBuffer(1, 9600, 48000.0, 8000.0, 0.5);
            auto lowOutput = renderChunked(*low, input, ParameterBlock { { 0.0, 500.0, 0.707, 1.0 } }, 64);
            auto highOutput = renderChunked(*high, input, ParameterBlock { { 0.0, 18000.0, 0.707, 1.0 } }, 256);
            expect(allFinite(lowOutput) && allFinite(highOutput));
            expect(rms(lowOutput, 0, 1000) < rms(highOutput, 0, 1000) * 0.15);

            std::vector<double> modeRms;
            for (int mode = 0; mode < 4; ++mode)
            {
                auto processor = fx::dsp::createModuleProcessor("Filter");
                processor->prepare(44100.0, 1);
                const auto output = renderChunked(*processor, sineBuffer(1, 4096, 44100.0, 1200.0, 0.7),
                    ParameterBlock { { static_cast<double>(mode), 1800.0, 2.0, 1.0 } }, 32);
                expect(allFinite(output));
                modeRms.push_back(rms(output, 0, 600));
            }
            expect(std::abs(modeRms[0] - modeRms[1]) > 0.05);
            expect(std::abs(modeRms[0] - modeRms[2]) > 0.01);
            expect(std::abs(modeRms[0] - modeRms[3]) > 0.01);
        }

        beginTest("Bitcrush reduces quantization levels and sample-hold rate");
        {
            auto processor = fx::dsp::createModuleProcessor("Bitcrush");
            processor->prepare(48000.0, 1);
            const auto input = sineBuffer(1, 4800, 48000.0, 997.0, 0.9);
            const auto output = renderChunked(*processor, input, ParameterBlock { { 4.0, 6000.0, 0.0, 0.0, 1.0 } }, 32);
            expect(allFinite(output));
            std::set<int> quantizedLevels;
            for (int frame = 1000; frame < output.getNumSamples(); ++frame)
                quantizedLevels.insert(static_cast<int>(std::lround(output.getSample(0, frame) * 16.0f)));
            expect(quantizedLevels.size() < 24);

            auto hold = fx::dsp::createModuleProcessor("Bitcrush");
            hold->prepare(48000.0, 1);
            juce::AudioBuffer<float> ramp(1, 96);
            for (int frame = 0; frame < ramp.getNumSamples(); ++frame)
                ramp.setSample(0, frame, static_cast<float>(frame) / 96.0f);
            const ParameterBlock holdParameters { { 24.0, 6000.0, 0.0, 0.0, 1.0 } };
            juce::AudioBuffer<float> warmup(1, 600);
            warmup.clear();
            hold->process(warmup, holdParameters);
            hold->reset();
            const auto held = renderChunked(*hold, ramp, holdParameters, 96);
            expectWithinAbsoluteError(held.getSample(0, 8), held.getSample(0, 9), 1.0e-5f);
            expectWithinAbsoluteError(held.getSample(0, 24), held.getSample(0, 25), 1.0e-5f);
            expect(std::abs(held.getSample(0, 8) - held.getSample(0, 16)) > 1.0e-3f);

            auto nyquistHold = fx::dsp::createModuleProcessor("Bitcrush");
            nyquistHold->prepare(48000.0, 1);
            const ParameterBlock nyquistParameters { { 24.0, 48000.0, 0.0, 0.0, 1.0 } };
            juce::AudioBuffer<float> nyquistWarmup(1, 600);
            nyquistWarmup.clear();
            nyquistHold->process(nyquistWarmup, nyquistParameters);
            nyquistHold->reset();
            juce::AudioBuffer<float> rampAtNyquist(1, 32);
            for (int frame = 0; frame < rampAtNyquist.getNumSamples(); ++frame)
                rampAtNyquist.setSample(0, frame, static_cast<float>(frame) / 32.0f);
            const auto nyquistOutput = renderChunked(*nyquistHold, rampAtNyquist,
                nyquistParameters, 32);
            expectWithinAbsoluteError(nyquistOutput.getSample(0, 1), nyquistOutput.getSample(0, 2), 1.0e-6f);
            expectWithinAbsoluteError(nyquistOutput.getSample(0, 3), nyquistOutput.getSample(0, 4), 1.0e-6f);
        }

        beginTest("TapeSat adds bounded nonlinear distortion and reports its oversampling delay");
        {
            auto clean = fx::dsp::createModuleProcessor("TapeSat");
            auto driven = fx::dsp::createModuleProcessor("TapeSat");
            clean->prepare(48000.0, 1);
            driven->prepare(48000.0, 1);
            expectEquals(clean->latencySamples(), 15);
            const auto input = sineBuffer(1, 12000, 48000.0, 440.0, 1.8);
            auto cleanOutput = renderChunked(*clean, input, ParameterBlock { { 0.0, 0.0, 20000.0, 1.0 } }, 32);
            auto drivenOutput = renderChunked(*driven, input, ParameterBlock { { 24.0, 0.25, 18000.0, 1.0 } }, 256);
            expect(allFinite(cleanOutput) && allFinite(drivenOutput));
            double difference = 0.0;
            double peak = 0.0;
            for (int frame = 100; frame < input.getNumSamples(); ++frame)
            {
                difference += std::abs(cleanOutput.getSample(0, frame) - drivenOutput.getSample(0, frame));
                peak = std::max(peak, std::abs(static_cast<double>(drivenOutput.getSample(0, frame))));
            }
            expect(difference > 10.0);
            expect(peak < 2.5);

            auto impulseProcessor = fx::dsp::createModuleProcessor("TapeSat");
            impulseProcessor->prepare(48000.0, 1);
            juce::AudioBuffer<float> impulse(1, 128);
            impulse.clear();
            impulse.setSample(0, 0, 0.1f);
            const auto response = renderChunked(*impulseProcessor, impulse,
                ParameterBlock { { 0.0, 0.0, 20000.0, 1.0 } }, 32);
            int peakFrame = 0;
            for (int frame = 1; frame < response.getNumSamples(); ++frame)
                if (std::abs(response.getSample(0, frame)) > std::abs(response.getSample(0, peakFrame)))
                    peakFrame = frame;
            expect(std::abs(peakFrame - 15) <= 1);
        }

        beginTest("FX-3 stateful modules produce audible offline signal changes");
        {
            const auto renderInput = [](int channels, int frames, double sampleRate)
            {
                auto input = sineBuffer(channels, frames, sampleRate, 330.0, 0.6);
                std::uint32_t state = 0x1234abcdu;
                for (int frame = 0; frame < frames; ++frame)
                {
                    state = state * 1664525u + 1013904223u;
                    const auto noise = static_cast<float>((state >> 8) / 16777216.0 - 0.5) * 0.02f;
                    input.addSample(0, frame, noise);
                    if (channels > 1) input.addSample(1, frame, -noise);
                }
                return input;
            };

            {
                auto delay = fx::dsp::createModuleProcessor("Delay");
                delay->prepare(48000.0, 2);
                juce::AudioBuffer<float> impulse(2, 9600);
                impulse.clear(); impulse.setSample(0, 0, 0.8f);
                const ParameterBlock params { { 60.0, 0.45, 18000.0, 1.0, 1.0, 1.0 } };
                const auto output = renderChunked(*delay, impulse, params, 64);
                expect(allFinite(output));
                expect(std::abs(output.getSample(0, 2880)) > 1.0e-3f);
                expect(std::abs(output.getSample(1, 5760)) > 1.0e-4f);
            }
            {
                auto space = fx::dsp::createModuleProcessor("Space");
                space->prepare(48000.0, 2);
                juce::AudioBuffer<float> impulse(2, 48000);
                impulse.clear(); impulse.setSample(0, 0, 0.8f); impulse.setSample(1, 0, 0.4f);
                const ParameterBlock params { { 4.0, 1.2, 18.0, 6000.0, 0.8, 1.0 } };
                const auto output = renderChunked(*space, impulse, params, 128);
                expect(allFinite(output));
                expect(rms(output, 0, 600) > 1.0e-4);
                expect(rms(output, 1, 600) > 1.0e-4);
                double peak = 0.0;
                for (int frame = 0; frame < output.getNumSamples(); ++frame)
                    peak = std::max(peak, std::abs(static_cast<double>(output.getSample(0, frame))));
                expect(peak < 4.0);
            }
            {
                auto modulation = fx::dsp::createModuleProcessor("Modulation");
                modulation->prepare(48000.0, 2);
                const auto input = renderInput(2, 24000, 48000.0);
                const ParameterBlock params { { 0.0, 0.7, 9.0, 0.15, 120.0, 1.0 } };
                const auto output = renderChunked(*modulation, input, params, 128);
                expect(allFinite(output));
                expect(rms(output, 0, 3000) > 0.1);
                double stereoDifference = 0.0, dryDifference = 0.0;
                for (int frame = 3000; frame < output.getNumSamples(); ++frame)
                {
                    stereoDifference += std::abs(output.getSample(0, frame) - output.getSample(1, frame));
                    dryDifference += std::abs(output.getSample(0, frame) - input.getSample(0, frame));
                }
                expect(stereoDifference > 1.0);
                expect(dryDifference > 1.0);
            }
            {
                auto stutter = fx::dsp::createModuleProcessor("StutterGate");
                stutter->prepare(48000.0, 1);
                juce::AudioBuffer<float> constant(1, 24000);
                for (int frame = 0; frame < constant.getNumSamples(); ++frame)
                    constant.setSample(0, frame, 0.6f);
                const ParameterBlock params { { 10.0, 0.45, 80.0, 4.0, 1.0, 1.0 } };
                const auto output = renderChunked(*stutter, constant, params, 64);
                expect(allFinite(output));
                expect(rms(output, 0, 6000) < 0.55);
                expect(rms(output, 0, 6000) > 0.02);
            }
            {
                auto granular = fx::dsp::createModuleProcessor("GranularTexture");
                granular->prepare(48000.0, 2);
                const auto input = renderInput(2, 48000, 48000.0);
                const ParameterBlock params { { 100.0, 18.0, 80.0, 7.0, 0.65, 1.0 } };
                const auto output = renderChunked(*granular, input, params, 256);
                expect(allFinite(output));
                expect(rms(output, 0, 24000) > 0.05);
                double difference = 0.0;
                for (int frame = 24000; frame < output.getNumSamples(); ++frame)
                    difference += std::abs(output.getSample(0, frame) - input.getSample(0, frame));
                expect(difference > 10.0);
            }
        }

        beginTest("FX-3 state survives block splits, resets deterministically, and remains bounded");
        {
            const auto renderInput = [](int channels, int frames, double sampleRate)
            {
                auto input = sineBuffer(channels, frames, sampleRate, 330.0, 0.6);
                std::uint32_t state = 0x1234abcdu;
                for (int frame = 0; frame < frames; ++frame)
                {
                    state = state * 1664525u + 1013904223u;
                    const auto noise = static_cast<float>(static_cast<double>(state >> 8)
                        / 16777216.0 - 0.5) * 0.02f;
                    input.addSample(0, frame, noise);
                    if (channels > 1) input.addSample(1, frame, -noise);
                }
                return input;
            };
            const auto parametersFor = [](const char* type)
            {
                if (type == std::string("Delay")) return ParameterBlock { { 80.0, 0.6, 7500.0, 1.0, 0.7, 0.8 } };
                if (type == std::string("Space")) return ParameterBlock { { 12.0, 2.0, 200.0, 18000.0, 1.0, 0.8 } };
                if (type == std::string("Modulation")) return ParameterBlock { { 1.0, 8.0, 15.0, 0.7, 180.0, 0.8 } };
                if (type == std::string("StutterGate")) return ParameterBlock { { 20.0, 0.05, 1000.0, 8.0, 1.0, 0.8 } };
                return ParameterBlock { { 250.0, 32.0, 250.0, -12.0, 1.0, 0.8 } };
            };
            for (const auto* type : { "Delay", "Space", "Modulation", "StutterGate", "GranularTexture" })
            {
                auto processor = fx::dsp::createModuleProcessor(type);
                processor->prepare(48000.0, 2);
                const auto params = parametersFor(type);
                juce::AudioBuffer<float> settle(2, 12000);
                settle.clear();
                processor->process(settle, params);
                processor->reset();
                const auto input = renderInput(2, 48000, 48000.0);
                const auto whole = renderChunked(*processor, input, params, input.getNumSamples());
                processor->reset();
                const auto split = renderChunked(*processor, input, params, 64);
                expect(allFinite(whole) && allFinite(split));
                double splitDifference = 0.0;
                for (int channel = 0; channel < 2; ++channel)
                    for (int frame = 0; frame < input.getNumSamples(); ++frame)
                        splitDifference = std::max(splitDifference,
                            std::abs(static_cast<double>(whole.getSample(channel, frame)
                                - split.getSample(channel, frame))));
                expect(splitDifference < 1.0e-5, type);
                processor->reset();
                const auto repeated = renderChunked(*processor, input, params, 128);
                processor->reset();
                const auto repeatedAgain = renderChunked(*processor, input, params, 32);
                double resetDifference = 0.0;
                for (int channel = 0; channel < 2; ++channel)
                    for (int frame = 0; frame < input.getNumSamples(); ++frame)
                        resetDifference = std::max(resetDifference,
                            std::abs(static_cast<double>(repeated.getSample(channel, frame)
                                - repeatedAgain.getSample(channel, frame))));
                expect(resetDifference < 1.0e-5, type);
                processor->prepare(96000.0, 1);
                juce::AudioBuffer<float> extremes(1, 512);
                for (int frame = 0; frame < extremes.getNumSamples(); ++frame)
                    extremes.setSample(0, frame, frame % 2 == 0 ? 1.0e30f : -1.0e30f);
                const auto extremeOutput = renderChunked(*processor, extremes, params, 32);
                expect(allFinite(extremeOutput), type);
            }
        }

        beginTest("FX-3 modules support mono/stereo rate and block matrices without callback allocations");
        {
            const auto parametersFor = [](const char* type)
            {
                if (type == std::string("Delay")) return ParameterBlock { { 280.0, 0.3, 9000.0, 1.0, 0.5, 0.8 } };
                if (type == std::string("Space")) return ParameterBlock { { 3.0, 1.0, 25.0, 7000.0, 0.7, 0.8 } };
                if (type == std::string("Modulation")) return ParameterBlock { { 0.0, 0.4, 5.0, 0.2, 90.0, 0.8 } };
                if (type == std::string("StutterGate")) return ParameterBlock { { 3.0, 0.4, 180.0, 3.0, 0.8, 0.8 } };
                return ParameterBlock { { 100.0, 8.0, 80.0, 3.0, 0.5, 0.8 } };
            };
            for (const auto* type : { "Delay", "Space", "Modulation", "StutterGate", "GranularTexture" })
            {
                for (const auto sampleRate : { 44100.0, 48000.0, 96000.0 })
                    for (const auto blockSize : { 32, 64, 256 })
                      for (const int channels : { 1, 2 })
                    {
                        auto processor = fx::dsp::createModuleProcessor(type);
                        processor->prepare(sampleRate, channels);
                        juce::AudioBuffer<float> block(channels, blockSize);
                        for (int channel = 0; channel < channels; ++channel)
                            for (int frame = 0; frame < blockSize; ++frame)
                                block.setSample(channel, frame, 0.4f * std::sin(
                                    static_cast<float>(testTwoPi * 440.0 * frame / sampleRate)));
                        const auto params = parametersFor(type);
                        for (int warm = 0; warm < 4; ++warm) processor->process(block, params);
                        expect(allFinite(block), type);
                        fxAllocations = 0;
                        watchFxAllocations = true;
                        for (int iteration = 0; iteration < 32; ++iteration)
                            processor->process(block, params);
                        watchFxAllocations = false;
                        expectEquals(static_cast<int>(fxAllocations), 0, type);
                    }

                // Informational offline CPU baseline. There is intentionally no
                // machine-specific pass threshold; the ratio is printed for audit.
                for (const auto sampleRate : { 44100.0, 96000.0 })
                    for (const auto blockSize : { 64, 256 })
                    {
                        auto processor = fx::dsp::createModuleProcessor(type);
                        processor->prepare(sampleRate, 2);
                        juce::AudioBuffer<float> block(2, blockSize);
                        for (int channel = 0; channel < 2; ++channel)
                            for (int frame = 0; frame < blockSize; ++frame)
                                block.setSample(channel, frame, 0.4f * std::sin(
                                    static_cast<float>(testTwoPi * 440.0 * frame / sampleRate)));
                        const auto params = parametersFor(type);
                        for (int i = 0; i < 128; ++i) processor->process(block, params);
                        constexpr int measuredBlocks = 256;
                        const auto start = std::chrono::steady_clock::now();
                        for (int i = 0; i < measuredBlocks; ++i) processor->process(block, params);
                        const auto elapsed = std::chrono::duration<double>(
                            std::chrono::steady_clock::now() - start).count();
                        const auto audioSeconds = static_cast<double>(measuredBlocks * blockSize) / sampleRate;
                        const auto realtimePercent = elapsed / audioSeconds * 100.0;
                        std::cout << "FX3_CPU module=" << type << " rate=" << sampleRate
                                  << " block=" << blockSize << " realtime_percent="
                                  << realtimePercent << '\n';
                    }
            }
        }

        beginTest("FX-3 maximum settings and rapid block parameter changes remain finite and allocation-free");
        {
            const auto maximumParameters = [](const char* type)
            {
                if (type == std::string("Delay")) return ParameterBlock { { 2000.0, 0.9, 200.0, 1.0, 1.0, 1.0 } };
                if (type == std::string("Space")) return ParameterBlock { { 12.0, 2.0, 200.0, 1000.0, 1.0, 1.0 } };
                if (type == std::string("Modulation")) return ParameterBlock { { 1.0, 8.0, 15.0, 0.7, 180.0, 1.0 } };
                if (type == std::string("StutterGate")) return ParameterBlock { { 20.0, 0.05, 1000.0, 8.0, 1.0, 1.0 } };
                return ParameterBlock { { 250.0, 32.0, 250.0, 12.0, 1.0, 1.0 } };
            };
            const auto alternateParameters = [](const char* type)
            {
                if (type == std::string("Delay")) return ParameterBlock { { 10.0, 0.0, 18000.0, 0.0, 0.0, 0.2 } };
                if (type == std::string("Space")) return ParameterBlock { { 0.15, 0.5, 0.0, 18000.0, 0.0, 0.15 } };
                if (type == std::string("Modulation")) return ParameterBlock { { 0.0, 0.05, 0.0, -0.7, 0.0, 0.1 } };
                if (type == std::string("StutterGate")) return ParameterBlock { { 0.5, 0.95, 30.0, 1.0, 0.0, 0.1 } };
                return ParameterBlock { { 20.0, 2.0, 0.0, -12.0, 0.0, 0.1 } };
            };
            for (const auto* type : { "Delay", "Space", "Modulation", "StutterGate", "GranularTexture" })
            {
                auto processor = fx::dsp::createModuleProcessor(type);
                processor->prepare(48000.0, 2);
                juce::AudioBuffer<float> block(2, 64);
                std::uint32_t noiseState = 0x78a31f29u;
                bool outputFinite = true;
                fxAllocations = 0;
                watchFxAllocations = true;
                for (int iteration = 0; iteration < 1200; ++iteration)
                {
                    for (int frame = 0; frame < block.getNumSamples(); ++frame)
                    {
                        noiseState = noiseState * 1664525u + 1013904223u;
                        const auto noise = static_cast<float>(static_cast<double>(noiseState >> 8)
                            / 16777216.0 - 0.5) * 0.08f;
                        const auto signal = 0.8f * std::sin(static_cast<float>(testTwoPi *
                            110.0 * (iteration * 64 + frame) / 48000.0)) + noise;
                        block.setSample(0, frame, signal);
                        block.setSample(1, frame, -signal * 0.73f);
                    }
                    const auto params = (iteration / 16) % 2 == 0
                        ? maximumParameters(type) : alternateParameters(type);
                    processor->process(block, params);
                    outputFinite = outputFinite && allFinite(block);
                }
                watchFxAllocations = false;
                expectEquals(static_cast<int>(fxAllocations), 0, type);
                expect(outputFinite, type);

                processor->reset();
                const auto maxParams = maximumParameters(type);
                constexpr int measuredBlocks = 2048;
                const auto start = std::chrono::steady_clock::now();
                for (int iteration = 0; iteration < measuredBlocks; ++iteration)
                    processor->process(block, maxParams);
                const auto elapsed = std::chrono::duration<double>(
                    std::chrono::steady_clock::now() - start).count();
                const auto audioSeconds = static_cast<double>(measuredBlocks * block.getNumSamples()) / 48000.0;
                std::cout << "FX3_MAX_CPU module=" << type << " rate=48000 block=64 realtime_percent="
                          << elapsed / audioSeconds * 100.0 << '\n';
            }
        }

        beginTest("FX-3 stateful modules preserve silence and reject non-finite parameters safely");
        {
            const auto nan = std::numeric_limits<double>::quiet_NaN();
            const auto infinity = std::numeric_limits<double>::infinity();
            for (const auto* type : { "Delay", "Space", "Modulation", "StutterGate", "GranularTexture" })
            {
                auto processor = fx::dsp::createModuleProcessor(type);
                processor->prepare(48000.0, 2);
                juce::AudioBuffer<float> silence(2, 8192);
                silence.clear();
                ParameterBlock invalid;
                invalid.values = { nan, infinity, -infinity, nan, infinity, nan };
                processor->process(silence, invalid);
                expect(allFinite(silence), type);
                double peak = 0.0;
                for (int channel = 0; channel < silence.getNumChannels(); ++channel)
                    for (int frame = 0; frame < silence.getNumSamples(); ++frame)
                        peak = std::max(peak, std::abs(static_cast<double>(silence.getSample(channel, frame))));
                expectWithinAbsoluteError(peak, 0.0, 0.0, type);
            }
        }

        beginTest("Silence remains silent and zero wet mix is an exact dry path");
        for (const auto* type : { "Filter", "Bitcrush", "TapeSat" })
        {
            auto processor = fx::dsp::createModuleProcessor(type);
            processor->prepare(48000.0, 2);
            const ParameterBlock wetParameters = type == std::string("Filter")
                ? ParameterBlock { { 0.0, 900.0, 0.707, 1.0 } }
                : type == std::string("Bitcrush")
                    ? ParameterBlock { { 6.0, 8000.0, 0.0, 0.0, 1.0 } }
                    : ParameterBlock { { 18.0, 0.2, 6000.0, 1.0 } };
            juce::AudioBuffer<float> silence(2, 2048);
            silence.clear();
            processor->process(silence, wetParameters);
            expect(allFinite(silence));
            expect(rms(silence, 0) == 0.0 && rms(silence, 1) == 0.0);

            processor->reset();
            juce::AudioBuffer<float> impulse(2, 2048);
            impulse.clear();
            impulse.setSample(0, 1, 0.5f);
            impulse.setSample(1, 1, -0.5f);
            const auto impulseParameters = type == std::string("Bitcrush")
                ? ParameterBlock { { 6.0, 24000.0, 0.0, 0.0, 1.0 } }
                : wetParameters;
            juce::AudioBuffer<float> impulseWarmup(2, 1024);
            impulseWarmup.clear();
            processor->process(impulseWarmup, impulseParameters);
            processor->reset();
            processor->process(impulse, impulseParameters);
            expect(allFinite(impulse));
            double impulsePeak = 0.0;
            for (int channel = 0; channel < impulse.getNumChannels(); ++channel)
                for (int frame = 0; frame < impulse.getNumSamples(); ++frame)
                    impulsePeak = std::max(impulsePeak,
                        std::abs(static_cast<double>(impulse.getSample(channel, frame))));
            expect(impulsePeak > 1.0e-5,
                   juce::String(type) + " impulse peak=" + juce::String(impulsePeak, 12));

            processor->reset();
            const ParameterBlock dryParameters = type == std::string("Filter")
                ? ParameterBlock { { 2.0, 900.0, 3.0, 0.0 } }
                : type == std::string("Bitcrush")
                    ? ParameterBlock { { 4.0, 1000.0, 1.0, 1.0, 0.0 } }
                    : ParameterBlock { { 24.0, 0.5, 2000.0, 0.0 } };
            juce::AudioBuffer<float> warmup(2, 2048);
            warmup.clear();
            processor->process(warmup, dryParameters);
            processor->reset();
            const auto input = sineBuffer(2, 1024, 48000.0, 440.0, 0.6);
            const auto output = renderChunked(*processor, input, dryParameters, 64);
            double maximumDifference = 0.0;
            for (int channel = 0; channel < input.getNumChannels(); ++channel)
                for (int frame = 0; frame < input.getNumSamples(); ++frame)
                    maximumDifference = std::max(maximumDifference,
                        std::abs(static_cast<double>(input.getSample(channel, frame)
                            - output.getSample(channel, frame))));
            expect(maximumDifference <= 1.0e-6);
        }

        beginTest("Silence, impulse, loud and non-finite samples stay finite for mono and stereo");
        for (const auto* type : { "Filter", "Bitcrush", "TapeSat" })
        {
            for (const int channels : { 1, 2 })
            {
                auto processor = fx::dsp::createModuleProcessor(type);
                processor->prepare(96000.0, channels);
                juce::AudioBuffer<float> signals(channels, 1024);
                signals.clear();
                signals.setSample(0, 0, 1.0f);
                for (int frame = 1; frame < signals.getNumSamples(); ++frame)
                    signals.setSample(0, frame, frame % 2 == 0 ? 1.0e30f : -1.0e30f);
                if (channels == 2)
                    for (int frame = 0; frame < signals.getNumSamples(); ++frame)
                        signals.setSample(1, frame, 0.25f * std::sin(static_cast<float>(frame) * 0.09f));
                const ParameterBlock params = type == std::string("Filter")
                    ? ParameterBlock { { 2.0, 8000.0, 12.0, 1.0 } }
                    : type == std::string("Bitcrush")
                        ? ParameterBlock { { 4.0, 48000.0, 1.0, 0.0, 1.0 } }
                        : ParameterBlock { { 24.0, -0.5, 20000.0, 1.0 } };
                const auto output = renderChunked(*processor, signals, params, 64);
                expect(allFinite(output));
                double peak = 0.0;
                for (int frame = 0; frame < output.getNumSamples(); ++frame)
                    for (int channel = 0; channel < channels; ++channel)
                        peak = std::max(peak, std::abs(static_cast<double>(output.getSample(channel, frame))));
                expect(peak <= 1.0e6);
            }
        }

        beginTest("Reset is deterministic and supported rates/block sizes preserve finite output");
        for (const double sampleRate : { 44100.0, 48000.0, 96000.0 })
            for (const int blockSize : { 32, 64, 256 })
                for (const auto* type : { "Filter", "Bitcrush", "TapeSat" })
                {
                    auto processor = fx::dsp::createModuleProcessor(type);
                    processor->prepare(sampleRate, 2);
                    juce::AudioBuffer<float> input = sineBuffer(2, 1024, sampleRate, 1000.0, 0.4);
                    if (type == std::string("Bitcrush"))
                        input.setSample(0, 0, 1.0f);
                    const ParameterBlock params = type == std::string("Filter")
                        ? ParameterBlock { { 1.0, 5000.0, 1.5, 0.8 } }
                        : type == std::string("Bitcrush")
                            ? ParameterBlock { { 8.0, 7000.0, 0.35, 0.0, 1.0 } }
                            : ParameterBlock { { 16.0, 0.1, 16000.0, 0.9 } };
                    juce::AudioBuffer<float> warmup(2, 1);
                    warmup.clear();
                    processor->process(warmup, params);
                    processor->reset();
                    const auto first = renderChunked(*processor, input, params, blockSize);
                    processor->reset();
                    const auto second = renderChunked(*processor, input, params, blockSize);
                    expect(allFinite(first) && allFinite(second));
                    double maximumDifference = 0.0;
                    for (int channel = 0; channel < first.getNumChannels(); ++channel)
                        for (int frame = 0; frame < first.getNumSamples(); ++frame)
                            maximumDifference = std::max(maximumDifference,
                                std::abs(static_cast<double>(first.getSample(channel, frame)
                                    - second.getSample(channel, frame))));
                    expect(maximumDifference <= 1.0e-6);
                }
    }
};
}

juce::UnitTest* getFxModuleTest()
{
    static FxModuleTests test;
    return &test;
}
