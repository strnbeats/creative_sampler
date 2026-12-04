#include "FxEngineSchema.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <map>
#include <set>

namespace fx
{
namespace
{
ParameterSpec p(const char* id, double minimum, double maximum, double initial, double step = 0.0)
{
    return { id, minimum, maximum, initial, step };
}

juce::String stringFromUtf8(const std::string& value)
{
    return juce::String::fromUTF8(value.data(), static_cast<int>(value.size()));
}

juce::Identifier serializedParameterProperty(const std::string& parameterId)
{
    return juce::Identifier("p_" + parameterId);
}

const std::vector<EffectSpec> effectRegistry {
    { "legacy-basic", { p("tone", 0.0, 1.0, 1.0), p("drive", 0.0, 1.0, 0.0),
                         p("echo", 0.0, 1.0, 0.0), p("blend", 0.0, 1.0, 0.0) },
      true, false, true, true, 0 },
    { "TapeSat", { p("driveDb", 0.0, 24.0, 0.0), p("bias", -0.5, 0.5, 0.0),
                    p("toneHz", 2000.0, 20000.0, 12000.0), p("mix", 0.0, 1.0, 1.0) },
      true, false, true, true, 0 },
    { "Space", { p("decaySec", 0.15, 12.0, 2.0), p("size", 0.5, 2.0, 1.0),
                  p("preDelayMs", 0.0, 200.0, 0.0), p("dampingHz", 1000.0, 18000.0, 8000.0),
                  p("stereoWidth", 0.0, 1.0, 1.0), p("mix", 0.0, 1.0, 1.0) },
      true, false, true, true, 0 },
    { "Delay", { p("timeMs", 10.0, 2000.0, 280.0), p("feedback", 0.0, 0.9, 0.2),
                  p("toneHz", 200.0, 18000.0, 10000.0), p("stereoMode", 0.0, 1.0, 0.0, 1.0),
                  p("width", 0.0, 1.0, 1.0), p("mix", 0.0, 1.0, 1.0) },
      true, false, true, true, 0 },
    { "Modulation", { p("mode", 0.0, 1.0, 0.0, 1.0), p("rateHz", 0.05, 8.0, 0.5),
                       p("depthMs", 0.0, 15.0, 5.0), p("feedback", -0.7, 0.7, 0.0),
                       p("phaseDeg", 0.0, 180.0, 90.0), p("mix", 0.0, 1.0, 1.0) },
      true, true, true, true, 1, true },
    { "GranularTexture", { p("grainMs", 20.0, 250.0, 100.0), p("densityHz", 2.0, 32.0, 8.0),
                            p("positionSprayMs", 0.0, 250.0, 0.0), p("pitchSemitones", -12.0, 12.0, 0.0),
                            p("stereoSpread", 0.0, 1.0, 0.0), p("mix", 0.0, 1.0, 1.0) },
      true, false, true, true, 0 },
    { "Filter", { p("mode", 0.0, 3.0, 0.0, 1.0), p("cutoffHz", 20.0, 20000.0, 20000.0),
                   p("resonanceQ", 0.5, 12.0, 0.707), p("mix", 0.0, 1.0, 1.0) },
      true, true, true, true, 1, true },
    { "Bitcrush", { p("bitDepth", 4.0, 24.0, 24.0, 1.0), p("holdRateHz", 1000.0, 48000.0, 48000.0),
                     p("jitter", 0.0, 1.0, 0.0), p("ditherEnabled", 0.0, 1.0, 0.0, 1.0),
                     p("mix", 0.0, 1.0, 1.0) },
      true, true, true, true, 1, true },
    { "StutterGate", { p("rateHz", 0.5, 20.0, 2.0), p("duty", 0.05, 0.95, 0.5),
                        p("repeatWindowMs", 30.0, 1000.0, 180.0), p("repeatCount", 1.0, 8.0, 1.0, 1.0),
                        p("gateDepth", 0.0, 1.0, 0.0), p("mix", 0.0, 1.0, 1.0) },
      true, true, true, true, 1, true }
};

const ParameterSpec* findParameter(const EffectSpec& effect, const std::string& id) noexcept
{
    const auto it = std::find_if(effect.parameters.begin(), effect.parameters.end(),
        [&id](const auto& candidate) { return candidate.id == id; });
    return it == effect.parameters.end() ? nullptr : &*it;
}

bool readNumericProperty(const juce::var& value, double& result)
{
    if (value.isInt() || value.isInt64() || value.isDouble())
    {
        result = static_cast<double>(value);
        return std::isfinite(result);
    }
    if (!value.isString()) return false;

    const auto text = value.toString().trim().toStdString();
    if (text.empty()) return false;
    char* end = nullptr;
    const auto parsed = std::strtod(text.c_str(), &end);
    if (end == text.c_str() || !std::isfinite(parsed)) return false;
    while (*end != '\0' && std::isspace(static_cast<unsigned char>(*end))) ++end;
    if (*end != '\0') return false;
    result = parsed;
    return true;
}

bool readNormalizedParameter(const juce::ValueTree& state, const juce::String& id, double fallback,
                             double& value)
{
    const auto parameter = state.getChildWithProperty("id", id);
    if (!parameter.isValid())
    {
        value = fallback;
        return true;
    }
    const auto raw = parameter.getProperty("value");
    return readNumericProperty(raw, value) && value >= 0.0 && value <= 1.0;
}

bool readBooleanProperty(const juce::var& value, bool& result)
{
    if (value.isBool())
    {
        result = static_cast<bool>(value);
        return true;
    }
    if (value.isInt() || value.isInt64() || value.isDouble())
    {
        const auto numeric = static_cast<double>(value);
        if (numeric == 0.0 || numeric == 1.0)
        {
            result = numeric == 1.0;
            return true;
        }
        return false;
    }

    const auto text = value.toString().trim().toLowerCase();
    if (text == "true" || text == "1")
    {
        result = true;
        return true;
    }
    if (text == "false" || text == "0")
    {
        result = false;
        return true;
    }
    return false;
}
} // namespace

const std::vector<EffectSpec>& registry()
{
    return effectRegistry;
}

const EffectSpec* findEffect(const std::string& id) noexcept
{
    const auto it = std::find_if(effectRegistry.begin(), effectRegistry.end(),
        [&id](const auto& candidate) { return candidate.id == id; });
    return it == effectRegistry.end() ? nullptr : &*it;
}

Validation validate(const ChainState& state, bool requireImplementedProcessors)
{
    Validation result;
    auto issue = [&result](const char* code, const std::string& node, const std::string& detail)
    {
        result.issues.push_back({ code, node, detail });
    };

    if (state.schemaVersion != 1)
        issue("unsupported-schema", {}, "Only FX schema version 1 is supported.");
    if (state.presetId.empty())
        issue("missing-preset-id", {}, "Preset ID must not be empty.");
    if (state.nodes.empty() || state.nodes.size() > 8)
        issue("invalid-node-count", {}, "A chain must contain between 1 and 8 nodes.");

    std::set<std::string> nodeIds;
    std::size_t perSliceNodeCount = 0;
    std::map<std::string, unsigned> perSliceTypeCounts;
    for (const auto& node : state.nodes)
    {
        if (node.nodeId.empty() || !nodeIds.insert(node.nodeId).second)
            issue("duplicate-or-missing-node-id", node.nodeId, "Node IDs must be non-empty and unique.");
        const auto* effect = findEffect(node.effectType);
        if (effect == nullptr)
        {
            issue("unknown-effect", node.nodeId, "Effect type is not present in the schema registry.");
            continue;
        }
        if (!effect->processorImplemented
            || (node.scope == Scope::global && !effect->chainRuntimeIntegrated)
            || (node.scope == Scope::slice && !effect->sliceRuntimeIntegrated))
            result.runtimeSupported = false;
        if ((node.scope == Scope::global && !effect->supportsGlobal)
            || (node.scope == Scope::slice && !effect->supportsSlice))
            issue("unsupported-scope", node.nodeId, "Effect type does not support this scope.");
        if (node.scope == Scope::slice)
        {
            ++perSliceNodeCount;
            const auto count = ++perSliceTypeCounts[effect->id];
            if (effect->maximumPerVoiceInstances > 0 && count > effect->maximumPerVoiceInstances)
                issue("per-voice-instance-limit", node.nodeId,
                      "Per-voice instance limit for this effect type was exceeded.");
        }
        if (!std::isfinite(node.mix) || node.mix < 0.0 || node.mix > 1.0)
            issue("invalid-mix", node.nodeId, "Node mix must be finite and in [0, 1].");

        std::set<std::string> parameterIds;
        for (const auto& parameter : node.parameters)
        {
            if (!parameterIds.insert(parameter.id).second)
            {
                issue("duplicate-parameter", node.nodeId, "Parameter IDs must be unique within a node.");
                continue;
            }
            const auto* spec = findParameter(*effect, parameter.id);
            if (spec == nullptr)
            {
                issue("unknown-parameter", node.nodeId, "Parameter ID is not defined for this effect.");
                continue;
            }
            if (!std::isfinite(parameter.value) || parameter.value < spec->minimum
                || parameter.value > spec->maximum)
                issue("parameter-out-of-range", node.nodeId, "Parameter is non-finite or outside its declared range.");
            else if (spec->step > 0.0
                     && std::abs((parameter.value - spec->minimum) / spec->step
                                 - std::round((parameter.value - spec->minimum) / spec->step)) > 1.0e-8)
                issue("parameter-invalid-step", node.nodeId, "Parameter value does not match its discrete step.");
        }
        for (const auto& spec : effect->parameters)
            if (std::none_of(node.parameters.begin(), node.parameters.end(),
                    [&spec](const auto& value) { return value.id == spec.id; }))
            {
                issue("missing-parameter", node.nodeId,
                      "Node is missing declared parameter '" + spec.id + "'.");
                break;
            }
    }
    if (perSliceNodeCount > 4)
        issue("per-voice-chain-limit", {}, "Per-slice chains may contain at most four nodes.");
    if (requireImplementedProcessors && !result.runtimeSupported)
        issue("processor-not-runtime-integrated", {},
              "The effect is known, but its processor is not available for the requested runtime scope.");
    return result;
}

ChainState migrateLegacyBasicFx(double tone, double drive, double echo, double blend)
{
    ChainState state;
    state.nodes.push_back({ "legacy-basic", "legacy-basic", Scope::global, true, 1.0,
        { { "tone", tone }, { "drive", drive }, { "echo", echo }, { "blend", blend } } });
    return state;
}

juce::ValueTree toValueTree(const ChainState& state)
{
    juce::ValueTree tree("FX_ENGINE_STATE");
    tree.setProperty("schemaVersion", state.schemaVersion, nullptr);
    // XML ValueTree round-trips on Windows have been observed to drop the
    // first repeated PARAMETER child. Store v2 parameters as named node
    // properties while retaining the v1 child reader for existing projects.
    tree.setProperty("serializationVersion", 2, nullptr);
    tree.setProperty("presetId", stringFromUtf8(state.presetId), nullptr);
    for (const auto& node : state.nodes)
    {
        juce::ValueTree nodeTree("NODE");
        nodeTree.setProperty("nodeId", stringFromUtf8(node.nodeId), nullptr);
        nodeTree.setProperty("effectType", stringFromUtf8(node.effectType), nullptr);
        nodeTree.setProperty("scope", node.scope == Scope::global ? "global" : "slice", nullptr);
        nodeTree.setProperty("enabled", node.enabled, nullptr);
        nodeTree.setProperty("mix", node.mix, nullptr);
        for (const auto& parameter : node.parameters)
            nodeTree.setProperty(serializedParameterProperty(parameter.id), parameter.value, nullptr);
        tree.addChild(nodeTree, -1, nullptr);
    }
    return tree;
}

bool fromValueTree(const juce::ValueTree& tree, ChainState& result, Validation& validation)
{
    if (!tree.isValid() || !tree.hasType("FX_ENGINE_STATE"))
    {
        validation.issues.push_back({ "malformed-tree", {}, "Expected an FX_ENGINE_STATE tree." });
        return false;
    }
    auto malformed = [&validation](const char* detail)
    {
        validation.issues.push_back({ "malformed-tree", {}, detail });
        return false;
    };
    ChainState parsed;
    parsed.schemaVersion = static_cast<int>(tree.getProperty("schemaVersion", 0));
    const auto serializationVersion = static_cast<int>(tree.getProperty("serializationVersion", 1));
    if (serializationVersion < 1 || serializationVersion > 2)
        return malformed("FX state uses an unsupported serialization version.");
    parsed.presetId = tree.getProperty("presetId").toString().toStdString();
    for (int childIndex = 0; childIndex < tree.getNumChildren(); ++childIndex)
    {
        const auto nodeTree = tree.getChild(childIndex);
        if (!nodeTree.hasType("NODE"))
            return malformed("FX state may contain only NODE children.");
        Node node;
        node.nodeId = nodeTree.getProperty("nodeId").toString().toStdString();
        node.effectType = nodeTree.getProperty("effectType").toString().toStdString();
        const auto scope = nodeTree.getProperty("scope").toString();
        if (scope == "global") node.scope = Scope::global;
        else if (scope == "slice") node.scope = Scope::slice;
        else return malformed("Node scope is missing or unknown.");
        const auto enabled = nodeTree.getProperty("enabled");
        if (!readBooleanProperty(enabled, node.enabled))
            return malformed("Node enabled field must be boolean.");
        const auto mix = nodeTree.getProperty("mix");
        if (!readNumericProperty(mix, node.mix)) return malformed("Node mix must be numeric.");
        if (serializationVersion == 1)
        {
            for (int parameterIndex = 0; parameterIndex < nodeTree.getNumChildren(); ++parameterIndex)
            {
                const auto parameterTree = nodeTree.getChild(parameterIndex);
                if (!parameterTree.hasType("PARAMETER"))
                    return malformed("Node may contain only PARAMETER children.");
                const auto value = parameterTree.getProperty("value");
                double parsedValue = 0.0;
                if (!readNumericProperty(value, parsedValue))
                    return malformed("Parameter value must be numeric.");
                node.parameters.push_back({ parameterTree.getProperty("id").toString().toStdString(),
                                            parsedValue });
            }
        }
        else
        {
            if (nodeTree.getNumChildren() != 0)
                return malformed("Version 2 FX nodes store parameters as properties.");
            if (const auto* effect = findEffect(node.effectType))
                for (const auto& spec : effect->parameters)
                {
                    double parsedValue = 0.0;
                    if (!readNumericProperty(nodeTree.getProperty(
                            serializedParameterProperty(spec.id)), parsedValue))
                        return malformed("Node is missing or has an invalid serialized parameter.");
                    node.parameters.push_back({ spec.id, parsedValue });
                }
        }
        parsed.nodes.push_back(std::move(node));
    }
    validation = validate(parsed, false);
    if (!validation.valid()) return false;
    result = std::move(parsed);
    return true;
}

bool readLegacyBasicFx(const juce::ValueTree& parameterState, ChainState& result)
{
    double tone = 1.0, drive = 0.0, echo = 0.0, blend = 0.0;
    if (!readNormalizedParameter(parameterState, "fx_tone", tone, tone)
        || !readNormalizedParameter(parameterState, "fx_drive", drive, drive)
        || !readNormalizedParameter(parameterState, "fx_echo", echo, echo)
        || !readNormalizedParameter(parameterState, "fx_blend", blend, blend))
        return false;
    result = migrateLegacyBasicFx(tone, drive, echo, blend);
    return validate(result, true).valid();
}

} // namespace fx
