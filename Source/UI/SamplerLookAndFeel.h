#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <cmath>

namespace chroma
{

namespace Theme
{
    inline const juce::Colour background    { 0xff111318 };
    inline const juce::Colour panel         { 0xff191d24 };
    inline const juce::Colour panelHeader   { 0xff20252f };
    inline const juce::Colour panelBorder   { 0xff2b313e };
    inline const juce::Colour textPrimary   { 0xffeef2f7 };
    inline const juce::Colour textSecondary { 0xff8b95a7 };
    inline const juce::Colour accentCyan    { 0xff38bdf8 };
    inline const juce::Colour accentAmber   { 0xfff59e0b };
    inline const juce::Colour accentEmerald { 0xff34d399 };
    inline const juce::Colour accentViolet  { 0xffa78bfa };
    inline const juce::Colour accentRose    { 0xfffb7185 };
    inline const juce::Colour accentRed     { 0xfff87171 };
}

class SamplerLookAndFeel : public juce::LookAndFeel_V4
{
public:
    SamplerLookAndFeel()
    {
        setColour(juce::ResizableWindow::backgroundColourId, Theme::background);
        setColour(juce::Label::textColourId, Theme::textPrimary);
        setColour(juce::ComboBox::backgroundColourId, Theme::panelHeader);
        setColour(juce::ComboBox::outlineColourId, Theme::panelBorder);
        setColour(juce::ComboBox::textColourId, Theme::textPrimary);
        setColour(juce::ComboBox::arrowColourId, Theme::textSecondary);
        setColour(juce::PopupMenu::backgroundColourId, Theme::panel);
        setColour(juce::PopupMenu::textColourId, Theme::textPrimary);
        setColour(juce::PopupMenu::highlightedBackgroundColourId, Theme::accentCyan.withAlpha(0.25f));
        setColour(juce::PopupMenu::highlightedTextColourId, Theme::textPrimary);
        setColour(juce::TextButton::buttonColourId, Theme::panelHeader);
        setColour(juce::TextButton::buttonOnColourId, Theme::accentAmber.withAlpha(0.28f));
        setColour(juce::TextButton::textColourOffId, Theme::textPrimary);
        setColour(juce::TextButton::textColourOnId, Theme::accentAmber);
        setColour(juce::Slider::textBoxTextColourId, Theme::textPrimary);
        setColour(juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
        setColour(juce::Slider::textBoxBackgroundColourId, juce::Colours::transparentBlack);
    }

    void drawRotarySlider(juce::Graphics& g,
                          int x, int y, int width, int height,
                          float sliderPosProportional,
                          float rotaryStartAngle,
                          float rotaryEndAngle,
                          juce::Slider& slider) override
    {
        const auto bounds = juce::Rectangle<float>(static_cast<float>(x),
                                                   static_cast<float>(y),
                                                   static_cast<float>(width),
                                                   static_cast<float>(height)).reduced(4.0f);
        const float diameter = std::min(bounds.getWidth(), bounds.getHeight());
        const float radius = diameter * 0.5f;
        const auto centre = bounds.getCentre();

        const float arcThickness = std::max(2.6f, diameter * 0.085f);
        const float arcRadius = radius - arcThickness * 0.5f;
        const float valueAngle = rotaryStartAngle + sliderPosProportional * (rotaryEndAngle - rotaryStartAngle);

        const auto accent = slider.isColourSpecified(juce::Slider::rotarySliderFillColourId)
            ? slider.findColour(juce::Slider::rotarySliderFillColourId)
            : Theme::accentCyan;

        // Background track arc
        juce::Path bgArc;
        bgArc.addCentredArc(centre.x, centre.y, arcRadius, arcRadius, 0.0f,
                            rotaryStartAngle, rotaryEndAngle, true);
        g.setColour(Theme::panelBorder.brighter(0.15f));
        g.strokePath(bgArc, juce::PathStrokeType(arcThickness, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

        // Active value arc
        if (sliderPosProportional > 0.001f)
        {
            juce::Path valArc;
            valArc.addCentredArc(centre.x, centre.y, arcRadius, arcRadius, 0.0f,
                                 rotaryStartAngle, valueAngle, true);
            g.setColour(accent);
            g.strokePath(valArc, juce::PathStrokeType(arcThickness, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }

        // Inner dial body
        const float innerRadius = std::max(4.0f, arcRadius - arcThickness * 1.15f);
        juce::ColourGradient knobGrad(Theme::panelHeader.brighter(0.18f), centre.x, centre.y - innerRadius,
                                      Theme::background.brighter(0.06f), centre.x, centre.y + innerRadius, false);
        g.setGradientFill(knobGrad);
        g.fillEllipse(centre.x - innerRadius, centre.y - innerRadius, innerRadius * 2.0f, innerRadius * 2.0f);

        g.setColour(slider.isMouseOverOrDragging() ? accent.withAlpha(0.75f) : Theme::panelBorder);
        g.drawEllipse(centre.x - innerRadius, centre.y - innerRadius, innerRadius * 2.0f, innerRadius * 2.0f, 1.0f);

        // Pointer tick
        const float pointerLen = innerRadius * 0.62f;
        const float pointerStart = innerRadius * 0.22f;
        const float angle = valueAngle - juce::MathConstants<float>::halfPi;
        const juce::Point<float> p1(centre.x + std::cos(angle) * pointerStart,
                                    centre.y + std::sin(angle) * pointerStart);
        const juce::Point<float> p2(centre.x + std::cos(angle) * (pointerStart + pointerLen),
                                    centre.y + std::sin(angle) * (pointerStart + pointerLen));
        g.setColour(Theme::textPrimary);
        g.drawLine({ p1, p2 }, 2.0f);
    }

    void drawButtonBackground(juce::Graphics& g,
                              juce::Button& button,
                              const juce::Colour& backgroundColour,
                              bool isMouseOverButton,
                              bool isButtonDown) override
    {
        auto bounds = button.getLocalBounds().toFloat().reduced(0.5f);
        const bool toggled = button.getToggleState();
        auto col = backgroundColour;
        if (isButtonDown)
            col = col.brighter(0.18f);
        else if (isMouseOverButton)
            col = col.brighter(0.10f);

        g.setColour(col);
        g.fillRoundedRectangle(bounds, 5.0f);

        const auto borderCol = toggled
            ? button.findColour(juce::TextButton::textColourOnId).withAlpha(0.85f)
            : (isMouseOverButton ? Theme::accentCyan.withAlpha(0.7f) : Theme::panelBorder);
        g.setColour(borderCol);
        g.drawRoundedRectangle(bounds, 5.0f, toggled ? 1.4f : 1.0f);
    }
};

} // namespace chroma
