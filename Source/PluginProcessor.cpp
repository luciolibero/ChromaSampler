#include "PluginProcessor.h"
#include "PluginEditor.h"

#include <algorithm>
#include <memory>

namespace
{
constexpr const char* kSampleFilePathProperty = "sampleFilePath";
constexpr const char* kZonesNodeType          = "Zones";
constexpr const char* kZoneNodeType           = "Zone";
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

    // Initialize with one full-range default zone
    chroma::SampleZone defaultZone;
    defaultZone.id = 1;
    defaultZone.name = "Zone 1";
    defaultZone.lowNote = 0;
    defaultZone.highNote = 127;
    defaultZone.rootNote = 60;
    editableZones.push_back(std::move(defaultZone));
    publishZonesSnapshot();

    // Sync per-zone APVTS edits into the currently selected zone
    for (const char* id : { chroma::ParamIDs::sampleIn,
                            chroma::ParamIDs::sampleOut,
                            chroma::ParamIDs::loopEnabled,
                            chroma::ParamIDs::loopCrossfade,
                            chroma::ParamIDs::reverse,
                            chroma::ParamIDs::rootNote,
                            chroma::ParamIDs::tune })
    {
        apvts.addParameterListener(id, this);
    }
}

ChromaSamplerAudioProcessor::~ChromaSamplerAudioProcessor()
{
    if (midiInputDevice != nullptr)
    {
        midiInputDevice->stop();
        midiInputDevice.reset();
    }
    hasMidiOutputDevice.store(false, std::memory_order_release);
    midiOutputDevice.reset();

    for (const char* id : { chroma::ParamIDs::sampleIn,
                            chroma::ParamIDs::sampleOut,
                            chroma::ParamIDs::loopEnabled,
                            chroma::ParamIDs::loopCrossfade,
                            chroma::ParamIDs::reverse,
                            chroma::ParamIDs::rootNote,
                            chroma::ParamIDs::tune })
    {
        apvts.removeParameterListener(id, this);
    }
}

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

void ChromaSamplerAudioProcessor::enqueueMidiOutMessage(const juce::MidiMessage& msg) noexcept
{
    const int sz = msg.getRawDataSize();
    if (sz <= 0 || sz > 3)
        return;

    const auto scope = midiOutFifo.write(1);
    if (scope.blockSize1 > 0)
    {
        auto& slot = midiOutBuffer[static_cast<size_t>(scope.startIndex1)];
        slot.size = sz;
        const auto* raw = msg.getRawData();
        for (int i = 0; i < sz; ++i)
            slot.data[i] = raw[i];
    }
}

void ChromaSamplerAudioProcessor::processBlock(juce::AudioBuffer<float>& buffer,
                                               juce::MidiBuffer& midiMessages)
{
    juce::ScopedNoDenormals noDenormals;

    // Merge events from the on-screen MIDI keyboard & selected hardware MIDI IN
    keyboardState.processNextMidiBuffer(midiMessages, 0, buffer.getNumSamples(), true);

    // Forward outgoing MIDI messages to the selected external MIDI device (lock-free FIFO)
    if (hasMidiOutputDevice.load(std::memory_order_acquire) && !midiMessages.isEmpty())
    {
        const int targetCh = std::clamp(midiOutputChannel.load(std::memory_order_relaxed), 1, 16);
        for (const auto metadata : midiMessages)
        {
            auto msg = metadata.getMessage();
            if (msg.getChannel() > 0)
                msg.setChannel(targetCh);
            enqueueMidiOutMessage(msg);
        }
    }

    chroma::ZoneListPtr zonesForBlock;
    {
        const juce::SpinLock::ScopedTryLockType tryLock(zonesLock);
        if (tryLock.isLocked())
            zonesForBlock = activeZones;
    }

    const auto params = readCurrentParameters();
    engine.processBlock(buffer, midiMessages, params, zonesForBlock, selectedZoneId.load(std::memory_order_relaxed));
}

void ChromaSamplerAudioProcessor::handleIncomingMidiMessage(juce::MidiInput* /*source*/,
                                                            const juce::MidiMessage& message)
{
    keyboardState.processNextMidiEvent(message);
}

