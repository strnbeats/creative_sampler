#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <array>
#include <vector>

struct BasicFxParameters
{
    float tone = 1.0f;   // 0..1: low-pass cutoff 400 Hz .. 18 kHz
    float drive = 0.0f;  // 0..1: normalized soft saturation
    float echo = 0.0f;   // 0..1: fixed-time feedback echo send
    float blend = 0.0f;  // 0..1: processed signal amount
};

struct BasicFxPreset
{
    const char* id;
    const char* name;
    BasicFxParameters values;
};

inline constexpr std::array<BasicFxPreset, 4> basicFxPresets {{
    { "clean", "Clean", { 1.0f, 0.0f, 0.0f, 0.0f } },
    { "warm", "Warm Tape", { 0.62f, 0.18f, 0.05f, 0.72f } },
    { "dream", "Soft Space", { 0.78f, 0.04f, 0.62f, 0.68f } },
    { "crush", "Crushed", { 0.48f, 0.82f, 0.12f, 0.78f } },
}};

// Small, allocation-free-after-prepare master effect for the Basic performance surface.
// All state belongs to the audio thread; controls are supplied as a block snapshot.
class BasicFxProcessor final
{
public:
    void prepare(double sampleRate, int maximumChannels);
    void reset() noexcept;
    void process(juce::AudioBuffer<float>& buffer, BasicFxParameters parameters) noexcept;

private:
    double rate = 44100.0;
    std::array<float, 2> filterState {};
    std::array<std::vector<float>, 2> delay;
    std::size_t delayWrite = 0;
    juce::SmoothedValue<float> alphaSmoother;
    juce::SmoothedValue<float> gainSmoother;
    juce::SmoothedValue<float> echoSmoother;
    juce::SmoothedValue<float> blendSmoother;
};
