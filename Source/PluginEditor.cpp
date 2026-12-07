#include "PluginEditor.h"
#include "DSP/SamplerParameters.h"

#include <algorithm>
#include <cmath>

//==============================================================================
void ChromaSamplerAudioProcessorEditor::LabeledKnob::setup(
    juce::AudioProcessorValueTreeState& apvts,
    const juce::String& paramId,
    const juce::String& labelText,
    juce::Colour accentColour,
    bool compact)
{
    slider.setSliderStyle(juce::Slider::RotaryHorizontalVerticalDrag);
    slider.setTextBoxStyle(juce::Slider::TextBoxBelow, false, compact ? 54 : 64, compact ? 14 : 15);
    slider.setColour(juce::Slider::rotarySliderFillColourId, accentColour);
    slider.setDoubleClickReturnValue(true, 0.0);

    if (auto* param = apvts.getParameter(paramId))
        slider.setDoubleClickReturnValue(true, param->convertFrom0to1(param->getDefaultValue()));

    caption.setText(labelText, juce::dontSendNotification);
    caption.setJustificationType(juce::Justification::centred);
    caption.setColour(juce::Label::textColourId, chroma::Theme::textSecondary);
    caption.setFont(juce::Font(juce::FontOptions(compact ? 9.5f : 10.0f, juce::Font::bold)));

    addAndMakeVisible(caption);
    addAndMakeVisible(slider);

    attachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(
        apvts, paramId, slider);
}

void ChromaSamplerAudioProcessorEditor::LabeledKnob::resized()
{
    auto area = getLocalBounds();
    caption.setBounds(area.removeFromTop(14));
    slider.setBounds(area);
}

//==============================================================================
void ChromaSamplerAudioProcessorEditor::StereoPeakMeter::setLevels(float left, float right)
{
    const float newL = std::max(left, levelL * 0.84f);
    const float newR = std::max(right, levelR * 0.84f);
    if (std::abs(newL - levelL) > 0.004f || std::abs(newR - levelR) > 0.004f)
    {
        levelL = newL;
        levelR = newR;
        repaint();
    }
}

void ChromaSamplerAudioProcessorEditor::StereoPeakMeter::paint(juce::Graphics& g)
{
    auto bounds = getLocalBounds().toFloat();
    g.setColour(chroma::Theme::background);
    g.fillRoundedRectangle(bounds, 3.0f);

    const float gap = 2.0f;
    const float barW = (bounds.getWidth() - gap * 3.0f) * 0.5f;
    const float barH = bounds.getHeight() - 4.0f;

    auto drawBar = [&](float x, float linearPeak)
    {
        const float db = juce::Decibels::gainToDecibels(linearPeak, -60.0f);
        const float norm = std::clamp((db + 60.0f) / 60.0f, 0.0f, 1.0f);
        const float fillH = norm * barH;

        auto barCol = chroma::Theme::accentEmerald;
        if (db > -3.0f)
            barCol = chroma::Theme::accentRed;
        else if (db > -12.0f)
            barCol = chroma::Theme::accentAmber;

        g.setColour(barCol);
        g.fillRoundedRectangle(x, bounds.getBottom() - 2.0f - fillH, barW, fillH, 1.5f);
    };

    drawBar(bounds.getX() + gap, levelL);
    drawBar(bounds.getX() + gap * 2.0f + barW, levelR);
}

