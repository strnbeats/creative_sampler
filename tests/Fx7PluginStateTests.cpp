#include "../src/plugin/PluginProcessor.h"

#include <cmath>

juce::UnitTest* getFx7PluginStateTest();

namespace
{
class Fx7PluginStateTests final : public juce::UnitTest
{
public:
    Fx7PluginStateTests() : UnitTest("FX-7.2 plugin envelope state", "Plugin State") {}

    void runTest() override
    {
        juce::ScopedJuceInitialiser_GUI juceInitialiser;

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
    }
};
}

juce::UnitTest* getFx7PluginStateTest()
{
    static Fx7PluginStateTests test;
    return &test;
}
