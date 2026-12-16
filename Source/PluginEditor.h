#pragma once

#include "PluginProcessor.h"
#include "UI/EnvelopePreview.h"
#include "UI/FilterPreview.h"
#include "UI/KeyzoneBar.h"
#include "UI/SamplerLookAndFeel.h"
#include "UI/VelocityCurveDisplay.h"
#include "UI/WaveformDisplay.h"

#include <juce_audio_utils/juce_audio_utils.h>
#include <juce_gui_basics/juce_gui_basics.h>
#include <memory>

class ChromaSamplerAudioProcessorEditor : public juce::AudioProcessorEditor,
                                          private juce::Timer
{
public:
    explicit ChromaSamplerAudioProcessorEditor(ChromaSamplerAudioProcessor&);
    ~ChromaSamplerAudioProcessorEditor() override;

    void paint(juce::Graphics&) override;
    void resized() override;

private:
    struct LabeledKnob : public juce::Component
    {
        juce::Slider slider;
        juce::Label caption;
        std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> attachment;

        void setup(juce::AudioProcessorValueTreeState& apvts,
                   const juce::String& paramId,
                   const juce::String& labelText,
                   juce::Colour accentColour,
                   bool compact = false);

        void resized() override;
    };

    class StereoPeakMeter : public juce::Component
    {
    public:
        void setLevels(float left, float right);
        void paint(juce::Graphics& g) override;

    private:
        float levelL = 0.0f;
        float levelR = 0.0f;
    };

    class MemoryGauge : public juce::Component,
                        public juce::SettableTooltipClient
    {
    public:
        void setMemoryUsage(size_t usedBytes, size_t budgetBytes, float pulsePhase);
        void paint(juce::Graphics& g) override;

    private:
        size_t used = 0;
        size_t budget = 512ULL * 1024ULL * 1024ULL;
        float pulse = 0.0f;
    };

    void timerCallback() override;
    void openSampleChooser();
    void openSaveSetChooser();
    void openLoadSetChooser();
    void refreshMidiDeviceLists();
    void handleSampleFileSelected(const juce::File& file);
    void refreshSampleDisplay();

    ChromaSamplerAudioProcessor& audioProcessor;
    chroma::SamplerLookAndFeel lookAndFeel;

    // Header controls
    juce::Label titleLabel;
    juce::Label creditLabel;
    juce::TextButton kofiButton { "Ko-fi" };
    juce::Label fileInfoLabel;
    juce::TextButton loadButton { "Load Sample" };
    juce::TextButton saveSetButton { "Save Set" };
    juce::TextButton loadSetButton { "Load Set" };
    juce::TextButton resetAllButton { "Default" };
    juce::Label rootNoteLabel { {}, "ROOT" };
    juce::ComboBox rootNoteBox;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> rootNoteAttachment;

    LabeledKnob tuneKnob;
    LabeledKnob outputGainKnob;
    StereoPeakMeter peakMeter;

    // MIDI Routing & Memory Saturation bar
    juce::Label midiInLabel { {}, "MIDI IN" };
    juce::ComboBox midiInBox;
    juce::Label midiOutLabel { {}, "MIDI OUT" };
    juce::ComboBox midiOutBox;
    juce::TextButton refreshMidiButton { "Scan" };
    juce::TextButton panicButton { "PANIC" };
    MemoryGauge memoryGauge;
    juce::Array<juce::MidiDeviceInfo> cachedMidiInputs;
    juce::Array<juce::MidiDeviceInfo> cachedMidiOutputs;

    // Multi-Zone toolbar (Row 1: zone & range, Row 2: per-zone MIDI OUT)
    juce::Label zoneLabel { {}, "ZONE" };
    juce::ComboBox zoneSelectorBox;
    juce::TextButton addZoneButton { "+ Add Zone" };
    juce::TextButton removeZoneButton { "Del" };
    juce::Label lowNoteLabel { {}, "LOW" };
    juce::ComboBox lowNoteBox;
    juce::Label highNoteLabel { {}, "HIGH" };
    juce::ComboBox highNoteBox;
    juce::Label zoneVolLabel { {}, "Z-VOL" };
    juce::Slider zoneVolSlider;

    juce::Label zoneModeLabel { {}, "MODE" };
    juce::ComboBox zoneModeBox;
    juce::Label zoneMidiPortLabel { {}, "PORT" };
    juce::ComboBox zoneMidiPortBox;
    juce::Label zoneMidiChLabel { {}, "CH" };
    juce::ComboBox zoneMidiChBox;
    juce::Label zoneMidiTranspLabel { {}, "TRANSP" };
    juce::ComboBox zoneMidiTranspBox;
    juce::Label zoneMidiPcLabel { {}, "PC" };
    juce::ComboBox zoneMidiPcBox;
    juce::TextButton sendPcButton { "Send PC" };
    void refreshZoneMidiPortBox(const juce::String& savedDeviceName);

    // Waveform display (with zoom/pan/minimap)
    chroma::WaveformDisplay waveformDisplay;

    // Region & Loop controls
    LabeledKnob sampleInKnob;
    LabeledKnob sampleOutKnob;
    LabeledKnob loopXfadeKnob;
    juce::TextButton loopButton { "LOOP" };
    juce::TextButton reverseButton { "REV" };
    juce::TextButton resetRegionButton { "Reset" };
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> loopAttachment;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> reverseAttachment;

    // ADSR controls
    chroma::EnvelopePreview envelopePreview;
    LabeledKnob attackKnob;
    LabeledKnob decayKnob;
    LabeledKnob sustainKnob;
    LabeledKnob releaseKnob;

    // LP Filter controls
    juce::TextButton lpFilterEnableButton { "ON" };
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> lpFilterEnableAttachment;
    chroma::FilterPreview lpFilterPreview;
    LabeledKnob lpFilterCutoffKnob;
    LabeledKnob lpFilterResoKnob;

    // HP Filter controls
    juce::TextButton hpFilterEnableButton { "ON" };
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> hpFilterEnableAttachment;
    chroma::FilterPreview hpFilterPreview;
    LabeledKnob hpFilterCutoffKnob;
    LabeledKnob hpFilterResoKnob;

    // Velocity controls
    chroma::VelocityCurveDisplay velocityCurveDisplay;
    LabeledKnob velSensitivityKnob;
    LabeledKnob velCurveKnob;

    // Visual keyzone bar + playable mini MIDI keyboard
    chroma::KeyzoneBar keyzoneBar;
    juce::MidiKeyboardComponent midiKeyboard;

    // Layout rects cached for painting card backgrounds
    juce::Rectangle<int> headerBounds;
    juce::Rectangle<int> midiMemBarBounds;
    juce::Rectangle<int> zoneBarBounds;
    juce::Rectangle<int> regionCardBounds;
    juce::Rectangle<int> adsrCardBounds;
    juce::Rectangle<int> lpFilterCardBounds;
    juce::Rectangle<int> hpFilterCardBounds;
    juce::Rectangle<int> velocityCardBounds;

    std::unique_ptr<juce::FileChooser> fileChooser;
    bool isUpdatingZoneUi = false;
    bool isUpdatingMidiUi = false;
    uint32_t lastObservedSampleCounter = 0;
    uint32_t lastObservedVelCounter = 0;
    float lastObservedIn = -1.0f;
    float lastObservedOut = -1.0f;
    float lastObservedXfade = -1.0f;
    bool lastObservedLoop = false;
    bool lastObservedReverse = false;
    int gcTickCounter = 0;
    float memoryPulsePhase = 0.0f;
    int lastObservedLowestKey = -1;
    int lastObservedHighestKey = -1;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(ChromaSamplerAudioProcessorEditor)
};
