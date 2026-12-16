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
    paramLpFilterEnabled   = apvts.getRawParameterValue(chroma::ParamIDs::lpFilterEnabled);
    paramLpFilterCutoff    = apvts.getRawParameterValue(chroma::ParamIDs::lpFilterCutoff);
    paramLpFilterResonance = apvts.getRawParameterValue(chroma::ParamIDs::lpFilterResonance);
    paramHpFilterEnabled   = apvts.getRawParameterValue(chroma::ParamIDs::hpFilterEnabled);
    paramHpFilterCutoff    = apvts.getRawParameterValue(chroma::ParamIDs::hpFilterCutoff);
    paramHpFilterResonance = apvts.getRawParameterValue(chroma::ParamIDs::hpFilterResonance);
    paramVelSensitivity    = apvts.getRawParameterValue(chroma::ParamIDs::velSensitivity);
    paramVelCurve          = apvts.getRawParameterValue(chroma::ParamIDs::velCurve);
    paramRootNote          = apvts.getRawParameterValue(chroma::ParamIDs::rootNote);
    paramTune              = apvts.getRawParameterValue(chroma::ParamIDs::tune);
    paramOutputGain        = apvts.getRawParameterValue(chroma::ParamIDs::outputGain);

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
    for (auto& out : midiOutPool)
        out.reset();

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
    for (auto& e : activeMidiOutNotes)
        e.active = false;
}

void ChromaSamplerAudioProcessor::releaseResources()
{
    engine.reset();
    for (auto& e : activeMidiOutNotes)
        e.active = false;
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
    if (paramSampleIn != nullptr)          snapshot.sampleIn          = paramSampleIn->load(std::memory_order_relaxed);
    if (paramSampleOut != nullptr)         snapshot.sampleOut         = paramSampleOut->load(std::memory_order_relaxed);
    if (paramLoopEnabled != nullptr)       snapshot.loopEnabled       = paramLoopEnabled->load(std::memory_order_relaxed) >= 0.5f;
    if (paramLoopCrossfade != nullptr)     snapshot.loopCrossfade     = paramLoopCrossfade->load(std::memory_order_relaxed);
    if (paramReverse != nullptr)           snapshot.reverse           = paramReverse->load(std::memory_order_relaxed) >= 0.5f;
    if (paramAttack != nullptr)            snapshot.attack            = paramAttack->load(std::memory_order_relaxed);
    if (paramDecay != nullptr)             snapshot.decay             = paramDecay->load(std::memory_order_relaxed);
    if (paramSustain != nullptr)           snapshot.sustain           = paramSustain->load(std::memory_order_relaxed);
    if (paramRelease != nullptr)           snapshot.release           = paramRelease->load(std::memory_order_relaxed);
    if (paramLpFilterEnabled != nullptr)   snapshot.lpFilterEnabled   = paramLpFilterEnabled->load(std::memory_order_relaxed) >= 0.5f;
    if (paramLpFilterCutoff != nullptr)    snapshot.lpFilterCutoff    = paramLpFilterCutoff->load(std::memory_order_relaxed);
    if (paramLpFilterResonance != nullptr) snapshot.lpFilterResonance = paramLpFilterResonance->load(std::memory_order_relaxed);
    if (paramHpFilterEnabled != nullptr)   snapshot.hpFilterEnabled   = paramHpFilterEnabled->load(std::memory_order_relaxed) >= 0.5f;
    if (paramHpFilterCutoff != nullptr)    snapshot.hpFilterCutoff    = paramHpFilterCutoff->load(std::memory_order_relaxed);
    if (paramHpFilterResonance != nullptr) snapshot.hpFilterResonance = paramHpFilterResonance->load(std::memory_order_relaxed);
    if (paramVelSensitivity != nullptr)    snapshot.velSensitivity    = paramVelSensitivity->load(std::memory_order_relaxed);
    if (paramVelCurve != nullptr)          snapshot.velCurve          = paramVelCurve->load(std::memory_order_relaxed);
    if (paramRootNote != nullptr)          snapshot.rootNote          = static_cast<int>(std::lround(paramRootNote->load(std::memory_order_relaxed)));
    if (paramTune != nullptr)              snapshot.tuneSemitones     = paramTune->load(std::memory_order_relaxed);
    if (paramOutputGain != nullptr)        snapshot.outputGainDb      = paramOutputGain->load(std::memory_order_relaxed);
    return snapshot;
}

