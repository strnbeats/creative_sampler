#include "../src/dsp/BasicFxProcessor.h"
#include <cmath>

juce::UnitTest* getBasicFxProcessorTest();

namespace
{
class BasicFxProcessorTests final : public juce::UnitTest
{
public:
    BasicFxProcessorTests() : UnitTest("Basic FX Processor", "DSP") {}

    void runTest() override
    {
        beginTest("Zero blend is an exact clean bypass");
        {
            BasicFxProcessor fx;
            fx.prepare(48000.0, 2);
            juce::AudioBuffer<float> audio(2, 256);
            for (int channel = 0; channel < 2; ++channel)
                for (int frame = 0; frame < audio.getNumSamples(); ++frame)
                    audio.setSample(channel, frame, std::sin(static_cast<float>(frame) * 0.1f));
            juce::AudioBuffer<float> original(audio);
            fx.process(audio, {});
            for (int channel = 0; channel < audio.getNumChannels(); ++channel)
                for (int frame = 0; frame < audio.getNumSamples(); ++frame)
                    expectWithinAbsoluteError(audio.getSample(channel, frame),
                                              original.getSample(channel, frame), 0.0f);
        }

        beginTest("Active controls process mono and stereo without changing buffer geometry");
        for (const int channels : { 1, 2 })
        {
            BasicFxProcessor fx;
            fx.prepare(48000.0, channels);
            juce::AudioBuffer<float> audio(channels, 512);
            for (int channel = 0; channel < channels; ++channel)
                for (int frame = 0; frame < audio.getNumSamples(); ++frame)
                    audio.setSample(channel, frame, frame == 0 ? 1.0f : 0.0f);
            fx.process(audio, { 0.35f, 0.7f, 0.6f, 1.0f });
            expectEquals(audio.getNumChannels(), channels);
            expectEquals(audio.getNumSamples(), 512);
            bool changed = false;
            for (int channel = 0; channel < channels; ++channel)
                for (int frame = 0; frame < audio.getNumSamples(); ++frame)
                    changed = changed || std::abs(audio.getSample(channel, frame)) > 1.0e-5f;
            expect(changed);
        }

        beginTest("Tone and drive parameters produce distinct processed audio");
        {
            juce::AudioBuffer<float> input(1, 4096);
            for (int frame = 0; frame < input.getNumSamples(); ++frame)
                input.setSample(0, frame, 0.7f * std::sin(2.0f * juce::MathConstants<float>::pi
                    * 900.0f * static_cast<float>(frame) / 48000.0f));
            juce::AudioBuffer<float> dark(input), brightDriven(input);
            BasicFxProcessor darkFx, brightFx;
            darkFx.prepare(48000.0, 1);
            brightFx.prepare(48000.0, 1);
            darkFx.process(dark, { 0.0f, 0.0f, 0.0f, 1.0f });
            brightFx.process(brightDriven, { 1.0f, 0.8f, 0.0f, 1.0f });
            float difference = 0.0f;
            for (int frame = 0; frame < input.getNumSamples(); ++frame)
                difference += std::abs(dark.getSample(0, frame) - brightDriven.getSample(0, frame));
            expect(difference > 1.0f);
        }

        beginTest("Echo control creates a delayed repeat while zero echo stays dry of repeats");
        {
            constexpr int frames = 15000;
            juce::AudioBuffer<float> input(1, frames);
            input.clear();
            input.setSample(0, 0, 1.0f);
            juce::AudioBuffer<float> noEcho(input), withEcho(input);
            BasicFxProcessor dryFx, echoFx;
            dryFx.prepare(48000.0, 1);
            echoFx.prepare(48000.0, 1);
            dryFx.process(noEcho, { 1.0f, 0.0f, 0.0f, 1.0f });
            echoFx.process(withEcho, { 1.0f, 0.0f, 1.0f, 1.0f });
            const auto delayedFrame = static_cast<int>(std::round(48000.0 * 0.28));
            expect(std::abs(noEcho.getSample(0, delayedFrame)) < 1.0e-6f);
            expect(std::abs(withEcho.getSample(0, delayedFrame)) > 1.0e-4f);
        }
    }
};
}

juce::UnitTest* getBasicFxProcessorTest()
{
    static BasicFxProcessorTests test;
    return &test;
}
