#include "BasicFxProcessor.h"
#include <algorithm>
#include <cmath>

void BasicFxProcessor::prepare(double sampleRate, int maximumChannels)
{
    rate = std::isfinite(sampleRate) && sampleRate > 1000.0 ? sampleRate : 44100.0;
    const auto delayFrames = static_cast<std::size_t>(std::max(1.0, std::round(rate * 0.28)));
    for (int channel = 0; channel < static_cast<int>(delay.size()); ++channel)
        delay[static_cast<std::size_t>(channel)].assign(delayFrames, 0.0f);
    (void) maximumChannels; // The plugin's supported layouts are mono and stereo.
    alphaSmoother.reset(rate, 0.01);
    gainSmoother.reset(rate, 0.01);
    echoSmoother.reset(rate, 0.01);
    blendSmoother.reset(rate, 0.01);
    alphaSmoother.setCurrentAndTargetValue(0.95f);
    gainSmoother.setCurrentAndTargetValue(1.0f);
    echoSmoother.setCurrentAndTargetValue(0.0f);
    blendSmoother.setCurrentAndTargetValue(0.0f);
    reset();
}

void BasicFxProcessor::reset() noexcept
{
    filterState.fill(0.0f);
    for (auto& channel : delay)
        std::fill(channel.begin(), channel.end(), 0.0f);
    delayWrite = 0;
}

void BasicFxProcessor::process(juce::AudioBuffer<float>& buffer, BasicFxParameters parameters) noexcept
{
    const auto tone = juce::jlimit(0.0f, 1.0f, parameters.tone);
    const auto drive = juce::jlimit(0.0f, 1.0f, parameters.drive);
    const auto echo = juce::jlimit(0.0f, 1.0f, parameters.echo);
    const auto blend = juce::jlimit(0.0f, 1.0f, parameters.blend);
    if (buffer.getNumChannels() <= 0 || delay[0].empty())
        return;

    const auto cutoff = 400.0 * std::pow(45.0, static_cast<double>(tone));
    const auto targetAlpha = static_cast<float>(1.0 - std::exp(-2.0 * juce::MathConstants<double>::pi
                                                          * std::min(cutoff, rate * 0.45) / rate));
    alphaSmoother.setTargetValue(targetAlpha);
    gainSmoother.setTargetValue(1.0f + drive * 14.0f);
    echoSmoother.setTargetValue(echo);
    blendSmoother.setTargetValue(blend);
    const auto delayLength = delay[0].size();
    const auto channels = std::min(2, buffer.getNumChannels());
    for (int frame = 0; frame < buffer.getNumSamples(); ++frame)
    {
        const auto alpha = alphaSmoother.getNextValue();
        const auto gain = gainSmoother.getNextValue();
        const auto frameEcho = echoSmoother.getNextValue();
        const auto frameBlend = blendSmoother.getNextValue();
        std::array<float, 2> echoes {};
        for (int channel = 0; channel < channels; ++channel)
        {
            auto& line = delay[static_cast<std::size_t>(channel)];
            echoes[static_cast<std::size_t>(channel)] = line[delayWrite];
            auto input = buffer.getSample(channel, frame);
            auto& state = filterState[static_cast<std::size_t>(channel)];
            state += alpha * (input - state);
            const auto normalizer = std::tanh(gain);
            const auto clipped = std::tanh(state * gain) / normalizer;
            const auto driveAmount = juce::jlimit(0.0f, 1.0f, (gain - 1.0f) / 14.0f);
            const auto saturated = state + driveAmount * (clipped - state);
            const auto wet = saturated * (1.0f - frameEcho * 0.45f)
                + echoes[static_cast<std::size_t>(channel)] * frameEcho;
            buffer.setSample(channel, frame, input * (1.0f - frameBlend) + wet * frameBlend);
        }
        for (int channel = 0; channel < channels; ++channel)
        {
            auto& line = delay[static_cast<std::size_t>(channel)];
            const auto input = buffer.getSample(channel, frame);
            line[delayWrite] = input + echoes[static_cast<std::size_t>(channel)] * frameEcho * 0.42f;
        }
        delayWrite = (delayWrite + 1) % delayLength;
    }
}
