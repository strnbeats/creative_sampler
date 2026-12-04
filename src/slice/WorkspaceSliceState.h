#pragma once

#include "SliceEngine.h"
#include <new>
#include <utility>

enum class WorkspaceMode
{
    basic,
    advanced
};

// Keeps the automatic Basic kit and the manually edited Advanced plan as
// separate models over the same imported sample identity.
class WorkspaceSliceState final
{
public:
    bool bindSample(std::uint64_t sampleId, std::int64_t sampleCount)
    {
        try
        {
            auto nextBasic = basicSlices;
            auto nextAdvanced = advancedSlices;
            if (!nextBasic.setSample(sampleId, sampleCount)
                || !nextAdvanced.setSample(sampleId, sampleCount))
                return false;
            basicSlices = std::move(nextBasic);
            advancedSlices = std::move(nextAdvanced);
            return true;
        }
        catch (const std::bad_alloc&)
        {
            return false;
        }
    }

    SliceEngine& basic() noexcept { return basicSlices; }
    const SliceEngine& basic() const noexcept { return basicSlices; }
    SliceEngine& advanced() noexcept { return advancedSlices; }
    const SliceEngine& advanced() const noexcept { return advancedSlices; }

    SliceEngine& active() noexcept
    {
        return currentMode == WorkspaceMode::basic ? basicSlices : advancedSlices;
    }
    const SliceEngine& active() const noexcept
    {
        return currentMode == WorkspaceMode::basic ? basicSlices : advancedSlices;
    }

    WorkspaceMode mode() const noexcept { return currentMode; }
    void setMode(WorkspaceMode next) noexcept { currentMode = next; }

    void clear() noexcept
    {
        basicSlices.clear();
        advancedSlices.clear();
        currentMode = WorkspaceMode::basic;
    }

private:
    SliceEngine basicSlices;
    SliceEngine advancedSlices;
    WorkspaceMode currentMode = WorkspaceMode::basic;
};
