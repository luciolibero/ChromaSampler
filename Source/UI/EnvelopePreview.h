#pragma once

#include "SamplerLookAndFeel.h"

#include <juce_gui_basics/juce_gui_basics.h>
#include <algorithm>
#include <cmath>

namespace chroma
{

/**
 * Live ADSR envelope visualizer synced to the Attack, Decay, Sustain, Release parameters.
 */
class EnvelopePreview : public juce::Component
{
public:
    void setParameters(float a, float d, float s, float r)
    {
        if (std::abs(a - attack) > 0.0002f || std::abs(d - decay) > 0.0002f
            || std::abs(s - sustain) > 0.0005f || std::abs(r - release) > 0.0002f)
        {
            attack = a;
            decay = d;
            sustain = std::clamp(s, 0.0f, 1.0f);
            release = r;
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

        // Map times perceptually (sqrt) so both 5ms and 5s look clear
        const float normA = std::sqrt(std::clamp(attack / 5.0f, 0.0002f, 1.0f));
        const float normD = std::sqrt(std::clamp(decay / 5.0f, 0.0002f, 1.0f));
        const float normR = std::sqrt(std::clamp(release / 10.0f, 0.0002f, 1.0f));

        const float wA = area.getWidth() * (0.04f + 0.25f * normA);
        const float wD = area.getWidth() * (0.04f + 0.25f * normD);
        const float wR = area.getWidth() * (0.05f + 0.25f * normR);
        const float wS = std::max(area.getWidth() * 0.14f, area.getWidth() - (wA + wD + wR));

        const float totalW = wA + wD + wS + wR;
        const float scaleX = area.getWidth() / totalW;

        const float x0 = area.getX();
        const float xA = x0 + wA * scaleX;
        const float xD = xA + wD * scaleX;
        const float xS = xD + wS * scaleX;
        const float xR = area.getRight();

        const float yBottom = area.getBottom();
        const float yTop = area.getY();
        const float ySustain = yBottom - sustain * area.getHeight();

        // Subtle vertical phase dividers
        g.setColour(Theme::panelBorder.withAlpha(0.5f));
        g.drawVerticalLine(static_cast<int>(xA), yTop, yBottom);
        g.drawVerticalLine(static_cast<int>(xD), yTop, yBottom);
        g.drawVerticalLine(static_cast<int>(xS), yTop, yBottom);

        // Filled curve area
        juce::Path fillPath;
        fillPath.startNewSubPath(x0, yBottom);
        fillPath.lineTo(xA, yTop);
        fillPath.lineTo(xD, ySustain);
        fillPath.lineTo(xS, ySustain);
        fillPath.lineTo(xR, yBottom);
        fillPath.closeSubPath();

        juce::ColourGradient grad(Theme::accentEmerald.withAlpha(0.28f), 0.0f, yTop,
                                  Theme::accentEmerald.withAlpha(0.03f), 0.0f, yBottom, false);
        g.setGradientFill(grad);
        g.fillPath(fillPath);

        // Stroke envelope line
        juce::Path strokePath;
        strokePath.startNewSubPath(x0, yBottom);
        strokePath.lineTo(xA, yTop);
        strokePath.lineTo(xD, ySustain);
        strokePath.lineTo(xS, ySustain);
        strokePath.lineTo(xR, yBottom);

        g.setColour(Theme::accentEmerald);
        g.strokePath(strokePath, juce::PathStrokeType(2.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

        // Keyframe dots
        auto drawDot = [&](float px, float py)
        {
            g.setColour(Theme::textPrimary);
            g.fillEllipse(px - 2.5f, py - 2.5f, 5.0f, 5.0f);
        };
        drawDot(xA, yTop);
        drawDot(xD, ySustain);
        drawDot(xS, ySustain);
    }

private:
    float attack = 0.005f;
    float decay = 0.2f;
    float sustain = 0.85f;
    float release = 0.15f;
};

} // namespace chroma
