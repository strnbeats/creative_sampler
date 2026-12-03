#include "../src/ui/UiV2SliceEditCommand.h"

juce::UnitTest* getUiV2SliceEditCommandTest();

namespace
{
juce::var editRequest(const SliceEngine& engine, SliceId sliceId, const juce::String& action,
                     std::int64_t frame = 0)
{
    auto request = juce::DynamicObject::Ptr(new juce::DynamicObject());
    request->setProperty("protocolVersion", 2);
    request->setProperty("requestId", "slice-edit-test");
    request->setProperty("sampleId", juce::String(static_cast<juce::int64>(engine.sampleId())));
    request->setProperty("revision", juce::String(static_cast<juce::int64>(engine.revision())));
    request->setProperty("sliceId", juce::String(static_cast<juce::int64>(sliceId)));
    request->setProperty("action", action);
    request->setProperty("frame", frame);
    return juce::var(request.get());
}

juce::var ack(const juce::String& requestId)
{
    auto response = juce::DynamicObject::Ptr(new juce::DynamicObject());
    response->setProperty("protocolVersion", 2);
    response->setProperty("type", "ack");
    response->setProperty("requestId", requestId);
    response->setProperty("ok", true);
    auto body = juce::DynamicObject::Ptr(new juce::DynamicObject());
    body->setProperty("type", "snapshot");
    response->setProperty("result", juce::var(body.get()));
    return juce::var(response.get());
}

class UiV2SliceEditCommandTests final : public juce::UnitTest
{
public:
    UiV2SliceEditCommandTests() : UnitTest("UI v2 Slice Edit Bridge", "Bridge") {}

    void runTest() override
    {
        beginTest("Split, paired boundary movement and boundary deletion update the authoritative plan");
        SliceEngine engine;
        expect(engine.setSample(981, 4096));
        const auto initialId = engine.slices().front().id;
        const auto snapshot = [](const juce::String& id) { return ack(id); };
        auto response = ui_v2_slice_edit::apply(editRequest(engine, initialId, "split"), engine,
                                                engine.sampleId(), snapshot);
        expect(response.getDynamicObject()->getProperty("ok").toString() == "1");
        expect(engine.slices().size() == 2 && engine.isValid());
        const auto secondId = engine.slices()[1].id;
        response = ui_v2_slice_edit::apply(editRequest(engine, initialId, "moveEnd", 2300), engine,
                                           engine.sampleId(), snapshot);
        expect(response.getDynamicObject()->getProperty("ok").toString() == "1");
        expect(engine.slices()[0].endSample == 2300 && engine.slices()[1].startSample == 2300);
        response = ui_v2_slice_edit::apply(editRequest(engine, secondId, "deleteBoundary"), engine,
                                           engine.sampleId(), snapshot);
        expect(response.getDynamicObject()->getProperty("ok").toString() == "1");
        expect(engine.slices().size() == 1 && engine.slices().front().startSample == 0
               && engine.slices().front().endSample == 4096 && engine.isValid());

        beginTest("Stale and out-of-range edits are rejected without changing the model");
        const auto before = engine.slices();
        auto stale = editRequest(engine, engine.slices().front().id, "split");
        stale.getDynamicObject()->setProperty("revision", "1");
        response = ui_v2_slice_edit::apply(stale, engine, engine.sampleId(), snapshot);
        expect(response.getDynamicObject()->getProperty("ok").toString() == "0");
        response = ui_v2_slice_edit::apply(editRequest(engine, engine.slices().front().id, "moveEnd", 0), engine,
                                           engine.sampleId(), snapshot);
        expect(response.getDynamicObject()->getProperty("ok").toString() == "0");
        expect(engine.slices().size() == before.size() && engine.slices().front().endSample == before.front().endSample);
    }
};
}

juce::UnitTest* getUiV2SliceEditCommandTest()
{
    static UiV2SliceEditCommandTests test;
    return &test;
}
