#include "SliceEngine.h"
#include <algorithm>
#include <limits>
#include <new>

namespace
{
constexpr int firstDefaultMidiNote = 60;
constexpr int defaultMidiNoteCount = 68; // C4 through G#9, then wrap for further slices.

Slice makeSlice(SliceId id, std::int64_t startSample, std::int64_t endSample)
{
    const auto note = firstDefaultMidiNote
        + static_cast<int>((id - 1) % static_cast<SliceId>(defaultMidiNoteCount));
    return { id, startSample, endSample, note };
}
}

SliceEngine::SliceEngine(std::int64_t requestedMinimumLength) noexcept
    : minimumLength(std::max<std::int64_t>(1, requestedMinimumLength))
{
}

bool SliceEngine::setSample(std::uint64_t sampleId, std::int64_t sampleCount)
{
    if (sampleId == 0 || sampleCount <= 0)
    {
        clear();
        return false;
    }

    sourceSampleId = sampleId;
    sourceSampleCount = sampleCount;
    sliceList.clear();
    // A new sample starts a new workspace mapping. Reusing the previous
    // sample's monotonically increasing IDs shifted the deterministic MIDI
    // note assignment after repeated imports.
    nextSliceId = 1;
    if (sampleCount >= minimumLength)
    {
        const auto id = allocateId();
        if (id == 0)
        {
            ++stateRevision;
            return false;
        }
        try
        {
            sliceList.push_back(makeSlice(id, 0, sampleCount));
        }
        catch (const std::bad_alloc&)
        {
            ++stateRevision;
            return false;
        }
    }
    ++stateRevision;
    return true;
}

bool SliceEngine::restoreSerializedState(std::uint64_t sampleId, std::int64_t sampleCount,
                                         std::span<const Slice> restoredSlices)
{
    if (sampleId == 0 || sampleCount <= 0 || restoredSlices.size() > 4096)
        return false;

    if (restoredSlices.empty())
    {
        if (sampleCount >= minimumLength)
            return false;
        sliceList.clear();
        sourceSampleId = sampleId;
        sourceSampleCount = sampleCount;
        nextSliceId = 1;
        ++stateRevision;
        return true;
    }

    SliceId largestId = 0;
    std::int64_t previousEnd = 0;
    try
    {
        std::vector<Slice> staged;
        staged.reserve(restoredSlices.size());
        for (std::size_t index = 0; index < restoredSlices.size(); ++index)
        {
            const auto& slice = restoredSlices[index];
            if (slice.id == 0 || slice.midiNote < 0 || slice.midiNote > 127
                || !slice.parameters.isValid() || slice.startSample < 0
                || slice.endSample <= slice.startSample || slice.endSample > sampleCount
                || slice.endSample - slice.startSample < minimumLength
                || (index == 0 && slice.startSample != 0)
                || (index != 0 && slice.startSample != previousEnd))
                return false;
            for (const auto& earlier : staged)
                if (earlier.id == slice.id)
                    return false;
            staged.push_back(slice);
            previousEnd = slice.endSample;
            largestId = std::max(largestId, slice.id);
        }
        if (staged.back().endSample != sampleCount)
            return false;
        if (largestId == std::numeric_limits<SliceId>::max())
            return false;
        sliceList.swap(staged);
    }
    catch (const std::bad_alloc&)
    {
        return false;
    }

    sourceSampleId = sampleId;
    sourceSampleCount = sampleCount;
    nextSliceId = largestId + 1;
    ++stateRevision;
    return true;
}

void SliceEngine::clear() noexcept
{
    sourceSampleId = 0;
    sourceSampleCount = 0;
    sliceList.clear();
    ++stateRevision;
}

bool SliceEngine::resetSlices()
{
    if (sourceSampleId == 0 || sourceSampleCount < minimumLength)
        return false;

    try
    {
        sliceList.reserve(1);
    }
    catch (const std::bad_alloc&)
    {
        return false;
    }
    const auto id = allocateId();
    if (id == 0)
        return false;
    sliceList.clear();
    sliceList.push_back(makeSlice(id, 0, sourceSampleCount));
    ++stateRevision;
    return true;
}

