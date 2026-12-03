#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <array>
#include <memory>
#include <string>

namespace fx { struct Node; }

namespace fx::dsp
{
// Values are in the same order as the EffectSpec parameter list in
// FxEngineSchema. Build this fixed-size block on a control/worker thread.
struct ParameterBlock
{
    std::array<double, 6> values {};
};

class ModuleProcessor
{
public:
    virtual ~ModuleProcessor() = default;
    virtual void prepare(double sampleRate, int maximumChannels) = 0;
    virtual void reset() noexcept = 0;
    virtual void process(juce::AudioBuffer<float>&, const ParameterBlock&) noexcept = 0;
    virtual int latencySamples() const noexcept { return 0; }
};

// Factory construction and prepare() belong on the control/worker thread.
// process() uses only preallocated fixed-size state and the supplied block.
std::unique_ptr<ModuleProcessor> createModuleProcessor(const std::string& effectType);
bool makeParameterBlock(const fx::Node& node, ParameterBlock& result);

// Used internally by createModuleProcessor for the FX-3 stateful modules.
std::unique_ptr<ModuleProcessor> createStatefulModuleProcessor(const std::string& effectType);

} // namespace fx::dsp
