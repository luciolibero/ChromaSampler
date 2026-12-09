#pragma once

#include "SamplerLookAndFeel.h"
#include "../DSP/SampleZone.h"
#include "../DSP/SamplerParameters.h"

#include <juce_gui_basics/juce_gui_basics.h>
#include <algorithm>
#include <cmath>
#include <functional>

namespace chroma
{

/**
 * Visual interactive keyzone strip aligned above the MIDI keyboard.
 * Displays each SampleZone's [lowNote, highNote] range in a distinct color,
 * lets the user click any zone to select it, and drag the left/right edges
 * of the selected zone to adjust its playable MIDI note range.
 */
class KeyzoneBar : public juce::Component
{
public:
    KeyzoneBar(std::function<void(int)> onZoneSelectedCallback,
               std::function<void(int, int, int)> onZoneRangeChangedCallback)
        : onZoneSelected(std::move(onZoneSelectedCallback)),
          onZoneRangeChanged(std::move(onZoneRangeChangedCallback))
    {
    }

    void setDisplayRange(int lowestNote, int highestNote)
    {
        displayLow = std::clamp(lowestNote, 0, 126);
        displayHigh = std::clamp(highestNote, displayLow + 1, 127);
        repaint();
    }

    void setZones(ZoneListPtr newZones, int newSelectedIndex)
    {
        zones = std::move(newZones);
        selectedIndex = newSelectedIndex;
        repaint();
    }

    static juce::Colour getZoneColour(int index) noexcept
    {
        static const juce::Colour palette[] = {
            Theme::accentCyan,
            Theme::accentAmber,
            Theme::accentEmerald,
            Theme::accentRose,
            Theme::accentViolet,
            juce::Colour(0xfffb923c) // warm orange
        };
        return palette[static_cast<size_t>(std::max(0, index)) % 6];
    }

    void paint(juce::Graphics& g) override
    {
        const auto bounds = getLocalBounds().toFloat();
        g.setColour(Theme::background);
        g.fillRoundedRectangle(bounds, 5.0f);
        g.setColour(Theme::panelBorder);
        g.drawRoundedRectangle(bounds.reduced(0.5f), 5.0f, 1.0f);

        if (!zones || zones->empty())
            return;

        const auto inner = bounds.reduced(3.0f, 3.0f);
        const int numZones = static_cast<int>(zones->size());

        // Draw non-selected zones first, selected zone last so it stays clearly on top
        auto drawOne = [&](int i, bool isSel)
        {
            const auto& z = (*zones)[static_cast<size_t>(i)];
            const float x0 = noteToX(z.lowNote, inner);
            const float x1 = noteToX(z.highNote + 1, inner);
            const float left = std::clamp(x0, inner.getX(), inner.getRight());
            const float right = std::clamp(x1, inner.getX(), inner.getRight());
            if (right - left < 3.0f)
                return;

            const auto col = getZoneColour(i);
            const juce::Rectangle<float> r(left, inner.getY(), right - left, inner.getHeight());

            g.setColour(col.withAlpha(isSel ? 0.34f : 0.16f));
            g.fillRoundedRectangle(r, 3.5f);

            g.setColour(col.withAlpha(isSel ? 0.95f : 0.55f));
            g.drawRoundedRectangle(r, 3.5f, isSel ? 1.6f : 1.0f);

            // Draggable edge grips on selected zone
            if (isSel && r.getWidth() >= 14.0f)
            {
                g.setColour(col);
                g.fillRoundedRectangle(r.getX(), r.getY() + 2.0f, 3.5f, r.getHeight() - 4.0f, 1.5f);
                g.fillRoundedRectangle(r.getRight() - 3.5f, r.getY() + 2.0f, 3.5f, r.getHeight() - 4.0f, 1.5f);
            }

            // Root note diamond indicator
            if (z.rootNote >= displayLow && z.rootNote <= displayHigh)
            {
                const float rx = noteToX(z.rootNote + 0.5f, inner);
                if (rx >= r.getX() + 4.0f && rx <= r.getRight() - 4.0f)
                {
                    g.setColour(isSel ? Theme::textPrimary : col);
                    g.fillEllipse(rx - 2.5f, r.getBottom() - 6.0f, 5.0f, 5.0f);
                }
            }

            // Zone label if wide enough
            if (r.getWidth() >= 38.0f)
            {
                g.setColour(isSel ? Theme::textPrimary : col.brighter(0.25f));
                g.setFont(juce::Font(juce::FontOptions(10.0f, isSel ? juce::Font::bold : juce::Font::plain)));
                juce::String midiTag;
                if (z.outputMode == ZoneOutputMode::MidiOnly)
                    midiTag = " • MIDI Ch" + juce::String(z.midiOutChannel);
                else if (z.outputMode == ZoneOutputMode::AudioAndMidi)
                    midiTag = " • A+M Ch" + juce::String(z.midiOutChannel);

                const juce::String text = "Z" + juce::String(i + 1) + ": " + z.name
                    + " [" + formatMidiNoteName(z.lowNote) + "-" + formatMidiNoteName(z.highNote) + "]"
                    + midiTag;
                g.drawText(text, r.reduced(6.0f, 0.0f), juce::Justification::centredLeft, true);
            }
        };

        for (int i = 0; i < numZones; ++i)
            if (i != selectedIndex)
                drawOne(i, false);

        if (selectedIndex >= 0 && selectedIndex < numZones)
            drawOne(selectedIndex, true);
    }

