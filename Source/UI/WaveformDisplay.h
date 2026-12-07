#pragma once

#include "../DSP/SampleBufferData.h"

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>
#include <functional>
#include <vector>

namespace chroma
{

/**
 * Interactive waveform view with:
 * - High-resolution min/max waveform rendering synced to the visible zoom window
 * - Zoom (1x .. 64x) via mouse wheel, + / - / Fit buttons, and double-click reset
 * - Pan / scroll via Shift+Wheel, horizontal trackpad scroll, waveform background drag, or minimap scrollbar
 * - Draggable IN (start) and OUT (end) handles synced with APVTS parameters
 * - Loop crossfade zone visualization and Reverse badge
 * - Drag & drop support for audio files
 * - Real-time voice playhead cursor
 */
class WaveformDisplay : public juce::Component,
                        public juce::FileDragAndDropTarget
{
public:
    WaveformDisplay(juce::AudioProcessorValueTreeState& apvtsRef,
                    std::function<void(const juce::File&)> onFileDroppedCallback);

    void setSample(SampleBufferPtr newSample);
    void setPlayheadNormalized(float normPos);

    void zoomIn();
    void zoomOut();
    void resetZoom();

    void paint(juce::Graphics& g) override;
    void resized() override;

    // Mouse interaction for IN/OUT markers, pan, and zoom
    void mouseMove(const juce::MouseEvent& event) override;
    void mouseDown(const juce::MouseEvent& event) override;
    void mouseDrag(const juce::MouseEvent& event) override;
    void mouseUp(const juce::MouseEvent& event) override;
    void mouseDoubleClick(const juce::MouseEvent& event) override;
    void mouseWheelMove(const juce::MouseEvent& event, const juce::MouseWheelDetails& wheel) override;

    // FileDragAndDropTarget
    bool isInterestedInFileDrag(const juce::StringArray& files) override;
    void fileDragEnter(const juce::StringArray& files, int x, int y) override;
    void fileDragExit(const juce::StringArray& files) override;
    void filesDropped(const juce::StringArray& files, int x, int y) override;

private:
    enum class DragTarget
    {
        None,
        InHandle,
        OutHandle,
        PanWaveform,
        ScrollbarThumb
    };

    struct PeakColumn
    {
        float minVal = 0.0f;
        float maxVal = 0.0f;
    };

    static constexpr float kMinRegionSpan = 0.002f;
    static constexpr double kMinViewSpan = 1.0 / 64.0; // up to 64x zoom

    juce::Rectangle<float> getWaveformArea() const noexcept;
    juce::Rectangle<float> getScrollbarArea() const noexcept;
    juce::Rectangle<float> getScrollbarThumbRect() const noexcept;

    float sampleNormToX(double sampleNorm) const noexcept;
    double xToSampleNorm(float x) const noexcept;
    DragTarget hitTestTarget(juce::Point<float> pos) const noexcept;

    void setViewWindow(double newStart, double newEnd);
    void zoomAtAnchor(double zoomMultiplier, double anchorSampleNorm);
    void panByNormalizedDelta(double deltaSampleNorm);

    void rebuildPeakCache();
    static juce::String formatTime(double seconds);

    juce::AudioProcessorValueTreeState& apvts;
    std::function<void(const juce::File&)> onFileDropped;

    SampleBufferPtr currentSample;
    std::vector<PeakColumn> peakCache;
    float playheadNorm = -1.0f;

    // Visible normalized sample window [viewStartNorm, viewEndNorm] subset of [0.0, 1.0]
    double viewStartNorm = 0.0;
    double viewEndNorm = 1.0;

    // Toolbar zoom controls
    juce::TextButton zoomOutButton { "-" };
    juce::TextButton zoomInButton  { "+" };
    juce::TextButton zoomFitButton { "Fit" };

    DragTarget activeDrag = DragTarget::None;
    DragTarget hoveredTarget = DragTarget::None;
    float dragStartParamNorm = 0.0f;
    float dragStartMouseX = 0.0f;
    double dragStartViewStart = 0.0;
    double dragStartViewEnd = 1.0;
    bool isDraggingExternalFile = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(WaveformDisplay)
};

} // namespace chroma