void ChromaSamplerAudioProcessor::enqueueMidiOutMessage(const juce::MidiMessage& msg, uint8_t portSlot) noexcept
{
    const int sz = msg.getRawDataSize();
    if (sz <= 0 || sz > 3)
        return;

    const auto scope = midiOutFifo.write(1);
    if (scope.blockSize1 > 0)
    {
        auto& slot = midiOutBuffer[static_cast<size_t>(scope.startIndex1)];
        slot.size = sz;
        slot.portSlot = (portSlot < kMaxMidiOutPorts) ? portSlot : 0;
        const auto* raw = msg.getRawData();
        for (int i = 0; i < sz; ++i)
            slot.data[i] = raw[i];
    }
}

void ChromaSamplerAudioProcessor::flushActiveMidiOutNotesInProcessBlock(const chroma::ZoneListPtr& zonesForBlock) noexcept
{
    for (auto& entry : activeMidiOutNotes)
    {
        if (!entry.active)
            continue;
        enqueueMidiOutMessage(juce::MidiMessage::noteOff(entry.channel, entry.sentNote, static_cast<uint8_t>(0)),
                              entry.portSlot);
        entry.active = false;
    }

    std::array<std::pair<uint8_t, uint8_t>, kMaxZones> targets {};
    size_t targetCount = 0;
    if (zonesForBlock)
    {
        for (const auto& z : *zonesForBlock)
        {
            if (!z.sendsMidiOut())
                continue;
            const uint8_t slot = (z.midiOutSlot >= 0 && z.midiOutSlot < kMaxMidiOutPorts)
                                     ? static_cast<uint8_t>(z.midiOutSlot)
                                     : 0;
            const uint8_t ch = static_cast<uint8_t>(std::clamp(z.midiOutChannel, 1, 16));
            bool exists = false;
            for (size_t i = 0; i < targetCount; ++i)
            {
                if (targets[i].first == slot && targets[i].second == ch)
                {
                    exists = true;
                    break;
                }
            }
            if (!exists && targetCount < targets.size())
                targets[targetCount++] = { slot, ch };
        }
    }

    for (size_t i = 0; i < targetCount; ++i)
    {
        const uint8_t slot = targets[i].first;
        const uint8_t ch = targets[i].second;
        enqueueMidiOutMessage(juce::MidiMessage::controllerEvent(ch, 64, 0), slot);   // Sustain Off
        enqueueMidiOutMessage(juce::MidiMessage::controllerEvent(ch, 123, 0), slot);  // All Notes Off
    }
}

