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
void ChromaSamplerAudioProcessorEditor::MemoryGauge::setMemoryUsage(size_t usedBytes,
                                                                    size_t budgetBytes,
                                                                    float pulsePhase)
{
    const bool saturated = (budgetBytes > 0)
        && (static_cast<float>(usedBytes) / static_cast<float>(budgetBytes) >= ChromaSamplerAudioProcessor::kMemorySaturatedRatio);

    if (usedBytes != used || budgetBytes != budget || saturated)
    {
        used = usedBytes;
        budget = std::max<size_t>(1, budgetBytes);
        pulse = pulsePhase;
        repaint();
    }
}

void ChromaSamplerAudioProcessorEditor::MemoryGauge::paint(juce::Graphics& g)
{
    const auto bounds = getLocalBounds().toFloat();
    const float ratio = static_cast<float>(used) / static_cast<float>(budget);
    const float clamped = std::clamp(ratio, 0.0f, 1.0f);
    const bool isWarn = ratio >= ChromaSamplerAudioProcessor::kMemoryWarnRatio;
    const bool isSat  = ratio >= ChromaSamplerAudioProcessor::kMemorySaturatedRatio;

    const float usedMb   = static_cast<float>(used) / (1024.0f * 1024.0f);
    const float budgetMb = static_cast<float>(budget) / (1024.0f * 1024.0f);

    const float pulseGlow = isSat ? (0.55f + 0.45f * std::sin(pulse)) : 1.0f;
    const auto accent = isSat ? chroma::Theme::accentRed
                              : (isWarn ? chroma::Theme::accentAmber : chroma::Theme::accentEmerald);

    g.setColour(isSat ? chroma::Theme::accentRed.withAlpha(0.18f * pulseGlow) : chroma::Theme::background);
    g.fillRoundedRectangle(bounds, 5.0f);
    g.setColour(isSat ? chroma::Theme::accentRed.withAlpha(0.85f * pulseGlow) : chroma::Theme::panelBorder);
    g.drawRoundedRectangle(bounds.reduced(0.5f), 5.0f, isSat ? 1.5f : 1.0f);

    auto inner = bounds.reduced(6.0f, 3.0f);
    auto barArea = inner.removeFromBottom(6.0f);

    g.setColour(chroma::Theme::panelHeader);
    g.fillRoundedRectangle(barArea, 3.0f);
    if (clamped > 0.002f)
    {
        g.setColour(accent);
        g.fillRoundedRectangle(barArea.withWidth(std::max(4.0f, barArea.getWidth() * clamped)), 3.0f);
    }

    juce::String statusText;
    if (isSat)
        statusText = "MEMORIA SATURA! " + juce::String(usedMb, 1) + "/" + juce::String(budgetMb, 0) + " MB";
    else if (isWarn)
        statusText = "RAM ALTA: " + juce::String(usedMb, 1) + "/" + juce::String(budgetMb, 0) + " MB";
    else
        statusText = "RAM: " + juce::String(usedMb, 1) + " / " + juce::String(budgetMb, 0) + " MB";

    g.setColour(isSat ? chroma::Theme::accentRed : (isWarn ? chroma::Theme::accentAmber : chroma::Theme::textSecondary));
    g.setFont(juce::Font(juce::FontOptions(10.0f, isSat || isWarn ? juce::Font::bold : juce::Font::plain)));
    g.drawText(statusText, inner, juce::Justification::centredLeft, true);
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

    creditLabel.setText("CQLab", juce::dontSendNotification);
    creditLabel.setFont(juce::Font(juce::FontOptions(11.0f, juce::Font::bold)));
    creditLabel.setColour(juce::Label::textColourId, chroma::Theme::accentAmber);
    addAndMakeVisible(creditLabel);

    kofiButton.setTooltip("Supporta CQLab su Ko-fi (https://ko-fi.com/lucio54341)");
    kofiButton.setMouseCursor(juce::MouseCursor::PointingHandCursor);
    kofiButton.setColour(juce::TextButton::buttonColourId, juce::Colour(0x33FF5E5B));
    kofiButton.setColour(juce::TextButton::buttonOnColourId, juce::Colour(0x55FF5E5B));
    kofiButton.setColour(juce::TextButton::textColourOffId, juce::Colour(0xFFFF8582));
    kofiButton.setColour(juce::TextButton::textColourOnId, juce::Colour(0xFFFFB3B1));
    kofiButton.onClick = []
    {
        juce::URL("https://ko-fi.com/lucio54341").launchInDefaultBrowser();
    };
    addAndMakeVisible(kofiButton);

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

    resetAllButton.setTooltip("Riporta al default tutte le impostazioni, i filtri, le zone e il routing MIDI");
    resetAllButton.setColour(juce::TextButton::buttonColourId, chroma::Theme::accentAmber.withAlpha(0.18f));
    resetAllButton.setColour(juce::TextButton::textColourOffId, chroma::Theme::accentAmber);
    resetAllButton.onClick = [this]
    {
        auto safeThis = juce::Component::SafePointer<ChromaSamplerAudioProcessorEditor>(this);
        juce::AlertWindow::showOkCancelBox(
            juce::MessageBoxIconType::QuestionIcon,
            "Ripristina Default",
            "Vuoi riportare tutte le impostazioni, i filtri, le zone e il routing MIDI ai valori predefiniti?",
            "Ripristina",
            "Annulla",
            this,
            juce::ModalCallbackFunction::create([safeThis](int result)
            {
                if (result == 0 || safeThis == nullptr)
                    return;
                safeThis->audioProcessor.resetAllToDefaults();
                safeThis->waveformDisplay.resetZoom();
                safeThis->midiKeyboard.setLowestVisibleKey(24);
                safeThis->lastObservedLowestKey = -1;
                safeThis->refreshMidiDeviceLists();
                safeThis->refreshSampleDisplay();
                safeThis->fileInfoLabel.setColour(juce::Label::textColourId, chroma::Theme::accentAmber);
                safeThis->fileInfoLabel.setText("Impostazioni ripristinate al default", juce::dontSendNotification);
            }));
    };
    addAndMakeVisible(resetAllButton);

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

    // Multi-Zone & MIDI strip labels
    auto styleMiniLabel = [](juce::Label& l)
    {
        l.setFont(juce::Font(juce::FontOptions(10.0f, juce::Font::bold)));
        l.setColour(juce::Label::textColourId, chroma::Theme::textSecondary);
        l.setJustificationType(juce::Justification::centredRight);
    };
    styleMiniLabel(midiInLabel);
    styleMiniLabel(midiOutLabel);
    styleMiniLabel(zoneLabel);
    styleMiniLabel(lowNoteLabel);
    styleMiniLabel(highNoteLabel);
    styleMiniLabel(zoneVolLabel);
    styleMiniLabel(zoneModeLabel);
    styleMiniLabel(zoneMidiPortLabel);
    styleMiniLabel(zoneMidiChLabel);
    styleMiniLabel(zoneMidiTranspLabel);
    styleMiniLabel(zoneMidiPcLabel);
    addAndMakeVisible(midiInLabel);
    addAndMakeVisible(midiOutLabel);
    addAndMakeVisible(zoneLabel);
    addAndMakeVisible(lowNoteLabel);
    addAndMakeVisible(highNoteLabel);
    addAndMakeVisible(zoneVolLabel);
    addAndMakeVisible(zoneModeLabel);
    addAndMakeVisible(zoneMidiPortLabel);
    addAndMakeVisible(zoneMidiChLabel);
    addAndMakeVisible(zoneMidiTranspLabel);
    addAndMakeVisible(zoneMidiPcLabel);

    midiInBox.setTooltip("Scegli il controller MIDI in ingresso (oppure Host DAW)");
    midiInBox.onChange = [this]
    {
        if (isUpdatingMidiUi) return;
        const int idx = midiInBox.getSelectedItemIndex();
        if (idx <= 0)
            audioProcessor.selectMidiInputDevice({});
        else if (idx - 1 < cachedMidiInputs.size())
            audioProcessor.selectMidiInputDevice(cachedMidiInputs[idx - 1].identifier);
    };
    addAndMakeVisible(midiInBox);

    midiOutBox.setTooltip("Apparecchio MIDI OUT globale (default usato dalle zone impostate su Globale)");
    midiOutBox.onChange = [this]
    {
        if (isUpdatingMidiUi) return;
        const int idx = midiOutBox.getSelectedItemIndex();
        if (idx <= 0)
            audioProcessor.selectMidiOutputDevice({});
        else if (idx - 1 < cachedMidiOutputs.size())
            audioProcessor.selectMidiOutputDevice(cachedMidiOutputs[idx - 1].identifier);
        refreshSampleDisplay();
    };
    addAndMakeVisible(midiOutBox);

    refreshMidiButton.setTooltip("Aggiorna elenco periferiche MIDI collegate");
    refreshMidiButton.onClick = [this]
    {
        audioProcessor.refreshPerZoneMidiPorts();
        refreshMidiDeviceLists();
        refreshSampleDisplay();
    };
    addAndMakeVisible(refreshMidiButton);

    panicButton.setTooltip("PANIC: silenzia subito tutte le voci audio e invia Sustain Off + All Notes Off su tutte le porte MIDI OUT");
    panicButton.setColour(juce::TextButton::buttonColourId, chroma::Theme::accentRed.withAlpha(0.24f));
    panicButton.setColour(juce::TextButton::textColourOffId, juce::Colour(0xfffecaca));
    panicButton.onClick = [this] { audioProcessor.triggerPanic(); };
    addAndMakeVisible(panicButton);

    memoryGauge.setTooltip("Memoria RAM campioni caricati (avviso >= 70%, MEMORIA SATURA >= 90%)");
    addAndMakeVisible(memoryGauge);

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

    // Per-zone MIDI OUT routing row
    zoneModeBox.addItem("Solo Audio", 1);
    zoneModeBox.addItem("Solo MIDI", 2);
    zoneModeBox.addItem("Audio + MIDI", 3);
    zoneModeBox.setTooltip("Modalità uscita della zona selezionata: Solo Audio, Solo MIDI (hardware esterno) o Audio + MIDI");
    zoneModeBox.onChange = [this]
    {
        if (isUpdatingZoneUi) return;
        const int id = zoneModeBox.getSelectedId();
        const auto mode = (id == 2) ? chroma::ZoneOutputMode::MidiOnly
                        : (id == 3) ? chroma::ZoneOutputMode::AudioAndMidi
                                    : chroma::ZoneOutputMode::AudioOnly;
        audioProcessor.setZoneOutputMode(audioProcessor.getSelectedZoneIndex(), mode);
        refreshSampleDisplay();
    };
    addAndMakeVisible(zoneModeBox);

    zoneMidiPortBox.setTooltip("Dispositivo MIDI OUT per questa zona (Globale usa la porta selezionata in alto)");
    zoneMidiPortBox.onChange = [this]
    {
        if (isUpdatingZoneUi) return;
        const int id = zoneMidiPortBox.getSelectedId();
        if (id <= 1)
        {
            audioProcessor.setZoneMidiOutDeviceName(audioProcessor.getSelectedZoneIndex(), {});
        }
        else if (id >= 2 && (id - 2) < cachedMidiOutputs.size())
        {
            audioProcessor.setZoneMidiOutDeviceName(audioProcessor.getSelectedZoneIndex(),
                                                    cachedMidiOutputs[id - 2].name);
        }
        refreshSampleDisplay();
    };
    addAndMakeVisible(zoneMidiPortBox);

    for (int ch = 1; ch <= 16; ++ch)
        zoneMidiChBox.addItem("Ch " + juce::String(ch), ch);
    zoneMidiChBox.setTooltip("Canale MIDI OUT (1-16) per questa zona");
    zoneMidiChBox.onChange = [this]
    {
        if (isUpdatingZoneUi) return;
        audioProcessor.setZoneMidiOutChannel(audioProcessor.getSelectedZoneIndex(),
                                             zoneMidiChBox.getSelectedId());
        refreshSampleDisplay();
    };
    addAndMakeVisible(zoneMidiChBox);

    for (int st = -36; st <= 36; ++st)
    {
        juce::String lbl = (st > 0 ? "+" : "") + juce::String(st) + " st";
        if (st == -36) lbl = "-36 (-3 Oct)";
        else if (st == -24) lbl = "-24 (-2 Oct)";
        else if (st == -12) lbl = "-12 (-1 Oct)";
        else if (st == 0) lbl = "0 st";
        else if (st == 12) lbl = "+12 (+1 Oct)";
        else if (st == 24) lbl = "+24 (+2 Oct)";
        else if (st == 36) lbl = "+36 (+3 Oct)";
        zoneMidiTranspBox.addItem(lbl, st + 37); // IDs 1..73
    }
    zoneMidiTranspBox.setTooltip("Trasposizione MIDI in uscita per questa zona (-36/+36 semitoni, ±3 ottave)");
    zoneMidiTranspBox.onChange = [this]
    {
        if (isUpdatingZoneUi) return;
        const int st = zoneMidiTranspBox.getSelectedId() - 37;
        audioProcessor.setZoneMidiTranspose(audioProcessor.getSelectedZoneIndex(), st);
    };
    addAndMakeVisible(zoneMidiTranspBox);

    zoneMidiPcBox.addItem("Off", 1);
    for (int pc = 0; pc <= 127; ++pc)
        zoneMidiPcBox.addItem("PC " + juce::String(pc), pc + 2); // IDs 2..129
    zoneMidiPcBox.setTooltip("Program Change (0-127) inviato automaticamente al caricamento del Set");
    zoneMidiPcBox.onChange = [this]
    {
        if (isUpdatingZoneUi) return;
        const int pc = zoneMidiPcBox.getSelectedId() - 2; // -1 = Off, 0..127
        audioProcessor.setZoneMidiProgram(audioProcessor.getSelectedZoneIndex(), pc);
        refreshSampleDisplay();
    };
    addAndMakeVisible(zoneMidiPcBox);

    sendPcButton.setTooltip("Invia subito il Program Change impostato per questa zona");
    sendPcButton.onClick = [this]
    {
        audioProcessor.sendProgramChangeForZone(audioProcessor.getSelectedZoneIndex());
    };
    addAndMakeVisible(sendPcButton);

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

    // LP Filter card (Rose accent)
    lpFilterEnableButton.setClickingTogglesState(true);
    lpFilterEnableButton.setTooltip("Attiva/Disattiva Low-Pass Filter");
    lpFilterEnableButton.setColour(juce::TextButton::buttonOnColourId, chroma::Theme::accentRose.withAlpha(0.28f));
    lpFilterEnableButton.setColour(juce::TextButton::textColourOnId, chroma::Theme::accentRose);
    addAndMakeVisible(lpFilterEnableButton);
    lpFilterEnableAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment>(
        audioProcessor.getAPVTS(), chroma::ParamIDs::lpFilterEnabled, lpFilterEnableButton);

    lpFilterPreview.setAccentColour(chroma::Theme::accentRose);
    addAndMakeVisible(lpFilterPreview);
    lpFilterCutoffKnob.setup(audioProcessor.getAPVTS(), chroma::ParamIDs::lpFilterCutoff, "CUTOFF", chroma::Theme::accentRose);
    lpFilterResoKnob.setup(audioProcessor.getAPVTS(), chroma::ParamIDs::lpFilterResonance, "RESO", chroma::Theme::accentRose);
    addAndMakeVisible(lpFilterCutoffKnob);
    addAndMakeVisible(lpFilterResoKnob);

    // HP Filter card (Cyan accent)
    hpFilterEnableButton.setClickingTogglesState(true);
    hpFilterEnableButton.setTooltip("Attiva/Disattiva High-Pass Filter");
    hpFilterEnableButton.setColour(juce::TextButton::buttonOnColourId, chroma::Theme::accentCyan.withAlpha(0.28f));
    hpFilterEnableButton.setColour(juce::TextButton::textColourOnId, chroma::Theme::accentCyan);
    addAndMakeVisible(hpFilterEnableButton);
    hpFilterEnableAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment>(
        audioProcessor.getAPVTS(), chroma::ParamIDs::hpFilterEnabled, hpFilterEnableButton);

    hpFilterPreview.setAccentColour(chroma::Theme::accentCyan);
    addAndMakeVisible(hpFilterPreview);
    hpFilterCutoffKnob.setup(audioProcessor.getAPVTS(), chroma::ParamIDs::hpFilterCutoff, "CUTOFF", chroma::Theme::accentCyan);
    hpFilterResoKnob.setup(audioProcessor.getAPVTS(), chroma::ParamIDs::hpFilterResonance, "RESO", chroma::Theme::accentCyan);
    addAndMakeVisible(hpFilterCutoffKnob);
    addAndMakeVisible(hpFilterResoKnob);

    // Velocity card
    addAndMakeVisible(velocityCurveDisplay);
    velSensitivityKnob.setup(audioProcessor.getAPVTS(), chroma::ParamIDs::velSensitivity, "SENS", chroma::Theme::accentViolet);
    velCurveKnob.setup(audioProcessor.getAPVTS(), chroma::ParamIDs::velCurve, "CURVE", chroma::Theme::accentViolet);
    addAndMakeVisible(velSensitivityKnob);
    addAndMakeVisible(velCurveKnob);

    // Keyzone visual bar + MIDI keyboard (full MIDI 0..127 scrollable, default view C0..C7)
    keyzoneBar.setDisplayRange(24, 108);
    addAndMakeVisible(keyzoneBar);

    midiKeyboard.setAvailableRange(0, 127);
    midiKeyboard.setScrollButtonsVisible(true);
    midiKeyboard.setLowestVisibleKey(24);
    midiKeyboard.setKeyWidth(18.0f);
    midiKeyboard.setColour(juce::MidiKeyboardComponent::whiteNoteColourId, juce::Colour(0xffdce2ec));
    midiKeyboard.setColour(juce::MidiKeyboardComponent::blackNoteColourId, juce::Colour(0xff1b2029));
    midiKeyboard.setColour(juce::MidiKeyboardComponent::keySeparatorLineColourId, chroma::Theme::panelBorder);
    midiKeyboard.setColour(juce::MidiKeyboardComponent::mouseOverKeyOverlayColourId, chroma::Theme::accentCyan.withAlpha(0.35f));
    midiKeyboard.setColour(juce::MidiKeyboardComponent::keyDownOverlayColourId, chroma::Theme::accentCyan.withAlpha(0.75f));
    addAndMakeVisible(midiKeyboard);

    refreshMidiDeviceLists();
    refreshSampleDisplay();

    setResizable(true, true);
    setResizeLimits(960, 670, 1600, 1020);
    setSize(1160, 752);

    startTimerHz(60);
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

void ChromaSamplerAudioProcessorEditor::refreshZoneMidiPortBox(const juce::String& savedDeviceName)
{
    zoneMidiPortBox.clear(juce::dontSendNotification);
    zoneMidiPortBox.addItem("Globale (Default)", 1);

    int selectedId = 1;
    for (int i = 0; i < cachedMidiOutputs.size(); ++i)
    {
        zoneMidiPortBox.addItem(cachedMidiOutputs[i].name, i + 2);
        if (savedDeviceName.isNotEmpty() && cachedMidiOutputs[i].name == savedDeviceName)
            selectedId = i + 2;
    }

    if (savedDeviceName.isNotEmpty() && selectedId == 1)
    {
        const int offlineId = cachedMidiOutputs.size() + 2;
        zoneMidiPortBox.addItem("! " + savedDeviceName + " (Offline -> Globale)", offlineId);
        selectedId = offlineId;
    }

    zoneMidiPortBox.setSelectedId(selectedId, juce::dontSendNotification);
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
            juce::String modeBadge;
            if (z.outputMode == chroma::ZoneOutputMode::MidiOnly)
                modeBadge = " (MIDI Ch" + juce::String(z.midiOutChannel) + ")";
            else if (z.outputMode == chroma::ZoneOutputMode::AudioAndMidi)
                modeBadge = " (A+M Ch" + juce::String(z.midiOutChannel) + ")";

            const juce::String label = "Z" + juce::String(i + 1) + ": " + z.name
                + " [" + chroma::formatMidiNoteName(z.lowNote) + " - " + chroma::formatMidiNoteName(z.highNote) + "]"
                + modeBadge;
            zoneSelectorBox.addItem(label, static_cast<int>(i) + 1);
        }

        if (selIdx >= 0 && selIdx < static_cast<int>(zones->size()))
        {
            const auto& z = (*zones)[static_cast<size_t>(selIdx)];
            zoneSelectorBox.setSelectedId(selIdx + 1, juce::dontSendNotification);
            lowNoteBox.setSelectedId(z.lowNote + 1, juce::dontSendNotification);
            highNoteBox.setSelectedId(z.highNote + 1, juce::dontSendNotification);
            zoneVolSlider.setValue(z.gainDb, juce::dontSendNotification);

            const int modeId = (z.outputMode == chroma::ZoneOutputMode::MidiOnly) ? 2
                             : (z.outputMode == chroma::ZoneOutputMode::AudioAndMidi) ? 3
                                                                                      : 1;
            zoneModeBox.setSelectedId(modeId, juce::dontSendNotification);
            refreshZoneMidiPortBox(z.midiOutDeviceName);
            zoneMidiChBox.setSelectedId(std::clamp(z.midiOutChannel, 1, 16), juce::dontSendNotification);
            zoneMidiTranspBox.setSelectedId(std::clamp(z.midiTranspose, -36, 36) + 37, juce::dontSendNotification);
            zoneMidiPcBox.setSelectedId(std::clamp(z.midiProgram, -1, 127) + 2, juce::dontSendNotification);

            const bool midiActive = z.sendsMidiOut();
            zoneMidiPortBox.setEnabled(midiActive);
            zoneMidiChBox.setEnabled(midiActive);
            zoneMidiTranspBox.setEnabled(midiActive);
            zoneMidiPcBox.setEnabled(midiActive);
            sendPcButton.setEnabled(midiActive && z.midiProgram >= 0);

            waveformDisplay.setSample(z.sample);

            const auto missingNotice = audioProcessor.getMissingMidiDevicesSummary();
            if (z.outputMode == chroma::ZoneOutputMode::MidiOnly)
            {
                const juce::String portName = z.midiOutDeviceName.isEmpty() ? "Globale" : z.midiOutDeviceName;
                juce::String txt = "Z" + juce::String(selIdx + 1) + " • Solo MIDI (" + portName + " Ch " + juce::String(z.midiOutChannel) + ")";
                if (missingNotice.isNotEmpty())
                    txt += " • " + missingNotice;
                fileInfoLabel.setColour(juce::Label::textColourId, missingNotice.isNotEmpty() ? chroma::Theme::accentAmber : chroma::Theme::accentCyan);
                fileInfoLabel.setText(txt, juce::dontSendNotification);
            }
            else if (z.sample && z.sample->isValid())
            {
                juce::String txt = "Z" + juce::String(selIdx + 1) + " • " + z.sample->displayName;
                if (z.outputMode == chroma::ZoneOutputMode::AudioAndMidi)
                    txt += " + MIDI Ch " + juce::String(z.midiOutChannel);
                if (missingNotice.isNotEmpty())
                    txt += " • " + missingNotice;
                fileInfoLabel.setColour(juce::Label::textColourId, missingNotice.isNotEmpty() ? chroma::Theme::accentAmber : chroma::Theme::textSecondary);
                fileInfoLabel.setText(txt, juce::dontSendNotification);
            }
            else
            {
                fileInfoLabel.setColour(juce::Label::textColourId, chroma::Theme::textSecondary);
                fileInfoLabel.setText("Z" + juce::String(selIdx + 1) + " • No sample loaded", juce::dontSendNotification);
            }
        }

        removeZoneButton.setEnabled(zones->size() > 1);
        addZoneButton.setEnabled(static_cast<int>(zones->size()) < ChromaSamplerAudioProcessor::kMaxZones);
    }
    keyzoneBar.setZones(zones, selIdx);
    isUpdatingZoneUi = false;
}

