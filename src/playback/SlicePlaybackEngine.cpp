#include "SlicePlaybackEngine.h"
#include <algorithm>
#include <cmath>
#include <new>

static_assert(std::atomic<SlicePlaybackSnapshot*>::is_always_lock_free,
              "Slice snapshot handoff must use lock-free pointer atomics.");
static_assert(std::atomic<std::uint64_t>::is_always_lock_free,
              "Slice identity handoff must use lock-free 64-bit atomics.");
static_assert(SlicePlaybackEngine::maximumVoices == fx::dsp::FxVoicePoolSnapshot::maximumVoices,
              "Slice voice count and prepared FX pool capacity must agree.");

SlicePlaybackEngine::SlicePlaybackEngine() noexcept
{
    volumeSmoother.reset(outputRate, 0.005);
    volumeSmoother.setCurrentAndTargetValue(1.0f);
}

SlicePlaybackEngine::~SlicePlaybackEngine()
{
    delete pendingSnapshot.exchange(nullptr, std::memory_order_acq_rel);
    delete pendingInstall;
    delete activeSnapshot;
    for (auto* snapshot : voiceHeldSnapshots)
        delete snapshot;
    while (auto* snapshot = retiredSnapshots.pop())
        delete snapshot;
}

void SlicePlaybackEngine::prepare(double sampleRate) noexcept
{
    if (std::isfinite(sampleRate) && sampleRate > 0.0)
        outputRate = sampleRate;
    for (auto& voice : voices)
        voice.prepare(outputRate);
    volumeSmoother.reset(outputRate, 0.005);
    volumeSmoother.setCurrentAndTargetValue(requestedVolume.load(std::memory_order_relaxed));
    stopRequested.store(false, std::memory_order_relaxed);
    lastPublishedVoiceCount.store(0, std::memory_order_relaxed);
    for (auto& note : activeNotes)
        note.store(false, std::memory_order_relaxed);
}

void SlicePlaybackEngine::setCurrentSampleId(std::uint64_t sampleId) noexcept
{
    requestedSampleId.store(sampleId, std::memory_order_release);
    requestedRevision.store(0, std::memory_order_release);
    requestedFxRevision.store(0, std::memory_order_release);
    requestedRevisionDomain.store(0, std::memory_order_release);
}

bool SlicePlaybackEngine::publishSnapshot(
    std::unique_ptr<const SlicePlaybackSnapshot> snapshot) noexcept
{
    if (snapshot == nullptr || !snapshot->isValid())
        return false;

    auto* raw = const_cast<SlicePlaybackSnapshot*>(snapshot.get());
    auto expected = pendingSnapshot.load(std::memory_order_acquire);
    for (;;)
    {
        const auto latestId = requestedSampleId.load(std::memory_order_acquire);
        const auto latestRevision = requestedRevision.load(std::memory_order_acquire);
        const auto latestFxRevision = requestedFxRevision.load(std::memory_order_acquire);
        const auto latestDomain = requestedRevisionDomain.load(std::memory_order_acquire);
        if ((latestId != 0 && snapshot->sampleId() != latestId)
            || (snapshot->sampleId() == latestId
                && static_cast<std::uint8_t>(snapshot->revisionDomain()) == latestDomain
                && snapshot->revision() < latestRevision)
            || (snapshot->sampleId() == latestId
                && static_cast<std::uint8_t>(snapshot->revisionDomain()) == latestDomain
                && snapshot->revision() == latestRevision
                && snapshot->sliceFxRevision() < latestFxRevision))
            return false;

        requestedSampleId.store(snapshot->sampleId(), std::memory_order_release);
        requestedRevision.store(snapshot->revision(), std::memory_order_release);
        requestedFxRevision.store(snapshot->sliceFxRevision(), std::memory_order_release);
        requestedRevisionDomain.store(static_cast<std::uint8_t>(snapshot->revisionDomain()),
                                      std::memory_order_release);
        if (pendingSnapshot.compare_exchange_weak(expected, raw,
                std::memory_order_acq_rel, std::memory_order_acquire))
        {
            snapshot.release();
            delete expected; // Any replaced pointer was still in the pending slot.
            return true;
        }
    }
}

void SlicePlaybackEngine::setVolume(float newVolume) noexcept
{
    requestedVolume.store(juce::jlimit(0.0f, 1.0f, newVolume), std::memory_order_relaxed);
}

