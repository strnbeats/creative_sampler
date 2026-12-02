#pragma once

#include "AutoSlicePlanner.h"

#include <span>

namespace auto_slicing::conservative
{
// Order is lexical by the saved C.18 provenance label, including fusion ties.
enum class Kind { bandTexture, beat, energy, reentry, spectral, transient };
struct Evidence
{
    Frame frame;
    Kind kind;
    double score;
    double confidence;
    double threshold;
    bool operator==(const Evidence&) const = default;
};

enum class Disposition { edge, belowSupport, notSelected, selected };
struct Candidate
{
    Frame frame;
    double representativeScore;
    std::vector<Evidence> evidence;
    double support = 0;
    Disposition disposition = Disposition::notSelected;
    bool operator==(const Candidate&) const = default;
};

struct Outcome
{
    bool weakTransientPlan = false;
    bool tried = false;
    std::string_view reason;
    std::optional<Error> error;
    std::optional<Plan> alternative;
    std::optional<Plan> chosen;
    std::vector<Candidate> candidates;
    Frame longestBaselineSlice = 0;
    std::size_t supportedSplitsInLongest = 0;
    double score = 0;
};

// Explicit, synchronous worker API. `inspectUnconditionally` computes B for
// offline comparison. Only the experimental gate can recommend B as C.
Outcome evaluate(const Source& expected, const Plan& baseline, const Source& candidateSource,
                 std::span<const Evidence> evidence, bool inspectUnconditionally = false,
                 const AnalysisCancellationToken* cancellation = nullptr);
}
