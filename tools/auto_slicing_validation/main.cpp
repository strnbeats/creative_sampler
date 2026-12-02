#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_core/juce_core.h>

#include "analysis/AnalysisTypes.h"
#include "analysis/BPMAnalyzer.h"
#include "analysis/TransientAnalyzer.h"
#include "auto_slicing/AutoSlicePlanner.h"
#include "auto_slicing/BeatGridEstimator.h"
#include "auto_slicing/NativeConservative.h"
#include "auto_slicing/SliceQualityDiagnostics.h"
#include "import/AudioImportService.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <limits>
#include <map>
#include <numeric>
#include <optional>
#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>

namespace
{
namespace fs = std::filesystem;

struct ManifestRow
{
    std::string id;
    std::string path;
    std::string category;
    std::string subcategory;
    std::string source;
    std::string format;
    std::string expectedCharacteristics;
    std::string reviewStatus;
    std::string notes;
};

struct StrategyMetrics
{
    std::size_t slices = 0;
    std::size_t transientBoundaries = 0;
    std::size_t gridBoundaries = 0;
    std::size_t shortSlices = 0;
    double minSeconds = 0.0;
    double medianSeconds = 0.0;
    double meanSeconds = 0.0;
    double maxSeconds = 0.0;
    bool valid = false;
    std::string fallback;
};

struct Record
{
    ManifestRow row;
    std::string path;
    std::string hash;
    double sampleRate = 0.0;
    std::int64_t frames = 0;
    int channels = 0;
    int sourceBits = 0;
    std::string decoder;
    std::string error;
    std::optional<double> bpm;
    float bpmConfidence = 0.0f;
    std::string bpmStatus;
    float phaseConfidence = 0.0f;
    std::string gridReliability;
    std::string gridReason;
    std::size_t transients = 0;
    auto_slicing::Plan transientPlan;
    auto_slicing::Plan hybridPlan;
    bool hasPlans = false;
    StrategyMetrics transientMetrics;
    StrategyMetrics hybridMetrics;
};

std::string trim(std::string value)
{
    const auto first = value.find_first_not_of(" \t\r\n");
    if (first == std::string::npos)
        return {};
    const auto last = value.find_last_not_of(" \t\r\n");
    return value.substr(first, last - first + 1);
}

std::vector<std::string> parseCsvRow(const std::string& line)
{
    std::vector<std::string> fields;
    std::string field;
    bool quoted = false;
    for (std::size_t i = 0; i < line.size(); ++i)
    {
        const char ch = line[i];
        if (quoted)
        {
            if (ch == '"' && i + 1 < line.size() && line[i + 1] == '"')
            {
                field.push_back('"');
                ++i;
            }
            else if (ch == '"')
                quoted = false;
            else
                field.push_back(ch);
        }
        else if (ch == '"')
            quoted = true;
        else if (ch == ',')
        {
            fields.push_back(field);
            field.clear();
        }
        else
            field.push_back(ch);
    }
    fields.push_back(field);
    return fields;
}

std::string csvEscape(const std::string& value)
{
    if (value.find_first_of(",\"\r\n") == std::string::npos)
        return value;
    std::string escaped = "\"";
    for (char ch : value)
    {
        if (ch == '"')
            escaped += "\"\"";
        else
            escaped += ch;
    }
    escaped += '"';
    return escaped;
}

std::vector<ManifestRow> readManifest(const fs::path& path)
{
    std::ifstream input(path);
    if (!input)
        throw std::runtime_error("Cannot read manifest: " + path.string());
    std::string line;
    if (!std::getline(input, line))
        throw std::runtime_error("Manifest is empty: " + path.string());
    auto headers = parseCsvRow(line);
    if (!headers.empty() && headers.front().size() >= 3
        && static_cast<unsigned char>(headers.front()[0]) == 0xef
        && static_cast<unsigned char>(headers.front()[1]) == 0xbb
        && static_cast<unsigned char>(headers.front()[2]) == 0xbf)
        headers.front().erase(0, 3);
    std::unordered_map<std::string, std::size_t> columns;
    for (std::size_t i = 0; i < headers.size(); ++i)
        columns[trim(headers[i])] = i;

    const auto column = [&columns](const std::vector<std::string>& values, const char* name)
    {
        const auto found = columns.find(name);
        return found != columns.end() && found->second < values.size()
            ? trim(values[found->second]) : std::string {};
    };
    std::vector<ManifestRow> rows;
    std::size_t lineNumber = 1;
    while (std::getline(input, line))
    {
        ++lineNumber;
        if (trim(line).empty() || trim(line).starts_with('#'))
            continue;
        const auto fields = parseCsvRow(line);
        ManifestRow row;
        row.id = column(fields, "local_id");
        if (row.id.empty()) row.id = column(fields, "id");
        row.path = column(fields, "relative_path");
        row.category = column(fields, "category");
        row.subcategory = column(fields, "subcategory");
        row.source = column(fields, "source");
        row.format = column(fields, "format");
        row.expectedCharacteristics = column(fields, "expected_characteristics");
        row.reviewStatus = column(fields, "review_status");
        row.notes = column(fields, "notes");
        if (row.id.empty() || row.path.empty())
            throw std::runtime_error("Manifest row " + std::to_string(lineNumber)
                                     + " needs local_id/id and relative_path.");
        rows.push_back(std::move(row));
    }
    return rows;
}

std::string jsonString(const std::string& text)
{
    return juce::JSON::toString(juce::var(juce::String::fromUTF8(text.c_str())), true).toStdString();
}

std::string jsonNumber(double value)
{
    if (!std::isfinite(value))
        return "null";
    std::ostringstream out;
    out << std::setprecision(12) << value;
    return out.str();
}

std::string jsonOptional(const std::optional<double>& value)
{
    return value ? jsonNumber(*value) : "null";
}

std::string contentFingerprint(const juce::File& file)
{
    juce::FileInputStream stream(file);
    if (!stream.openedOk())
        throw std::runtime_error("Could not hash input file: " + file.getFullPathName().toStdString());
    std::uint64_t first = 14695981039346656037ull;
    std::uint64_t second = 1099511628211ull ^ 0x9e3779b97f4a7c15ull;
    std::array<char, 65536> bytes {};
    while (!stream.isExhausted())
    {
        const auto count = stream.read(bytes.data(), static_cast<int>(bytes.size()));
        if (count <= 0) break;
        for (int i = 0; i < count; ++i)
        {
            const auto byte = static_cast<unsigned char>(bytes[static_cast<std::size_t>(i)]);
            first = (first ^ byte) * 1099511628211ull;
            second = (second ^ static_cast<std::uint64_t>(byte + 0x9d)) * 14029467366897019727ull;
            second ^= second >> 29;
        }
    }
    std::ostringstream out;
    out << "dual64:" << std::hex << std::setfill('0') << std::setw(16) << first
        << std::setw(16) << second;
    return out.str();
}

std::uint64_t hashWord(const std::string& hash, std::size_t offset)
{
    auto word = hash.substr(offset, 16);
    if (word.size() != 16)
        return 1;
    auto value = static_cast<std::uint64_t>(std::stoull(word, nullptr, 16));
    return value == 0 ? 1 : value;
}

std::string strategyName(auto_slicing::Strategy strategy)
{
    switch (strategy)
    {
        case auto_slicing::Strategy::transient: return "transient";
        case auto_slicing::Strategy::hybrid: return "hybrid";
        case auto_slicing::Strategy::wholeSample: return "wholeSample";
        case auto_slicing::Strategy::conservativePrototype: return "conservativePrototype";
    }
    return "unknown";
}

std::string fallbackName(auto_slicing::FallbackReason reason)
{
    switch (reason)
    {
        case auto_slicing::FallbackReason::none: return "none";
        case auto_slicing::FallbackReason::noTransients: return "noTransients";
        case auto_slicing::FallbackReason::weakTransients: return "weakTransients";
        case auto_slicing::FallbackReason::noFeasibleSplit: return "noFeasibleSplit";
        case auto_slicing::FallbackReason::shortSource: return "shortSource";
        case auto_slicing::FallbackReason::sliceLimit: return "sliceLimit";
        case auto_slicing::FallbackReason::analysisFailed: return "analysisFailed";
        case auto_slicing::FallbackReason::truncatedAnalysis: return "truncatedAnalysis";
    }
    return "unknown";
}

std::string originName(auto_slicing::BoundaryOrigin origin)
{
    switch (origin)
    {
        case auto_slicing::BoundaryOrigin::sourceEdge: return "sourceEdge";
        case auto_slicing::BoundaryOrigin::transient: return "transient";
        case auto_slicing::BoundaryOrigin::gridAssisted: return "gridAssisted";
        case auto_slicing::BoundaryOrigin::fusedCandidate: return "fusedCandidate";
    }
    return "unknown";
}

std::string reliabilityName(auto_slicing::beat_grid::Reliability reliability)
{
    using R = auto_slicing::beat_grid::Reliability;
    switch (reliability)
    {
        case R::reliable: return "reliable";
        case R::ambiguous: return "ambiguous";
        case R::unreliable: return "unreliable";
        case R::insufficientData: return "insufficientData";
    }
    return "unknown";
}

std::string reasonName(auto_slicing::beat_grid::Reason reason)
{
    using R = auto_slicing::beat_grid::Reason;
    switch (reason)
    {
        case R::none: return "none";
        case R::invalidInput: return "invalidInput";
        case R::invalidConfiguration: return "invalidConfiguration";
        case R::missingTempo: return "missingTempo";
        case R::weakTempo: return "weakTempo";
        case R::missingTransients: return "missingTransients";
        case R::insufficientEvents: return "insufficientEvents";
        case R::insufficientDuration: return "insufficientDuration";
        case R::truncatedTransients: return "truncatedTransients";
        case R::weakPhaseEvidence: return "weakPhaseEvidence";
        case R::competingPhases: return "competingPhases";
        case R::competingTempos: return "competingTempos";
        case R::numericalLimit: return "numericalLimit";
    }
    return "unknown";
}

std::string gridDispositionName(auto_slicing::GridDisposition disposition)
{
    using D = auto_slicing::GridDisposition;
    switch (disposition)
    {
        case D::notApplicable: return "notApplicable";
        case D::assisted: return "assisted";
        case D::reliableNoMatch: return "reliableNoMatch";
        case D::transientFallback: return "transientFallback";
    }
    return "unknown";
}

std::string gridFallbackName(auto_slicing::GridFallbackReason reason)
{
    using R = auto_slicing::GridFallbackReason;
    switch (reason)
    {
        case R::none: return "none";
        case R::missingGrid: return "missingGrid";
        case R::sampleMismatch: return "sampleMismatch";
        case R::revisionMismatch: return "revisionMismatch";
        case R::generationMismatch: return "generationMismatch";
        case R::geometryMismatch: return "geometryMismatch";
        case R::insufficientData: return "insufficientData";
        case R::unreliable: return "unreliable";
        case R::ambiguous: return "ambiguous";
        case R::missingPhase: return "missingPhase";
        case R::invalidGrid: return "invalidGrid";
    }
    return "unknown";
}

StrategyMetrics metricsFor(const auto_slicing::Plan& plan, double sampleRate,
                           auto_slicing::Frame minAllowedFrames)
{
    StrategyMetrics metrics;
    metrics.slices = plan.sliceCount();
    metrics.fallback = fallbackName(plan.diagnostics.fallback);
    metrics.valid = !auto_slicing::validatePlan(plan, plan.source, plan.config).has_value();
    metrics.transientBoundaries = static_cast<std::size_t>(std::count_if(
        plan.boundaries.begin(), plan.boundaries.end(), [](const auto& b)
        { return b.origin == auto_slicing::BoundaryOrigin::transient; }));
    metrics.gridBoundaries = static_cast<std::size_t>(std::count_if(
        plan.boundaries.begin(), plan.boundaries.end(), [](const auto& b)
        { return b.origin == auto_slicing::BoundaryOrigin::gridAssisted; }));
    if (metrics.slices == 0 || sampleRate <= 0.0)
        return metrics;
    std::vector<double> durations;
    durations.reserve(metrics.slices);
    for (std::size_t index = 0; index < metrics.slices; ++index)
    {
        const auto slice = plan.sliceAt(index);
        if (!slice)
            continue;
        const auto length = slice->end.frame - slice->start.frame;
        const auto seconds = static_cast<double>(length) / sampleRate;
        durations.push_back(seconds);
        if (length < minAllowedFrames)
            ++metrics.shortSlices;
    }
    if (durations.empty())
        return metrics;
    metrics.minSeconds = *std::min_element(durations.begin(), durations.end());
    metrics.maxSeconds = *std::max_element(durations.begin(), durations.end());
    std::sort(durations.begin(), durations.end());
    const auto middle = durations.size() / 2;
    metrics.medianSeconds = durations.size() % 2 == 0
        ? (durations[middle - 1] + durations[middle]) / 2.0 : durations[middle];
    metrics.meanSeconds = std::accumulate(durations.begin(), durations.end(), 0.0)
        / static_cast<double>(durations.size());
    return metrics;
}

std::string planJson(const auto_slicing::Plan& plan)
{
    const auto fullCoverage = plan.boundaries.size() >= 2 && plan.boundaries.front().frame == 0
        && plan.boundaries.back().frame == plan.source.totalFrames;
    std::ostringstream out;
    out << "{\"strategy\":" << jsonString(strategyName(plan.strategy))
        << ",\"algorithmVersion\":" << plan.algorithmVersion
        << ",\"sliceCount\":" << plan.sliceCount()
        << ",\"fallback\":" << jsonString(fallbackName(plan.diagnostics.fallback))
        << ",\"gridDisposition\":" << jsonString(gridDispositionName(plan.diagnostics.gridDisposition))
        << ",\"gridFallback\":" << jsonString(gridFallbackName(plan.diagnostics.gridFallback))
        << ",\"gridSupportedEvents\":" << plan.diagnostics.gridSupportedEvents
        << ",\"reportedEvents\":" << plan.diagnostics.reportedEvents
        << ",\"eligibleEvents\":" << plan.diagnostics.eligibleEvents
        << ",\"retainedCandidates\":" << plan.diagnostics.retainedCandidates
        << ",\"belowEngineMinimum\":" << (plan.diagnostics.belowEngineMinimum ? "true" : "false")
        << ",\"coverageComplete\":" << (fullCoverage ? "true" : "false")
        << ",\"config\":{\"engineMinimumFrames\":" << plan.config.engineMinimumFrames
        << ",\"minimumSliceSeconds\":" << jsonNumber(plan.config.minimumSliceSeconds)
        << ",\"minimumBoundaryDistanceFrames\":" << plan.config.minimumBoundaryDistanceFrames
        << ",\"sensitivity\":" << jsonNumber(plan.config.sensitivity)
        << ",\"minimumSignificance\":" << jsonNumber(plan.config.minimumSignificance)
        << ",\"maximumSlices\":" << plan.config.maximumSlices
        << ",\"gridAssistWeight\":" << jsonNumber(plan.config.gridAssistWeight)
        << ",\"gridMatchRadiusSeconds\":" << jsonNumber(plan.config.gridMatchRadiusSeconds)
        << ",\"gridMatchRadiusBeatFraction\":" << jsonNumber(plan.config.gridMatchRadiusBeatFraction) << "}"
        << ",\"valid\":" << (auto_slicing::validatePlan(plan, plan.source, plan.config) ? "false" : "true")
        << ",\"boundaries\":[";
    for (std::size_t i = 0; i < plan.boundaries.size(); ++i)
    {
        if (i) out << ',';
        out << "{\"frame\":" << plan.boundaries[i].frame
            << ",\"origin\":" << jsonString(originName(plan.boundaries[i].origin)) << '}';
    }
    out << "],\"slices\":[";
    for (std::size_t i = 0; i < plan.sliceCount(); ++i)
    {
        if (i) out << ',';
        const auto slice = plan.sliceAt(i);
        out << "{\"startFrame\":" << slice->start.frame
            << ",\"endFrame\":" << slice->end.frame
            << ",\"durationFrames\":" << (slice->end.frame - slice->start.frame)
            << ",\"startOrigin\":" << jsonString(originName(slice->start.origin))
            << ",\"endOrigin\":" << jsonString(originName(slice->end.origin)) << '}';
    }
    out << "]}";
    return out.str();
}

std::string qualityJson(const auto_slicing::Plan& plan, const juce::AudioBuffer<float>& pcm,
                        double sampleRate, const std::string& sampleId, const std::string& fingerprint)
{
    const auto report = auto_slicing::diagnosePlan(plan, pcm, sampleRate);
    std::ostringstream out;
    out << std::setprecision(17) << "{\"sampleId\":" << jsonString(sampleId)
        << ",\"pcmFingerprint\":" << jsonString(fingerprint)
        << ",\"sampleRateHz\":" << jsonNumber(sampleRate) << ",\"channels\":" << pcm.getNumChannels()
        << ",\"strategy\":" << jsonString(strategyName(plan.strategy))
        << ",\"planVersion\":" << plan.algorithmVersion << ",\"sliceCount\":" << report.sliceCount
        << ",\"hardFailure\":" << (report.hardFailure ? "true" : "false")
        << ",\"coverageComplete\":" << (report.coverageComplete ? "true" : "false")
        << ",\"coveredFrames\":" << report.coveredFrames
        << ",\"durationMs\":{\"min\":" << jsonNumber(report.minimumDurationMilliseconds)
        << ",\"median\":" << jsonNumber(report.medianDurationMilliseconds)
        << ",\"max\":" << jsonNumber(report.maximumDurationMilliseconds) << "}"
        << ",\"shortSliceFraction\":" << jsonNumber(report.shortSliceFraction)
        << ",\"nearSilencePcmFraction\":" << jsonNumber(report.nearSilencePcmFraction)
        << ",\"musicalSuitability\":\"needsReview\",\"failures\":[";
    for (std::size_t i = 0; i < report.failures.size(); ++i)
        out << (i ? "," : "") << jsonString(report.failures[i]);
    out << "],\"slices\":[";
    for (std::size_t i = 0; i < report.slices.size(); ++i)
    {
        const auto& slice = report.slices[i];
        out << (i ? "," : "") << "{\"startFrame\":" << slice.startFrame << ",\"endFrame\":" << slice.endFrame
            << ",\"durationMs\":" << jsonNumber(slice.durationMilliseconds) << ",\"rms\":" << jsonNumber(slice.rms)
            << ",\"peak\":" << jsonNumber(slice.peak) << ",\"crestFactor\":" << jsonNumber(slice.crestFactor)
            << ",\"nearSilenceFraction\":" << jsonNumber(slice.nearSilenceFraction) << ",\"warnings\":[";
        for (std::size_t warning = 0; warning < slice.warnings.size(); ++warning)
            out << (warning ? "," : "") << "{\"severity\":\"warning\",\"message\":" << jsonString(slice.warnings[warning]) << '}';
        out << "]}";
    }
    out << "]}";
    return out.str();
}

void writeWaveformSvg(const fs::path& path, const juce::AudioBuffer<float>& audio,
                      const auto_slicing::Plan& transient, const auto_slicing::Plan& hybrid)
{
    constexpr int width = 1500;
    constexpr int height = 440;
    constexpr int bins = 1500;
    const auto frames = audio.getNumSamples();
    std::ofstream out(path);
    out << "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"" << width
        << "\" height=\"" << height << "\" viewBox=\"0 0 " << width << ' ' << height << "\">"
        << "<rect width=\"100%\" height=\"100%\" fill=\"#f5f1e9\"/>"
        << "<text x=\"20\" y=\"25\" font-family=\"sans-serif\" font-size=\"15\" fill=\"#332f2a\">"
        << "Transient: red · Hybrid: blue · source edges: charcoal</text>";
    const int trackHeight = audio.getNumChannels() == 1 ? 350 : 165;
    const int topBase = audio.getNumChannels() == 1 ? 235 : 125;
    for (int channel = 0; channel < audio.getNumChannels(); ++channel)
    {
        const int base = audio.getNumChannels() == 1 ? topBase : 105 + channel * 190;
        out << "<line x1=\"0\" y1=\"" << base << "\" x2=\"" << width
            << "\" y2=\"" << base << "\" stroke=\"#b7aa96\"/>";
        out << "<path d=\"";
        for (int bin = 0; bin < bins; ++bin)
        {
            const auto start = static_cast<int>((static_cast<std::int64_t>(bin) * frames) / bins);
            const auto end = std::max(start + 1, static_cast<int>((static_cast<std::int64_t>(bin + 1) * frames) / bins));
            float low = 0.0f, high = 0.0f;
            for (int i = start; i < std::min(end, frames); ++i)
            {
                const auto value = audio.getSample(channel, i);
                low = std::min(low, value);
                high = std::max(high, value);
            }
            const auto x = static_cast<int>((static_cast<std::int64_t>(bin) * width) / bins);
            const auto scale = static_cast<float>(trackHeight / 2);
            const auto y1 = base - static_cast<int>(high * scale);
            const auto y2 = base - static_cast<int>(low * scale);
            out << "M" << x << ' ' << y1 << "L" << x << ' ' << y2;
        }
        out << "\" fill=\"none\" stroke=\"#6d746b\" stroke-width=\"1\" opacity=\".72\"/>";
    }
    const auto drawBoundaries = [&out, frames](const auto_slicing::Plan& plan, const char* color, int offset)
    {
        for (std::size_t i = 1; i + 1 < plan.boundaries.size(); ++i)
        {
            const auto x = static_cast<int>(static_cast<double>(plan.boundaries[i].frame)
                                             / static_cast<double>(frames) * width);
            out << "<line x1=\"" << x << "\" y1=\"" << 35 + offset << "\" x2=\"" << x
                << "\" y2=\"405\" stroke=\"" << color
                << "\" stroke-width=\"1.2\" opacity=\".8\"><title>"
                << plan.boundaries[i].frame << " frames " << originName(plan.boundaries[i].origin)
                << "</title></line>";
        }
    };
    drawBoundaries(transient, "#bd5036", 0);
    drawBoundaries(hybrid, "#277b9a", 3);
    out << "</svg>";
}

bool writeWav(const fs::path& path, const juce::AudioBuffer<float>& audio,
              double sampleRate, const auto_slicing::Plan& plan)
{
    const auto gapFrames = static_cast<int>(std::max(1.0, sampleRate * 0.25));
    const auto outFrames64 = static_cast<std::int64_t>(audio.getNumSamples())
        + static_cast<std::int64_t>(gapFrames)
            * static_cast<std::int64_t>(plan.sliceCount() > 0 ? plan.sliceCount() - 1 : 0);
    if (outFrames64 <= 0 || outFrames64 > std::numeric_limits<int>::max())
        return false;
    juce::AudioBuffer<float> rendered(audio.getNumChannels(), static_cast<int>(outFrames64));
    rendered.clear();
    int writeAt = 0;
    for (std::size_t i = 0; i < plan.sliceCount(); ++i)
    {
        const auto slice = plan.sliceAt(i);
        if (!slice) return false;
        const auto start = static_cast<int>(slice->start.frame);
        const auto count = static_cast<int>(slice->end.frame - slice->start.frame);
        rendered.addFrom(0, writeAt, audio, 0, start, count);
        if (audio.getNumChannels() > 1)
            rendered.addFrom(1, writeAt, audio, 1, start, count);
        writeAt += count;
        if (i + 1 < plan.sliceCount())
            writeAt += gapFrames;
    }
    juce::WavAudioFormat format;
    const auto pathText = path.string();
    const juce::File outputFile(juce::String::fromUTF8(pathText.c_str()));
    if (outputFile.existsAsFile() && !outputFile.deleteFile())
        return false;
    auto fileStream = std::make_unique<juce::FileOutputStream>(outputFile);
    if (!fileStream || !fileStream->openedOk())
        return false;
    std::unique_ptr<juce::OutputStream> stream = std::move(fileStream);
    const auto options = juce::AudioFormatWriterOptions().withSampleRate(sampleRate)
        .withNumChannels(audio.getNumChannels()).withBitsPerSample(24);
    auto writer = format.createWriterFor(stream, options);
    return writer && writer->writeFromAudioSampleBuffer(rendered, 0, rendered.getNumSamples());
}

StrategyMetrics processRow(const ManifestRow& row, const fs::path& root,
                           const fs::path& outputRoot, const std::string& manifestFingerprint,
                           Record& record, bool inspectNative)
{
    record.row = row;
    fs::path audioPath(row.path);
    if (!audioPath.is_absolute())
        audioPath = root / audioPath;
    audioPath = fs::weakly_canonical(audioPath);
    record.path = audioPath.string();
    if (!fs::is_regular_file(audioPath))
        throw std::runtime_error("Audio file does not exist: " + record.path);

    const juce::File sourceFile(juce::String::fromUTF8(record.path.c_str()));
    record.hash = contentFingerprint(sourceFile);
    AudioImporter importer;
    auto imported = importer.load(sourceFile);
    if (!imported.succeeded())
        throw std::runtime_error(imported.error.toStdString());

    auto& sample = *imported.sample;
    const auto& metadata = sample.metadata();
    record.sampleRate = metadata.sampleRate;
    record.frames = metadata.sampleCount;
    record.channels = metadata.channelCount;
    record.sourceBits = imported.sourceBitsPerSample;
    record.decoder = imported.decoderFormatName.toStdString();

    const auto hashStart = record.hash.find(':') + 1;
    const auto sampleId = hashWord(record.hash, hashStart);
    const auto revision = hashWord(record.hash, hashStart + 16);
    constexpr std::uint64_t generation = 1;
    AnalysisResult analysis;
    analysis.identity = { sampleId, generation };
    analysis.status = AnalysisStatus::completed;
    AnalysisCancellationToken cancellation;
    const auto bpmOutput = BPMAnalyzer().analyze(sample, cancellation);
    const auto transientOutput = TransientAnalyzer().analyze(sample, cancellation);
    if (!bpmOutput.payload || !transientOutput.payload)
        throw std::runtime_error("Analysis failed: "
            + (bpmOutput.error.isNotEmpty() ? bpmOutput.error : transientOutput.error).toStdString());
    if (const auto* bpm = std::get_if<BpmAnalysis>(&*bpmOutput.payload))
    {
        analysis.bpm = *bpm;
        record.bpm = bpm->value;
        record.bpmConfidence = bpm->confidence;
        switch (bpm->detectionStatus)
        {
            case BpmDetectionStatus::detected: record.bpmStatus = "detected"; break;
            case BpmDetectionStatus::lowConfidence: record.bpmStatus = "lowConfidence"; break;
            case BpmDetectionStatus::insufficientData: record.bpmStatus = "insufficientData"; break;
            case BpmDetectionStatus::noRhythmicContent: record.bpmStatus = "noRhythmicContent"; break;
        }
    }
    const auto* transients = std::get_if<TransientAnalysis>(&*transientOutput.payload);
    if (transients == nullptr)
        throw std::runtime_error("Transient analyzer returned a non-transient result.");
    analysis.transients = *transients;
    record.transients = transients->positions.size();
    if (!analysis.isValid())
        throw std::runtime_error("Analyzer output did not pass AnalysisResult validation.");

    const auto totalFrames = static_cast<auto_slicing::Frame>(metadata.sampleCount);
    const auto source = auto_slicing::Source { sampleId, revision, generation, totalFrames, metadata.sampleRate };
    const auto gridResult = auto_slicing::beat_grid::Estimator::estimate({
        sampleId, revision, generation, totalFrames, metadata.sampleRate, &analysis });
    record.phaseConfidence = gridResult.grid.phaseConfidence;
    record.gridReliability = reliabilityName(gridResult.grid.reliability);
    record.gridReason = reasonName(gridResult.grid.reason);
    const auto transientResult = auto_slicing::makePlan(source, analysis);
    const auto hybridResult = auto_slicing::makeHybridPlan(source, analysis, &gridResult.grid);
    if (!transientResult.plan || !hybridResult.plan)
        throw std::runtime_error("Planner failed to produce a result.");
    record.transientPlan = *transientResult.plan;
    record.hybridPlan = *hybridResult.plan;
    record.hasPlans = true;
    const auto minimumFrames = std::max(record.transientPlan.config.engineMinimumFrames,
        static_cast<auto_slicing::Frame>(std::ceil(metadata.sampleRate
            * record.transientPlan.config.minimumSliceSeconds)));
    record.transientMetrics = metricsFor(record.transientPlan, metadata.sampleRate,
        minimumFrames);
    record.hybridMetrics = metricsFor(record.hybridPlan, metadata.sampleRate,
        minimumFrames);

    const auto fileOutput = outputRoot / row.id;
    fs::create_directories(fileOutput);
    std::ostringstream json;
    json << "{\"runnerVersion\":1,\"configVersion\":1,\"manifestFingerprint\":"
         << jsonString(manifestFingerprint) << ",\"algorithmVersion\":" << auto_slicing::Plan::currentAlgorithmVersion
         << ",\"sample\":{\"id\":" << sampleId << ",\"revision\":" << revision
         << ",\"generation\":" << generation << ",\"contentHashAlgorithm\":\"dual64-mix-v1\",\"contentHash\":" << jsonString(record.hash)
         << ",\"path\":" << jsonString(record.path) << ",\"category\":" << jsonString(row.category)
         << ",\"subcategory\":" << jsonString(row.subcategory) << ",\"source\":" << jsonString(row.source)
         << ",\"format\":" << jsonString(row.format) << ",\"reviewStatus\":" << jsonString(row.reviewStatus)
         << ",\"notes\":" << jsonString(row.notes) << ",\"decoder\":" << jsonString(record.decoder)
         << ",\"sourceBitsPerSample\":" << record.sourceBits << ",\"decodedPcm\":\"float32 per-channel buffers\""
         << ",\"sampleRateHz\":" << jsonNumber(record.sampleRate) << ",\"channels\":" << record.channels
         << ",\"frames\":" << record.frames << ",\"durationSeconds\":"
         << jsonNumber(static_cast<double>(record.frames) / record.sampleRate) << "},\"analysis\":{\"status\":\"completed\""
         << ",\"transientCount\":" << record.transients << ",\"bpm\":" << jsonOptional(record.bpm)
         << ",\"bpmStatus\":" << jsonString(record.bpmStatus) << ",\"bpmConfidence\":" << jsonNumber(record.bpmConfidence)
         << ",\"bpmAlternatives\":[";
    if (analysis.bpm)
    {
        for (std::size_t i = 0; i < analysis.bpm->alternatives.size(); ++i)
        {
            if (i) json << ',';
            const auto& candidate = analysis.bpm->alternatives[i];
            json << "{\"bpm\":" << jsonNumber(candidate.value) << ",\"confidence\":"
                 << jsonNumber(candidate.confidence) << ",\"score\":" << jsonNumber(candidate.score) << '}';
        }
    }
    json << "],\"transients\":[";
    for (std::size_t i = 0; i < analysis.transients->positions.size(); ++i)
    {
        if (i) json << ',';
        const auto& transient = analysis.transients->positions[i];
        json << "{\"frame\":" << transient.samplePosition << ",\"timeSeconds\":"
             << jsonNumber(transient.timeSeconds) << ",\"strength\":" << jsonNumber(transient.strength)
             << ",\"confidence\":" << (transient.confidence ? jsonNumber(*transient.confidence) : "null")
             << ",\"spectralFlux\":" << jsonNumber(transient.spectralFlux) << '}';
    }
    json << "],\"beatGrid\":{\"reliability\":" << jsonString(record.gridReliability)
         << ",\"reason\":" << jsonString(record.gridReason) << ",\"bpm\":" << jsonOptional(gridResult.grid.bpm)
         << ",\"beatPeriodFrames\":" << jsonOptional(gridResult.grid.beatPeriodFrames)
         << ",\"phaseOffsetFrames\":" << jsonOptional(gridResult.grid.phaseOffsetFrames)
         << ",\"bpmConfidence\":" << jsonNumber(gridResult.grid.bpmConfidence)
         << ",\"phaseConfidence\":" << jsonNumber(gridResult.grid.phaseConfidence) << ",\"tempoCandidates\":[";
    for (std::size_t i = 0; i < gridResult.grid.tempoCandidates.size(); ++i)
    {
        if (i) json << ',';
        const auto& candidate = gridResult.grid.tempoCandidates[i];
        json << "{\"bpm\":" << jsonNumber(candidate.bpm) << ",\"beatPeriodFrames\":"
             << jsonNumber(candidate.beatPeriodFrames) << ",\"bpmConfidence\":"
             << jsonNumber(candidate.bpmConfidence) << ",\"phaseOffsetFrames\":"
             << jsonOptional(candidate.phaseOffsetFrames) << ",\"phaseConfidence\":"
             << jsonNumber(candidate.phaseConfidence) << ",\"isAlternative\":"
             << (candidate.isAlternative ? "true" : "false") << '}';
    }
    json << "]}},\"plans\":{\"transient\":"
         << planJson(record.transientPlan) << ",\"hybrid\":" << planJson(record.hybridPlan) << "}}";
    if (inspectNative)
    {
        const auto native = auto_slicing::conservative::makeNativePlan(source, sample, analysis, {}, true);
        if (!native.baseline.plan || *native.baseline.plan != record.transientPlan || !native.selection.chosen)
            throw std::runtime_error("C.21 failed to reproduce the native baseline or return a validated plan.");
        std::ofstream out(fileOutput / "native-conservative.json");
        out << std::setprecision(17) << std::boolalpha
            << "{\"weakTransientPlan\":" << native.selection.weakTransientPlan
            << ",\"reason\":" << jsonString(std::string(native.selection.reason))
            << ",\"B\":" << (native.selection.alternative ? planJson(*native.selection.alternative) : "null")
            << ",\"C\":" << planJson(*native.selection.chosen)
            << ",\"evidence\":[";
        for (std::size_t n = 0; n < native.evidence.size(); ++n)
        {
            const auto& e = native.evidence[n];
            out << (n ? "," : "") << '[' << e.frame << ',' << static_cast<int>(e.kind)
                << ',' << e.score << ',' << e.confidence << ',' << e.threshold << ']';
        }
        out << "],\"fusion\":[";
        for (std::size_t n = 0; n < native.selection.candidates.size(); ++n)
        {
            const auto& c = native.selection.candidates[n];
            out << (n ? "," : "") << '[' << c.frame << ',' << c.support << ','
                << static_cast<int>(c.disposition) << ']';
        }
        out << "]}\n";
        if (!out)
            throw std::runtime_error("Could not write C.21 diagnostics.");
        std::ofstream nativeQuality(fileOutput / "slice-quality-conservative.json");
        nativeQuality << "{\"sampleId\":" << jsonString(row.id) << ",\"pcmFingerprint\":" << jsonString(record.hash)
                      << ",\"plans\":{";
        bool hasNativePlan = false;
        if (native.selection.alternative)
        {
            nativeQuality << "\"conservativeAlternative\":"
                          << qualityJson(*native.selection.alternative, sample.audio(), metadata.sampleRate,
                                         row.id, record.hash);
            hasNativePlan = true;
        }
        if (native.selection.chosen)
        {
            nativeQuality << (hasNativePlan ? "," : "") << "\"conditionalSelection\":"
                          << qualityJson(*native.selection.chosen, sample.audio(), metadata.sampleRate,
                                         row.id, record.hash);
        }
        nativeQuality << "}}\n";
        if (!nativeQuality)
            throw std::runtime_error("Could not write per-sample Conservative quality diagnostics.");
    }
    const auto jsonContents = json.str();
    const auto parsedJson = juce::JSON::parse(juce::String::fromUTF8(jsonContents.c_str()));
    if (!parsedJson.isObject())
        throw std::runtime_error("Runner generated invalid JSON for this sample.");
    std::ofstream jsonFile(fileOutput / "result.json");
    jsonFile << jsonContents;
    if (!jsonFile)
        throw std::runtime_error("Could not write the per-file JSON report.");

    std::ofstream qualityFile(fileOutput / "slice-quality.json");
    qualityFile << "{\"sampleId\":" << jsonString(row.id) << ",\"pcmFingerprint\":" << jsonString(record.hash)
                << ",\"plans\":{" << "\"transient\":"
                << qualityJson(record.transientPlan, sample.audio(), metadata.sampleRate, row.id, record.hash)
                << ",\"hybrid\":"
                << qualityJson(record.hybridPlan, sample.audio(), metadata.sampleRate, row.id, record.hash) << "}}\n";
    if (!qualityFile)
        throw std::runtime_error("Could not write per-sample Slice Quality Diagnostics JSON.");

    writeWaveformSvg(fileOutput / "boundaries.svg", sample.audio(), record.transientPlan, record.hybridPlan);
    auto sourcePlan = record.transientPlan;
    sourcePlan.boundaries = { { 0, auto_slicing::BoundaryOrigin::sourceEdge },
                              { totalFrames, auto_slicing::BoundaryOrigin::sourceEdge } };
    if (!writeWav(fileOutput / "source_decoded.wav", sample.audio(), metadata.sampleRate, sourcePlan))
        throw std::runtime_error("Could not write local source audition WAV export.");
    const auto transientWav = fileOutput / "transient_audition.wav";
    const auto hybridWav = fileOutput / "hybrid_audition.wav";
    if (!writeWav(transientWav, sample.audio(), metadata.sampleRate, record.transientPlan)
        || !writeWav(hybridWav, sample.audio(), metadata.sampleRate, record.hybridPlan))
        throw std::runtime_error("Could not write local audition WAV exports.");
    return record.transientMetrics;
}

void writeCsv(const fs::path& outputPath, const std::vector<Record>& records)
{
    std::ofstream out(outputPath);
    out << "local_id,category,review_status,path,content_hash,format,decoder,source_bits,pcm_format,sample_rate_hz,channels,frames,duration_seconds,strategy,status,slices,min_slice_seconds,median_slice_seconds,mean_slice_seconds,max_slice_seconds,transient_boundaries,grid_assisted_boundaries,short_slices,fallback,grid_reliability,grid_reason,bpm,bpm_confidence,phase_confidence,transients,error\n";
    for (const auto& record : records)
    {
        const auto emit = [&out, &record](const char* strategy, const StrategyMetrics& m)
        {
            out << csvEscape(record.row.id) << ',' << csvEscape(record.row.category) << ','
                << csvEscape(record.row.reviewStatus) << ',' << csvEscape(record.path) << ','
                << csvEscape(record.hash) << ',' << csvEscape(record.row.format) << ','
                << csvEscape(record.decoder) << ',' << record.sourceBits << ",float32,";
            out << record.sampleRate << ',' << record.channels << ',' << record.frames << ','
                << (record.sampleRate > 0.0 ? static_cast<double>(record.frames) / record.sampleRate : 0.0) << ','
                << strategy << ',' << (!record.hasPlans ? "error" : (m.valid ? "ok" : "invalid")) << ',' << m.slices << ','
                << m.minSeconds << ',' << m.medianSeconds << ',' << m.meanSeconds << ',' << m.maxSeconds << ','
                << m.transientBoundaries << ',' << m.gridBoundaries << ',' << m.shortSlices << ','
                << csvEscape(m.fallback) << ',' << csvEscape(record.gridReliability) << ','
                << csvEscape(record.gridReason) << ',' << (record.bpm ? jsonNumber(*record.bpm) : "") << ','
                << record.bpmConfidence << ',' << record.phaseConfidence << ',' << record.transients << ','
                << csvEscape(record.error) << '\n';
        };
        if (!record.hasPlans)
        {
            emit("transient", {});
            emit("hybrid", {});
        }
        else
        {
            emit("transient", record.transientMetrics);
            emit("hybrid", record.hybridMetrics);
        }
    }
}

void writeCategorySummary(const fs::path& path, const std::vector<Record>& records)
{
    struct Aggregate { std::size_t files = 0, valid = 0, fallbacks = 0; double slices = 0.0; };
    std::map<std::pair<std::string, std::string>, Aggregate> groups;
    for (const auto& record : records)
    {
        if (!record.hasPlans) continue;
        for (const auto& pair : { std::pair { std::string("transient"), record.transientMetrics },
                                  std::pair { std::string("hybrid"), record.hybridMetrics } })
        {
            auto& aggregate = groups[{ record.row.category, pair.first }];
            ++aggregate.files;
            aggregate.valid += pair.second.valid ? 1u : 0u;
            aggregate.fallbacks += pair.second.fallback != "none" ? 1u : 0u;
            aggregate.slices += static_cast<double>(pair.second.slices);
        }
    }
    std::ofstream out(path);
    out << "category,strategy,files,valid_plans,fallback_plans,mean_slice_count\n";
    for (const auto& [key, value] : groups)
        out << csvEscape(key.first) << ',' << key.second << ',' << value.files << ',' << value.valid
            << ',' << value.fallbacks << ',' << (value.files ? value.slices / static_cast<double>(value.files) : 0.0) << '\n';
}

std::string safeName(const std::string& input);

void writeHumanReviewCatalog(const fs::path& output, const std::vector<Record>& records)
{
    std::ofstream listen(output / "listen_catalog.csv");
    listen << "local_id,category,review_status,source_file,decoded_source_preview,transient_audition,hybrid_audition,boundary_plot\n";
    std::ofstream review(output / "human_review.csv");
    review << "local_id,category,review_status,transient_rating_1_to_5,hybrid_rating_1_to_5,comments,reviewer\n";
    for (const auto& record : records)
    {
        const auto dir = output / safeName(record.row.id);
        const auto rel = [&output](const fs::path& path)
        {
            return fs::relative(path, output).generic_string();
        };
        listen << csvEscape(record.row.id) << ',' << csvEscape(record.row.category) << ','
               << csvEscape(record.row.reviewStatus) << ',' << csvEscape(record.path) << ',';
        if (record.hasPlans)
            listen << csvEscape(rel(dir / "source_decoded.wav")) << ','
                   << csvEscape(rel(dir / "transient_audition.wav")) << ','
                   << csvEscape(rel(dir / "hybrid_audition.wav")) << ','
                   << csvEscape(rel(dir / "boundaries.svg"));
        else
            listen << ",,,";
        listen << '\n';
        review << csvEscape(record.row.id) << ',' << csvEscape(record.row.category) << ','
               << csvEscape(record.row.reviewStatus) << ",,,,\n";
    }
}

std::string safeName(const std::string& input)
{
    std::string result;
    for (char raw : input)
    {
        const auto ch = static_cast<unsigned char>(raw);
        result += (std::isalnum(ch) || ch == '-' || ch == '_') ? static_cast<char>(ch) : '_';
    }
    return result.empty() ? "sample" : result;
}

} // namespace

