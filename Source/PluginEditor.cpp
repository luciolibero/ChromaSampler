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
      keyzoneBar(
          [this](int zoneIdx) { audioProcessor.selectZone(zoneIdx); refreshSampleDisplay(); },
          [this](int zoneIdx, int lo, int hi) { audioProcessor.setZoneRange(zoneIdx, lo, hi); refreshSampleDisplay(); }),
      midiKeyboard(p.getKeyboardState(), juce::MidiKeyboardComponent::horizontalKeyboard)
{
    setLookAndFeel(&lookAndFeel);

    // Header
    titleLabel.setText("CHROMA SAMPLER", juce::dontSendNotification);
    titleLabel.setFont(juce::Font(juce::FontOptions(16.0f, juce::Font::bold)));
    titleLabel.setColour(juce::Label::textColourId, chroma::Theme::textPrimary);
    addAndMakeVisible(titleLabel);

    creditLabel.setText("Lucio Ardito - Marco Bertoni", juce::dontSendNotification);
    creditLabel.setFont(juce::Font(juce::FontOptions(11.0f, juce::Font::bold)));
    creditLabel.setColour(juce::Label::textColourId, chroma::Theme::accentAmber);
    addAndMakeVisible(creditLabel);

    fileInfoLabel.setText("No sample loaded", juce::dontSendNotification);
    fileInfoLabel.setFont(juce::Font(juce::FontOptions(11.5f)));
    fileInfoLabel.setColour(juce::Label::textColourId, chroma::Theme::textSecondary);
    fileInfoLabel.setJustificationType(juce::Justification::centredLeft);
    addAndMakeVisible(fileInfoLabel);

    loadButton.onClick = [this] { openSampleChooser(); };
    addAndMakeVisible(loadButton);

    saveSetButton.setTooltip("Save complete multi-zone schema & settings (.chromaset)");
    saveSetButton.onClick = [this] { openSaveSetChooser(); };
    addAndMakeVisible(saveSetButton);

    loadSetButton.setTooltip("Load saved multi-zone schema (.chromaset)");
    loadSetButton.onClick = [this] { openLoadSetChooser(); };
    addAndMakeVisible(loadSetButton);

    rootNoteLabel.setFont(juce::Font(juce::FontOptions(10.0f, juce::Font::bold)));
    rootNoteLabel.setColour(juce::Label::textColourId, chroma::Theme::textSecondary);
    rootNoteLabel.setJustificationType(juce::Justification::centredRight);
    addAndMakeVisible(rootNoteLabel);

    for (int note = 0; note <= 127; ++note)
    {
        const auto name = chroma::formatMidiNoteName(note);
        rootNoteBox.addItem(name, note + 1);
        lowNoteBox.addItem(name + " (" + juce::String(note) + ")", note + 1);
        highNoteBox.addItem(name + " (" + juce::String(note) + ")", note + 1);
    }
    rootNoteBox.setTooltip("Reference MIDI note for original pitch of the selected zone");
    addAndMakeVisible(rootNoteBox);

    rootNoteAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment>(
        audioProcessor.getAPVTS(), chroma::ParamIDs::rootNote, rootNoteBox);

    tuneKnob.setup(audioProcessor.getAPVTS(), chroma::ParamIDs::tune, "TUNE", chroma::Theme::accentCyan, true);
    outputGainKnob.setup(audioProcessor.getAPVTS(), chroma::ParamIDs::outputGain, "GAIN", chroma::Theme::accentCyan, true);
    addAndMakeVisible(tuneKnob);
    addAndMakeVisible(outputGainKnob);
    addAndMakeVisible(peakMeter);

    // Multi-Zone toolbar
    auto styleMiniLabel = [](juce::Label& l)
    {
        l.setFont(juce::Font(juce::FontOptions(10.0f, juce::Font::bold)));
        l.setColour(juce::Label::textColourId, chroma::Theme::textSecondary);
        l.setJustificationType(juce::Justification::centredRight);
    };
    styleMiniLabel(zoneLabel);
    styleMiniLabel(lowNoteLabel);
    styleMiniLabel(highNoteLabel);
    styleMiniLabel(zoneVolLabel);
    addAndMakeVisible(zoneLabel);
    addAndMakeVisible(lowNoteLabel);
    addAndMakeVisible(highNoteLabel);
    addAndMakeVisible(zoneVolLabel);

    zoneSelectorBox.onChange = [this]
    {
        if (isUpdatingZoneUi) return;
        const int idx = zoneSelectorBox.getSelectedItemIndex();
        if (idx >= 0)
        {
            audioProcessor.selectZone(idx);
            refreshSampleDisplay();
        }
    };
    addAndMakeVisible(zoneSelectorBox);

    addZoneButton.setTooltip("Add a new sample keyzone with its own note range");
    addZoneButton.onClick = [this]
    {
        audioProcessor.addZone();
        refreshSampleDisplay();
    };
    addAndMakeVisible(addZoneButton);

    removeZoneButton.setTooltip("Remove currently selected zone");
    removeZoneButton.onClick = [this]
    {
        audioProcessor.removeZone(audioProcessor.getSelectedZoneIndex());
        refreshSampleDisplay();
    };
    addAndMakeVisible(removeZoneButton);

    lowNoteBox.setTooltip("Lowest MIDI note that triggers the selected zone");
    lowNoteBox.onChange = [this]
    {
        if (isUpdatingZoneUi) return;
        const int lo = lowNoteBox.getSelectedId() - 1;
        const int hi = std::max(lo, highNoteBox.getSelectedId() - 1);
        audioProcessor.setZoneRange(audioProcessor.getSelectedZoneIndex(), lo, hi);
        refreshSampleDisplay();
    };
    addAndMakeVisible(lowNoteBox);

    highNoteBox.setTooltip("Highest MIDI note that triggers the selected zone");
    highNoteBox.onChange = [this]
    {
        if (isUpdatingZoneUi) return;
        const int hi = highNoteBox.getSelectedId() - 1;
        const int lo = std::min(hi, lowNoteBox.getSelectedId() - 1);
        audioProcessor.setZoneRange(audioProcessor.getSelectedZoneIndex(), lo, hi);
        refreshSampleDisplay();
    };
    addAndMakeVisible(highNoteBox);

    zoneVolSlider.setSliderStyle(juce::Slider::LinearHorizontal);
    zoneVolSlider.setTextBoxStyle(juce::Slider::TextBoxRight, false, 48, 18);
    zoneVolSlider.setRange(-24.0, 12.0, 0.1);
    zoneVolSlider.setTextValueSuffix(" dB");
    zoneVolSlider.setDoubleClickReturnValue(true, 0.0);
    zoneVolSlider.onValueChange = [this]
    {
        if (isUpdatingZoneUi) return;
        audioProcessor.setZoneGainDb(audioProcessor.getSelectedZoneIndex(),
                                     static_cast<float>(zoneVolSlider.getValue()));
    };
    addAndMakeVisible(zoneVolSlider);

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

    // Keyzone visual bar + MIDI keyboard
    keyzoneBar.setDisplayRange(36, 96);
    addAndMakeVisible(keyzoneBar);

    midiKeyboard.setAvailableRange(36, 96);
    midiKeyboard.setLowestVisibleKey(36);
    midiKeyboard.setKeyWidth(18.0f);
    midiKeyboard.setColour(juce::MidiKeyboardComponent::whiteNoteColourId, juce::Colour(0xffdce2ec));
    midiKeyboard.setColour(juce::MidiKeyboardComponent::blackNoteColourId, juce::Colour(0xff1b2029));
    midiKeyboard.setColour(juce::MidiKeyboardComponent::keySeparatorLineColourId, chroma::Theme::panelBorder);
    midiKeyboard.setColour(juce::MidiKeyboardComponent::mouseOverKeyOverlayColourId, chroma::Theme::accentCyan.withAlpha(0.35f));
    midiKeyboard.setColour(juce::MidiKeyboardComponent::keyDownOverlayColourId, chroma::Theme::accentCyan.withAlpha(0.75f));
    addAndMakeVisible(midiKeyboard);

    refreshSampleDisplay();

    setResizable(true, true);
    setResizeLimits(920, 600, 1540, 940);
    setSize(1080, 680);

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
        "Select an audio sample for the selected zone...",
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

void ChromaSamplerAudioProcessorEditor::openSaveSetChooser()
{
    fileChooser = std::make_unique<juce::FileChooser>(
        "Salva Set ChromaSampler...",
        juce::File::getSpecialLocation(juce::File::userDocumentsDirectory).getChildFile("MySet.chromaset"),
        "*.chromaset");

    const auto chooserFlags = juce::FileBrowserComponent::saveMode
                            | juce::FileBrowserComponent::canSelectFiles
                            | juce::FileBrowserComponent::warnAboutOverwriting;
    fileChooser->launchAsync(chooserFlags, [this](const juce::FileChooser& chooser)
    {
        auto file = chooser.getResult();
        if (file == juce::File())
            return;

        if (!file.hasFileExtension(".chromaset"))
            file = file.withFileExtension(".chromaset");

        juce::String err;
        if (audioProcessor.saveSetToFile(file, err))
        {
            fileInfoLabel.setColour(juce::Label::textColourId, chroma::Theme::accentEmerald);
            fileInfoLabel.setText("Set salvato: " + file.getFileName(), juce::dontSendNotification);
        }
        else
        {
            fileInfoLabel.setColour(juce::Label::textColourId, chroma::Theme::accentRed);
            fileInfoLabel.setText(err, juce::dontSendNotification);
        }
    });
}

void ChromaSamplerAudioProcessorEditor::openLoadSetChooser()
{
    fileChooser = std::make_unique<juce::FileChooser>(
        "Carica Set ChromaSampler...",
        juce::File::getSpecialLocation(juce::File::userDocumentsDirectory),
        "*.chromaset;*.json");

    const auto chooserFlags = juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles;
    fileChooser->launchAsync(chooserFlags, [this](const juce::FileChooser& chooser)
    {
        const auto file = chooser.getResult();
        if (!file.existsAsFile())
            return;

        juce::String err;
        if (audioProcessor.loadSetFromFile(file, err))
        {
            refreshSampleDisplay();
            fileInfoLabel.setColour(juce::Label::textColourId, chroma::Theme::accentEmerald);
            fileInfoLabel.setText("Set caricato: " + file.getFileName(), juce::dontSendNotification);
        }
        else
        {
            fileInfoLabel.setColour(juce::Label::textColourId, chroma::Theme::accentRed);
            fileInfoLabel.setText(err, juce::dontSendNotification);
        }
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
    auto zones = audioProcessor.getZonesSnapshot();
    const int selIdx = audioProcessor.getSelectedZoneIndex();

    isUpdatingZoneUi = true;
    zoneSelectorBox.clear(juce::dontSendNotification);
    if (zones)
    {
        for (size_t i = 0; i < zones->size(); ++i)
        {
            const auto& z = (*zones)[i];
            const juce::String label = "Z" + juce::String(i + 1) + ": " + z.name
                + " [" + chroma::formatMidiNoteName(z.lowNote) + " - " + chroma::formatMidiNoteName(z.highNote) + "]";
            zoneSelectorBox.addItem(label, static_cast<int>(i) + 1);
        }

        if (selIdx >= 0 && selIdx < static_cast<int>(zones->size()))
        {
            const auto& z = (*zones)[static_cast<size_t>(selIdx)];
            zoneSelectorBox.setSelectedId(selIdx + 1, juce::dontSendNotification);
            lowNoteBox.setSelectedId(z.lowNote + 1, juce::dontSendNotification);
            highNoteBox.setSelectedId(z.highNote + 1, juce::dontSendNotification);
            zoneVolSlider.setValue(z.gainDb, juce::dontSendNotification);

            waveformDisplay.setSample(z.sample);
            if (z.sample && z.sample->isValid())
                fileInfoLabel.setText("Z" + juce::String(selIdx + 1) + " • " + z.sample->displayName, juce::dontSendNotification);
            else
                fileInfoLabel.setText("Z" + juce::String(selIdx + 1) + " • No sample loaded", juce::dontSendNotification);
        }

        removeZoneButton.setEnabled(zones->size() > 1);
        addZoneButton.setEnabled(static_cast<int>(zones->size()) < ChromaSamplerAudioProcessor::kMaxZones);
    }
    keyzoneBar.setZones(zones, selIdx);
    isUpdatingZoneUi = false;
}

void ChromaSamplerAudioProcessorEditor::timerCallback()
{
    if (audioProcessor.getSampleChangeCounter() != lastObservedSampleCounter)
        refreshSampleDisplay();

    const auto& eng = audioProcessor.getEngine();
    waveformDisplay.setPlayheadNormalized(eng.getPlayheadNormalized());
    peakMeter.setLevels(eng.getPeakLevelLeft(), eng.getPeakLevelRight());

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

    if (++gcTickCounter >= 30)
    {
        gcTickCounter = 0;
        audioProcessor.garbageCollectRetiredSamples();
    }
}

void ChromaSamplerAudioProcessorEditor::paint(juce::Graphics& g)
{
    g.fillAll(chroma::Theme::background);

    // Header & Zone bar backdrops
    for (const auto& box : { headerBounds, zoneBarBounds })
    {
        g.setColour(chroma::Theme::panel);
        g.fillRoundedRectangle(box.toFloat(), 8.0f);
        g.setColour(chroma::Theme::panelBorder);
        g.drawRoundedRectangle(box.toFloat().reduced(0.5f), 8.0f, 1.0f);
    }

    auto drawCard = [&](const juce::Rectangle<int>& card, const juce::String& title, juce::Colour accent)
    {
        const auto rf = card.toFloat();
        g.setColour(chroma::Theme::panel);
        g.fillRoundedRectangle(rf, 8.0f);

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
    constexpr int pad = 8;
    auto area = getLocalBounds().reduced(10);

    // 1. Header bar
    headerBounds = area.removeFromTop(64);
    {
        auto h = headerBounds.reduced(10, 4);

        auto titleCol = h.removeFromLeft(250);
        titleLabel.setBounds(titleCol.removeFromTop(20));
        creditLabel.setBounds(titleCol.removeFromTop(16));
        fileInfoLabel.setBounds(titleCol);

        peakMeter.setBounds(h.removeFromRight(18).reduced(0, 4));
        h.removeFromRight(6);
        outputGainKnob.setBounds(h.removeFromRight(60));
        h.removeFromRight(4);
        tuneKnob.setBounds(h.removeFromRight(60));
        h.removeFromRight(8);

        auto rootCol = h.removeFromRight(108);
        rootNoteLabel.setBounds(rootCol.removeFromLeft(36));
        rootNoteBox.setBounds(rootCol.reduced(3, 12));
        h.removeFromRight(8);

        loadSetButton.setBounds(h.removeFromRight(72).reduced(0, 12));
        h.removeFromRight(4);
        saveSetButton.setBounds(h.removeFromRight(72).reduced(0, 12));
        h.removeFromRight(6);
        loadButton.setBounds(h.removeFromRight(96).reduced(0, 12));
    }

    area.removeFromTop(pad);

    // 2. Multi-Zone Toolbar
    zoneBarBounds = area.removeFromTop(36);
    {
        auto z = zoneBarBounds.reduced(8, 5);
        zoneLabel.setBounds(z.removeFromLeft(38));
        z.removeFromLeft(4);
        zoneSelectorBox.setBounds(z.removeFromLeft(240));
        z.removeFromLeft(6);
        addZoneButton.setBounds(z.removeFromLeft(88));
        z.removeFromLeft(4);
        removeZoneButton.setBounds(z.removeFromLeft(42));

        // Right-aligned range & zone volume controls
        zoneVolSlider.setBounds(z.removeFromRight(130));
        zoneVolLabel.setBounds(z.removeFromRight(44));
        z.removeFromRight(8);
        highNoteBox.setBounds(z.removeFromRight(92));
        highNoteLabel.setBounds(z.removeFromRight(36));
        z.removeFromRight(8);
        lowNoteBox.setBounds(z.removeFromRight(92));
        lowNoteLabel.setBounds(z.removeFromRight(34));
    }

    area.removeFromTop(pad);

    // 5. Reserve bottom MIDI keyboard + KeyzoneBar right above it
    auto keyboardArea = area.removeFromBottom(58);
    midiKeyboard.setBounds(keyboardArea);
    area.removeFromBottom(4);
    keyzoneBar.setBounds(area.removeFromBottom(24));
    area.removeFromBottom(pad);

    // 3. Waveform display (~46% of remaining height)
    const int waveHeight = std::max(160, static_cast<int>(area.getHeight() * 0.45f));
    waveformDisplay.setBounds(area.removeFromTop(waveHeight));
    area.removeFromTop(pad);

    // 4. Bottom control deck: 4 balanced cards
    const int totalW = area.getWidth() - pad * 3;
    const int regionW = static_cast<int>(totalW * 0.25f);
    const int adsrW   = static_cast<int>(totalW * 0.31f);
    const int filterW = static_cast<int>(totalW * 0.22f);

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

        inner.removeFromTop(8);
        const int knobW = inner.getWidth() / 3;
        sampleInKnob.setBounds(inner.removeFromLeft(knobW).reduced(2));
        sampleOutKnob.setBounds(inner.removeFromLeft(knobW).reduced(2));
        loopXfadeKnob.setBounds(inner.reduced(2));
    }

    // Card 2: ADSR
    {
        auto inner = adsrCardBounds.reduced(8).withTrimmedTop(24);
        const int previewH = std::max(44, static_cast<int>(inner.getHeight() * 0.36f));
        envelopePreview.setBounds(inner.removeFromTop(previewH));
        inner.removeFromTop(6);

        const int knobW = inner.getWidth() / 4;
        attackKnob.setBounds(inner.removeFromLeft(knobW).reduced(1));
        decayKnob.setBounds(inner.removeFromLeft(knobW).reduced(1));
        sustainKnob.setBounds(inner.removeFromLeft(knobW).reduced(1));
        releaseKnob.setBounds(inner.reduced(1));
    }

    // Card 3: Filter
    {
        filterModeBox.setBounds(filterCardBounds.getRight() - 102, filterCardBounds.getY() + 4, 94, 21);

        auto inner = filterCardBounds.reduced(8).withTrimmedTop(24);
        const int previewH = std::max(44, static_cast<int>(inner.getHeight() * 0.36f));
        filterPreview.setBounds(inner.removeFromTop(previewH));
        inner.removeFromTop(6);

        const int knobW = inner.getWidth() / 2;
        filterCutoffKnob.setBounds(inner.removeFromLeft(knobW).reduced(2));
        filterResoKnob.setBounds(inner.reduced(2));
    }

    // Card 4: Velocity
    {
        auto inner = velocityCardBounds.reduced(8).withTrimmedTop(24);
        const int previewH = std::max(44, static_cast<int>(inner.getHeight() * 0.36f));
        velocityCurveDisplay.setBounds(inner.removeFromTop(previewH));
        inner.removeFromTop(6);

        const int knobW = inner.getWidth() / 2;
        velSensitivityKnob.setBounds(inner.removeFromLeft(knobW).reduced(2));
        velCurveKnob.setBounds(inner.reduced(2));
    }
}
