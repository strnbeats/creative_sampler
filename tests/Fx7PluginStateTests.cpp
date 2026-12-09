#include "../src/plugin/PluginProcessor.h"
#include "../src/import/AudioImportService.h"
#include "../src/dsp/FxFactoryPresets.h"
#include <juce_audio_formats/juce_audio_formats.h>

#include <algorithm>
#include <cmath>
#include <iostream>
#include <limits>

juce::UnitTest* getFx7PluginStateTest();

namespace
{
juce::File makeTestWav(int frames = 2048, int channels = 2)
{
    auto file = juce::File::getSpecialLocation(juce::File::tempDirectory)
        .getChildFile("creative_sampler_state_" + juce::String(juce::Time::getHighResolutionTicks()) + ".wav");
    auto stream = file.createOutputStream();
    if (stream == nullptr)
        return {};
    juce::AudioBuffer<float> audio(channels, frames);
    for (int channel = 0; channel < channels; ++channel)
        for (int frame = 0; frame < frames; ++frame)
            audio.setSample(channel, frame, 0.6f * std::sin(static_cast<float>(frame * 0.031 + channel * 0.4)));
    std::unique_ptr<juce::OutputStream> output = std::move(stream);
    const auto options = juce::AudioFormatWriterOptions().withSampleRate(48000.0)
        .withNumChannels(channels).withBitsPerSample(24);
    auto writer = juce::WavAudioFormat().createWriterFor(output, options);
    if (writer == nullptr || !writer->writeFromAudioSampleBuffer(audio, 0, frames))
        return {};
    writer.reset();
    return file;
}

juce::ValueTree findFxNode(const juce::ValueTree& tree, const juce::String& nodeId)
{
    if (tree.hasType("NODE") && tree.getProperty("nodeId").toString() == nodeId)
        return tree;
    for (int child = 0; child < tree.getNumChildren(); ++child)
        if (auto match = findFxNode(tree.getChild(child), nodeId); match.isValid())
            return match;
    return {};
}

const juce::XmlElement* findFxNode(const juce::XmlElement& xml, const juce::String& nodeId)
{
    if (xml.hasTagName("NODE") && xml.getStringAttribute("nodeId") == nodeId)
        return &xml;
    for (auto* child = xml.getFirstChildElement(); child != nullptr; child = child->getNextElement())
        if (const auto* match = findFxNode(*child, nodeId); match != nullptr)
            return match;
    return nullptr;
}

juce::String varType(const juce::var& value)
{
    if (value.isBool()) return "bool";
    if (value.isInt()) return "int";
    if (value.isInt64()) return "int64";
    if (value.isDouble()) return "double";
    if (value.isString()) return "string";
    if (value.isBinaryData()) return "binary";
    return "other";
}

void dumpFxTreeStage(const juce::String& stage, const juce::String& presetId,
                     const juce::ValueTree& tree, const juce::String& nodeId,
                     const juce::String& effectType, const juce::String& parameterName)
{
    const auto node = findFxNode(tree, nodeId);
    std::cout << "FX_XML_DIAG|stage=" << stage << "|preset=" << presetId
              << "|nodeId=" << nodeId << "|effectType=" << effectType
              << "|rootTreeType=" << tree.getType().toString();
    if (!node.isValid())
    {
        std::cout << "|treeType=" << tree.getType().toString()
                  << "|node=MISSING\n" << std::flush;
        return;
    }

    std::cout << "|treeType=" << node.getType().toString()
              << "|propertyCount=" << node.getNumProperties() << "|properties=[";
    for (int index = 0; index < node.getNumProperties(); ++index)
    {
        if (index != 0) std::cout << ",";
        const auto name = node.getPropertyName(index).toString();
        const auto value = node.getProperty(node.getPropertyName(index));
        std::cout << name << ":" << varType(value) << "=" << value.toString();
    }
    const auto property = juce::Identifier(parameterName);
    const auto exists = node.hasProperty(property);
    const auto value = node.getProperty(property);
    std::cout << "]|parameter=" << parameterName << "|present=" << (exists ? "true" : "false")
              << "|varType=" << (exists ? varType(value) : juce::String("<missing>"))
              << "|value=" << (exists ? value.toString() : juce::String("<missing>"))
              << "|children=" << node.getNumChildren() << "\n" << std::flush;
}

void dumpFxXmlStage(const juce::String& stage, const juce::String& presetId,
                    const juce::XmlElement* xml, const juce::String& nodeId,
                    const juce::String& effectType, const juce::String& propertyName)
{
    std::cout << "FX_XML_DIAG|stage=" << stage << "|preset=" << presetId
              << "|nodeId=" << nodeId << "|effectType=" << effectType;
    if (xml == nullptr)
    {
        std::cout << "|xml=MISSING\n" << std::flush;
        return;
    }

    const auto* node = findFxNode(*xml, nodeId);
    std::cout << "|rootTag=" << xml->getTagName();
    if (node == nullptr)
    {
        std::cout << "|node=MISSING\n" << std::flush;
        return;
    }
    std::cout << "|nodeTag=" << node->getTagName()
              << "|attributeCount=" << node->getNumAttributes()
              << "|attributes=[";
    for (int index = 0; index < node->getNumAttributes(); ++index)
    {
        if (index != 0) std::cout << ",";
        std::cout << node->getAttributeName(index) << ":string="
                  << node->getAttributeValue(index);
    }
    std::cout << "]|attribute=" << propertyName << "|present="
              << (node->hasAttribute(propertyName) ? "true" : "false")
              << "|value=" << (node->hasAttribute(propertyName)
                    ? node->getStringAttribute(propertyName) : juce::String("<missing>"))
              << "|element=" << node->toString().replace("\r", "").replace("\n", " ")
              << "\n" << std::flush;
}

class Fx7PluginStateTests final : public juce::UnitTest
{
public:
    Fx7PluginStateTests() : UnitTest("FX-7.2 plugin envelope state", "Plugin State") {}