void ChromaSamplerAudioProcessor::parameterChanged(const juce::String& parameterID, float newValue)
{
    if (isSyncingZoneToApvts.load(std::memory_order_acquire))
        return;

    const int idx = selectedZoneIndex.load(std::memory_order_acquire);
    if (idx < 0 || idx >= static_cast<int>(editableZones.size()))
        return;

    auto& zone = editableZones[static_cast<size_t>(idx)];
    if (parameterID == chroma::ParamIDs::sampleIn)           zone.sampleIn = newValue;
    else if (parameterID == chroma::ParamIDs::sampleOut)     zone.sampleOut = newValue;
    else if (parameterID == chroma::ParamIDs::loopEnabled)   zone.loopEnabled = (newValue >= 0.5f);
    else if (parameterID == chroma::ParamIDs::loopCrossfade) zone.loopCrossfade = newValue;
    else if (parameterID == chroma::ParamIDs::reverse)       zone.reverse = (newValue >= 0.5f);
    else if (parameterID == chroma::ParamIDs::rootNote)      zone.rootNote = std::clamp(static_cast<int>(std::lround(newValue)), 0, 127);
    else if (parameterID == chroma::ParamIDs::tune)          zone.tuneSemitones = newValue;
    else return;

    publishZonesSnapshot();
}

void ChromaSamplerAudioProcessor::publishZonesSnapshot()
{
    size_t totalBytes = 0;
    for (const auto& z : editableZones)
    {
        if (z.hasValidSample())
        {
            totalBytes += static_cast<size_t>(z.sample->getNumChannels())
                        * static_cast<size_t>(z.sample->getNumSamples())
                        * sizeof(float);
        }
    }
    totalSampleMemoryBytes.store(totalBytes, std::memory_order_release);

    auto snapshot = std::make_shared<const chroma::ZoneList>(editableZones);
    chroma::ZoneListPtr previous;
    {
        const juce::SpinLock::ScopedLockType lock(zonesLock);
        previous = std::move(activeZones);
        activeZones = std::move(snapshot);
    }

    if (previous)
        retiredZoneMaps.push_back(std::move(previous));

    const int idx = std::clamp(selectedZoneIndex.load(std::memory_order_acquire),
                               0,
                               std::max(0, static_cast<int>(editableZones.size()) - 1));
    selectedZoneIndex.store(idx, std::memory_order_release);
    if (!editableZones.empty())
        selectedZoneId.store(editableZones[static_cast<size_t>(idx)].id, std::memory_order_release);

    sampleChangeCounter.fetch_add(1, std::memory_order_release);
}

void ChromaSamplerAudioProcessor::syncSelectedZoneToApvts()
{
    const int idx = selectedZoneIndex.load(std::memory_order_acquire);
    if (idx < 0 || idx >= static_cast<int>(editableZones.size()))
        return;

    const auto& zone = editableZones[static_cast<size_t>(idx)];
    isSyncingZoneToApvts.store(true, std::memory_order_release);

    auto pushPlain = [this](const char* id, float plainVal)
    {
        if (auto* p = apvts.getParameter(id))
            p->setValueNotifyingHost(p->convertTo0to1(plainVal));
    };

    pushPlain(chroma::ParamIDs::sampleIn, zone.sampleIn);
    pushPlain(chroma::ParamIDs::sampleOut, zone.sampleOut);
    pushPlain(chroma::ParamIDs::loopEnabled, zone.loopEnabled ? 1.0f : 0.0f);
    pushPlain(chroma::ParamIDs::loopCrossfade, zone.loopCrossfade);
    pushPlain(chroma::ParamIDs::reverse, zone.reverse ? 1.0f : 0.0f);
    pushPlain(chroma::ParamIDs::rootNote, static_cast<float>(zone.rootNote));
    pushPlain(chroma::ParamIDs::tune, zone.tuneSemitones);

    isSyncingZoneToApvts.store(false, std::memory_order_release);
}

int ChromaSamplerAudioProcessor::addZone()
{
    if (static_cast<int>(editableZones.size()) >= kMaxZones)
        return selectedZoneIndex.load(std::memory_order_acquire);

    chroma::SampleZone newZone;
    newZone.id = nextZoneId++;
    newZone.name = "Zone " + juce::String(editableZones.size() + 1);

    if (!editableZones.empty())
    {
        auto& prev = editableZones.back();
        if (prev.highNote < 127)
        {
            newZone.lowNote = prev.highNote + 1;
            newZone.highNote = 127;
        }
        else if (prev.lowNote < 60 && prev.highNote > 60)
        {
            // Cleanly split full-range zone at Middle C (C3 = 60)
            prev.highNote = 59;
            prev.rootNote = std::clamp(prev.rootNote, prev.lowNote, prev.highNote);
            newZone.lowNote = 60;
            newZone.highNote = 127;
        }
        else if (prev.highNote - prev.lowNote >= 2)
        {
            const int mid = (prev.lowNote + prev.highNote) / 2;
            prev.highNote = mid;
            prev.rootNote = std::clamp(prev.rootNote, prev.lowNote, prev.highNote);
            newZone.lowNote = mid + 1;
            newZone.highNote = 127;
        }
        else
        {
            newZone.lowNote = 60;
            newZone.highNote = 127;
        }
    }

    if (60 >= newZone.lowNote && 60 <= newZone.highNote)
        newZone.rootNote = 60;
    else
        newZone.rootNote = std::clamp((newZone.lowNote + newZone.highNote) / 2, newZone.lowNote, newZone.highNote);

    editableZones.push_back(std::move(newZone));
    const int newIdx = static_cast<int>(editableZones.size()) - 1;
    selectedZoneIndex.store(newIdx, std::memory_order_release);
    publishZonesSnapshot();
    syncSelectedZoneToApvts();
    return newIdx;
}

