#pragma once

#include "SamplerLookAndFeel.h"
#include "../DSP/SamplerParameters.h"

#include <juce_gui_basics/juce_gui_basics.h>
#include <algorithm>
#include <cmath>

namespace chroma
{

/**
 * Live velocity response transfer curve visualizer.
 * Plots MIDI input velocity (X) vs resulting amplitude gain (Y),
 * and flashes the latest triggered MIDI velocity hit on the curve.
 */
class VelocityCurveDisplay : public juce::Component
{
public:
    void setParameters(float sens, float crv)
    {
        if (std::abs(sens - sensitivity) > 0.001f || std::abs(crv - curve) > 0.001f)
        {
            sensitivity = std::clamp(sens, 0.0f, 1.0f);
            curve = std::clamp(crv, -1.0f, 1.0f);
            repaint();
        }
    }

    void triggerVelocityHit(float normVelocity)
    {
        lastHitVelocity = std::clamp(normVelocity, 0.0f, 1.0f);
        hitAlpha = 1.0f;
        repaint();
    }

    void decayHitAnimation()
    {
        if (hitAlpha > 0.01f)
        {
            hitAlpha *= 0.88f;
            if (hitAlpha <= 0.01f)
                hitAlpha = 0.0f;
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

        const auto area = bounds.reduced(10.0f, 8.0f);
        if (area.getWidth() <= 4.0f || area.getHeight() <= 4.0f)
            return;

        // Reference linear diagonal (dashed)
        g.setColour(Theme::panelBorder.brighter(0.2f));
        const float dashes[] = { 3.0f, 3.0f };
        g.drawDashedLine({ area.getBottomLeft(), area.getTopRight() }, dashes, 2, 1.0f);

        // Compute transfer curve path
        constexpr int kSteps = 48;
        juce::Path curvePath;
        juce::Path fillPath;

        for (int i = 0; i <= kSteps; ++i)
        {
            const float v = static_cast<float>(i) / static_cast<float>(kSteps);
            const float gain = computeVelocityGain(v, sensitivity, curve);

            const float px = area.getX() + v * area.getWidth();
            const float py = area.getBottom() - gain * area.getHeight();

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

        juce::ColourGradient grad(Theme::accentViolet.withAlpha(0.28f), 0.0f, area.getY(),
                                  Theme::accentViolet.withAlpha(0.03f), 0.0f, area.getBottom(), false);
        g.setGradientFill(grad);
        g.fillPath(fillPath);

        g.setColour(Theme::accentViolet);
        g.strokePath(curvePath, juce::PathStrokeType(2.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

        // Axis corner labels
        g.setColour(Theme::textSecondary.withAlpha(0.75f));
        g.setFont(juce::Font(juce::FontOptions(9.5f)));
        g.drawText("VEL", area.withTrimmedTop(area.getHeight() - 12.0f), juce::Justification::bottomRight, false);
        g.drawText("GAIN", area.withHeight(12.0f), juce::Justification::topLeft, false);

        // Live MIDI velocity hit indicator
        if (hitAlpha > 0.01f)
        {
            const float gain = computeVelocityGain(lastHitVelocity, sensitivity, curve);
            const float hx = area.getX() + lastHitVelocity * area.getWidth();
            const float hy = area.getBottom() - gain * area.getHeight();

            g.setColour(Theme::accentViolet.withAlpha(hitAlpha * 0.4f));
            g.fillEllipse(hx - 7.0f, hy - 7.0f, 14.0f, 14.0f);

            g.setColour(Theme::textPrimary.withAlpha(std::min(1.0f, hitAlpha * 1.4f)));
            g.fillEllipse(hx - 3.2f, hy - 3.2f, 6.4f, 6.4f);
        }
    }

private:
    float sensitivity = 0.75f;
    float curve = 0.0f;
    float lastHitVelocity = 0.0f;
    float hitAlpha = 0.0f;
};

} // namespace chroma