std::optional<SliceId> SliceEngine::createSlice(std::int64_t startSample, std::int64_t endSample)
{
    if (sourceSampleId == 0 || startSample < 0 || endSample <= startSample
        || endSample > sourceSampleCount
        || endSample - startSample < minimumLength)
        return std::nullopt;

    const auto overlapStart = std::upper_bound(sliceList.begin(), sliceList.end(), startSample,
        [](std::int64_t position, const Slice& slice) { return position < slice.endSample; });
    const auto first = static_cast<size_t>(std::distance(sliceList.begin(), overlapStart));
    size_t overlapCount = 0;
    for (auto i = first; i < sliceList.size() && sliceList[i].startSample < endSample; ++i)
        ++overlapCount;

    if (overlapCount > 1)
        return std::nullopt;
    if (overlapCount == 0)
    {
        const auto id = allocateId();
        if (id == 0)
            return std::nullopt;
        try
        {
            sliceList.insert(sliceList.begin() + static_cast<std::ptrdiff_t>(first),
                             makeSlice(id, startSample, endSample));
        }
        catch (const std::bad_alloc&)
        {
            return std::nullopt;
        }
        ++stateRevision;
        return id;
    }

    const auto original = sliceList[first];
    if (startSample < original.startSample || endSample > original.endSample)
        return std::nullopt;
    if (startSample == original.startSample && endSample == original.endSample)
        return original.id;

    const auto leftLength = startSample - original.startSample;
    const auto rightLength = original.endSample - endSample;
    if ((leftLength > 0 && leftLength < minimumLength)
        || (rightLength > 0 && rightLength < minimumLength))
        return std::nullopt;

    const auto createdId = leftLength == 0 ? original.id : allocateId();
    if (createdId == 0)
        return std::nullopt;
    std::vector<Slice> replacement;
    try
    {
        replacement.reserve(static_cast<size_t>((leftLength > 0) + 1 + (rightLength > 0)));
        if (leftLength > 0)
        {
            auto left = makeSlice(original.id, original.startSample, startSample);
            left.parameters = original.parameters;
            replacement.push_back(left);
        }
        auto created = makeSlice(createdId, startSample, endSample);
        created.parameters = original.parameters;
        if (createdId == original.id)
            created.midiNote = original.midiNote;
        replacement.push_back(created);
        if (rightLength > 0)
        {
            const auto rightId = allocateId();
            if (rightId == 0)
                return std::nullopt;
            auto right = makeSlice(rightId, endSample, original.endSample);
            right.parameters = original.parameters;
            replacement.push_back(right);
        }
        sliceList.reserve(sliceList.size() + replacement.size() - 1);
    }
    catch (const std::bad_alloc&)
    {
        return std::nullopt;
    }
    sliceList.erase(sliceList.begin() + static_cast<std::ptrdiff_t>(first));
    sliceList.insert(sliceList.begin() + static_cast<std::ptrdiff_t>(first),
                     replacement.begin(), replacement.end());
    ++stateRevision;
    return createdId;
}

std::optional<SliceId> SliceEngine::splitSlice(SliceId id, std::int64_t splitSample)
{
    const auto found = std::find_if(sliceList.begin(), sliceList.end(),
        [id](const Slice& slice) { return slice.id == id; });
    if (found == sliceList.end() || splitSample <= found->startSample
        || splitSample >= found->endSample
        || splitSample - found->startSample < minimumLength
        || found->endSample - splitSample < minimumLength)
        return std::nullopt;

    const auto index = static_cast<size_t>(std::distance(sliceList.begin(), found));
    const auto original = *found;
    const auto rightId = allocateId();
    if (rightId == 0)
        return std::nullopt;
    try
    {
        auto right = makeSlice(rightId, splitSample, original.endSample);
        right.parameters = original.parameters;
        sliceList.insert(sliceList.begin() + static_cast<std::ptrdiff_t>(index + 1), right);
    }
    catch (const std::bad_alloc&)
    {
        return std::nullopt;
    }
    sliceList[index].endSample = splitSample;
    ++stateRevision;
    return rightId;
}

bool SliceEngine::deleteSlice(SliceId id) noexcept
{
    const auto found = std::find_if(sliceList.begin(), sliceList.end(),
        [id](const Slice& slice) { return slice.id == id; });
    if (found == sliceList.end())
        return false;
    sliceList.erase(found);
    ++stateRevision;
    return true;
}