void ChromaSamplerAudioProcessor::routeMidiOutInProcessBlock(const juce::MidiBuffer& midiMessages,
                                                             const chroma::ZoneListPtr& zonesForBlock) noexcept
{
    if (!zonesForBlock || zonesForBlock->empty() || midiMessages.isEmpty())
        return;

    auto collectActiveMidiTargets = [&](std::array<std::pair<uint8_t, uint8_t>, kMaxZones>& targets) noexcept -> size_t
    {
        size_t count = 0;
        for (const auto& z : *zonesForBlock)
        {
            if (!z.sendsMidiOut())
                continue;
            const uint8_t slot = (z.midiOutSlot >= 0 && z.midiOutSlot < kMaxMidiOutPorts)
                                     ? static_cast<uint8_t>(z.midiOutSlot)
                                     : 0;
            const uint8_t ch = static_cast<uint8_t>(std::clamp(z.midiOutChannel, 1, 16));
            bool dup = false;
            for (size_t i = 0; i < count; ++i)
            {
                if (targets[i].first == slot && targets[i].second == ch)
                {
                    dup = true;
                    break;
                }
            }
            if (!dup && count < targets.size())
                targets[count++] = { slot, ch };
        }
        return count;
    };

    for (const auto metadata : midiMessages)
    {
        const auto msg = metadata.getMessage();

        if (msg.isNoteOn() && msg.getVelocity() > 0)
        {
            const int srcNote = msg.getNoteNumber();
            const uint8_t vel = static_cast<uint8_t>(std::clamp(static_cast<int>(msg.getVelocity()), 1, 127));

            for (const auto& z : *zonesForBlock)
            {
                if (!z.sendsMidiOut() || !z.containsNote(srcNote))
                    continue;

                const uint8_t slot = (z.midiOutSlot >= 0 && z.midiOutSlot < kMaxMidiOutPorts)
                                         ? static_cast<uint8_t>(z.midiOutSlot)
                                         : 0;
                const uint8_t ch = static_cast<uint8_t>(std::clamp(z.midiOutChannel, 1, 16));
                const uint8_t outNote = static_cast<uint8_t>(std::clamp(srcNote + z.midiTranspose, 0, 127));

                enqueueMidiOutMessage(juce::MidiMessage::noteOn(ch, outNote, vel), slot);

                // Track exact sent (portSlot, channel, outNote) so Note Off always releases cleanly
                ActiveMidiOutNote* targetSlot = nullptr;
                for (auto& e : activeMidiOutNotes)
                {
                    if (!e.active)
                    {
                        targetSlot = &e;
                        break;
                    }
                }
                if (targetSlot == nullptr)
                    targetSlot = &activeMidiOutNotes[0];

                targetSlot->active = true;
                targetSlot->sourceNote = static_cast<uint8_t>(srcNote);
                targetSlot->sentNote = outNote;
                targetSlot->channel = ch;
                targetSlot->portSlot = slot;
            }
        }
        else if (msg.isNoteOff() || (msg.isNoteOn() && msg.getVelocity() == 0))
        {
            const uint8_t srcNote = static_cast<uint8_t>(msg.getNoteNumber());
            for (auto& e : activeMidiOutNotes)
            {
                if (e.active && e.sourceNote == srcNote)
                {
                    enqueueMidiOutMessage(juce::MidiMessage::noteOff(e.channel, e.sentNote, static_cast<uint8_t>(0)),
                                          e.portSlot);
                    e.active = false;
                }
            }
        }
        else if (msg.isAllNotesOff() || msg.isAllSoundOff())
        {
            flushActiveMidiOutNotesInProcessBlock(zonesForBlock);
        }
        else if (msg.isSustainPedalOn()
                 || msg.isSustainPedalOff()
                 || msg.isPitchWheel()
                 || msg.isChannelPressure()
                 || (msg.isController() && (msg.getControllerNumber() == 1 || msg.getControllerNumber() == 64)))
        {
            std::array<std::pair<uint8_t, uint8_t>, kMaxZones> targets {};
            const size_t targetCount = collectActiveMidiTargets(targets);
            for (size_t i = 0; i < targetCount; ++i)
            {
                auto outMsg = msg;
                if (outMsg.getChannel() > 0)
                    outMsg.setChannel(targets[i].second);
                enqueueMidiOutMessage(outMsg, targets[i].first);
            }
        }
    }
}

void ChromaSamplerAudioProcessor::processBlock(juce::AudioBuffer<float>& buffer,
                                               juce::MidiBuffer& midiMessages)
{
    juce::ScopedNoDenormals noDenormals;

    // Merge events from the on-screen MIDI keyboard & selected hardware MIDI IN
    keyboardState.processNextMidiBuffer(midiMessages, 0, buffer.getNumSamples(), true);

    chroma::ZoneListPtr zonesForBlock;
    {
        const juce::SpinLock::ScopedTryLockType tryLock(zonesLock);
        if (tryLock.isLocked())
            zonesForBlock = activeZones;
    }

    if (panicRequested.exchange(false, std::memory_order_acq_rel))
    {
        engine.reset();
        flushActiveMidiOutNotesInProcessBlock(zonesForBlock);
        buffer.clear();
        return;
    }

    // Forward per-zone MIDI OUT (lock-free FIFO with anti-stuck-note tracking)
    routeMidiOutInProcessBlock(midiMessages, zonesForBlock);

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

    bool notifyUi = false;
    auto& zone = editableZones[static_cast<size_t>(idx)];
    if (parameterID == chroma::ParamIDs::sampleIn)           zone.sampleIn = newValue;
    else if (parameterID == chroma::ParamIDs::sampleOut)     zone.sampleOut = newValue;
    else if (parameterID == chroma::ParamIDs::loopEnabled)   zone.loopEnabled = (newValue >= 0.5f);
    else if (parameterID == chroma::ParamIDs::loopCrossfade) zone.loopCrossfade = newValue;
    else if (parameterID == chroma::ParamIDs::reverse)       zone.reverse = (newValue >= 0.5f);
    else if (parameterID == chroma::ParamIDs::rootNote)    { zone.rootNote = std::clamp(static_cast<int>(std::lround(newValue)), 0, 127); notifyUi = true; }
    else if (parameterID == chroma::ParamIDs::tune)          zone.tuneSemitones = newValue;
    else return;

    publishZonesSnapshot(notifyUi);
}

