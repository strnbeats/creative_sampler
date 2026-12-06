#include "../src/dsp/FxEngineSchema.h"

#include <cmath>
#if defined(__APPLE__) || defined(__linux__)
#include <locale.h>
#endif
#include <limits>
#include <string>
#include <vector>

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

juce::ValueTree makeFxTreeWithRawParameter(const std::string& effectType,
                                           const std::string& parameterId,
                                           const juce::var& rawValue,
                                           bool includeProperty = true)
{
    fx::ChainState state;
    state.presetId = "diagnostic-preset";
    fx::Node node;
    node.nodeId = "diagnostic-node";
    node.effectType = effectType;
    node.scope = fx::Scope::global;
    if (const auto* effect = fx::findEffect(effectType))
        for (const auto& spec : effect->parameters)
            node.parameters.push_back({ spec.id, spec.defaultValue });
    state.nodes.push_back(std::move(node));

    auto tree = fx::toValueTree(state);
    auto nodeTree = tree.getChild(0);
    const auto property = juce::Identifier("p_" + parameterId);
    if (includeProperty)
        nodeTree.setProperty(property, rawValue, nullptr);
    else
        nodeTree.removeProperty(property, nullptr);
    return tree;
}

#if defined(__APPLE__) || defined(__linux__)
struct ScopedThreadNumericLocale
{
    explicit ScopedThreadNumericLocale(const char* name)
    {
        locale = newlocale(LC_NUMERIC_MASK, name, nullptr);
        if (locale != nullptr)
        {
            previous = uselocale(locale);
            installed = previous != nullptr;
        }
    }

    ~ScopedThreadNumericLocale()
    {
        if (installed)
            uselocale(previous);
        if (locale != nullptr)
            freelocale(locale);
    }

    bool isInstalled() const noexcept { return installed; }

