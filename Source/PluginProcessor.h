#pragma once

#include "DSP/SampleBufferData.h"
#include "DSP/SampleZone.h"
#include "DSP/SamplerEngine.h"
#include "DSP/SamplerParameters.h"

#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_audio_processors/juce_audio_processors.h>
#include <atomic>
#include <vector>

class ChromaSamplerAudioProcessor : public juce::AudioProcessor,
                                    private juce::AudioProcessorValueTreeState::Listener
{
public:
    static constexpr int kMaxZones = 16;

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
    bool producesMidi() const override { return false; }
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
    void publishZonesSnapshot();
    void syncSelectedZoneToApvts();

    juce::AudioProcessorValueTreeState apvts;
    chroma::SamplerEngine engine;
    juce::AudioFormatManager formatManager;
    juce::MidiKeyboardState keyboardState;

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
    std::atomic<float>* paramFilterMode      = nullptr;
    std::atomic<float>* paramFilterCutoff    = nullptr;
    std::atomic<float>* paramFilterResonance = nullptr;
    std::atomic<float>* paramVelSensitivity  = nullptr;
    std::atomic<float>* paramVelCurve        = nullptr;
    std::atomic<float>* paramRootNote        = nullptr;
    std::atomic<float>* paramTune            = nullptr;
    std::atomic<float>* paramOutputGain      = nullptr;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(ChromaSamplerAudioProcessor)
};
