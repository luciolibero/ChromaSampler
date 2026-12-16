#include "DSP/SamplerEngine.h"
#include "DSP/SamplerParameters.h"
#include "PluginProcessor.h"

#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_core/juce_core.h>
#include <cmath>
#include <iostream>
#include <stdexcept>
#include <string>

namespace
{

int gPassed = 0;
int gFailed = 0;

void check(bool condition, const std::string& message)
{
    if (condition)
    {
        ++gPassed;
    }
    else
    {
        ++gFailed;
        std::cerr << "[FAIL] " << message << "\n";
    }
}

void checkNear(float actual, float expected, float eps, const std::string& message)
{
    if (std::abs(actual - expected) <= eps)
    {
        ++gPassed;
    }
    else
    {
        ++gFailed;
        std::cerr << "[FAIL] " << message
                  << " (actual=" << actual << ", expected=" << expected << ", eps=" << eps << ")\n";
    }
}

chroma::SampleBufferPtr makeConstantSample(int numSamples, float value, double sampleRate = 48000.0)
{
    auto data = std::make_shared<chroma::SampleBufferData>();
    data->buffer.setSize(2, numSamples);
    for (int ch = 0; ch < 2; ++ch)
        for (int i = 0; i < numSamples; ++i)
            data->buffer.setSample(ch, i, value);
    data->sampleRate = sampleRate;
    data->displayName = "const_test";
    return data;
}

chroma::SampleBufferPtr makeTwoZoneSample(int numSamples, float firstHalfVal, float secondHalfVal, double sampleRate = 48000.0)
{
    auto data = std::make_shared<chroma::SampleBufferData>();
    data->buffer.setSize(2, numSamples);
    const int mid = numSamples / 2;
    for (int ch = 0; ch < 2; ++ch)
    {
        for (int i = 0; i < numSamples; ++i)
            data->buffer.setSample(ch, i, i < mid ? firstHalfVal : secondHalfVal);
    }
    data->sampleRate = sampleRate;
    data->displayName = "two_zone_test";
    return data;
}

chroma::SampleBufferPtr makeSineSample(int numSamples, float freqHz, double sampleRate = 48000.0)
{
    auto data = std::make_shared<chroma::SampleBufferData>();
    data->buffer.setSize(2, numSamples);
    for (int ch = 0; ch < 2; ++ch)
    {
        for (int i = 0; i < numSamples; ++i)
        {
            const float s = std::sin(2.0f * juce::MathConstants<float>::pi * freqHz
                                     * static_cast<float>(i) / static_cast<float>(sampleRate));
            data->buffer.setSample(ch, i, s);
        }
    }
    data->sampleRate = sampleRate;
    data->displayName = "sine_test";
    return data;
}

void testSampleBounds()
{
    const auto [s1, e1] = chroma::SamplerEngine::computeSampleBounds(1000, 0.0f, 1.0f);
    check(s1 == 0 && e1 == 1000, "Full range bounds [0, 1000]");

    const auto [s2, e2] = chroma::SamplerEngine::computeSampleBounds(1000, 0.25f, 0.75f);
    check(s2 >= 249 && s2 <= 251 && e2 == 750, "Quarter-to-three-quarter bounds");

    const auto [s3, e3] = chroma::SamplerEngine::computeSampleBounds(1000, 0.8f, 0.2f);
    check(s3 < e3 && e3 <= 1000, "Inverted bounds remain safely ordered");

    const auto [s4, e4] = chroma::SamplerEngine::computeSampleBounds(0, 0.0f, 1.0f);
    check(s4 == 0 && e4 == 0, "Empty sample yields [0, 0]");
}

void testVelocityMath()
{
    checkNear(chroma::computeVelocityGain(0.5f, 0.0f, 0.0f), 1.0f, 1e-4f, "Sensitivity=0 ignores velocity");
    checkNear(chroma::computeVelocityGain(0.5f, 1.0f, 0.0f), 0.5f, 1e-4f, "Linear velocity curve at 0.5");
    checkNear(chroma::computeVelocityGain(1.0f, 1.0f, 0.8f), 1.0f, 1e-4f, "Max velocity always reaches 1.0");
    checkNear(chroma::computeVelocityGain(0.0f, 1.0f, -0.8f), 0.0f, 1e-4f, "Zero velocity with full sensitivity reaches 0.0");

    const float softGain = chroma::computeVelocityGain(0.5f, 1.0f, -0.5f);
    const float linGain  = chroma::computeVelocityGain(0.5f, 1.0f, 0.0f);
    const float hardGain = chroma::computeVelocityGain(0.5f, 1.0f, 0.5f);
    check(softGain > linGain && linGain > hardGain, "Soft curve > Linear > Hard curve at velocity 0.5");
}

void testInOutTrimming()
{
    constexpr double sr = 48000.0;
    chroma::SamplerEngine engine;
    engine.prepare(sr, 512);

    auto sample = makeTwoZoneSample(4800, 0.25f, 0.75f, sr);

    chroma::SamplerParamsSnapshot params;
    params.sampleIn = 0.55f;
    params.sampleOut = 0.80f;
    params.attack = 0.001f;
    params.decay = 0.001f;
    params.sustain = 1.0f;
    params.release = 0.05f;
    params.velSensitivity = 0.0f;
    params.lpFilterEnabled = false; params.hpFilterEnabled = false;
    params.rootNote = 60;

    juce::AudioBuffer<float> out(2, 512);
    juce::MidiBuffer midi;
    midi.addEvent(juce::MidiMessage::noteOn(1, 60, 1.0f), 0);

    engine.processBlock(out, midi, params, sample);

    checkNear(out.getSample(0, 200), 0.75f, 0.02f, "Sample In skips first half and plays second half");
    check(engine.getActiveVoiceCount() == 1, "Voice is active inside In..Out region");

    midi.clear();
    for (int b = 0; b < 3; ++b)
        engine.processBlock(out, midi, params, sample);

    check(engine.getActiveVoiceCount() == 0, "Voice stops automatically upon reaching Sample Out");
}

void testLoopAndCrossfade()
{
    constexpr double sr = 48000.0;
    chroma::SamplerEngine engine;
    engine.prepare(sr, 512);

    // 1000-sample region repeated over 8 blocks (4096 samples -> >4 loop cycles)
    auto sample = makeConstantSample(2000, 0.6f, sr);

    chroma::SamplerParamsSnapshot params;
    params.sampleIn = 0.25f;      // sample 500
    params.sampleOut = 0.75f;     // sample 1500 (1000-sample loop)
    params.loopEnabled = true;
    params.loopCrossfade = 0.20f; // 200-sample equal-power crossfade
    params.attack = 0.001f;
    params.decay = 0.001f;
    params.sustain = 1.0f;
    params.release = 0.01f;
    params.velSensitivity = 0.0f;
    params.lpFilterEnabled = false; params.hpFilterEnabled = false;

    juce::AudioBuffer<float> out(2, 512);
    juce::MidiBuffer midi;
    midi.addEvent(juce::MidiMessage::noteOn(1, 60, 1.0f), 0);
    engine.processBlock(out, midi, params, sample);

    midi.clear();
    float maxJump = 0.0f;
    float prevSample = out.getSample(0, 511);

    for (int b = 0; b < 8; ++b)
    {
        engine.processBlock(out, midi, params, sample);
        for (int i = 0; i < 512; ++i)
        {
            const float cur = out.getSample(0, i);
            maxJump = std::max(maxJump, std::abs(cur - prevSample));
            prevSample = cur;
        }
    }

    check(engine.getActiveVoiceCount() == 1, "Looped voice stays active across multiple loop cycles");
    check(maxJump < 0.02f, "Equal-power loop crossfade has no discontinuity clicks at loop boundary");
    check(prevSample > 0.55f, "Looped output sustains steady signal");

    // Release should stop the looped voice
    midi.addEvent(juce::MidiMessage::noteOff(1, 60), 0);
    engine.processBlock(out, midi, params, sample);
    midi.clear();
    for (int b = 0; b < 3; ++b)
        engine.processBlock(out, midi, params, sample);

    check(engine.getActiveVoiceCount() == 0, "Looped voice terminates cleanly after Note Off + release");
}

void testReversePlayback()
{
    constexpr double sr = 48000.0;
    chroma::SamplerEngine engine;
    engine.prepare(sr, 512);

    // First half = 0.2, Second half = 0.9
    auto sample = makeTwoZoneSample(2400, 0.2f, 0.9f, sr);

    chroma::SamplerParamsSnapshot params;
    params.sampleIn = 0.0f;
    params.sampleOut = 1.0f;
    params.reverse = true;
    params.loopEnabled = false;
    params.attack = 0.001f;
    params.decay = 0.001f;
    params.sustain = 1.0f;
    params.release = 0.01f;
    params.velSensitivity = 0.0f;
    params.lpFilterEnabled = false; params.hpFilterEnabled = false;

    juce::AudioBuffer<float> out(2, 512);
    juce::MidiBuffer midi;
    midi.addEvent(juce::MidiMessage::noteOn(1, 60, 1.0f), 0);
    engine.processBlock(out, midi, params, sample);

    // Reverse starts from the end (second half = 0.9)
    checkNear(out.getSample(0, 200), 0.9f, 0.03f, "Reverse playback starts from sample tail (0.9)");

    // Advance ~1500 samples into the first half (0.2)
    midi.clear();
    engine.processBlock(out, midi, params, sample); // ~1024
    engine.processBlock(out, midi, params, sample); // ~1536
    checkNear(out.getSample(0, 200), 0.2f, 0.03f, "Reverse playback moves backward into sample head (0.2)");

    // Advance past beginning -> one-shot reverse stops cleanly
    for (int b = 0; b < 3; ++b)
        engine.processBlock(out, midi, params, sample);

    check(engine.getActiveVoiceCount() == 0, "One-shot reverse voice stops upon reaching Sample In");
}

void testFilterLowPassAndHighPass()
{
    constexpr double sr = 48000.0;
    auto highSine = makeSineSample(24000, 8000.0f, sr);
    auto midSine  = makeSineSample(24000, 1000.0f, sr);
    auto lowSine  = makeSineSample(24000, 100.0f, sr);

    auto measureSteadyRms = [&](const chroma::SampleBufferPtr& sample,
                                bool lpOn, float lpCutoffHz,
                                bool hpOn, float hpCutoffHz) -> float
    {
        chroma::SamplerEngine engine;
        engine.prepare(sr, 512);

        chroma::SamplerParamsSnapshot params;
        params.attack = 0.001f;
        params.decay = 0.001f;
        params.sustain = 1.0f;
        params.velSensitivity = 0.0f;
        params.lpFilterEnabled = lpOn;
        params.lpFilterCutoff = lpCutoffHz;
        params.lpFilterResonance = 0.71f;
        params.hpFilterEnabled = hpOn;
        params.hpFilterCutoff = hpCutoffHz;
        params.hpFilterResonance = 0.71f;

        juce::AudioBuffer<float> out(2, 512);
        juce::MidiBuffer midi;
        midi.addEvent(juce::MidiMessage::noteOn(1, 60, 1.0f), 0);
        engine.processBlock(out, midi, params, sample);

        midi.clear();
        for (int b = 0; b < 6; ++b)
            engine.processBlock(out, midi, params, sample);

        return out.getRMSLevel(0, 0, 512);
    };

    const float highThruLP = measureSteadyRms(highSine, true,  400.0f,  false, 20.0f);
    const float highThruHP = measureSteadyRms(highSine, false, 20000.0f, true,  400.0f);
    const float lowThruHP  = measureSteadyRms(lowSine,  false, 20000.0f, true,  3000.0f);
    const float lowThruLP  = measureSteadyRms(lowSine,  true,  3000.0f, false, 20.0f);
    const float highBypass = measureSteadyRms(highSine, false, 200.0f,  false, 5000.0f);

    // Simultaneous LP (2500 Hz) + HP (400 Hz) in series -> band-pass behavior!
    const float lowThruBoth  = measureSteadyRms(lowSine,  true, 2500.0f, true, 400.0f);
    const float midThruBoth  = measureSteadyRms(midSine,  true, 2500.0f, true, 400.0f);
    const float highThruBoth = measureSteadyRms(highSine, true, 2500.0f, true, 400.0f);

    check(highThruLP   < 0.06f, "Low-Pass at 400 Hz strongly attenuates 8 kHz sine");
    check(highThruHP   > 0.60f, "High-Pass at 400 Hz passes 8 kHz sine");
    check(lowThruHP    < 0.06f, "High-Pass at 3 kHz strongly attenuates 100 Hz sine");
    check(lowThruLP    > 0.60f, "Low-Pass at 3 kHz passes 100 Hz sine");
    check(highBypass   > 0.65f, "Both filters off bypasses filtering completely");
    check(lowThruBoth  < 0.08f, "Simultaneous LP+HP attenuates 100 Hz below HP 400 Hz");
    check(midThruBoth  > 0.60f, "Simultaneous LP+HP passes 1 kHz inside [400..2500 Hz]");
    check(highThruBoth < 0.09f, "Simultaneous LP+HP attenuates 8 kHz above LP 2500 Hz");
}

void testAdsrEnvelope()
{
    constexpr double sr = 48000.0;
    chroma::SamplerEngine engine;
    engine.prepare(sr, 480);

    auto sample = makeConstantSample(48000, 1.0f, sr);

    chroma::SamplerParamsSnapshot params;
    params.sampleIn = 0.0f;
    params.sampleOut = 1.0f;
    params.attack = 0.05f;
    params.decay = 0.05f;
    params.sustain = 0.4f;
    params.release = 0.02f;
    params.velSensitivity = 0.0f;
    params.lpFilterEnabled = false; params.hpFilterEnabled = false;

    juce::AudioBuffer<float> out(2, 480);
    juce::MidiBuffer midi;
    midi.addEvent(juce::MidiMessage::noteOn(1, 60, 1.0f), 0);

    engine.processBlock(out, midi, params, sample);
    const float earlyAttack = out.getSample(0, 100);
    const float lateAttack = out.getSample(0, 470);
    check(earlyAttack < lateAttack && lateAttack < 0.35f, "Attack ramps upward gradually");

    midi.clear();
    for (int b = 0; b < 14; ++b)
        engine.processBlock(out, midi, params, sample);

    checkNear(out.getSample(0, 400), 0.4f, 0.03f, "Envelope settles at sustain level (0.4)");

    midi.addEvent(juce::MidiMessage::noteOff(1, 60), 0);
    engine.processBlock(out, midi, params, sample);
    const float midRelease = out.getSample(0, 400);
    check(midRelease < 0.35f && midRelease > 0.01f, "Release fades downward after Note Off");

    midi.clear();
    for (int b = 0; b < 4; ++b)
        engine.processBlock(out, midi, params, sample);

    check(engine.getActiveVoiceCount() == 0, "Voice deactivates once release finishes");
}

void testVelocityAudioScaling()
{
    constexpr double sr = 48000.0;
    auto sample = makeConstantSample(12000, 1.0f, sr);

    auto renderAtVelocity = [&](float vel, float sens, float curve) -> float
    {
        chroma::SamplerEngine engine;
        engine.prepare(sr, 512);
        chroma::SamplerParamsSnapshot params;
        params.attack = 0.001f;
        params.decay = 0.001f;
        params.sustain = 1.0f;
        params.velSensitivity = sens;
        params.velCurve = curve;
        params.lpFilterEnabled = false; params.hpFilterEnabled = false;

        juce::AudioBuffer<float> out(2, 512);
        juce::MidiBuffer midi;
        midi.addEvent(juce::MidiMessage::noteOn(1, 60, vel), 0);
        engine.processBlock(out, midi, params, sample);
        return out.getSample(0, 300);
    };

    const float vHalfLinear = renderAtVelocity(0.5f, 1.0f, 0.0f);
    const float vHalfSoft   = renderAtVelocity(0.5f, 1.0f, -0.5f);
    const float vHalfHard   = renderAtVelocity(0.5f, 1.0f, 0.5f);
    const float vHalfNoSens = renderAtVelocity(0.5f, 0.0f, 0.5f);

    checkNear(vHalfLinear, 0.5f, 0.02f, "Audio amplitude scales linearly with velocity");
    check(vHalfSoft > vHalfLinear + 0.1f, "Soft curve increases rendered amplitude for medium velocity");
    check(vHalfHard < vHalfLinear - 0.1f, "Hard curve reduces rendered amplitude for medium velocity");
    checkNear(vHalfNoSens, 1.0f, 0.02f, "Zero velocity sensitivity outputs full amplitude");
}

void testChromaticPitchAndPolyphony()
{
    constexpr double sr = 48000.0;
    auto sample = makeConstantSample(4800, 0.5f, sr);

    {
        chroma::SamplerEngine engine;
        engine.prepare(sr, 600);
        chroma::SamplerParamsSnapshot params;
        params.rootNote = 60;
        params.attack = 0.001f;
        params.sustain = 1.0f;
        params.velSensitivity = 0.0f;
        params.lpFilterEnabled = false; params.hpFilterEnabled = false;

        juce::AudioBuffer<float> out(2, 600);
        juce::MidiBuffer midi;
        midi.addEvent(juce::MidiMessage::noteOn(1, 72, 1.0f), 0);
        engine.processBlock(out, midi, params, sample);
        midi.clear();

        for (int b = 0; b < 4; ++b)
            engine.processBlock(out, midi, params, sample);

        check(engine.getActiveVoiceCount() == 0, "Octave-up note finishes in half the sample duration");
    }

    {
        chroma::SamplerEngine engine;
        engine.prepare(sr, 256);
        chroma::SamplerParamsSnapshot params;

        juce::AudioBuffer<float> out(2, 256);
        juce::MidiBuffer midi;
        for (int n = 0; n < chroma::SamplerEngine::kMaxVoices + 6; ++n)
            midi.addEvent(juce::MidiMessage::noteOn(1, 48 + n, 0.8f), n);

        engine.processBlock(out, midi, params, sample);
        check(engine.getActiveVoiceCount() == chroma::SamplerEngine::kMaxVoices,
              "Polyphony caps cleanly at kMaxVoices via voice stealing");
    }
}

void testProcessorWavLoadAndStateRoundTrip()
{
    const juce::File tempWav = juce::File::getSpecialLocation(juce::File::tempDirectory)
                                   .getChildFile("chroma_sampler_unit_test.wav");
    tempWav.deleteFile();

    {
        juce::WavAudioFormat wavFormat;
        auto fileStream = tempWav.createOutputStream();
        check(fileStream != nullptr && fileStream->openedOk(), "Create temp WAV stream");

        if (fileStream != nullptr)
        {
            std::unique_ptr<juce::OutputStream> stream(std::move(fileStream));
            juce::AudioFormatWriterOptions options;
            options = options.withSampleRate(48000.0).withNumChannels(2).withBitsPerSample(16);
            auto writer = wavFormat.createWriterFor(stream, options);
            check(writer != nullptr, "Create WAV writer");
            if (writer != nullptr)
            {
                juce::AudioBuffer<float> buf(2, 4800);
                for (int ch = 0; ch < 2; ++ch)
                    for (int i = 0; i < 4800; ++i)
                        buf.setSample(ch, i, 0.5f * std::sin(2.0f * juce::MathConstants<float>::pi * 440.0f * static_cast<float>(i) / 48000.0f));
                writer->writeFromAudioSampleBuffer(buf, 0, 4800);
            }
        }
    }

    juce::MemoryBlock savedState;
    {
        ChromaSamplerAudioProcessor proc;
        proc.prepareToPlay(48000.0, 512);

        juce::String err;
        check(proc.loadSampleFromFile(tempWav, err), "Processor loads WAV file cleanly");
        check(proc.getCurrentSample() != nullptr && proc.getCurrentSample()->getNumSamples() == 4800,
              "Loaded sample has expected frame count");

        auto setParam = [&](const char* id, float plainVal)
        {
            if (auto* p = proc.getAPVTS().getParameter(id))
                p->setValueNotifyingHost(p->convertTo0to1(plainVal));
        };

        setParam(chroma::ParamIDs::sampleIn, 0.2f);
        setParam(chroma::ParamIDs::sampleOut, 0.85f);
        setParam(chroma::ParamIDs::loopEnabled, 1.0f);
        setParam(chroma::ParamIDs::loopCrossfade, 0.18f);
        setParam(chroma::ParamIDs::reverse, 1.0f);
        setParam(chroma::ParamIDs::attack, 0.12f);
        setParam(chroma::ParamIDs::lpFilterEnabled, 1.0f);
        setParam(chroma::ParamIDs::lpFilterCutoff, 3200.0f);
        setParam(chroma::ParamIDs::lpFilterResonance, 2.8f);
        setParam(chroma::ParamIDs::hpFilterEnabled, 1.0f);
        setParam(chroma::ParamIDs::hpFilterCutoff, 350.0f);
        setParam(chroma::ParamIDs::hpFilterResonance, 1.9f);
        setParam(chroma::ParamIDs::velSensitivity, 0.6f);
        setParam(chroma::ParamIDs::velCurve, -0.4f);

        proc.getStateInformation(savedState);
        check(savedState.getSize() > 0, "State serialized to non-empty XML block");
    }

    {
        ChromaSamplerAudioProcessor restoredProc;
        restoredProc.prepareToPlay(48000.0, 512);
        restoredProc.setStateInformation(savedState.getData(), static_cast<int>(savedState.getSize()));

        const auto snap = restoredProc.readCurrentParameters();
        checkNear(snap.sampleIn, 0.2f, 0.005f, "Restored sampleIn preserved");
        checkNear(snap.sampleOut, 0.85f, 0.005f, "Restored sampleOut preserved");
        check(snap.loopEnabled == true, "Restored loopEnabled preserved");
        checkNear(snap.loopCrossfade, 0.18f, 0.005f, "Restored loopCrossfade preserved");
        check(snap.reverse == true, "Restored reverse preserved");
        checkNear(snap.attack, 0.12f, 0.005f, "Restored attack preserved");
        check(snap.lpFilterEnabled == true, "Restored lpFilterEnabled preserved");
        checkNear(snap.lpFilterCutoff, 3200.0f, 20.0f, "Restored lpFilterCutoff preserved");
        checkNear(snap.lpFilterResonance, 2.8f, 0.05f, "Restored lpFilterResonance preserved");
        check(snap.hpFilterEnabled == true, "Restored hpFilterEnabled preserved");
        checkNear(snap.hpFilterCutoff, 350.0f, 10.0f, "Restored hpFilterCutoff preserved");
        checkNear(snap.hpFilterResonance, 1.9f, 0.05f, "Restored hpFilterResonance preserved");
        checkNear(snap.velSensitivity, 0.6f, 0.005f, "Restored velSensitivity preserved");
        checkNear(snap.velCurve, -0.4f, 0.02f, "Restored velCurve preserved");
        check(restoredProc.getCurrentSample() != nullptr && restoredProc.getCurrentSample()->getNumSamples() == 4800,
              "Restored processor automatically reloads saved audio file");
    }

    tempWav.deleteFile();
}

void testMultiZoneSplitsAndLayers()
{
    constexpr double sr = 48000.0;
    auto sampleA = makeConstantSample(12000, 0.30f, sr);
    auto sampleB = makeConstantSample(12000, 0.70f, sr);

    // 1. Split keyboard: Zone 1 [36..59] -> 0.30, Zone 2 [60..84] -> 0.70
    {
        chroma::SamplerEngine engine;
        engine.prepare(sr, 512);

        auto zones = std::make_shared<chroma::ZoneList>();
        chroma::SampleZone z1;
        z1.id = 1; z1.sample = sampleA; z1.lowNote = 36; z1.highNote = 59; z1.rootNote = 48;
        chroma::SampleZone z2;
        z2.id = 2; z2.sample = sampleB; z2.lowNote = 60; z2.highNote = 84; z2.rootNote = 72;
        zones->push_back(z1);
        zones->push_back(z2);

        chroma::SamplerParamsSnapshot params;
        params.attack = 0.001f; params.decay = 0.001f; params.sustain = 1.0f;
        params.velSensitivity = 0.0f; params.lpFilterEnabled = false; params.hpFilterEnabled = false;

        juce::AudioBuffer<float> out(2, 512);
        juce::MidiBuffer midi;

        // Out-of-range note (30) should stay silent
        midi.addEvent(juce::MidiMessage::noteOn(1, 30, 1.0f), 0);
        engine.processBlock(out, midi, params, zones, 1);
        check(engine.getActiveVoiceCount() == 0, "Note outside all keyzones triggers 0 voices");
        checkNear(out.getSample(0, 200), 0.0f, 1e-4f, "Note outside all keyzones outputs silence");

        // Note 48 -> Zone 1 only (0.30)
        midi.clear();
        midi.addEvent(juce::MidiMessage::noteOn(1, 48, 1.0f), 0);
        engine.processBlock(out, midi, params, zones, 1);
        check(engine.getActiveVoiceCount() == 1, "Note inside Zone 1 triggers 1 voice");
        checkNear(out.getSample(0, 200), 0.30f, 0.02f, "Zone 1 sample renders at 0.30");

        // Release Zone 1, trigger Note 72 -> Zone 2 only (0.70)
        engine.reset();
        midi.clear();
        midi.addEvent(juce::MidiMessage::noteOn(1, 72, 1.0f), 0);
        engine.processBlock(out, midi, params, zones, 2);
        check(engine.getActiveVoiceCount() == 1, "Note inside Zone 2 triggers 1 voice");
        checkNear(out.getSample(0, 200), 0.70f, 0.02f, "Zone 2 sample renders at 0.70");
    }

    // 2. Overlapping layer: Note 60 triggers BOTH zones (0.30 + 0.70 = 1.00)
    {
        chroma::SamplerEngine engine;
        engine.prepare(sr, 512);

        auto zones = std::make_shared<chroma::ZoneList>();
        chroma::SampleZone z1;
        z1.id = 1; z1.sample = sampleA; z1.lowNote = 48; z1.highNote = 72; z1.rootNote = 60;
        chroma::SampleZone z2;
        z2.id = 2; z2.sample = sampleB; z2.lowNote = 60; z2.highNote = 84; z2.rootNote = 60;
        zones->push_back(z1);
        zones->push_back(z2);

        chroma::SamplerParamsSnapshot params;
        params.attack = 0.001f; params.decay = 0.001f; params.sustain = 1.0f;
        params.velSensitivity = 0.0f; params.lpFilterEnabled = false; params.hpFilterEnabled = false;

        juce::AudioBuffer<float> out(2, 512);
        juce::MidiBuffer midi;
        midi.addEvent(juce::MidiMessage::noteOn(1, 60, 1.0f), 0);
        engine.processBlock(out, midi, params, zones, 1);
        check(engine.getActiveVoiceCount() == 2, "Overlapping keyzones layer both voices on shared note");
        checkNear(out.getSample(0, 200), 1.00f, 0.03f, "Layered zones sum cleanly (0.30 + 0.70)");
    }

    // 3. Processor multi-zone addZone, setZoneRange, and state save/restore
    {
        const juce::File wav1 = juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("chroma_z1.wav");
        const juce::File wav2 = juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("chroma_z2.wav");
        auto writeWav = [&](const juce::File& f, float val)
        {
            f.deleteFile();
            juce::WavAudioFormat fmt;
            if (auto fs = f.createOutputStream())
            {
                std::unique_ptr<juce::OutputStream> os(std::move(fs));
                juce::AudioFormatWriterOptions opt;
                opt = opt.withSampleRate(48000.0).withNumChannels(1).withBitsPerSample(16);
                if (auto w = fmt.createWriterFor(os, opt))
                {
                    juce::AudioBuffer<float> b(1, 2400);
                    for (int i = 0; i < 2400; ++i) b.setSample(0, i, val);
                    w->writeFromAudioSampleBuffer(b, 0, 2400);
                }
            }
        };
        writeWav(wav1, 0.25f);
        writeWav(wav2, 0.75f);

        juce::MemoryBlock stateBlock;
        {
            ChromaSamplerAudioProcessor proc;
            proc.prepareToPlay(48000.0, 512);
            juce::String err;
            check(proc.loadSampleForZone(0, wav1, err), "Load WAV into Zone 0");
            const int z2Idx = proc.addZone();
            check(z2Idx == 1, "addZone returns index 1");
            check(proc.loadSampleForZone(1, wav2, err), "Load WAV into Zone 1");
            proc.setZoneRange(0, 36, 55);
            proc.setZoneRange(1, 56, 88);
            proc.setZoneGainDb(1, -6.0f);
            proc.getStateInformation(stateBlock);
        }

        {
            ChromaSamplerAudioProcessor restored;
            restored.prepareToPlay(48000.0, 512);
            restored.setStateInformation(stateBlock.getData(), static_cast<int>(stateBlock.getSize()));
            auto zs = restored.getZonesSnapshot();
            check(zs != nullptr && zs->size() == 2, "Restored processor has 2 zones");
            if (zs && zs->size() == 2)
            {
                check((*zs)[0].lowNote == 36 && (*zs)[0].highNote == 55, "Restored Zone 0 note range [36..55]");
                check((*zs)[1].lowNote == 56 && (*zs)[1].highNote == 88, "Restored Zone 1 note range [56..88]");
                checkNear((*zs)[1].gainDb, -6.0f, 0.05f, "Restored Zone 1 gainDb (-6 dB)");
                check((*zs)[0].hasValidSample() && (*zs)[1].hasValidSample(), "Both zone WAV files reloaded on state recall");
            }
        }

        wav1.deleteFile();
        wav2.deleteFile();
    }
}

void testSaveAndLoadSetFile()
{
    const juce::File setFile = juce::File::getSpecialLocation(juce::File::tempDirectory)
                                   .getChildFile("chroma_portable_test.chromaset");
    setFile.deleteFile();

    {
        ChromaSamplerAudioProcessor proc;
        proc.prepareToPlay(48000.0, 512);

        // Two in-memory samples (no disk path -> forces WAV Base64 embedding)
        proc.setZoneSampleData(0, makeConstantSample(2400, 0.35f, 48000.0));
        proc.setZoneRange(0, 24, 59);
        proc.addZone();
        proc.setZoneSampleData(1, makeConstantSample(2400, 0.65f, 48000.0));
        proc.setZoneRange(1, 60, 96);
        proc.setZoneGainDb(1, -3.5f);

        auto setP = [&](const char* id, float v)
        {
            if (auto* p = proc.getAPVTS().getParameter(id))
                p->setValueNotifyingHost(p->convertTo0to1(v));
        };
        setP(chroma::ParamIDs::sampleIn, 0.15f);
        setP(chroma::ParamIDs::sampleOut, 0.85f);
        setP(chroma::ParamIDs::loopEnabled, 1.0f);
        setP(chroma::ParamIDs::reverse, 1.0f);
        setP(chroma::ParamIDs::lpFilterEnabled, 1.0f);
        setP(chroma::ParamIDs::lpFilterCutoff, 4200.0f);
        setP(chroma::ParamIDs::lpFilterResonance, 2.2f);
        setP(chroma::ParamIDs::hpFilterEnabled, 1.0f);
        setP(chroma::ParamIDs::hpFilterCutoff, 280.0f);
        setP(chroma::ParamIDs::hpFilterResonance, 1.4f);
        setP(chroma::ParamIDs::velSensitivity, 0.55f);

        juce::String err;
        check(proc.saveSetToFile(setFile, err), "saveSetToFile succeeds");
        check(setFile.existsAsFile() && setFile.getSize() > 100, "Saved .chromaset file exists and is non-empty");
        check(setFile.loadFileAsString().contains("CQLab"), "Set file contains CQLab author branding");
    }

    {
        ChromaSamplerAudioProcessor loaded;
        loaded.prepareToPlay(48000.0, 512);
        juce::String err;
        check(loaded.loadSetFromFile(setFile, err), "loadSetFromFile succeeds");

        auto zs = loaded.getZonesSnapshot();
        check(zs != nullptr && zs->size() == 2, "Loaded set restores 2 zones");
        if (zs && zs->size() == 2)
        {
            check((*zs)[0].lowNote == 24 && (*zs)[0].highNote == 59, "Loaded Zone 0 range [24..59]");
            check((*zs)[1].lowNote == 60 && (*zs)[1].highNote == 96, "Loaded Zone 1 range [60..96]");
            checkNear((*zs)[1].sampleIn, 0.15f, 0.005f, "Loaded Zone 1 sampleIn");
            checkNear((*zs)[1].sampleOut, 0.85f, 0.005f, "Loaded Zone 1 sampleOut");
            check((*zs)[1].loopEnabled && (*zs)[1].reverse, "Loaded Zone 1 loop & reverse");
            checkNear((*zs)[1].gainDb, -3.5f, 0.05f, "Loaded Zone 1 gainDb");
            check((*zs)[0].hasValidSample() && (*zs)[0].sample->getNumSamples() == 2400, "Zone 0 embedded WAV decoded");
            check((*zs)[1].hasValidSample() && (*zs)[1].sample->getNumSamples() == 2400, "Zone 1 embedded WAV decoded");
        }

        const auto snap = loaded.readCurrentParameters();
        check(snap.lpFilterEnabled == true, "Loaded global lpFilterEnabled restored");
        checkNear(snap.lpFilterCutoff, 4200.0f, 25.0f, "Loaded global lpFilterCutoff restored");
        checkNear(snap.lpFilterResonance, 2.2f, 0.05f, "Loaded global lpFilterResonance restored");
        check(snap.hpFilterEnabled == true, "Loaded global hpFilterEnabled restored");
        checkNear(snap.hpFilterCutoff, 280.0f, 10.0f, "Loaded global hpFilterCutoff restored");
        checkNear(snap.hpFilterResonance, 1.4f, 0.05f, "Loaded global hpFilterResonance restored");
        checkNear(snap.velSensitivity, 0.55f, 0.01f, "Loaded global velSensitivity restored");
    }

    setFile.deleteFile();
}

void testMemoryTelemetryAndMidiConfig()
{
    ChromaSamplerAudioProcessor proc;
    proc.prepareToPlay(48000.0, 512);

    check(proc.getTotalSampleMemoryBytes() == 0, "Empty processor starts at 0 sample bytes");
    check(!proc.isMemorySaturated(), "Empty processor is not memory saturated");

    // 10000 stereo float32 samples = 10000 * 2 * 4 = 80000 bytes
    proc.setZoneSampleData(0, makeConstantSample(10000, 0.5f, 48000.0));
    check(proc.getTotalSampleMemoryBytes() == 80000, "Single stereo zone reports exact byte count (80000)");

    proc.addZone();
    proc.setZoneSampleData(1, makeConstantSample(5000, 0.5f, 48000.0));
    check(proc.getTotalSampleMemoryBytes() == 120000, "Two stereo zones sum exact byte count (120000)");
    check(proc.getMemoryUsageRatio() > 0.0f && proc.getMemoryUsageRatio() < 0.01f, "Memory ratio scales cleanly against budget");

    // MIDI output channel clamping and safe Off selection
    proc.setMidiOutputChannel(0);
    check(proc.getMidiOutputChannel() == 1, "MIDI output channel clamps lower bound to 1");
    proc.setMidiOutputChannel(25);
    check(proc.getMidiOutputChannel() == 16, "MIDI output channel clamps upper bound to 16");
    proc.setMidiOutputChannel(7);
    check(proc.getMidiOutputChannel() == 7, "MIDI output channel stores valid channel 7");
    check(proc.selectMidiInputDevice({}), "Clearing MIDI input device succeeds");
    check(proc.selectMidiOutputDevice({}), "Clearing MIDI output device succeeds");
}

void testPerZoneMidiOutRoutingAndPanic()
{
    ChromaSamplerAudioProcessor proc;
    proc.prepareToPlay(48000.0, 512);

    // Zone 0: Solo Audio [24..59] with sample
    proc.setZoneSampleData(0, makeConstantSample(4096, 0.5f, 48000.0));
    proc.setZoneRange(0, 24, 59);
    proc.setZoneOutputMode(0, chroma::ZoneOutputMode::AudioOnly);

    // Zone 1: Solo MIDI [60..96], Channel 3, Transpose +12, Program 42 (even with sample loaded -> must output ZERO audio!)
    proc.addZone();
    proc.setZoneSampleData(1, makeConstantSample(4096, 0.8f, 48000.0));
    proc.setZoneRange(1, 60, 96);
    proc.setZoneOutputMode(1, chroma::ZoneOutputMode::MidiOnly);
    proc.setZoneMidiOutChannel(1, 3);
    proc.setZoneMidiTranspose(1, 12);
    proc.setZoneMidiProgram(1, 42);

    // Zone 2: Audio + MIDI [60..84], Channel 5, Transpose -12
    proc.addZone();
    proc.setZoneSampleData(2, makeConstantSample(4096, 0.4f, 48000.0));
    proc.setZoneRange(2, 60, 84);
    proc.setZoneOutputMode(2, chroma::ZoneOutputMode::AudioAndMidi);
    proc.setZoneMidiOutChannel(2, 5);
    proc.setZoneMidiTranspose(2, -12);
    proc.setZoneMidiProgram(2, 17);

    // 1. Playing note 48 (only in Solo Audio Zone 0) -> produces audio, emits ZERO MIDI OUT
    {
        juce::AudioBuffer<float> buf(2, 256);
        juce::MidiBuffer midi;
        midi.addEvent(juce::MidiMessage::noteOn(1, 48, static_cast<uint8_t>(100)), 0);
        proc.processBlock(buf, midi);
        const auto events = proc.drainPendingMidiOutputForTesting();
        check(events.empty(), "Solo Audio zone emits zero MIDI OUT messages");
        check(buf.getMagnitude(0, 256) > 0.1f, "Solo Audio zone produces internal audio");
    }

    // 2. Playing note 90 (ONLY in Solo MIDI Zone 1, outside Zone 2) -> emits MIDI Ch 3 note 102 vel 95, ZERO new audio
    {
        proc.triggerPanic();
        juce::AudioBuffer<float> clearBuf(2, 64);
        juce::MidiBuffer emptyMidi;
        proc.processBlock(clearBuf, emptyMidi);
        proc.drainPendingMidiOutputForTesting();

        juce::AudioBuffer<float> buf(2, 256);
        juce::MidiBuffer midi;
        midi.addEvent(juce::MidiMessage::noteOn(1, 90, static_cast<uint8_t>(95)), 0);
        proc.processBlock(buf, midi);
        const auto events = proc.drainPendingMidiOutputForTesting();

        check(buf.getMagnitude(0, 256) < 1e-5f, "Solo MIDI zone produces zero internal audio even with sample present");
        check(events.size() == 1, "Solo MIDI zone emits exactly 1 Note On event");
        if (events.size() == 1)
        {
            const juce::MidiMessage m(events[0].data, events[0].size);
            check(m.isNoteOn() && m.getChannel() == 3 && m.getNoteNumber() == 102 && m.getVelocity() == 95,
                  "Solo MIDI emits Ch 3, transposed note 90+12=102, original velocity 95");
        }

        // Anti-stuck-note test: change transpose (-36 = -3 Oct) and channel WHILE note 90 is held!
        proc.setZoneMidiTranspose(1, -36);
        proc.setZoneMidiOutChannel(1, 9);
        {
            auto zs = proc.getZonesSnapshot();
            check(zs != nullptr && (*zs)[1].midiTranspose == -36, "Per-zone MIDI transpose supports -36 st (-3 Oct)");
            proc.setZoneMidiTranspose(1, 48);
            zs = proc.getZonesSnapshot();
            check(zs != nullptr && (*zs)[1].midiTranspose == 36, "Per-zone MIDI transpose clamps upper bound to +36 st (+3 Oct)");
        }

        juce::MidiBuffer midiOff;
        midiOff.addEvent(juce::MidiMessage::noteOff(1, 90, static_cast<uint8_t>(0)), 0);
        proc.processBlock(buf, midiOff);
        const auto offEvents = proc.drainPendingMidiOutputForTesting();
        check(offEvents.size() == 1, "Note Off releases tracked note cleanly");
        if (offEvents.size() == 1)
        {
            const juce::MidiMessage m(offEvents[0].data, offEvents[0].size);
            check(m.isNoteOff() && m.getChannel() == 3 && m.getNoteNumber() == 102,
                  "Anti-stuck-note sends Note Off on original Ch 3 / note 102 despite live transpose/channel change");
        }

        // Restore Zone 1 settings
        proc.setZoneMidiTranspose(1, 12);
        proc.setZoneMidiOutChannel(1, 3);
    }

    // 3. Playing note 60 (overlaps Zone 1 Solo MIDI Ch3 +12 AND Zone 2 Audio+MIDI Ch5 -12)
    {
        juce::AudioBuffer<float> buf(2, 256);
        juce::MidiBuffer midi;
        midi.addEvent(juce::MidiMessage::noteOn(1, 60, static_cast<uint8_t>(110)), 0);
        proc.processBlock(buf, midi);
        const auto events = proc.drainPendingMidiOutputForTesting();
        check(buf.getMagnitude(0, 256) > 0.1f, "Audio + MIDI zone produces internal audio");
        check(events.size() == 2, "Overlapping MIDI zones emit 2 separate Note On events");
        if (events.size() == 2)
        {
            const juce::MidiMessage m1(events[0].data, events[0].size);
            const juce::MidiMessage m2(events[1].data, events[1].size);
            check(m1.getChannel() == 3 && m1.getNoteNumber() == 72 && m1.getVelocity() == 110,
                  "Zone 1 emits Ch 3 note 72 (+12)");
            check(m2.getChannel() == 5 && m2.getNoteNumber() == 48 && m2.getVelocity() == 110,
                  "Zone 2 emits Ch 5 note 48 (-12)");
        }
    }

    // 4. Sustain CC64 & Pitch Bend forwarded to active MIDI channels (Ch 3 & Ch 5)
    {
        juce::AudioBuffer<float> buf(2, 128);
        juce::MidiBuffer midi;
        midi.addEvent(juce::MidiMessage::controllerEvent(1, 64, 127), 0);
        midi.addEvent(juce::MidiMessage::pitchWheel(1, 12000), 16);
        proc.processBlock(buf, midi);
        const auto events = proc.drainPendingMidiOutputForTesting();
        check(events.size() == 4, "CC64 and Pitch Bend forwarded to both active MIDI channels (2x2=4)");
    }

    // 5. Panic silences audio voices and flushes Note Off + Sustain Off + All Notes Off
    {
        proc.triggerPanic();
        juce::AudioBuffer<float> buf(2, 128);
        juce::MidiBuffer empty;
        proc.processBlock(buf, empty);
        const auto events = proc.drainPendingMidiOutputForTesting();
        check(proc.getEngine().getActiveVoiceCount() == 0, "PANIC kills all active internal audio voices");
        check(buf.getMagnitude(0, 128) < 1e-6f, "PANIC clears output buffer");
        check(events.size() >= 6, "PANIC emits Note Offs + CC64=0 + CC123=0 for active MIDI zones");
    }

    // 6. .chromaset persistence round-trip including offline MIDI device fallback + Program Change send
    {
        proc.setZoneMidiOutDeviceName(1, "Roland Phantom Synth X");
        const juce::File setFile = juce::File::getSpecialLocation(juce::File::tempDirectory)
                                       .getChildFile("chroma_midi_zones_test.chromaset");
        setFile.deleteFile();
        juce::String err;
        check(proc.saveSetToFile(setFile, err), "saveSetToFile persists per-zone MIDI fields");

        ChromaSamplerAudioProcessor reloaded;
        reloaded.prepareToPlay(48000.0, 512);
        check(reloaded.loadSetFromFile(setFile, err), "loadSetFromFile restores per-zone MIDI fields");

        auto zs = reloaded.getZonesSnapshot();
        check(zs != nullptr && zs->size() == 3, "Reloaded set has all 3 zones");
        if (zs && zs->size() == 3)
        {
            check((*zs)[0].outputMode == chroma::ZoneOutputMode::AudioOnly, "Zone 0 outputMode restored (AudioOnly)");
            check((*zs)[1].outputMode == chroma::ZoneOutputMode::MidiOnly, "Zone 1 outputMode restored (MidiOnly)");
            check((*zs)[1].midiOutDeviceName == "Roland Phantom Synth X", "Zone 1 midiOutDeviceName preserved");
            check((*zs)[1].midiOutSlot == 0, "Offline Zone 1 MIDI device falls back to global slot 0");
            check((*zs)[1].midiOutChannel == 3 && (*zs)[1].midiTranspose == 12 && (*zs)[1].midiProgram == 42,
                  "Zone 1 channel/transpose/program restored");
            check((*zs)[2].outputMode == chroma::ZoneOutputMode::AudioAndMidi
                  && (*zs)[2].midiOutChannel == 5 && (*zs)[2].midiTranspose == -12 && (*zs)[2].midiProgram == 17,
                  "Zone 2 Audio+MIDI routing restored");
        }
        check(reloaded.getMissingMidiDevicesSummary().contains("Roland Phantom Synth X"),
              "Offline device notice reported cleanly");

        const auto pcEvents = reloaded.drainPendingMidiOutputForTesting();
        check(pcEvents.size() == 2, "loadSetFromFile automatically queues Program Change for both MIDI zones");
        if (pcEvents.size() == 2)
        {
            const juce::MidiMessage p1(pcEvents[0].data, pcEvents[0].size);
            const juce::MidiMessage p2(pcEvents[1].data, pcEvents[1].size);
            check(p1.isProgramChange() && p1.getChannel() == 3 && p1.getProgramChangeNumber() == 42,
                  "Auto Program Change for Zone 1 (Ch 3, PC 42)");
            check(p2.isProgramChange() && p2.getChannel() == 5 && p2.getProgramChangeNumber() == 17,
                  "Auto Program Change for Zone 2 (Ch 5, PC 17)");
        }

        setFile.deleteFile();
    }
}

void testSampleInPreservesOutAndZoom()
{
    ChromaSamplerAudioProcessor proc;
    proc.prepareToPlay(48000.0, 512);
    proc.setZoneSampleData(0, makeConstantSample(4800, 0.5f, 48000.0));

    auto* pIn  = proc.getAPVTS().getParameter(chroma::ParamIDs::sampleIn);
    auto* pOut = proc.getAPVTS().getParameter(chroma::ParamIDs::sampleOut);
    check(pIn != nullptr && pOut != nullptr, "sampleIn and sampleOut parameters exist");

    if (pIn != nullptr && pOut != nullptr)
    {
        // Shorten OUT to 60%, then edit IN to 25%
        pOut->setValueNotifyingHost(pOut->convertTo0to1(0.60f));
        const uint32_t counterBeforeIn = proc.getSampleChangeCounter();

        pIn->setValueNotifyingHost(pIn->convertTo0to1(0.25f));
        const uint32_t counterAfterIn = proc.getSampleChangeCounter();

        const auto snap = proc.readCurrentParameters();
        checkNear(snap.sampleIn, 0.25f, 0.001f, "Editing sampleIn updates sampleIn to 25%");
        checkNear(snap.sampleOut, 0.60f, 0.001f, "Editing sampleIn preserves sampleOut (60%) without resetting");
        check(counterAfterIn == counterBeforeIn, "Editing sampleIn does not increment sampleChangeCounter (preserves waveform zoom)");

        // Verify text-to-value percentage parsing ("25 %" / "25" -> 0.25)
        checkNear(pIn->getValueForText("25 %"), 0.25f, 0.002f, "sampleIn parses '25 %' as 0.25");
        checkNear(pIn->getValueForText("12.5"), 0.125f, 0.002f, "sampleIn parses '12.5' as 0.125");
        checkNear(pOut->getValueForText("75%"), 0.75f, 0.002f, "sampleOut parses '75%' as 0.75");
    }
}

void testResetAllToDefaults()
{
    ChromaSamplerAudioProcessor proc;
    proc.prepareToPlay(48000.0, 512);

    auto setP = [&](const char* id, float v)
    {
        if (auto* p = proc.getAPVTS().getParameter(id))
            p->setValueNotifyingHost(p->convertTo0to1(v));
    };

    // Mutate parameters, add extra zone with sample, and configure MIDI routing
    proc.setZoneSampleData(0, makeConstantSample(4800, 0.5f, 48000.0));
    proc.setZoneRange(0, 36, 59);
    proc.addZone();
    proc.setZoneSampleData(1, makeConstantSample(2400, 0.4f, 48000.0));
    proc.setZoneRange(1, 60, 84);
    proc.setZoneOutputMode(1, chroma::ZoneOutputMode::AudioAndMidi);
    proc.setZoneMidiOutChannel(1, 7);
    proc.setZoneMidiTranspose(1, 12);
    proc.setZoneMidiProgram(1, 25);
    proc.setZoneGainDb(1, -6.0f);
    proc.setMidiOutputChannel(9);

    setP(chroma::ParamIDs::sampleIn, 0.25f);
    setP(chroma::ParamIDs::sampleOut, 0.70f);
    setP(chroma::ParamIDs::loopEnabled, 1.0f);
    setP(chroma::ParamIDs::loopCrossfade, 0.30f);
    setP(chroma::ParamIDs::reverse, 1.0f);
    setP(chroma::ParamIDs::rootNote, 48.0f);
    setP(chroma::ParamIDs::tune, 7.5f);
    setP(chroma::ParamIDs::attack, 0.45f);
    setP(chroma::ParamIDs::decay, 1.2f);
    setP(chroma::ParamIDs::sustain, 0.3f);
    setP(chroma::ParamIDs::release, 2.5f);
    setP(chroma::ParamIDs::lpFilterEnabled, 0.0f);
    setP(chroma::ParamIDs::lpFilterCutoff, 1200.0f);
    setP(chroma::ParamIDs::lpFilterResonance, 4.5f);
    setP(chroma::ParamIDs::hpFilterEnabled, 0.0f);
    setP(chroma::ParamIDs::hpFilterCutoff, 600.0f);
    setP(chroma::ParamIDs::hpFilterResonance, 3.2f);
    setP(chroma::ParamIDs::velSensitivity, 0.15f);
    setP(chroma::ParamIDs::velCurve, -0.75f);
    setP(chroma::ParamIDs::outputGain, -12.0f);

    proc.resetAllToDefaults();

    const auto snap = proc.readCurrentParameters();
    checkNear(snap.sampleIn, 0.0f, 0.001f, "Reset restores sampleIn to 0.0");
    checkNear(snap.sampleOut, 1.0f, 0.001f, "Reset restores sampleOut to 1.0");
    check(snap.loopEnabled == false, "Reset restores loopEnabled to false");
    checkNear(snap.loopCrossfade, 0.05f, 0.002f, "Reset restores loopCrossfade to 0.05");
    check(snap.reverse == false, "Reset restores reverse to false");
    check(snap.rootNote == 60, "Reset restores rootNote to 60 (C3)");
    checkNear(snap.tuneSemitones, 0.0f, 0.01f, "Reset restores tune to 0.0");
    checkNear(snap.attack, 0.005f, 0.002f, "Reset restores attack to 0.005s");
    checkNear(snap.decay, 0.200f, 0.005f, "Reset restores decay to 0.200s");
    checkNear(snap.sustain, 0.85f, 0.005f, "Reset restores sustain to 0.85");
    checkNear(snap.release, 0.150f, 0.005f, "Reset restores release to 0.150s");
    check(snap.lpFilterEnabled == true, "Reset restores lpFilterEnabled to true");
    checkNear(snap.lpFilterCutoff, 20000.0f, 20.0f, "Reset restores lpFilterCutoff to 20000 Hz");
    checkNear(snap.lpFilterResonance, 0.71f, 0.02f, "Reset restores lpFilterResonance to 0.71");
    check(snap.hpFilterEnabled == true, "Reset restores hpFilterEnabled to true");
    checkNear(snap.hpFilterCutoff, 20.0f, 1.0f, "Reset restores hpFilterCutoff to 20 Hz");
    checkNear(snap.hpFilterResonance, 0.71f, 0.02f, "Reset restores hpFilterResonance to 0.71");
    checkNear(snap.velSensitivity, 0.75f, 0.005f, "Reset restores velSensitivity to 0.75");
    checkNear(snap.velCurve, 0.0f, 0.01f, "Reset restores velCurve to 0.0");
    checkNear(snap.outputGainDb, 0.0f, 0.05f, "Reset restores outputGainDb to 0.0 dB");

    auto zs = proc.getZonesSnapshot();
    check(zs != nullptr && zs->size() == 1, "Reset restores single default Zone 1");
    if (zs && zs->size() == 1)
    {
        check((*zs)[0].lowNote == 0 && (*zs)[0].highNote == 127, "Reset Zone 1 covers full MIDI range [0..127]");
        check((*zs)[0].rootNote == 60, "Reset Zone 1 rootNote is 60");
        check((*zs)[0].outputMode == chroma::ZoneOutputMode::AudioOnly, "Reset Zone 1 outputMode is AudioOnly");
        checkNear((*zs)[0].gainDb, 0.0f, 0.01f, "Reset Zone 1 gainDb is 0.0 dB");
        check(!(*zs)[0].hasValidSample(), "Reset Zone 1 has no sample loaded");
    }
    check(proc.getTotalSampleMemoryBytes() == 0, "Reset clears total sample memory to 0 bytes");
    check(proc.getMidiOutputChannel() == 1, "Reset restores MIDI output channel to 1");
    check(proc.getSelectedMidiInputIdentifier().isEmpty(), "Reset clears MIDI input device to default");
    check(proc.getSelectedMidiOutputIdentifier().isEmpty(), "Reset clears MIDI output device to default");
}

} // namespace

int main()
{
    juce::ScopedJuceInitialiser_GUI juceInit;

    testSampleBounds();
    testVelocityMath();
    testInOutTrimming();
    testLoopAndCrossfade();
    testReversePlayback();
    testFilterLowPassAndHighPass();
    testAdsrEnvelope();
    testVelocityAudioScaling();
    testChromaticPitchAndPolyphony();
    testProcessorWavLoadAndStateRoundTrip();
    testMultiZoneSplitsAndLayers();
    testSaveAndLoadSetFile();
    testMemoryTelemetryAndMidiConfig();
    testPerZoneMidiOutRoutingAndPanic();
    testSampleInPreservesOutAndZoom();
    testResetAllToDefaults();

    std::cout << "ChromaSamplerTests finished: " << gPassed << " passed, " << gFailed << " failed.\n";
    return (gFailed == 0) ? 0 : 1;
}