void ChromaSamplerAudioProcessor::publishZonesSnapshot(bool notifyUiStructure)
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

    if (notifyUiStructure)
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

void ChromaSamplerAudioProcessor::setZoneOutputMode(int index, chroma::ZoneOutputMode mode)
{
    if (index < 0 || index >= static_cast<int>(editableZones.size()))
        return;

    auto& zone = editableZones[static_cast<size_t>(index)];
    if (zone.outputMode == mode)
        return;

    zone.outputMode = mode;
    refreshPerZoneMidiPorts();
}

void ChromaSamplerAudioProcessor::setZoneMidiOutDeviceName(int index, const juce::String& deviceName)
{
    if (index < 0 || index >= static_cast<int>(editableZones.size()))
        return;

    auto& zone = editableZones[static_cast<size_t>(index)];
    if (zone.midiOutDeviceName == deviceName)
        return;

    zone.midiOutDeviceName = deviceName;
    refreshPerZoneMidiPorts();
}

void ChromaSamplerAudioProcessor::setZoneMidiOutChannel(int index, int channel1To16)
{
    if (index < 0 || index >= static_cast<int>(editableZones.size()))
        return;

    auto& zone = editableZones[static_cast<size_t>(index)];
    const int clamped = std::clamp(channel1To16, 1, 16);
    if (zone.midiOutChannel == clamped)
        return;

    zone.midiOutChannel = clamped;
    publishZonesSnapshot();
}

void ChromaSamplerAudioProcessor::setZoneMidiTranspose(int index, int semitonesMinus36ToPlus36)
{
    if (index < 0 || index >= static_cast<int>(editableZones.size()))
        return;

    auto& zone = editableZones[static_cast<size_t>(index)];
    const int clamped = std::clamp(semitonesMinus36ToPlus36, -36, 36);
    if (zone.midiTranspose == clamped)
        return;

    zone.midiTranspose = clamped;
    publishZonesSnapshot();
}

void ChromaSamplerAudioProcessor::setZoneMidiProgram(int index, int programMinus1To127)
{
    if (index < 0 || index >= static_cast<int>(editableZones.size()))
        return;

    auto& zone = editableZones[static_cast<size_t>(index)];
    const int clamped = std::clamp(programMinus1To127, -1, 127);
    if (zone.midiProgram == clamped)
        return;

    zone.midiProgram = clamped;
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
    midiOutPool[0].reset();
    midiOutSlotDeviceIds[0].clear();
    midiOutSlotDeviceNames[0].clear();
    selectedMidiOutputId.clear();
    selectedMidiOutputName.clear();
    midiOutFifo.reset();

    if (deviceIdentifier.isEmpty())
    {
        refreshPerZoneMidiPorts();
        return true;
    }

    auto opened = juce::MidiOutput::openDevice(deviceIdentifier);
    if (opened == nullptr)
        return false;

    const auto devices = juce::MidiOutput::getAvailableDevices();
    for (const auto& d : devices)
    {
        if (d.identifier == deviceIdentifier)
        {
            selectedMidiOutputName = d.name;
            break;
        }
    }

    midiOutPool[0] = std::move(opened);
    midiOutSlotDeviceIds[0] = deviceIdentifier;
    midiOutSlotDeviceNames[0] = selectedMidiOutputName;
    selectedMidiOutputId = deviceIdentifier;
    refreshPerZoneMidiPorts();
    return true;
}

void ChromaSamplerAudioProcessor::setMidiOutputChannel(int channel1To16) noexcept
{
    midiOutputChannel.store(std::clamp(channel1To16, 1, 16), std::memory_order_relaxed);
}