bool ChromaSamplerAudioProcessor::removeZone(int index)
{
    if (editableZones.size() <= 1)
        return false;

    if (index < 0 || index >= static_cast<int>(editableZones.size()))
        return false;

    if (editableZones[static_cast<size_t>(index)].sample)
        retiredSamples.push_back(editableZones[static_cast<size_t>(index)].sample);

    editableZones.erase(editableZones.begin() + index);

    const int curSel = selectedZoneIndex.load(std::memory_order_acquire);
    const int newSel = std::clamp(curSel >= index ? curSel - 1 : curSel,
                                  0,
                                  static_cast<int>(editableZones.size()) - 1);
    selectedZoneIndex.store(newSel, std::memory_order_release);
    publishZonesSnapshot();
    syncSelectedZoneToApvts();
    return true;
}

void ChromaSamplerAudioProcessor::selectZone(int index)
{
    if (editableZones.empty())
        return;

    const int clamped = std::clamp(index, 0, static_cast<int>(editableZones.size()) - 1);
    if (clamped == selectedZoneIndex.load(std::memory_order_acquire))
        return;

    selectedZoneIndex.store(clamped, std::memory_order_release);
    selectedZoneId.store(editableZones[static_cast<size_t>(clamped)].id, std::memory_order_release);
    syncSelectedZoneToApvts();
    sampleChangeCounter.fetch_add(1, std::memory_order_release);
}

void ChromaSamplerAudioProcessor::setZoneRange(int index, int lowNote, int highNote)
{
    if (index < 0 || index >= static_cast<int>(editableZones.size()))
        return;

    const int lo = std::clamp(std::min(lowNote, highNote), 0, 127);
    const int hi = std::clamp(std::max(lowNote, highNote), 0, 127);

    auto& zone = editableZones[static_cast<size_t>(index)];
    if (zone.lowNote == lo && zone.highNote == hi)
        return;

    zone.lowNote = lo;
    zone.highNote = hi;
    publishZonesSnapshot();
}

void ChromaSamplerAudioProcessor::setZoneGainDb(int index, float gainDb)
{
    if (index < 0 || index >= static_cast<int>(editableZones.size()))
        return;

    auto& zone = editableZones[static_cast<size_t>(index)];
    zone.gainDb = std::clamp(gainDb, -24.0f, 12.0f);
    publishZonesSnapshot();
}

bool ChromaSamplerAudioProcessor::loadSampleForZone(int index,
                                                    const juce::File& file,
                                                    juce::String& errorMessage,
                                                    bool resetRegionToFull)
{
    if (index < 0 || index >= static_cast<int>(editableZones.size()))
    {
        errorMessage = "Invalid zone index";
        return false;
    }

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

    auto& zone = editableZones[static_cast<size_t>(index)];
    if (zone.sample)
        retiredSamples.push_back(zone.sample);
    zone.sample = std::move(data);
    zone.name = file.getFileNameWithoutExtension();

    if (resetRegionToFull)
    {
        zone.sampleIn = 0.0f;
        zone.sampleOut = 1.0f;
    }

    publishZonesSnapshot();
    if (index == selectedZoneIndex.load(std::memory_order_acquire) && resetRegionToFull)
        syncSelectedZoneToApvts();

    garbageCollectRetiredSamples();
    errorMessage.clear();
    return true;
}

void ChromaSamplerAudioProcessor::setZoneSampleData(int index, chroma::SampleBufferPtr newSample)
{
    if (index < 0 || index >= static_cast<int>(editableZones.size()))
        return;

    auto& zone = editableZones[static_cast<size_t>(index)];
    if (zone.sample)
        retiredSamples.push_back(zone.sample);
    zone.sample = std::move(newSample);
    if (zone.sample && zone.sample->displayName.isNotEmpty())
        zone.name = zone.sample->displayName;

    publishZonesSnapshot();
    garbageCollectRetiredSamples();
}

chroma::ZoneListPtr ChromaSamplerAudioProcessor::getZonesSnapshot() const
{
    const juce::SpinLock::ScopedLockType lock(zonesLock);
    return activeZones;
}

