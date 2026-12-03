#include "WorkspaceSliceStateTests.h"
#include "../src/slice/WorkspaceSliceState.h"
#include <juce_core/juce_core.h>
#include <array>

namespace
{
class WorkspaceSliceStateTests final : public juce::UnitTest
{
public:
    WorkspaceSliceStateTests() : UnitTest("Independent Basic and Advanced slice plans", "Slice Engine") {}

    void runTest() override
    {
        beginTest("Import creates independent full-sample plans and Basic is the initial workspace");
        WorkspaceSliceState state;
        expect(state.mode() == WorkspaceMode::basic);
        expect(state.bindSample(7101, 12000));
        expect(state.basic().sampleId() == 7101 && state.advanced().sampleId() == 7101);
        expect(state.basic().slices().size() == 1 && state.advanced().slices().size() == 1);
        expect(state.basic().slices().front().startSample == 0);
        expect(state.basic().slices().front().endSample == 12000);
        expect(state.advanced().slices().front().endSample == 12000);

        beginTest("Basic auto plan never copies into Advanced, and Advanced edits never copy back");
        const std::array<std::int64_t, 4> automaticBoundaries { 0, 4000, 8000, 12000 };
        expect(state.basic().replaceAll(7101, state.basic().revision(), automaticBoundaries));
        expect(state.basic().slices().size() == 3);
        expect(state.advanced().slices().size() == 1);
        expect(state.advanced().slices().front().startSample == 0);
        expect(state.advanced().slices().front().endSample == 12000);

        state.setMode(WorkspaceMode::advanced);
        expect(&state.active() == &state.advanced());
        expect(state.active().splitSlice(state.advanced().slices().front().id, 6000).has_value());
        expect(state.advanced().slices().size() == 2);
        expect(state.basic().slices().size() == 3);
        expect(state.basic().slices()[0].endSample == 4000);
        expect(state.basic().slices()[1].startSample == 4000);

        beginTest("Switching modes preserves each model; importing a new sample resets both");
        state.setMode(WorkspaceMode::basic);
        expect(&state.active() == &state.basic());
        expect(state.active().slices()[0].endSample == 4000);
        state.setMode(WorkspaceMode::advanced);
        expect(state.active().slices()[0].endSample == 6000);
        expect(state.bindSample(7102, 9000));
        expect(state.mode() == WorkspaceMode::advanced);
        expect(state.basic().sampleId() == 7102 && state.advanced().sampleId() == 7102);
        expect(state.basic().slices().size() == 1 && state.advanced().slices().size() == 1);
        expect(state.basic().slices().front().endSample == 9000);
        expect(state.advanced().slices().front().endSample == 9000);
    }
};
}

juce::UnitTest* getWorkspaceSliceStateTest()
{
    static WorkspaceSliceStateTests test;
    return &test;
}
