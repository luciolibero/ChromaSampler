#include "WaveformDisplay.h"
#include "SamplerLookAndFeel.h"
#include "../DSP/SamplerParameters.h"

#include <algorithm>
#include <cmath>

namespace chroma
{

WaveformDisplay::WaveformDisplay(juce::AudioProcessorValueTreeState& apvtsRef,
                                 std::function<void(const juce::File&)> onFileDroppedCallback)
    : apvts(apvtsRef),
      onFileDropped(std::move(onFileDroppedCallback))
{
    zoomOutButton.setTooltip("Zoom Out waveform");
    zoomInButton.setTooltip("Zoom In waveform");
    zoomFitButton.setTooltip("Reset zoom (Fit full sample)");

    zoomOutButton.onClick = [this] { zoomOut(); };
    zoomInButton.onClick  = [this] { zoomIn(); };
    zoomFitButton.onClick = [this] { resetZoom(); };

    addAndMakeVisible(zoomOutButton);
    addAndMakeVisible(zoomInButton);
    addAndMakeVisible(zoomFitButton);
}

void WaveformDisplay::setSample(SampleBufferPtr newSample)
{
    if (currentSample == newSample)
        return;

    currentSample = std::move(newSample);
    viewStartNorm = 0.0;
    viewEndNorm = 1.0;
    rebuildPeakCache();
    repaint();
}

void WaveformDisplay::setPlayheadNormalized(float normPos)
{
    if (std::abs(normPos - playheadNorm) > 0.0004f || (normPos < 0.0f) != (playheadNorm < 0.0f))
    {
        playheadNorm = normPos;
        repaint();
    }
}

void WaveformDisplay::setViewWindow(double newStart, double newEnd)
{
    double span = std::clamp(newEnd - newStart, kMinViewSpan, 1.0);
    double start = std::clamp(newStart, 0.0, 1.0 - span);
    double end = start + span;

    if (std::abs(start - viewStartNorm) > 1e-6 || std::abs(end - viewEndNorm) > 1e-6)
    {
        viewStartNorm = start;
        viewEndNorm = end;
        rebuildPeakCache();
        repaint();
    }
}

void WaveformDisplay::zoomAtAnchor(double zoomMultiplier, double anchorSampleNorm)
{
    if (!currentSample || !currentSample->isValid())
        return;

    const double oldSpan = viewEndNorm - viewStartNorm;
    const double newSpan = std::clamp(oldSpan / zoomMultiplier, kMinViewSpan, 1.0);
    const double anchorFrac = std::clamp((anchorSampleNorm - viewStartNorm) / std::max(1e-9, oldSpan), 0.0, 1.0);

    const double newStart = anchorSampleNorm - anchorFrac * newSpan;
    setViewWindow(newStart, newStart + newSpan);
}

void WaveformDisplay::panByNormalizedDelta(double deltaSampleNorm)
{
    const double span = viewEndNorm - viewStartNorm;
    if (span >= 0.9999)
        return;

    const double newStart = std::clamp(viewStartNorm + deltaSampleNorm, 0.0, 1.0 - span);
    setViewWindow(newStart, newStart + span);
}

void WaveformDisplay::zoomIn()
{
    zoomAtAnchor(1.6, 0.5 * (viewStartNorm + viewEndNorm));
}

void WaveformDisplay::zoomOut()
{
    zoomAtAnchor(1.0 / 1.6, 0.5 * (viewStartNorm + viewEndNorm));
}

void WaveformDisplay::resetZoom()
{
    setViewWindow(0.0, 1.0);
}

juce::Rectangle<float> WaveformDisplay::getWaveformArea() const noexcept
{
    return getLocalBounds().toFloat()
        .reduced(10.0f, 8.0f)
        .withTrimmedTop(24.0f)
        .withTrimmedBottom(32.0f);
}

juce::Rectangle<float> WaveformDisplay::getScrollbarArea() const noexcept
{
    const auto wave = getWaveformArea();
    return { wave.getX(), wave.getBottom() + 4.0f, wave.getWidth(), 8.0f };
}

juce::Rectangle<float> WaveformDisplay::getScrollbarThumbRect() const noexcept
{
    const auto bar = getScrollbarArea();
    const float x0 = bar.getX() + static_cast<float>(viewStartNorm) * bar.getWidth();
    const float w = std::max(18.0f, static_cast<float>(viewEndNorm - viewStartNorm) * bar.getWidth());
    const float clampedX = std::min(x0, bar.getRight() - w);
    return { clampedX, bar.getY(), w, bar.getHeight() };
}

float WaveformDisplay::sampleNormToX(double sampleNorm) const noexcept
{
    const auto area = getWaveformArea();
    const double span = std::max(1e-9, viewEndNorm - viewStartNorm);
    const double rel = (sampleNorm - viewStartNorm) / span;
    return area.getX() + static_cast<float>(rel) * area.getWidth();
}

double WaveformDisplay::xToSampleNorm(float x) const noexcept
{
    const auto area = getWaveformArea();
    if (area.getWidth() <= 1.0f)
        return viewStartNorm;
    const double rel = static_cast<double>(x - area.getX()) / static_cast<double>(area.getWidth());
    return std::clamp(viewStartNorm + rel * (viewEndNorm - viewStartNorm), 0.0, 1.0);
}

WaveformDisplay::DragTarget WaveformDisplay::hitTestTarget(juce::Point<float> pos) const noexcept
{
    if (!currentSample || !currentSample->isValid())
        return DragTarget::None;

    const auto barArea = getScrollbarArea().expanded(0.0f, 4.0f);
    if (barArea.contains(pos) && (viewEndNorm - viewStartNorm) < 0.999)
        return DragTarget::ScrollbarThumb;

    const auto waveArea = getWaveformArea();
    const float inNorm = apvts.getRawParameterValue(ParamIDs::sampleIn)->load();
    const float outNorm = apvts.getRawParameterValue(ParamIDs::sampleOut)->load();

    const float inX = sampleNormToX(inNorm);
    const float outX = sampleNormToX(outNorm);

    const bool inVisible = (inX >= waveArea.getX() - 14.0f && inX <= waveArea.getRight() + 14.0f);
    const bool outVisible = (outX >= waveArea.getX() - 14.0f && outX <= waveArea.getRight() + 14.0f);

    const float distIn = inVisible ? std::abs(pos.x - inX) : 1e6f;
    const float distOut = outVisible ? std::abs(pos.x - outX) : 1e6f;
    constexpr float hitTolerance = 12.0f;

    if (pos.y >= waveArea.getY() - 20.0f && pos.y <= waveArea.getBottom())
    {
        if (distIn <= hitTolerance && distIn <= distOut)
            return DragTarget::InHandle;
        if (distOut <= hitTolerance)
            return DragTarget::OutHandle;
    }

    if (waveArea.contains(pos) && (viewEndNorm - viewStartNorm) < 0.999)
        return DragTarget::PanWaveform;

    return DragTarget::None;
}

void WaveformDisplay::rebuildPeakCache()
{
    peakCache.clear();
    if (!currentSample || !currentSample->isValid())
        return;

    const int widthPx = std::max(64, static_cast<int>(getWaveformArea().getWidth()));
    const int numSamples = currentSample->getNumSamples();
    const int numChannels = currentSample->getNumChannels();

    const double sliceStart = std::clamp(viewStartNorm, 0.0, 1.0) * static_cast<double>(numSamples);
    const double sliceSpan = std::max(1.0, (viewEndNorm - viewStartNorm) * static_cast<double>(numSamples));

    peakCache.resize(static_cast<size_t>(widthPx));

    for (int col = 0; col < widthPx; ++col)
    {
        const double fStart = sliceStart + (static_cast<double>(col) / static_cast<double>(widthPx)) * sliceSpan;
        const double fEnd = sliceStart + (static_cast<double>(col + 1) / static_cast<double>(widthPx)) * sliceSpan;

        const int startIdx = std::clamp(static_cast<int>(std::floor(fStart)), 0, numSamples - 1);
        const int endIdx = std::clamp(std::max(startIdx + 1, static_cast<int>(std::ceil(fEnd))), startIdx + 1, numSamples);

        float minV = 1.0f;
        float maxV = -1.0f;

        const int step = std::max(1, (endIdx - startIdx) / 64);
        for (int i = startIdx; i < endIdx; i += step)
        {
            float v = currentSample->buffer.getSample(0, i);
            if (numChannels > 1)
                v = 0.5f * (v + currentSample->buffer.getSample(1, i));
            minV = std::min(minV, v);
            maxV = std::max(maxV, v);
        }

        if (minV > maxV)
            minV = maxV = 0.0f;

        peakCache[static_cast<size_t>(col)] = { std::clamp(minV, -1.0f, 1.0f),
                                                std::clamp(maxV, -1.0f, 1.0f) };
    }
}

juce::String WaveformDisplay::formatTime(double seconds)
{
    if (seconds < 1.0)
        return juce::String(seconds * 1000.0, 1) + " ms";
    return juce::String(seconds, 3) + " s";
}

void WaveformDisplay::resized()
{
    auto topBar = getLocalBounds().reduced(10, 6).removeFromTop(20);
    zoomFitButton.setBounds(topBar.removeFromRight(32));
    topBar.removeFromRight(3);
    zoomInButton.setBounds(topBar.removeFromRight(22));
    topBar.removeFromRight(3);
    zoomOutButton.setBounds(topBar.removeFromRight(22));

    rebuildPeakCache();
}

void WaveformDisplay::paint(juce::Graphics& g)
{
    const auto fullBounds = getLocalBounds().toFloat();

    // Panel container
    g.setColour(Theme::panel);
    g.fillRoundedRectangle(fullBounds, 8.0f);
    g.setColour(isDraggingExternalFile ? Theme::accentCyan : Theme::panelBorder);
    g.drawRoundedRectangle(fullBounds.reduced(0.5f), 8.0f, isDraggingExternalFile ? 2.0f : 1.0f);

    const auto waveArea = getWaveformArea();

    // Top-left status badges (Zoom factor, Loop, Reverse)
    {
        const float zoomFactor = static_cast<float>(1.0 / std::max(1e-6, viewEndNorm - viewStartNorm));
        const bool loopOn = apvts.getRawParameterValue(ParamIDs::loopEnabled)->load() >= 0.5f;
        const bool revOn = apvts.getRawParameterValue(ParamIDs::reverse)->load() >= 0.5f;

        float badgeX = waveArea.getX();
        const float badgeY = 7.0f;
        const float badgeH = 18.0f;

        auto drawPill = [&](const juce::String& text, juce::Colour accent)
        {
            const float w = static_cast<float>(text.length()) * 6.8f + 14.0f;
            const juce::Rectangle<float> r(badgeX, badgeY, w, badgeH);
            g.setColour(accent.withAlpha(0.18f));
            g.fillRoundedRectangle(r, 4.0f);
            g.setColour(accent.withAlpha(0.7f));
            g.drawRoundedRectangle(r, 4.0f, 1.0f);
            g.setColour(accent);
            g.setFont(juce::Font(juce::FontOptions(10.0f, juce::Font::bold)));
            g.drawText(text, r, juce::Justification::centred, false);
            badgeX += w + 6.0f;
        };

        drawPill("ZOOM " + juce::String(zoomFactor, zoomFactor >= 10.0f ? 0 : 1) + "x", Theme::accentCyan);
        if (loopOn)
            drawPill("LOOP", Theme::accentAmber);
        if (revOn)
            drawPill("REVERSE", Theme::accentRose);
    }

    // Waveform inner dark backdrop
    g.setColour(Theme::background);
    g.fillRoundedRectangle(waveArea, 5.0f);

    // Subtle horizontal grid lines
    g.setColour(Theme::panelBorder.withAlpha(0.45f));
    g.drawHorizontalLine(static_cast<int>(waveArea.getCentreY()), waveArea.getX(), waveArea.getRight());
    g.drawHorizontalLine(static_cast<int>(waveArea.getY() + waveArea.getHeight() * 0.25f), waveArea.getX(), waveArea.getRight());
    g.drawHorizontalLine(static_cast<int>(waveArea.getY() + waveArea.getHeight() * 0.75f), waveArea.getX(), waveArea.getRight());

    if (!currentSample || !currentSample->isValid())
    {
        g.setColour(Theme::textSecondary);
        g.setFont(juce::Font(juce::FontOptions(14.5f, juce::Font::bold)));
        g.drawText("Drop an audio file here (WAV / AIFF / FLAC / MP3 / OGG) or click Load Sample",
                   waveArea, juce::Justification::centred, true);

        if (isDraggingExternalFile)
        {
            g.setColour(Theme::accentCyan.withAlpha(0.14f));
            g.fillRoundedRectangle(waveArea, 5.0f);
        }
        return;
    }

    const float inNorm = std::clamp(apvts.getRawParameterValue(ParamIDs::sampleIn)->load(), 0.0f, 1.0f);
    const float outNorm = std::clamp(apvts.getRawParameterValue(ParamIDs::sampleOut)->load(), 0.0f, 1.0f);
    const bool loopOn = apvts.getRawParameterValue(ParamIDs::loopEnabled)->load() >= 0.5f;
    const float xfadeFrac = std::clamp(apvts.getRawParameterValue(ParamIDs::loopCrossfade)->load(), 0.0f, 0.45f);
    const bool revOn = apvts.getRawParameterValue(ParamIDs::reverse)->load() >= 0.5f;

    const float inX = sampleNormToX(inNorm);
    const float outX = sampleNormToX(outNorm);

    // Clip waveform drawing strictly inside waveArea
    {
        juce::Graphics::ScopedSaveState clipState(g);
        g.reduceClipRegion(waveArea.toNearestInt());

        // Draw waveform peaks
        if (!peakCache.empty())
        {
            const float midY = waveArea.getCentreY();
            const float halfH = waveArea.getHeight() * 0.46f;
            const int numCols = static_cast<int>(peakCache.size());

            for (int col = 0; col < numCols; ++col)
            {
                const float normX = static_cast<float>(col) / static_cast<float>(std::max(1, numCols - 1));
                const float x = waveArea.getX() + normX * waveArea.getWidth();
                const bool insideRegion = (x >= inX && x <= outX);

                const auto& pk = peakCache[static_cast<size_t>(col)];
                const float yTop = midY - pk.maxVal * halfH;
                const float yBot = midY - pk.minVal * halfH;

                g.setColour(insideRegion ? Theme::accentCyan : Theme::textSecondary.withAlpha(0.30f));
                g.drawVerticalLine(static_cast<int>(std::round(x)),
                                   std::min(yTop, midY - 0.5f),
                                   std::max(yBot, midY + 0.5f));
            }
        }

        // Dim excluded regions outside [In, Out]
        g.setColour(Theme::background.withAlpha(0.58f));
        if (inX > waveArea.getX())
            g.fillRect(waveArea.getX(), waveArea.getY(), std::min(waveArea.getWidth(), inX - waveArea.getX()), waveArea.getHeight());
        if (outX < waveArea.getRight())
        {
            const float rx = std::max(waveArea.getX(), outX);
            g.fillRect(rx, waveArea.getY(), waveArea.getRight() - rx, waveArea.getHeight());
        }

        // Subtle active region highlight
        const float activeLeft = std::clamp(inX, waveArea.getX(), waveArea.getRight());
        const float activeRight = std::clamp(outX, waveArea.getX(), waveArea.getRight());
        if (activeRight > activeLeft)
        {
            g.setColour(Theme::accentCyan.withAlpha(0.05f));
            g.fillRect(activeLeft, waveArea.getY(), activeRight - activeLeft, waveArea.getHeight());
        }

        // Loop crossfade seam zone indicator
        if (loopOn && xfadeFrac > 0.002f && outNorm > inNorm)
        {
            const double xfadeNormLen = static_cast<double>(outNorm - inNorm) * static_cast<double>(xfadeFrac);
            const double fadeStartNorm = revOn ? static_cast<double>(inNorm) : (static_cast<double>(outNorm) - xfadeNormLen);
            const double fadeEndNorm   = revOn ? (static_cast<double>(inNorm) + xfadeNormLen) : static_cast<double>(outNorm);

            const float fx0 = sampleNormToX(fadeStartNorm);
            const float fx1 = sampleNormToX(fadeEndNorm);
            if (fx1 > fx0)
            {
                g.setColour(Theme::accentAmber.withAlpha(0.16f));
                g.fillRect(fx0, waveArea.getY(), fx1 - fx0, waveArea.getHeight());

                // Diagonal crossfade slope guide
                g.setColour(Theme::accentAmber.withAlpha(0.55f));
                if (!revOn)
                {
                    g.drawLine(fx0, waveArea.getY() + 4.0f, fx1, waveArea.getBottom() - 4.0f, 1.2f);
                    g.drawLine(fx0, waveArea.getBottom() - 4.0f, fx1, waveArea.getY() + 4.0f, 1.2f);
                }
                else
                {
                    g.drawLine(fx1, waveArea.getY() + 4.0f, fx0, waveArea.getBottom() - 4.0f, 1.2f);
                    g.drawLine(fx1, waveArea.getBottom() - 4.0f, fx0, waveArea.getY() + 4.0f, 1.2f);
                }
            }
        }

        // Real-time playhead cursor
        if (playheadNorm >= 0.0f && playheadNorm <= 1.0f)
        {
            const float px = sampleNormToX(playheadNorm);
            if (px >= waveArea.getX() && px <= waveArea.getRight())
            {
                g.setColour(Theme::textPrimary.withAlpha(0.92f));
                g.drawLine(px, waveArea.getY(), px, waveArea.getBottom(), 1.6f);
                g.setColour(Theme::accentCyan.withAlpha(0.35f));
                g.drawLine(px, waveArea.getY(), px, waveArea.getBottom(), 5.0f);
            }
        }
    }

    // Draw IN / OUT marker lines and top handle flags (when inside visible view)
    auto drawMarker = [&](float xPos, const juce::String& label, bool isLeft, bool highlighted)
    {
        if (xPos < waveArea.getX() - 1.0f || xPos > waveArea.getRight() + 1.0f)
            return;

        const auto col = highlighted ? Theme::accentAmber.brighter(0.25f) : Theme::accentAmber;
        g.setColour(col);
        g.drawLine(xPos, waveArea.getY() - 2.0f, xPos, waveArea.getBottom(), highlighted ? 2.4f : 1.8f);

        const float tagW = 30.0f;
        const float tagH = 15.0f;
        const float tagX = isLeft
            ? std::clamp(xPos, waveArea.getX(), waveArea.getRight() - tagW)
            : std::clamp(xPos - tagW, waveArea.getX(), waveArea.getRight() - tagW);
        const juce::Rectangle<float> tagRect(tagX, waveArea.getY() + 2.0f, tagW, tagH);

        g.setColour(col);
        g.fillRoundedRectangle(tagRect, 3.0f);
        g.setColour(Theme::background);
        g.setFont(juce::Font(juce::FontOptions(9.5f, juce::Font::bold)));
        g.drawText(label, tagRect, juce::Justification::centred, false);
    };

    drawMarker(inX, "IN", true, activeDrag == DragTarget::InHandle || hoveredTarget == DragTarget::InHandle);
    drawMarker(outX, "OUT", false, activeDrag == DragTarget::OutHandle || hoveredTarget == DragTarget::OutHandle);

    // Minimap Overview Scrollbar directly below waveform
    {
        const auto bar = getScrollbarArea();
        g.setColour(Theme::background);
        g.fillRoundedRectangle(bar, 3.0f);

        // Show IN..OUT region span inside the full-sample minimap
        const float regX0 = bar.getX() + inNorm * bar.getWidth();
        const float regX1 = bar.getX() + outNorm * bar.getWidth();
        if (regX1 > regX0)
        {
            g.setColour(Theme::accentAmber.withAlpha(0.32f));
            g.fillRoundedRectangle(regX0, bar.getY() + 1.0f, regX1 - regX0, bar.getHeight() - 2.0f, 2.0f);
        }

        const auto thumb = getScrollbarThumbRect();
        const bool isZoomed = (viewEndNorm - viewStartNorm) < 0.999;
        const bool thumbHot = (activeDrag == DragTarget::ScrollbarThumb || hoveredTarget == DragTarget::ScrollbarThumb);
        g.setColour(isZoomed
                        ? (thumbHot ? Theme::accentCyan : Theme::accentCyan.withAlpha(0.65f))
                        : Theme::panelBorder.brighter(0.2f));
        g.fillRoundedRectangle(thumb, 3.0f);
    }

    // Bottom info bar: IN time, OUT time, Active length, Sample metadata
    const double totalSec = currentSample->getLengthInSeconds();
    const double inSec = totalSec * static_cast<double>(inNorm);
    const double outSec = totalSec * static_cast<double>(outNorm);
    const double regionSec = std::max(0.0, outSec - inSec);

    const auto footerArea = juce::Rectangle<float>(waveArea.getX(), getScrollbarArea().getBottom() + 2.0f,
                                                   waveArea.getWidth(), 16.0f);
    g.setFont(juce::Font(juce::FontOptions(11.0f)));
    g.setColour(Theme::textSecondary);

    const juce::String regionInfo = "IN: " + formatTime(inSec)
        + "   |   OUT: " + formatTime(outSec)
        + "   |   LEN: " + formatTime(regionSec)
        + "   (Wheel: Zoom  |  Drag: Pan  |  Shift+Drag Handle: Fine)";
    g.drawText(regionInfo, footerArea, juce::Justification::centredLeft, true);

    const juce::String sampleMeta = juce::String(currentSample->sampleRate / 1000.0, 1) + " kHz  |  "
        + (currentSample->getNumChannels() > 1 ? "Stereo" : "Mono")
        + "  |  Total " + formatTime(totalSec);
    g.drawText(sampleMeta, footerArea, juce::Justification::centredRight, true);

    // External drag-over highlight overlay
    if (isDraggingExternalFile)
    {
        g.setColour(Theme::accentCyan.withAlpha(0.16f));
        g.fillRoundedRectangle(waveArea, 5.0f);
        g.setColour(Theme::textPrimary);
        g.setFont(juce::Font(juce::FontOptions(16.0f, juce::Font::bold)));
        g.drawText("Drop audio file to load", waveArea, juce::Justification::centred, false);
    }
}

void WaveformDisplay::mouseMove(const juce::MouseEvent& event)
{
    const auto hit = hitTestTarget(event.position);
    if (hit != hoveredTarget)
    {
        hoveredTarget = hit;
        if (hit == DragTarget::InHandle || hit == DragTarget::OutHandle)
            setMouseCursor(juce::MouseCursor::LeftRightResizeCursor);
        else if (hit == DragTarget::PanWaveform || hit == DragTarget::ScrollbarThumb)
            setMouseCursor(juce::MouseCursor::DraggingHandCursor);
        else
            setMouseCursor(juce::MouseCursor::NormalCursor);
        repaint();
    }
}

void WaveformDisplay::mouseDown(const juce::MouseEvent& event)
{
    if (!currentSample || !currentSample->isValid())
        return;

    activeDrag = hitTestTarget(event.position);
    dragStartMouseX = event.position.x;
    dragStartViewStart = viewStartNorm;
    dragStartViewEnd = viewEndNorm;

    if (activeDrag == DragTarget::InHandle || activeDrag == DragTarget::OutHandle)
    {
        const char* paramId = (activeDrag == DragTarget::InHandle) ? ParamIDs::sampleIn : ParamIDs::sampleOut;
        if (auto* param = apvts.getParameter(paramId))
        {
            param->beginChangeGesture();
            dragStartParamNorm = param->getValue();
        }
    }
    else if (activeDrag == DragTarget::ScrollbarThumb)
    {
        // Clicking outside the thumb jumps the viewport centered on the clicked position
        const auto thumb = getScrollbarThumbRect();
        if (!thumb.contains(event.position))
        {
            const auto bar = getScrollbarArea();
            const double clickNorm = std::clamp(static_cast<double>(event.position.x - bar.getX()) / std::max(1.0, static_cast<double>(bar.getWidth())), 0.0, 1.0);
            const double span = viewEndNorm - viewStartNorm;
            setViewWindow(clickNorm - span * 0.5, clickNorm + span * 0.5);
            dragStartViewStart = viewStartNorm;
            dragStartViewEnd = viewEndNorm;
        }
    }

    repaint();
}

void WaveformDisplay::mouseDrag(const juce::MouseEvent& event)
{
    if (activeDrag == DragTarget::None)
        return;

    const auto area = getWaveformArea();
    if (area.getWidth() <= 1.0f)
        return;

    if (activeDrag == DragTarget::InHandle || activeDrag == DragTarget::OutHandle)
    {
        double newNorm = xToSampleNorm(event.position.x);
        if (event.mods.isShiftDown())
        {
            const double viewSpan = viewEndNorm - viewStartNorm;
            const double deltaNorm = (static_cast<double>(event.position.x - dragStartMouseX) / static_cast<double>(area.getWidth())) * viewSpan;
            newNorm = std::clamp(static_cast<double>(dragStartParamNorm) + deltaNorm * 0.1, 0.0, 1.0);
        }

        if (activeDrag == DragTarget::InHandle)
        {
            const float currentOut = apvts.getRawParameterValue(ParamIDs::sampleOut)->load();
            const float clamped = std::clamp(static_cast<float>(newNorm), 0.0f, std::max(0.0f, currentOut - kMinRegionSpan));
            if (auto* p = apvts.getParameter(ParamIDs::sampleIn))
                p->setValueNotifyingHost(p->convertTo0to1(clamped));
        }
        else
        {
            const float currentIn = apvts.getRawParameterValue(ParamIDs::sampleIn)->load();
            const float clamped = std::clamp(static_cast<float>(newNorm), std::min(1.0f, currentIn + kMinRegionSpan), 1.0f);
            if (auto* p = apvts.getParameter(ParamIDs::sampleOut))
                p->setValueNotifyingHost(p->convertTo0to1(clamped));
        }

        repaint();
    }
    else if (activeDrag == DragTarget::PanWaveform)
    {
        const double span = dragStartViewEnd - dragStartViewStart;
        const double deltaPx = static_cast<double>(event.position.x - dragStartMouseX);
        const double deltaNorm = -(deltaPx / static_cast<double>(area.getWidth())) * span;
        setViewWindow(dragStartViewStart + deltaNorm, dragStartViewEnd + deltaNorm);
    }
    else if (activeDrag == DragTarget::ScrollbarThumb)
    {
        const auto bar = getScrollbarArea();
        const double deltaPx = static_cast<double>(event.position.x - dragStartMouseX);
        const double deltaNorm = deltaPx / std::max(1.0, static_cast<double>(bar.getWidth()));
        setViewWindow(dragStartViewStart + deltaNorm, dragStartViewEnd + deltaNorm);
    }
}

void WaveformDisplay::mouseUp(const juce::MouseEvent&)
{
    if (activeDrag == DragTarget::InHandle || activeDrag == DragTarget::OutHandle)
    {
        const char* paramId = (activeDrag == DragTarget::InHandle) ? ParamIDs::sampleIn : ParamIDs::sampleOut;
        if (auto* param = apvts.getParameter(paramId))
            param->endChangeGesture();
    }

    activeDrag = DragTarget::None;
    repaint();
}

void WaveformDisplay::mouseDoubleClick(const juce::MouseEvent& event)
{
    if (getWaveformArea().contains(event.position))
        resetZoom();
}

void WaveformDisplay::mouseWheelMove(const juce::MouseEvent& event, const juce::MouseWheelDetails& wheel)
{
    if (!currentSample || !currentSample->isValid())
        return;

    const double span = viewEndNorm - viewStartNorm;

    // Horizontal wheel or Shift+Vertical wheel pans left/right
    if (std::abs(wheel.deltaX) > 0.001f || (event.mods.isShiftDown() && std::abs(wheel.deltaY) > 0.001f))
    {
        const double rawDelta = (std::abs(wheel.deltaX) > 0.001f) ? -static_cast<double>(wheel.deltaX)
                                                                  : -static_cast<double>(wheel.deltaY);
        panByNormalizedDelta(rawDelta * span * 0.45);
        return;
    }

    // Vertical wheel zooms anchored at cursor X
    if (std::abs(wheel.deltaY) > 0.001f)
    {
        const double anchor = xToSampleNorm(event.position.x);
        const double factor = std::pow(1.45, static_cast<double>(wheel.deltaY) * 2.5);
        zoomAtAnchor(factor, anchor);
    }
}

bool WaveformDisplay::isInterestedInFileDrag(const juce::StringArray& files)
{
    for (const auto& f : files)
    {
        const auto ext = juce::File(f).getFileExtension().toLowerCase();
        if (ext == ".wav" || ext == ".aif" || ext == ".aiff" || ext == ".flac"
            || ext == ".mp3" || ext == ".ogg")
            return true;
    }
    return false;
}

void WaveformDisplay::fileDragEnter(const juce::StringArray&, int, int)
{
    isDraggingExternalFile = true;
    repaint();
}

void WaveformDisplay::fileDragExit(const juce::StringArray&)
{
    isDraggingExternalFile = false;
    repaint();
}

void WaveformDisplay::filesDropped(const juce::StringArray& files, int, int)
{
    isDraggingExternalFile = false;
    repaint();

    if (!files.isEmpty() && onFileDropped)
        onFileDropped(juce::File(files[0]));
}

} // namespace chroma
