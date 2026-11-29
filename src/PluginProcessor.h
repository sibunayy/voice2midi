#pragma once
#include "DebugRecorder.h"
#include "Parameters.h"
#include "dsp/VoiceEngine.h"
#include <juce_audio_processors/juce_audio_processors.h>

class Voice2MidiProcessor final : public juce::AudioProcessor {
public:
    Voice2MidiProcessor();
    ~Voice2MidiProcessor() override = default;

    void prepareToPlay(double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    void reset() override;
    bool isBusesLayoutSupported(const BusesLayout& layouts) const override;
    void processBlock(juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    void processBlockBypassed(juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using AudioProcessor::processBlock;          // double version: not used
    using AudioProcessor::processBlockBypassed;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return JucePlugin_Name; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return true; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram(int) override {}
    const juce::String getProgramName(int) override { return {}; }
    void changeProgramName(int, const juce::String&) override {}

    void getStateInformation(juce::MemoryBlock& destData) override;
    void setStateInformation(const void* data, int sizeInBytes) override;

    juce::AudioProcessorValueTreeState apvts;
    v2m::VoiceEngine engine;
    DebugRecorder recorder;

    // Message thread. Saves the last 30 s (audio, analysis, MIDI, settings).
    // Returns the WAV file, or {} on failure.
    juce::File saveDebugTake();
    static juce::File debugTakeFolder();

private:
    v2m::EngineParams readParams() const;
    double currentRate = 48000.0;
    // Raw parameter values, cached once so the audio thread never builds strings.
    struct Ptrs {
        std::atomic<float>* inputGain = nullptr;
        std::atomic<float>* sensitivity = nullptr;
        std::atomic<float>* advanced = nullptr;
        std::atomic<float>* gate = nullptr;
        std::atomic<float>* confidence = nullptr;
        std::atomic<float>* lowest = nullptr;
        std::atomic<float>* highest = nullptr;
        std::atomic<float>* key = nullptr;
        std::atomic<float>* scale = nullptr;
        std::atomic<float>* snap = nullptr;
        std::atomic<float>* hysteresis = nullptr;
        std::atomic<float>* stability = nullptr;
        std::atomic<float>* changeTime = nullptr;
        std::atomic<float>* minNote = nullptr;
        std::atomic<float>* release = nullptr;
        std::atomic<float>* retrigger = nullptr;
        std::atomic<float>* settle = nullptr;
        std::atomic<float>* driftOn = nullptr;
        std::atomic<float>* driftSpeed = nullptr;
        std::atomic<float>* bendOn = nullptr;
        std::atomic<float>* bendRange = nullptr;
        std::atomic<float>* bendAmount = nullptr;
        std::atomic<float>* bendSmooth = nullptr;
        std::atomic<float>* channel = nullptr;
        std::atomic<float>* octave = nullptr;
        std::atomic<float>* transpose = nullptr;
        std::atomic<float>* velMode = nullptr;
        std::atomic<float>* velocity = nullptr;
        std::atomic<float>* chord = nullptr;
        std::atomic<float>* inversion = nullptr;
        std::atomic<float>* openVoicing = nullptr;
        std::atomic<float>* legato = nullptr;
        std::atomic<float>* passAudio = nullptr;
        std::atomic<float>* reportLatency = nullptr;
    } ptr;
    std::array<std::atomic<float>*, 12> customPtrs {};
    juce::AudioBuffer<float> monoBuffer;
    bool latencyReported = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(Voice2MidiProcessor)
};
