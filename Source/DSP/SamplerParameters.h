#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <algorithm>
#include <cmath>

namespace chroma
{

namespace ParamIDs
{
    inline constexpr const char* sampleIn        = "sampleIn";
    inline constexpr const char* sampleOut       = "sampleOut";
    inline constexpr const char* loopEnabled     = "loopEnabled";
    inline constexpr const char* loopCrossfade   = "loopCrossfade";
    inline constexpr const char* reverse         = "reverse";
    inline constexpr const char* attack          = "attack";
    inline constexpr const char* decay           = "decay";
    inline constexpr const char* sustain         = "sustain";
    inline constexpr const char* release         = "release";
    inline constexpr const char* filterMode      = "filterMode";
    inline constexpr const char* filterCutoff    = "filterCutoff";
    inline constexpr const char* filterResonance = "filterResonance";
    inline constexpr const char* velSensitivity  = "velSensitivity";
    inline constexpr const char* velCurve        = "velCurve";
    inline constexpr const char* rootNote        = "rootNote";
    inline constexpr const char* tune            = "tune";
    inline constexpr const char* outputGain      = "outputGain";
}

enum class FilterMode : int
{
    Off      = 0,
    LowPass  = 1,
    HighPass = 2
};

/**
 * Snapshot of sampler parameters passed to the DSP engine each audio block.
 */
struct SamplerParamsSnapshot
{
    float sampleIn        = 0.0f;      // [0.0, 1.0]
    float sampleOut       = 1.0f;      // [0.0, 1.0]
    bool  loopEnabled     = false;     // Loop between In and Out
    float loopCrossfade   = 0.05f;     // [0.0, 0.45] fraction of loop region
    bool  reverse         = false;     // Play region backwards
    float attack          = 0.005f;    // seconds
    float decay           = 0.200f;    // seconds
    float sustain         = 0.85f;     // [0.0, 1.0]
    float release         = 0.150f;    // seconds
    FilterMode filterMode = FilterMode::LowPass;
    float filterCutoff    = 20000.0f;  // Hz [20, 20000]
    float filterResonance = 0.71f;     // Q [0.5, 10.0]
    float velSensitivity  = 0.75f;     // [0.0, 1.0]
    float velCurve        = 0.0f;      // [-1.0, +1.0] (negative=soft, 0=linear, positive=hard)
    int   rootNote        = 60;        // MIDI note (60 = C3)
    float tuneSemitones   = 0.0f;      // [-12.0, +12.0]
    float outputGainDb    = 0.0f;      // [-36.0, +12.0]
};

/**
 * Computes velocity-scaled amplitude gain from normalized MIDI velocity [0, 1],
 * sensitivity [0, 1], and curve [-1, +1].
 */
inline float computeVelocityGain(float normalizedVelocity, float sensitivity, float curve) noexcept
{
    const float v = std::clamp(normalizedVelocity, 0.0f, 1.0f);
    const float s = std::clamp(sensitivity, 0.0f, 1.0f);
    const float c = std::clamp(curve, -1.0f, 1.0f);

    const float exponent = std::pow(2.0f, c * 2.0f); // range [0.25, 4.0]
    const float curved = (v <= 0.0f) ? 0.0f : std::pow(v, exponent);
    return (1.0f - s) + s * curved;
}

inline juce::String formatMidiNoteName(int midiNote)
{
    return juce::MidiMessage::getMidiNoteName(std::clamp(midiNote, 0, 127), true, true, 3);
}

/**
 * Creates the full AudioProcessorValueTreeState parameter layout with
 * AU-compliant version hints (version = 1).
 */
inline juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    auto percentFormat = [](float value, int) {
        return juce::String(value * 100.0f, 1) + " %";
    };

    auto timeFormat = [](float value, int) {
        if (value < 1.0f)
            return juce::String(value * 1000.0f, 1) + " ms";
        return juce::String(value, 2) + " s";
    };

    auto freqFormat = [](float value, int) {
        if (value >= 1000.0f)
            return juce::String(value / 1000.0f, 2) + " kHz";
        return juce::String(value, 0) + " Hz";
    };