void ChromaSamplerAudioProcessor::refreshPerZoneMidiPorts()
{
    const auto available = juce::MidiOutput::getAvailableDevices();

    // Collect distinct non-empty device names referenced by MIDI-enabled zones
    juce::StringArray wantedNames;
    juce::StringArray missingNames;

    for (auto& z : editableZones)
    {
        if (!z.sendsMidiOut() || z.midiOutDeviceName.isEmpty())
        {
            z.midiOutSlot = 0;
            continue;
        }

        // If zone asks for the same device already opened on global slot 0, reuse slot 0
        if (selectedMidiOutputName.isNotEmpty() && z.midiOutDeviceName == selectedMidiOutputName)
        {
            z.midiOutSlot = 0;
            continue;
        }

        bool foundAvail = false;
        for (const auto& d : available)
        {
            if (d.name == z.midiOutDeviceName)
            {
                foundAvail = true;
                break;
            }
        }

        if (!foundAvail)
        {
            // Device not currently plugged in -> fall back cleanly to global MIDI OUT (slot 0)
            z.midiOutSlot = 0;
            if (!missingNames.contains(z.midiOutDeviceName))
                missingNames.add(z.midiOutDeviceName);
            continue;
        }

        if (!wantedNames.contains(z.midiOutDeviceName) && wantedNames.size() < (kMaxMidiOutPorts - 1))
            wantedNames.add(z.midiOutDeviceName);
    }

    // Close per-zone slots (1..16) that are no longer needed
    for (int slot = 1; slot < kMaxMidiOutPorts; ++slot)
    {
        if (midiOutSlotDeviceNames[static_cast<size_t>(slot)].isNotEmpty()
            && !wantedNames.contains(midiOutSlotDeviceNames[static_cast<size_t>(slot)]))
        {
            midiOutPool[static_cast<size_t>(slot)].reset();
            midiOutSlotDeviceIds[static_cast<size_t>(slot)].clear();
            midiOutSlotDeviceNames[static_cast<size_t>(slot)].clear();
        }
    }

    // Open any newly required per-zone MIDI OUT ports
    for (const auto& devName : wantedNames)
    {
        int existingSlot = -1;
        for (int slot = 1; slot < kMaxMidiOutPorts; ++slot)
        {
            if (midiOutSlotDeviceNames[static_cast<size_t>(slot)] == devName && midiOutPool[static_cast<size_t>(slot)] != nullptr)
            {
                existingSlot = slot;
                break;
            }
        }
        if (existingSlot > 0)
            continue;

        int freeSlot = -1;
        for (int slot = 1; slot < kMaxMidiOutPorts; ++slot)
        {
            if (midiOutPool[static_cast<size_t>(slot)] == nullptr)
            {
                freeSlot = slot;
                break;
            }
        }
        if (freeSlot < 0)
            break;

        for (const auto& d : available)
        {
            if (d.name == devName)
            {
                if (auto opened = juce::MidiOutput::openDevice(d.identifier))
                {
                    midiOutPool[static_cast<size_t>(freeSlot)] = std::move(opened);
                    midiOutSlotDeviceIds[static_cast<size_t>(freeSlot)] = d.identifier;
                    midiOutSlotDeviceNames[static_cast<size_t>(freeSlot)] = d.name;
                }
                break;
            }
        }
    }

    // Assign resolved slot indices back onto editableZones
    for (auto& z : editableZones)
    {
        if (!z.sendsMidiOut() || z.midiOutDeviceName.isEmpty())
        {
            z.midiOutSlot = 0;
            continue;
        }
        if (selectedMidiOutputName.isNotEmpty() && z.midiOutDeviceName == selectedMidiOutputName)
        {
            z.midiOutSlot = 0;
            continue;
        }

        int resolved = 0; // fallback to global slot 0
        for (int slot = 1; slot < kMaxMidiOutPorts; ++slot)
        {
            if (midiOutSlotDeviceNames[static_cast<size_t>(slot)] == z.midiOutDeviceName
                && midiOutPool[static_cast<size_t>(slot)] != nullptr)
            {
                resolved = slot;
                break;
            }
        }
        z.midiOutSlot = resolved;
    }

    missingMidiDevicesSummary = missingNames.isEmpty()
        ? juce::String()
        : ("MIDI offline (fallback Globale): " + missingNames.joinIntoString(", "));

    publishZonesSnapshot();
}

void ChromaSamplerAudioProcessor::sendProgramChangeForZone(int index)
{
    if (index < 0 || index >= static_cast<int>(editableZones.size()))
        return;

    const auto& z = editableZones[static_cast<size_t>(index)];
    if (!z.sendsMidiOut() || z.midiProgram < 0 || z.midiProgram > 127)
        return;

    const int slot = (z.midiOutSlot >= 0 && z.midiOutSlot < kMaxMidiOutPorts) ? z.midiOutSlot : 0;
    const int ch = std::clamp(z.midiOutChannel, 1, 16);
    const auto msg = juce::MidiMessage::programChange(ch, z.midiProgram);

    auto* out = midiOutPool[static_cast<size_t>(slot)].get();
    if (out == nullptr && slot != 0)
        out = midiOutPool[0].get();

    if (out != nullptr)
        out->sendMessageNow(msg);
    else
        enqueueMidiOutMessage(msg, static_cast<uint8_t>(slot));
}

