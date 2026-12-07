#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_core/juce_core.h>
#include <memory>

namespace chroma
{

/**
 * Immutable container holding a decoded audio sample.
 * Shared across the audio thread and UI thread via std::shared_ptr.
 * Once constructed, its contents are never mutated.
 */
struct SampleBufferData
{
    juce::AudioBuffer<float> buffer;
    double sampleRate = 44100.0;
    juce::String filePath;
    juce::String displayName;

    bool isValid() const noexcept
    {
        return buffer.getNumChannels() > 0 && buffer.getNumSamples() > 0 && sampleRate > 0.0;
    }

    int getNumSamples() const noexcept { return buffer.getNumSamples(); }
    int getNumChannels() const noexcept { return buffer.getNumChannels(); }

    double getLengthInSeconds() const noexcept
    {
        return isValid() ? static_cast<double>(buffer.getNumSamples()) / sampleRate : 0.0;
    }
};

using SampleBufferPtr = std::shared_ptr<const SampleBufferData>;

} // namespace chroma