bool ChromaSamplerAudioProcessor::loadSampleFromFile(const juce::File& file,
                                                     juce::String& errorMessage,
                                                     bool resetRegionToFull)
{
    return loadSampleForZone(selectedZoneIndex.load(std::memory_order_acquire),
                             file, errorMessage, resetRegionToFull);
}

void ChromaSamplerAudioProcessor::setSampleData(chroma::SampleBufferPtr newSample)
{
    setZoneSampleData(selectedZoneIndex.load(std::memory_order_acquire), std::move(newSample));
}

void ChromaSamplerAudioProcessor::clearSample()
{
    setSampleData(nullptr);
}

chroma::SampleBufferPtr ChromaSamplerAudioProcessor::getCurrentSample() const
{
    auto zones = getZonesSnapshot();
    const int idx = selectedZoneIndex.load(std::memory_order_acquire);
    if (zones && idx >= 0 && idx < static_cast<int>(zones->size()))
        return (*zones)[static_cast<size_t>(idx)].sample;
    return nullptr;
}

void ChromaSamplerAudioProcessor::garbageCollectRetiredSamples()
{
    retiredZoneMaps.erase(
        std::remove_if(retiredZoneMaps.begin(),
                       retiredZoneMaps.end(),
                       [](const chroma::ZoneListPtr& ptr) { return !ptr || ptr.use_count() == 1; }),
        retiredZoneMaps.end());

    retiredSamples.erase(
        std::remove_if(retiredSamples.begin(),
                       retiredSamples.end(),
                       [](const chroma::SampleBufferPtr& ptr) { return !ptr || ptr.use_count() == 1; }),
        retiredSamples.end());
}

size_t ChromaSamplerAudioProcessor::getTotalSampleMemoryBytes() const noexcept
{
    return totalSampleMemoryBytes.load(std::memory_order_acquire);
}

float ChromaSamplerAudioProcessor::getMemoryUsageRatio() const noexcept
{
    return static_cast<float>(getTotalSampleMemoryBytes()) / static_cast<float>(kMemoryBudgetBytes);
}

juce::Array<juce::MidiDeviceInfo> ChromaSamplerAudioProcessor::getAvailableMidiInputs() const
{
    return juce::MidiInput::getAvailableDevices();
}

juce::Array<juce::MidiDeviceInfo> ChromaSamplerAudioProcessor::getAvailableMidiOutputs() const
{
    return juce::MidiOutput::getAvailableDevices();
}

bool ChromaSamplerAudioProcessor::selectMidiInputDevice(const juce::String& deviceIdentifier)
{
    if (midiInputDevice != nullptr)
    {
        midiInputDevice->stop();
        midiInputDevice.reset();
    }
    selectedMidiInputId.clear();

    if (deviceIdentifier.isEmpty())
        return true;

    auto opened = juce::MidiInput::openDevice(deviceIdentifier, this);
    if (opened == nullptr)
        return false;

    opened->start();
    midiInputDevice = std::move(opened);
    selectedMidiInputId = deviceIdentifier;
    return true;
}

bool ChromaSamplerAudioProcessor::selectMidiOutputDevice(const juce::String& deviceIdentifier)
{
    hasMidiOutputDevice.store(false, std::memory_order_release);
    midiOutputDevice.reset();
    selectedMidiOutputId.clear();
    midiOutFifo.reset();

    if (deviceIdentifier.isEmpty())
        return true;

    auto opened = juce::MidiOutput::openDevice(deviceIdentifier);
    if (opened == nullptr)
        return false;

    midiOutputDevice = std::move(opened);
    selectedMidiOutputId = deviceIdentifier;
    hasMidiOutputDevice.store(true, std::memory_order_release);
    return true;
}

void ChromaSamplerAudioProcessor::setMidiOutputChannel(int channel1To16) noexcept
{
    midiOutputChannel.store(std::clamp(channel1To16, 1, 16), std::memory_order_relaxed);
}

void ChromaSamplerAudioProcessor::flushPendingMidiOutput()
{
    const int numReady = midiOutFifo.getNumReady();
    if (numReady <= 0)
        return;

    const auto scope = midiOutFifo.read(numReady);
    auto sendRange = [this](int start, int count)
    {
        for (int i = 0; i < count; ++i)
        {
            const auto& ev = midiOutBuffer[static_cast<size_t>(start + i)];
            if (midiOutputDevice != nullptr && ev.size > 0 && ev.size <= 3)
                midiOutputDevice->sendMessageNow(juce::MidiMessage(ev.data, ev.size));
        }
    };

    if (scope.blockSize1 > 0) sendRange(scope.startIndex1, scope.blockSize1);
    if (scope.blockSize2 > 0) sendRange(scope.startIndex2, scope.blockSize2);
}