void ChromaSamplerAudioProcessorEditor::refreshMidiDeviceLists()
{
    isUpdatingMidiUi = true;

    cachedMidiInputs = audioProcessor.getAvailableMidiInputs();
    cachedMidiOutputs = audioProcessor.getAvailableMidiOutputs();

    const auto currentInId = audioProcessor.getSelectedMidiInputIdentifier();
    midiInBox.clear(juce::dontSendNotification);
    midiInBox.addItem("Host / DAW", 1);
    int selectedInItem = 1;
    for (int i = 0; i < cachedMidiInputs.size(); ++i)
    {
        midiInBox.addItem(cachedMidiInputs[i].name, i + 2);
        if (cachedMidiInputs[i].identifier == currentInId)
            selectedInItem = i + 2;
    }
    midiInBox.setSelectedId(selectedInItem, juce::dontSendNotification);

    const auto currentOutId = audioProcessor.getSelectedMidiOutputIdentifier();
    midiOutBox.clear(juce::dontSendNotification);
    midiOutBox.addItem("Off (Nessun Default)", 1);
    int selectedOutItem = 1;
    for (int i = 0; i < cachedMidiOutputs.size(); ++i)
    {
        midiOutBox.addItem(cachedMidiOutputs[i].name, i + 2);
        if (cachedMidiOutputs[i].identifier == currentOutId)
            selectedOutItem = i + 2;
    }
    midiOutBox.setSelectedId(selectedOutItem, juce::dontSendNotification);

    isUpdatingMidiUi = false;
}

