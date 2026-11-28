#include "SliceParametersPanel.h"

namespace
{
struct DialSpec
{
    SliceField field;
    const char* name;
    double low, high;
    juce::uint32 colour;
    const char* outline;
    const char* engraving;
    float driftX, driftY, rotation;
};

// Compact counterparts of the WebView materials, in a 32 px local coordinate system.
constexpr DialSpec specs[] {
    {SliceField::attack, "Attack", 0, 10, 0xffab95d1,
     "M3 8L12 5L16 1L23 6L30 6L27 16L31 24L21 26L16 31L10 26L3 24L6 16Z", "M0 17H8L12 12L15 22L19 7L22 17H32", -1.6f, -2.0f, 0.02f},
    {SliceField::decay, "Decay", 0, 10, 0xffc6a183,
     "M2 12L12 5L17 6L23 2L30 10L29 24L18 30L7 27L2 21Z", "M1 20L9 8L17 12L9 24ZM14 19L21 8L28 12L21 23Z", 2.8f, -1.5f, 0.0f},
    {SliceField::sustain, "Sustain", 0, 1, 0xffa1bbc3,
     "M2 15Q4 3 13 5Q21 0 27 7Q34 12 29 20Q29 31 19 28Q10 34 5 25Z", "M0 23C9 28 11 2 17 8S18 29 32 10", 0.0f, 0.0f, -0.21f},
    {SliceField::release, "Release", 0, 10, 0xffa291c1,
     "M2 19Q1 9 11 7Q18 0 26 6Q31 10 29 18Q28 26 19 28Q7 34 2 19Z", "M1 24C2 15 23 2 28 10S9 31 5 24S17 12 22 13", 0.0f, 1.3f, -0.14f},
    {SliceField::volume, "Volume", 0, 2, 0xffcd855d,
     "M2 17L6 9L12 8L16 2L20 7L27 5L30 15L26 21L23 29L16 27L10 31L7 25L2 23Z", "M1 27Q8 17 12 19L15 12L19 13L24 7L32 6", 0.5f, -1.9f, 0.04f},
    {SliceField::pan, "Pan", -1, 1, 0xff82b8a7,
     "M1 17C1 8 10 9 14 5S29 3 27 12S34 23 25 27S12 26 8 28S1 22 1 17Z", "M0 13C8 3 12 10 16 17S24 27 27 18S32 11 35 14", 2.4f, 0.4f, 0.14f},
    {SliceField::pitch, "Pitch", -24, 24, 0xffcfabba,
     "M2 12L11 5L19 2L29 10L28 22L18 30L7 26L2 21Z", "M0 22L11 15L16 5L21 21L32 11", 0.0f, -0.4f, 0.16f}
};

juce::String format(SliceField field, double v)
{
    if (field == SliceField::pitch)
        return (v > 0 ? "+" : "") + juce::String(v, 1) + " st";
    if (field == SliceField::pan)
        return std::abs(v) < 0.0001 ? "Center" : juce::String(v < 0 ? "L " : "R ") + juce::String(juce::roundToInt(std::abs(v)*100)) + "%";
    if (field == SliceField::sustain || field == SliceField::volume)
        return juce::String(juce::roundToInt(v*100)) + "%";
    return v < 1 ? juce::String(juce::roundToInt(v*1000)) + " ms" : juce::String(v, 2) + " s";
}
}

SliceParametersPanel::SliceParametersPanel(SliceEngine& m, std::function<SliceId()> s)
    : model(m), selection(std::move(s))
{
    SliceParameters defaults;
    for (size_t i = 0; i < dials.size(); ++i)
    {
        auto& d = dials[i];
        const auto spec = specs[i];
        d.field = spec.field;
        d.accent = juce::Colour(spec.colour);
        d.face = juce::Drawable::parseSVGPath(spec.outline);
        d.engraving = juce::Drawable::parseSVGPath(spec.engraving);
        d.drift = { spec.driftX, spec.driftY };
        d.rotation = spec.rotation;
        d.setName(spec.name);
        d.setSliderStyle(juce::Slider::RotaryHorizontalVerticalDrag);
        d.setTextBoxStyle(juce::Slider::NoTextBox, false, 0, 0);
        d.setRange(spec.low, spec.high);
        if (spec.field == SliceField::attack || spec.field == SliceField::decay
            || spec.field == SliceField::release)
            d.setSkewFactorFromMidPoint(0.45);
        d.setDoubleClickReturnValue(true, sliceField(defaults, spec.field));
        d.textFromValueFunction = [spec](double v) { return format(spec.field, v); };
        d.onDragStart = [this, &d] { d.dragTarget = std::make_pair(sample, selected); };
        d.onDragEnd = [&d] { d.dragTarget.reset(); };
        d.onValueChange = [this, &d]
        {
            if ((!d.dragTarget || *d.dragTarget == std::make_pair(sample, selected))
                && selected != 0 && selected == selection())
                editSliceField(model, sample, selected, d.field, static_cast<float>(d.getValue()));
            revision = 0;
            refresh();
        };
        addChildComponent(d);
    }
}

void SliceParametersPanel::refresh()
{
    const auto id = selection();
    if (id == selected && sample == model.sampleId() && revision == model.revision())
        return;
    const auto* slice = model.find(id);
    selected = slice ? id : 0;
    sample = model.sampleId();
    revision = model.revision();
    for (auto& d : dials)
    {
        d.setVisible(slice != nullptr);
        if (slice)
        {
            auto p = slice->parameters;
            d.setValue(sliceField(p, d.field), juce::dontSendNotification);
            d.observePosition();
        }
    }
    repaint();
}