    locale_t locale = nullptr;
    locale_t previous = nullptr;
    bool installed = false;
};
#endif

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

        beginTest("Version 2 XML numeric parsing is strict and locale independent");
        {
            struct NumericCase
            {
                const char* effect;
                const char* parameter;
                const char* xmlValue;
                double expected;
            };
            const std::vector<NumericCase> cases {
                { "legacy-basic", "tone", "0.707", 0.707 },
                { "legacy-basic", "tone", "+0.04", 0.04 },
                { "legacy-basic", "blend", "0.04", 0.04 },
                { "Filter", "cutoffHz", "16000.0", 16000.0 },
                { "TapeSat", "bias", "-0.25", -0.25 },
                { "TapeSat", "bias", "-0.5", -0.5 },
                { "legacy-basic", "tone", "0.0", 0.0 },
                { "legacy-basic", "tone", "1.0", 1.0 },
                { "legacy-basic", "tone", "1.0e-6", 1.0e-6 },
                { "Space", "dampingHz", "2.5E+3", 2500.0 }
            };

            for (const auto& testCase : cases)
            {
                const auto source = makeFxTreeWithRawParameter(testCase.effect,
                    testCase.parameter, testCase.xmlValue);
                const auto xml = source.createXml();
                expect(xml != nullptr, "Test FX node must serialize to XML.");
                if (xml == nullptr) continue;

                const auto serialized = xml->toString();
                const auto decodedTree = juce::ValueTree::fromXml(serialized);
                fx::ChainState decoded;
                fx::Validation validation;
                const auto accepted = fx::fromValueTree(decodedTree, decoded, validation);
                expect(accepted, "Could not parse '" + juce::String(testCase.xmlValue)
                    + "' for " + testCase.effect + ". "
                    + (validation.issues.empty() ? juce::String{}
                        : juce::String::fromUTF8(validation.issues.front().detail.c_str())));
                if (!accepted || decoded.nodes.empty()) continue;

                const auto expectedId = std::string(testCase.parameter);
                const auto found = std::find_if(decoded.nodes.front().parameters.begin(),
                    decoded.nodes.front().parameters.end(), [&expectedId](const auto& parameter)
                    { return parameter.id == expectedId; });
                expect(found != decoded.nodes.front().parameters.end(),
                    "Restored FX node did not contain the tested parameter.");
                if (found != decoded.nodes.front().parameters.end())
                    expectWithinAbsoluteError(found->value, testCase.expected, 1.0e-12,
                        "Restored parameter differs from the XML numeric value.");
            }

            const auto source = makeFxTreeWithRawParameter("Filter", "cutoffHz", "16000.0");
            const auto xml = source.createXml();
            expect(xml != nullptr);
            if (xml != nullptr)
            {
                const auto serialized = xml->toString();
                fx::ChainState cLocaleState;
                fx::ChainState commaLocaleState;
                fx::Validation cValidation;
                fx::Validation commaValidation;
                bool cAccepted = false;
                bool commaAccepted = false;
                bool decimalCommaAvailable = false;
#if defined(__APPLE__) || defined(__linux__)
                {
                    ScopedThreadNumericLocale cLocale("C");
                    expect(cLocale.isInstalled(), "C numeric thread locale must be available.");
                    if (cLocale.isInstalled())
                        cAccepted = fx::fromValueTree(juce::ValueTree::fromXml(serialized),
                            cLocaleState, cValidation);
                }
                {
                    ScopedThreadNumericLocale decimalComma("de_DE.UTF-8");
                    decimalCommaAvailable = decimalComma.isInstalled()
                        && localeconv() != nullptr && localeconv()->decimal_point[0] == ',';
                    if (decimalCommaAvailable)
                    {
                        commaAccepted = fx::fromValueTree(juce::ValueTree::fromXml(serialized),
                            commaLocaleState, commaValidation);
                    }
                }
#else
                cAccepted = fx::fromValueTree(juce::ValueTree::fromXml(serialized),
                    cLocaleState, cValidation);
                commaAccepted = fx::fromValueTree(juce::ValueTree::fromXml(serialized),
                    commaLocaleState, commaValidation);
                decimalCommaAvailable = true;
#endif
                expect(cAccepted, "FX XML must parse under C locale.");
                if (decimalCommaAvailable)
                    expect(commaAccepted, "The same FX XML must parse under decimal-comma locale.");
                if (cAccepted && commaAccepted && decimalCommaAvailable)
                    expect(fx::toValueTree(cLocaleState).isEquivalentTo(
                        fx::toValueTree(commaLocaleState)),
                        "FX state differs between C and decimal-comma locales.");
            }
        }

        beginTest("Version 2 numeric failures name the exact preset, node, property and reason");
        {
            struct InvalidNumericCase
            {
                const char* value;
                const char* reason;
                bool propertyPresent = true;
            };
            const std::vector<InvalidNumericCase> cases {
                { "", "empty" },
                { "   \t", "empty" },
                { "0.707xyz", "partial parse" },
                { "NaN", "non-finite" },
                { "Inf", "non-finite" },
                { "-Inf", "non-finite" },
                { "1e9999", "overflow" },
                { "1e-9999", "underflow" },
                { "1.2", "out of range" },
                { "", "missing", false }
            };
            for (const auto& testCase : cases)
            {
                const auto source = makeFxTreeWithRawParameter("legacy-basic", "tone",
                    testCase.value, testCase.propertyPresent);
                const auto xml = source.createXml();
                expect(xml != nullptr);
                if (xml == nullptr) continue;
                const auto serialized = xml->toString();
                const auto decodedTree = juce::ValueTree::fromXml(serialized);

                auto output = fx::migrateLegacyBasicFx(0.73, 0.21, 0.42, 0.58);
                const auto outputBefore = fx::toValueTree(output);
                fx::Validation validation;
                expect(!fx::fromValueTree(decodedTree, output, validation),
                    "Invalid serialized numeric input must be rejected.");
                expect(!validation.issues.empty());
                if (!validation.issues.empty())
                {
                    const auto& detail = validation.issues.front().detail;
                    const auto message = juce::String::fromUTF8(detail.c_str());
                    expect(message.contains("preset='diagnostic-preset'"), message);
                    expect(message.contains("node='diagnostic-node'"), message);
                    expect(message.contains("effect='legacy-basic'"), message);
                    expect(message.contains("parameter='tone'"), message);
                    expect(message.contains("property='p_tone'"), message);
                    expect(message.contains(testCase.reason), message);
                    if (testCase.propertyPresent)
                        expect(message.contains("value='" + juce::String(testCase.value) + "'"), message);
                    else
                        expect(message.contains("value=<missing>"), message);
                }
                expect(fx::toValueTree(output).isEquivalentTo(outputBefore),
                    "A rejected restore must not replace the previous FX state.");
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
