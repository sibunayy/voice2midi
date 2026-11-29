#pragma once
// Voice -> MIDI engine. Real-time safe: no allocation, no locks in process().
#include "ChordGenerator.h"
#include "OnsetGate.h"
#include "PitchDetector.h"
#include "Scales.h"
#include <atomic>
#include <cstdint>

namespace v2m {

struct MidiEvent {
    enum Type : uint8_t { NoteOn, NoteOff, PitchBend } type = NoteOn;
    int sampleOffset = 0;
    int channel = 1;   // 1..16
    int note = 0;
    int velocity = 0;
    int bend = 8192;   // 0..16383
};

struct EventSink {
    virtual ~EventSink() = default;
    virtual void add(const MidiEvent& e) = 0;
};

// State of one analysis hop, for debug logs and the offline runner.
struct HopInfo {
    int sampleOffset = 0;      // position of the hop inside the current process() call
    float frequency = 0.0f;    // detected pitch, Hz (0 = none)
    float confidence = 0.0f;   // raw detector confidence
    float levelDb = -120.0f;   // peak level after input gain
    bool gateOpen = false;
    bool onset = false;
    bool voiced = false;
    float sung = -1.0f;        // filtered fractional MIDI note, -1 = none
    int held = -1;             // held note after this hop, -1 = none
};

struct HopObserver {
    virtual ~HopObserver() = default;
    virtual void onHop(const HopInfo& h) = 0; // called on the audio thread
};

struct EngineParams {
    // Input
    float inputGainDb = 0.0f;
    float sensitivity = 0.5f;      // 0..1. Sets gate and confidence together.
    bool advanced = false;         // true: use gateDb/confidence below.
    float gateDb = -50.0f;
    float confidence = 0.80f;
    float lowestHz = 90.0f;
    float highestHz = 1400.0f;
    // Scale lock and note decision
    int key = 0;
    ScaleType scale = ScaleType::Chromatic;
    uint16_t customMask = 0x0FFF;
    float snapStrength = 1.0f;     // 1 = only scale notes. Lower = accurate off-scale notes pass.
    float hysteresisCents = 25.0f;
    int stableHops = 4;            // hops (64 samples) a first note must hold before it starts
    float changeMs = 15.0f;        // time a new pitch must hold before the note changes
    // Drift guard: a note change needs a pitch move of moveSt (st) within moveWindowMs, or a
    // new attack. Slow drift inside a sung note does not change it. 0 = off.
    float moveSt = 0.8f;
    float moveWindowMs = 60.0f;
    float farSt = 1.2f;            // deviations beyond this always count as a change
    float glideSpeed = 35.0f;      // st/s: a faster pitch is still gliding, no note change yet
    float minNoteMs = 60.0f;
    float releaseMs = 30.0f;
    bool retrigger = true;
    float attackSettleMs = 20.0f;   // max wait for a scooped attack to settle. 0 = fastest.
    float settleCents = 25.0f;     // early start allowed if this close to a note
    float slideRate = 4.0f;        // semitones/second that counts as "still sliding"

    float onsetDb = 14.0f;   // level rise that counts as a new syllable
    // Tuning reference: cents added to A4 = 440 Hz (for example -30 for a flat singer).
    float tuningCents = 0.0f;
    // Drift
    bool driftCompensation = false;
    float driftSeconds = 6.0f;
    float driftMaxSpeed = 8.0f;    // st/s: only steadier hops teach the tuning
    // Pitch bend output
    bool bendEnabled = false;
    float bendRange = 2.0f;        // semitones, match the instrument
    float bendAmount = 1.0f;       // 0..1
    float bendSmoothMs = 15.0f;
    // Output
    int channel = 1;
    int octave = 0;
    int transpose = 0;
    bool dynamicVelocity = true;
    int fixedVelocity = 100;
    ChordMode chord = ChordMode::Off;
    int inversion = 0;
    bool openVoicing = false;
    bool legato = false;
};

struct EngineMeters {
    std::atomic<float> sungNote { -1.0f };    // fractional MIDI note (drift corrected), -1 = none
    std::atomic<int> heldNote { -1 };         // snapped note before octave/transpose
    std::atomic<float> centsOff { 0.0f };     // sung pitch vs. held note, cents
    std::atomic<float> driftCents { 0.0f };
    std::atomic<float> levelDb { -120.0f };
    std::atomic<float> confidence { 0.0f };
};

class VoiceEngine {
public:
    static constexpr int hopSize = 64;

    void prepare(double sampleRate);
    void reset();
    void setParams(const EngineParams& p);
    void process(const float* mono, int numSamples, EventSink& sink);
    void allNotesOff(int sampleOffset, EventSink& sink);
    void requestDriftReset() { driftResetRequested.store(true); }
    // Optional per-hop observer (debug take recorder, offline runner). nullptr = off.
    void setObserver(HopObserver* o) { observer = o; }

    // Estimated detection latency in samples (for optional host reporting).
    int estimatedLatencySamples() const;
    float driftCents() const { return drift; }

    EngineMeters meters;

private:
    void hop(int offset, EventSink& sink);
    void hopImpl(int offset, EventSink& sink);
    int snap(double m) const;
    void startNotes(int note, int velocity, int offset, EventSink& sink);
    void changeNotes(int note, int velocity, int offset, EventSink& sink);
    void stopNotes(int offset, EventSink& sink);
    Chord outputChordFor(int note) const;
    int velocityFromLevel() const;
    void updateBend(double sung, int offset, EventSink& sink, bool force);
    double pitchSpeed() const;

    double fs = 48000.0;
    double hopSeconds = hopSize / 48000.0;
    EngineParams params;
    ScaleLock scaleLock;
    PitchDetector detector;
    OnsetGate gate;
    float gain = 1.0f;
    float gateDb = -50.0f, confThreshold = 0.75f;

    // Peak envelope: instant attack, 30 ms release. Smooth on low notes.
    float envelope = 0.0f, envRelease = 0.999f;
    float power = 0.0f, powerCoef = 0.003f;   // 8 ms power average for attack detection
    int hopCounter = 0;
    int hopsSinceGateOpen = 0;

    // Decision state
    int held = -1;
    Chord activeOut;
    int activeChannel = 1;
    int candidate = -1, candidateCount = 0;
    double changeTime = 0.0;       // time the candidate has held while a note sounds
    static constexpr int longMask = 127;
    double longHist[longMask + 1] {}; // filtered pitch of the newest voiced hops
    int longCount = 0, longPos = 0;
    double timeSinceArticulation = 1.0;
    bool prevVoiced = false;
    double onsetPending = 0.0;
    float confSmoothed = 0.0f;
    double heldTime = 0.0, unvoicedTime = 0.0, timeSinceOnset = 1.0;
    double median[3] {};
    int medianCount = 0, medianPos = 0;
    double history[8] {};
    int historyCount = 0, historyPos = 0;
    double voicedTime = 0.0;
    float drift = 0.0f;
    std::atomic<bool> driftResetRequested { false };
    double bendSmoothed = 0.0;
    int lastBendSent = 8192;
    int hopsSinceBend = 0;
    HopObserver* observer = nullptr;
    HopInfo info;
};

} // namespace v2m
