#include "PluginProcessor.h"
#include "PluginEditor.h"

using namespace juce;

AudioProcessorValueTreeState::ParameterLayout createParameterLayout() {
    using P = AudioProcessorValueTreeState::ParameterLayout;
    P layout;
    auto pct = [](float v, int) { return String(roundToInt(v * 100.0f)) + " %"; };
    auto dB  = [](float v, int) { return String(v, 1) + " dB"; };
    auto ms  = [](float v, int) { return String(roundToInt(v)) + " ms"; };
    auto hz  = [](float v, int) { return String(roundToInt(v)) + " Hz"; };
    auto ct  = [](float v, int) { return String(roundToInt(v)) + " ct"; };
    auto attr = [](auto fn) { return AudioParameterFloatAttributes().withStringFromValueFunction(fn); };
    auto f = [&](const char* id, const char* name, NormalisableRange<float> r, float def, auto fmt) {
        layout.add(std::make_unique<AudioParameterFloat>(ParameterID { id, 1 }, name, r, def, attr(fmt)));
    };
    auto b = [&](const String& id, const String& name, bool def) {
        layout.add(std::make_unique<AudioParameterBool>(ParameterID { id, 1 }, name, def));
    };
    auto i = [&](const char* id, const char* name, int lo, int hi, int def) {
        layout.add(std::make_unique<AudioParameterInt>(ParameterID { id, 1 }, name, lo, hi, def));
    };
    auto c = [&](const char* id, const char* name, const char* const* names, int def) {
        StringArray items;
        for (int k = 0; names[k] != nullptr; ++k) items.add(names[k]);
        layout.add(std::make_unique<AudioParameterChoice>(ParameterID { id, 1 }, name, items, def));
    };

    // Input
    f(ParamID::inputGain, "Input Gain", { -24.0f, 24.0f, 0.1f }, 0.0f, dB);
    f(ParamID::sensitivity, "Sensitivity", { 0.0f, 1.0f, 0.01f }, 0.5f, pct);
    b(ParamID::advanced, "Advanced Gate", false);
    f(ParamID::gate, "Gate Threshold", { -80.0f, -10.0f, 0.5f }, -50.0f, dB);
    f(ParamID::confidence, "Pitch Confidence", { 0.40f, 0.98f, 0.01f }, 0.80f, pct);
    f(ParamID::lowest, "Lowest Pitch", NormalisableRange<float>(50.0f, 400.0f, 1.0f, 0.5f), 80.0f, hz);
    f(ParamID::highest, "Highest Pitch", NormalisableRange<float>(400.0f, 2000.0f, 1.0f, 0.5f), 1400.0f, hz);

    // Scale and note decision
    c(ParamID::key, "Key", v2m::keyNames(), 0);
    c(ParamID::scale, "Scale", v2m::scaleNames(), 0);
    f(ParamID::snap, "Snap Strength", { 0.0f, 1.0f, 0.01f }, 1.0f, pct);
    f(ParamID::hysteresis, "Note Hold", { 0.0f, 50.0f, 1.0f }, 25.0f, ct);
    i(ParamID::stability, "Note Stability", 1, 8, 4);
    f(ParamID::changeTime, "Note Change Time", { 0.0f, 120.0f, 1.0f }, 15.0f, ms);
    f(ParamID::minNote, "Min Note Length", { 0.0f, 200.0f, 1.0f }, 60.0f, ms);
    f(ParamID::release, "Release Hold", { 5.0f, 200.0f, 1.0f }, 30.0f, ms);
    b(ParamID::retrigger, "Retrigger On Attack", true);
    f(ParamID::settle, "Attack Settle", { 0.0f, 80.0f, 1.0f }, 20.0f, ms);
    for (int pc = 0; pc < 12; ++pc)
        b(ParamID::custom(pc), String("Custom ") + v2m::keyNames()[pc], true);

    // Drift and pitch bend
    b(ParamID::driftOn, "Drift Compensation", false);
    f(ParamID::driftSpeed, "Drift Speed", NormalisableRange<float>(1.0f, 30.0f, 0.1f, 0.5f), 6.0f,
      [](float v, int) { return String(v, 1) + " s"; });
    b(ParamID::bendOn, "Pitch Bend Output", false);
    i(ParamID::bendRange, "Bend Range", 1, 24, 2);
    f(ParamID::bendAmount, "Bend Amount", { 0.0f, 1.0f, 0.01f }, 1.0f, pct);
    f(ParamID::bendSmooth, "Bend Smoothing", NormalisableRange<float>(1.0f, 100.0f, 1.0f, 0.5f), 15.0f, ms);

    // Output
    i(ParamID::channel, "MIDI Channel", 1, 16, 1);
    i(ParamID::octave, "Octave", -3, 3, 0);
    i(ParamID::transpose, "Transpose", -12, 12, 0);
    static const char* const velNames[] = { "Dynamic", "Fixed", nullptr };
    c(ParamID::velMode, "Velocity Mode", velNames, 0);
    i(ParamID::velocity, "Fixed Velocity", 1, 127, 100);
    c(ParamID::chord, "Chord", v2m::chordModeNames(), 0);
    i(ParamID::inversion, "Inversion", 0, 3, 0);
    b(ParamID::openVoicing, "Open Voicing", false);
    b(ParamID::legato, "Legato", false);
    b(ParamID::passAudio, "Pass Audio", true);
    b(ParamID::reportLatency, "Report Latency", false);
    return layout;
}

