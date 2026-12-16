#pragma once

#include "DSP/SampleBufferData.h"
#include "DSP/SampleZone.h"
#include "DSP/SamplerEngine.h"
#include "DSP/SamplerParameters.h"

#include <juce_audio_devices/juce_audio_devices.h>
#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_audio_processors/juce_audio_processors.h>
#include <array>
#include <atomic>
#include <cstddef>
#include <memory>
#include <vector>

class ChromaSamplerAudioProcessor : public juce::AudioProcessor,
                                    private juce::AudioProcessorValueTreeState::Listener,
                                    private juce::MidiInputCallback
{
public:
    static constexpr int kMaxZones = 16;
    static constexpr size_t kMemoryBudgetBytes = 512ULL * 1024ULL * 1024ULL; // 512 MB soft RAM budget
    static constexpr float kMemoryWarnRatio = 0.70f;
    static constexpr float kMemorySaturatedRatio = 0.90f;

    ChromaSamplerAudioProcessor();
    ~ChromaSamplerAudioProcessor() override;

    // AudioProcessor lifecycle
    void prepareToPlay(double sampleRate, int samplesPerBlock) override;
    void releaseResources() override;

    bool isBusesLayoutSupported(const BusesLayout& layouts) const override;
    using juce::AudioProcessor::processBlock;
    void processBlock(juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

    // Editor
    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    // Plugin metadata
    const juce::String getName() const override
    {
    #ifdef JucePlugin_Name
        return JucePlugin_Name;
    #else
        return "ChromaSampler";
    #endif
    }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return true; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }

    // Programs
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram(int) override {}
    const juce::String getProgramName(int) override { return {}; }
    void changeProgramName(int, const juce::String&) override {}

    // DAW state persistence
    void getStateInformation(juce::MemoryBlock& destData) override;
    void setStateInformation(const void* data, int sizeInBytes) override;

    // Portable Multi-Zone Set persistence (.chromaset JSON, cross-compatible with Standalone Web)
    bool saveSetToFile(const juce::File& file, juce::String& errorMessage) const;
    bool loadSetFromFile(const juce::File& file, juce::String& errorMessage);

    // Multi-zone management API (call from message thread)
    int addZone();
    bool removeZone(int index);
    void selectZone(int index);
    int getSelectedZoneIndex() const noexcept { return selectedZoneIndex.load(std::memory_order_acquire); }
    int getSelectedZoneId() const noexcept { return selectedZoneId.load(std::memory_order_acquire); }
    void setZoneRange(int index, int lowNote, int highNote);
    void setZoneGainDb(int index, float gainDb);
    void setZoneOutputMode(int index, chroma::ZoneOutputMode mode);
    void setZoneMidiOutDeviceName(int index, const juce::String& deviceName);
    void setZoneMidiOutChannel(int index, int channel1To16);
    void setZoneMidiTranspose(int index, int semitonesMinus36ToPlus36);
    void setZoneMidiProgram(int index, int programMinus1To127);

    bool loadSampleForZone(int index,
                           const juce::File& file,
                           juce::String& errorMessage,
                           bool resetRegionToFull = true);
    void setZoneSampleData(int index, chroma::SampleBufferPtr newSample);

    chroma::ZoneListPtr getZonesSnapshot() const;

    // Convenience API operating on the currently selected zone
    bool loadSampleFromFile(const juce::File& file,
                            juce::String& errorMessage,
                            bool resetRegionToFull = true);
    void setSampleData(chroma::SampleBufferPtr newSample);
    void clearSample();
    chroma::SampleBufferPtr getCurrentSample() const;

    uint32_t getSampleChangeCounter() const noexcept { return sampleChangeCounter.load(std::memory_order_acquire); }

    // Memory usage & saturation telemetry
    size_t getTotalSampleMemoryBytes() const noexcept;
    float getMemoryUsageRatio() const noexcept;
    bool isMemorySaturated() const noexcept { return getMemoryUsageRatio() >= kMemorySaturatedRatio; }

    // Hardware / Virtual MIDI Device routing (MIDI IN selector + Global & Per-Zone MIDI OUT)
    static constexpr int kMaxMidiOutPorts = kMaxZones + 1; // slot 0 = global default, 1..16 = per-zone overrides

    struct RoutedMidiOutEvent
    {
        uint8_t data[3] { 0, 0, 0 };
        int size = 0;
        uint8_t portSlot = 0;
    };

    juce::Array<juce::MidiDeviceInfo> getAvailableMidiInputs() const;
    juce::Array<juce::MidiDeviceInfo> getAvailableMidiOutputs() const;
    bool selectMidiInputDevice(const juce::String& deviceIdentifier);   // empty = Host / None
    bool selectMidiOutputDevice(const juce::String& deviceIdentifier);  // empty = Off (Global Default)
    juce::String getSelectedMidiInputIdentifier() const { return selectedMidiInputId; }
    juce::String getSelectedMidiOutputIdentifier() const { return selectedMidiOutputId; }
    void setMidiOutputChannel(int channel1To16) noexcept;
    int getMidiOutputChannel() const noexcept { return midiOutputChannel.load(std::memory_order_relaxed); }

    void refreshPerZoneMidiPorts();
    juce::String getMissingMidiDevicesSummary() const { return missingMidiDevicesSummary; }
    void sendProgramChangeForZone(int index);
    void sendAllZoneProgramChanges();
    void triggerPanic();
    void resetAllToDefaults();

    /**
     * Drains queued MIDI messages from the audio thread and transmits them to the
     * selected external MIDI output device(s). Call periodically on the message thread.
     */
    void flushPendingMidiOutput();

    /**
     * Drains queued MIDI messages without requiring hardware devices (used by unit tests).
     */
    std::vector<RoutedMidiOutEvent> drainPendingMidiOutputForTesting();

    /**
     * Frees previously replaced sample buffers and zone maps that are no longer
     * referenced by active audio voices. Safe to call periodically on the message thread.
     */
    void garbageCollectRetiredSamples();

    juce::AudioProcessorValueTreeState& getAPVTS() noexcept { return apvts; }
    const juce::AudioProcessorValueTreeState& getAPVTS() const noexcept { return apvts; }

    chroma::SamplerEngine& getEngine() noexcept { return engine; }
    const chroma::SamplerEngine& getEngine() const noexcept { return engine; }

    juce::MidiKeyboardState& getKeyboardState() noexcept { return keyboardState; }
    juce::String getSupportedAudioWildcard() const;

    chroma::SamplerParamsSnapshot readCurrentParameters() const noexcept;

private:
    void parameterChanged(const juce::String& parameterID, float newValue) override;
    void handleIncomingMidiMessage(juce::MidiInput* source, const juce::MidiMessage& message) override;
    void publishZonesSnapshot(bool notifyUiStructure = true);
    void syncSelectedZoneToApvts();
    void enqueueMidiOutMessage(const juce::MidiMessage& msg, uint8_t portSlot) noexcept;
    void routeMidiOutInProcessBlock(const juce::MidiBuffer& midiMessages,
                                    const chroma::ZoneListPtr& zonesForBlock) noexcept;
    void flushActiveMidiOutNotesInProcessBlock(const chroma::ZoneListPtr& zonesForBlock) noexcept;

    juce::AudioProcessorValueTreeState apvts;
    chroma::SamplerEngine engine;
    juce::AudioFormatManager formatManager;
    juce::MidiKeyboardState keyboardState;

    // External MIDI device selection (slot 0 = global default, 1..16 = per-zone override devices)
    std::unique_ptr<juce::MidiInput> midiInputDevice;
    juce::String selectedMidiInputId;
    juce::String selectedMidiOutputId;
    juce::String selectedMidiOutputName;
    std::array<std::unique_ptr<juce::MidiOutput>, kMaxMidiOutPorts> midiOutPool;
    std::array<juce::String, kMaxMidiOutPorts> midiOutSlotDeviceIds;
    std::array<juce::String, kMaxMidiOutPorts> midiOutSlotDeviceNames;
    juce::String missingMidiDevicesSummary;
    std::atomic<int> midiOutputChannel { 1 }; // 1..16 default channel for new zones
    std::atomic<bool> panicRequested { false };

    // Lock-free FIFO for forwarding MIDI events from processBlock to MidiOutput pool
    static constexpr int kMidiOutFifoSize = 512;
    juce::AbstractFifo midiOutFifo { kMidiOutFifoSize };
    std::array<RoutedMidiOutEvent, kMidiOutFifoSize> midiOutBuffer;

    // Audio-thread anti-stuck-note tracker (zero heap allocations)
    struct ActiveMidiOutNote
    {
        bool active = false;
        uint8_t sourceNote = 0;
        uint8_t sentNote = 0;
        uint8_t channel = 1;
        uint8_t portSlot = 0;
    };
    static constexpr int kMaxTrackedMidiOutNotes = 128;
    std::array<ActiveMidiOutNote, kMaxTrackedMidiOutNotes> activeMidiOutNotes {};

    // Message-thread authoritative zone list + real-time immutable snapshot
    chroma::ZoneList editableZones;
    int nextZoneId = 2;
    std::atomic<int> selectedZoneIndex { 0 };
    std::atomic<int> selectedZoneId { 1 };
    std::atomic<bool> isSyncingZoneToApvts { false };

    mutable juce::SpinLock zonesLock;
    chroma::ZoneListPtr activeZones;
    std::vector<chroma::ZoneListPtr> retiredZoneMaps;
    std::vector<chroma::SampleBufferPtr> retiredSamples;
    std::atomic<uint32_t> sampleChangeCounter { 0 };
    std::atomic<size_t> totalSampleMemoryBytes { 0 };

    // Cached atomic parameter pointers for real-time processBlock reads
    std::atomic<float>* paramSampleIn        = nullptr;
    std::atomic<float>* paramSampleOut       = nullptr;
    std::atomic<float>* paramLoopEnabled     = nullptr;
    std::atomic<float>* paramLoopCrossfade   = nullptr;
    std::atomic<float>* paramReverse         = nullptr;
    std::atomic<float>* paramAttack          = nullptr;
    std::atomic<float>* paramDecay           = nullptr;
    std::atomic<float>* paramSustain         = nullptr;
    std::atomic<float>* paramRelease         = nullptr;
    std::atomic<float>* paramLpFilterEnabled   = nullptr;
    std::atomic<float>* paramLpFilterCutoff    = nullptr;
    std::atomic<float>* paramLpFilterResonance = nullptr;
    std::atomic<float>* paramHpFilterEnabled   = nullptr;
    std::atomic<float>* paramHpFilterCutoff    = nullptr;
    std::atomic<float>* paramHpFilterResonance = nullptr;
    std::atomic<float>* paramVelSensitivity  = nullptr;
    std::atomic<float>* paramVelCurve        = nullptr;
    std::atomic<float>* paramRootNote        = nullptr;
    std::atomic<float>* paramTune            = nullptr;
    std::atomic<float>* paramOutputGain      = nullptr;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(ChromaSamplerAudioProcessor)
};
