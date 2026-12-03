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
    }
};
}

juce::UnitTest* getBasicFxProcessorTest()
{
    static BasicFxProcessorTests test;
    return &test;
}
