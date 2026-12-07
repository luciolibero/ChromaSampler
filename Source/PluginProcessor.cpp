#include "PluginProcessor.h"
#include "PluginEditor.h"

#include <algorithm>
#include <memory>

namespace
{
constexpr const char* kSampleFilePathProperty = "sampleFilePath";
constexpr int64_t kMaxSampleFrames = 48000LL * 60LL * 5LL; // 5 minutes safety cap at 48 kHz
}

ChromaSamplerAudioProcessor::ChromaSamplerAudioProcessor()
    : AudioProcessor(BusesProperties()
                         .withOutput("Output", juce::AudioChannelSet::stereo(), true)),
      apvts(*this, nullptr, "ChromaSamplerState", chroma::createParameterLayout())
{
    formatManager.registerBasicFormats();

    paramSampleIn        = apvts.getRawParameterValue(chroma::ParamIDs::sampleIn);
    paramSampleOut       = apvts.getRawParameterValue(chroma::ParamIDs::sampleOut);
    paramLoopEnabled     = apvts.getRawParameterValue(chroma::ParamIDs::loopEnabled);
    paramLoopCrossfade   = apvts.getRawParameterValue(chroma::ParamIDs::loopCrossfade);
    paramReverse         = apvts.getRawParameterValue(chroma::ParamIDs::reverse);
    paramAttack          = apvts.getRawParameterValue(chroma::ParamIDs::attack);
    paramDecay           = apvts.getRawParameterValue(chroma::ParamIDs::decay);
    paramSustain         = apvts.getRawParameterValue(chroma::ParamIDs::sustain);
    paramRelease         = apvts.getRawParameterValue(chroma::ParamIDs::release);
    paramFilterMode      = apvts.getRawParameterValue(chroma::ParamIDs::filterMode);
    paramFilterCutoff    = apvts.getRawParameterValue(chroma::ParamIDs::filterCutoff);
    paramFilterResonance = apvts.getRawParameterValue(chroma::ParamIDs::filterResonance);
    paramVelSensitivity  = apvts.getRawParameterValue(chroma::ParamIDs::velSensitivity);
    paramVelCurve        = apvts.getRawParameterValue(chroma::ParamIDs::velCurve);
    paramRootNote        = apvts.getRawParameterValue(chroma::ParamIDs::rootNote);
    paramTune            = apvts.getRawParameterValue(chroma::ParamIDs::tune);
    paramOutputGain      = apvts.getRawParameterValue(chroma::ParamIDs::outputGain);
}

ChromaSamplerAudioProcessor::~ChromaSamplerAudioProcessor() = default;

void ChromaSamplerAudioProcessor::prepareToPlay(double sampleRate, int samplesPerBlock)
{
    engine.prepare(sampleRate, samplesPerBlock);
    keyboardState.reset();
}

void ChromaSamplerAudioProcessor::releaseResources()
{
    engine.reset();
}

bool ChromaSamplerAudioProcessor::isBusesLayoutSupported(const BusesLayout& layouts) const
{
    const auto& outSet = layouts.getMainOutputChannelSet();
    return outSet == juce::AudioChannelSet::mono()
        || outSet == juce::AudioChannelSet::stereo();
}

chroma::SamplerParamsSnapshot ChromaSamplerAudioProcessor::readCurrentParameters() const noexcept
{
    chroma::SamplerParamsSnapshot snapshot;
    if (paramSampleIn != nullptr)        snapshot.sampleIn        = paramSampleIn->load(std::memory_order_relaxed);
    if (paramSampleOut != nullptr)       snapshot.sampleOut       = paramSampleOut->load(std::memory_order_relaxed);
    if (paramLoopEnabled != nullptr)     snapshot.loopEnabled     = paramLoopEnabled->load(std::memory_order_relaxed) >= 0.5f;
    if (paramLoopCrossfade != nullptr)   snapshot.loopCrossfade   = paramLoopCrossfade->load(std::memory_order_relaxed);
    if (paramReverse != nullptr)         snapshot.reverse         = paramReverse->load(std::memory_order_relaxed) >= 0.5f;
    if (paramAttack != nullptr)          snapshot.attack          = paramAttack->load(std::memory_order_relaxed);
    if (paramDecay != nullptr)           snapshot.decay           = paramDecay->load(std::memory_order_relaxed);
    if (paramSustain != nullptr)         snapshot.sustain         = paramSustain->load(std::memory_order_relaxed);
    if (paramRelease != nullptr)         snapshot.release         = paramRelease->load(std::memory_order_relaxed);
    if (paramFilterMode != nullptr)
    {
        const int modeIdx = std::clamp(static_cast<int>(std::lround(paramFilterMode->load(std::memory_order_relaxed))), 0, 2);
        snapshot.filterMode = static_cast<chroma::FilterMode>(modeIdx);
    }
    if (paramFilterCutoff != nullptr)    snapshot.filterCutoff    = paramFilterCutoff->load(std::memory_order_relaxed);
    if (paramFilterResonance != nullptr) snapshot.filterResonance = paramFilterResonance->load(std::memory_order_relaxed);
    if (paramVelSensitivity != nullptr)  snapshot.velSensitivity  = paramVelSensitivity->load(std::memory_order_relaxed);
    if (paramVelCurve != nullptr)        snapshot.velCurve        = paramVelCurve->load(std::memory_order_relaxed);
    if (paramRootNote != nullptr)        snapshot.rootNote        = static_cast<int>(std::lround(paramRootNote->load(std::memory_order_relaxed)));
    if (paramTune != nullptr)            snapshot.tuneSemitones   = paramTune->load(std::memory_order_relaxed);
    if (paramOutputGain != nullptr)      snapshot.outputGainDb    = paramOutputGain->load(std::memory_order_relaxed);
    return snapshot;
}