void ChromaSamplerAudioProcessorEditor::timerCallback()
{
    // Flush queued MIDI events to the selected external MIDI device first for minimal latency
    audioProcessor.flushPendingMidiOutput();

    if (audioProcessor.getSampleChangeCounter() != lastObservedSampleCounter)
        refreshSampleDisplay();

    // Update live RAM / Memory Saturation gauge
    memoryPulsePhase += 0.16f;
    if (memoryPulsePhase > juce::MathConstants<float>::twoPi)
        memoryPulsePhase -= juce::MathConstants<float>::twoPi;
    memoryGauge.setMemoryUsage(audioProcessor.getTotalSampleMemoryBytes(),
                               ChromaSamplerAudioProcessor::kMemoryBudgetBytes,
                               memoryPulsePhase);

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
    lpFilterPreview.setParameters(params.lpFilterEnabled ? chroma::FilterMode::LowPass : chroma::FilterMode::Off,
                                  params.lpFilterCutoff, params.lpFilterResonance);
    hpFilterPreview.setParameters(params.hpFilterEnabled ? chroma::FilterMode::HighPass : chroma::FilterMode::Off,
                                  params.hpFilterCutoff, params.hpFilterResonance);
    velocityCurveDisplay.setParameters(params.velSensitivity, params.velCurve);

    const float lpAlpha = params.lpFilterEnabled ? 1.0f : 0.45f;
    lpFilterCutoffKnob.setAlpha(lpAlpha);
    lpFilterResoKnob.setAlpha(lpAlpha);

    const float hpAlpha = params.hpFilterEnabled ? 1.0f : 0.45f;
    hpFilterCutoffKnob.setAlpha(hpAlpha);
    hpFilterResoKnob.setAlpha(hpAlpha);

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

    if (++gcTickCounter >= 60)
    {
        gcTickCounter = 0;
        audioProcessor.garbageCollectRetiredSamples();
    }

    // Keep KeyzoneBar aligned with MidiKeyboardComponent when user scrolls octaves left/right
    const int visLow = midiKeyboard.getLowestVisibleKey();
    int visHigh = std::min(127, visLow + 84);
    if (midiKeyboard.getWidth() > 40)
    {
        const int rightNote = midiKeyboard.getNoteAndVelocityAtPosition(
            { static_cast<float>(midiKeyboard.getWidth() - 18),
              static_cast<float>(midiKeyboard.getHeight() - 4) }).note;
        if (rightNote > visLow)
            visHigh = std::clamp(rightNote, visLow + 1, 127);
    }
    if (visLow != lastObservedLowestKey || visHigh != lastObservedHighestKey)
    {
        lastObservedLowestKey = visLow;
        lastObservedHighestKey = visHigh;
        keyzoneBar.setDisplayRange(visLow, visHigh);
    }
}

