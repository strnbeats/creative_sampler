#include "../src/dsp/FxChainRuntime.h"

#include <cmath>

juce::UnitTest* getFxFactoryPresetTest();

namespace
{
class FxFactoryPresetTests final : public juce::UnitTest
{
public:
    FxFactoryPresetTests() : UnitTest("FX Factory Presets and Macro Runtime", "DSP") {}

    void runTest() override
    {
        beginTest("Factory chains define mapped presets and a true empty-chain Initial bypass");
        expectEquals(static_cast<int>(fx::factoryPresets().size()), 11);
        for (const auto& preset : fx::factoryPresets())
        {
            expect(fx::findFactoryPreset(preset.id) == &preset);
            if (preset.id == "initial")
            {
                expect(preset.chain.nodes.empty());
                expect(!preset.macrosEnabled, "Initial must disable factory macro controls.");
                for (const auto& macro : preset.macros)
                    expect(macro.targets.empty());
                auto saved = fx::toFactoryPresetValueTree(preset.id, preset.chain);
                std::string restoredId, error;
                fx::ChainState restored;
                expect(fx::fromFactoryPresetValueTree(saved, restoredId, restored, error));
                expect(restoredId == "initial" && restored.nodes.empty());
                continue;
            }
            expect(fx::validate(preset.chain, true).valid());
            expect(preset.macrosEnabled);
            int mappings = 0;
            for (const auto& macro : preset.macros)
            {
                expect(!macro.label.empty());
                expect(!macro.hint.empty());
                expect(macro.initialValue >= 0.0 && macro.initialValue <= 1.0);
                expect(!macro.targets.empty());
                mappings += static_cast<int>(macro.targets.size());
                for (const auto& target : macro.targets)
                {
                    expect(!target.unit.empty());
                    expectEquals(target.smoothingMs, 10.0);
                    const auto* effect = fx::findEffect(target.effectType);
                    expect(effect != nullptr);
                    if (effect == nullptr) continue;
                    expect(std::any_of(effect->parameters.begin(), effect->parameters.end(),
                        [&target](const auto& parameter) { return parameter.id == target.parameterId; }));
                    bool foundNode = false;
                    for (const auto& node : preset.chain.nodes)
                        if (node.effectType == target.effectType)
                            foundNode = std::any_of(node.parameters.begin(), node.parameters.end(),
                                [&target](const auto& parameter) { return parameter.id == target.parameterId; });
                    expect(foundNode);
                    if (target.parameterId == "mix" || target.parameterId == "feedback")
                        expectEquals(fx::evaluateMacroTarget(target, 0.0), 0.0,
                            "An intensity mapping must reach neutral at macro zero.");
                }
            }
            expectEquals(mappings, 12);
            fx::ChainState mapped;
            std::string error;
            std::array<double, 6> initial {};
            for (std::size_t i = 0; i < initial.size(); ++i)
                initial[i] = preset.macros[i].initialValue;
            expect(fx::applyMacroValues(preset, initial, mapped, error));
            expect(error.empty());
            expect(fx::toValueTree(mapped).isEquivalentTo(fx::toValueTree(preset.chain)));
            auto saved = fx::toFactoryPresetValueTree(preset.id, mapped);
            std::string restoredId;
            fx::ChainState restored;
            expect(fx::fromFactoryPresetValueTree(saved, restoredId, restored, error));
            expect(restoredId == preset.id);
            expect(fx::toValueTree(restored).isEquivalentTo(fx::toValueTree(preset.chain)));
        }
        {
            const auto legacy = fx::migrateLegacyBasicFx(.73, .2, .4, .6);
            auto saved = fx::toFactoryPresetValueTree("legacy-basic-v0", legacy);
            std::string restoredId, error;
            fx::ChainState restored;
            expect(fx::fromFactoryPresetValueTree(saved, restoredId, restored, error));
            expect(restoredId == "legacy-basic-v0");
            auto wrong = fx::toFactoryPresetValueTree("pink-meltdown", legacy);
            expect(!fx::fromFactoryPresetValueTree(wrong, restoredId, restored, error));
        }

        beginTest("Macro endpoints and curve functions are deterministic and bounded");
        const auto makeTestTarget = [](const char* type, const char* parameter, double from,
                                       double to, fx::MacroCurve curve)
        {
            fx::MacroTarget result;
            result.effectType = type; result.parameterId = parameter;
            result.from = from; result.to = to; result.curve = curve;
            return result;
        };
        const auto linear = makeTestTarget("Filter", "cutoffHz", 100.0, 1000.0, fx::MacroCurve::linear);
        const auto logarithmic = makeTestTarget("Filter", "cutoffHz", 100.0, 10000.0, fx::MacroCurve::log);
        const auto eased = makeTestTarget("Filter", "cutoffHz", 0.0, 1.0, fx::MacroCurve::easeIn);
        const auto stepped = makeTestTarget("Modulation", "mode", 0.0, 1.0, fx::MacroCurve::stepped);
        expectEquals(fx::evaluateMacroTarget(linear, 0.0), 100.0);
        expectEquals(fx::evaluateMacroTarget(linear, 1.0), 1000.0);
        expectWithinAbsoluteError(fx::evaluateMacroTarget(logarithmic, .5), 1000.0, .0001);
        expectWithinAbsoluteError(fx::evaluateMacroTarget(eased, .5), .25, .0001);
        expectEquals(fx::evaluateMacroTarget(stepped, .49), 0.0);
        expectEquals(fx::evaluateMacroTarget(stepped, .5), 1.0);
        expectEquals(fx::evaluateMacroTarget(linear, -1.0), 100.0);
        expectEquals(fx::evaluateMacroTarget(linear, 2.0), 1000.0);

        beginTest("Factory macro values create distinct executable parameter states");
        for (const auto& preset : fx::factoryPresets())
        {
            if (preset.id == "initial")
            {
                std::array<double, 6> initial {};
                std::array<double, 6> maximum {};
                maximum.fill(1.0);
                fx::ChainState initialState, maximumState;
                std::string error;
                expect(fx::applyMacroValues(preset, initial, initialState, error));
                expect(fx::applyMacroValues(preset, maximum, maximumState, error));
                expect(fx::toValueTree(initialState).isEquivalentTo(fx::toValueTree(maximumState)));
                continue;
            }
            std::array<double, 6> low {}, high {};
            low.fill(0.0);
            high.fill(1.0);
            fx::ChainState lowState, highState;
            std::string error;
            expect(fx::applyMacroValues(preset, low, lowState, error));
            expect(fx::applyMacroValues(preset, high, highState, error));
            expect(fx::validate(lowState, true).valid());
            expect(fx::validate(highState, true).valid());
            expect(!fx::toValueTree(lowState).isEquivalentTo(fx::toValueTree(highState)));
        }

        beginTest("Every factory preset prepares and renders through real DSP modules");
        for (const auto& preset : fx::factoryPresets())
        {
            fx::dsp::FxChainRuntime runtime;
            expect(runtime.prepare(48000.0, 2, 64));
            std::string error;
            auto snapshot = fx::dsp::FxChainRuntime::prepareSnapshot(
                preset.chain, 48000.0, 2, 64, 1, error, &preset);
            expect(snapshot != nullptr, juce::String::fromUTF8(error.c_str()));
            if (snapshot == nullptr) continue;
            expect(runtime.publish(std::move(snapshot)));
            juce::AudioBuffer<float> audio(2, 64);
            audio.clear();
            audio.setSample(0, 0, .8f);
            audio.setSample(1, 0, -.8f);
            juce::AudioBuffer<float> dry(2, 64);
            dry.makeCopyOf(audio);
            fx::MacroValues initial {};
            for (std::size_t slot = 0; slot < initial.size(); ++slot)
                initial[slot] = preset.macros[slot].initialValue;
            runtime.process(audio, {}, initial);
            if (preset.id == "initial")
                for (int channel = 0; channel < audio.getNumChannels(); ++channel)
                    for (int frame = 0; frame < audio.getNumSamples(); ++frame)
                        expectEquals(audio.getSample(channel, frame), dry.getSample(channel, frame));
            bool outputFinite = true;
            for (int channel = 0; channel < audio.getNumChannels(); ++channel)
                for (int frame = 0; frame < audio.getNumSamples(); ++frame)
                    outputFinite = outputFinite && std::isfinite(audio.getSample(channel, frame));
            expect(outputFinite, "Non-finite DSP output for factory preset "
                + juce::String::fromUTF8(preset.id.c_str()));
        }

        beginTest("Digital Heartbeat stays finite at macro endpoints and after zero-macro reactivation");
        {
            const auto* preset = fx::findFactoryPreset("digital-heartbeat");
            expect(preset != nullptr);
            if (preset != nullptr)
            {
                fx::dsp::FxChainRuntime runtime;
                expect(runtime.prepare(48000.0, 2, 128));
                std::string error;
                auto snapshot = fx::dsp::FxChainRuntime::prepareSnapshot(
                    preset->chain, 48000.0, 2, 128, 1, error, preset);
                expect(snapshot != nullptr, juce::String::fromUTF8(error.c_str()));
                if (snapshot != nullptr)
                {
                    expect(runtime.publish(std::move(snapshot)));
                    std::vector<fx::MacroValues> endpointValues;
                    fx::MacroValues allZero {}, allOne {};
                    allOne.fill(1.0);
                    endpointValues.push_back(allZero);
                    endpointValues.push_back(allOne);
                    for (std::size_t slot = 0; slot < preset->macros.size(); ++slot)
                    {
                        auto atZero = fx::MacroValues {};
                        auto atOne = fx::MacroValues {};
                        for (std::size_t other = 0; other < preset->macros.size(); ++other)
                            atZero[other] = atOne[other] = preset->macros[other].initialValue;
                        atZero[slot] = 0.0;
                        atOne[slot] = 1.0;
                        endpointValues.push_back(atZero);
                        endpointValues.push_back(atOne);
                    }
                    fx::MacroValues initial {};
                    for (std::size_t slot = 0; slot < initial.size(); ++slot)
                        initial[slot] = preset->macros[slot].initialValue;
                    endpointValues.push_back(initial);

                    juce::AudioBuffer<float> audio(2, 128);
                    for (const auto& macros : endpointValues)
                    {
                        for (int frame = 0; frame < audio.getNumSamples(); ++frame)
                        {
                            const auto phase = juce::MathConstants<double>::twoPi
                                * 997.0 * static_cast<double>(frame) / 48000.0;
                            const auto sample = static_cast<float>(0.85 * std::sin(phase));
                            audio.setSample(0, frame, sample);
                            audio.setSample(1, frame, -sample);
                        }
                        runtime.process(audio, {}, macros);
                        bool finite = true;
                        for (int channel = 0; channel < audio.getNumChannels(); ++channel)
                            for (int frame = 0; frame < audio.getNumSamples(); ++frame)
                                finite = finite && std::isfinite(audio.getSample(channel, frame));
                        expect(finite, "Digital Heartbeat emitted non-finite output at a valid macro endpoint.");
                    }

                    // Drive stateful modules with an active signal, let them drain while all macros are zero,
                    // then re-enable the preset with silence. Any output now would be a stale FX tail.
                    for (int block = 0; block < 16; ++block)
                    {
                        audio.clear();
                        if (block == 0)
                            for (int channel = 0; channel < audio.getNumChannels(); ++channel)
                                audio.setSample(channel, 0, 0.8f);
                        runtime.process(audio, {}, initial);
                    }
                    for (int block = 0; block < 900; ++block)
                    {
                        audio.clear();
                        runtime.process(audio, {}, allZero);
                    }
                    audio.clear();
                    runtime.process(audio, {}, initial);
                    bool reenabledFinite = true;
                    for (int channel = 0; channel < audio.getNumChannels(); ++channel)
                        for (int frame = 0; frame < audio.getNumSamples(); ++frame)
                            reenabledFinite = reenabledFinite && std::isfinite(audio.getSample(channel, frame));
                    expect(reenabledFinite, "Digital Heartbeat became non-finite after zero-macro reactivation.");
                    expect(audio.getMagnitude(0, 0, audio.getNumSamples()) < 1.0e-6f,
                        "Digital Heartbeat revealed a stale tail after zero-macro drain and reactivation.");
                    runtime.reclaimRetired();
                }
            }
        }
    }
};
}

juce::UnitTest* getFxFactoryPresetTest()
{
    static FxFactoryPresetTests test;
    return &test;
}