Voice2MidiProcessor::Voice2MidiProcessor()
    : AudioProcessor(BusesProperties()
                         .withInput("Input", AudioChannelSet::stereo(), true)
                         .withOutput("Output", AudioChannelSet::stereo(), true)),
      apvts(*this, nullptr, "Voice2Midi", createParameterLayout()) {
    ptr.inputGain = apvts.getRawParameterValue(ParamID::inputGain);
    ptr.sensitivity = apvts.getRawParameterValue(ParamID::sensitivity);
    ptr.advanced = apvts.getRawParameterValue(ParamID::advanced);
    ptr.gate = apvts.getRawParameterValue(ParamID::gate);
    ptr.confidence = apvts.getRawParameterValue(ParamID::confidence);
    ptr.lowest = apvts.getRawParameterValue(ParamID::lowest);
    ptr.highest = apvts.getRawParameterValue(ParamID::highest);
    ptr.key = apvts.getRawParameterValue(ParamID::key);
    ptr.scale = apvts.getRawParameterValue(ParamID::scale);
    ptr.snap = apvts.getRawParameterValue(ParamID::snap);
    ptr.hysteresis = apvts.getRawParameterValue(ParamID::hysteresis);
    ptr.stability = apvts.getRawParameterValue(ParamID::stability);
    ptr.changeTime = apvts.getRawParameterValue(ParamID::changeTime);
    ptr.minNote = apvts.getRawParameterValue(ParamID::minNote);
    ptr.release = apvts.getRawParameterValue(ParamID::release);
    ptr.retrigger = apvts.getRawParameterValue(ParamID::retrigger);
    ptr.settle = apvts.getRawParameterValue(ParamID::settle);
    ptr.driftOn = apvts.getRawParameterValue(ParamID::driftOn);
    ptr.driftSpeed = apvts.getRawParameterValue(ParamID::driftSpeed);
    ptr.bendOn = apvts.getRawParameterValue(ParamID::bendOn);
    ptr.bendRange = apvts.getRawParameterValue(ParamID::bendRange);
    ptr.bendAmount = apvts.getRawParameterValue(ParamID::bendAmount);
    ptr.bendSmooth = apvts.getRawParameterValue(ParamID::bendSmooth);
    ptr.channel = apvts.getRawParameterValue(ParamID::channel);
    ptr.octave = apvts.getRawParameterValue(ParamID::octave);
    ptr.transpose = apvts.getRawParameterValue(ParamID::transpose);
    ptr.velMode = apvts.getRawParameterValue(ParamID::velMode);
    ptr.velocity = apvts.getRawParameterValue(ParamID::velocity);
    ptr.chord = apvts.getRawParameterValue(ParamID::chord);
    ptr.inversion = apvts.getRawParameterValue(ParamID::inversion);
    ptr.openVoicing = apvts.getRawParameterValue(ParamID::openVoicing);
    ptr.legato = apvts.getRawParameterValue(ParamID::legato);
    ptr.passAudio = apvts.getRawParameterValue(ParamID::passAudio);
    ptr.reportLatency = apvts.getRawParameterValue(ParamID::reportLatency);
    for (int pc = 0; pc < 12; ++pc) customPtrs[(size_t) pc] = apvts.getRawParameterValue(ParamID::custom(pc));
}

