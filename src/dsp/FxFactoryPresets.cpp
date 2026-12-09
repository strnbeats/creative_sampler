#include "FxFactoryPresets.h"

#include <algorithm>
#include <cmath>

namespace fx
{
namespace
{
using T = MacroTarget;
using M = MacroDefinition;

T target(const char* type, const char* parameter, double from, double to,
         MacroCurve curve = MacroCurve::linear)
{
    const std::string id(parameter);
    std::string unit = "ratio";
    if (id.find("Hz") != std::string::npos) unit = "Hz";
    else if (id == "timeMs" || id == "grainMs" || id == "depthMs"
             || id == "preDelayMs" || id == "positionSprayMs"
             || id == "repeatWindowMs") unit = "ms";
    else if (id == "decaySec") unit = "s";
    else if (id == "driveDb") unit = "dB";
    else if (id == "phaseDeg") unit = "deg";
    else if (id == "pitchSemitones") unit = "st";
    else if (id == "bitDepth") unit = "bit";
    else if (id == "resonanceQ") unit = "Q";
    else if (id == "mode" || id == "stereoMode") unit = "enum";
    const bool eventBoundary = id == "grainMs" || id == "repeatWindowMs"
        || id == "repeatCount" || id == "bitDepth" || id == "holdRateHz";
    return { type, parameter, from, to, curve, std::move(unit), 10.0, eventBoundary };
}

M macro(const char* label, const char* hint, const char* material, double initial,
        std::initializer_list<T> targets)
{
    return { label, hint, material, initial, std::vector<T>(targets) };
}

Node node(const char* type, std::initializer_list<ParameterValue> overrides)
{
    Node result;
    result.nodeId = type;
    result.effectType = type;
    result.scope = Scope::global;
    result.enabled = true;
    result.mix = 1.0;
    if (const auto* spec = findEffect(type))
        for (const auto& parameter : spec->parameters)
        {
            const auto found = std::find_if(overrides.begin(), overrides.end(),
                [&parameter](const auto& value) { return value.id == parameter.id; });
            result.parameters.push_back({ parameter.id,
                found == overrides.end() ? parameter.defaultValue : found->value });
        }
    return result;
}

FactoryPresetDefinition preset(const char* id, const char* name,
    std::initializer_list<Node> nodes, std::array<M, 6> macros)
{
    ChainState chain;
    chain.presetId = id;
    chain.nodes.assign(nodes.begin(), nodes.end());
    return { id, name, std::move(chain), std::move(macros) };
}

double transformed(const MacroTarget& targetSpec, double value) noexcept
{
    const auto t = std::clamp(value, 0.0, 1.0);
    if (targetSpec.curve == MacroCurve::log)
    {
        if (targetSpec.from <= 0.0 || targetSpec.to <= 0.0)
            return targetSpec.from + t * (targetSpec.to - targetSpec.from);
        return targetSpec.from * std::pow(targetSpec.to / targetSpec.from, t);
    }
    double shaped = t;
    if (targetSpec.curve == MacroCurve::easeIn) shaped = t * t;
    else if (targetSpec.curve == MacroCurve::easeOut) shaped = 1.0 - (1.0 - t) * (1.0 - t);
    auto result = targetSpec.from + shaped * (targetSpec.to - targetSpec.from);
    if (targetSpec.curve == MacroCurve::integer || targetSpec.curve == MacroCurve::stepped)
        result = std::round(result);
    return result;
}

bool mappingExists(const FactoryPresetDefinition& presetDef, const MacroTarget& targetSpec) noexcept
{
    for (const auto& nodeDef : presetDef.chain.nodes)
    {
        if (nodeDef.effectType != targetSpec.effectType) continue;
        const auto* effect = findEffect(nodeDef.effectType);
        if (effect == nullptr) return false;
        const auto found = std::find_if(effect->parameters.begin(), effect->parameters.end(),
            [&targetSpec](const auto& parameter) { return parameter.id == targetSpec.parameterId; });
        return found != effect->parameters.end();
    }
    return false;
}
}

const std::array<FactoryPresetDefinition, 11>& factoryPresets()
{
    // node() obtains defaults from the lazily initialized effect registry.
    static const std::array<FactoryPresetDefinition, 11> definitions {{
        preset("pink-meltdown", "Pink Meltdown", {
            node("TapeSat", {{"driveDb",8},{"toneHz",12000}}),
            node("Bitcrush", {{"bitDepth",16},{"holdRateHz",18000}}),
            node("GranularTexture", {{"grainMs",90},{"densityHz",8},{"mix",.12}}),
            node("Modulation", {{"mode",0},{"rateHz",.3},{"depthMs",5},{"mix",.08}}),
            node("Space", {{"decaySec",1.8},{"mix",.14}}),
            node("Delay", {{"timeMs",280},{"feedback",.18},{"mix",.08}}),
            node("StutterGate", {{"rateHz",2},{"gateDepth",.08},{"mix",.05}})
        }, {{
            macro("Heat","От мягкого к раскалённому насыщению","heat",.58, {target("TapeSat","driveDb",0,18,MacroCurve::easeIn),target("TapeSat","toneHz",16000,6000,MacroCurve::log)}),
            macro("Crush","Цифровая деградация","crush",.27, {target("Bitcrush","bitDepth",24,6,MacroCurve::integer),target("Bitcrush","holdRateHz",24000,6000,MacroCurve::log)}),
            macro("Grain","Зернистая текстура","grain",.42, {target("GranularTexture","densityHz",2,20,MacroCurve::easeIn),target("GranularTexture","grainMs",180,45,MacroCurve::log)}),
            macro("Motion","Больше движения и ширины","motion",.64, {target("Modulation","rateHz",.08,2.5,MacroCurve::log),target("Modulation","depthMs",0,9,MacroCurve::easeIn)}),
            macro("Space","Раскрытие хвоста","space",.36, {target("Space","decaySec",.4,6,MacroCurve::log),target("Space","mix",0,.42,MacroCurve::easeIn)}),
            macro("Chaos","Плотнее stutter и повторы","chaos",.18, {target("StutterGate","rateHz",1,12,MacroCurve::log),target("StutterGate","gateDepth",0,.85,MacroCurve::easeIn)})
        }}),
        preset("glass-vocal", "Glass Vocal", {
            node("Filter", {{"mode",0},{"cutoffHz",17000},{"resonanceQ",.7}}), node("TapeSat", {{"driveDb",1},{"toneHz",18000}}),
            node("Modulation", {{"mode",0},{"rateHz",.18},{"depthMs",4},{"mix",.12}}), node("GranularTexture", {{"grainMs",180},{"densityHz",3},{"mix",.03}}),
            node("Delay", {{"timeMs",340},{"feedback",.22},{"mix",.15}}), node("Space", {{"decaySec",2.6},{"preDelayMs",28},{"mix",.18}})
        }, {{
            macro("Air","Открытый верх без лишнего drive","air",.64, {target("Filter","cutoffHz",5000,19000,MacroCurve::log),target("TapeSat","driveDb",0,4,MacroCurve::easeIn)}),
            macro("Shine","Яркость и лёгкая сатурация","prism",.38, {target("Filter","resonanceQ",.7,2.5,MacroCurve::easeIn),target("TapeSat","bias",-.05,.12)}),
            macro("Width","Стерео-движение","motion",.52, {target("Modulation","depthMs",0,8,MacroCurve::easeIn),target("Modulation","phaseDeg",0,120)}),
            macro("Delay","Ясные вокальные повторы","echo",.24, {target("Delay","timeMs",90,520,MacroCurve::log),target("Delay","feedback",0,.48,MacroCurve::easeIn)}),
            macro("Texture","Едва заметная зернистость","grain",.17, {target("GranularTexture","mix",0,.24,MacroCurve::easeIn),target("GranularTexture","positionSprayMs",0,70,MacroCurve::easeIn)}),
            macro("Bloom","Диффузный вокальный хвост","space",.45, {target("Space","decaySec",.5,5.5,MacroCurve::log),target("Space","mix",0,.38,MacroCurve::easeIn)})
        }}),
        preset("dreamsick", "Dreamsick", {
            node("Filter", {{"mode",0},{"cutoffHz",11000},{"resonanceQ",.8}}), node("Modulation", {{"mode",0},{"rateHz",.12},{"depthMs",8},{"mix",.22}}),
            node("GranularTexture", {{"grainMs",150},{"densityHz",5},{"pitchSemitones",3},{"mix",.16}}), node("Delay", {{"timeMs",420},{"feedback",.2},{"mix",.08}}),
            node("Space", {{"decaySec",6},{"dampingHz",6000},{"mix",.28}})
        }, {{
            macro("Drift","Медленное раскачивание","motion",.40, {target("Modulation","rateHz",.05,.8,MacroCurve::log),target("Modulation","depthMs",0,12,MacroCurve::easeIn)}),
            macro("Blur","Смягчение атаки и верхов","air",.62, {target("Filter","cutoffHz",18000,3500,MacroCurve::log),target("Filter","mix",0,.8,MacroCurve::easeIn)}),
            macro("Shimmer","Гранулярная высота и воздух","prism",.29, {target("GranularTexture","pitchSemitones",0,12,MacroCurve::easeIn),target("GranularTexture","mix",0,.3,MacroCurve::easeIn)}),
            macro("Depth","От отдельных повторов к глубине","echo",.54, {target("Delay","feedback",0,.55,MacroCurve::easeIn),target("Delay","mix",0,.32,MacroCurve::easeIn)}),
            macro("Motion","Медленный фильтровый пульс","energy",.23, {target("Filter","resonanceQ",.5,4,MacroCurve::easeIn),target("Modulation","rateHz",.05,.45,MacroCurve::log)}),
            macro("Atmosphere","Длинное диффузное пространство","space",.72, {target("Space","decaySec",1,10,MacroCurve::log),target("Space","stereoWidth",.2,1,MacroCurve::easeOut)})
        }}),
        preset("broken-cd", "Broken CD", {
            node("StutterGate", {{"rateHz",5},{"repeatWindowMs",180},{"repeatCount",3},{"gateDepth",.55},{"mix",.35}}), node("Bitcrush", {{"bitDepth",8},{"holdRateHz",8000},{"mix",.65}}),
            node("Modulation", {{"mode",1},{"rateHz",.7},{"depthMs",2},{"mix",.12}}), node("Filter", {{"mode",0},{"cutoffHz",9000},{"resonanceQ",1.2}}),
            node("GranularTexture", {{"grainMs",45},{"densityHz",18},{"positionSprayMs",100},{"mix",.08}}), node("Space", {{"decaySec",.7},{"mix",.08}}),
            node("Delay", {{"timeMs",120},{"feedback",.32},{"mix",.2}})
        }, {{
            macro("Skip","Ритмическое пропускание/повтор","energy",.31, {target("StutterGate","repeatWindowMs",500,60,MacroCurve::log),target("StutterGate","repeatCount",1,8)}),
            macro("Chip","Снижение битности и частоты hold","crush",.57, {target("Bitcrush","bitDepth",24,4,MacroCurve::integer),target("Bitcrush","holdRateHz",32000,2500,MacroCurve::log)}),
            macro("Stutter","Частые короткие захваты","echo",.43, {target("StutterGate","rateHz",.5,16,MacroCurve::log),target("StutterGate","mix",0,.75,MacroCurve::easeIn)}),
            macro("Swing","Сужение и цифровой сдвиг","chrome",.22, {target("Modulation","depthMs",0,5,MacroCurve::easeIn),target("Bitcrush","jitter",0,.55,MacroCurve::easeIn)}),
            macro("Smear","Размывание фрагментов","space",.33, {target("Space","preDelayMs",0,120,MacroCurve::easeIn),target("Space","decaySec",.25,3,MacroCurve::log)}),
            macro("Scatter","Раздвинутые гранулярные зёрна","chaos",.68, {target("GranularTexture","positionSprayMs",0,220,MacroCurve::easeIn),target("GranularTexture","densityHz",2,24,MacroCurve::easeIn)})
        }}),
        preset("tape-memories", "Tape Memories", {
            node("TapeSat", {{"driveDb",6},{"bias",.12},{"toneHz",9500}}), node("Modulation", {{"mode",0},{"rateHz",.32},{"depthMs",2.2},{"mix",.14}}),
            node("Filter", {{"mode",0},{"cutoffHz",12000},{"resonanceQ",.7}}), node("Bitcrush", {{"bitDepth",20},{"holdRateHz",30000},{"mix",.04}}),
            node("Delay", {{"timeMs",310},{"feedback",.3},{"toneHz",5000},{"mix",.18}})
        }, {{
            macro("Bias","Тёплая лента с явной насыщенностью","film",.51, {target("TapeSat","driveDb",0,14,MacroCurve::easeIn),target("TapeSat","bias",-.15,.25)}),
            macro("Dust","Потеря верхов без добавления шума","grain",.20, {target("Filter","cutoffHz",18000,5000,MacroCurve::log),target("Bitcrush","bitDepth",24,16)}),
            macro("Wow","Неспешная модуляция высоты/тембра","motion",.38, {target("Modulation","rateHz",.05,1.2,MacroCurve::log),target("Modulation","phaseDeg",0,90)}),
            macro("Flutter","Более быстрая лёгкая нестабильность","heat",.14, {target("Modulation","depthMs",0,3,MacroCurve::easeIn),target("Modulation","feedback",0,.3,MacroCurve::easeIn)}),
            macro("Echo","Затемняющиеся повторы","echo",.44, {target("Delay","feedback",0,.65,MacroCurve::easeIn),target("Delay","toneHz",14000,2200,MacroCurve::log)}),
            macro("Wear","Изношенность и узкая полоса","crush",.30, {target("Bitcrush","holdRateHz",30000,7000,MacroCurve::log),target("Bitcrush","mix",0,.65,MacroCurve::easeIn)})
        }}),
        preset("liquid-motion", "Liquid Motion", {
            node("Filter", {{"mode",0},{"cutoffHz",14000},{"resonanceQ",1.1}}), node("Modulation", {{"mode",0},{"rateHz",.35},{"depthMs",7},{"phaseDeg",120},{"mix",.3}}),
            node("Delay", {{"timeMs",220},{"feedback",.24},{"width",.7},{"mix",.12}}), node("Space", {{"decaySec",1.5},{"stereoWidth",.8},{"mix",.12}})
        }, {{
            macro("Shape","Резонансный фокус","prism",.36, {target("Filter","cutoffHz",500,12000,MacroCurve::log),target("Filter","resonanceQ",.7,7,MacroCurve::easeIn)}),
            macro("Pulse","Более частый открывающийся фильтр","energy",.58, {target("Modulation","rateHz",.15,5,MacroCurve::log),target("Modulation","depthMs",0,6,MacroCurve::easeIn)}),
            macro("Phase","Глубина chorus/flanger","echo",.46, {target("Modulation","depthMs",0,14,MacroCurve::easeIn),target("Modulation","feedback",0,.55,MacroCurve::easeIn)}),
            macro("Flow","Непрерывное стерео-движение","motion",.63, {target("Modulation","rateHz",.08,3,MacroCurve::log),target("Modulation","phaseDeg",0,180)}),
            macro("Width","Стерео-ширина wet component","chrome",.33, {target("Modulation","phaseDeg",0,150),target("Space","stereoWidth",0,1,MacroCurve::easeOut)}),
            macro("Focus","Сужение спектра к ясному центру","air",.47, {target("Filter","cutoffHz",20000,2500,MacroCurve::log),target("Filter","mix",0,1,MacroCurve::easeIn)})
        }}),
        preset("chrome-tears", "Chrome Tears", {
            node("TapeSat", {{"driveDb",4},{"bias",.1},{"toneHz",18000}}), node("Filter", {{"mode",0},{"cutoffHz",20000},{"resonanceQ",.7}}),
            node("Modulation", {{"mode",1},{"rateHz",.22},{"depthMs",5},{"feedback",.42},{"mix",.28}}), node("GranularTexture", {{"grainMs",140},{"densityHz",3},{"mix",.02}}),
            node("Delay", {{"timeMs",410},{"feedback",.2},{"stereoMode",1},{"mix",.16}}), node("Space", {{"decaySec",2.2},{"preDelayMs",45},{"mix",.16}})
        }, {{
            macro("Chrome","Металлическое отражение","chrome",.74, {target("Modulation","mode",0,1,MacroCurve::stepped),target("Modulation","feedback",0,.68,MacroCurve::easeIn)}),
            macro("Bend","Нестабильность высоты через delay modulation","motion",.32, {target("Modulation","rateHz",.05,1.4,MacroCurve::log),target("Modulation","depthMs",0,12,MacroCurve::easeIn)}),
            macro("Gleam","Блестящий верх","prism",.56, {target("Filter","cutoffHz",4000,20000,MacroCurve::log),target("TapeSat","driveDb",0,5,MacroCurve::easeIn)}),
            macro("Tears","Широкий modulated echo","air",.46, {target("Delay","timeMs",80,440,MacroCurve::log),target("Delay","mix",0,.4,MacroCurve::easeIn)}),
            macro("Rattle","Стеклянный granular edge","grain",.23, {target("GranularTexture","grainMs",220,30,MacroCurve::log),target("GranularTexture","densityHz",2,18,MacroCurve::easeIn)}),
            macro("Mirror","Длинный отражённый tail","echo",.61, {target("Space","preDelayMs",0,160,MacroCurve::easeIn),target("Space","mix",0,.46,MacroCurve::easeIn)})
        }}),
        preset("infinite-space", "Infinite Space", {
            node("Filter", {{"mode",0},{"cutoffHz",12000},{"resonanceQ",.7}}), node("GranularTexture", {{"grainMs",210},{"densityHz",7},{"positionSprayMs",160},{"mix",.2}}),
            node("Delay", {{"timeMs",740},{"feedback",.35},{"mix",.24}}), node("Space", {{"decaySec",10},{"dampingHz",4000},{"preDelayMs",80},{"mix",.36}})
        }, {{
            macro("Horizon","Размер и длинный хвост","space",.78, {target("Space","size",.5,2,MacroCurve::easeIn),target("Space","decaySec",1,12,MacroCurve::log)}),
            macro("Mist","Рассеивание и затемнение","air",.54, {target("Space","dampingHz",16000,2000,MacroCurve::log),target("Space","mix",0,.5,MacroCurve::easeIn)}),
            macro("Freeze","От обычных grains к зависающей текстуре","prism",.37, {target("GranularTexture","densityHz",2,28,MacroCurve::easeIn),target("GranularTexture","grainMs",80,250,MacroCurve::log)}),
            macro("Distance","Предзадержка дальнего отражения","echo",.62, {target("Space","preDelayMs",0,200,MacroCurve::easeIn),target("Delay","timeMs",180,1200,MacroCurve::log)}),
            macro("Gravity","Низкий тёмный спектр","chrome",.29, {target("Filter","cutoffHz",18000,800,MacroCurve::log),target("Space","dampingHz",18000,1500,MacroCurve::log)}),
            macro("Stars","Редкие мелкие зерна в хвосте","grain",.48, {target("GranularTexture","densityHz",2,14,MacroCurve::easeIn),target("GranularTexture","positionSprayMs",0,250,MacroCurve::easeIn)})
        }}),
        preset("digital-heartbeat", "Digital Heartbeat", {
            node("Filter", {{"mode",0},{"cutoffHz",16000},{"resonanceQ",1.4}}), node("TapeSat", {{"driveDb",2},{"toneHz",18000}}),
            node("Modulation", {{"mode",0},{"rateHz",.5},{"depthMs",1},{"mix",.04}}), node("StutterGate", {{"rateHz",4},{"duty",.45},{"repeatWindowMs",125},{"repeatCount",4},{"gateDepth",.72},{"mix",.5}}),
            node("Bitcrush", {{"bitDepth",12},{"holdRateHz",12000},{"mix",.25}}), node("Delay", {{"timeMs",250},{"feedback",.38},{"mix",.2}})
        }, {{
            macro("Heart","Глубина ритмического gate","energy",.71, {target("StutterGate","gateDepth",0,1,MacroCurve::easeIn),target("StutterGate","duty",.8,.2,MacroCurve::easeOut)}),
            macro("Clock","Скорость повторения и digital hold","crush",.56, {target("StutterGate","rateHz",1,18,MacroCurve::log),target("Bitcrush","holdRateHz",24000,4000,MacroCurve::log)}),
            macro("Snap","Быстрый transient через drive","heat",.44, {target("TapeSat","driveDb",0,10,MacroCurve::easeIn),target("Filter","cutoffHz",5000,16000,MacroCurve::log)}),
            macro("Steps","Смена размера повторяемого окна","echo",.27, {target("StutterGate","repeatWindowMs",700,50,MacroCurve::log),target("StutterGate","repeatCount",1,6,MacroCurve::integer)}),
            macro("Glitch","Глубина и интенсивность прерывания","chaos",.19, {target("StutterGate","gateDepth",0,.75,MacroCurve::easeIn),target("Bitcrush","jitter",0,.65,MacroCurve::easeIn)}),
            macro("Push","Подвижные повторы","motion",.63, {target("Modulation","rateHz",.08,4,MacroCurve::log),target("Delay","feedback",0,.72,MacroCurve::easeIn)})
        }}),
        preset("angel-exe", "Angel.exe", {
            node("Bitcrush", {{"bitDepth",18},{"holdRateHz",32000},{"mix",.16}}), node("Filter", {{"mode",0},{"cutoffHz",19000},{"resonanceQ",.7}}),
            node("TapeSat", {{"driveDb",3},{"bias",.08}}), node("StutterGate", {{"rateHz",1.2},{"gateDepth",.04},{"mix",.03}}),
            node("GranularTexture", {{"grainMs",55},{"densityHz",12},{"stereoSpread",.6},{"mix",.12}}), node("Space", {{"decaySec",3.5},{"dampingHz",10000},{"mix",.2}})
        }, {{
            macro("Halo","Гранулярный ореол","air",.72, {target("GranularTexture","mix",0,.45,MacroCurve::easeIn),target("GranularTexture","stereoSpread",0,1,MacroCurve::easeOut)}),
            macro("Grace","Светлый верх без жёсткой сатурации","prism",.52, {target("Filter","cutoffHz",6000,20000,MacroCurve::log),target("Space","dampingHz",4000,18000,MacroCurve::log)}),
            macro("Error","От лёгкого цифрового sheen к деградации","crush",.37, {target("Bitcrush","bitDepth",24,5,MacroCurve::integer),target("Bitcrush","holdRateHz",30000,3000,MacroCurve::log)}),
            macro("Flicker","Прерывистость и ритмический акцент","energy",.18, {target("StutterGate","rateHz",.5,14,MacroCurve::log),target("StutterGate","gateDepth",0,.9,MacroCurve::easeIn)}),
            macro("Stain","Тёплая неравномерная окраска","film",.28, {target("TapeSat","bias",-.2,.35),target("TapeSat","driveDb",0,12,MacroCurve::easeIn)}),
            macro("Ascend","Светящийся большой хвост","space",.63, {target("Space","decaySec",.4,9,MacroCurve::log),target("Space","mix",0,.48,MacroCurve::easeIn)})
        }}),
        []
        {
            auto result = preset("initial", "Initial", {}, {});
            result.macrosEnabled = false;
            return result;
        }()
    }};
    return definitions;
}

const FactoryPresetDefinition* findFactoryPreset(const std::string& id) noexcept
{
    const auto& definitions = factoryPresets();
    const auto found = std::find_if(definitions.begin(), definitions.end(),
        [&id](const auto& item) { return item.id == id; });
    return found == definitions.end() ? nullptr : &*found;
}

double evaluateMacroTarget(const MacroTarget& targetSpec, double normalized) noexcept
{
    return transformed(targetSpec, std::isfinite(normalized) ? normalized : 0.0);
}

juce::ValueTree toFactoryPresetValueTree(const std::string& presetId, const ChainState& chain)
{
    juce::ValueTree state("FX_FACTORY_STATE");
    state.setProperty("schemaVersion", 1, nullptr);
    state.setProperty("presetId", juce::String::fromUTF8(presetId.c_str()), nullptr);
    state.addChild(toValueTree(chain), -1, nullptr);
    return state;
}

bool fromFactoryPresetValueTree(const juce::ValueTree& tree, std::string& presetId,
                                ChainState& chain, std::string& error)
{
    error.clear();
    if (!tree.isValid() || !tree.hasType("FX_FACTORY_STATE")
        || static_cast<int>(tree.getProperty("schemaVersion", 0)) != 1)
    {
        error = "Factory preset state is missing or uses an unsupported schema version.";
        return false;
    }
    const auto parsedId = tree.getProperty("presetId").toString().toStdString();
    const auto chainTree = tree.getChildWithName("FX_ENGINE_STATE");
    Validation validation;
    ChainState parsedChain;
    const auto isInitialBypass = parsedId == "initial";
    bool chainValid = false;
    if (isInitialBypass)
    {
        chainValid = chainTree.isValid()
            && chainTree.getProperty("presetId").toString() == "initial"
            && chainTree.getNumChildren() == 0;
        if (!chainValid)
            error = "Initial must contain a valid empty FX_ENGINE_STATE chain.";
    }
    else
    {
        chainValid = fromValueTree(chainTree, parsedChain, validation);
        if (chainValid)
        {
            validation = validate(parsedChain, true);
            chainValid = validation.valid();
        }
        if (!chainValid)
        {
            if (!validation.issues.empty())
            {
                const auto& issue = validation.issues.front();
                error = issue.code + " at node '" + issue.nodeId + "': " + issue.detail;
            }
            else
                error = "Factory preset chain tree is missing or malformed.";
        }
    }
    if (parsedId.empty() || !chainValid)
    {
        if (error.empty())
            error = "Factory preset state contains an invalid executable chain.";
        return false;
    }
    if (isInitialBypass)
        parsedChain.presetId = "initial";
    if ((parsedId == "legacy-basic-v0" && parsedChain.presetId != parsedId)
        || (parsedId != "legacy-basic-v0"
            && (findFactoryPreset(parsedId) == nullptr || parsedChain.presetId != parsedId)))
    {
        error = "Factory preset ID does not match the stored chain (presetId='" + parsedId
            + "', chainPresetId='" + parsedChain.presetId + "').";
        return false;
    }
    presetId = parsedId;
    chain = std::move(parsedChain);
    return true;
}

bool applyMacroValues(const FactoryPresetDefinition& presetDef,
                      const std::array<double, 6>& values, ChainState& result,
                      std::string& error)
{
    error.clear();
    if (!presetDef.macrosEnabled)
    {
        result = presetDef.chain;
        return true;
    }
    if (!validate(presetDef.chain, true).valid())
    {
        error = "Factory preset chain is invalid or not executable.";
        return false;
    }
    for (std::size_t slot = 0; slot < presetDef.macros.size(); ++slot)
    {
        if (presetDef.macros[slot].targets.empty())
        {
            error = "Every factory macro must have at least one target.";
            return false;
        }
        for (const auto& item : presetDef.macros[slot].targets)
            if (!mappingExists(presetDef, item))
            {
                error = "Macro target does not resolve to a parameter in its factory chain.";
                return false;
            }
    }
    result = presetDef.chain;
    for (std::size_t slot = 0; slot < presetDef.macros.size(); ++slot)
    {
        const auto value = std::isfinite(values[slot]) ? std::clamp(values[slot], 0.0, 1.0)
                                                        : presetDef.macros[slot].initialValue;
        const auto initial = presetDef.macros[slot].initialValue;
        for (const auto& mapping : presetDef.macros[slot].targets)
        {
            for (auto& nodeDef : result.nodes)
            {
                if (nodeDef.effectType != mapping.effectType) continue;
                const auto* spec = findEffect(mapping.effectType);
                const auto parameterSpec = std::find_if(spec->parameters.begin(), spec->parameters.end(),
                    [&mapping](const auto& item) { return item.id == mapping.parameterId; });
                auto parameter = std::find_if(nodeDef.parameters.begin(), nodeDef.parameters.end(),
                    [&mapping](const auto& item) { return item.id == mapping.parameterId; });
                if (parameter == nodeDef.parameters.end() || parameterSpec == spec->parameters.end())
                {
                    error = "Macro target disappeared while applying the factory definition.";
                    return false;
                }
                const auto range = parameterSpec->maximum - parameterSpec->minimum;
                if (range > 0.0)
                    parameter->value += (transformed(mapping, value) - transformed(mapping, initial)) / range * range;
                parameter->value = std::clamp(parameter->value, parameterSpec->minimum, parameterSpec->maximum);
            }
        }
    }
    for (auto& nodeDef : result.nodes)
        if (const auto* effect = findEffect(nodeDef.effectType))
            for (auto& value : nodeDef.parameters)
            {
                const auto spec = std::find_if(effect->parameters.begin(), effect->parameters.end(),
                    [&value](const auto& item) { return item.id == value.id; });
                if (spec != effect->parameters.end() && spec->step > 0.0)
                    value.value = spec->minimum + std::round((value.value - spec->minimum) / spec->step) * spec->step;
            }
    const auto validation = validate(result, true);
    if (!validation.valid())
    {
        error = "Mapped factory values do not form a valid executable chain.";
        return false;
    }
    return true;
}
} // namespace fx
