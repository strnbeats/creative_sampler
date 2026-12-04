#include <juce_core/juce_core.h>
#include <iostream>
#include "AnalysisInfrastructureTests.h"
#include "AutoSlicePlannerTests.h"
#include "BeatGridEstimatorTests.h"
#include "HybridSlicePlannerTests.h"
#include "ADSREnvelopeTests.h"
#include "BPMAnalyzerTests.h"
#include "KeyAnalyzerTests.h"
#include "SampleEngineTests.h"
#include "SliceEngineTests.h"
#include "SlicePlaybackEngineTests.h"
#include "WorkspaceSliceStateTests.h"
#include "UiV2SliceParameterCommandTests.h"
#include "UiV2TransportCommandTests.h"
#include "TransientAnalyzerTests.h"

#include "SliceParametersPanelTests.h"

juce::UnitTest* getBasicFxProcessorTest();
juce::UnitTest* getFxEngineSchemaTest();
juce::UnitTest* getFxFactoryPresetTest();
juce::UnitTest* getFxModuleTest();
juce::UnitTest* getFxChainRuntimeTest();
juce::UnitTest* getFxVoicePoolTest();
juce::UnitTest* getUiV2SliceEditCommandTest();

namespace
{
class ConsoleUnitTestRunner final : public juce::UnitTestRunner
{
protected:
    void logMessage (const juce::String& message) override
    {
        std::cout << message << '\n';
    }
};
}

int main(int argc, char** argv)
{
    if (argc > 1 && juce::String(argv[1]) == "--benchmark")
        return runSampleEngineBenchmarks();
    if (argc > 1 && juce::String(argv[1]) == "--bpm-benchmark")
        return runBPMAnalyzerBenchmarks();
    if (argc > 1 && juce::String(argv[1]) == "--key-benchmark")
        return runKeyAnalyzerBenchmarks();
    if (argc > 1 && juce::String(argv[1]) == "--transient-benchmark")
        return runTransientAnalyzerBenchmarks();

    ConsoleUnitTestRunner runner;
    runner.setAssertOnFailure(false);
    runner.setPassesAreLogged(true);
    juce::Array<juce::UnitTest*> tests;
    if (argc > 1 && juce::String(argv[1]) == "--auto-slicing-test")
    {
        tests.add(getAutoSlicePlannerTest());
        runner.runTests(tests);
        for (auto i = 0; i < runner.getNumResults(); ++i)
            if (const auto* result = runner.getResult(i); result != nullptr && result->failures > 0)
                return 1;
        return 0;
    }
    if (argc > 1 && juce::String(argv[1]) == "--beat-grid-test")
    {
        tests.add(getBeatGridEstimatorTest());
        runner.runTests(tests);
        for (auto i = 0; i < runner.getNumResults(); ++i)
            if (const auto* result = runner.getResult(i); result != nullptr && result->failures > 0)
                return 1;
        return 0;
    }
    if (argc > 1 && juce::String(argv[1]) == "--hybrid-slicing-test")
    {
        tests.add(getHybridSlicePlannerTest());
        runner.runTests(tests);
        for (auto i = 0; i < runner.getNumResults(); ++i)
            if (const auto* result = runner.getResult(i); result != nullptr && result->failures > 0)
                return 1;
        return 0;
    }
    if (argc > 1 && juce::String(argv[1]) == "--fx-engine-schema-test")
    {
        tests.add(getFxEngineSchemaTest());
        tests.add(getBasicFxProcessorTest());
        runner.runTests(tests);
        for (auto i = 0; i < runner.getNumResults(); ++i)
            if (const auto* result = runner.getResult(i); result != nullptr && result->failures > 0)
                return 1;
        return 0;
    }
    if (argc > 1 && juce::String(argv[1]) == "--fx-factory-preset-test")
    {
        tests.add(getFxFactoryPresetTest());
        runner.runTests(tests);
        for (auto i = 0; i < runner.getNumResults(); ++i)
            if (const auto* result = runner.getResult(i); result != nullptr && result->failures > 0)
                return 1;
        return 0;
    }
    if (argc > 1 && juce::String(argv[1]) == "--fx-module-test")
    {
        tests.add(getFxModuleTest());
        runner.runTests(tests);
        for (auto i = 0; i < runner.getNumResults(); ++i)
            if (const auto* result = runner.getResult(i); result != nullptr && result->failures > 0)
                return 1;
        return 0;
    }
    if (argc > 1 && juce::String(argv[1]) == "--fx-chain-runtime-test")
    {
        tests.add(getFxChainRuntimeTest());
        runner.runTests(tests);
        for (auto i = 0; i < runner.getNumResults(); ++i)
            if (const auto* result = runner.getResult(i); result != nullptr && result->failures > 0)
                return 1;
        return 0;
    }
    if (argc > 1 && juce::String(argv[1]) == "--fx-voice-pool-test")
    {
        tests.add(getFxVoicePoolTest());
        runner.runTests(tests);
        for (auto i = 0; i < runner.getNumResults(); ++i)
            if (const auto* result = runner.getResult(i); result != nullptr && result->failures > 0)
                return 1;
        return 0;
    }
    if (argc > 1 && juce::String(argv[1]) == "--slice-playback-test")
    {
        tests.add(getSlicePlaybackEngineTest());
        runner.runTests(tests);
        for (auto i = 0; i < runner.getNumResults(); ++i)
            if (const auto* result = runner.getResult(i); result != nullptr && result->failures > 0)
                return 1;
        return 0;
    }
    if (argc > 1 && juce::String(argv[1]) == "--transient-test")
    {
        tests.add(getTransientAnalyzerTest());
        runner.runTests(tests);
        for (auto i = 0; i < runner.getNumResults(); ++i)
            if (const auto* result = runner.getResult(i); result != nullptr && result->failures > 0)
                return 1;
        return 0;
    }
    tests.add(getAnalysisInfrastructureTest());
    tests.add(getAutoSlicePlannerTest());
    tests.add(getBeatGridEstimatorTest());
    tests.add(getHybridSlicePlannerTest());
    tests.add(getADSREnvelopeTest());
    tests.add(getBPMAnalyzerTest());
    tests.add(getKeyAnalyzerTest());
    tests.add(getTransientAnalyzerTest());
    tests.add(getSliceParametersPanelTest());
    tests.add(getSliceEngineTest());
    tests.add(getWorkspaceSliceStateTest());
    tests.add(getUiV2SliceParameterCommandTest());
    tests.add(getUiV2TransportCommandTest());
    tests.add(getSlicePlaybackEngineTest());
    tests.add(getSampleEngineTest());
    tests.add(getBasicFxProcessorTest());
    tests.add(getFxEngineSchemaTest());
    tests.add(getFxFactoryPresetTest());
    tests.add(getFxModuleTest());
    tests.add(getFxChainRuntimeTest());
    tests.add(getFxVoicePoolTest());
    tests.add(getUiV2SliceEditCommandTest());
    runner.runTests(tests);

    auto failures = 0;
    for (auto i = 0; i < runner.getNumResults(); ++i)
        if (const auto* result = runner.getResult(i))
            failures += result->failures;
    return failures == 0 ? 0 : 1;
}
