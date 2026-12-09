#include "SamplerEngine.h"

#include <algorithm>
#include <cmath>

namespace chroma
{

void SamplerEngine::prepare(double sampleRate, int maxBlockSize) noexcept
{
    hostSampleRate = (sampleRate > 0.0) ? sampleRate : 44100.0;
    const juce::uint32 safeBlockSize = static_cast<juce::uint32>(std::max(1, maxBlockSize));

    juce::dsp::ProcessSpec spec;
    spec.sampleRate = hostSampleRate;
    spec.maximumBlockSize = safeBlockSize;
    spec.numChannels = 2;

    for (auto& voice : voices)
    {
        voice.clear();
        voice.adsr.setSampleRate(hostSampleRate);
        voice.lpFilter.prepare(spec);
        voice.lpFilter.setType(juce::dsp::StateVariableTPTFilterType::lowpass);
        voice.lpFilter.setCutoffFrequency(20000.0f);
        voice.lpFilter.setResonance(0.71f);
        voice.lpFilter.reset();

        voice.hpFilter.prepare(spec);
        voice.hpFilter.setType(juce::dsp::StateVariableTPTFilterType::highpass);
        voice.hpFilter.setCutoffFrequency(20.0f);
        voice.hpFilter.setResonance(0.71f);
        voice.hpFilter.reset();
    }

    smoothedOutputGain.reset(hostSampleRate, 0.015);
    smoothedOutputGain.setCurrentAndTargetValue(1.0f);

    smoothedLpCutoff.reset(hostSampleRate, 0.015);
    smoothedLpCutoff.setCurrentAndTargetValue(20000.0f);
    smoothedLpResonance.reset(hostSampleRate, 0.015);
    smoothedLpResonance.setCurrentAndTargetValue(0.71f);

    smoothedHpCutoff.reset(hostSampleRate, 0.015);
    smoothedHpCutoff.setCurrentAndTargetValue(20.0f);
    smoothedHpResonance.reset(hostSampleRate, 0.015);
    smoothedHpResonance.setCurrentAndTargetValue(0.71f);

    sustainPedalDown = false;
    pitchBendSemitones = 0.0f;
    triggerCounter = 0;

    playheadNormalized.store(-1.0f, std::memory_order_relaxed);
    activeVoiceCount.store(0, std::memory_order_relaxed);
    peakLevelLeft.store(0.0f, std::memory_order_relaxed);
    peakLevelRight.store(0.0f, std::memory_order_relaxed);
}

void SamplerEngine::reset() noexcept
{
    allNotesOff(false);
    sustainPedalDown = false;
    pitchBendSemitones = 0.0f;
    playheadNormalized.store(-1.0f, std::memory_order_relaxed);
    activeVoiceCount.store(0, std::memory_order_relaxed);
    peakLevelLeft.store(0.0f, std::memory_order_relaxed);
    peakLevelRight.store(0.0f, std::memory_order_relaxed);
}

std::pair<int, int> SamplerEngine::computeSampleBounds(int numSamples, float normIn, float normOut) noexcept
{
    if (numSamples <= 0)
        return { 0, 0 };

    const float clampedIn = std::clamp(normIn, 0.0f, 1.0f);
    const float clampedOut = std::clamp(normOut, 0.0f, 1.0f);

    int startIdx = static_cast<int>(std::round(clampedIn * static_cast<float>(numSamples - 1)));
    int endIdx = static_cast<int>(std::round(clampedOut * static_cast<float>(numSamples)));

    startIdx = std::clamp(startIdx, 0, numSamples - 1);
    endIdx = std::clamp(endIdx, startIdx + 1, numSamples);

    return { startIdx, endIdx };
}

double SamplerEngine::computePitchIncrement(const SampleBufferData& sample,
                                            int midiNote,
                                            int rootNote,
                                            float tuneSemitones) const noexcept
{
    const double semitoneOffset = static_cast<double>(midiNote - rootNote)
                                + static_cast<double>(tuneSemitones)
                                + static_cast<double>(pitchBendSemitones);
    const double pitchRatio = std::pow(2.0, semitoneOffset / 12.0);
    const double rateRatio = sample.sampleRate / hostSampleRate;
    return std::max(0.001, rateRatio * pitchRatio);
}

float SamplerEngine::interpolateCatmullRom(const float* data, int numSamples, double position) noexcept
{
    if (numSamples <= 0)
        return 0.0f;

    const double clampedPos = std::clamp(position, 0.0, static_cast<double>(numSamples - 1));
    const int i1 = static_cast<int>(clampedPos);
    const float frac = static_cast<float>(clampedPos - static_cast<double>(i1));

    const int i0 = std::max(0, i1 - 1);
    const int i2 = std::min(numSamples - 1, i1 + 1);
    const int i3 = std::min(numSamples - 1, i1 + 2);

    const float y0 = data[i0];
    const float y1 = data[i1];
    const float y2 = data[i2];
    const float y3 = data[i3];

    const float c0 = y1;
    const float c1 = 0.5f * (y2 - y0);
    const float c2 = y0 - 2.5f * y1 + 2.0f * y2 - 0.5f * y3;
    const float c3 = 0.5f * (y3 - y0) + 1.5f * (y1 - y2);

    return ((c3 * frac + c2) * frac + c1) * frac + c0;
}

void SamplerEngine::startVoiceForZone(int midiNote,
                                      float velocity,
                                      const SamplerParamsSnapshot& params,
                                      const SampleZone& zone) noexcept
{
    if (!zone.playsInternalAudio() || !zone.hasValidSample())
        return;

    // Select voice: free voice > oldest releasing voice > oldest active voice
    Voice* chosen = nullptr;

    for (auto& v : voices)
    {
        if (!v.active)
        {
            chosen = &v;
            break;
        }
    }

    if (chosen == nullptr)
    {
        for (auto& v : voices)
        {
            if (v.releasing && (chosen == nullptr || v.triggerOrder < chosen->triggerOrder))
                chosen = &v;
        }
    }

    if (chosen == nullptr)
    {
        for (auto& v : voices)
        {
            if (chosen == nullptr || v.triggerOrder < chosen->triggerOrder)
                chosen = &v;
        }
    }

    if (chosen == nullptr)
        return;

    const auto [startSample, endSample] = computeSampleBounds(
        zone.sample->getNumSamples(), zone.sampleIn, zone.sampleOut);

    chosen->active = true;
    chosen->releasing = false;
    chosen->sustained = false;
    chosen->midiNote = midiNote;
    chosen->zoneId = zone.id;
    chosen->triggerOrder = ++triggerCounter;
    chosen->sample = zone.sample;

    chosen->rootNote = zone.rootNote;
    chosen->tuneSemitones = zone.tuneSemitones;
    chosen->sampleIn = zone.sampleIn;
    chosen->sampleOut = zone.sampleOut;
    chosen->loopEnabled = zone.loopEnabled;
    chosen->loopCrossfade = zone.loopCrossfade;
    chosen->reverse = zone.reverse;
    chosen->zoneGainLinear = juce::Decibels::decibelsToGain(zone.gainDb, -100.0f);

    chosen->sourcePosition = zone.reverse
        ? static_cast<double>(std::max(startSample, endSample - 1))
        : static_cast<double>(startSample);
    chosen->rawVelocity = std::clamp(velocity, 0.0f, 1.0f);
    chosen->velocityGain = computeVelocityGain(chosen->rawVelocity, params.velSensitivity, params.velCurve);
    chosen->pitchIncrement = computePitchIncrement(*zone.sample, midiNote, zone.rootNote, zone.tuneSemitones);

    juce::ADSR::Parameters adsrParams;
    adsrParams.attack  = std::max(0.0005f, params.attack);
    adsrParams.decay   = std::max(0.0005f, params.decay);
    adsrParams.sustain = std::clamp(params.sustain, 0.0f, 1.0f);
    adsrParams.release = std::max(0.001f, params.release);

    chosen->adsr.setSampleRate(hostSampleRate);
    chosen->adsr.setParameters(adsrParams);
    chosen->adsr.reset();
    chosen->adsr.noteOn();

    const float maxCutoff = static_cast<float>(std::min(20000.0, hostSampleRate * 0.45));
    const float safeLpCutoff = std::clamp(params.lpFilterCutoff, 20.0f, maxCutoff);
    const float safeLpReso   = std::clamp(params.lpFilterResonance, 0.5f, 10.0f);
    const float safeHpCutoff = std::clamp(params.hpFilterCutoff, 20.0f, maxCutoff);
    const float safeHpReso   = std::clamp(params.hpFilterResonance, 0.5f, 10.0f);

    const bool lpActive = params.lpFilterEnabled && (safeLpCutoff < maxCutoff - 1.0f || safeLpReso > 0.72f);
    const bool hpActive = params.hpFilterEnabled && (safeHpCutoff > 20.05f || safeHpReso > 0.72f);

    chosen->lastLpActive = lpActive;
    chosen->lpFilter.setCutoffFrequency(safeLpCutoff);
    chosen->lpFilter.setResonance(safeLpReso);
    chosen->lpFilter.reset();

    chosen->lastHpActive = hpActive;
    chosen->hpFilter.setCutoffFrequency(safeHpCutoff);
    chosen->hpFilter.setResonance(safeHpReso);
    chosen->hpFilter.reset();

    lastVelocity.store(chosen->rawVelocity, std::memory_order_relaxed);
    lastVelocityCounter.fetch_add(1, std::memory_order_relaxed);
}

void SamplerEngine::stopVoice(int midiNote) noexcept
{
    for (auto& v : voices)
    {
        if (v.active && !v.releasing && v.midiNote == midiNote)
        {
            if (sustainPedalDown)
            {
                v.sustained = true;
            }
            else
            {
                v.releasing = true;
                v.adsr.noteOff();
            }
        }
    }
}

void SamplerEngine::releaseSustainedVoices() noexcept
{
    for (auto& v : voices)
    {
        if (v.active && v.sustained && !v.releasing)
        {
            v.sustained = false;
            v.releasing = true;
            v.adsr.noteOff();
        }
    }
}

void SamplerEngine::allNotesOff(bool allowTailOff) noexcept
{
    for (auto& v : voices)
    {
        if (!v.active)
            continue;

        if (allowTailOff)
        {
            v.sustained = false;
            v.releasing = true;
            v.adsr.noteOff();
        }
        else
        {
            v.clear();
        }
    }
}

void SamplerEngine::handleMidiMessage(const juce::MidiMessage& msg,
                                      const SamplerParamsSnapshot& params,
                                      const SampleZone* zonesData,
                                      size_t numZones) noexcept
{
    if (msg.isNoteOn())
    {
        const float vel = msg.getFloatVelocity();
        if (vel <= 0.0f)
        {
            stopVoice(msg.getNoteNumber());
        }
        else if (zonesData != nullptr && numZones > 0)
        {
            const int note = msg.getNoteNumber();
            for (size_t z = 0; z < numZones; ++z)
            {
                const auto& zone = zonesData[z];
                if (zone.playsInternalAudio() && zone.hasValidSample() && zone.containsNote(note))
                    startVoiceForZone(note, vel, params, zone);
            }
        }
    }
    else if (msg.isNoteOff())
    {
        stopVoice(msg.getNoteNumber());
    }
    else if (msg.isSustainPedalOn())
    {
        sustainPedalDown = true;
    }
    else if (msg.isSustainPedalOff())
    {
        sustainPedalDown = false;
        releaseSustainedVoices();
    }
    else if (msg.isPitchWheel())
    {
        const int wheelValue = msg.getPitchWheelValue(); // 0..16383, center 8192
        pitchBendSemitones = (static_cast<float>(wheelValue - 8192) / 8192.0f) * 2.0f;
    }
    else if (msg.isAllNotesOff())
    {
        allNotesOff(true);
    }
    else if (msg.isAllSoundOff())
    {
        allNotesOff(false);
    }
}

void SamplerEngine::renderSubBlock(juce::AudioBuffer<float>& outputBuffer,
                                   int startSample,
                                   int numSamples,
                                   const SamplerParamsSnapshot& params,
                                   const SampleZone* zonesData,
                                   size_t numZones) noexcept
{
    if (numSamples <= 0)
        return;

    const int numOutChannels = outputBuffer.getNumChannels();
    if (numOutChannels <= 0)
        return;

    juce::ADSR::Parameters adsrParams;
    adsrParams.attack  = std::max(0.0005f, params.attack);
    adsrParams.decay   = std::max(0.0005f, params.decay);
    adsrParams.sustain = std::clamp(params.sustain, 0.0f, 1.0f);
    adsrParams.release = std::max(0.001f, params.release);

    const float maxCutoff = static_cast<float>(std::min(20000.0, hostSampleRate * 0.45));
    const float targetLpCutoff = std::clamp(params.lpFilterCutoff, 20.0f, maxCutoff);
    const float targetLpReso   = std::clamp(params.lpFilterResonance, 0.5f, 10.0f);
    const float targetHpCutoff = std::clamp(params.hpFilterCutoff, 20.0f, maxCutoff);
    const float targetHpReso   = std::clamp(params.hpFilterResonance, 0.5f, 10.0f);

    smoothedLpCutoff.setTargetValue(targetLpCutoff);
    smoothedLpResonance.setTargetValue(targetLpReso);
    smoothedHpCutoff.setTargetValue(targetHpCutoff);
    smoothedHpResonance.setTargetValue(targetHpReso);

    const float lpCutoffForBlock = smoothedLpCutoff.skip(numSamples);
    const float lpResoForBlock   = smoothedLpResonance.skip(numSamples);
    const float hpCutoffForBlock = smoothedHpCutoff.skip(numSamples);
    const float hpResoForBlock   = smoothedHpResonance.skip(numSamples);

    const bool lpActive = params.lpFilterEnabled && (lpCutoffForBlock < maxCutoff - 1.0f || lpResoForBlock > 0.72f);
    const bool hpActive = params.hpFilterEnabled && (hpCutoffForBlock > 20.05f || hpResoForBlock > 0.72f);

    for (auto& voice : voices)
    {
        if (!voice.active)
            continue;

        if (!voice.sample || !voice.sample->isValid())
        {
            voice.clear();
            continue;
        }

        // Refresh live editable zone settings if the zone still exists in zonesData
        if (zonesData != nullptr)
        {
            for (size_t z = 0; z < numZones; ++z)
            {
                if (zonesData[z].id == voice.zoneId)
                {
                    voice.rootNote       = zonesData[z].rootNote;
                    voice.tuneSemitones  = zonesData[z].tuneSemitones;
                    voice.sampleIn       = zonesData[z].sampleIn;
                    voice.sampleOut      = zonesData[z].sampleOut;
                    voice.loopEnabled    = zonesData[z].loopEnabled;
                    voice.loopCrossfade  = zonesData[z].loopCrossfade;
                    voice.reverse        = zonesData[z].reverse;
                    voice.zoneGainLinear = juce::Decibels::decibelsToGain(zonesData[z].gainDb, -100.0f);
                    break;
                }
            }
        }

        const auto& sampleData = *voice.sample;
        const int sampleLength = sampleData.getNumSamples();
        const int sampleChannels = sampleData.getNumChannels();

        const auto [regionStart, regionEnd] = computeSampleBounds(
            sampleLength, voice.sampleIn, voice.sampleOut);
        const double dStart = static_cast<double>(regionStart);
        const double dEnd = static_cast<double>(regionEnd);
        const double dLast = static_cast<double>(std::max(regionStart, regionEnd - 1));
        const double regionLen = std::max(1.0, dEnd - dStart);

        voice.adsr.setParameters(adsrParams);
        voice.pitchIncrement = computePitchIncrement(sampleData, voice.midiNote, voice.rootNote, voice.tuneSemitones);
        voice.velocityGain = computeVelocityGain(voice.rawVelocity, params.velSensitivity, params.velCurve);

        if (hpActive)
        {
            if (!voice.lastHpActive)
                voice.hpFilter.reset();
            voice.hpFilter.setCutoffFrequency(hpCutoffForBlock);
            voice.hpFilter.setResonance(hpResoForBlock);
        }
        voice.lastHpActive = hpActive;

        if (lpActive)
        {
            if (!voice.lastLpActive)
                voice.lpFilter.reset();
            voice.lpFilter.setCutoffFrequency(lpCutoffForBlock);
            voice.lpFilter.setResonance(lpResoForBlock);
        }
        voice.lastLpActive = lpActive;

        const float* srcL = sampleData.buffer.getReadPointer(0);
        const float* srcR = sampleData.buffer.getReadPointer(sampleChannels > 1 ? 1 : 0);

        float* outL = outputBuffer.getWritePointer(0, startSample);
        float* outR = (numOutChannels > 1) ? outputBuffer.getWritePointer(1, startSample) : nullptr;

        const double xfadeLen = (voice.loopEnabled && regionLen >= 4.0)
            ? std::clamp(static_cast<double>(voice.loopCrossfade) * regionLen, 0.0, regionLen * 0.45)
            : 0.0;

        const double maxEdgeFade = regionLen * 0.25;
        const double edgeFadeSamples = (!voice.loopEnabled)
            ? std::min(maxEdgeFade, hostSampleRate * 0.0015 * voice.pitchIncrement)
            : 0.0;

        for (int i = 0; i < numSamples; ++i)
        {
            if (!voice.adsr.isActive())
            {
                voice.clear();
                break;
            }

            if (!voice.reverse)
            {
                if (voice.sourcePosition >= dEnd)
                {
                    if (voice.loopEnabled)
                    {
                        const double overshoot = voice.sourcePosition - dEnd;
                        const double loopSpan = std::max(1.0, regionLen - xfadeLen);
                        voice.sourcePosition = dStart + xfadeLen + std::fmod(overshoot, loopSpan);
                    }
                    else
                    {
                        voice.clear();
                        break;
                    }
                }
                else if (voice.sourcePosition < dStart)
                {
                    voice.sourcePosition = dStart;
                }
            }
            else
            {
                if (voice.sourcePosition < dStart)
                {
                    if (voice.loopEnabled)
                    {
                        const double undershoot = dStart - voice.sourcePosition;
                        const double loopSpan = std::max(1.0, regionLen - xfadeLen);
                        voice.sourcePosition = dLast - xfadeLen - std::fmod(undershoot, loopSpan);
                        if (voice.sourcePosition < dStart)
                            voice.sourcePosition = dLast;
                    }
                    else
                    {
                        voice.clear();
                        break;
                    }
                }
                else if (voice.sourcePosition > dLast)
                {
                    voice.sourcePosition = dLast;
                }
            }

            float sampleL = interpolateCatmullRom(srcL, sampleLength, voice.sourcePosition);
            float sampleR = (sampleChannels > 1)
                ? interpolateCatmullRom(srcR, sampleLength, voice.sourcePosition)
                : sampleL;

            if (voice.loopEnabled && xfadeLen > 1.0)
            {
                if (!voice.reverse)
                {
                    const double fadeStart = dEnd - xfadeLen;
                    if (voice.sourcePosition >= fadeStart)
                    {
                        const double offset = voice.sourcePosition - fadeStart;
                        const float t = std::clamp(static_cast<float>(offset / xfadeLen), 0.0f, 1.0f);
                        const float wOut = std::cos(t * juce::MathConstants<float>::halfPi);
                        const float wIn  = std::sin(t * juce::MathConstants<float>::halfPi);

                        const double headPos = dStart + offset;
                        const float headL = interpolateCatmullRom(srcL, sampleLength, headPos);
                        const float headR = (sampleChannels > 1)
                            ? interpolateCatmullRom(srcR, sampleLength, headPos)
                            : headL;

                        sampleL = sampleL * wOut + headL * wIn;
                        sampleR = sampleR * wOut + headR * wIn;
                    }
                }
                else
                {
                    const double fadeStart = dStart + xfadeLen;
                    if (voice.sourcePosition <= fadeStart)
                    {
                        const double offset = fadeStart - voice.sourcePosition;
                        const float t = std::clamp(static_cast<float>(offset / xfadeLen), 0.0f, 1.0f);
                        const float wOut = std::cos(t * juce::MathConstants<float>::halfPi);
                        const float wIn  = std::sin(t * juce::MathConstants<float>::halfPi);

                        const double headPos = std::clamp(dLast - offset, dStart, dLast);
                        const float headL = interpolateCatmullRom(srcL, sampleLength, headPos);
                        const float headR = (sampleChannels > 1)
                            ? interpolateCatmullRom(srcR, sampleLength, headPos)
                            : headL;

                        sampleL = sampleL * wOut + headL * wIn;
                        sampleR = sampleR * wOut + headR * wIn;
                    }
                }
            }

            if (hpActive)
            {
                sampleL = voice.hpFilter.processSample(0, sampleL);
                sampleR = (outR != nullptr) ? voice.hpFilter.processSample(1, sampleR) : sampleL;
            }

            if (lpActive)
            {
                sampleL = voice.lpFilter.processSample(0, sampleL);
                sampleR = (outR != nullptr) ? voice.lpFilter.processSample(1, sampleR) : sampleL;
            }

            const float env = voice.adsr.getNextSample();

            float edgeFade = 1.0f;
            if (!voice.loopEnabled && edgeFadeSamples > 1.0)
            {
                const double remaining = voice.reverse
                    ? (voice.sourcePosition - dStart)
                    : (dEnd - voice.sourcePosition);
                if (remaining < edgeFadeSamples)
                    edgeFade = std::clamp(static_cast<float>(remaining / edgeFadeSamples), 0.0f, 1.0f);
            }

            const float gain = env * voice.velocityGain * voice.zoneGainLinear * edgeFade;

            outL[i] += sampleL * gain;
            if (outR != nullptr)
                outR[i] += sampleR * gain;

            voice.sourcePosition += voice.reverse ? -voice.pitchIncrement : voice.pitchIncrement;
        }
    }
}

void SamplerEngine::processBlockInternal(juce::AudioBuffer<float>& outputBuffer,
                                         const juce::MidiBuffer& midiMessages,
                                         const SamplerParamsSnapshot& params,
                                         const SampleZone* zonesData,
                                         size_t numZones,
                                         int selectedZoneId) noexcept
{
    const int numSamples = outputBuffer.getNumSamples();
    const int numChannels = outputBuffer.getNumChannels();

    outputBuffer.clear();

    if (numSamples <= 0 || numChannels <= 0)
        return;

    int currentSamplePos = 0;
    for (const auto metadata : midiMessages)
    {
        const int eventPos = std::clamp(metadata.samplePosition, 0, numSamples);
        if (eventPos > currentSamplePos)
        {
            renderSubBlock(outputBuffer, currentSamplePos, eventPos - currentSamplePos, params, zonesData, numZones);
            currentSamplePos = eventPos;
        }

        handleMidiMessage(metadata.getMessage(), params, zonesData, numZones);
    }

    if (currentSamplePos < numSamples)
    {
        renderSubBlock(outputBuffer, currentSamplePos, numSamples - currentSamplePos, params, zonesData, numZones);
    }

    const float targetGain = juce::Decibels::decibelsToGain(params.outputGainDb, -100.0f);
    smoothedOutputGain.setTargetValue(targetGain);

    if (smoothedOutputGain.isSmoothing())
    {
        for (int i = 0; i < numSamples; ++i)
        {
            const float g = smoothedOutputGain.getNextValue();
            for (int ch = 0; ch < numChannels; ++ch)
                outputBuffer.getWritePointer(ch)[i] *= g;
        }
    }
    else
    {
        const float g = smoothedOutputGain.getCurrentValue();
        outputBuffer.applyGain(g);
    }

    int runningVoices = 0;
    const Voice* trackedVoice = nullptr;
    for (const auto& v : voices)
    {
        if (v.active && v.sample && v.sample->isValid())
        {
            ++runningVoices;
            const bool matchesZone = (selectedZoneId <= 0 || v.zoneId == selectedZoneId);
            if (matchesZone && (trackedVoice == nullptr || v.triggerOrder > trackedVoice->triggerOrder))
                trackedVoice = &v;
        }
    }

    activeVoiceCount.store(runningVoices, std::memory_order_relaxed);
    if (trackedVoice != nullptr)
    {
        const float normPos = static_cast<float>(
            trackedVoice->sourcePosition / static_cast<double>(trackedVoice->sample->getNumSamples()));
        playheadNormalized.store(std::clamp(normPos, 0.0f, 1.0f), std::memory_order_relaxed);
    }
    else
    {
        playheadNormalized.store(-1.0f, std::memory_order_relaxed);
    }

    const float pL = outputBuffer.getMagnitude(0, 0, numSamples);
    const float pR = (numChannels > 1) ? outputBuffer.getMagnitude(1, 0, numSamples) : pL;
    peakLevelLeft.store(pL, std::memory_order_relaxed);
    peakLevelRight.store(pR, std::memory_order_relaxed);
}

void SamplerEngine::processBlock(juce::AudioBuffer<float>& outputBuffer,
                                 const juce::MidiBuffer& midiMessages,
                                 const SamplerParamsSnapshot& params,
                                 const ZoneListPtr& zones,
                                 int selectedZoneId) noexcept
{
    const SampleZone* data = (zones != nullptr && !zones->empty()) ? zones->data() : nullptr;
    const size_t count = (zones != nullptr) ? zones->size() : 0;
    processBlockInternal(outputBuffer, midiMessages, params, data, count, selectedZoneId);
}

void SamplerEngine::processBlock(juce::AudioBuffer<float>& outputBuffer,
                                 const juce::MidiBuffer& midiMessages,
                                 const SamplerParamsSnapshot& params,
                                 const SampleBufferPtr& activeSample) noexcept
{
    SampleZone singleZone;
    singleZone.id            = 1;
    singleZone.sample        = activeSample;
    singleZone.lowNote       = 0;
    singleZone.highNote      = 127;
    singleZone.rootNote      = params.rootNote;
    singleZone.sampleIn      = params.sampleIn;
    singleZone.sampleOut     = params.sampleOut;
    singleZone.loopEnabled   = params.loopEnabled;
    singleZone.loopCrossfade = params.loopCrossfade;
    singleZone.reverse       = params.reverse;
    singleZone.tuneSemitones = params.tuneSemitones;
    singleZone.gainDb        = 0.0f;

    processBlockInternal(outputBuffer, midiMessages, params, &singleZone, activeSample ? 1 : 0, 1);
}

} // namespace chroma
