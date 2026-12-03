#pragma once

#include <juce_data_structures/juce_data_structures.h>
#include <string>
#include <vector>

namespace fx
{
enum class Scope { global, slice };

struct ParameterSpec
{
    std::string id;
    double minimum = 0.0;
    double maximum = 1.0;
    double defaultValue = 0.0;
    double step = 0.0;
};

struct EffectSpec
{
    std::string id;
    std::vector<ParameterSpec> parameters;
    bool supportsGlobal = true;
    bool supportsSlice = false;
    bool processorImplemented = false;
    bool chainRuntimeIntegrated = false; // global chain runtime
    unsigned maximumPerVoiceInstances = 0;
    bool sliceRuntimeIntegrated = false;
};

struct ParameterValue
{
    std::string id;
    double value = 0.0;
};

struct Node
{
    std::string nodeId;
    std::string effectType;
    Scope scope = Scope::global;
    bool enabled = true;
    double mix = 1.0;
    std::vector<ParameterValue> parameters;
};

struct ChainState
{
    int schemaVersion = 1;
    std::string presetId = "legacy-basic-v0";
    std::vector<Node> nodes;
};

struct Issue
{
    std::string code;
    std::string nodeId;
    std::string detail;
};

struct Validation
{
    std::vector<Issue> issues;
    bool runtimeSupported = true;
    bool valid() const noexcept { return issues.empty(); }
};

// Schema validation runs on the control/state thread, never in processBlock().
// Runtime flags distinguish global execution from the bounded per-voice slice
// allowlist; unsupported scopes are rejected before snapshot preparation.
const std::vector<EffectSpec>& registry();
const EffectSpec* findEffect(const std::string& id) noexcept;
Validation validate(const ChainState& state, bool requireImplementedProcessors = false);

ChainState migrateLegacyBasicFx(double tone, double drive, double echo, double blend);
juce::ValueTree toValueTree(const ChainState& state);
bool fromValueTree(const juce::ValueTree& tree, ChainState& result, Validation& validation);
bool readLegacyBasicFx(const juce::ValueTree& parameterState, ChainState& result);

} // namespace fx