void ChromaSamplerAudioProcessor::sendAllZoneProgramChanges()
{
    for (int i = 0; i < static_cast<int>(editableZones.size()); ++i)
        sendProgramChangeForZone(i);
}

void ChromaSamplerAudioProcessor::triggerPanic()
{
    panicRequested.store(true, std::memory_order_release);
    keyboardState.allNotesOff(0);

    // Immediately silence all open external MIDI ports (even if audio thread is paused)
    for (auto& out : midiOutPool)
    {
        if (out == nullptr)
            continue;
        for (int ch = 1; ch <= 16; ++ch)
        {
            out->sendMessageNow(juce::MidiMessage::controllerEvent(ch, 64, 0));   // Sustain Off
            out->sendMessageNow(juce::MidiMessage::controllerEvent(ch, 123, 0));  // All Notes Off
        }
    }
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
            if (ev.size <= 0 || ev.size > 3)
                continue;

            const size_t slotIdx = (ev.portSlot < kMaxMidiOutPorts) ? static_cast<size_t>(ev.portSlot) : 0;
            auto* out = midiOutPool[slotIdx].get();
            if (out == nullptr && slotIdx != 0)
                out = midiOutPool[0].get();

            if (out != nullptr)
                out->sendMessageNow(juce::MidiMessage(ev.data, ev.size));
        }
    };

    if (scope.blockSize1 > 0) sendRange(scope.startIndex1, scope.blockSize1);
    if (scope.blockSize2 > 0) sendRange(scope.startIndex2, scope.blockSize2);
}

