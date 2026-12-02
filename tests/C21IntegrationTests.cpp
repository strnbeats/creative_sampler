#include "auto_slicing/AutoSliceSession.h"
#include "auto_slicing/NativeConservative.h"
#include "playback/SlicePlaybackEngine.h"

#include <cmath>
#include <cstdlib>
#include <future>
#include <iostream>
#include <new>
#include <stdexcept>

namespace
{
thread_local bool watchAllocations = false;
thread_local unsigned allocations = 0;
}

// Linked only into this test executable. The guarded render blocks start
// after sample, MIDI and snapshot preparation.
void* operator new(std::size_t bytes)
{
    if (watchAllocations)
        ++allocations;
    if (auto* ptr = std::malloc(bytes == 0 ? 1 : bytes))
        return ptr;
    throw std::bad_alloc();
}

void* operator new[](std::size_t bytes) { return ::operator new(bytes); }
void operator delete(void* ptr) noexcept { std::free(ptr); }
void operator delete[](void* ptr) noexcept { std::free(ptr); }
void operator delete(void* ptr, std::size_t) noexcept { std::free(ptr); }
void operator delete[](void* ptr, std::size_t) noexcept { std::free(ptr); }

namespace
{
using namespace auto_slicing;
using namespace auto_slicing::conservative;

void require(bool condition, const char* message)
{
    if (!condition)
        throw std::runtime_error(message);
}

SampleHandle fixture(bool silent = false)
{
    constexpr int frames = 80000;
    juce::AudioBuffer<float> pcm(1, frames);
    pcm.clear();
    if (!silent)
        for (int i = 0; i < frames; ++i)
            if (i / 16000 % 2 == 0)
                pcm.setSample(0, i, .6f * std::sin(i * .49f));
    SampleMetadata meta;
    meta.sampleCount = frames;
    meta.sampleRate = 16000.;
    meta.channelCount = 1;
    return std::make_shared<SampleStorage>(std::move(pcm), meta);
}

AnalysisResult analysisFor(const Source& source, bool dense)
{
    AnalysisResult analysis;
    analysis.identity = {source.sampleId, source.analysisGeneration};
    analysis.status = AnalysisStatus::completed;
    auto& transients = analysis.transients.emplace();
    transients.sampleRate = source.sampleRate;
    transients.sampleCount = source.totalFrames;
    transients.detectionStatus = TransientDetectionStatus::detected;
    if (dense)
        for (Frame frame = 8000; frame < 76000; frame += 8000)
            transients.positions.push_back({frame / source.sampleRate, 1.f, 1.f, frame,
                static_cast<double>(frame) / source.totalFrames, 1.f});
    transients.totalEventCount = transients.positions.size();
    return analysis;
}

void run()
{
    const auto sample = fixture();
    const Source source {1, 2, 3, 80000, 16000.};
    const auto sparse = analysisFor(source, false);
    const auto native = makeNativePlan(source, *sample, sparse);
    const auto repeated = makeNativePlan(source, *sample, sparse);
    require(native.baseline.plan && native.baseline.plan == makePlan(source, sparse).plan,
            "native chain reproduces Transient");
    require(native.selection.weakTransientPlan && native.selection.chosen
            && native.selection.chosen->strategy == Strategy::conservativePrototype,
            "native evidence enables a sparse plan");
    require(native.evidence == repeated.evidence && native.selection.candidates == repeated.selection.candidates
            && native.selection.chosen == repeated.selection.chosen, "chain determinism");
    const auto strong = makeNativePlan(source, *sample, analysisFor(source, true));
    require(!strong.selection.tried && strong.selection.chosen == strong.baseline.plan, "strong plan retained");
    const auto silent = extractFeatures(*fixture(true));
    require(silent && silent->empty(), "silence cannot create evidence");

    SliceEngine engine;
    SlicePlaybackEngine playback;
    playback.prepare(source.sampleRate);
    require(engine.setSample(source.sampleId, source.totalFrames), "set sample");
    playback.setCurrentSampleId(source.sampleId);
    AutoSliceSession session;
    const auto& plan = *native.selection.chosen;
    const auto older = *session.begin(source, engine);
    const auto middle = *session.begin(source, engine);
    const auto newer = *session.begin(source, engine);
    auto malformed = plan;
    malformed.boundaries[1].frame = 0;
    require(!session.apply(newer, source, malformed, sample, engine, playback)
            && engine.slices().size() == 1 && engine.revision() == newer.sliceRevision,
            "invalid plan cannot mutate model");
    auto newGeneration = source;
    ++newGeneration.analysisGeneration;
    require(!session.apply(newer, newGeneration, plan, sample, engine, playback), "stale analysis");
    auto newRevision = source;
    ++newRevision.sampleRevision;
    require(!session.apply(newer, newRevision, plan, sample, engine, playback), "stale source revision");

    require(session.apply(newer, source, plan, sample, engine, playback), "newest plan commits");
    require(!session.apply(older, source, plan, sample, engine, playback), "late older completion rejected");
    require(!session.apply(middle, source, plan, sample, engine, playback), "queued completion rejected");
    require(!session.apply(newer, source, plan, sample, engine, playback), "completion consumed once");
    require(engine.revision() == newer.sliceRevision + 1 && engine.slices().size() == plan.sliceCount(),
            "one revision for full replacement");
    for (std::size_t i = 0; i < plan.sliceCount(); ++i)
        require(engine.slices()[i].startSample == plan.boundaries[i].frame
                && engine.slices()[i].endSample == plan.boundaries[i + 1].frame, "matching model bounds");

    // Play a note for the committed region through the actual audio renderer.
    juce::AudioBuffer<float> output(2, 512);
    juce::MidiBuffer midi;
    midi.addEvent(juce::MidiMessage::noteOn(1, engine.slices().front().midiNote, juce::uint8(100)), 0);
    output.clear();
    watchAllocations = true;
    playback.process(output, midi, false);
    watchAllocations = false;
    require(allocations == 0, "C++ allocations during snapshot installation and rendering");
    require(playback.activeVoiceCount() == 1 && output.getMagnitude(0, 0, 512) > 0.f,
            "published snapshot renders the committed MIDI region");

    const auto manual = *session.begin(source, engine);
    auto background = std::async(std::launch::async, [sample, source, sparse]
    {
        return makeNativePlan(source, *sample, sparse).selection.chosen;
    });
    const auto id = engine.slices().front().id;
    const auto editedEnd = engine.slices().front().endSample + 64;
    require(engine.moveBoundary(id, SliceBoundary::end, editedEnd), "perform manual drag");
    const auto completed = background.get();
    require(completed && !session.apply(manual, source, *completed, sample, engine, playback)
            && engine.slices().front().endSample == editedEnd, "late plan preserves Advanced drag");

    const auto beforeDelete = *session.begin(source, engine);
    require(engine.deleteSlice(id) && !session.apply(beforeDelete, source, plan, sample, engine, playback),
            "late plan preserves deletion");
    const auto beforeAdd = *session.begin(source, engine);
    require(engine.createSlice(0, 64).has_value()
            && !session.apply(beforeAdd, source, plan, sample, engine, playback), "late plan preserves addition");

    const auto pending = *session.begin(source, engine);
    playback.setCurrentSampleId(9);
    const auto beforeRejectedPublish = engine.revision();
    require(!session.apply(pending, source, plan, sample, engine, playback)
            && engine.revision() == beforeRejectedPublish, "publication failure cannot change model");
    require(engine.setSample(9, source.totalFrames), "change source");
    require(!session.apply(pending, source, plan, sample, engine, playback)
            && engine.sampleId() == 9, "old plan cannot overwrite another sample");
    playback.stopVoices();
    midi.clear();
    watchAllocations = true;
    playback.process(output, midi, false);
    watchAllocations = false;
    require(allocations == 0, "C++ allocations during transition and retirement");
    playback.reclaimRetired();
}
}

int main()
{
    try { run(); }
    catch (const std::exception& e) { std::cerr << e.what() << '\n'; return 1; }
    return 0;
}
