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
    params.filterMode = chroma::FilterMode::Off;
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
    params.filterMode = chroma::FilterMode::Off;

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
    params.filterMode = chroma::FilterMode::Off;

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
    auto lowSine  = makeSineSample(24000, 100.0f, sr);

    auto measureSteadyRms = [&](const chroma::SampleBufferPtr& sample,
                                chroma::FilterMode mode,
                                float cutoffHz) -> float
    {
        chroma::SamplerEngine engine;
        engine.prepare(sr, 512);

        chroma::SamplerParamsSnapshot params;
        params.attack = 0.001f;
        params.decay = 0.001f;
        params.sustain = 1.0f;
        params.velSensitivity = 0.0f;
        params.filterMode = mode;
        params.filterCutoff = cutoffHz;
        params.filterResonance = 0.71f;

        juce::AudioBuffer<float> out(2, 512);
        juce::MidiBuffer midi;
        midi.addEvent(juce::MidiMessage::noteOn(1, 60, 1.0f), 0);
        engine.processBlock(out, midi, params, sample);

        midi.clear();
        for (int b = 0; b < 6; ++b)
            engine.processBlock(out, midi, params, sample);

        return out.getRMSLevel(0, 0, 512);
    };

    const float highThruLP = measureSteadyRms(highSine, chroma::FilterMode::LowPass, 400.0f);
    const float highThruHP = measureSteadyRms(highSine, chroma::FilterMode::HighPass, 400.0f);
    const float lowThruHP  = measureSteadyRms(lowSine,  chroma::FilterMode::HighPass, 3000.0f);
    const float lowThruLP  = measureSteadyRms(lowSine,  chroma::FilterMode::LowPass, 3000.0f);
    const float highBypass = measureSteadyRms(highSine, chroma::FilterMode::Off, 200.0f);

    check(highThruLP < 0.06f, "Low-Pass at 400 Hz strongly attenuates 8 kHz sine");
    check(highThruHP > 0.60f, "High-Pass at 400 Hz passes 8 kHz sine");
    check(lowThruHP  < 0.06f, "High-Pass at 3 kHz strongly attenuates 100 Hz sine");
    check(lowThruLP  > 0.60f, "Low-Pass at 3 kHz passes 100 Hz sine");
    check(highBypass > 0.65f, "Filter Off bypasses filtering completely");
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
    params.filterMode = chroma::FilterMode::Off;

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
        params.filterMode = chroma::FilterMode::Off;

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
        params.filterMode = chroma::FilterMode::Off;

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
        setParam(chroma::ParamIDs::filterMode, 2.0f); // High-Pass
        setParam(chroma::ParamIDs::filterCutoff, 1200.0f);
        setParam(chroma::ParamIDs::filterResonance, 3.5f);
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
        check(snap.filterMode == chroma::FilterMode::HighPass, "Restored filterMode preserved");
        checkNear(snap.filterCutoff, 1200.0f, 10.0f, "Restored filterCutoff preserved");
        checkNear(snap.filterResonance, 3.5f, 0.05f, "Restored filterResonance preserved");
        checkNear(snap.velSensitivity, 0.6f, 0.005f, "Restored velSensitivity preserved");
        checkNear(snap.velCurve, -0.4f, 0.02f, "Restored velCurve preserved");
        check(restoredProc.getCurrentSample() != nullptr && restoredProc.getCurrentSample()->getNumSamples() == 4800,
              "Restored processor automatically reloads saved audio file");
    }

    tempWav.deleteFile();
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

    std::cout << "ChromaSamplerTests finished: " << gPassed << " passed, " << gFailed << " failed.\n";
    return (gFailed == 0) ? 0 : 1;
}