//==============================================================================
ChromaSamplerAudioProcessorEditor::ChromaSamplerAudioProcessorEditor(ChromaSamplerAudioProcessor& p)
    : AudioProcessorEditor(&p),
      audioProcessor(p),
      waveformDisplay(p.getAPVTS(), [this](const juce::File& file) { handleSampleFileSelected(file); }),
      midiKeyboard(p.getKeyboardState(), juce::MidiKeyboardComponent::horizontalKeyboard)
{
    setLookAndFeel(&lookAndFeel);

    // Header
    titleLabel.setText("CHROMA SAMPLER", juce::dontSendNotification);
    titleLabel.setFont(juce::Font(juce::FontOptions(17.0f, juce::Font::bold)));
    titleLabel.setColour(juce::Label::textColourId, chroma::Theme::textPrimary);
    addAndMakeVisible(titleLabel);

    fileInfoLabel.setText("No sample loaded", juce::dontSendNotification);
    fileInfoLabel.setFont(juce::Font(juce::FontOptions(12.0f)));
    fileInfoLabel.setColour(juce::Label::textColourId, chroma::Theme::textSecondary);
    fileInfoLabel.setJustificationType(juce::Justification::centredLeft);
    addAndMakeVisible(fileInfoLabel);

    loadButton.onClick = [this] { openSampleChooser(); };
    addAndMakeVisible(loadButton);

    rootNoteLabel.setFont(juce::Font(juce::FontOptions(10.0f, juce::Font::bold)));
    rootNoteLabel.setColour(juce::Label::textColourId, chroma::Theme::textSecondary);
    rootNoteLabel.setJustificationType(juce::Justification::centredRight);
    addAndMakeVisible(rootNoteLabel);

    for (int note = 0; note <= 127; ++note)
        rootNoteBox.addItem(chroma::formatMidiNoteName(note), note + 1);
    rootNoteBox.setTooltip("Reference MIDI note for original sample pitch");
    addAndMakeVisible(rootNoteBox);

    rootNoteAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment>(
        audioProcessor.getAPVTS(), chroma::ParamIDs::rootNote, rootNoteBox);

    tuneKnob.setup(audioProcessor.getAPVTS(), chroma::ParamIDs::tune, "TUNE", chroma::Theme::accentCyan, true);
    outputGainKnob.setup(audioProcessor.getAPVTS(), chroma::ParamIDs::outputGain, "GAIN", chroma::Theme::accentCyan, true);
    addAndMakeVisible(tuneKnob);
    addAndMakeVisible(outputGainKnob);
    addAndMakeVisible(peakMeter);

    // Waveform display
    addAndMakeVisible(waveformDisplay);

    // Region & Loop card
    sampleInKnob.setup(audioProcessor.getAPVTS(), chroma::ParamIDs::sampleIn, "IN", chroma::Theme::accentAmber);
    sampleOutKnob.setup(audioProcessor.getAPVTS(), chroma::ParamIDs::sampleOut, "OUT", chroma::Theme::accentAmber);
    loopXfadeKnob.setup(audioProcessor.getAPVTS(), chroma::ParamIDs::loopCrossfade, "XFADE", chroma::Theme::accentAmber);
    addAndMakeVisible(sampleInKnob);
    addAndMakeVisible(sampleOutKnob);
    addAndMakeVisible(loopXfadeKnob);

    loopButton.setClickingTogglesState(true);
    loopButton.setTooltip("Loop sample continuously between IN and OUT");
    loopButton.setColour(juce::TextButton::buttonOnColourId, chroma::Theme::accentAmber.withAlpha(0.28f));
    loopButton.setColour(juce::TextButton::textColourOnId, chroma::Theme::accentAmber);
    addAndMakeVisible(loopButton);
    loopAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment>(
        audioProcessor.getAPVTS(), chroma::ParamIDs::loopEnabled, loopButton);

    reverseButton.setClickingTogglesState(true);
    reverseButton.setTooltip("Play sample region in reverse");
    reverseButton.setColour(juce::TextButton::buttonOnColourId, chroma::Theme::accentRose.withAlpha(0.28f));
    reverseButton.setColour(juce::TextButton::textColourOnId, chroma::Theme::accentRose);
    addAndMakeVisible(reverseButton);
    reverseAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment>(
        audioProcessor.getAPVTS(), chroma::ParamIDs::reverse, reverseButton);

    resetRegionButton.setTooltip("Reset IN/OUT to 0% - 100%");
    resetRegionButton.onClick = [this]
    {
        if (auto* inP = audioProcessor.getAPVTS().getParameter(chroma::ParamIDs::sampleIn))
            inP->setValueNotifyingHost(0.0f);
        if (auto* outP = audioProcessor.getAPVTS().getParameter(chroma::ParamIDs::sampleOut))
            outP->setValueNotifyingHost(1.0f);
        waveformDisplay.repaint();
    };
    addAndMakeVisible(resetRegionButton);

    // Keep IN <= OUT - 0.002 when dragging knobs
    sampleInKnob.slider.onValueChange = [this]
    {
        const double outVal = sampleOutKnob.slider.getValue();
        if (sampleInKnob.slider.getValue() > outVal - 0.002)
            sampleInKnob.slider.setValue(std::max(0.0, outVal - 0.002), juce::sendNotificationSync);
        waveformDisplay.repaint();
    };
    sampleOutKnob.slider.onValueChange = [this]
    {
        const double inVal = sampleInKnob.slider.getValue();
        if (sampleOutKnob.slider.getValue() < inVal + 0.002)
            sampleOutKnob.slider.setValue(std::min(1.0, inVal + 0.002), juce::sendNotificationSync);
        waveformDisplay.repaint();
    };

    // ADSR card
    addAndMakeVisible(envelopePreview);
    attackKnob.setup(audioProcessor.getAPVTS(), chroma::ParamIDs::attack, "ATTACK", chroma::Theme::accentEmerald);
    decayKnob.setup(audioProcessor.getAPVTS(), chroma::ParamIDs::decay, "DECAY", chroma::Theme::accentEmerald);
    sustainKnob.setup(audioProcessor.getAPVTS(), chroma::ParamIDs::sustain, "SUSTAIN", chroma::Theme::accentEmerald);
    releaseKnob.setup(audioProcessor.getAPVTS(), chroma::ParamIDs::release, "RELEASE", chroma::Theme::accentEmerald);
    addAndMakeVisible(attackKnob);
    addAndMakeVisible(decayKnob);
    addAndMakeVisible(sustainKnob);
    addAndMakeVisible(releaseKnob);

    // Filter card
    filterModeBox.addItem("Off", 1);
    filterModeBox.addItem("Low-Pass", 2);
    filterModeBox.addItem("High-Pass", 3);
    addAndMakeVisible(filterModeBox);
    filterModeAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment>(
        audioProcessor.getAPVTS(), chroma::ParamIDs::filterMode, filterModeBox);

    addAndMakeVisible(filterPreview);
    filterCutoffKnob.setup(audioProcessor.getAPVTS(), chroma::ParamIDs::filterCutoff, "CUTOFF", chroma::Theme::accentRose);
    filterResoKnob.setup(audioProcessor.getAPVTS(), chroma::ParamIDs::filterResonance, "RESO", chroma::Theme::accentRose);
    addAndMakeVisible(filterCutoffKnob);
    addAndMakeVisible(filterResoKnob);

    // Velocity card
    addAndMakeVisible(velocityCurveDisplay);
    velSensitivityKnob.setup(audioProcessor.getAPVTS(), chroma::ParamIDs::velSensitivity, "SENS", chroma::Theme::accentViolet);
    velCurveKnob.setup(audioProcessor.getAPVTS(), chroma::ParamIDs::velCurve, "CURVE", chroma::Theme::accentViolet);
    addAndMakeVisible(velSensitivityKnob);
    addAndMakeVisible(velCurveKnob);

    // Built-in MIDI keyboard
    midiKeyboard.setAvailableRange(36, 96);
    midiKeyboard.setLowestVisibleKey(48);
    midiKeyboard.setKeyWidth(20.0f);
    midiKeyboard.setColour(juce::MidiKeyboardComponent::whiteNoteColourId, juce::Colour(0xffdce2ec));
    midiKeyboard.setColour(juce::MidiKeyboardComponent::blackNoteColourId, juce::Colour(0xff1b2029));
    midiKeyboard.setColour(juce::MidiKeyboardComponent::keySeparatorLineColourId, chroma::Theme::panelBorder);
    midiKeyboard.setColour(juce::MidiKeyboardComponent::mouseOverKeyOverlayColourId, chroma::Theme::accentCyan.withAlpha(0.35f));
    midiKeyboard.setColour(juce::MidiKeyboardComponent::keyDownOverlayColourId, chroma::Theme::accentCyan.withAlpha(0.75f));
    addAndMakeVisible(midiKeyboard);

    refreshSampleDisplay();

    setResizable(true, true);
    setResizeLimits(880, 540, 1500, 900);
    setSize(1060, 620);

    startTimerHz(30);
}