    void mouseMove(const juce::MouseEvent& event) override
    {
        const auto hit = hitTestSelectedEdges(event.position);
        if (hit == DragMode::LowEdge || hit == DragMode::HighEdge)
            setMouseCursor(juce::MouseCursor::LeftRightResizeCursor);
        else
            setMouseCursor(juce::MouseCursor::PointingHandCursor);
    }

    void mouseDown(const juce::MouseEvent& event) override
    {
        if (!zones || zones->empty())
            return;

        // First check if dragging an edge of the selected zone
        const auto edgeHit = hitTestSelectedEdges(event.position);
        if (edgeHit != DragMode::None && selectedIndex >= 0 && selectedIndex < static_cast<int>(zones->size()))
        {
            dragMode = edgeHit;
            dragZoneIndex = selectedIndex;
            return;
        }

        // Otherwise select the zone covering the clicked note (prefer another zone if overlapping)
        const int clickedNote = xToNote(event.position.x, getLocalBounds().toFloat().reduced(3.0f));
        const int numZones = static_cast<int>(zones->size());
        int chosen = -1;
        for (int i = 0; i < numZones; ++i)
        {
            const int idx = (selectedIndex + 1 + i) % numZones;
            if ((*zones)[static_cast<size_t>(idx)].containsNote(clickedNote))
            {
                chosen = idx;
                break;
            }
        }

        if (chosen >= 0 && onZoneSelected)
            onZoneSelected(chosen);
    }

    void mouseDrag(const juce::MouseEvent& event) override
    {
        if (dragMode == DragMode::None || !zones || dragZoneIndex < 0 || dragZoneIndex >= static_cast<int>(zones->size()))
            return;

        const auto inner = getLocalBounds().toFloat().reduced(3.0f);
        const int note = std::clamp(xToNote(event.position.x, inner), 0, 127);
        const auto& z = (*zones)[static_cast<size_t>(dragZoneIndex)];

        int newLow = z.lowNote;
        int newHigh = z.highNote;
        if (dragMode == DragMode::LowEdge)
            newLow = std::min(note, newHigh);
        else if (dragMode == DragMode::HighEdge)
            newHigh = std::max(note, newLow);

        if ((newLow != z.lowNote || newHigh != z.highNote) && onZoneRangeChanged)
            onZoneRangeChanged(dragZoneIndex, newLow, newHigh);
    }

    void mouseUp(const juce::MouseEvent&) override
    {
        dragMode = DragMode::None;
        dragZoneIndex = -1;
    }

private:
    enum class DragMode
    {
        None,
        LowEdge,
        HighEdge
    };

    float noteToX(float note, const juce::Rectangle<float>& inner) const noexcept
    {
        const float span = static_cast<float>(std::max(1, displayHigh - displayLow + 1));
        return inner.getX() + ((note - static_cast<float>(displayLow)) / span) * inner.getWidth();
    }

    int xToNote(float x, const juce::Rectangle<float>& inner) const noexcept
    {
        if (inner.getWidth() <= 1.0f)
            return displayLow;
        const float span = static_cast<float>(std::max(1, displayHigh - displayLow + 1));
        const float rel = (x - inner.getX()) / inner.getWidth();
        return std::clamp(displayLow + static_cast<int>(std::floor(rel * span)), 0, 127);
    }

    DragMode hitTestSelectedEdges(juce::Point<float> pos) const noexcept
    {
        if (!zones || selectedIndex < 0 || selectedIndex >= static_cast<int>(zones->size()))
            return DragMode::None;

        const auto inner = getLocalBounds().toFloat().reduced(3.0f);
        const auto& z = (*zones)[static_cast<size_t>(selectedIndex)];
        const float x0 = noteToX(static_cast<float>(z.lowNote), inner);
        const float x1 = noteToX(static_cast<float>(z.highNote + 1), inner);

        const float d0 = std::abs(pos.x - x0);
        const float d1 = std::abs(pos.x - x1);
        constexpr float tol = 8.0f;

        if (d0 <= tol && d0 <= d1)
            return DragMode::LowEdge;
        if (d1 <= tol)
            return DragMode::HighEdge;
        return DragMode::None;
    }

    std::function<void(int)> onZoneSelected;
    std::function<void(int, int, int)> onZoneRangeChanged;
    ZoneListPtr zones;
    int selectedIndex = 0;
    int displayLow = 36;
    int displayHigh = 96;

    DragMode dragMode = DragMode::None;
    int dragZoneIndex = -1;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(KeyzoneBar)
};

} // namespace chroma
