#include "../src/dsp/FxEngineSchema.h"

#include <cmath>
#include <limits>

juce::UnitTest* getFxEngineSchemaTest();

namespace
{
juce::ValueTree legacyState(double tone, double drive, double echo, double blend)
{
    juce::ValueTree state("PARAMETERS");
    const auto add = [&state](const char* id, double value)
    {
        juce::ValueTree parameter("PARAM");
        parameter.setProperty("id", id, nullptr);
        parameter.setProperty("value", value, nullptr);
        state.addChild(parameter, -1, nullptr);
    };
    add("fx_tone", tone);
    add("fx_drive", drive);
    add("fx_echo", echo);
    add("fx_blend", blend);
    return state;
}

class FxEngineSchemaTests final : public juce::UnitTest
{
public:
    FxEngineSchemaTests() : UnitTest("FX Engine Schema", "DSP") {}

    void runTest() override
    {
        beginTest("Registry marks implemented DSP as available to the global chain runtime");
        {
            expectEquals(static_cast<int>(fx::registry().size()), 9);
            expect(fx::findEffect("legacy-basic") != nullptr);
            expect(fx::findEffect("TapeSat") != nullptr);
            expect(fx::findEffect("Space") != nullptr);
            expect(fx::findEffect("Delay") != nullptr);
            expect(fx::findEffect("Modulation") != nullptr);
            expect(fx::findEffect("GranularTexture") != nullptr);
            expect(fx::findEffect("Filter") != nullptr);
            expect(fx::findEffect("Bitcrush") != nullptr);
            expect(fx::findEffect("StutterGate") != nullptr);
            expect(fx::findEffect("FakeReverb") == nullptr);
            expect(fx::findEffect("TapeSat")->processorImplemented);
            expect(fx::findEffect("TapeSat")->chainRuntimeIntegrated);
            for (const auto* type : { "Filter", "Bitcrush", "Modulation", "StutterGate" })
                expect(fx::findEffect(type)->sliceRuntimeIntegrated);
            for (const auto* type : { "TapeSat", "Delay", "Space", "GranularTexture" })
                expect(!fx::findEffect(type)->sliceRuntimeIntegrated);
            for (const auto* type : { "Filter", "Bitcrush", "TapeSat", "Delay", "Space",
                                      "Modulation", "StutterGate", "GranularTexture" })
            {
                expect(fx::findEffect(type)->processorImplemented);
                expect(fx::findEffect(type)->chainRuntimeIntegrated);
            }
            expect(fx::findEffect("legacy-basic")->processorImplemented);
        }

        beginTest("Legacy state migrates and round-trips with original normalized values");
        {
            fx::ChainState migrated;
            const auto oldState = legacyState(0.73, 0.2, 0.41, 0.62);
            expect(fx::readLegacyBasicFx(oldState, migrated));
            expect(fx::validate(migrated, true).valid());
            expect(migrated.presetId == "legacy-basic-v0");
            expectEquals(static_cast<int>(migrated.nodes.size()), 1);
            expect(migrated.nodes.front().effectType == "legacy-basic");
            auto serialized = fx::toValueTree(migrated);
            fx::ChainState restored;
            fx::Validation validation;
            expect(fx::fromValueTree(serialized, restored, validation));
            expect(validation.valid());
            expect(fx::toValueTree(restored).isEquivalentTo(serialized));
            expectEquals(restored.nodes.front().parameters[0].value, 0.73);
            expectEquals(restored.nodes.front().parameters[3].value, 0.62);
        }

        beginTest("Missing legacy parameter uses historical default; invalid values are rejected");
        {
            juce::ValueTree partial("PARAMETERS");
            partial.addChild(legacyState(0.4, 0.3, 0.2, 0.1).getChild(0).createCopy(), -1, nullptr);
            fx::ChainState migrated;
            expect(fx::readLegacyBasicFx(partial, migrated));
            expectEquals(migrated.nodes.front().parameters[1].value, 0.0);
            expect(!fx::readLegacyBasicFx(legacyState(1.2, 0.0, 0.0, 0.0), migrated));
            expect(!fx::readLegacyBasicFx(legacyState(std::nan(""), 0.0, 0.0, 0.0), migrated));
        }

        beginTest("FX processors validate as runtime-supported for global scope");
        {
            fx::ChainState state;
            state.presetId = "future-filter";
            state.nodes.push_back({ "filter-main", "Filter", fx::Scope::global, true, 1.0,
                { { "mode", 0.0 }, { "cutoffHz", 12000.0 },
                  { "resonanceQ", 0.707 }, { "mix", 1.0 } } });
            const auto schema = fx::validate(state);
            expect(schema.valid());
            expect(schema.runtimeSupported);
            expect(fx::validate(state, true).valid());
            state.nodes.front().scope = fx::Scope::slice;
            expect(fx::validate(state).valid());
            expect(fx::validate(state).runtimeSupported);
            expect(fx::validate(state, true).valid());
        }

        beginTest("Invalid node IDs, ranges, parameters and scopes are rejected");
        {
            auto duplicate = fx::migrateLegacyBasicFx(1.0, 0.0, 0.0, 0.0);
            duplicate.nodes.push_back(duplicate.nodes.front());
            expect(!fx::validate(duplicate).valid());

            auto invalidValue = fx::migrateLegacyBasicFx(1.0, 0.0, 0.0, 0.0);
            invalidValue.nodes.front().parameters.front().value = std::numeric_limits<double>::infinity();
            expect(!fx::validate(invalidValue).valid());

            auto unknownParameter = fx::migrateLegacyBasicFx(1.0, 0.0, 0.0, 0.0);
            unknownParameter.nodes.front().parameters.front().id = "secretControl";
            expect(!fx::validate(unknownParameter).valid());

            fx::ChainState unsupportedScope;
            unsupportedScope.nodes.push_back({ "space", "Space", fx::Scope::slice, true, 1.0,
                { { "decaySec", 2.0 }, { "size", 1.0 }, { "preDelayMs", 0.0 },
                  { "dampingHz", 8000.0 }, { "stereoWidth", 1.0 }, { "mix", 1.0 } } });
            expect(!fx::validate(unsupportedScope).valid());

            fx::ChainState duplicatePerVoiceType;
            const fx::Node filter { "filter", "Filter", fx::Scope::slice, true, 1.0,
                { { "mode", 0.0 }, { "cutoffHz", 10000.0 },
                  { "resonanceQ", 0.707 }, { "mix", 1.0 } } };
            duplicatePerVoiceType.nodes = { filter, filter };
            duplicatePerVoiceType.nodes[1].nodeId = "filter-copy";
            expect(!fx::validate(duplicatePerVoiceType).valid());

            fx::ChainState overlongPerVoice;
            for (int index = 0; index < 5; ++index)
            {
                auto node = filter;
                node.nodeId = "filter-" + std::to_string(index);
                node.effectType = "Filter";
                // Use four distinct slice-capable types for the first four;
                // the fifth still demonstrates the per-voice chain cap.
                if (index == 1) node.effectType = "Modulation";
                if (index == 2) node.effectType = "Bitcrush";
                if (index == 3) node.effectType = "StutterGate";
                if (index >= 1)
                {
                    const auto* spec = fx::findEffect(node.effectType);
                    node.parameters.clear();
                    for (const auto& parameter : spec->parameters)
                        node.parameters.push_back({ parameter.id, parameter.defaultValue });
                }
                overlongPerVoice.nodes.push_back(std::move(node));
            }
            expect(!fx::validate(overlongPerVoice).valid());

            auto invalidStep = fx::migrateLegacyBasicFx(1.0, 0.0, 0.0, 0.0);
            invalidStep.nodes.front().parameters[1].value = 1.5;
            expect(!fx::validate(invalidStep).valid());
        }

        beginTest("Malformed FX tree is refused without producing a partial state");
        {
            juce::ValueTree malformed("FX_ENGINE_STATE");
            malformed.setProperty("schemaVersion", 99, nullptr);
            malformed.setProperty("presetId", "invalid", nullptr);
            fx::ChainState output = fx::migrateLegacyBasicFx(1.0, 0.0, 0.0, 0.0);
            const auto before = fx::toValueTree(output);
            fx::Validation validation;
            expect(!fx::fromValueTree(malformed, output, validation));
            expect(!validation.valid());
            expect(fx::toValueTree(output).isEquivalentTo(before));
        }

        beginTest("Version 2 FX parameter properties round-trip and version 1 child trees migrate");
        {
            const auto source = fx::migrateLegacyBasicFx(.73, .21, .42, .58);
            const auto currentTree = fx::toValueTree(source);
            expectEquals(static_cast<int>(currentTree.getProperty("serializationVersion", 0)), 2);
            expectEquals(currentTree.getChild(0).getNumChildren(), 0);
            const auto currentXml = currentTree.createXml();
            expect(currentXml != nullptr);
            if (currentXml != nullptr)
            {
                fx::ChainState restored;
                fx::Validation validation;
                expect(fx::fromValueTree(juce::ValueTree::fromXml(*currentXml), restored, validation));
                expect(fx::toValueTree(restored).isEquivalentTo(currentTree));
            }

            // Version 1 projects wrote each parameter as a repeated child.
            juce::ValueTree oldTree("FX_ENGINE_STATE");
            oldTree.setProperty("schemaVersion", source.schemaVersion, nullptr);
            oldTree.setProperty("presetId", juce::String::fromUTF8(source.presetId.c_str()), nullptr);
            auto oldNode = juce::ValueTree("NODE");
            const auto& node = source.nodes.front();
            oldNode.setProperty("nodeId", juce::String::fromUTF8(node.nodeId.c_str()), nullptr);
            oldNode.setProperty("effectType", juce::String::fromUTF8(node.effectType.c_str()), nullptr);
            oldNode.setProperty("scope", "global", nullptr);
            oldNode.setProperty("enabled", node.enabled, nullptr);
            oldNode.setProperty("mix", node.mix, nullptr);
            for (const auto& value : node.parameters)
            {
                auto parameter = juce::ValueTree("PARAMETER");
                parameter.setProperty("id", juce::String::fromUTF8(value.id.c_str()), nullptr);
                parameter.setProperty("value", value.value, nullptr);
                oldNode.addChild(parameter, -1, nullptr);
            }
            oldTree.addChild(oldNode, -1, nullptr);
            const auto oldXml = oldTree.createXml();
            expect(oldXml != nullptr);
            if (oldXml != nullptr)
            {
                fx::ChainState migrated;
                fx::Validation validation;
                expect(fx::fromValueTree(juce::ValueTree::fromXml(*oldXml), migrated, validation));
                expect(fx::toValueTree(migrated).isEquivalentTo(currentTree));
            }
        }
    }
};
}

juce::UnitTest* getFxEngineSchemaTest()
{
    static FxEngineSchemaTests test;
    return &test;
}
