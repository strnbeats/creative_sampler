#include "FxModules.h"
#include "FxEngineSchema.h"
#include "BasicFxProcessor.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>

namespace fx::dsp
{
namespace
{
constexpr int maximumChannels = 2;
constexpr double defaultSampleRate = 44100.0;
constexpr float safetyLimit = 1.0e6f;

double finiteClamp(double value, double minimum, double maximum, double fallback) noexcept
{
    return std::isfinite(value) ? std::clamp(value, minimum, maximum) : fallback;
}

float finiteSample(float sample) noexcept
{
    return std::isfinite(sample) ? std::clamp(sample, -safetyLimit, safetyLimit) : 0.0f;
}

double validSampleRate(double sampleRate) noexcept
{
    return std::isfinite(sampleRate) && sampleRate >= 2000.0
        ? std::min(sampleRate, 768000.0) : defaultSampleRate;
}

int validChannels(int channels) noexcept
{
    return std::clamp(channels, 1, maximumChannels);
}

double equalPowerDry(double mix) noexcept
{
    return std::sqrt(std::max(0.0, 1.0 - mix));
}

double equalPowerWet(double mix) noexcept
{
    return std::sqrt(std::max(0.0, mix));
}

enum class FilterMode : int { lowPass = 0, highPass = 1, bandPass = 2, notch = 3 };

class LegacyBasicModule final : public ModuleProcessor
{
public:
    void prepare(double sampleRate, int channels) override
    {
        processor.prepare(sampleRate, channels);
    }
    void reset() noexcept override { processor.reset(); }
    void process(juce::AudioBuffer<float>& buffer, const ParameterBlock& parameters) noexcept override
    {
        processor.process(buffer, { static_cast<float>(parameters.values[0]),
                                    static_cast<float>(parameters.values[1]),
                                    static_cast<float>(parameters.values[2]),
                                    static_cast<float>(parameters.values[3]) });
    }
private:
    BasicFxProcessor processor;
};

struct FilterChannelState
{
    double integrator1 = 0.0;
    double integrator2 = 0.0;
};

class FilterProcessor final : public ModuleProcessor
{
public:
    void prepare(double sampleRate, int channels) override
    {
        rate = validSampleRate(sampleRate);
        preparedChannels = validChannels(channels);
        gSmoother.reset(rate, 0.005);
        qSmoother.reset(rate, 0.005);
        mixSmoother.reset(rate, 0.005);
        modeCrossfade.reset(rate, 0.005);
        targetParameters = { 0.0, 20000.0, 0.707, 1.0 };
        const auto initialCutoff = std::min(20000.0, rate * 0.45);
        const auto initialG = std::tan(juce::MathConstants<double>::pi * initialCutoff / rate);
        gSmoother.setCurrentAndTargetValue(initialG);
        qSmoother.setCurrentAndTargetValue(0.707);
        mixSmoother.setCurrentAndTargetValue(1.0);
        modeFrom = modeTo = FilterMode::lowPass;
        modeCrossfade.setCurrentAndTargetValue(1.0);
        reset();
    }

    void reset() noexcept override
    {
        channelState = {};
        const auto cutoff = std::min(targetParameters[1], rate * 0.45);
        gSmoother.setCurrentAndTargetValue(std::tan(juce::MathConstants<double>::pi * cutoff / rate));
        qSmoother.setCurrentAndTargetValue(targetParameters[2]);
        mixSmoother.setCurrentAndTargetValue(targetParameters[3]);
        modeFrom = modeTo = static_cast<FilterMode>(static_cast<int>(targetParameters[0]));
        modeCrossfade.setCurrentAndTargetValue(1.0);
    }

