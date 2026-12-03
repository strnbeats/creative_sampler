#include "FxModules.h"
#include "FxEngineSchema.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <vector>

namespace fx::dsp
{
namespace
{
constexpr double fallbackRate = 44100.0;
constexpr double maximumPreparedRate = 768000.0;
constexpr float safetyLimit = 1.0e6f;
constexpr double twoPi = 6.283185307179586476925286766559;

double clampFinite(double value, double minimum, double maximum, double fallback) noexcept
{
    return std::isfinite(value) ? std::clamp(value, minimum, maximum) : fallback;
}

double prepareRate(double rate) noexcept
{
    return std::isfinite(rate) && rate >= 2000.0
        ? std::min(rate, maximumPreparedRate) : fallbackRate;
}

bool parameterChanged(double value, double previous) noexcept
{
    const auto tolerance = 1.0e-12 * std::max({ 1.0, std::abs(value), std::abs(previous) });
    return !std::isfinite(previous) || std::abs(value - previous) > tolerance;
}

float safeInput(float value) noexcept
{
    return std::isfinite(value) ? std::clamp(value, -safetyLimit, safetyLimit) : 0.0f;
}

std::size_t positiveModulo(std::int64_t value, std::size_t size) noexcept
{
    const auto signedSize = static_cast<std::int64_t>(size);
    const auto remainder = value % signedSize;
    return static_cast<std::size_t>(remainder < 0 ? remainder + signedSize : remainder);
}

double readLinear(const std::vector<float>& ring, std::size_t writeIndex,
                  std::size_t validFrames, double delayFrames) noexcept
{
    if (ring.empty() || !std::isfinite(delayFrames) || delayFrames < 1.0
        || delayFrames > static_cast<double>(validFrames))
        return 0.0;
    const auto position = static_cast<double>(writeIndex) - delayFrames;
    const auto floorPosition = std::floor(position);
    const auto fraction = position - floorPosition;
    const auto first = positiveModulo(static_cast<std::int64_t>(floorPosition), ring.size());
    const auto second = (first + 1) % ring.size();
    return static_cast<double>(ring[first])
        + (static_cast<double>(ring[second]) - ring[first]) * fraction;
}

double readCubic(const std::vector<float>& ring, std::size_t writeIndex,
                 std::size_t validFrames, double delayFrames) noexcept
{
    if (ring.empty() || !std::isfinite(delayFrames) || delayFrames < 2.0
        || delayFrames + 2.0 > static_cast<double>(validFrames))
        return 0.0;
    const auto position = static_cast<double>(writeIndex) - delayFrames;
    const auto base = static_cast<std::int64_t>(std::floor(position));
    const auto t = position - static_cast<double>(base);
    const auto y0 = static_cast<double>(ring[positiveModulo(base - 1, ring.size())]);
    const auto y1 = static_cast<double>(ring[positiveModulo(base, ring.size())]);
    const auto y2 = static_cast<double>(ring[positiveModulo(base + 1, ring.size())]);
    const auto y3 = static_cast<double>(ring[positiveModulo(base + 2, ring.size())]);
    const auto a = -0.5 * y0 + 1.5 * y1 - 1.5 * y2 + 0.5 * y3;
    const auto b = y0 - 2.5 * y1 + 2.0 * y2 - 0.5 * y3;
    const auto c = -0.5 * y0 + 0.5 * y2;
    return ((a * t + b) * t + c) * t + y1;
}

double dryGain(double mix) noexcept { return std::sqrt(std::max(0.0, 1.0 - mix)); }
double wetGain(double mix) noexcept { return std::sqrt(std::max(0.0, mix)); }

class DelayProcessor final : public ModuleProcessor
{
public:
    void prepare(double sampleRate, int channels) override
    {
        rate = prepareRate(sampleRate);
        preparedChannels = std::clamp(channels, 1, 2);
        const auto capacity = static_cast<std::size_t>(std::ceil(rate * 2.0)) + 8;
        for (auto& ring : rings) ring.assign(capacity, 0.0f);
        toneState.fill(0.0);
        feedbackState.fill(0.0);
        writeIndex = validFrames = 0;
        feedback.reset(rate, 0.010);
        toneAlpha.reset(rate, 0.010);
        width.reset(rate, 0.010);
        mix.reset(rate, 0.010);
        target = { 280.0, 0.2, 10000.0, 0.0, 1.0, 1.0 };
        cachedToneHz = -1.0;
        currentTap = target[0] * rate * 0.001;
        previousTap = currentTap;
        transitionRemaining = transitionLength = 0;
        setTargets();
        reset();
    }

    void reset() noexcept override
    {
        writeIndex = validFrames = 0;
        toneState.fill(0.0);
        feedbackState.fill(0.0);
        currentTap = clampFinite(target[0], 10.0, 2000.0, 280.0) * rate * 0.001;
        previousTap = currentTap;
        transitionRemaining = transitionLength = 0;
        setTargets();
    }