ChromaSamplerAudioProcessorEditor::~ChromaSamplerAudioProcessorEditor()
{
    stopTimer();
    setLookAndFeel(nullptr);
}

void ChromaSamplerAudioProcessorEditor::openSampleChooser()
{
    fileChooser = std::make_unique<juce::FileChooser>(
        "Select an audio sample to load...",
        juce::File::getSpecialLocation(juce::File::userHomeDirectory),
        audioProcessor.getSupportedAudioWildcard());

    const auto chooserFlags = juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles;
    fileChooser->launchAsync(chooserFlags, [this](const juce::FileChooser& chooser)
    {
        const auto file = chooser.getResult();
        if (file.existsAsFile())
            handleSampleFileSelected(file);
    });
}

void ChromaSamplerAudioProcessorEditor::handleSampleFileSelected(const juce::File& file)
{
    juce::String error;
    if (!audioProcessor.loadSampleFromFile(file, error))
    {
        fileInfoLabel.setText(error, juce::dontSendNotification);
        fileInfoLabel.setColour(juce::Label::textColourId, chroma::Theme::accentRed);
        return;
    }

    fileInfoLabel.setColour(juce::Label::textColourId, chroma::Theme::textSecondary);
    refreshSampleDisplay();
}

void ChromaSamplerAudioProcessorEditor::refreshSampleDisplay()
{
    lastObservedSampleCounter = audioProcessor.getSampleChangeCounter();
    auto sample = audioProcessor.getCurrentSample();
    waveformDisplay.setSample(sample);

    if (sample && sample->isValid())
        fileInfoLabel.setText(sample->displayName, juce::dontSendNotification);
    else
        fileInfoLabel.setText("No sample loaded", juce::dontSendNotification);
}