void SlicePlaybackEngine::process(juce::AudioBuffer<float>& output,
                                  const juce::MidiBuffer& midi,
                                  bool baseSampleWasPlaying) noexcept
{
    volume = requestedVolume.load(std::memory_order_relaxed);
    volumeSmoother.setTargetValue(volume);
    if (output.getNumChannels() <= 0 || output.getNumSamples() <= 0)
        return;
    if (stopRequested.exchange(false, std::memory_order_acq_rel))
        for (auto& voice : voices)
            voice.noteOff();
    const auto sampleId = requestedSampleId.load(std::memory_order_acquire);
    if (activeSnapshot != nullptr && activeSnapshot->sampleId() != sampleId)
        beginSampleTransition(sampleId);

    acquirePendingSnapshot();
    serviceRetirement();
    installPendingSnapshot();

    auto read = uiRead.load(std::memory_order_relaxed);
    const auto write = uiWrite.load(std::memory_order_acquire);
    while (read != write)
    {
        const auto event = uiEvents[read % uiEventCapacity];
        if (event.noteOn)
            startNote(event.note, event.velocity, 1);
        else
            releaseNote(event.note, 1);
        ++read;
    }
    uiRead.store(read, std::memory_order_release);

    const auto frames = output.getNumSamples();
    int cursor = 0;
    for (const auto metadata : midi)
    {
        // JUCE copies long messages (e.g. SysEx) to the heap in getMessage().
        // Only three-byte note events are consumed by this renderer.
        if (metadata.numBytes != 3)
            continue;
        const auto eventPosition = juce::jlimit(cursor, frames, metadata.samplePosition);
        renderRange(output, cursor, eventPosition, baseSampleWasPlaying);
        dispatchMidi(metadata.getMessage());
        cursor = eventPosition;
    }
    renderRange(output, cursor, frames, baseSampleWasPlaying);
    audioFrame += static_cast<std::uint64_t>(frames);

    std::size_t activeCount = 0;
    for (const auto& voice : voices)
    {
        activeCount += voice.isActive() ? 1u : 0u;
    }
    lastPublishedVoiceCount.store(activeCount, std::memory_order_relaxed);
    for (std::size_t note = 0; note < activeNotes.size(); ++note)
    {
        const auto active = std::any_of(voices.begin(), voices.end(), [note](const auto& voice)
        {
            return voice.isActive() && voice.assignedNote() == static_cast<int>(note);
        });
        activeNotes[note].store(active, std::memory_order_relaxed);
    }

    serviceRetirement();
    installPendingSnapshot();
}

void SlicePlaybackEngine::stopVoices() noexcept
{
    stopRequested.store(true, std::memory_order_release);
}

void SlicePlaybackEngine::reclaimRetired() noexcept
{
    while (auto* snapshot = retiredSnapshots.pop())
        delete snapshot;
}

bool SlicePlaybackEngine::queueUiNote(int midiNote, int velocity, bool noteOn) noexcept
{
    if (midiNote < 0 || midiNote > 127 || velocity < 0 || velocity > 127)
        return false;
    const auto write = uiWrite.load(std::memory_order_relaxed);
    const auto read = uiRead.load(std::memory_order_acquire);
    if (write - read >= uiEventCapacity)
        return false;
    uiEvents[write % uiEventCapacity] = { midiNote, velocity, noteOn };
    uiWrite.store(write + 1, std::memory_order_release);
    return true;
}

std::array<bool, 128> SlicePlaybackEngine::activeMidiNotes() const noexcept
{
    std::array<bool, 128> result {};
    for (std::size_t note = 0; note < result.size(); ++note)
        result[note] = activeNotes[note].load(std::memory_order_relaxed);
    return result;
}

void SlicePlaybackEngine::acquirePendingSnapshot() noexcept
{
    if (pendingInstall == nullptr)
        pendingInstall = pendingSnapshot.exchange(nullptr, std::memory_order_acq_rel);
}

bool SlicePlaybackEngine::canRetire(const SlicePlaybackSnapshot* snapshot) const noexcept
{
    for (const auto& voice : voices)
        if (voice.usesSnapshot(snapshot))
            return false;
    return true;
}

bool SlicePlaybackEngine::retire(SlicePlaybackSnapshot* snapshot) noexcept
{
    if (snapshot == nullptr)
        return true;
    return retiredSnapshots.push(snapshot);
}

bool SlicePlaybackEngine::retainForVoices(SlicePlaybackSnapshot* snapshot) noexcept
{
    if (snapshot == nullptr)
        return true;
    if (canRetire(snapshot))
        return retire(snapshot);
    for (auto& held : voiceHeldSnapshots)
    {
        if (held == nullptr)
        {
            held = snapshot;
            return true;
        }
    }
    return false;
}

void SlicePlaybackEngine::serviceRetirement() noexcept
{
    for (auto& held : voiceHeldSnapshots)
    {
        if (held != nullptr && canRetire(held) && retire(held))
        {
            held = nullptr;
        }
    }
}

