#pragma once

#include "FxEngineSchema.h"

#include <array>
#include <string>
#include <vector>

namespace fx
{
enum class MacroCurve { linear, log, easeIn, easeOut, integer, stepped };

struct MacroTarget
{
    std::string effectType;
    std::string parameterId;
    double from = 0.0;
    double to = 1.0;
    MacroCurve curve = MacroCurve::linear;
    std::string unit;
    double smoothingMs = 10.0;
    bool applyAtEventBoundary = false;
};

struct MacroDefinition
{
    std::string label;
    std::string hint;
    std::string material;
    double initialValue = 0.0;
    std::vector<MacroTarget> targets;
};

struct FactoryPresetDefinition
{
    std::string id;
    std::string name;
    ChainState chain;
    std::array<MacroDefinition, 6> macros;
    bool macrosEnabled = true;
};

using MacroValues = std::array<double, 6>;

const std::array<FactoryPresetDefinition, 11>& factoryPresets();
const FactoryPresetDefinition* findFactoryPreset(const std::string& id) noexcept;
// Resolves mappings against the preset's real chain and returns a validated
// value copy. This runs on the control/worker thread, never in processBlock().
bool applyMacroValues(const FactoryPresetDefinition& preset,
                      const std::array<double, 6>& normalizedValues,
                      ChainState& result, std::string& error);
double evaluateMacroTarget(const MacroTarget& target, double normalized) noexcept;
juce::ValueTree toFactoryPresetValueTree(const std::string& presetId, const ChainState& chain);
bool fromFactoryPresetValueTree(const juce::ValueTree& tree, std::string& presetId,
                                ChainState& chain, std::string& error);
} // namespace fx