void ChromaSamplerAudioProcessorEditor::timerCallback()
{
    // Sync sample if loaded asynchronously or via DAW state restore
    if (audioProcessor.getSampleChangeCounter() != lastObservedSampleCounter)
        refreshSampleDisplay();

    // Update live playhead and stereo peak meter
    const auto& eng = audioProcessor.getEngine();
    waveformDisplay.setPlayheadNormalized(eng.getPlayheadNormalized());
    peakMeter.setLevels(eng.getPeakLevelLeft(), eng.getPeakLevelRight());

    // Update waveform if IN/OUT/Loop/Crossfade/Reverse changed
    const auto params = audioProcessor.readCurrentParameters();
    if (std::abs(params.sampleIn - lastObservedIn) > 0.0002f
        || std::abs(params.sampleOut - lastObservedOut) > 0.0002f
        || std::abs(params.loopCrossfade - lastObservedXfade) > 0.0005f
        || params.loopEnabled != lastObservedLoop
        || params.reverse != lastObservedReverse)
    {
        lastObservedIn = params.sampleIn;
        lastObservedOut = params.sampleOut;
        lastObservedXfade = params.loopCrossfade;
        lastObservedLoop = params.loopEnabled;
        lastObservedReverse = params.reverse;
        loopXfadeKnob.setAlpha(params.loopEnabled ? 1.0f : 0.45f);
        waveformDisplay.repaint();
    }

    // Update ADSR, Filter, and Velocity visualizers
    envelopePreview.setParameters(params.attack, params.decay, params.sustain, params.release);
    filterPreview.setParameters(params.filterMode, params.filterCutoff, params.filterResonance);
    velocityCurveDisplay.setParameters(params.velSensitivity, params.velCurve);

    const float filterKnobAlpha = (params.filterMode == chroma::FilterMode::Off) ? 0.45f : 1.0f;
    filterCutoffKnob.setAlpha(filterKnobAlpha);
    filterResoKnob.setAlpha(filterKnobAlpha);

    const uint32_t velCounter = eng.getLastVelocityCounter();
    if (velCounter != lastObservedVelCounter)
    {
        lastObservedVelCounter = velCounter;
        velocityCurveDisplay.triggerVelocityHit(eng.getLastVelocity());
    }
    else
    {
        velocityCurveDisplay.decayHitAnimation();
    }

    // Periodically clean up retired sample buffers on the message thread
    if (++gcTickCounter >= 30)
    {
        gcTickCounter = 0;
        audioProcessor.garbageCollectRetiredSamples();
    }
}