    void process(juce::AudioBuffer<float>& buffer, const ParameterBlock& block) noexcept override
    {
        if (preparedChannels == 0 || buffer.getNumChannels() <= 0
            || buffer.getNumChannels() > preparedChannels)
            return;

        const auto modeValue = finiteClamp(block.values[0], 0.0, 3.0, 0.0);
        const auto roundedMode = static_cast<int>(std::lround(modeValue));
        const auto cutoff = std::min(finiteClamp(block.values[1], 20.0, 20000.0, 20000.0), rate * 0.45);
        const auto resonance = finiteClamp(block.values[2], 0.5, 12.0, 0.707);
        const auto mix = finiteClamp(block.values[3], 0.0, 1.0, 1.0);
        targetParameters = { static_cast<double>(roundedMode), cutoff, resonance, mix };
        gSmoother.setTargetValue(std::tan(juce::MathConstants<double>::pi * cutoff / rate));
        qSmoother.setTargetValue(resonance);
        mixSmoother.setTargetValue(mix);

        const auto requestedMode = static_cast<FilterMode>(roundedMode);
        if (requestedMode != modeTo)
        {
            modeFrom = modeTo;
            modeTo = requestedMode;
            modeCrossfade.setCurrentAndTargetValue(0.0);
            modeCrossfade.setTargetValue(1.0);
        }

        for (int frame = 0; frame < buffer.getNumSamples(); ++frame)
        {
            const auto g = gSmoother.getNextValue();
            const auto q = qSmoother.getNextValue();
            const auto k = 1.0 / q;
            const auto a1 = 1.0 / (1.0 + g * (g + k));
            const auto a2 = g * a1;
            const auto a3 = g * a2;
            const auto modeBlend = modeCrossfade.getNextValue();
            const auto frameMix = mixSmoother.getNextValue();
            const auto dryGain = equalPowerDry(frameMix);
            const auto wetGain = equalPowerWet(frameMix);

            for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
            {
                const auto input = static_cast<double>(finiteSample(buffer.getSample(channel, frame)));
                auto& state = channelState[static_cast<std::size_t>(channel)];
                const auto v3 = input - state.integrator2;
                const auto v1 = a1 * state.integrator1 + a2 * v3;
                const auto v2 = state.integrator2 + a2 * state.integrator1 + a3 * v3;
                state.integrator1 = 2.0 * v1 - state.integrator1;
                state.integrator2 = 2.0 * v2 - state.integrator2;
                const auto highPass = input - k * v1 - v2;
                const auto outputs = std::array<double, 4> { v2, highPass, v1, v2 + highPass };
                const auto from = outputs[static_cast<std::size_t>(modeFrom)];
                const auto to = outputs[static_cast<std::size_t>(modeTo)];
                const auto wet = from + (to - from) * modeBlend;
                const auto result = input * dryGain + wet * wetGain;
                const auto safeResult = std::isfinite(result)
                    ? std::clamp(result, -static_cast<double>(safetyLimit), static_cast<double>(safetyLimit))
                    : 0.0;
                buffer.setSample(channel, frame, static_cast<float>(safeResult));
            }
        }
    }

private:
    double rate = defaultSampleRate;
    int preparedChannels = 0;
    std::array<FilterChannelState, maximumChannels> channelState {};
    std::array<double, 4> targetParameters { 0.0, 20000.0, 0.707, 1.0 };
    juce::SmoothedValue<double, juce::ValueSmoothingTypes::Multiplicative> gSmoother;
    juce::SmoothedValue<double> qSmoother;
    juce::SmoothedValue<double> mixSmoother;
    juce::SmoothedValue<double> modeCrossfade;
    FilterMode modeFrom = FilterMode::lowPass;
    FilterMode modeTo = FilterMode::lowPass;
};

std::uint32_t nextRandom(std::uint32_t& state) noexcept
{
    state ^= state << 13;
    state ^= state >> 17;
    state ^= state << 5;
    return state;
}

double uniformRandom(std::uint32_t& state) noexcept
{
    return static_cast<double>(nextRandom(state)) / static_cast<double>(std::numeric_limits<std::uint32_t>::max());
}

struct BitcrushChannelState
{
    double phase = 0.0;
    double jitterScale = 1.0;
    float heldSample = 0.0f;
    std::uint32_t randomState = 0x9e3779b9u;
};

class BitcrushProcessor final : public ModuleProcessor
{
public:
    void prepare(double sampleRate, int channels) override
    {
        rate = validSampleRate(sampleRate);
        preparedChannels = validChannels(channels);
        bitDepth.reset(rate, 0.010);
        holdRate.reset(rate, 0.010);
        jitter.reset(rate, 0.005);
        dither.reset(rate, 0.005);
        mix.reset(rate, 0.005);
        for (std::size_t index = 0; index < quantizerLevels.size(); ++index)
            quantizerLevels[index] = std::exp2(static_cast<double>(index + 3));
        targetParameters = { 24.0, std::min(48000.0, rate * 0.5), 0.0, 0.0, 1.0 };
        setSmoothersToTargets();
        reset();
    }