std::vector<ChromaSamplerAudioProcessor::RoutedMidiOutEvent> ChromaSamplerAudioProcessor::drainPendingMidiOutputForTesting()
{
    std::vector<RoutedMidiOutEvent> result;
    const int numReady = midiOutFifo.getNumReady();
    if (numReady <= 0)
        return result;

    result.reserve(static_cast<size_t>(numReady));
    const auto scope = midiOutFifo.read(numReady);
    for (int i = 0; i < scope.blockSize1; ++i)
        result.push_back(midiOutBuffer[static_cast<size_t>(scope.startIndex1 + i)]);
    for (int i = 0; i < scope.blockSize2; ++i)
        result.push_back(midiOutBuffer[static_cast<size_t>(scope.startIndex2 + i)]);
    return result;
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
            zt.setProperty("outputMode", chroma::zoneOutputModeToString(z.outputMode), nullptr);
            zt.setProperty("midiOutDeviceName", z.midiOutDeviceName, nullptr);
            zt.setProperty("midiOutChannel", z.midiOutChannel, nullptr);
            zt.setProperty("midiTranspose", z.midiTranspose, nullptr);
            zt.setProperty("midiProgram", z.midiProgram, nullptr);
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
            z.id                = static_cast<int>(zt.getProperty("id", i + 1));
            z.name              = zt.getProperty("name", "Zone " + juce::String(i + 1)).toString();
            z.lowNote           = std::clamp(static_cast<int>(zt.getProperty("lowNote", 0)), 0, 127);
            z.highNote          = std::clamp(static_cast<int>(zt.getProperty("highNote", 127)), z.lowNote, 127);
            z.rootNote          = std::clamp(static_cast<int>(zt.getProperty("rootNote", 60)), 0, 127);
            z.sampleIn          = std::clamp(static_cast<float>(zt.getProperty("sampleIn", 0.0f)), 0.0f, 1.0f);
            z.sampleOut         = std::clamp(static_cast<float>(zt.getProperty("sampleOut", 1.0f)), 0.0f, 1.0f);
            z.loopEnabled       = static_cast<bool>(zt.getProperty("loopEnabled", false));
            z.loopCrossfade     = std::clamp(static_cast<float>(zt.getProperty("loopCrossfade", 0.05f)), 0.0f, 0.45f);
            z.reverse           = static_cast<bool>(zt.getProperty("reverse", false));
            z.tuneSemitones     = std::clamp(static_cast<float>(zt.getProperty("tune", 0.0f)), -24.0f, 24.0f);
            z.gainDb            = std::clamp(static_cast<float>(zt.getProperty("gainDb", 0.0f)), -24.0f, 12.0f);
            z.outputMode        = chroma::zoneOutputModeFromString(zt.getProperty("outputMode", "audio").toString());
            z.midiOutDeviceName = zt.getProperty("midiOutDeviceName", "").toString();
            z.midiOutChannel    = std::clamp(static_cast<int>(zt.getProperty("midiOutChannel", 1)), 1, 16);
            z.midiTranspose     = std::clamp(static_cast<int>(zt.getProperty("midiTranspose", 0)), -36, 36);
            z.midiProgram       = std::clamp(static_cast<int>(zt.getProperty("midiProgram", -1)), -1, 127);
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
        refreshPerZoneMidiPorts();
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
    globalObj->setProperty("lpFilterEnabled", snap.lpFilterEnabled);
    globalObj->setProperty("lpFilterCutoff", snap.lpFilterCutoff);
    globalObj->setProperty("lpFilterResonance", snap.lpFilterResonance);
    globalObj->setProperty("hpFilterEnabled", snap.hpFilterEnabled);
    globalObj->setProperty("hpFilterCutoff", snap.hpFilterCutoff);
    globalObj->setProperty("hpFilterResonance", snap.hpFilterResonance);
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
            zObj->setProperty("outputMode", chroma::zoneOutputModeToString(z.outputMode));
            zObj->setProperty("midiOutDeviceName", z.midiOutDeviceName);
            zObj->setProperty("midiOutChannel", z.midiOutChannel);
            zObj->setProperty("midiTranspose", z.midiTranspose);
            zObj->setProperty("midiProgram", z.midiProgram);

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

        if (gObj->hasProperty("lpFilterCutoff") || gObj->hasProperty("hpFilterCutoff")
            || gObj->hasProperty("lpFilterEnabled") || gObj->hasProperty("hpFilterEnabled"))
        {
            const bool lpEn = gObj->hasProperty("lpFilterEnabled") ? static_cast<bool>(gObj->getProperty("lpFilterEnabled")) : true;
            const bool hpEn = gObj->hasProperty("hpFilterEnabled") ? static_cast<bool>(gObj->getProperty("hpFilterEnabled")) : true;
            setApvtsPlain(chroma::ParamIDs::lpFilterEnabled, lpEn ? 1.0f : 0.0f);
            setApvtsPlain(chroma::ParamIDs::lpFilterCutoff, readFloat("lpFilterCutoff", 20000.0f));
            setApvtsPlain(chroma::ParamIDs::lpFilterResonance, readFloat("lpFilterResonance", 0.71f));
            setApvtsPlain(chroma::ParamIDs::hpFilterEnabled, hpEn ? 1.0f : 0.0f);
            setApvtsPlain(chroma::ParamIDs::hpFilterCutoff, readFloat("hpFilterCutoff", 20.0f));
            setApvtsPlain(chroma::ParamIDs::hpFilterResonance, readFloat("hpFilterResonance", 0.71f));
        }
        else if (gObj->hasProperty("filterMode"))
        {
            // Backward compatibility with legacy single-filter .chromaset files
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
            const float legacyCut  = readFloat("filterCutoff", 20000.0f);
            const float legacyReso = readFloat("filterResonance", 0.71f);
            setApvtsPlain(chroma::ParamIDs::lpFilterEnabled, modeIdx == 1 ? 1.0f : 0.0f);
            setApvtsPlain(chroma::ParamIDs::lpFilterCutoff, modeIdx == 1 ? legacyCut : 20000.0f);
            setApvtsPlain(chroma::ParamIDs::lpFilterResonance, modeIdx == 1 ? legacyReso : 0.71f);
            setApvtsPlain(chroma::ParamIDs::hpFilterEnabled, modeIdx == 2 ? 1.0f : 0.0f);
            setApvtsPlain(chroma::ParamIDs::hpFilterCutoff, modeIdx == 2 ? legacyCut : 20.0f);
            setApvtsPlain(chroma::ParamIDs::hpFilterResonance, modeIdx == 2 ? legacyReso : 0.71f);
        }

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
        z.id                = zObj->hasProperty("id") ? static_cast<int>(zObj->getProperty("id")) : (i + 1);
        z.name              = zObj->hasProperty("name") ? zObj->getProperty("name").toString() : ("Zone " + juce::String(i + 1));
        z.lowNote           = std::clamp(zObj->hasProperty("lowNote") ? static_cast<int>(zObj->getProperty("lowNote")) : 0, 0, 127);
        z.highNote          = std::clamp(zObj->hasProperty("highNote") ? static_cast<int>(zObj->getProperty("highNote")) : 127, z.lowNote, 127);
        z.rootNote          = std::clamp(zObj->hasProperty("rootNote") ? static_cast<int>(zObj->getProperty("rootNote")) : 60, 0, 127);
        z.sampleIn          = std::clamp(zObj->hasProperty("sampleIn") ? static_cast<float>(zObj->getProperty("sampleIn")) : 0.0f, 0.0f, 1.0f);
        z.sampleOut         = std::clamp(zObj->hasProperty("sampleOut") ? static_cast<float>(zObj->getProperty("sampleOut")) : 1.0f, 0.0f, 1.0f);
        z.loopEnabled       = zObj->hasProperty("loopEnabled") ? static_cast<bool>(zObj->getProperty("loopEnabled")) : false;
        z.loopCrossfade     = std::clamp(zObj->hasProperty("loopCrossfade") ? static_cast<float>(zObj->getProperty("loopCrossfade")) : 0.05f, 0.0f, 0.45f);
        z.reverse           = zObj->hasProperty("reverse") ? static_cast<bool>(zObj->getProperty("reverse")) : false;
        z.tuneSemitones     = std::clamp(zObj->hasProperty("tune") ? static_cast<float>(zObj->getProperty("tune")) : 0.0f, -24.0f, 24.0f);
        z.gainDb            = std::clamp(zObj->hasProperty("gainDb") ? static_cast<float>(zObj->getProperty("gainDb")) : 0.0f, -24.0f, 12.0f);
        z.outputMode        = zObj->hasProperty("outputMode") ? chroma::zoneOutputModeFromString(zObj->getProperty("outputMode").toString()) : chroma::ZoneOutputMode::AudioOnly;
        z.midiOutDeviceName = zObj->hasProperty("midiOutDeviceName") ? zObj->getProperty("midiOutDeviceName").toString() : juce::String();
        z.midiOutChannel    = std::clamp(zObj->hasProperty("midiOutChannel") ? static_cast<int>(zObj->getProperty("midiOutChannel")) : 1, 1, 16);
        z.midiTranspose     = std::clamp(zObj->hasProperty("midiTranspose") ? static_cast<int>(zObj->getProperty("midiTranspose")) : 0, -36, 36);
        z.midiProgram       = std::clamp(zObj->hasProperty("midiProgram") ? static_cast<int>(zObj->getProperty("midiProgram")) : -1, -1, 127);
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
    refreshPerZoneMidiPorts();
    syncSelectedZoneToApvts();
    garbageCollectRetiredSamples();
    sendAllZoneProgramChanges();

    errorMessage.clear();
    return true;
}

