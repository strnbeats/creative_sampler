#pragma once

#include "../slice/SliceEngine.h"
#include <juce_core/juce_core.h>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <functional>
#include <limits>
#include <string>
#include <vector>

namespace ui_v2_slice_edit
{
inline juce::var object()
{
    return juce::var(juce::DynamicObject::Ptr(new juce::DynamicObject()));
}

inline juce::var error(const juce::String& requestId, const juce::String& code,
                       const juce::String& message, bool retryable = false)
{
    auto details = juce::DynamicObject::Ptr(new juce::DynamicObject());
    details->setProperty("code", code);
    details->setProperty("message", message);
    details->setProperty("retryable", retryable);
    auto ack = juce::DynamicObject::Ptr(new juce::DynamicObject());
    ack->setProperty("protocolVersion", 2);
    ack->setProperty("type", "ack");
    ack->setProperty("requestId", requestId);
    ack->setProperty("ok", false);
    ack->setProperty("error", juce::var(details.get()));
    return juce::var(ack.get());
}

inline bool unsignedValue(const juce::var& value, std::uint64_t& result)
{
    const auto text = value.toString().toStdString();
    if (text.empty()) return false;
    const auto parsed = std::from_chars(text.data(), text.data() + text.size(), result);
    return parsed.ec == std::errc {} && parsed.ptr == text.data() + text.size();
}

inline juce::var apply(const juce::var& request, SliceEngine& engine, std::uint64_t expectedSample,
                       const std::function<juce::var(const juce::String&)>& makeSnapshot)
{
    const auto* object = request.getDynamicObject();
    if (object == nullptr)
        return error({}, "INVALID_ARGUMENT", "Expected a slice edit request.");
    const auto requestId = object->getProperty("requestId").toString();
    const auto protocol = object->getProperty("protocolVersion");
    if (protocol.toString().getDoubleValue() != 2.0 || requestId.isEmpty())
        return error(requestId, "INVALID_ARGUMENT", "A protocol v2 requestId is required.");
    std::uint64_t sampleId = 0, revision = 0, sliceId = 0;
    if (!unsignedValue(object->getProperty("sampleId"), sampleId)
        || !unsignedValue(object->getProperty("revision"), revision)
        || !unsignedValue(object->getProperty("sliceId"), sliceId))
        return error(requestId, "INVALID_ARGUMENT", "Sample, revision and slice IDs must be unsigned integers.");
    if (sampleId != expectedSample || sampleId != engine.sampleId())
        return error(requestId, "STALE_SAMPLE", "The sample changed before the edit was applied.", true);
    if (revision != engine.revision())
        return error(requestId, "STALE_REVISION", "The slice plan changed before the edit was applied.", true);
    const auto* selected = engine.find(sliceId);
    if (selected == nullptr)
        return error(requestId, "SLICE_NOT_FOUND", "The selected slice no longer exists.", true);

    const auto action = object->getProperty("action").toString();
    bool changed = false;
    if (action == "split")
    {
        changed = engine.splitSlice(sliceId, selected->startSample + selected->length() / 2).has_value();
    }
    else if (action == "moveEnd")
    {
        const auto raw = object->getProperty("frame");
        if (!raw.isInt() && !raw.isInt64() && !raw.isDouble())
            return error(requestId, "INVALID_ARGUMENT", "Boundary frame must be a number.");
        const auto frameValue = raw.toString().getDoubleValue();
        if (!std::isfinite(frameValue) || frameValue < 0.0
            || frameValue > static_cast<double>(std::numeric_limits<std::int64_t>::max())
            || std::floor(frameValue) != frameValue)
            return error(requestId, "INVALID_ARGUMENT", "Boundary frame must be a finite nonnegative integer.");
        changed = engine.moveBoundary(sliceId, SliceBoundary::end, static_cast<std::int64_t>(frameValue));
    }
    else if (action == "deleteBoundary")
    {
        const auto& slices = engine.slices();
        std::vector<std::int64_t> boundaries;
        boundaries.reserve(slices.size() + 1);
        if (slices.empty() || slices.front().startSample != 0
            || slices.back().endSample != engine.sampleCount())
            return error(requestId, "INVALID_PLAN", "Boundary deletion requires full contiguous sample coverage.");
        boundaries.push_back(0);
        for (std::size_t i = 0; i < slices.size(); ++i)
        {
            if (i > 0 && slices[i - 1].endSample != slices[i].startSample)
                return error(requestId, "INVALID_PLAN", "Boundary deletion requires a contiguous plan.");
            boundaries.push_back(slices[i].endSample);
        }
        const auto index = static_cast<std::size_t>(std::distance(slices.data(), selected));
        const auto eraseAt = index > 0 ? index : 1;
        if (boundaries.size() <= 2 || eraseAt >= boundaries.size() - 1)
            return error(requestId, "INVALID_OPERATION", "At least one slice must remain.");
        boundaries.erase(boundaries.begin() + static_cast<std::ptrdiff_t>(eraseAt));
        changed = engine.replaceAll(sampleId, revision, boundaries);
    }
    else
        return error(requestId, "INVALID_ARGUMENT", "Unknown slice edit action.");

    if (!changed)
        return error(requestId, "INVALID_OPERATION", "The requested edit would violate slice-plan limits.");
    return makeSnapshot(requestId);
}
}
