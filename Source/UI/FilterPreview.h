#pragma once

#include "SamplerLookAndFeel.h"
#include "../DSP/SamplerParameters.h"

#include <juce_gui_basics/juce_gui_basics.h>
#include <algorithm>
#include <cmath>

namespace chroma
{

/**
 * Live 2nd-order SVF frequency-response curve preview (20 Hz .. 20 kHz, log X-axis).
 */
class FilterPreview : public juce::Component
{
public:
    void setParameters(FilterMode newMode, float newCutoffHz, float newResonanceQ)
    {
        if (newMode != mode
            || std::abs(newCutoffHz - cutoffHz) > 0.5f
            || std::abs(newResonanceQ - resonanceQ) > 0.005f)
        {
            mode = newMode;
            cutoffHz = std::clamp(newCutoffHz, 20.0f, 20000.0f);
            resonanceQ = std::clamp(newResonanceQ, 0.5f, 10.0f);
            repaint();
        }
    }

    void setAccentColour(juce::Colour newAccent)
    {
        if (accentColour != newAccent)
        {
            accentColour = newAccent;
            repaint();
        }
    }

    void paint(juce::Graphics& g) override
    {
        const auto bounds = getLocalBounds().toFloat();
        g.setColour(Theme::background);
        g.fillRoundedRectangle(bounds, 6.0f);
        g.setColour(Theme::panelBorder);
        g.drawRoundedRectangle(bounds.reduced(0.5f), 6.0f, 1.0f);

        const auto area = bounds.reduced(8.0f, 6.0f);
        if (area.getWidth() <= 4.0f || area.getHeight() <= 4.0f)
            return;

        // 0 dB reference horizontal line (placed at 38% from top to leave headroom for resonance peak)
        const float yZeroDb = area.getY() + area.getHeight() * 0.38f;
        g.setColour(Theme::panelBorder.withAlpha(0.55f));
        g.drawHorizontalLine(static_cast<int>(yZeroDb), area.getX(), area.getRight());

        if (mode == FilterMode::Off)
        {
            const float dashes[] = { 4.0f, 3.0f };
            g.setColour(Theme::textSecondary.withAlpha(0.6f));
            g.drawDashedLine({ { area.getX(), yZeroDb }, { area.getRight(), yZeroDb } }, dashes, 2, 1.5f);
            g.setFont(juce::Font(juce::FontOptions(10.0f, juce::Font::bold)));
            g.drawText("BYPASSED", area, juce::Justification::centred, false);
            return;
        }

        constexpr float minHz = 20.0f;
        constexpr float maxHz = 20000.0f;
        const float logMin = std::log10(minHz);
        const float logSpan = std::log10(maxHz) - logMin;

        auto dbToY = [&](float db) -> float
        {
            // Map +18 dB -> top, 0 dB -> yZeroDb, -30 dB -> bottom
            const float clampedDb = std::clamp(db, -30.0f, 18.0f);
            if (clampedDb >= 0.0f)
                return yZeroDb - (clampedDb / 18.0f) * (yZeroDb - area.getY());
            return yZeroDb + (-clampedDb / 30.0f) * (area.getBottom() - yZeroDb);
        };

        constexpr int kSteps = 64;
        juce::Path curvePath;
        juce::Path fillPath;

        for (int i = 0; i <= kSteps; ++i)
        {
            const float normX = static_cast<float>(i) / static_cast<float>(kSteps);
            const float freq = std::pow(10.0f, logMin + normX * logSpan);
            const float r = freq / cutoffHz;
            const float r2 = r * r;

            // 2nd-order SVF transfer magnitude:
            // LP: 1 / sqrt((1 - r^2)^2 + (r / Q)^2)
            // HP: r^2 / sqrt((1 - r^2)^2 + (r / Q)^2)
            const float denom = std::sqrt((1.0f - r2) * (1.0f - r2) + (r / resonanceQ) * (r / resonanceQ));
            const float mag = (mode == FilterMode::HighPass) ? (r2 / std::max(1e-5f, denom))
                                                             : (1.0f / std::max(1e-5f, denom));
            const float db = 20.0f * std::log10(std::max(1e-4f, mag));

            const float px = area.getX() + normX * area.getWidth();
            const float py = dbToY(db);

            if (i == 0)
            {
                curvePath.startNewSubPath(px, py);
                fillPath.startNewSubPath(px, area.getBottom());
                fillPath.lineTo(px, py);
            }
            else
            {
                curvePath.lineTo(px, py);
                fillPath.lineTo(px, py);
            }
        }

        fillPath.lineTo(area.getRight(), area.getBottom());
        fillPath.closeSubPath();

        juce::ColourGradient grad(accentColour.withAlpha(0.28f), 0.0f, area.getY(),
                                  accentColour.withAlpha(0.03f), 0.0f, area.getBottom(), false);
        g.setGradientFill(grad);
        g.fillPath(fillPath);

        g.setColour(accentColour);
        g.strokePath(curvePath, juce::PathStrokeType(2.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

        // Vertical cutoff marker dot
        const float cutNormX = std::clamp((std::log10(cutoffHz) - logMin) / logSpan, 0.0f, 1.0f);
        const float cutX = area.getX() + cutNormX * area.getWidth();
        const float cutDb = 20.0f * std::log10(resonanceQ);
        const float cutY = dbToY(cutDb);

        g.setColour(accentColour.withAlpha(0.35f));
        g.drawVerticalLine(static_cast<int>(cutX), area.getY(), area.getBottom());
        g.setColour(Theme::textPrimary);
        g.fillEllipse(cutX - 2.6f, cutY - 2.6f, 5.2f, 5.2f);
    }

private:
    FilterMode mode = FilterMode::LowPass;
    float cutoffHz = 20000.0f;
    float resonanceQ = 0.71f;
    juce::Colour accentColour = Theme::accentRose;
};

} // namespace chroma