void ChromaSamplerAudioProcessorEditor::paint(juce::Graphics& g)
{
    g.fillAll(chroma::Theme::background);

    // Header, MIDI+Memory bar & Zone bar backdrops
    for (const auto& box : { headerBounds, midiMemBarBounds, zoneBarBounds })
    {
        g.setColour(chroma::Theme::panel);
        g.fillRoundedRectangle(box.toFloat(), 8.0f);
        g.setColour(chroma::Theme::panelBorder);
        g.drawRoundedRectangle(box.toFloat().reduced(0.5f), 8.0f, 1.0f);
    }

    // Subtle divider between Zone row 1 (range/volume) and row 2 (per-zone MIDI OUT)
    if (zoneBarBounds.getHeight() >= 56)
    {
        const float divY = static_cast<float>(zoneBarBounds.getY() + 34);
        g.setColour(chroma::Theme::panelBorder.withAlpha(0.75f));
        g.drawHorizontalLine(static_cast<int>(divY),
                             static_cast<float>(zoneBarBounds.getX() + 8),
                             static_cast<float>(zoneBarBounds.getRight() - 8));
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
    drawCard(lpFilterCardBounds, "LP FILTER", chroma::Theme::accentRose);
    drawCard(hpFilterCardBounds, "HP FILTER", chroma::Theme::accentCyan);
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
        auto creditRow = titleCol.removeFromTop(18);
        creditLabel.setBounds(creditRow.removeFromLeft(50));
        creditRow.removeFromLeft(4);
        kofiButton.setBounds(creditRow.removeFromLeft(58).reduced(0, 1));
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

        resetAllButton.setBounds(h.removeFromRight(64).reduced(0, 12));
        h.removeFromRight(4);
        loadSetButton.setBounds(h.removeFromRight(68).reduced(0, 12));
        h.removeFromRight(4);
        saveSetButton.setBounds(h.removeFromRight(68).reduced(0, 12));
        h.removeFromRight(6);
        loadButton.setBounds(h.removeFromRight(92).reduced(0, 12));
    }

    area.removeFromTop(pad);

    // 1b. MIDI Routing & Memory Saturation Bar
    midiMemBarBounds = area.removeFromTop(34);
    {
        auto m = midiMemBarBounds.reduced(8, 4);
        midiInLabel.setBounds(m.removeFromLeft(46));
        m.removeFromLeft(4);
        midiInBox.setBounds(m.removeFromLeft(170));
        m.removeFromLeft(10);
        midiOutLabel.setBounds(m.removeFromLeft(56));
        m.removeFromLeft(4);
        midiOutBox.setBounds(m.removeFromLeft(190));
        m.removeFromLeft(6);
        refreshMidiButton.setBounds(m.removeFromLeft(48));
        m.removeFromLeft(6);
        panicButton.setBounds(m.removeFromLeft(58));

        memoryGauge.setBounds(m.removeFromRight(std::min(250, std::max(170, m.getWidth() - 10))));
    }

    area.removeFromTop(pad);

    // 2. Multi-Zone Toolbar (2 compact rows: Zone/Range + Per-Zone MIDI OUT)
    zoneBarBounds = area.removeFromTop(68);
    {
        auto fullZ = zoneBarBounds.reduced(8, 4);
        auto row1 = fullZ.removeFromTop(26);
        fullZ.removeFromTop(8);
        auto row2 = fullZ.removeFromTop(26);

        // Row 1: Zone selector, Add/Del, LOW/HIGH range, Zone Volume
        zoneLabel.setBounds(row1.removeFromLeft(38));
        row1.removeFromLeft(4);
        zoneSelectorBox.setBounds(row1.removeFromLeft(255));
        row1.removeFromLeft(6);
        addZoneButton.setBounds(row1.removeFromLeft(88));
        row1.removeFromLeft(4);
        removeZoneButton.setBounds(row1.removeFromLeft(42));

        zoneVolSlider.setBounds(row1.removeFromRight(130));
        zoneVolLabel.setBounds(row1.removeFromRight(44));
        row1.removeFromRight(8);
        highNoteBox.setBounds(row1.removeFromRight(92));
        highNoteLabel.setBounds(row1.removeFromRight(36));
        row1.removeFromRight(8);
        lowNoteBox.setBounds(row1.removeFromRight(92));
        lowNoteLabel.setBounds(row1.removeFromRight(34));

        // Row 2: Per-zone MIDI OUT routing (MODE, PORT, CH, TRANSP, PC, Send PC)
        zoneModeLabel.setBounds(row2.removeFromLeft(38));
        row2.removeFromLeft(4);
        zoneModeBox.setBounds(row2.removeFromLeft(112));
        row2.removeFromLeft(8);
        zoneMidiPortLabel.setBounds(row2.removeFromLeft(36));
        row2.removeFromLeft(4);
        zoneMidiPortBox.setBounds(row2.removeFromLeft(205));
        row2.removeFromLeft(8);
        zoneMidiChLabel.setBounds(row2.removeFromLeft(22));
        row2.removeFromLeft(4);
        zoneMidiChBox.setBounds(row2.removeFromLeft(66));
        row2.removeFromLeft(8);
        zoneMidiTranspLabel.setBounds(row2.removeFromLeft(48));
        row2.removeFromLeft(4);
        zoneMidiTranspBox.setBounds(row2.removeFromLeft(108));
        row2.removeFromLeft(8);
        zoneMidiPcLabel.setBounds(row2.removeFromLeft(22));
        row2.removeFromLeft(4);
        zoneMidiPcBox.setBounds(row2.removeFromLeft(84));
        row2.removeFromLeft(6);
        sendPcButton.setBounds(row2.removeFromLeft(64));
    }

    area.removeFromTop(pad);

    // 5. Reserve bottom MIDI keyboard (full MIDI 0..127 scrollable, ~7 octaves visible at a time) + KeyzoneBar right above it
    auto keyboardArea = area.removeFromBottom(58);
    midiKeyboard.setKeyWidth(std::max(12.0f, static_cast<float>(keyboardArea.getWidth()) / 50.0f));
    midiKeyboard.setBounds(keyboardArea);
    lastObservedLowestKey = -1;
    area.removeFromBottom(4);
    keyzoneBar.setBounds(area.removeFromBottom(24));
    area.removeFromBottom(pad);

    // 3. Waveform display (~45% of remaining height)
    const int waveHeight = std::max(160, static_cast<int>(area.getHeight() * 0.45f));
    waveformDisplay.setBounds(area.removeFromTop(waveHeight));
    area.removeFromTop(pad);

    // 4. Bottom control deck: 5 balanced cards (Region, ADSR, LP Filter, HP Filter, Velocity)
    const int totalW  = area.getWidth() - pad * 4;
    const int regionW = static_cast<int>(totalW * 0.21f);
    const int adsrW   = static_cast<int>(totalW * 0.26f);
    const int lpW     = static_cast<int>(totalW * 0.18f);
    const int hpW     = static_cast<int>(totalW * 0.18f);

    regionCardBounds = area.removeFromLeft(regionW);
    area.removeFromLeft(pad);
    adsrCardBounds = area.removeFromLeft(adsrW);
    area.removeFromLeft(pad);
    lpFilterCardBounds = area.removeFromLeft(lpW);
    area.removeFromLeft(pad);
    hpFilterCardBounds = area.removeFromLeft(hpW);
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

    // Card 3: LP Filter
    {
        lpFilterEnableButton.setBounds(lpFilterCardBounds.getRight() - 48, lpFilterCardBounds.getY() + 4, 40, 20);

        auto inner = lpFilterCardBounds.reduced(8).withTrimmedTop(24);
        const int previewH = std::max(44, static_cast<int>(inner.getHeight() * 0.36f));
        lpFilterPreview.setBounds(inner.removeFromTop(previewH));
        inner.removeFromTop(6);

        const int knobW = inner.getWidth() / 2;
        lpFilterCutoffKnob.setBounds(inner.removeFromLeft(knobW).reduced(2));
        lpFilterResoKnob.setBounds(inner.reduced(2));
    }

    // Card 4: HP Filter
    {
        hpFilterEnableButton.setBounds(hpFilterCardBounds.getRight() - 48, hpFilterCardBounds.getY() + 4, 40, 20);

        auto inner = hpFilterCardBounds.reduced(8).withTrimmedTop(24);
        const int previewH = std::max(44, static_cast<int>(inner.getHeight() * 0.36f));
        hpFilterPreview.setBounds(inner.removeFromTop(previewH));
        inner.removeFromTop(6);

        const int knobW = inner.getWidth() / 2;
        hpFilterCutoffKnob.setBounds(inner.removeFromLeft(knobW).reduced(2));
        hpFilterResoKnob.setBounds(inner.reduced(2));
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