juce::String ChromaSamplerAudioProcessor::getSupportedAudioWildcard() const
{
    return formatManager.getWildcardForAllFormats();
}

void ChromaSamplerAudioProcessor::getStateInformation(juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();

    // Remove any stale Zones child before writing fresh zone state
    for (int i = state.getNumChildren() - 1; i >= 0; --i)
    {
        if (state.getChild(i).hasType(kZonesNodeType))
            state.removeChild(i, nullptr);
    }

    juce::ValueTree zonesTree(kZonesNodeType);
    zonesTree.setProperty("selectedIndex", selectedZoneIndex.load(std::memory_order_acquire), nullptr);

    if (auto zones = getZonesSnapshot())
    {
        for (const auto& z : *zones)
        {
            juce::ValueTree zt(kZoneNodeType);
            zt.setProperty("id", z.id, nullptr);
            zt.setProperty("name", z.name, nullptr);
            zt.setProperty("filePath", z.sample ? z.sample->filePath : juce::String(), nullptr);
            zt.setProperty("lowNote", z.lowNote, nullptr);
            zt.setProperty("highNote", z.highNote, nullptr);
            zt.setProperty("rootNote", z.rootNote, nullptr);
            zt.setProperty("sampleIn", z.sampleIn, nullptr);
            zt.setProperty("sampleOut", z.sampleOut, nullptr);
            zt.setProperty("loopEnabled", z.loopEnabled, nullptr);
            zt.setProperty("loopCrossfade", z.loopCrossfade, nullptr);
            zt.setProperty("reverse", z.reverse, nullptr);
            zt.setProperty("tune", z.tuneSemitones, nullptr);
            zt.setProperty("gainDb", z.gainDb, nullptr);
            zonesTree.addChild(zt, -1, nullptr);
        }
    }

    state.addChild(zonesTree, -1, nullptr);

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

    const auto zonesTree = restoredTree.getChildWithName(kZonesNodeType);
    const juce::String legacyFilePath = restoredTree.getProperty(kSampleFilePathProperty).toString();

    isSyncingZoneToApvts.store(true, std::memory_order_release);
    apvts.replaceState(restoredTree);
    isSyncingZoneToApvts.store(false, std::memory_order_release);

    if (zonesTree.isValid() && zonesTree.getNumChildren() > 0)
    {
        for (const auto& old : editableZones)
            if (old.sample) retiredSamples.push_back(old.sample);
        editableZones.clear();

        int maxId = 0;
        for (int i = 0; i < zonesTree.getNumChildren(); ++i)
        {
            const auto zt = zonesTree.getChild(i);
            if (!zt.hasType(kZoneNodeType))
                continue;

            chroma::SampleZone z;
            z.id            = static_cast<int>(zt.getProperty("id", i + 1));
            z.name          = zt.getProperty("name", "Zone " + juce::String(i + 1)).toString();
            z.lowNote       = std::clamp(static_cast<int>(zt.getProperty("lowNote", 0)), 0, 127);
            z.highNote      = std::clamp(static_cast<int>(zt.getProperty("highNote", 127)), z.lowNote, 127);
            z.rootNote      = std::clamp(static_cast<int>(zt.getProperty("rootNote", 60)), 0, 127);
            z.sampleIn      = std::clamp(static_cast<float>(zt.getProperty("sampleIn", 0.0f)), 0.0f, 1.0f);
            z.sampleOut     = std::clamp(static_cast<float>(zt.getProperty("sampleOut", 1.0f)), 0.0f, 1.0f);
            z.loopEnabled   = static_cast<bool>(zt.getProperty("loopEnabled", false));
            z.loopCrossfade = std::clamp(static_cast<float>(zt.getProperty("loopCrossfade", 0.05f)), 0.0f, 0.45f);
            z.reverse       = static_cast<bool>(zt.getProperty("reverse", false));
            z.tuneSemitones = std::clamp(static_cast<float>(zt.getProperty("tune", 0.0f)), -12.0f, 12.0f);
            z.gainDb        = std::clamp(static_cast<float>(zt.getProperty("gainDb", 0.0f)), -24.0f, 12.0f);
            maxId = std::max(maxId, z.id);

            const juce::String filePath = zt.getProperty("filePath", "").toString();
            editableZones.push_back(std::move(z));

            if (filePath.isNotEmpty())
            {
                juce::File f(filePath);
                if (f.existsAsFile())
                {
                    juce::String err;
                    loadSampleForZone(static_cast<int>(editableZones.size()) - 1, f, err, false);
                }
            }
        }

        if (editableZones.empty())
            editableZones.emplace_back();

        nextZoneId = maxId + 1;
        const int sel = std::clamp(static_cast<int>(zonesTree.getProperty("selectedIndex", 0)),
                                   0,
                                   static_cast<int>(editableZones.size()) - 1);
        selectedZoneIndex.store(sel, std::memory_order_release);
        publishZonesSnapshot();
        syncSelectedZoneToApvts();
    }
    else if (legacyFilePath.isNotEmpty())
    {
        // Backward compatibility with v1 single-sample state
        const auto snap = readCurrentParameters();
        editableZones.clear();
        chroma::SampleZone z;
        z.id            = 1;
        z.lowNote       = 0;
        z.highNote      = 127;
        z.rootNote      = snap.rootNote;
        z.sampleIn      = snap.sampleIn;
        z.sampleOut     = snap.sampleOut;
        z.loopEnabled   = snap.loopEnabled;
        z.loopCrossfade = snap.loopCrossfade;
        z.reverse       = snap.reverse;
        z.tuneSemitones = snap.tuneSemitones;
        editableZones.push_back(std::move(z));
        selectedZoneIndex.store(0, std::memory_order_release);
        publishZonesSnapshot();

        juce::File file(legacyFilePath);
        if (file.existsAsFile())
        {
            juce::String err;
            loadSampleForZone(0, file, err, false);
        }
    }
}

