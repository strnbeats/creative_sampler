#pragma once

#include "AutoSlicePlanner.h"
#include "../sample/SampleStorage.h"

class SliceEngine;
class SlicePlaybackEngine;

namespace auto_slicing
{
// Sole publisher is the message thread. Tickets can be copied to workers,
// but workers never access this object or the model.
class AutoSliceSession final
{
public:
    struct Ticket
    {
        Source source;
        std::uint64_t sliceRevision;
        std::uint64_t requestId;
        bool operator==(const Ticket&) const noexcept = default;
    };

    std::optional<Ticket> begin(const Source&, const SliceEngine&) noexcept;
    void invalidate() noexcept { latest.reset(); }
    bool apply(const Ticket&, const Source& expected, const Plan&, SampleHandle,
               SliceEngine&, SlicePlaybackEngine&);

private:
    std::uint64_t serial = 0;
    std::optional<Ticket> latest;
};
}