void ChromaSamplerAudioProcessorEditor::paint(juce::Graphics& g)
{
    g.fillAll(chroma::Theme::background);

    // Header bar backdrop
    g.setColour(chroma::Theme::panel);
    g.fillRoundedRectangle(headerBounds.toFloat(), 8.0f);
    g.setColour(chroma::Theme::panelBorder);
    g.drawRoundedRectangle(headerBounds.toFloat().reduced(0.5f), 8.0f, 1.0f);

    // Draw section cards
    auto drawCard = [&](const juce::Rectangle<int>& card, const juce::String& title, juce::Colour accent)
    {
        const auto rf = card.toFloat();
        g.setColour(chroma::Theme::panel);
        g.fillRoundedRectangle(rf, 8.0f);

        // Top accent bar
        g.setColour(accent);
        g.fillRoundedRectangle(rf.getX() + 10.0f, rf.getY() + 8.0f, 3.0f, 14.0f, 1.5f);

        g.setColour(chroma::Theme::textPrimary);
        g.setFont(juce::Font(juce::FontOptions(11.5f, juce::Font::bold)));
        g.drawText(title, card.getX() + 20, card.getY() + 5, card.getWidth() - 28, 20,
                   juce::Justification::centredLeft, false);

        g.setColour(chroma::Theme::panelBorder);
        g.drawRoundedRectangle(rf.reduced(0.5f), 8.0f, 1.0f);
    };

    drawCard(regionCardBounds, "REGION & LOOP", chroma::Theme::accentAmber);
    drawCard(adsrCardBounds, "ENVELOPE (ADSR)", chroma::Theme::accentEmerald);
    drawCard(filterCardBounds, "FILTER", chroma::Theme::accentRose);
    drawCard(velocityCardBounds, "VELOCITY", chroma::Theme::accentViolet);
}