    void process(juce::AudioBuffer<float>& buffer, const ParameterBlock& block) noexcept override
    {
        if (preparedChannels == 0 || buffer.getNumChannels() <= 0
            || buffer.getNumChannels() > preparedChannels || rings[0].empty()) return;
        target[0] = clampFinite(block.values[0], 10.0, 2000.0, 280.0);
        target[1] = clampFinite(block.values[1], 0.0, 0.9, 0.2);
        target[2] = clampFinite(block.values[2], 200.0, 18000.0, 10000.0);
        target[3] = std::round(clampFinite(block.values[3], 0.0, 1.0, 0.0));
        target[4] = clampFinite(block.values[4], 0.0, 1.0, 1.0);
        target[5] = clampFinite(block.values[5], 0.0, 1.0, 1.0);
        setTargets();

        const auto requestedTap = std::clamp(target[0] * rate * 0.001, 1.0,
            static_cast<double>(rings[0].size() - 3));
        if (std::abs(requestedTap - currentTap) > 0.5)
        {
            if (transitionRemaining > 0)
            {
                const auto blend = 1.0 - static_cast<double>(transitionRemaining) / transitionLength;
                previousTap += (currentTap - previousTap) * blend;
            }
            else previousTap = currentTap;
            currentTap = requestedTap;
            transitionLength = transitionRemaining = std::max(1, static_cast<int>(std::lround(rate * 0.030)));
        }

        for (int frame = 0; frame < buffer.getNumSamples(); ++frame)
        {
            const auto tap = std::clamp(currentTap, 1.0, static_cast<double>(rings[0].size() - 3));
            const auto feedbackAmount = feedback.getNextValue();
            const auto frameToneAlpha = toneAlpha.getNextValue();
            const auto stereoWidth = width.getNextValue();
            const auto frameMix = mix.getNextValue();
            double delayedLeft = readLinear(rings[0], writeIndex, validFrames, tap);
            double delayedRight = preparedChannels > 1
                ? readLinear(rings[1], writeIndex, validFrames, tap) : delayedLeft;
            if (transitionRemaining > 0)
            {
                const auto oldLeft = readLinear(rings[0], writeIndex, validFrames, previousTap);
                const auto oldRight = preparedChannels > 1
                    ? readLinear(rings[1], writeIndex, validFrames, previousTap) : oldLeft;
                const auto blend = 1.0 - static_cast<double>(transitionRemaining) / transitionLength;
                delayedLeft = oldLeft + (delayedLeft - oldLeft) * blend;
                delayedRight = oldRight + (delayedRight - oldRight) * blend;
                --transitionRemaining;
            }
            toneState[0] += frameToneAlpha * (delayedLeft - toneState[0]);
            if (preparedChannels > 1) toneState[1] += frameToneAlpha * (delayedRight - toneState[1]);
            else toneState[1] = toneState[0];

            const auto pingPong = target[3] >= 0.5;
            const auto feedbackLeft = pingPong ? toneState[1] : toneState[0];
            const auto feedbackRight = pingPong ? toneState[0] : toneState[1];
            const auto inputLeft = inputSample(buffer, 0, frame);
            const auto inputRight = buffer.getNumChannels() > 1 ? inputSample(buffer, 1, frame) : inputLeft;
            for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
            {
                const auto input = channel == 0 ? inputLeft : inputRight;
                const auto feedbackSignal = channel == 0 ? feedbackLeft : feedbackRight;
                const auto value = input + feedbackAmount * feedbackSignal;
                rings[static_cast<std::size_t>(channel)][writeIndex] = static_cast<float>(std::clamp(
                    std::isfinite(value) ? value : 0.0, -static_cast<double>(safetyLimit),
                    static_cast<double>(safetyLimit)));
            }
            if (buffer.getNumChannels() == 1)
                rings[1][writeIndex] = rings[0][writeIndex];
            ++writeIndex;
            if (writeIndex == rings[0].size()) writeIndex = 0;
            validFrames = std::min(validFrames + 1, rings[0].size());

            double outLeft = toneState[0];
            double outRight = toneState[1];
            if (buffer.getNumChannels() > 1)
            {
                const auto mid = 0.5 * (outLeft + outRight);
                const auto side = 0.5 * (outLeft - outRight) * stereoWidth;
                outLeft = mid + side;
                outRight = mid - side;
            }
            const auto d = dryGain(frameMix);
            const auto w = wetGain(frameMix);
            buffer.setSample(0, frame, static_cast<float>(std::clamp(inputLeft * d + outLeft * w,
                -static_cast<double>(safetyLimit), static_cast<double>(safetyLimit))));
            if (buffer.getNumChannels() > 1)
                buffer.setSample(1, frame, static_cast<float>(std::clamp(inputRight * d + outRight * w,
                    -static_cast<double>(safetyLimit), static_cast<double>(safetyLimit))));
        }
    }

private:
    static double inputSample(const juce::AudioBuffer<float>& buffer, int channel, int frame) noexcept
    {
        return static_cast<double>(safeInput(buffer.getSample(channel, frame)));
    }
    void setTargets() noexcept
    {
        feedback.setTargetValue(target[1]);
        if (parameterChanged(target[2], cachedToneHz))
        {
            const auto maxTone = std::min(18000.0, rate * 0.45);
            toneAlpha.setTargetValue(1.0 - std::exp(-twoPi * std::min(target[2], maxTone) / rate));
            cachedToneHz = target[2];
        }
        width.setTargetValue(target[4]); mix.setTargetValue(target[5]);
    }