bool ChromaSamplerAudioProcessor::saveSetToFile(const juce::File& file, juce::String& errorMessage) const
{
    auto rootObj = std::make_unique<juce::DynamicObject>();
    rootObj->setProperty("format", "ChromaSamplerSet");
    rootObj->setProperty("version", 1);
    rootObj->setProperty("author", "CQLab");
    rootObj->setProperty("selectedIndex", selectedZoneIndex.load(std::memory_order_acquire));

    const auto snap = readCurrentParameters();
    auto globalObj = std::make_unique<juce::DynamicObject>();
    globalObj->setProperty("attack", snap.attack);
    globalObj->setProperty("decay", snap.decay);
    globalObj->setProperty("sustain", snap.sustain);
    globalObj->setProperty("release", snap.release);
    globalObj->setProperty("filterMode", static_cast<int>(snap.filterMode));
    globalObj->setProperty("filterCutoff", snap.filterCutoff);
    globalObj->setProperty("filterResonance", snap.filterResonance);
    globalObj->setProperty("velSensitivity", snap.velSensitivity);
    globalObj->setProperty("velCurve", snap.velCurve);
    globalObj->setProperty("outputGainDb", snap.outputGainDb);
    rootObj->setProperty("global", juce::var(globalObj.release()));

    juce::Array<juce::var> zonesArray;
    if (auto zones = getZonesSnapshot())
    {
        juce::WavAudioFormat wavFormat;
        constexpr int kMaxEmbedFrames = 48000 * 12; // embed WAV Base64 up to ~12s for cross-machine/web portability

        for (const auto& z : *zones)
        {
            auto zObj = std::make_unique<juce::DynamicObject>();
            zObj->setProperty("id", z.id);
            zObj->setProperty("name", z.name);
            zObj->setProperty("filePath", z.sample ? z.sample->filePath : juce::String());
            zObj->setProperty("lowNote", z.lowNote);
            zObj->setProperty("highNote", z.highNote);
            zObj->setProperty("rootNote", z.rootNote);
            zObj->setProperty("sampleIn", z.sampleIn);
            zObj->setProperty("sampleOut", z.sampleOut);
            zObj->setProperty("loopEnabled", z.loopEnabled);
            zObj->setProperty("loopCrossfade", z.loopCrossfade);
            zObj->setProperty("reverse", z.reverse);
            zObj->setProperty("tune", z.tuneSemitones);
            zObj->setProperty("gainDb", z.gainDb);

            if (z.hasValidSample() && (z.sample->filePath.isEmpty() || z.sample->getNumSamples() <= kMaxEmbedFrames))
            {
                juce::MemoryBlock wavBytes;
                {
                    std::unique_ptr<juce::OutputStream> memOut = std::make_unique<juce::MemoryOutputStream>(wavBytes, false);
                    juce::AudioFormatWriterOptions opts;
                    opts = opts.withSampleRate(z.sample->sampleRate)
                               .withNumChannels(z.sample->getNumChannels())
                               .withBitsPerSample(16);
                    if (auto writer = wavFormat.createWriterFor(memOut, opts))
                        writer->writeFromAudioSampleBuffer(z.sample->buffer, 0, z.sample->getNumSamples());
                }
                if (wavBytes.getSize() > 0)
                    zObj->setProperty("audioWavBase64", juce::Base64::toBase64(wavBytes.getData(), wavBytes.getSize()));
            }

            zonesArray.add(juce::var(zObj.release()));
        }
    }
    rootObj->setProperty("zones", zonesArray);

    const juce::String jsonText = juce::JSON::toString(juce::var(rootObj.release()), false);
    if (!file.replaceWithText(jsonText))
    {
        errorMessage = "Impossibile scrivere il file Set: " + file.getFullPathName();
        return false;
    }

    errorMessage.clear();
    return true;
}