    void reset() noexcept override
    {
        const std::array<std::uint32_t, maximumChannels> seeds { 0x243f6a88u, 0xb7e15162u };
        for (std::size_t channel = 0; channel < channelState.size(); ++channel)
            channelState[channel] = { 0.0, 1.0, 0.0f, seeds[channel] };
        setSmoothersToTargets();
    }

    void process(juce::AudioBuffer<float>& buffer, const ParameterBlock& block) noexcept override
    {
        if (preparedChannels == 0 || buffer.getNumChannels() <= 0
            || buffer.getNumChannels() > preparedChannels)
            return;
        targetParameters[0] = finiteClamp(block.values[0], 4.0, 24.0, 24.0);
        const auto maximumHoldRate = std::min(48000.0, rate * 0.5);
        targetParameters[1] = finiteClamp(block.values[1], 1000.0, maximumHoldRate,
                                          maximumHoldRate);
        targetParameters[2] = finiteClamp(block.values[2], 0.0, 1.0, 0.0);
        targetParameters[3] = finiteClamp(block.values[3], 0.0, 1.0, 0.0);
        targetParameters[4] = finiteClamp(block.values[4], 0.0, 1.0, 1.0);
        bitDepth.setTargetValue(targetParameters[0]);
        holdRate.setTargetValue(targetParameters[1]);
        jitter.setTargetValue(targetParameters[2]);
        dither.setTargetValue(targetParameters[3]);
        mix.setTargetValue(targetParameters[4]);

        for (int frame = 0; frame < buffer.getNumSamples(); ++frame)
        {
            const auto depth = bitDepth.getNextValue();
            const auto depthIndex = std::clamp(depth - 4.0, 0.0, 20.0);
            const auto lowerIndex = static_cast<std::size_t>(depthIndex);
            const auto fraction = depthIndex - static_cast<double>(lowerIndex);
            const auto upperIndex = std::min(lowerIndex + 1, quantizerLevels.size() - 1);
            const auto levels = quantizerLevels[lowerIndex]
                + (quantizerLevels[upperIndex] - quantizerLevels[lowerIndex]) * fraction;
            const auto frameRate = holdRate.getNextValue();
            const auto frameJitter = jitter.getNextValue();
            const auto frameDither = dither.getNextValue();
            const auto frameMix = mix.getNextValue();
            const auto dryGain = equalPowerDry(frameMix);
            const auto wetGain = equalPowerWet(frameMix);
            for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
            {
                auto& state = channelState[static_cast<std::size_t>(channel)];
                const auto input = finiteSample(buffer.getSample(channel, frame));
                auto advance = (frameRate / rate) * state.jitterScale;
                if (!std::isfinite(advance)) advance = 1.0;
                state.phase += std::clamp(advance, 0.0, 2.0);
                if (state.phase >= 1.0)
                {
                    state.phase -= std::floor(state.phase);
                    state.heldSample = input;
                    state.jitterScale = 1.0 + (uniformRandom(state.randomState) * 2.0 - 1.0)
                        * 0.25 * frameJitter;
                }

                auto quantizerInput = static_cast<double>(state.heldSample);
                if (frameDither > 0.0)
                {
                    const auto triangular = uniformRandom(state.randomState) - uniformRandom(state.randomState);
                    quantizerInput += triangular * frameDither / levels;
                }
                auto crushed = std::round(quantizerInput * levels) / levels;
                if (!std::isfinite(crushed)) crushed = 0.0;
                const auto result = static_cast<double>(input) * dryGain + crushed * wetGain;
                const auto safeResult = std::isfinite(result)
                    ? std::clamp(result, -static_cast<double>(safetyLimit), static_cast<double>(safetyLimit))
                    : 0.0;
                buffer.setSample(channel, frame, static_cast<float>(safeResult));
            }
        }
    }

private:
    void setSmoothersToTargets() noexcept
    {
        bitDepth.setCurrentAndTargetValue(targetParameters[0]);
        holdRate.setCurrentAndTargetValue(targetParameters[1]);
        jitter.setCurrentAndTargetValue(targetParameters[2]);
        dither.setCurrentAndTargetValue(targetParameters[3]);
        mix.setCurrentAndTargetValue(targetParameters[4]);
    }

    double rate = defaultSampleRate;
    int preparedChannels = 0;
    std::array<BitcrushChannelState, maximumChannels> channelState {};
    std::array<double, 5> targetParameters { 24.0, 44100.0, 0.0, 0.0, 1.0 };
    std::array<double, 21> quantizerLevels {};
    juce::SmoothedValue<double> bitDepth, holdRate, jitter, dither, mix;
};

struct FirHistory
{
    std::array<double, 31> samples {};
    std::size_t writeIndex = 0;