int main(int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI juceInitialiser;
    try
    {
        bool inspectNative = false;
        fs::path manifest;
        fs::path root = fs::current_path();
        fs::path output = "tests/fixtures/auto_slicing/results/run";
        for (int i = 1; i < argc; ++i)
        {
            const std::string arg = argv[i];
            if (arg == "--help")
            {
                std::cout << "Usage: AutoSlicingValidationRunner --manifest PATH [--root DIR] [--output DIR] [--c21-native]\n";
                return 0;
            }
            if (arg == "--manifest" && i + 1 < argc) manifest = argv[++i];
            else if (arg == "--c21-native") inspectNative = true;
            else if (arg == "--root" && i + 1 < argc) root = argv[++i];
            else if (arg == "--output" && i + 1 < argc) output = argv[++i];
            else throw std::runtime_error("Unknown or incomplete argument: " + arg);
        }
        if (manifest.empty())
            throw std::runtime_error("--manifest is required. Use --help for usage.");
        if (!manifest.is_absolute()) manifest = fs::current_path() / manifest;
        if (!root.is_absolute()) root = fs::current_path() / root;
        if (!output.is_absolute()) output = fs::current_path() / output;
        if (inspectNative && fs::exists(output) && !fs::is_empty(output))
            throw std::runtime_error("C.21 requires a fresh output directory.");
        fs::create_directories(output);

        const auto rows = readManifest(manifest);
        if (rows.empty())
            throw std::runtime_error("Manifest contains no sample rows.");
        const auto manifestText = manifest.string();
        const auto manifestFingerprint = contentFingerprint(
            juce::File(juce::String::fromUTF8(manifestText.c_str())));
        std::vector<Record> records;
        records.reserve(rows.size());
        std::size_t failures = 0;
        for (const auto& row : rows)
        {
            Record record;
            try
            {
                processRow(row, root, output, manifestFingerprint, record, inspectNative);
                std::cout << "OK " << row.id << " [" << row.category << "]: "
                          << record.decoder << ", " << record.frames << " frames, transient="
                          << record.transientMetrics.slices << " slices, hybrid="
                          << record.hybridMetrics.slices << " slices\n";
            }
            catch (const std::exception& exception)
            {
                ++failures;
                record.error = exception.what();
                std::cerr << "ERROR " << row.id << ": " << record.error << '\n';
                const auto dir = output / safeName(row.id);
                fs::create_directories(dir);
                std::ofstream error(dir / "error.json");
                error << "{\"localId\":" << jsonString(row.id) << ",\"path\":"
                      << jsonString(row.path) << ",\"category\":" << jsonString(row.category)
                      << ",\"reviewStatus\":" << jsonString(row.reviewStatus)
                      << ",\"manifestFingerprint\":" << jsonString(manifestFingerprint)
                      << ",\"error\":" << jsonString(record.error) << '}';
            }
            records.push_back(std::move(record));
        }
        writeCsv(output / "metrics.csv", records);
        writeCategorySummary(output / "category_summary.csv", records);
        writeHumanReviewCatalog(output, records);
        std::ofstream summary(output / "summary.json");
        summary << "{\"runnerVersion\":1,\"configVersion\":1,\"manifest\":" << jsonString(manifest.string())
                << ",\"manifestFingerprint\":" << jsonString(manifestFingerprint)
                << ",\"records\":" << records.size() << ",\"successful\":"
                << (records.size() - failures) << ",\"failed\":" << failures
                << ",\"humanListeningCompleted\":false,\"musicalQualityClaimed\":false}\n";
        return failures == 0 ? 0 : 2;
    }
    catch (const std::exception& exception)
    {
        std::cerr << "Runner error: " << exception.what() << '\n';
        return 1;
    }
}