void SlicePlaybackEngine::installPendingSnapshot() noexcept
{
    if (pendingInstall == nullptr)
        return;
    const auto wantedId = requestedSampleId.load(std::memory_order_acquire);
    const auto wantedRevision = requestedRevision.load(std::memory_order_acquire);
    const auto wantedFxRevision = requestedFxRevision.load(std::memory_order_acquire);
    const auto wantedDomain = requestedRevisionDomain.load(std::memory_order_acquire);
    if (pendingInstall->sampleId() != wantedId || pendingInstall->revision() != wantedRevision
        || pendingInstall->sliceFxRevision() != wantedFxRevision
        || static_cast<std::uint8_t>(pendingInstall->revisionDomain()) != wantedDomain)
    {
        if (retire(pendingInstall))
            pendingInstall = nullptr;
        return;
    }

    if (activeSnapshot != nullptr && !retainForVoices(activeSnapshot))
        return; // Backpressure: retain both owners until the control thread drains the queue.

    activeSnapshot = pendingInstall;
    pendingInstall = nullptr;
}

void SlicePlaybackEngine::renderRange(juce::AudioBuffer<float>& output, int start, int end,
                                      bool baseSampleWasPlaying) noexcept
{
    if (start >= end)
        return;
    for (int frame = start; frame < end; ++frame)
    {
        const auto smoothedVolume = volumeSmoother.getNextValue();
        float sumLeft = 0.0f;
        float sumRight = 0.0f;
        for (auto& voice : voices)
        {
            float left = 0.0f;
            float right = 0.0f;
            if (voice.renderFrame(left, right))
            {
                sumLeft += left;
                sumRight += right;
            }
        }

        const auto voiceLayers = std::any_of(voices.begin(), voices.end(),
            [](const auto& voice) { return voice.isActive(); });
        if (!voiceLayers)
            continue;
        auto left = sumLeft * smoothedVolume;
        auto right = sumRight * smoothedVolume;
        if (baseSampleWasPlaying)
        {
            left += output.getSample(0, frame);
            right += output.getNumChannels() > 1 ? output.getSample(1, frame)
                                                  : output.getSample(0, frame);
        }
        if (output.getNumChannels() == 1)
            output.setSample(0, frame, 0.5f * (left + right));
        else
        {
            output.setSample(0, frame, left);
            output.setSample(1, frame, right);
        }
    }
}

void SlicePlaybackEngine::dispatchMidi(const juce::MidiMessage& message) noexcept
{
    if (message.isNoteOn())
        startNote(message.getNoteNumber(), message.getVelocity(), message.getChannel());
    else if (message.isNoteOff())
        releaseNote(message.getNoteNumber(), message.getChannel());
}

void SlicePlaybackEngine::startNote(int note, int velocity, int channel) noexcept
{
    if (activeSnapshot == nullptr
        || activeSnapshot->sampleId() != requestedSampleId.load(std::memory_order_acquire)
        || activeSnapshot->revision() != requestedRevision.load(std::memory_order_acquire)
        || static_cast<std::uint8_t>(activeSnapshot->revisionDomain())
            != requestedRevisionDomain.load(std::memory_order_acquire))
        return;
    const auto& regions = activeSnapshot->regionsForNote(note);
    const auto eventTriggerId = ++triggerSerial;
    for (const auto regionIndex : regions)
    {
        std::size_t slot = maximumVoices;
        for (std::size_t i = 0; i < voices.size(); ++i)
            if (!voices[i].isActive())
            {
                slot = i;
                break;
            }
        if (slot == maximumVoices)
        {
            slot = 0;
            for (std::size_t i = 1; i < voices.size(); ++i)
                if (voices[i].triggerId() < voices[slot].triggerId())
                    slot = i;
        }
        voices[slot].noteOff();
        // Reuse the slot immediately: the old voice has no owning reference, and
        // its snapshot remains protected by the engine's active/held owners.
        (void) voices[slot].start(activeSnapshot, regionIndex, note, velocity,
                                  outputRate, audioFrame, slot, channel, eventTriggerId);
    }
}

void SlicePlaybackEngine::releaseNote(int note, int channel) noexcept
{
    std::uint64_t newestTrigger = 0;
    for (auto& voice : voices)
        if (voice.isKeyDown() && voice.assignedNote() == note
            && voice.assignedChannel() == channel)
            newestTrigger = std::max(newestTrigger, voice.triggerId());
    for (auto& voice : voices)
        if (voice.isKeyDown() && voice.assignedNote() == note
            && voice.assignedChannel() == channel && voice.triggerId() == newestTrigger)
            voice.noteOff();
}

void SlicePlaybackEngine::beginSampleTransition(std::uint64_t sampleId) noexcept
{
    (void) sampleId;
    for (auto& voice : voices)
        if (voice.isActive() && voice.usesSnapshot(activeSnapshot))
            voice.noteOff();
}
