#include <juce_core/juce_core.h>
#include <juce_gui_basics/juce_gui_basics.h>

juce::UnitTest* getFx7PluginStateTest();

int main()
{
    juce::ScopedJuceInitialiser_GUI juceInitialiser;
    juce::UnitTestRunner runner;
    runner.runTests(getFx7PluginStateTest());
    for (auto i = 0; i < runner.getNumResults(); ++i)
        if (const auto* result = runner.getResult(i); result != nullptr && result->failures > 0)
            return 1;
    return 0;
}
