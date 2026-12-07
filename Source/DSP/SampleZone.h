#pragma once

#include "SampleBufferData.h"

#include <juce_core/juce_core.h>
#include <algorithm>
#include <memory>
#include <vector>

namespace chroma
{

/**
 * Immutable description of a single sampler keyzone.
 * Each zone maps a sample to a MIDI note range [lowNote, highNote]
 * with its own pitch root, In/Out trimming, Loop/Crossfade, Reverse, Tune, and Gain.
 */
struct SampleZone
{
    int id = 1;
    juce::String name { "Zone 1" };
    SampleBufferPtr sample;

    int   lowNote       = 0;      // [0, 127]
    int   highNote      = 127;    // [0, 127]
    int   rootNote      = 60;     // [0, 127] (60 = C3)

    float sampleIn      = 0.0f;   // [0.0, 1.0]
    float sampleOut     = 1.0f;   // [0.0, 1.0]
    bool  loopEnabled   = false;
    float loopCrossfade = 0.05f;  // [0.0, 0.45]
    bool  reverse       = false;
    float tuneSemitones = 0.0f;   // [-12.0, +12.0]
    float gainDb        = 0.0f;   // [-24.0, +12.0]

    bool containsNote(int midiNote) const noexcept
    {
        const int lo = std::min(lowNote, highNote);
        const int hi = std::max(lowNote, highNote);
        return midiNote >= lo && midiNote <= hi;
    }

    bool hasValidSample() const noexcept
    {
        return sample != nullptr && sample->isValid();
    }
};

using ZoneList = std::vector<SampleZone>;
using ZoneListPtr = std::shared_ptr<const ZoneList>;

} // namespace chroma