void ChromaSamplerAudioProcessor::processBlock(juce::AudioBuffer<float>& buffer,
                                               juce::MidiBuffer& midiMessages)
{
    juce::ScopedNoDenormals noDenormals;

    // Merge events from the on-screen MIDI keyboard into the incoming DAW MIDI buffer
    keyboardState.processNextMidiBuffer(midiMessages, 0, buffer.getNumSamples(), true);

    chroma::SampleBufferPtr sampleForBlock;
    {
        const juce::SpinLock::ScopedTryLockType tryLock(sampleLock);
        if (tryLock.isLocked())
            sampleForBlock = activeSample;
    }

    const auto params = readCurrentParameters();
    engine.processBlock(buffer, midiMessages, params, sampleForBlock);
}

bool ChromaSamplerAudioProcessor::loadSampleFromFile(const juce::File& file,
                                                     juce::String& errorMessage,
                                                     bool resetRegionToFull)
{
    if (!file.existsAsFile())
    {
        errorMessage = "File not found: " + file.getFullPathName();
        return false;
    }

    std::unique_ptr<juce::AudioFormatReader> reader(formatManager.createReaderFor(file));
    if (reader == nullptr)
    {
        errorMessage = "Unsupported or unreadable audio format: " + file.getFileName();
        return false;
    }

    if (reader->lengthInSamples <= 0 || reader->numChannels == 0 || reader->sampleRate <= 0.0)
    {
        errorMessage = "Audio file is empty or invalid: " + file.getFileName();
        return false;
    }

    const int numSamplesToRead = static_cast<int>(std::min<int64_t>(reader->lengthInSamples, kMaxSampleFrames));
    const int numChannels = std::min<int>(static_cast<int>(reader->numChannels), 2);

    auto data = std::make_shared<chroma::SampleBufferData>();
    data->buffer.setSize(numChannels, numSamplesToRead, false, true, true);
    data->sampleRate = reader->sampleRate;
    data->filePath = file.getFullPathName();
    data->displayName = file.getFileName();

    const bool readOk = reader->read(&data->buffer, 0, numSamplesToRead, 0, true, numChannels > 1);
    if (!readOk)
    {
        errorMessage = "Failed to decode audio samples from: " + file.getFileName();
        return false;
    }

    setSampleData(std::move(data));

    if (resetRegionToFull)
    {
        if (auto* inParam = apvts.getParameter(chroma::ParamIDs::sampleIn))
            inParam->setValueNotifyingHost(0.0f);
        if (auto* outParam = apvts.getParameter(chroma::ParamIDs::sampleOut))
            outParam->setValueNotifyingHost(1.0f);
    }

    errorMessage.clear();
    return true;
}

void ChromaSamplerAudioProcessor::setSampleData(chroma::SampleBufferPtr newSample)
{
    chroma::SampleBufferPtr previous;
    {
        const juce::SpinLock::ScopedLockType lock(sampleLock);
        previous = std::move(activeSample);
        activeSample = std::move(newSample);
    }

    // Keep replaced sample alive on the message thread until audio voices drop it
    if (previous)
        retiredSamples.push_back(std::move(previous));

    garbageCollectRetiredSamples();

    if (activeSample)
        apvts.state.setProperty(kSampleFilePathProperty, activeSample->filePath, nullptr);
    else
        apvts.state.removeProperty(kSampleFilePathProperty, nullptr);

    sampleChangeCounter.fetch_add(1, std::memory_order_release);
}

void ChromaSamplerAudioProcessor::clearSample()
{
    setSampleData(nullptr);
}

chroma::SampleBufferPtr ChromaSamplerAudioProcessor::getCurrentSample() const
{
    const juce::SpinLock::ScopedLockType lock(sampleLock);
    return activeSample;
}

void ChromaSamplerAudioProcessor::garbageCollectRetiredSamples()
{
    retiredSamples.erase(
        std::remove_if(retiredSamples.begin(),
                       retiredSamples.end(),
                       [](const chroma::SampleBufferPtr& ptr) { return !ptr || ptr.use_count() == 1; }),
        retiredSamples.end());
}

juce::String ChromaSamplerAudioProcessor::getSupportedAudioWildcard() const
{
    return formatManager.getWildcardForAllFormats();
}

void ChromaSamplerAudioProcessor::getStateInformation(juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();

    if (auto sample = getCurrentSample(); sample && sample->filePath.isNotEmpty())
        state.setProperty(kSampleFilePathProperty, sample->filePath, nullptr);

    if (auto xml = state.createXml())
        copyXmlToBinary(*xml, destData);
}

void ChromaSamplerAudioProcessor::setStateInformation(const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xmlState(getXmlFromBinary(data, sizeInBytes));
    if (xmlState == nullptr || !xmlState->hasTagName(apvts.state.getType()))
        return;

    auto restoredTree = juce::ValueTree::fromXml(*xmlState);
    if (!restoredTree.isValid())
        return;

    const juce::String savedFilePath = restoredTree.getProperty(kSampleFilePathProperty).toString();
    apvts.replaceState(restoredTree);

    if (savedFilePath.isNotEmpty())
    {
        juce::File file(savedFilePath);
        if (file.existsAsFile())
        {
            juce::String err;
            loadSampleFromFile(file, err, false);
        }
    }
}

juce::AudioProcessorEditor* ChromaSamplerAudioProcessor::createEditor()
{
    return new ChromaSamplerAudioProcessorEditor(*this);
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new ChromaSamplerAudioProcessor();
}