    void reset() noexcept { samples.fill(0.0); writeIndex = 0; }

    double process(double input, const std::array<double, 31>& coefficients) noexcept
    {
        samples[writeIndex] = input;
        double output = 0.0;
        auto index = writeIndex;
        for (std::size_t tap = 0; tap < samples.size(); ++tap)
        {
            output += coefficients[tap] * samples[index];
            index = index == 0 ? samples.size() - 1 : index - 1;
        }
        writeIndex = (writeIndex + 1) % samples.size();
        return output;
    }
};

struct TapeChannelState
{
    FirHistory upsample;
    FirHistory downsample;
    double previousPreEmphasis = 0.0;
    double toneState = 0.0;
};

class TapeSatProcessor final : public ModuleProcessor
{
public:
    void prepare(double sampleRate, int channels) override
    {
        rate = validSampleRate(sampleRate);
        preparedChannels = validChannels(channels);
        createHalfBandCoefficients();
        driveDb.reset(rate, 0.010);
        gain.reset(rate, 0.010);
        bias.reset(rate, 0.010);
        toneAlpha.reset(rate, 0.020);
        mix.reset(rate, 0.020);
        targetParameters = { 0.0, 0.0, 20000.0, 1.0 };
        setSmoothersToTargets();
        reset();
    }

    void reset() noexcept override
    {
        channelState = {};
        setSmoothersToTargets();
    }

    int latencySamples() const noexcept override { return 15; }

    void process(juce::AudioBuffer<float>& buffer, const ParameterBlock& block) noexcept override
    {
        if (preparedChannels == 0 || buffer.getNumChannels() <= 0
            || buffer.getNumChannels() > preparedChannels)
            return;
        targetParameters[0] = finiteClamp(block.values[0], 0.0, 24.0, 0.0);
        targetParameters[1] = finiteClamp(block.values[1], -0.5, 0.5, 0.0);
        targetParameters[2] = std::min(finiteClamp(block.values[2], 2000.0, 20000.0, 20000.0), rate * 0.45);
        targetParameters[3] = finiteClamp(block.values[3], 0.0, 1.0, 1.0);
        driveDb.setTargetValue(targetParameters[0]);
        gain.setTargetValue(std::pow(10.0, targetParameters[0] / 20.0));
        bias.setTargetValue(targetParameters[1]);
        const auto highRate = rate * 2.0;
        const auto cutoff = std::min(targetParameters[2], rate * 0.45);
        toneAlpha.setTargetValue(1.0 - std::exp(-2.0 * juce::MathConstants<double>::pi * cutoff / highRate));
        mix.setTargetValue(targetParameters[3]);

        for (int frame = 0; frame < buffer.getNumSamples(); ++frame)
        {
            const auto drive = driveDb.getNextValue();
            const auto frameGain = gain.getNextValue();
            const auto biasValue = bias.getNextValue();
            const auto alpha = toneAlpha.getNextValue();
            const auto frameMix = mix.getNextValue();
            const auto dryGain = equalPowerDry(frameMix);
            const auto wetGain = equalPowerWet(frameMix);
            const auto driveAmount = drive / 24.0;
            const auto preEmphasis = 0.22 * driveAmount;
            for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
            {
                auto& state = channelState[static_cast<std::size_t>(channel)];
                const auto input = static_cast<double>(finiteSample(buffer.getSample(channel, frame)));
                const auto upEven = state.upsample.process(input * 2.0, coefficients);
                const auto upOdd = state.upsample.process(0.0, coefficients);
                const auto shapedEven = saturateAndRecover(upEven, state, frameGain, biasValue,
                                                           driveAmount, preEmphasis, alpha);
                const auto shapedOdd = saturateAndRecover(upOdd, state, frameGain, biasValue,
                                                          driveAmount, preEmphasis, alpha);
                const auto downEven = state.downsample.process(shapedEven, coefficients);
                (void) state.downsample.process(shapedOdd, coefficients);
                const auto result = input * dryGain + downEven * wetGain;
                const auto safeResult = std::isfinite(result)
                    ? std::clamp(result, -static_cast<double>(safetyLimit), static_cast<double>(safetyLimit))
                    : 0.0;
                buffer.setSample(channel, frame, static_cast<float>(safeResult));
            }
        }
    }

private:
    double saturateAndRecover(double input, TapeChannelState& state, double driveGain, double biasValue,
                              double driveAmount, double preEmphasis, double alpha) noexcept
    {
        const auto pre = input + preEmphasis * (input - state.previousPreEmphasis);
        state.previousPreEmphasis = input;
        const auto biasDc = std::tanh(driveGain * biasValue);
        const auto biasedClip = std::tanh(driveGain * (pre + biasValue)) - biasDc;
        const auto normalization = 1.0 + 0.5 * std::abs(biasDc);
        const auto clipped = std::clamp(biasedClip / normalization, -2.0, 2.0);
        const auto saturated = pre + driveAmount * (clipped - pre);
        state.toneState += alpha * (saturated - state.toneState);
        return std::isfinite(state.toneState) ? state.toneState : 0.0;
    }