    double rate = fallbackRate;
    int preparedChannels = 0;
    std::array<std::vector<float>, 2> rings;
    std::array<double, 2> toneState {}, feedbackState {};
    std::size_t writeIndex = 0, validFrames = 0;
    double currentTap = 1.0, previousTap = 1.0;
    int transitionRemaining = 0, transitionLength = 0;
    double cachedToneHz = -1.0;
    std::array<double, 6> target {};
    juce::SmoothedValue<double> feedback, toneAlpha, width, mix;
};

class SpaceProcessor final : public ModuleProcessor
{
public:
    void prepare(double sampleRate, int channels) override
    {
        rate = prepareRate(sampleRate);
        preparedChannels = std::clamp(channels, 1, 2);
        const auto predelayCapacity = static_cast<std::size_t>(std::ceil(rate * 0.2)) + 4;
        for (auto& ring : predelay) ring.assign(predelayCapacity, 0.0f);
        constexpr std::array<double, 8> milliseconds { 13.1, 17.3, 19.7, 23.9, 29.3, 31.7, 37.1, 41.3 };
        for (std::size_t i = 0; i < lines.size(); ++i)
        {
            maxLineFrames[i] = static_cast<std::size_t>(std::ceil(rate * milliseconds[i] * 0.002)) + 4;
            lines[i].assign(maxLineFrames[i], 0.0f);
            feedbackGain[i].reset(rate, 0.020);
        }
        for (auto& ring : diffuser) ring.assign(static_cast<std::size_t>(std::ceil(rate * 0.006)) + 4, 0.0f);
        size.reset(rate, 0.020); predelayMs.reset(rate, 0.020);
        dampingAlpha.reset(rate, 0.020); width.reset(rate, 0.020); mix.reset(rate, 0.020);
        target = { 2.0, 1.0, 0.0, 8000.0, 1.0, 1.0 };
        cachedDecay = cachedSize = cachedDampingHz = -1.0;
        setTargets();
        reset();
    }

    void reset() noexcept override
    {
        predelayWrite = predelayValid = 0;
        lineWrite.fill(0); lineValid.fill(0); dampingState.fill(0.0);
        diffuserWrite.fill(0); diffuserValid.fill(0);
        if (rate > 0.0)
        {
            size.setCurrentAndTargetValue(target[1]);
            predelayMs.setCurrentAndTargetValue(target[2]);
            dampingAlpha.setCurrentAndTargetValue(dampingAlpha.getTargetValue());
            width.setCurrentAndTargetValue(target[4]); mix.setCurrentAndTargetValue(target[5]);
            setFeedbackGainsImmediately();
        }
    }