    // Sample Region (In / Out / Loop / Crossfade / Reverse)
    layout.add(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID { ParamIDs::sampleIn, 1 },
        "Sample In",
        juce::NormalisableRange<float>(0.0f, 1.0f, 0.0001f),
        0.0f,
        juce::AudioParameterFloatAttributes().withStringFromValueFunction(percentFormat)));

    layout.add(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID { ParamIDs::sampleOut, 1 },
        "Sample Out",
        juce::NormalisableRange<float>(0.0f, 1.0f, 0.0001f),
        1.0f,
        juce::AudioParameterFloatAttributes().withStringFromValueFunction(percentFormat)));

    layout.add(std::make_unique<juce::AudioParameterBool>(
        juce::ParameterID { ParamIDs::loopEnabled, 1 },
        "Loop",
        false));

    layout.add(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID { ParamIDs::loopCrossfade, 1 },
        "Loop Crossfade",
        juce::NormalisableRange<float>(0.0f, 0.45f, 0.001f),
        0.05f,
        juce::AudioParameterFloatAttributes().withStringFromValueFunction(percentFormat)));

    layout.add(std::make_unique<juce::AudioParameterBool>(
        juce::ParameterID { ParamIDs::reverse, 1 },
        "Reverse",
        false));

    // ADSR Envelope
    layout.add(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID { ParamIDs::attack, 1 },
        "Attack",
        juce::NormalisableRange<float>(0.001f, 5.0f, 0.0001f, 0.35f),
        0.005f,
        juce::AudioParameterFloatAttributes().withStringFromValueFunction(timeFormat)));

    layout.add(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID { ParamIDs::decay, 1 },
        "Decay",
        juce::NormalisableRange<float>(0.001f, 5.0f, 0.0001f, 0.35f),
        0.200f,
        juce::AudioParameterFloatAttributes().withStringFromValueFunction(timeFormat)));

    layout.add(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID { ParamIDs::sustain, 1 },
        "Sustain",
        juce::NormalisableRange<float>(0.0f, 1.0f, 0.001f),
        0.85f,
        juce::AudioParameterFloatAttributes().withStringFromValueFunction(percentFormat)));

    layout.add(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID { ParamIDs::release, 1 },
        "Release",
        juce::NormalisableRange<float>(0.005f, 10.0f, 0.0001f, 0.35f),
        0.150f,
        juce::AudioParameterFloatAttributes().withStringFromValueFunction(timeFormat)));

    // Filter (Off / Low-Pass / High-Pass)
    layout.add(std::make_unique<juce::AudioParameterChoice>(
        juce::ParameterID { ParamIDs::filterMode, 1 },
        "Filter Mode",
        juce::StringArray { "Off", "Low-Pass", "High-Pass" },
        static_cast<int>(FilterMode::LowPass)));

    layout.add(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID { ParamIDs::filterCutoff, 1 },
        "Filter Cutoff",
        juce::NormalisableRange<float>(20.0f, 20000.0f, 0.1f, 0.25f),
        20000.0f,
        juce::AudioParameterFloatAttributes().withStringFromValueFunction(freqFormat)));

    layout.add(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID { ParamIDs::filterResonance, 1 },
        "Filter Resonance",
        juce::NormalisableRange<float>(0.5f, 10.0f, 0.01f, 0.4f),
        0.71f,
        juce::AudioParameterFloatAttributes().withStringFromValueFunction([](float value, int) {
            return "Q " + juce::String(value, 2);
        })));

    // Velocity
    layout.add(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID { ParamIDs::velSensitivity, 1 },
        "Velocity Sensitivity",
        juce::NormalisableRange<float>(0.0f, 1.0f, 0.001f),
        0.75f,
        juce::AudioParameterFloatAttributes().withStringFromValueFunction(percentFormat)));

    layout.add(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID { ParamIDs::velCurve, 1 },
        "Velocity Curve",
        juce::NormalisableRange<float>(-1.0f, 1.0f, 0.01f),
        0.0f,
        juce::AudioParameterFloatAttributes().withStringFromValueFunction([](float value, int) {
            if (std::abs(value) < 0.02f)
                return juce::String("Linear");
            return (value < 0.0f ? juce::String("Soft ") : juce::String("Hard "))
                   + juce::String(std::abs(value) * 100.0f, 0) + "%";
        })));

    // Pitch & Output
    layout.add(std::make_unique<juce::AudioParameterInt>(
        juce::ParameterID { ParamIDs::rootNote, 1 },
        "Root Note",
        0, 127, 60,
        juce::AudioParameterIntAttributes().withStringFromValueFunction([](int value, int) {
            return formatMidiNoteName(value) + " (" + juce::String(value) + ")";
        })));

    layout.add(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID { ParamIDs::tune, 1 },
        "Tune",
        juce::NormalisableRange<float>(-24.0f, 24.0f, 0.01f),
        0.0f,
        juce::AudioParameterFloatAttributes().withStringFromValueFunction([](float value, int) {
            return (value > 0.0f ? "+" : "") + juce::String(value, 2) + " st";
        })));

    layout.add(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID { ParamIDs::outputGain, 1 },
        "Output Gain",
        juce::NormalisableRange<float>(-36.0f, 12.0f, 0.1f),
        0.0f,
        juce::AudioParameterFloatAttributes().withStringFromValueFunction([](float value, int) {
            return (value > 0.0f ? "+" : "") + juce::String(value, 1) + " dB";
        })));

    return layout;
}

} // namespace chroma