    void runTest() override
    {
        juce::ScopedJuceInitialiser_GUI juceInitialiser;

        beginTest("First factory lookup returns complete presets with stable addresses");
        {
            const auto* pinkMeltdown = fx::findFactoryPreset("pink-meltdown");
            const auto& presets = fx::factoryPresets();
            expectEquals(static_cast<int>(presets.size()), 11);
            expect(pinkMeltdown == &presets.front());
            expect(&fx::factoryPresets() == &presets);
            for (const auto& preset : presets)
            {
                expect(fx::findFactoryPreset(preset.id) == &preset);
                if (preset.id != "initial")
                {
                    for (const auto& issue : fx::validate(preset.chain, true).issues)
                        expect(false, juce::String(preset.id) + " / " + juce::String(issue.nodeId)
                            + ": " + juce::String(issue.detail));
                }
            }

            const auto* initial = fx::findFactoryPreset("initial");
            expect(initial != nullptr);
            if (initial != nullptr)
            {
                expect(initial->chain.nodes.empty());
                const auto initialTree = fx::toFactoryPresetValueTree(initial->id, initial->chain);
                const auto initialEngineTree = initialTree.getChildWithName("FX_ENGINE_STATE");
                expect(initialEngineTree.isValid() && initialEngineTree.getNumChildren() == 0);
            }
        }

        beginTest("New projects default to Gate and ADSR round-trips through plugin state");
        {
            CreativeSamplerAudioProcessor source;
            auto gate = source.basicEnvelopeParameters();
            expectEquals(gate.attackSeconds, 0.0f);
            expectEquals(gate.decaySeconds, 0.0f);
            expectEquals(gate.sustainLevel, 1.0f);
            expectEquals(gate.releaseSeconds, 0.0f);

            expect(source.setBasicEnvelopeParameter("attack", 0.123f));
            expect(source.setBasicEnvelopeParameter("decay", 0.234f));
            expect(source.setBasicEnvelopeParameter("sustain", 0.567f));
            expect(source.setBasicEnvelopeParameter("release", 0.345f));
            const auto savedEnvelope = source.basicEnvelopeParameters();

            juce::MemoryBlock state;
            source.getStateInformation(state);
            expect(state.getSize() > 0);

            CreativeSamplerAudioProcessor restored;
            restored.setStateInformation(state.getData(), static_cast<int>(state.getSize()));
            const auto roundTrip = restored.basicEnvelopeParameters();
            expectWithinAbsoluteError(roundTrip.attackSeconds, savedEnvelope.attackSeconds, 0.001f);
            expectWithinAbsoluteError(roundTrip.decaySeconds, savedEnvelope.decaySeconds, 0.001f);
            expectWithinAbsoluteError(roundTrip.sustainLevel, savedEnvelope.sustainLevel, 0.001f);
            expectWithinAbsoluteError(roundTrip.releaseSeconds, savedEnvelope.releaseSeconds, 0.001f);

            expect(restored.setWorkspaceMode(WorkspaceMode::advanced));
            expect(restored.setWorkspaceMode(WorkspaceMode::basic));
            const auto afterWorkspaceSwitch = restored.basicEnvelopeParameters();
            expectEquals(afterWorkspaceSwitch.attackSeconds, roundTrip.attackSeconds);
            expectEquals(afterWorkspaceSwitch.decaySeconds, roundTrip.decaySeconds);
            expectEquals(afterWorkspaceSwitch.sustainLevel, roundTrip.sustainLevel);
            expectEquals(afterWorkspaceSwitch.releaseSeconds, roundTrip.releaseSeconds);

            auto legacyXml = juce::AudioProcessor::getXmlFromBinary(
                state.getData(), static_cast<int>(state.getSize()));
            expect(legacyXml != nullptr);
            if (legacyXml != nullptr)
            {
                if (auto* custom = legacyXml->getChildByName("CREATIVE_SAMPLER_STATE"))
                    legacyXml->removeChildElement(custom, true);
                for (int child = legacyXml->getNumChildElements(); --child >= 0;)
                {
                    auto* element = legacyXml->getChildElement(child);
                    if (element == nullptr || !element->hasAttribute("id"))
                        continue;
                    const auto id = element->getStringAttribute("id");
                    if (id == "basic_env_attack" || id == "basic_env_decay"
                        || id == "basic_env_sustain" || id == "basic_env_release")
                        legacyXml->removeChildElement(element, true);
                }
                juce::MemoryBlock oldState;
                juce::AudioProcessor::copyXmlToBinary(*legacyXml, oldState);
                CreativeSamplerAudioProcessor oldProject;
                oldProject.setStateInformation(oldState.getData(), static_cast<int>(oldState.getSize()));
                const auto migrated = oldProject.basicEnvelopeParameters();
                expectEquals(migrated.attackSeconds, 0.0f);
                expectEquals(migrated.decaySeconds, 0.0f);
                expectEquals(migrated.sustainLevel, 1.0f);
                expectEquals(migrated.releaseSeconds, 0.0f);
            }
        }

        beginTest("Factory preset ID and macro values round-trip for every factory preset");
        {
            CreativeSamplerAudioProcessor source;
            auto* choice = dynamic_cast<juce::RangedAudioParameter*>(
                source.parameterState().getParameter("fx_preset"));
            expect(choice != nullptr);
            if (choice != nullptr)
                for (std::size_t index = 0; index < fx::factoryPresets().size(); ++index)
                {
                    const auto& preset = fx::factoryPresets()[index];
                    const auto directEngineTree = fx::toValueTree(preset.chain);
                    const auto factoryTree = fx::toFactoryPresetValueTree(preset.id, preset.chain);
                    const auto wrappedEngineTree = factoryTree.getChildWithName("FX_ENGINE_STATE");

                    expect(wrappedEngineTree.isEquivalentTo(directEngineTree),
                        "Factory wrapper conversion must preserve the ChainState ValueTree.");
                    expectEquals(static_cast<int>(preset.chain.nodes.size()),
                                 wrappedEngineTree.getNumChildren());
                    for (std::size_t nodeIndex = 0; nodeIndex < preset.chain.nodes.size(); ++nodeIndex)
                    {
                        const auto& sourceNode = preset.chain.nodes[nodeIndex];
                        const auto treeNode = wrappedEngineTree.getChild(static_cast<int>(nodeIndex));
                        const auto* effect = fx::findEffect(sourceNode.effectType);
                        expect(effect != nullptr, "Factory chain node must resolve to an effect schema.");
                        if (effect == nullptr) continue;
                        expectEquals(static_cast<int>(sourceNode.parameters.size()),
                                     static_cast<int>(effect->parameters.size()),
                            "Factory node parameter count differs from its effect schema.");
                        expectEquals(treeNode.getNumProperties(), 5 + static_cast<int>(sourceNode.parameters.size()),
                            "FX node ValueTree must retain every source parameter property.");
                        for (const auto& sourceParameter : sourceNode.parameters)
                        {
                            const auto property = juce::Identifier("p_" + sourceParameter.id);
                            expect(treeNode.hasProperty(property),
                                "FX node ValueTree is missing p_" + juce::String(sourceParameter.id.c_str()));
                            if (treeNode.hasProperty(property))
                                expectWithinAbsoluteError(static_cast<double>(treeNode.getProperty(property)),
                                    sourceParameter.value, 0.0,
                                    "FX node ValueTree changed parameter "
                                        + juce::String(sourceParameter.id.c_str()));
                        }
                    }
                    if ((preset.id == "digital-heartbeat" || preset.id == "angel-exe"
                         || preset.id == "pink-meltdown") && !preset.chain.nodes.empty())
                    {
                        const auto& problemNode = preset.chain.nodes.front();
                        const auto problemParameter = preset.id == "digital-heartbeat" ? "mode"
                            : (preset.id == "angel-exe" ? "bitDepth" : "driveDb");
                        const auto sourceParameter = std::find_if(problemNode.parameters.begin(),
                            problemNode.parameters.end(), [problemParameter](const auto& item)
                            { return item.id == problemParameter; });
                        expect(sourceParameter != problemNode.parameters.end(),
                            "Preset source ChainState must contain the reported problem parameter.");
                        if (sourceParameter != problemNode.parameters.end())
                        {
                            const auto property = juce::Identifier("p_" + sourceParameter->id);
                            expect(wrappedEngineTree.getChild(0).hasProperty(property),
                                "Factory conversion must preserve the reported problem parameter.");
                            const auto expectedValue = preset.id == "digital-heartbeat" ? 0.0
                                : (preset.id == "angel-exe" ? 18.0 : 8.0);
                            expectWithinAbsoluteError(sourceParameter->value, expectedValue, 0.0,
                                "Factory preset source parameter does not match the expected value.");
                        }
                    }
                    auto factoryXml = factoryTree.createXml();
                    const auto isDiagnosticPreset = preset.id == "digital-heartbeat"
                        || preset.id == "angel-exe";
                    const auto diagnosticNodeId = preset.id == "digital-heartbeat"
                        ? juce::String("Filter") : juce::String("Bitcrush");
                    const auto diagnosticEffect = diagnosticNodeId;
                    const auto diagnosticParameter = preset.id == "digital-heartbeat"
                        ? juce::String("p_mode") : juce::String("p_bitDepth");
                    if (isDiagnosticPreset)
                    {
                        dumpFxTreeStage("A.factory-tree", preset.id.c_str(), factoryTree,
                            diagnosticNodeId, diagnosticEffect, diagnosticParameter);
                        dumpFxXmlStage("B.factory-createXml", preset.id.c_str(), factoryXml.get(),
                            diagnosticNodeId, diagnosticEffect, diagnosticParameter);
                    }
                    expect(factoryXml != nullptr, "Factory preset ValueTree must serialize to XML.");
                    if (factoryXml != nullptr)
                    {
                        const auto decodedFactoryTree = juce::ValueTree::fromXml(*factoryXml);
                        if (isDiagnosticPreset)
                        {
                            dumpFxTreeStage("D.factory-fromXml", preset.id.c_str(), decodedFactoryTree,
                                diagnosticNodeId, diagnosticEffect, diagnosticParameter);
                        }
                        std::string decodedId, decodeError;
                        fx::ChainState decodedChain;
                        expect(fx::fromFactoryPresetValueTree(decodedFactoryTree, decodedId,
                            decodedChain, decodeError),
                            "Factory ValueTree/XML round-trip failed: " + juce::String::fromUTF8(decodeError.c_str()));
                        expectEquals(juce::String(decodedId.c_str()), juce::String(preset.id.c_str()));
                        expect(fx::toValueTree(decodedChain).isEquivalentTo(fx::toValueTree(preset.chain)),
                            "Factory ValueTree/XML round-trip changed the executable chain.");
                    }
                    juce::MemoryBlock original;
                    source.getStateInformation(original);
                    auto xml = juce::AudioProcessor::getXmlFromBinary(
                        original.getData(), static_cast<int>(original.getSize()));
                    expect(xml != nullptr);
                    if (xml == nullptr) continue;
                    auto tree = juce::ValueTree::fromXml(*xml);
                    if (auto old = tree.getChildWithName("FX_FACTORY_STATE"); old.isValid())
                        tree.removeChild(old, nullptr);
                    tree.addChild(fx::toFactoryPresetValueTree(preset.id, preset.chain), -1, nullptr);
                    if (auto node = tree.getChildWithProperty("id", "fx_preset"); node.isValid())
                        node.setProperty("value", static_cast<float>(index + 1), nullptr);
                    std::array<float, 6> expected {};
                    for (std::size_t slot = 0; slot < expected.size(); ++slot)
                    {
                        expected[slot] = static_cast<float>((index + slot + 1) % 10) / 10.0f;
                        if (auto node = tree.getChildWithProperty("id",
                                "fx_macro_" + juce::String(static_cast<int>(slot + 1))); node.isValid())
                            node.setProperty("value", expected[slot], nullptr);
                    }
                    if (isDiagnosticPreset)
                    {
                        dumpFxTreeStage("A.project-state", preset.id.c_str(), tree,
                            diagnosticNodeId, diagnosticEffect, diagnosticParameter);
                    }
                    auto stateXml = tree.createXml();
                    juce::MemoryBlock saved;
                    if (stateXml != nullptr) juce::AudioProcessor::copyXmlToBinary(*stateXml, saved);
                    expect(stateXml != nullptr && saved.getSize() > 0,
                        "Project state must serialize before factory preset restoration.");
                    if (stateXml != nullptr && saved.getSize() > 0)
                    {
                        if (isDiagnosticPreset)
                        {
                            dumpFxXmlStage("B.project-createXml", preset.id.c_str(), stateXml.get(),
                                diagnosticNodeId, diagnosticEffect, diagnosticParameter);
                        }
                        const auto decodedProjectTree = juce::ValueTree::fromXml(*stateXml);
                        std::string decodedId, decodeError;
                        fx::ChainState decodedChain;
                        expect(fx::fromFactoryPresetValueTree(
                            decodedProjectTree.getChildWithName("FX_FACTORY_STATE"), decodedId,
                            decodedChain, decodeError),
                            "Project XML round-trip failed: " + juce::String::fromUTF8(decodeError.c_str()));
                        expect(fx::toValueTree(decodedChain).isEquivalentTo(fx::toValueTree(preset.chain)),
                            "Project XML round-trip changed the executable factory chain.");

                        auto binaryDecodedXml = juce::AudioProcessor::getXmlFromBinary(
                            saved.getData(), static_cast<int>(saved.getSize()));
                        if (isDiagnosticPreset)
                        {
                            dumpFxXmlStage("C.project-getXmlFromBinary", preset.id.c_str(),
                                binaryDecodedXml.get(), diagnosticNodeId, diagnosticEffect,
                                diagnosticParameter);
                        }
                        expect(binaryDecodedXml != nullptr, "JUCE binary state must decode to XML.");
                        if (binaryDecodedXml != nullptr)
                        {
                            const auto decodedBinaryTree = juce::ValueTree::fromXml(*binaryDecodedXml);
                            if (isDiagnosticPreset)
                            {
                                dumpFxTreeStage("D.project-binary-fromXml", preset.id.c_str(),
                                    decodedBinaryTree, diagnosticNodeId, diagnosticEffect,
                                    diagnosticParameter);
                            }
                            expect(fx::fromFactoryPresetValueTree(
                                decodedBinaryTree.getChildWithName("FX_FACTORY_STATE"), decodedId,
                                decodedChain, decodeError),
                                "JUCE binary round-trip failed: " + juce::String::fromUTF8(decodeError.c_str()));
                            expect(fx::toValueTree(decodedChain).isEquivalentTo(fx::toValueTree(preset.chain)),
                                "JUCE binary round-trip changed the executable factory chain.");
                        }
                    }
                    CreativeSamplerAudioProcessor restored;
                    restored.setStateInformation(saved.getData(), static_cast<int>(saved.getSize()));
                    const auto display = restored.factoryMacroDisplaySnapshot();
                    expectEquals(juce::String(display.presetId.c_str()), juce::String(preset.id.c_str()),
                        "Restore status: " + restored.importStatus());
                    expectEquals(juce::String(display.presetName.c_str()), juce::String(preset.name.c_str()));
                    auto* restoredChoice = dynamic_cast<juce::RangedAudioParameter*>(
                        restored.parameterState().getParameter("fx_preset"));
                    const auto* restoredRawChoice = restored.parameterState().getRawParameterValue("fx_preset");
                    expect(restoredChoice != nullptr && restoredRawChoice != nullptr);
                    if (restoredChoice != nullptr && restoredRawChoice != nullptr)
                        expectEquals(static_cast<int>(std::lround(
                            restoredRawChoice->load(std::memory_order_relaxed))),
                            static_cast<int>(index + 1));
                    for (std::size_t slot = 0; slot < expected.size(); ++slot)
                        expectWithinAbsoluteError(static_cast<float>(display.macros[slot].value),
                                                  expected[slot], 0.001f);
                    juce::MemoryBlock savedAgain;
                    restored.getStateInformation(savedAgain);
                    auto restoredXml = juce::AudioProcessor::getXmlFromBinary(
                        savedAgain.getData(), static_cast<int>(savedAgain.getSize()));
                    expect(restoredXml != nullptr);
                    if (restoredXml != nullptr)
                    {
                        const auto restoredTree = juce::ValueTree::fromXml(*restoredXml);
                        std::string id, error;
                        fx::ChainState chain;
                        expect(fx::fromFactoryPresetValueTree(restoredTree.getChildWithName("FX_FACTORY_STATE"),
                            id, chain, error), juce::String::fromUTF8(error.c_str()));
                        expectEquals(juce::String(id.c_str()), juce::String(preset.id.c_str()));
                        expectEquals(static_cast<int>(chain.nodes.size()),
                                     static_cast<int>(preset.chain.nodes.size()));
                        for (std::size_t nodeIndex = 0; nodeIndex < chain.nodes.size(); ++nodeIndex)
                        {
                            const auto& actual = chain.nodes[nodeIndex];
                            const auto& expectedNode = preset.chain.nodes[nodeIndex];
                            expect(actual.nodeId == expectedNode.nodeId);
                            expect(actual.effectType == expectedNode.effectType);
                            expect(actual.enabled == expectedNode.enabled);
                            expectWithinAbsoluteError(actual.mix, expectedNode.mix, 1.0e-9);
                            expectEquals(static_cast<int>(actual.parameters.size()),
                                         static_cast<int>(expectedNode.parameters.size()));
                            for (std::size_t parameterIndex = 0;
                                 parameterIndex < std::min(actual.parameters.size(), expectedNode.parameters.size());
                                 ++parameterIndex)
                            {
                                expect(actual.parameters[parameterIndex].id == expectedNode.parameters[parameterIndex].id);
                                expectWithinAbsoluteError(actual.parameters[parameterIndex].value,
                                    expectedNode.parameters[parameterIndex].value, 1.0e-9);
                            }
                        }
                    }
                }

            beginTest("Previously missing FX nodes retain all factory parameter values");
            const struct
            {
                const char* presetId;
                const char* nodeId;
                std::vector<fx::ParameterValue> parameters;
            } expectations[] {
                { "pink-meltdown", "TapeSat",
                  { { "driveDb", 8.0 }, { "bias", 0.0 }, { "toneHz", 12000.0 }, { "mix", 1.0 } } },
                { "digital-heartbeat", "Filter",
                  { { "mode", 0.0 }, { "cutoffHz", 16000.0 }, { "resonanceQ", 1.4 }, { "mix", 1.0 } } },
                { "angel-exe", "Bitcrush",
                  { { "bitDepth", 18.0 }, { "holdRateHz", 32000.0 }, { "jitter", 0.0 },
                    { "ditherEnabled", 0.0 }, { "mix", 0.16 } } }
            };
            for (const auto& expected : expectations)
            {
                const auto* preset = fx::findFactoryPreset(expected.presetId);
                expect(preset != nullptr, expected.presetId);
                if (preset == nullptr) continue;

                const auto factoryTree = fx::toFactoryPresetValueTree(preset->id, preset->chain);
                const auto node = findFxNode(factoryTree, expected.nodeId);
                const auto context = juce::String(expected.presetId) + " / " + expected.nodeId;
                expect(node.isValid(), context);
                expectEquals(node.getNumProperties(), 5 + static_cast<int>(expected.parameters.size()), context);
                for (const auto& parameter : expected.parameters)
                {
                    const auto property = juce::Identifier("p_" + parameter.id);
                    const auto description = context + " / " + property.toString();
                    expect(node.hasProperty(property), description);
                    if (node.hasProperty(property))
                    {
                        const auto value = node.getProperty(property);
                        expect(value.isDouble(), description);
                        expectEquals(static_cast<double>(value), parameter.value, description);
                    }
                }
            }

            beginTest("toValueTree preserves parameters from an independently constructed ChainState");
            fx::ChainState directChain;
            directChain.presetId = "conversion-diagnostic";
            directChain.nodes.push_back({ "manual-filter", "Filter", fx::Scope::global, true, 0.75,
                { { "mode", 2.0 }, { "cutoffHz", 1234.5 }, { "resonanceQ", 1.25 }, { "mix", 0.75 } } });
            directChain.nodes.push_back({ "manual-crush", "Bitcrush", fx::Scope::global, true, 0.4,
                { { "bitDepth", 17.0 }, { "holdRateHz", 12345.0 }, { "jitter", 0.3 },
                  { "ditherEnabled", 1.0 }, { "mix", 0.42 } } });
            const auto directTree = fx::toValueTree(directChain);
            expectEquals(directTree.getNumChildren(), static_cast<int>(directChain.nodes.size()));
            for (std::size_t nodeIndex = 0; nodeIndex < directChain.nodes.size(); ++nodeIndex)
            {
                const auto& sourceNode = directChain.nodes[nodeIndex];
                const auto treeNode = directTree.getChild(static_cast<int>(nodeIndex));
                expectEquals(treeNode.getNumProperties(), 5 + static_cast<int>(sourceNode.parameters.size()));
                for (const auto& sourceParameter : sourceNode.parameters)
                {
                    const auto property = juce::Identifier("p_" + sourceParameter.id);
                    expect(treeNode.hasProperty(property));
                    if (treeNode.hasProperty(property))
                        expectWithinAbsoluteError(static_cast<double>(treeNode.getProperty(property)),
                            sourceParameter.value, 0.0);
                }
            }
        }

        beginTest("Embedded PCM decoder and independent slice state validate serialized content");
        {
            expect(AudioImporter::supportsFileExtension("wav"));
            expect(AudioImporter::supportsFileExtension("aiff"));
            expect(!AudioImporter::supportsFileExtension("creative-sampler-unsupported"));
            const auto wav = makeTestWav();
            expect(wav.existsAsFile());
            AudioImporter importer;
            const auto original = importer.load(wav);
            expect(original.succeeded(), original.error);
            if (original.succeeded())
            {
                juce::MemoryOutputStream bytes;
                for (int frame = 0; frame < original.sample->audio().getNumSamples(); ++frame)
                    for (int channel = 0; channel < original.sample->audio().getNumChannels(); ++channel)
                        bytes.writeFloat(original.sample->audio().getSample(channel, frame));
                const auto encoded = bytes.getMemoryBlock().toBase64Encoding();
                auto decoded = importer.loadEmbedded(original.sample->metadata(), encoded);
                expect(decoded.succeeded(), decoded.error);
                if (decoded.succeeded())
                    for (int channel = 0; channel < original.sample->audio().getNumChannels(); ++channel)
                        for (int frame = 0; frame < original.sample->audio().getNumSamples(); ++frame)
                            expectEquals(decoded.sample->audio().getSample(channel, frame),
                                         original.sample->audio().getSample(channel, frame));
                expect(!importer.loadEmbedded(original.sample->metadata(), "not-base64").succeeded());
                auto invalidMetadata = original.sample->metadata();
                invalidMetadata.sampleRate = 0.0;
                expect(!importer.loadEmbedded(invalidMetadata, encoded).succeeded());
                invalidMetadata = original.sample->metadata();
                invalidMetadata.sampleCount = std::numeric_limits<juce::int64>::max();
                expect(!importer.loadEmbedded(invalidMetadata, encoded).succeeded());
            }
            wav.deleteFile();

            const auto testPlan = [](std::uint64_t sampleId, std::int64_t split)
            {
                SliceEngine engine;
                if (!engine.setSample(sampleId, 2048)) return false;
                const auto first = engine.slices().front().id;
                const auto second = engine.splitSlice(first, split);
                if (!second || !engine.setMidiNote(*second, static_cast<int>(split % 128))) return false;
                std::vector<Slice> saved = engine.slices();
                SliceEngine restored;
                if (!restored.restoreSerializedState(sampleId + 1, 2048, saved)
                    || restored.slices().size() != saved.size())
                    return false;
                for (std::size_t i = 0; i < saved.size(); ++i)
                    if (restored.slices()[i].id != saved[i].id
                        || restored.slices()[i].startSample != saved[i].startSample
                        || restored.slices()[i].endSample != saved[i].endSample
                        || restored.slices()[i].midiNote != saved[i].midiNote
                        || !(restored.slices()[i].parameters == saved[i].parameters))
                        return false;
                return true;
            };
            expect(testPlan(41, 700));
            expect(testPlan(41, 1300));

            SliceEngine wholePlan;
            expect(wholePlan.setSample(51, 2048));
            SliceEngine restoredWhole;
            expect(restoredWhole.restoreSerializedState(52, 2048, wholePlan.slices()));
            expectEquals(static_cast<int>(restoredWhole.slices().size()), 1);
            expectEquals(restoredWhole.slices().front().startSample, static_cast<std::int64_t>(0));
            expectEquals(restoredWhole.slices().front().endSample, static_cast<std::int64_t>(2048));
            auto invalidPlan = wholePlan.slices();
            invalidPlan.front().endSample = 2047;
            expect(!restoredWhole.restoreSerializedState(53, 2048, invalidPlan),
                   "A plan with incomplete PCM coverage must be rejected.");
            expectEquals(restoredWhole.slices().front().endSample, static_cast<std::int64_t>(2048),
                         "Rejecting an invalid restore must leave the prior plan unchanged.");
            SliceEngine shortPlan;
            expect(shortPlan.setSample(61, 32));
            expect(shortPlan.slices().empty());
            SliceEngine restoredShort;
            expect(restoredShort.restoreSerializedState(62, 32, shortPlan.slices()));
            expectEquals(restoredShort.sampleCount(), static_cast<std::int64_t>(32));
            expect(restoredShort.slices().empty());
            expect(!restoredShort.restoreSerializedState(63, 2048, {}));
        }

    }
};
}

juce::UnitTest* getFx7PluginStateTest()
{
    static Fx7PluginStateTests test;
    return &test;
}