    void process(juce::AudioBuffer<float>& buffer, const ParameterBlock& block) noexcept override
    {
        if (preparedChannels == 0 || buffer.getNumChannels() <= 0
            || buffer.getNumChannels() > preparedChannels || predelay[0].empty()) return;
        target[0] = clampFinite(block.values[0], 0.15, 12.0, 2.0);
        target[1] = clampFinite(block.values[1], 0.5, 2.0, 1.0);
        target[2] = clampFinite(block.values[2], 0.0, 200.0, 0.0);
        target[3] = clampFinite(block.values[3], 1000.0, 18000.0, 8000.0);
        target[4] = clampFinite(block.values[4], 0.0, 1.0, 1.0);
        target[5] = clampFinite(block.values[5], 0.0, 1.0, 1.0);
        setTargets();

        for (int frame = 0; frame < buffer.getNumSamples(); ++frame)
        {
            const auto scale = size.getNextValue();
            const auto preDelay = predelayMs.getNextValue() * rate * 0.001;
            const auto alpha = dampingAlpha.getNextValue();
            const auto stereoWidth = width.getNextValue();
            const auto frameMix = mix.getNextValue();

            const auto left = static_cast<double>(safeInput(buffer.getSample(0, frame)));
            const auto right = buffer.getNumChannels() > 1
                ? static_cast<double>(safeInput(buffer.getSample(1, frame))) : left;
            predelay[0][predelayWrite] = static_cast<float>(left);
            predelay[1][predelayWrite] = static_cast<float>(right);
            const auto delayedLeft = readLinear(predelay[0], predelayWrite, predelayValid,
                                                 std::max(1.0, preDelay));
            const auto delayedRight = readLinear(predelay[1], predelayWrite, predelayValid,
                                                  std::max(1.0, preDelay));
            predelayWrite = (predelayWrite + 1) % predelay[0].size();
            predelayValid = std::min(predelayValid + 1, predelay[0].size());

            auto diffuserLeft = diffuse(0, delayedLeft);
            auto diffuserRight = diffuse(1, delayedRight);
            const auto mono = 0.5 * (diffuserLeft + diffuserRight);
            std::array<double, 8> delayedLines {};
            for (std::size_t index = 0; index < lines.size(); ++index)
            {
                const auto baseMs = baseLineMilliseconds[index] * scale;
                const auto delayFrames = std::clamp(baseMs * rate * 0.001, 2.0,
                    static_cast<double>(maxLineFrames[index] - 3));
                delayedLines[index] = readLinear(lines[index], lineWrite[index], lineValid[index], delayFrames);
                dampingState[index] += alpha * (delayedLines[index] - dampingState[index]);
            }
            auto transformed = dampingState;
            for (std::size_t widthIndex = 1; widthIndex < transformed.size(); widthIndex <<= 1)
                for (std::size_t start = 0; start < transformed.size(); start += widthIndex * 2)
                    for (std::size_t offset = 0; offset < widthIndex; ++offset)
                    {
                        const auto a = transformed[start + offset];
                        const auto b = transformed[start + offset + widthIndex];
                        transformed[start + offset] = a + b;
                        transformed[start + offset + widthIndex] = a - b;
                    }
            constexpr double hadamardScale = 0.3535533905932737622;
            for (std::size_t index = 0; index < lines.size(); ++index)
            {
                const auto gain = feedbackGain[index].getNextValue();
                const auto injection = ((index % 2) == 0 ? 1.0 : -1.0) * mono * 0.22;
                const auto value = injection + gain * transformed[index] * hadamardScale;
                lines[index][lineWrite[index]] = static_cast<float>(std::clamp(
                    std::isfinite(value) ? value : 0.0, -static_cast<double>(safetyLimit),
                    static_cast<double>(safetyLimit)));
                lineWrite[index] = (lineWrite[index] + 1) % lines[index].size();
                lineValid[index] = std::min(lineValid[index] + 1, lines[index].size());
            }
            double wetLeft = 0.0, wetRight = 0.0;
            for (std::size_t index = 0; index < delayedLines.size(); ++index)
            {
                wetLeft += delayedLines[index] * ((index % 2) == 0 ? 1.0 : -1.0);
                wetRight += delayedLines[index] * ((index % 4) < 2 ? 1.0 : -1.0);
            }
            wetLeft *= 0.25;
            wetRight *= 0.25;
            const auto mid = 0.5 * (wetLeft + wetRight);
            const auto side = 0.5 * (wetLeft - wetRight) * stereoWidth;
            wetLeft = mid + side;
            wetRight = mid - side;
            const auto d = dryGain(frameMix), w = wetGain(frameMix);
            buffer.setSample(0, frame, finiteOutput(left * d + wetLeft * w));
            if (buffer.getNumChannels() > 1)
                buffer.setSample(1, frame, finiteOutput(right * d + wetRight * w));
        }
    }

private:
    double diffuse(int channel, double input) noexcept
    {
        auto& ring = diffuser[static_cast<std::size_t>(channel)];
        const auto delay = std::max<std::size_t>(1, static_cast<std::size_t>(std::lround(rate * 0.0031)));
        const auto read = (diffuserWrite[static_cast<std::size_t>(channel)] + ring.size() - delay) % ring.size();
        const auto delayed = diffuserValid[static_cast<std::size_t>(channel)] >= delay ? ring[read] : 0.0;
        constexpr double coefficient = 0.55;
        const auto output = delayed - coefficient * input;
        ring[diffuserWrite[static_cast<std::size_t>(channel)]] = static_cast<float>(input + coefficient * output);
        diffuserWrite[static_cast<std::size_t>(channel)] = (diffuserWrite[static_cast<std::size_t>(channel)] + 1) % ring.size();
        diffuserValid[static_cast<std::size_t>(channel)] = std::min(
            diffuserValid[static_cast<std::size_t>(channel)] + 1, ring.size());
        return output;
    }
    static float finiteOutput(double value) noexcept
    {
        return static_cast<float>(std::clamp(std::isfinite(value) ? value : 0.0,
            -static_cast<double>(safetyLimit), static_cast<double>(safetyLimit)));
    }
    void setTargets() noexcept
    {
        size.setTargetValue(target[1]); predelayMs.setTargetValue(target[2]);
        if (parameterChanged(target[3], cachedDampingHz))
        {
            dampingAlpha.setTargetValue(1.0 - std::exp(-twoPi * std::min(target[3], rate * 0.45) / rate));
            cachedDampingHz = target[3];
        }
        width.setTargetValue(target[4]); mix.setTargetValue(target[5]);
        if (parameterChanged(target[0], cachedDecay) || parameterChanged(target[1], cachedSize))
        {
            for (std::size_t index = 0; index < feedbackGain.size(); ++index)
            {
                const auto lineSeconds = baseLineMilliseconds[index] * target[1] * 0.001;
                const auto gain = std::min(0.9995, std::pow(10.0, -3.0 * lineSeconds / target[0]));
                feedbackGain[index].setTargetValue(gain);
            }
            cachedDecay = target[0];
            cachedSize = target[1];
        }
    }
    void setFeedbackGainsImmediately() noexcept
    {
        for (std::size_t index = 0; index < feedbackGain.size(); ++index)
            feedbackGain[index].setCurrentAndTargetValue(feedbackGain[index].getTargetValue());
    }