void SliceParametersPanel::resized()
{
    auto area = getLocalBounds().reduced(8, 4).withTrimmedTop(24);
    const int width = (area.getWidth()-18)/7;
    for (size_t i = 0; i < dials.size(); ++i)
    {
        if (i == 4) area.removeFromLeft(18);
        dials[i].setBounds(area.removeFromLeft(width));
    }
}

void SliceParametersPanel::paint(juce::Graphics& g)
{
    g.setColour(juce::Colour(0xff232630));
    g.fillRoundedRectangle(getLocalBounds().toFloat(), 9);
    g.setColour(juce::Colour(0xffdedce8));
    g.setFont(juce::FontOptions(14.0f, juce::Font::bold));
    if (!selected)
    {
        g.drawText("Select a slice to edit its parameters", getLocalBounds(), juce::Justification::centred);
        return;
    }
    const auto split = dials[4].getX();
    g.drawText("Amplitude envelope", 16, 4, split-20, 22, juce::Justification::centredLeft);
    g.drawText("Slice parameters", split, 4, getWidth()-split, 22, juce::Justification::centredLeft);
    g.setColour(juce::Colour(0xff40434f));
    g.drawVerticalLine(split-9, 10, static_cast<float>(getHeight()-10));
}

void SliceParametersPanel::Dial::observePosition()
{
    const auto next = valueToProportionOfLength(getValue());
    if (juce::approximatelyEqual(next, lastPosition)) return;
    const double now = juce::Time::getMillisecondCounterHiRes();
    if (lastPosition >= 0 && isShowing())
    {
        motion = static_cast<float>(juce::jlimit(-1.0, 1.0, (next - lastPosition) * 400.0
                                                 / juce::jlimit(12.0, 150.0, now - lastChangeMs)));
        if (!isTimerRunning())
        {
            lastTickMs = now;
            startTimerHz(50);
        }
    }
    lastPosition = next;
    lastChangeMs = now;
    repaint();
}

void SliceParametersPanel::Dial::timerCallback()
{
    const double now = juce::Time::getMillisecondCounterHiRes();
    motion *= static_cast<float>(std::exp(-(now - lastTickMs) / 115.0));
    lastTickMs = now;
    if (std::abs(motion) < 0.008f || !isShowing())
    {
        motion = 0;
        stopTimer();
    }
    repaint();
}

void SliceParametersPanel::Dial::paint(juce::Graphics& g)
{
    const auto box = getLocalBounds();
    const auto cx = box.toFloat().getCentreX(), cy = 24.0f;
    constexpr float start = -2.234f, span = -2 * start;
    const float position = static_cast<float>(valueToProportionOfLength(getValue()));
    const float origin = getMinimum() < 0 ? 0.5f : 0.0f;
    const float angle = start + span * position;
    const juce::Colour copper(0xffe6a278);
    for (int i = 0; i <= 16; ++i)
    {
        const float tick = static_cast<float>(i) / 16;
        const float theta = start + span * tick;
        const float radius = i % 4 == 0 ? 17.5f : 19.0f;
        g.setColour(tick >= std::min(origin, position) && tick <= std::max(origin, position)
                        ? copper : juce::Colour(0xff82766f));
        g.drawLine(cx + radius * std::sin(theta), cy - radius * std::cos(theta),
                   cx + 20.5f * std::sin(theta), cy - 20.5f * std::cos(theta), 1.0f);
    }
    {
        juce::Graphics::ScopedSaveState state(g);
        const float lift = isMouseButtonDown() ? 0.6f : isMouseOver() ? -0.6f : 0.0f;
        g.addTransform(juce::AffineTransform::translation(cx - 16, cy - 16 + lift));
        g.setColour(juce::Colours::black.withAlpha(0.52f));
        g.fillPath(face, juce::AffineTransform::translation(0, 2.2f));
        juce::ColourGradient surface(accent.brighter(0.55f), 6, 4, accent.darker(1.35f), 26, 29, false);
        surface.addColour(0.44, accent);
        g.setGradientFill(surface);
        g.fillPath(face);
        g.reduceClipRegion(face);
        const float turn = (position - 0.5f) * 0.12f + motion * rotation;
        for (int i = -1; i <= 1; ++i)
        {
            const auto tilt = juce::AffineTransform::rotation(turn, 16, 16)
                                .translated(drift.x * motion, drift.y * std::abs(motion) + static_cast<float>(i) * 2.5f);
            g.setColour(accent.darker(1.0f));
            g.strokePath(engraving, juce::PathStrokeType(1.4f), tilt);
            g.setColour(accent.brighter(1.2f).withAlpha(0.65f + 0.3f * std::abs(motion)));
            g.strokePath(engraving, juce::PathStrokeType(0.7f), tilt.translated(0, -0.6f));
        }
    }
    const auto px = cx + 17 * std::sin(angle), py = cy - 17 * std::cos(angle);
    g.setColour(juce::Colour(0xff452e27));
    g.drawLine(cx + 13 * std::sin(angle), cy - 13 * std::cos(angle), px, py, 2.5f);
    g.setColour(copper);
    g.fillEllipse(px - 1.6f, py - 1.6f, 3.2f, 3.2f);
    g.setColour(juce::Colour(0xfff1e6d7));
    g.setFont(juce::FontOptions(14.0f));
    g.drawText(getTextFromValue(getValue()), 0, 44, box.getWidth(), 19, juce::Justification::centred);
    g.setColour(juce::Colour(0xffdedce8));
    g.drawText(getName(), 0, 64, box.getWidth(), 19, juce::Justification::centred);
}
