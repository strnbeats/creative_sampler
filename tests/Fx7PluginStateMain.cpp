#include <juce_core/juce_core.h>
#include <juce_gui_basics/juce_gui_basics.h>
#include <iostream>

juce::UnitTest* getFx7PluginStateTest();

int main()
{
    juce::ScopedJuceInitialiser_GUI juceInitialiser;
    class ConsoleRunner final : public juce::UnitTestRunner
    {
    protected:
        void logMessage(const juce::String& message) override { std::cout << message << '\n'; }
    } runner;
    runner.setAssertOnFailure(false);
    runner.setPassesAreLogged(false);
    runner.runTests(getFx7PluginStateTest());
    for (auto i = 0; i < runner.getNumResults(); ++i)
        if (const auto* result = runner.getResult(i); result != nullptr && result->failures > 0)
            return 1;
    return 0;
}