void ChromaSamplerAudioProcessorEditor::resized()
{
    constexpr int pad = 10;
    auto area = getLocalBounds().reduced(pad);

    // 1. Header bar
    headerBounds = area.removeFromTop(60);
    {
        auto h = headerBounds.reduced(10, 5);

        auto titleCol = h.removeFromLeft(250);
        titleLabel.setBounds(titleCol.removeFromTop(24));
        fileInfoLabel.setBounds(titleCol);

        peakMeter.setBounds(h.removeFromRight(18).reduced(0, 4));
        h.removeFromRight(8);
        outputGainKnob.setBounds(h.removeFromRight(64));
        h.removeFromRight(4);
        tuneKnob.setBounds(h.removeFromRight(64));
        h.removeFromRight(12);

        auto rootCol = h.removeFromRight(118);
        rootNoteLabel.setBounds(rootCol.removeFromLeft(40));
        rootNoteBox.setBounds(rootCol.reduced(4, 10));
        h.removeFromRight(10);

        loadButton.setBounds(h.removeFromRight(112).reduced(0, 10));
    }

    area.removeFromTop(pad);

    // 4. Reserve bottom MIDI keyboard
    auto keyboardArea = area.removeFromBottom(62);
    midiKeyboard.setBounds(keyboardArea);
    area.removeFromBottom(pad);

    // 2. Waveform display (~46% of remaining height)
    const int waveHeight = std::max(168, static_cast<int>(area.getHeight() * 0.46f));
    waveformDisplay.setBounds(area.removeFromTop(waveHeight));
    area.removeFromTop(pad);

    // 3. Bottom control deck: 4 balanced cards
    const int totalW = area.getWidth() - pad * 3;
    const int regionW   = static_cast<int>(totalW * 0.25f);
    const int adsrW     = static_cast<int>(totalW * 0.31f);
    const int filterW   = static_cast<int>(totalW * 0.22f);

    regionCardBounds = area.removeFromLeft(regionW);
    area.removeFromLeft(pad);
    adsrCardBounds = area.removeFromLeft(adsrW);
    area.removeFromLeft(pad);
    filterCardBounds = area.removeFromLeft(filterW);
    area.removeFromLeft(pad);
    velocityCardBounds = area;

    // Card 1: Region & Loop
    {
        auto inner = regionCardBounds.reduced(8).withTrimmedTop(24);
        auto toggleRow = inner.removeFromTop(26);
        const int btnW = (toggleRow.getWidth() - 8) / 3;
        loopButton.setBounds(toggleRow.removeFromLeft(btnW));
        toggleRow.removeFromLeft(4);
        reverseButton.setBounds(toggleRow.removeFromLeft(btnW));
        toggleRow.removeFromLeft(4);
        resetRegionButton.setBounds(toggleRow);

        inner.removeFromTop(10);
        const int knobW = inner.getWidth() / 3;
        sampleInKnob.setBounds(inner.removeFromLeft(knobW).reduced(2));
        sampleOutKnob.setBounds(inner.removeFromLeft(knobW).reduced(2));
        loopXfadeKnob.setBounds(inner.reduced(2));
    }

    // Card 2: ADSR
    {
        auto inner = adsrCardBounds.reduced(8).withTrimmedTop(24);
        const int previewH = std::max(46, static_cast<int>(inner.getHeight() * 0.36f));
        envelopePreview.setBounds(inner.removeFromTop(previewH));
        inner.removeFromTop(8);

        const int knobW = inner.getWidth() / 4;
        attackKnob.setBounds(inner.removeFromLeft(knobW).reduced(1));
        decayKnob.setBounds(inner.removeFromLeft(knobW).reduced(1));
        sustainKnob.setBounds(inner.removeFromLeft(knobW).reduced(1));
        releaseKnob.setBounds(inner.reduced(1));
    }

    // Card 3: Filter
    {
        // Place filter mode selector in the card's top-right header area
        filterModeBox.setBounds(filterCardBounds.getRight() - 102, filterCardBounds.getY() + 4, 94, 21);

        auto inner = filterCardBounds.reduced(8).withTrimmedTop(24);
        const int previewH = std::max(46, static_cast<int>(inner.getHeight() * 0.36f));
        filterPreview.setBounds(inner.removeFromTop(previewH));
        inner.removeFromTop(8);

        const int knobW = inner.getWidth() / 2;
        filterCutoffKnob.setBounds(inner.removeFromLeft(knobW).reduced(2));
        filterResoKnob.setBounds(inner.reduced(2));
    }

    // Card 4: Velocity
    {
        auto inner = velocityCardBounds.reduced(8).withTrimmedTop(24);
        const int previewH = std::max(46, static_cast<int>(inner.getHeight() * 0.36f));
        velocityCurveDisplay.setBounds(inner.removeFromTop(previewH));
        inner.removeFromTop(8);

        const int knobW = inner.getWidth() / 2;
        velSensitivityKnob.setBounds(inner.removeFromLeft(knobW).reduced(2));
        velCurveKnob.setBounds(inner.reduced(2));
    }
}