bool Voice2MidiProcessor::isBusesLayoutSupported(const BusesLayout& layouts) const {
    const auto in = layouts.getMainInputChannelSet();
    const auto out = layouts.getMainOutputChannelSet();
    if (in != out) return false;
    return in == AudioChannelSet::mono() || in == AudioChannelSet::stereo();
}

v2m::EngineParams Voice2MidiProcessor::readParams() const {
    v2m::EngineParams p;
    p.inputGainDb = ptr.inputGain->load();
    p.sensitivity = ptr.sensitivity->load();
    p.advanced = ptr.advanced->load() > 0.5f;
    p.gateDb = ptr.gate->load();
    p.confidence = ptr.confidence->load();
    p.lowestHz = ptr.lowest->load();
    p.highestHz = ptr.highest->load();
    p.key = (int) ptr.key->load();
    p.scale = (v2m::ScaleType) (int) ptr.scale->load();
    uint16_t mask = 0;
    for (int pc = 0; pc < 12; ++pc)
        if (customPtrs[(size_t) pc]->load() > 0.5f) mask = (uint16_t) (mask | (1u << pc));
    p.customMask = mask;
    p.snapStrength = ptr.snap->load();
    p.hysteresisCents = ptr.hysteresis->load();
    p.stableHops = (int) ptr.stability->load();
    p.changeMs = ptr.changeTime->load();
    p.minNoteMs = ptr.minNote->load();
    p.releaseMs = ptr.release->load();
    p.retrigger = ptr.retrigger->load() > 0.5f;
    p.attackSettleMs = ptr.settle->load();
    p.driftCompensation = ptr.driftOn->load() > 0.5f;
    p.driftSeconds = ptr.driftSpeed->load();
    p.bendEnabled = ptr.bendOn->load() > 0.5f;
    p.bendRange = ptr.bendRange->load();
    p.bendAmount = ptr.bendAmount->load();
    p.bendSmoothMs = ptr.bendSmooth->load();
    p.channel = (int) ptr.channel->load();
    p.octave = (int) ptr.octave->load();
    p.transpose = (int) ptr.transpose->load();
    p.dynamicVelocity = (int) ptr.velMode->load() == 0;
    p.fixedVelocity = (int) ptr.velocity->load();
    p.chord = (v2m::ChordMode) (int) ptr.chord->load();
    p.inversion = (int) ptr.inversion->load();
    p.openVoicing = ptr.openVoicing->load() > 0.5f;
    p.legato = ptr.legato->load() > 0.5f;
    return p;
}

void Voice2MidiProcessor::prepareToPlay(double sampleRate, int samplesPerBlock) {
    monoBuffer.setSize(1, jmax(512, samplesPerBlock), false, true, true);
    engine.setParams(readParams());
    engine.prepare(sampleRate);
    currentRate = sampleRate;
    recorder.prepare(sampleRate);
    engine.setObserver(&recorder);
}

File Voice2MidiProcessor::debugTakeFolder() {
    return File::getSpecialLocation(File::userDocumentsDirectory).getChildFile("Voice2Midi").getChildFile("Debug Takes");
}

