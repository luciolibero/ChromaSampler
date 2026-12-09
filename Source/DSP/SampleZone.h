#pragma once

#include "SampleBufferData.h"

#include <juce_core/juce_core.h>
#include <algorithm>
#include <memory>
#include <vector>

namespace chroma
{

enum class ZoneOutputMode : int
{
    AudioOnly = 0,
    MidiOnly = 1,
    AudioAndMidi = 2
};

inline juce::String zoneOutputModeToString(ZoneOutputMode mode)
{
    switch (mode)
    {
        case ZoneOutputMode::MidiOnly:     return "midi";
        case ZoneOutputMode::AudioAndMidi: return "both";
        case ZoneOutputMode::AudioOnly:
        default:                           return "audio";
    }
}

inline ZoneOutputMode zoneOutputModeFromString(const juce::String& s) noexcept
{
    const auto lower = s.trim().toLowerCase();
    if (lower == "midi" || lower == "1")
        return ZoneOutputMode::MidiOnly;
    if (lower == "both" || lower == "audio+midi" || lower == "2")
        return ZoneOutputMode::AudioAndMidi;
    return ZoneOutputMode::AudioOnly;
}

/**
 * Immutable description of a single sampler keyzone.
 * Each zone maps a sample and/or external MIDI output to a MIDI note range [lowNote, highNote]
 * with its own pitch root, In/Out trimming, Loop/Crossfade, Reverse, Tune, Gain, and MIDI routing.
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

    // Per-zone external MIDI OUT routing
    ZoneOutputMode outputMode = ZoneOutputMode::AudioOnly;
    juce::String midiOutDeviceName; // empty = use global MIDI OUT device
    int midiOutSlot    = 0;         // resolved runtime port slot (0 = global, 1..16 = per-zone port)
    int midiOutChannel = 1;         // [1, 16]
    int midiTranspose  = 0;         // [-24, +24] semitones
    int midiProgram    = -1;        // -1 = Off, [0, 127] = Program Change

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

    bool playsInternalAudio() const noexcept
    {
        return outputMode != ZoneOutputMode::MidiOnly;
    }

    bool sendsMidiOut() const noexcept
    {
        return outputMode != ZoneOutputMode::AudioOnly;
    }
};

using ZoneList = std::vector<SampleZone>;
using ZoneListPtr = std::shared_ptr<const ZoneList>;

} // namespace chroma