    void createHalfBandCoefficients() noexcept
    {
        double sum = 0.0;
        for (int index = 0; index < static_cast<int>(coefficients.size()); ++index)
        {
            const auto offset = index - 15;
            double ideal = 0.5;
            if (offset != 0)
            {
                if (offset % 2 == 0)
                    ideal = 0.0;
                else
                {
                    const auto x = 0.5 * static_cast<double>(offset);
                    ideal = 0.5 * std::sin(juce::MathConstants<double>::pi * x)
                        / (juce::MathConstants<double>::pi * x);
                }
            }
            const auto position = static_cast<double>(index) / 30.0;
            const auto window = 0.42 - 0.5 * std::cos(2.0 * juce::MathConstants<double>::pi * position)
                + 0.08 * std::cos(4.0 * juce::MathConstants<double>::pi * position);
            coefficients[static_cast<std::size_t>(index)] = ideal * window;
            sum += coefficients[static_cast<std::size_t>(index)];
        }
        if (std::isfinite(sum) && std::abs(sum) > 1.0e-12)
            for (auto& coefficient : coefficients) coefficient /= sum;
    }

    void setSmoothersToTargets() noexcept
    {
        driveDb.setCurrentAndTargetValue(targetParameters[0]);
        gain.setCurrentAndTargetValue(std::pow(10.0, targetParameters[0] / 20.0));
        bias.setCurrentAndTargetValue(targetParameters[1]);
        const auto cutoff = std::min(targetParameters[2], rate * 0.45);
        toneAlpha.setCurrentAndTargetValue(1.0 - std::exp(-2.0 * juce::MathConstants<double>::pi
            * cutoff / (rate * 2.0)));
        mix.setCurrentAndTargetValue(targetParameters[3]);
    }

    double rate = defaultSampleRate;
    int preparedChannels = 0;
    std::array<double, 31> coefficients {};
    std::array<TapeChannelState, maximumChannels> channelState {};
    std::array<double, 4> targetParameters { 0.0, 0.0, 20000.0, 1.0 };
    juce::SmoothedValue<double> driveDb, gain, bias, toneAlpha, mix;
};
} // namespace

std::unique_ptr<ModuleProcessor> createModuleProcessor(const std::string& effectType)
{
    if (effectType == "legacy-basic") return std::make_unique<LegacyBasicModule>();
    if (effectType == "Filter") return std::make_unique<FilterProcessor>();
    if (effectType == "Bitcrush") return std::make_unique<BitcrushProcessor>();
    if (effectType == "TapeSat") return std::make_unique<TapeSatProcessor>();
    return createStatefulModuleProcessor(effectType);
}

bool makeParameterBlock(const fx::Node& node, ParameterBlock& result)
{
    const auto* effect = fx::findEffect(node.effectType);
    if (effect == nullptr || !effect->processorImplemented
        || effect->parameters.size() > result.values.size())
        return false;
    fx::ChainState singleNode;
    singleNode.presetId = "offline-module";
    singleNode.nodes.push_back(node);
    if (!fx::validate(singleNode).valid())
        return false;

    ParameterBlock prepared;
    for (std::size_t index = 0; index < effect->parameters.size(); ++index)
    {
        const auto& spec = effect->parameters[index];
        const auto value = std::find_if(node.parameters.begin(), node.parameters.end(),
            [&spec](const auto& candidate) { return candidate.id == spec.id; });
        if (value == node.parameters.end())
            return false;
        prepared.values[index] = value->value;
    }
    result = prepared;
    return true;
}

} // namespace fx::dsp
