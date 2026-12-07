#pragma once

#include "SampleBufferData.h"
#include "SamplerParameters.h"

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_dsp/juce_dsp.h>
#include <array>
#include <atomic>
#include <cstdint>

namespace chroma
{

/**
 * Polyphonic chromatic sampler DSP engine.
 *
 * Designed for real-time audio rendering:
 * - Zero heap allocations in processBlock
 * - Sample-accurate MIDI event handling (Note On/Off, Sustain CC64, Pitch Bend, All Notes Off)
 * - Dynamic In/Out sample region trimming with click-free edge micro-fade
 * - Seamless equal-power Loop Crossfade between In and Out + Reverse playback mode
 * - Per-voice ADSR envelope
 * - Per-voice TPT State-Variable Filter (Off / Low-Pass / High-Pass) with smoothed Cutoff & Resonance
 * - Velocity sensitivity + response curve scaling
 * - Catmull-Rom cubic interpolation for clean chromatic pitch shifting
 */
class SamplerEngine
{
public:
    static constexpr int kMaxVoices = 16;

    SamplerEngine() = default;

    void prepare(double sampleRate, int maxBlockSize) noexcept;
    void reset() noexcept;

    /**
     * Renders audio for the current block, consuming sample-accurate MIDI events.
     * The output buffer is cleared before rendering.
     */
    void processBlock(juce::AudioBuffer<float>& outputBuffer,
                      const juce::MidiBuffer& midiMessages,
                      const SamplerParamsSnapshot& params,
                      const SampleBufferPtr& activeSample) noexcept;

    // Telemetry getters (safe to call from the UI/message thread)
    float getPlayheadNormalized() const noexcept { return playheadNormalized.load(std::memory_order_relaxed); }
    int getActiveVoiceCount() const noexcept { return activeVoiceCount.load(std::memory_order_relaxed); }
    float getLastVelocity() const noexcept { return lastVelocity.load(std::memory_order_relaxed); }
    uint32_t getLastVelocityCounter() const noexcept { return lastVelocityCounter.load(std::memory_order_relaxed); }
    float getPeakLevelLeft() const noexcept { return peakLevelLeft.load(std::memory_order_relaxed); }
    float getPeakLevelRight() const noexcept { return peakLevelRight.load(std::memory_order_relaxed); }

    /**
     * Computes valid sample bounds [startSample, endSample] from normalized [sampleIn, sampleOut].
     * Guarantees 0 <= startSample < endSample <= numSamples when numSamples > 0.
     */
    static std::pair<int, int> computeSampleBounds(int numSamples, float normIn, float normOut) noexcept;

private:
    struct Voice
    {
        bool active = false;
        bool releasing = false;
        bool sustained = false;
        int midiNote = 60;
        uint64_t triggerOrder = 0;

        double sourcePosition = 0.0;
        double pitchIncrement = 1.0;
        float rawVelocity = 1.0f;
        float velocityGain = 1.0f;

        juce::ADSR adsr;
        juce::dsp::StateVariableTPTFilter<float> svfFilter;
        FilterMode lastFilterMode = FilterMode::LowPass;
        SampleBufferPtr sample;

        void clear() noexcept
        {
            active = false;
            releasing = false;
            sustained = false;
            sourcePosition = 0.0;
            adsr.reset();
            svfFilter.reset();
            sample.reset();
        }
    };

    void handleMidiMessage(const juce::MidiMessage& msg,
                           const SamplerParamsSnapshot& params,
                           const SampleBufferPtr& activeSample) noexcept;

    void startVoice(int midiNote,
                    float velocity,
                    const SamplerParamsSnapshot& params,
                    const SampleBufferPtr& activeSample) noexcept;

    void stopVoice(int midiNote) noexcept;
    void releaseSustainedVoices() noexcept;
    void allNotesOff(bool allowTailOff) noexcept;

    void renderSubBlock(juce::AudioBuffer<float>& outputBuffer,
                        int startSample,
                        int numSamples,
                        const SamplerParamsSnapshot& params) noexcept;

    double computePitchIncrement(const SampleBufferData& sample,
                                 int midiNote,
                                 const SamplerParamsSnapshot& params) const noexcept;

    static float interpolateCatmullRom(const float* data, int numSamples, double position) noexcept;

    std::array<Voice, kMaxVoices> voices;
    double hostSampleRate = 44100.0;
    uint64_t triggerCounter = 0;
    bool sustainPedalDown = false;
    float pitchBendSemitones = 0.0f; // +/- 2 semitones standard range

    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedOutputGain;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Multiplicative> smoothedCutoff;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedResonance;

    // UI telemetry atomics
    std::atomic<float> playheadNormalized { -1.0f };
    std::atomic<int> activeVoiceCount { 0 };
    std::atomic<float> lastVelocity { 0.0f };
    std::atomic<uint32_t> lastVelocityCounter { 0 };
    std::atomic<float> peakLevelLeft { 0.0f };
    std::atomic<float> peakLevelRight { 0.0f };
};

} // namespace chroma