bool SliceEngine::moveBoundary(SliceId id, SliceBoundary boundary,
                               std::int64_t samplePosition) noexcept
{
    const auto found = std::find_if(sliceList.begin(), sliceList.end(),
        [id](const Slice& slice) { return slice.id == id; });
    if (found == sliceList.end())
        return false;

    const auto index = static_cast<size_t>(std::distance(sliceList.begin(), found));
    if (boundary == SliceBoundary::start)
    {
        if (samplePosition == found->startSample)
            return false;
        const auto paired = index > 0 && sliceList[index - 1].endSample == found->startSample;
        const auto lower = paired ? sliceList[index - 1].startSample + minimumLength
                                  : (index > 0 ? sliceList[index - 1].endSample : 0);
        if (samplePosition < lower || samplePosition > found->endSample - minimumLength
            || samplePosition > sourceSampleCount)
            return false;
        if (paired)
            sliceList[index - 1].endSample = samplePosition;
        found->startSample = samplePosition;
    }
    else
    {
        if (samplePosition == found->endSample)
            return false;
        const auto paired = index + 1 < sliceList.size()
            && found->endSample == sliceList[index + 1].startSample;
        const auto upper = paired ? sliceList[index + 1].endSample - minimumLength
                                  : (index + 1 < sliceList.size()
                                      ? sliceList[index + 1].startSample : sourceSampleCount);
        if (samplePosition < found->startSample + minimumLength || samplePosition > upper
            || samplePosition < 0)
            return false;
        found->endSample = samplePosition;
        if (paired)
            sliceList[index + 1].startSample = samplePosition;
    }
    ++stateRevision;
    return true;
}

bool SliceEngine::setMidiNote(SliceId id, int midiNote) noexcept
{
    if (midiNote < 0 || midiNote > 127)
        return false;
    const auto found = std::find_if(sliceList.begin(), sliceList.end(),
        [id](const Slice& slice) { return slice.id == id; });
    if (found == sliceList.end() || found->midiNote == midiNote)
        return false;
    found->midiNote = midiNote;
    ++stateRevision;
    return true;
}

bool SliceEngine::setParameters(SliceId id, const SliceParameters& parameters) noexcept
{
    if (!parameters.isValid())
        return false;
    const auto found = std::find_if(sliceList.begin(), sliceList.end(),
        [id](const Slice& slice) { return slice.id == id; });
    if (found == sliceList.end() || found->parameters == parameters)
        return false;
    found->parameters = parameters;
    ++stateRevision;
    return true;
}

const Slice* SliceEngine::find(SliceId id) const noexcept
{
    const auto found = std::find_if(sliceList.begin(), sliceList.end(),
        [id](const Slice& slice) { return slice.id == id; });
    return found == sliceList.end() ? nullptr : &*found;
}

bool SliceEngine::isValid() const noexcept
{
    if ((sourceSampleId == 0) != (sourceSampleCount == 0) || sourceSampleCount < 0)
        return false;
    std::int64_t previousEnd = 0;
    bool first = true;
    SliceId largestId = 0;
    for (size_t i = 0; i < sliceList.size(); ++i)
    {
        const auto& slice = sliceList[i];
        if (slice.id == 0 || slice.midiNote < 0 || slice.midiNote > 127
            || !slice.parameters.isValid()
            || slice.startSample < 0 || slice.endSample <= slice.startSample
            || slice.endSample > sourceSampleCount || slice.endSample - slice.startSample < minimumLength
            || (!first && slice.startSample < previousEnd))
            return false;
        for (size_t j = 0; j < i; ++j)
            if (sliceList[j].id == slice.id)
                return false;
        first = false;
        previousEnd = slice.endSample;
        largestId = std::max(largestId, slice.id);
    }
    return nextSliceId > largestId;
}

SliceId SliceEngine::allocateId() noexcept
{
    if (nextSliceId == std::numeric_limits<SliceId>::max())
        return 0;
    return nextSliceId++;
}

bool SliceEngine::replaceAll(std::uint64_t expectedSampleId, std::uint64_t expectedRevision,
                             std::span<const std::int64_t> boundaries)
{
    if (sourceSampleId == 0 || sourceSampleId != expectedSampleId || stateRevision != expectedRevision
        || stateRevision == std::numeric_limits<std::uint64_t>::max() || boundaries.size() < 2
        || boundaries.front() != 0 || boundaries.back() != sourceSampleCount)
        return false;

    std::vector<Slice> staged;
    auto stagedNextId = nextSliceId;
    try
    {
        staged.reserve(boundaries.size() - 1);
        auto existing = sliceList.begin();
        for (std::size_t i = 1; i < boundaries.size(); ++i)
        {
            const auto start = boundaries[i - 1];
            const auto end = boundaries[i];
            if (end <= start || end > sourceSampleCount || end - start < minimumLength)
                return false;
            while (existing != sliceList.end() && existing->startSample < start)
                ++existing;
            if (existing != sliceList.end() && existing->startSample == start && existing->endSample == end)
                staged.push_back(*existing);
            else
            {
                if (stagedNextId == std::numeric_limits<SliceId>::max())
                    return false;
                staged.push_back(makeSlice(stagedNextId++, start, end));
            }
        }
    }
    catch (const std::bad_alloc&)
    {
        return false;
    }
    sliceList.swap(staged);
    nextSliceId = stagedNextId;
    ++stateRevision;
    return true;
}