void ChromaSamplerAudioProcessor::resetAllToDefaults()
{
    triggerPanic();
    engine.reset();

    // Restore every APVTS parameter to its declared default value
    isSyncingZoneToApvts.store(true, std::memory_order_release);
    for (auto* param : getParameters())
    {
        if (auto* ranged = dynamic_cast<juce::RangedAudioParameter*>(param))
            ranged->setValueNotifyingHost(ranged->getDefaultValue());
    }
    isSyncingZoneToApvts.store(false, std::memory_order_release);

    // Reset multi-zone list back to a single clean default zone
    for (const auto& old : editableZones)
        if (old.sample)
            retiredSamples.push_back(old.sample);

    editableZones.clear();
    nextZoneId = 2;

    chroma::SampleZone defaultZone;
    defaultZone.id = 1;
    defaultZone.name = "Zone 1";
    defaultZone.lowNote = 0;
    defaultZone.highNote = 127;
    defaultZone.rootNote = 60;
    editableZones.push_back(std::move(defaultZone));

    selectedZoneIndex.store(0, std::memory_order_release);
    selectedZoneId.store(1, std::memory_order_release);

    // Reset MIDI routing to defaults (Host/DAW IN, Global OUT Off, Ch 1)
    selectMidiInputDevice({});
    selectMidiOutputDevice({});
    setMidiOutputChannel(1);
    missingMidiDevicesSummary.clear();

    refreshPerZoneMidiPorts();
    syncSelectedZoneToApvts();
    publishZonesSnapshot(true);
    garbageCollectRetiredSamples();
}

juce::AudioProcessorEditor* ChromaSamplerAudioProcessor::createEditor()
{
    return new ChromaSamplerAudioProcessorEditor(*this);
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new ChromaSamplerAudioProcessor();
}