    inline static constexpr std::array<double, 8> baseLineMilliseconds { 13.1, 17.3, 19.7, 23.9, 29.3, 31.7, 37.1, 41.3 };
    double rate = fallbackRate;
    int preparedChannels = 0;
    std::array<std::vector<float>, 2> predelay, diffuser;
    std::array<std::vector<float>, 8> lines;
    std::array<std::size_t, 8> maxLineFrames {}, lineWrite {}, lineValid {};
    std::array<std::size_t, 2> diffuserWrite {}, diffuserValid {};
    std::array<double, 8> dampingState {};
    std::array<juce::SmoothedValue<double>, 8> feedbackGain;
    std::size_t predelayWrite = 0, predelayValid = 0;
    double cachedDecay = -1.0, cachedSize = -1.0, cachedDampingHz = -1.0;
    std::array<double, 6> target {};
    juce::SmoothedValue<double> size, predelayMs, dampingAlpha, width, mix;
};

class ModulationProcessor final : public ModuleProcessor
{
public:
    void prepare(double sampleRate, int channels) override
    {
        rate = prepareRate(sampleRate); preparedChannels = std::clamp(channels, 1, 2);
        // The maximum chorus delay is the fixed 6 ms base plus 15 ms depth.
        const auto capacity = static_cast<std::size_t>(std::ceil(rate * 0.022)) + 8;
        for (auto& ring : rings) ring.assign(capacity, 0.0f);
        writeIndex = validFrames = 0; phase = 0.0; feedbackState.fill(0.0);
        rateHz.reset(rate, 0.010); depth.reset(rate, 0.010); feedback.reset(rate, 0.010);
        phaseDegrees.reset(rate, 0.010); mix.reset(rate, 0.010); modeCrossfade.reset(rate, 0.010);
        target = { 0.0, 0.5, 5.0, 0.0, 90.0, 1.0 };
        modeFrom = modeTo = 0;
        modeCrossfade.setCurrentAndTargetValue(1.0);
        setTargets();
    }
    void reset() noexcept override
    {
        writeIndex = validFrames = 0; phase = 0.0; feedbackState.fill(0.0);
        modeFrom = modeTo = static_cast<int>(target[0]);
        modeCrossfade.setCurrentAndTargetValue(1.0);
        setTargets();
    }
    void process(juce::AudioBuffer<float>& buffer, const ParameterBlock& block) noexcept override
    {
        if (preparedChannels == 0 || buffer.getNumChannels() <= 0
            || buffer.getNumChannels() > preparedChannels || rings[0].empty()) return;
        target[0] = std::round(clampFinite(block.values[0], 0.0, 1.0, 0.0));
        target[1] = clampFinite(block.values[1], 0.05, 8.0, 0.5);
        target[2] = clampFinite(block.values[2], 0.0, 15.0, 5.0);
        target[3] = clampFinite(block.values[3], -0.7, 0.7, 0.0);
        target[4] = clampFinite(block.values[4], 0.0, 180.0, 90.0);
        target[5] = clampFinite(block.values[5], 0.0, 1.0, 1.0);
        setTargets();
        const auto requestedMode = static_cast<int>(target[0]);
        if (requestedMode != modeTo)
        {
            modeFrom = modeTo;
            modeTo = requestedMode;
            modeCrossfade.setCurrentAndTargetValue(0.0);
            modeCrossfade.setTargetValue(1.0);
        }
        for (int frame = 0; frame < buffer.getNumSamples(); ++frame)
        {
            const auto modulationRate = rateHz.getNextValue();
            const auto depthFrames = depth.getNextValue() * rate * 0.001;
            const auto feedbackAmount = feedback.getNextValue();
            const auto offset = phaseDegrees.getNextValue() * juce::MathConstants<double>::pi / 180.0;
            const auto frameMix = mix.getNextValue();
            const auto modeBlend = modeCrossfade.getNextValue();
            const auto fromBase = (modeFrom == 0 ? 6.0 : 0.35) * rate * 0.001;
            const auto toBase = (modeTo == 0 ? 6.0 : 0.35) * rate * 0.001;
            const auto dry = dryGain(frameMix), wet = wetGain(frameMix);
            const auto leftInput = static_cast<double>(safeInput(buffer.getSample(0, frame)));
            const auto rightInput = buffer.getNumChannels() > 1
                ? static_cast<double>(safeInput(buffer.getSample(1, frame))) : leftInput;
            std::array<double, 2> out {};
            for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
            {
                auto& ring = rings[static_cast<std::size_t>(channel)];
                const auto channelPhase = phase + (channel == 1 ? offset : 0.0);
                const auto lfo = std::sin(channelPhase);
                const auto modulation = depthFrames * (0.5 + 0.5 * lfo);
                const auto fromDelay = std::clamp(fromBase + modulation, 2.0, static_cast<double>(ring.size() - 3));
                const auto toDelay = std::clamp(toBase + modulation, 2.0, static_cast<double>(ring.size() - 3));
                const auto fromSample = readCubic(ring, writeIndex, validFrames, fromDelay);
                const auto toSample = readCubic(ring, writeIndex, validFrames, toDelay);
                const auto delayed = fromSample + (toSample - fromSample) * modeBlend;
                const auto input = channel == 0 ? leftInput : rightInput;
                const auto write = input + feedbackAmount * delayed;
                ring[writeIndex] = finiteOutput(write);
                feedbackState[static_cast<std::size_t>(channel)] = delayed;
                out[static_cast<std::size_t>(channel)] = input * dry + delayed * wet;
            }
            if (buffer.getNumChannels() == 1) rings[1][writeIndex] = rings[0][writeIndex];
            buffer.setSample(0, frame, finiteOutput(out[0]));
            if (buffer.getNumChannels() > 1) buffer.setSample(1, frame, finiteOutput(out[1]));
            writeIndex = (writeIndex + 1) % rings[0].size();
            validFrames = std::min(validFrames + 1, rings[0].size());
            phase += twoPi * modulationRate / rate;
            if (phase >= twoPi) phase -= twoPi * std::floor(phase / twoPi);
        }
    }
private:
    static float finiteOutput(double value) noexcept
    {
        return static_cast<float>(std::clamp(std::isfinite(value) ? value : 0.0,
            -static_cast<double>(safetyLimit), static_cast<double>(safetyLimit)));
    }
    void setTargets() noexcept
    {
        rateHz.setTargetValue(target[1]); depth.setTargetValue(target[2]); feedback.setTargetValue(target[3]);
        phaseDegrees.setTargetValue(target[4]); mix.setTargetValue(target[5]);
    }
    double rate = fallbackRate, phase = 0.0;
    int preparedChannels = 0;
    std::array<std::vector<float>, 2> rings;
    std::array<double, 2> feedbackState {};
    std::size_t writeIndex = 0, validFrames = 0;
    std::array<double, 6> target {};
    juce::SmoothedValue<double> rateHz, depth, feedback, phaseDegrees, mix;
    juce::SmoothedValue<double> modeCrossfade;
    int modeFrom = 0, modeTo = 0;
};

class StutterProcessor final : public ModuleProcessor
{
public:
    void prepare(double sampleRate, int channels) override
    {
        rate = prepareRate(sampleRate); preparedChannels = std::clamp(channels, 1, 2);
        const auto capacity = static_cast<std::size_t>(std::ceil(rate)) + 8;
        for (auto& ring : rings) ring.assign(capacity, 0.0f);
        writeIndex = validFrames = 0; phase = 0.0; cycleFrames = 0; repeatStart = 0; repeatValid = false;
        rateHz.reset(rate, 0.020); duty.reset(rate, 0.020); windowMs.reset(rate, 0.010);
        repeatCount.reset(rate, 0.010); depth.reset(rate, 0.005); mix.reset(rate, 0.005);
        target = { 2.0, 0.5, 180.0, 1.0, 0.0, 1.0 };
        setTargets();
    }
    void reset() noexcept override
    {
        writeIndex = validFrames = 0; phase = 0.0; cycleFrames = 0; repeatStart = 0; repeatValid = false;
        setTargets();
    }
    void process(juce::AudioBuffer<float>& buffer, const ParameterBlock& block) noexcept override
    {
        if (preparedChannels == 0 || buffer.getNumChannels() <= 0
            || buffer.getNumChannels() > preparedChannels || rings[0].empty()) return;
        target[0] = clampFinite(block.values[0], 0.5, 20.0, 2.0);
        target[1] = clampFinite(block.values[1], 0.05, 0.95, 0.5);
        target[2] = clampFinite(block.values[2], 30.0, 1000.0, 180.0);
        target[3] = std::round(clampFinite(block.values[3], 1.0, 8.0, 1.0));
        target[4] = clampFinite(block.values[4], 0.0, 1.0, 0.0);
        target[5] = clampFinite(block.values[5], 0.0, 1.0, 1.0);
        setTargets();
        for (int frame = 0; frame < buffer.getNumSamples(); ++frame)
        {
            const auto cycleRate = rateHz.getNextValue();
            const auto openFraction = duty.getNextValue();
            const auto window = static_cast<std::size_t>(std::clamp(
                std::lround(windowMs.getNextValue() * rate * 0.001), 1L,
                static_cast<long>(rings[0].size() - 4)));
            const auto repeats = static_cast<int>(repeatCount.getNextValue());
            const auto gateDepth = depth.getNextValue();
            const auto frameMix = mix.getNextValue();
            if (phase >= 1.0)
            {
                phase -= std::floor(phase);
                repeatStart = positiveModulo(static_cast<std::int64_t>(writeIndex)
                    - static_cast<std::int64_t>(window), rings[0].size());
                repeatValid = validFrames >= window;
                cycleFrames = 0;
            }
            const auto gateOpen = phase < openFraction;
            const auto gateGain = gateOpen ? 1.0 : 1.0 - gateDepth;
            const auto repeatOffset = static_cast<std::size_t>(
                (static_cast<double>(cycleFrames) * repeats));
            std::array<double, 2> input {}, held {};
            for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
            {
                input[static_cast<std::size_t>(channel)] = safeInput(buffer.getSample(channel, frame));
                const auto index = (repeatStart + (window == 0 ? 0 : repeatOffset % window)) % rings[0].size();
                held[static_cast<std::size_t>(channel)] = repeatValid ? rings[static_cast<std::size_t>(channel)][index] : 0.0;
                rings[static_cast<std::size_t>(channel)][writeIndex] = static_cast<float>(input[static_cast<std::size_t>(channel)]);
            }
            if (buffer.getNumChannels() == 1) rings[1][writeIndex] = rings[0][writeIndex];
            const auto dry = dryGain(frameMix), wet = wetGain(frameMix);
            for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
            {
                const auto c = static_cast<std::size_t>(channel);
                const auto effected = gateOpen
                    ? (repeats > 1 && repeatValid ? 0.35 * input[c] + 0.65 * held[c] : input[c])
                    : input[c] * gateGain;
                buffer.setSample(channel, frame, finiteOutput(input[c] * dry + effected * wet));
            }
            writeIndex = (writeIndex + 1) % rings[0].size();
            validFrames = std::min(validFrames + 1, rings[0].size());
            ++cycleFrames;
            phase += cycleRate / rate;
        }
    }
private:
    static float finiteOutput(double value) noexcept
    {
        return static_cast<float>(std::clamp(std::isfinite(value) ? value : 0.0,
            -static_cast<double>(safetyLimit), static_cast<double>(safetyLimit)));
    }
    void setTargets() noexcept
    {
        rateHz.setTargetValue(target[0]); duty.setTargetValue(target[1]); windowMs.setTargetValue(target[2]);
        repeatCount.setTargetValue(target[3]); depth.setTargetValue(target[4]); mix.setTargetValue(target[5]);
    }
    double rate = fallbackRate, phase = 0.0;
    int preparedChannels = 0;
    std::array<std::vector<float>, 2> rings;
    std::size_t writeIndex = 0, validFrames = 0, repeatStart = 0, cycleFrames = 0;
    bool repeatValid = false;
    std::array<double, 6> target {};
    juce::SmoothedValue<double> rateHz, duty, windowMs, repeatCount, depth, mix;
};

struct Grain
{
    bool active = false;
    double position = 0.0;
    double pitchRatio = 1.0;
    int length = 0;
    int age = 0;
};

struct GranularChannel
{
    std::vector<float> history;
    std::array<Grain, 8> grains {};
    std::size_t writeIndex = 0, validFrames = 0;
    double schedulerPhase = 0.0;
    std::uint32_t randomState = 0x6a09e667u;
};

class GranularProcessor final : public ModuleProcessor
{
public:
    void prepare(double sampleRate, int channels) override
    {
        rate = prepareRate(sampleRate); preparedChannels = std::clamp(channels, 1, 2);
        // At +12 semitones, a 250 ms grain can travel 500 ms; maximum spray
        // adds 250 ms. Include a small interpolation/history margin.
        const auto capacity = static_cast<std::size_t>(std::ceil(rate * 0.76)) + 8;
        for (auto& channel : channelsState)
        {
            channel.history.assign(capacity, 0.0f);
            channel.grains = {};
            channel.writeIndex = channel.validFrames = 0;
            channel.schedulerPhase = 0.0;
        }
        channelsState[0].randomState = 0x6a09e667u;
        channelsState[1].randomState = 0x6a09e667u;
        for (std::size_t i = 0; i < windowTable.size(); ++i)
            windowTable[i] = static_cast<float>(0.5 - 0.5 * std::cos(
                twoPi * static_cast<double>(i) / static_cast<double>(windowTable.size() - 1)));
        density.reset(rate, 0.020); mix.reset(rate, 0.020);
        target = { 100.0, 8.0, 0.0, 0.0, 0.0, 1.0 };
        setTargets();
    }
    void reset() noexcept override
    {
        for (auto& channel : channelsState)
        {
            channel.grains = {};
            channel.writeIndex = channel.validFrames = 0;
            channel.schedulerPhase = 0.0;
        }
        channelsState[0].randomState = 0x6a09e667u;
        channelsState[1].randomState = 0x6a09e667u;
        setTargets();
    }
    void process(juce::AudioBuffer<float>& buffer, const ParameterBlock& block) noexcept override
    {
        if (preparedChannels == 0 || buffer.getNumChannels() <= 0
            || buffer.getNumChannels() > preparedChannels || channelsState[0].history.empty()) return;
        target[0] = clampFinite(block.values[0], 20.0, 250.0, 100.0);
        target[1] = clampFinite(block.values[1], 2.0, 32.0, 8.0);
        target[2] = clampFinite(block.values[2], 0.0, 250.0, 0.0);
        target[3] = clampFinite(block.values[3], -12.0, 12.0, 0.0);
        target[4] = clampFinite(block.values[4], 0.0, 1.0, 0.0);
        target[5] = clampFinite(block.values[5], 0.0, 1.0, 1.0);
        setTargets();
        const auto grainFrames = std::max(2, static_cast<int>(std::lround(target[0] * rate * 0.001)));
        const auto sprayFrames = static_cast<int>(std::lround(target[2] * rate * 0.001));
        const auto pitchRatio = std::exp2(target[3] / 12.0);
        const auto maximumTravel = static_cast<int>(std::ceil(grainFrames * std::max(1.0, pitchRatio)));
        for (int frame = 0; frame < buffer.getNumSamples(); ++frame)
        {
            const auto grainDensity = density.getNextValue();
            const auto frameMix = mix.getNextValue();
            const auto dry = dryGain(frameMix), wet = wetGain(frameMix);
            std::array<double, 2> input {}, granular {};
            for (int channelIndex = 0; channelIndex < buffer.getNumChannels(); ++channelIndex)
            {
                auto& channel = channelsState[static_cast<std::size_t>(channelIndex)];
                input[static_cast<std::size_t>(channelIndex)] = safeInput(buffer.getSample(channelIndex, frame));
                channel.history[channel.writeIndex] = static_cast<float>(input[static_cast<std::size_t>(channelIndex)]);
                channel.schedulerPhase += grainDensity / rate;
                if (channel.schedulerPhase >= 1.0)
                {
                    channel.schedulerPhase -= std::floor(channel.schedulerPhase);
                    const auto requiredHistory = static_cast<std::size_t>(maximumTravel + sprayFrames + 2);
                    auto freeGrain = std::find_if(channel.grains.begin(), channel.grains.end(),
                        [](const auto& grain) { return !grain.active; });
                    if (freeGrain != channel.grains.end() && channel.validFrames >= requiredHistory)
                    {
                        const auto random = nextRandom(channel.randomState);
                        const auto unit = static_cast<double>(random) / std::numeric_limits<std::uint32_t>::max();
                        const auto spread = channelIndex == 1 ? target[4] : 0.0;
                        const auto maxOffset = std::max(0.0, static_cast<double>(sprayFrames));
                        const auto offset = maxOffset * std::clamp(unit + (spread * (unit - 0.5)), 0.0, 1.0);
                        const auto behind = static_cast<double>(maximumTravel + 1) + offset;
                        *freeGrain = { true, behind, pitchRatio, grainFrames, 0 };
                    }
                }

                double sum = 0.0, weightSum = 0.0;
                for (auto& grain : channel.grains)
                {
                    if (!grain.active) continue;
                    const auto normalized = static_cast<double>(grain.age)
                        / static_cast<double>(std::max(1, grain.length - 1));
                    const auto tablePosition = normalized * static_cast<double>(windowTable.size() - 1);
                    const auto index = static_cast<std::size_t>(tablePosition);
                    const auto fraction = tablePosition - static_cast<double>(index);
                    const auto nextIndex = std::min(index + 1, windowTable.size() - 1);
                    const auto envelope = static_cast<double>(windowTable[index])
                        + (static_cast<double>(windowTable[nextIndex]) - windowTable[index]) * fraction;
                    const auto sample = readCubic(channel.history, channel.writeIndex, channel.validFrames,
                                                  grain.position - grain.age * (grain.pitchRatio - 1.0));
                    sum += sample * envelope;
                    weightSum += envelope;
                    grain.age += 1;
                    if (grain.age >= grain.length) grain.active = false;
                }
                granular[static_cast<std::size_t>(channelIndex)] = weightSum > 1.0e-9 ? sum / weightSum : 0.0;
                channel.writeIndex = (channel.writeIndex + 1) % channel.history.size();
                channel.validFrames = std::min(channel.validFrames + 1, channel.history.size());
            }
            if (buffer.getNumChannels() == 1)
            {
                auto& right = channelsState[1];
                right.history[right.writeIndex] = static_cast<float>(input[0]);
                right.writeIndex = (right.writeIndex + 1) % right.history.size();
                right.validFrames = std::min(right.validFrames + 1, right.history.size());
                right.schedulerPhase = channelsState[0].schedulerPhase;
            }
            for (int channelIndex = 0; channelIndex < buffer.getNumChannels(); ++channelIndex)
            {
                const auto index = static_cast<std::size_t>(channelIndex);
                buffer.setSample(channelIndex, frame, finiteOutput(input[index] * dry + granular[index] * wet));
            }
        }
    }
private:
    static std::uint32_t nextRandom(std::uint32_t& state) noexcept
    {
        state ^= state << 13; state ^= state >> 17; state ^= state << 5; return state;
    }
    static float finiteOutput(double value) noexcept
    {
        return static_cast<float>(std::clamp(std::isfinite(value) ? value : 0.0,
            -static_cast<double>(safetyLimit), static_cast<double>(safetyLimit)));
    }
    void setTargets() noexcept { density.setTargetValue(target[1]); mix.setTargetValue(target[5]); }
    double rate = fallbackRate;
    int preparedChannels = 0;
    std::array<GranularChannel, 2> channelsState;
    std::array<float, 4096> windowTable {};
    std::array<double, 6> target {};
    juce::SmoothedValue<double> density, mix;
};
} // namespace

std::unique_ptr<ModuleProcessor> createStatefulModuleProcessor(const std::string& effectType)
{
    if (effectType == "Delay") return std::make_unique<DelayProcessor>();
    if (effectType == "Space") return std::make_unique<SpaceProcessor>();
    if (effectType == "Modulation") return std::make_unique<ModulationProcessor>();
    if (effectType == "StutterGate") return std::make_unique<StutterProcessor>();
    if (effectType == "GranularTexture") return std::make_unique<GranularProcessor>();
    return {};
}
} // namespace fx::dsp