bool ChromaSamplerAudioProcessor::loadSetFromFile(const juce::File& file, juce::String& errorMessage)
{
    if (!file.existsAsFile())
    {
        errorMessage = "File Set non trovato: " + file.getFullPathName();
        return false;
    }

    const juce::var parsed = juce::JSON::parse(file.loadFileAsString());
    auto* rootObj = parsed.getDynamicObject();
    if (rootObj == nullptr)
    {
        errorMessage = "File Set non valido (JSON corrotto): " + file.getFileName();
        return false;
    }

    if (rootObj->getProperty("format").toString() != "ChromaSamplerSet")
    {
        errorMessage = "Formato file non riconosciuto: " + file.getFileName();
        return false;
    }

    auto setApvtsPlain = [this](const char* id, float plainVal)
    {
        if (auto* p = apvts.getParameter(id))
            p->setValueNotifyingHost(p->convertTo0to1(plainVal));
    };

    // Restore global parameters
    if (auto* gObj = rootObj->getProperty("global").getDynamicObject())
    {
        auto readFloat = [&](const char* key, float fallback) {
            return gObj->hasProperty(key) ? static_cast<float>(gObj->getProperty(key)) : fallback;
        };

        setApvtsPlain(chroma::ParamIDs::attack, readFloat("attack", 0.005f));
        setApvtsPlain(chroma::ParamIDs::decay, readFloat("decay", 0.200f));
        setApvtsPlain(chroma::ParamIDs::sustain, readFloat("sustain", 0.85f));
        setApvtsPlain(chroma::ParamIDs::release, readFloat("release", 0.150f));

        if (gObj->hasProperty("filterMode"))
        {
            const auto fmVar = gObj->getProperty("filterMode");
            int modeIdx = 1;
            if (fmVar.isString())
            {
                const auto s = fmVar.toString().toLowerCase();
                if (s == "off") modeIdx = 0;
                else if (s == "highpass") modeIdx = 2;
                else modeIdx = 1;
            }
            else
            {
                modeIdx = std::clamp(static_cast<int>(fmVar), 0, 2);
            }
            setApvtsPlain(chroma::ParamIDs::filterMode, static_cast<float>(modeIdx));
        }

        setApvtsPlain(chroma::ParamIDs::filterCutoff, readFloat("filterCutoff", 20000.0f));
        setApvtsPlain(chroma::ParamIDs::filterResonance, readFloat("filterResonance", 0.71f));
        setApvtsPlain(chroma::ParamIDs::velSensitivity, readFloat("velSensitivity", 0.75f));
        setApvtsPlain(chroma::ParamIDs::velCurve, readFloat("velCurve", 0.0f));
        setApvtsPlain(chroma::ParamIDs::outputGain, readFloat("outputGainDb", 0.0f));
    }

    // Restore zones
    const auto* zonesArr = rootObj->getProperty("zones").getArray();
    if (zonesArr == nullptr || zonesArr->isEmpty())
    {
        errorMessage = "Il file Set non contiene alcuna zona.";
        return false;
    }

    for (const auto& old : editableZones)
        if (old.sample) retiredSamples.push_back(old.sample);
    editableZones.clear();

    int maxId = 0;
    const int count = std::min(zonesArr->size(), kMaxZones);
    for (int i = 0; i < count; ++i)
    {
        auto* zObj = (*zonesArr)[i].getDynamicObject();
        if (zObj == nullptr)
            continue;

        chroma::SampleZone z;
        z.id            = zObj->hasProperty("id") ? static_cast<int>(zObj->getProperty("id")) : (i + 1);
        z.name          = zObj->hasProperty("name") ? zObj->getProperty("name").toString() : ("Zone " + juce::String(i + 1));
        z.lowNote       = std::clamp(zObj->hasProperty("lowNote") ? static_cast<int>(zObj->getProperty("lowNote")) : 0, 0, 127);
        z.highNote      = std::clamp(zObj->hasProperty("highNote") ? static_cast<int>(zObj->getProperty("highNote")) : 127, z.lowNote, 127);
        z.rootNote      = std::clamp(zObj->hasProperty("rootNote") ? static_cast<int>(zObj->getProperty("rootNote")) : 60, 0, 127);
        z.sampleIn      = std::clamp(zObj->hasProperty("sampleIn") ? static_cast<float>(zObj->getProperty("sampleIn")) : 0.0f, 0.0f, 1.0f);
        z.sampleOut     = std::clamp(zObj->hasProperty("sampleOut") ? static_cast<float>(zObj->getProperty("sampleOut")) : 1.0f, 0.0f, 1.0f);
        z.loopEnabled   = zObj->hasProperty("loopEnabled") ? static_cast<bool>(zObj->getProperty("loopEnabled")) : false;
        z.loopCrossfade = std::clamp(zObj->hasProperty("loopCrossfade") ? static_cast<float>(zObj->getProperty("loopCrossfade")) : 0.05f, 0.0f, 0.45f);
        z.reverse       = zObj->hasProperty("reverse") ? static_cast<bool>(zObj->getProperty("reverse")) : false;
        z.tuneSemitones = std::clamp(zObj->hasProperty("tune") ? static_cast<float>(zObj->getProperty("tune")) : 0.0f, -12.0f, 12.0f);
        z.gainDb        = std::clamp(zObj->hasProperty("gainDb") ? static_cast<float>(zObj->getProperty("gainDb")) : 0.0f, -24.0f, 12.0f);
        maxId = std::max(maxId, z.id);

        const juce::String filePath = zObj->getProperty("filePath").toString();
        const juce::String audioB64 = zObj->getProperty("audioWavBase64").toString();

        // 1. Try disk filePath first; 2. Fall back to embedded WAV Base64
        bool loadedAudio = false;
        if (filePath.isNotEmpty())
        {
            juce::File audioFile(filePath);
            if (audioFile.existsAsFile())
            {
                std::unique_ptr<juce::AudioFormatReader> reader(formatManager.createReaderFor(audioFile));
                if (reader != nullptr && reader->lengthInSamples > 0 && reader->numChannels > 0 && reader->sampleRate > 0.0)
                {
                    const int frames = static_cast<int>(std::min<int64_t>(reader->lengthInSamples, kMaxSampleFrames));
                    const int chs = std::min<int>(static_cast<int>(reader->numChannels), 2);
                    auto data = std::make_shared<chroma::SampleBufferData>();
                    data->buffer.setSize(chs, frames, false, true, true);
                    data->sampleRate = reader->sampleRate;
                    data->filePath = audioFile.getFullPathName();
                    data->displayName = audioFile.getFileName();
                    if (reader->read(&data->buffer, 0, frames, 0, true, chs > 1))
                    {
                        z.sample = std::move(data);
                        loadedAudio = true;
                    }
                }
            }
        }

        if (!loadedAudio && audioB64.isNotEmpty())
        {
            juce::MemoryOutputStream decoded;
            if (juce::Base64::convertFromBase64(decoded, audioB64) && decoded.getDataSize() > 0)
            {
                auto memIn = std::make_unique<juce::MemoryInputStream>(decoded.getData(), decoded.getDataSize(), true);
                std::unique_ptr<juce::AudioFormatReader> reader(formatManager.createReaderFor(std::move(memIn)));
                if (reader != nullptr && reader->lengthInSamples > 0 && reader->numChannels > 0 && reader->sampleRate > 0.0)
                {
                    const int frames = static_cast<int>(std::min<int64_t>(reader->lengthInSamples, kMaxSampleFrames));
                    const int chs = std::min<int>(static_cast<int>(reader->numChannels), 2);
                    auto data = std::make_shared<chroma::SampleBufferData>();
                    data->buffer.setSize(chs, frames, false, true, true);
                    data->sampleRate = reader->sampleRate;
                    data->displayName = z.name + ".wav";
                    if (reader->read(&data->buffer, 0, frames, 0, true, chs > 1))
                        z.sample = std::move(data);
                }
            }
        }

        editableZones.push_back(std::move(z));
    }

    if (editableZones.empty())
        editableZones.emplace_back();

    nextZoneId = maxId + 1;
    const int sel = std::clamp(static_cast<int>(rootObj->getProperty("selectedIndex")),
                               0,
                               static_cast<int>(editableZones.size()) - 1);
    selectedZoneIndex.store(sel, std::memory_order_release);
    publishZonesSnapshot();
    syncSelectedZoneToApvts();
    garbageCollectRetiredSamples();

    errorMessage.clear();
    return true;
}

juce::AudioProcessorEditor* ChromaSamplerAudioProcessor::createEditor()
{
    return new ChromaSamplerAudioProcessorEditor(*this);
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new ChromaSamplerAudioProcessor();
}