File Voice2MidiProcessor::saveDebugTake() {
    return recorder.save(debugTakeFolder(), readParams());
}

void Voice2MidiProcessor::reset() {
    engine.reset();
}

namespace {
// Converts engine events into JUCE MIDI messages at the right sample position.
struct MidiBufferSink final : v2m::EventSink {
    MidiBuffer& out;
    DebugRecorder* recorder = nullptr;
    int base = 0;
    explicit MidiBufferSink(MidiBuffer& m) : out(m) {}
    void add(const v2m::MidiEvent& e) override {
        if (recorder != nullptr) recorder->onEvent(e);
        const int t = base + e.sampleOffset;
        switch (e.type) {
            case v2m::MidiEvent::NoteOn:
                out.addEvent(MidiMessage::noteOn(e.channel, e.note, (uint8) jlimit(1, 127, e.velocity)), t); break;
            case v2m::MidiEvent::NoteOff:
                out.addEvent(MidiMessage::noteOff(e.channel, e.note), t); break;
            case v2m::MidiEvent::PitchBend:
                out.addEvent(MidiMessage::pitchWheel(e.channel, e.bend), t); break;
        }
    }
};
}

void Voice2MidiProcessor::processBlock(AudioBuffer<float>& buffer, MidiBuffer& midi) {
    ScopedNoDenormals noDenormals;
    midi.clear(); // the plugin only sends MIDI; it ignores incoming MIDI

    const int numSamples = buffer.getNumSamples();
    const int numCh = jmin(buffer.getNumChannels(), getTotalNumInputChannels());
    engine.setParams(readParams());

    const bool wantLatency = ptr.reportLatency->load() > 0.5f;
    if (wantLatency != latencyReported) {
        setLatencySamples(wantLatency ? engine.estimatedLatencySamples() : 0);
        latencyReported = wantLatency;
    }

    MidiBufferSink sink(midi);
    const int chunkMax = monoBuffer.getNumSamples();
    for (int start = 0; start < numSamples; start += chunkMax) {
        const int n = jmin(chunkMax, numSamples - start);
        float* mono = monoBuffer.getWritePointer(0);
        if (numCh <= 0) {
            FloatVectorOperations::clear(mono, n);
        } else {
            FloatVectorOperations::copy(mono, buffer.getReadPointer(0, start), n);
            for (int ch = 1; ch < numCh; ++ch) FloatVectorOperations::add(mono, buffer.getReadPointer(ch, start), n);
            if (numCh > 1) FloatVectorOperations::multiply(mono, 1.0f / (float) numCh, n);
        }
        sink.base = start;
        const bool rec = recorder.beginChunk();
        sink.recorder = rec ? &recorder : nullptr;
        engine.process(mono, n, sink);
        if (rec) recorder.endChunk(mono, n);
    }

    if (ptr.passAudio->load() < 0.5f) buffer.clear();
}

void Voice2MidiProcessor::processBlockBypassed(AudioBuffer<float>&, MidiBuffer& midi) {
    midi.clear();
    MidiBufferSink sink(midi);
    engine.allNotesOff(0, sink); // no stuck notes when bypass turns on
}

AudioProcessorEditor* Voice2MidiProcessor::createEditor() {
    return new Voice2MidiEditor(*this);
}

void Voice2MidiProcessor::getStateInformation(MemoryBlock& destData) {
    auto state = apvts.copyState();
    if (auto xml = state.createXml()) copyXmlToBinary(*xml, destData);
}

void Voice2MidiProcessor::setStateInformation(const void* data, int sizeInBytes) {
    if (auto xml = getXmlFromBinary(data, sizeInBytes))
        if (xml->hasTagName(apvts.state.getType()))
            apvts.replaceState(ValueTree::fromXml(*xml));
}

AudioProcessor* JUCE_CALLTYPE createPluginFilter() {
    return new Voice2MidiProcessor();
}
