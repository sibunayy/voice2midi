#include "VoiceEngine.h"
#include <algorithm>
#include <cmath>

namespace v2m {

void VoiceEngine::prepare(double sampleRate) {
    fs = sampleRate > 0 ? sampleRate : 48000.0;
    hopSeconds = hopSize / fs;
    envRelease = (float) std::exp(-1.0 / (0.030 * fs));
    powerCoef = (float) (1.0 - std::exp(-1.0 / (0.008 * fs)));
    detector.prepare(fs);
    setParams(params);
    reset();
}

void VoiceEngine::reset() {
    detector.reset();
    gate.reset();
    envelope = 0.0f; power = 0.0f;
    hopCounter = 0;
    hopsSinceGateOpen = 0;
    held = -1;
    activeOut = Chord {};
    candidate = -1; candidateCount = 0; changeTime = 0.0;
    prevVoiced = false; confSmoothed = 0.0f; onsetPending = 0.0;
    heldTime = unvoicedTime = 0.0; timeSinceOnset = 1.0;
    medianCount = medianPos = 0;
    historyCount = historyPos = 0; voicedTime = 0.0;
    longCount = longPos = 0; timeSinceArticulation = 1.0;
    bendSmoothed = 0.0; lastBendSent = 8192; hopsSinceBend = 0;
    meters.heldNote.store(-1);
    meters.sungNote.store(-1.0f);
}

void VoiceEngine::setParams(const EngineParams& p) {
    params = p;
    params.stableHops = std::clamp(params.stableHops, 1, 16);
    params.changeMs = std::clamp(params.changeMs, 0.0f, 200.0f);
    params.channel = std::clamp(params.channel, 1, 16);
    params.fixedVelocity = std::clamp(params.fixedVelocity, 1, 127);
    params.bendRange = std::clamp(params.bendRange, 1.0f, 48.0f);
    gain = std::pow(10.0f, params.inputGainDb / 20.0f);
    if (params.advanced) {
        gateDb = params.gateDb;
        confThreshold = params.confidence;
    } else {
        const float s = std::clamp(params.sensitivity, 0.0f, 1.0f);
        gateDb = -30.0f - 40.0f * s;        // 0 -> -30 dB, 1 -> -70 dB
        confThreshold = 0.95f - 0.30f * s;  // 0 -> 0.95,   1 -> 0.65
    }
    detector.setRange(params.lowestHz, params.highestHz);
    scaleLock.set(params.key, params.scale, params.customMask);
}

int VoiceEngine::estimatedLatencySamples() const {
    // About one lowest-pitch period of buffering plus the confirmation hops.
    return (int) std::lround(fs / std::max(30.0f, params.lowestHz)) + params.stableHops * hopSize;
}

void VoiceEngine::process(const float* mono, int numSamples, EventSink& sink) {
    if (driftResetRequested.exchange(false)) drift = 0.0f;
    for (int i = 0; i < numSamples; ++i) {
        const float x = mono[i] * gain;
        detector.pushInput(x);
        const float ax = std::abs(x);
        envelope = ax > envelope ? ax : envelope * envRelease;
        power += (x * x - power) * powerCoef;
        if (++hopCounter >= hopSize) {
            hop(i, sink);
            hopCounter = 0;
        }
    }
    meters.driftCents.store(drift);
}

int VoiceEngine::snap(double m) const {
    const int chromatic = (int) std::lround(m);
    if (scaleLock.allows(chromatic)) return chromatic;
    // Off-scale note: let it pass if it is sung accurately enough.
    const double tolerance = (1.0 - std::clamp(params.snapStrength, 0.0f, 1.0f)) * 0.5;
    if (std::abs(m - chromatic) < tolerance) return chromatic;
    return scaleLock.nearestAllowed(m);
}

void VoiceEngine::hop(int offset, EventSink& sink) {
    info = HopInfo {};
    info.sampleOffset = offset;
    hopImpl(offset, sink);
    info.held = held;
    if (observer != nullptr) observer->onHop(info);
}

void VoiceEngine::hopImpl(int offset, EventSink& sink) {
    const bool wasOpen = gate.isOpen();
    const bool onset = gate.update(envelope, power, gateDb, params.onsetDb);
    // An attack can arrive before the pitch of the new syllable is known. Remember it
    // for a short time, so a repeated syllable on the same pitch still retriggers.
    if (onset) onsetPending = 0.08;
    else onsetPending = std::max(0.0, onsetPending - hopSeconds);
    // A level rise inside a sound that is already tracked (a stressed syllable, a
    // crescendo) must not reset the pitch tracker. Only a rise after a lost pitch does.
    if (!gate.isOpen()) { hopsSinceGateOpen = 0; detector.forgetPitch(); }
    else if (!wasOpen || (onset && !prevVoiced)) { hopsSinceGateOpen = 1; detector.forgetPitch(); }
    else ++hopsSinceGateOpen;
    // After an attack, analyse only the new sound, so old sound or silence in
    // the frame cannot cause octave errors or delay. The gate opens in the hop
    // where the sound starts, so the sound is about (hops - 0.5) hops long.
    const int newest = gate.isOpen()
        ? std::max(1, ((2 * hopsSinceGateOpen - 1) * hopSize / 2) / detector.decimationFactor()) : 0;
    // Under the gate the signal is noise. Do not analyse it: the result is random.
    PitchDetector::Result pr;
    if (gate.isOpen()) pr = detector.analyze(newest);
    meters.levelDb.store(gate.level());
    info.frequency = pr.frequency; info.confidence = pr.confidence;
    info.levelDb = gate.level(); info.gateOpen = gate.isOpen(); info.onset = onset;
    {
        // Smooth the meter: quick rise, slower fall. Zero under the gate.
        const float target = gate.isOpen() ? pr.confidence : 0.0f;
        confSmoothed += (target - confSmoothed) * (target > confSmoothed ? 0.35f : 0.06f);
        if (!gate.isOpen() && confSmoothed < 0.01f) confSmoothed = 0.0f;
        meters.confidence.store(confSmoothed);
    }

    heldTime += hopSeconds;
    timeSinceOnset += hopSeconds;
    timeSinceArticulation = onset ? 0.0 : timeSinceArticulation + hopSeconds;
    if (held >= 0 && activeChannel != params.channel) {
        // Channel changed while a note sounds: close it on the old channel.
        stopNotes(offset, sink);
    }

    // Starting a note needs the full confidence. A sounding note keeps tracking with a
    // lower confidence, as long as the pitch stays near the held note. Breathy voices and
    // vibrato lower the confidence, but they do not change the note.
    bool confident = pr.confidence >= confThreshold;
    if (!confident && held >= 0 && pr.frequency > 0.0f && pr.confidence >= std::max(0.35f, confThreshold - 0.2f)) {
        const double mm = 69.0 + 12.0 * std::log2(pr.frequency / 440.0) - (drift + params.tuningCents) / 100.0;
        confident = std::abs(mm - held) < 1.0;
    }
    const bool voiced = gate.isOpen() && pr.frequency > 0.0f && confident;
    prevVoiced = voiced;
    info.voiced = voiced;
    if (!voiced) {
        meters.sungNote.store(-1.0f);
        candidate = -1; candidateCount = 0; changeTime = 0.0;
        historyCount = 0; voicedTime = 0.0;
        if (held >= 0) {
            unvoicedTime += hopSeconds;
            // While the gate is open, a short loss of pitch (consonant, breath, noisy
            // frame) must not end the note. Only a closed gate ends it at the release time.
            const double holdMs = gate.isOpen() ? std::max((double) params.releaseMs, 50.0) : (double) params.releaseMs;
            if (unvoicedTime * 1000.0 >= holdMs || (!gate.isOpen() && gate.level() < gateDb - 20.0f))
                stopNotes(offset, sink);
        }
        medianCount = 0;   // do not mix pitches from before and after a gap
        longCount = 0;
        timeSinceArticulation = 0.0;
        return;
    }
    unvoicedTime = 0.0;

    // Fractional MIDI note, corrected by the learned drift.
    const double raw = 69.0 + 12.0 * std::log2(pr.frequency / 440.0) - (drift + params.tuningCents) / 100.0;
    median[medianPos] = raw;
    medianPos = (medianPos + 1) % 3;
    medianCount = std::min(medianCount + 1, 3);
    double m = raw;
    if (medianCount == 3) {
        const double a = median[0], b = median[1], c = median[2];
        m = std::max(std::min(a, b), std::min(std::max(a, b), c));
    } else if (medianCount == 2) {
        m = 0.5 * (median[0] + median[1]);
    }
    meters.sungNote.store((float) m);
    info.sung = (float) m;
    longHist[longPos] = m;
    longPos = (longPos + 1) & longMask;
    longCount = std::min(longCount + 1, longMask + 1);
    voicedTime += hopSeconds;
    history[historyPos] = m;
    historyPos = (historyPos + 1) & 7;
    historyCount = std::min(historyCount + 1, 8);

    const int c = snap(m);

    if (held < 0) {
        if (c == candidate) ++candidateCount; else { candidate = c; candidateCount = 1; }
        // Attack settle: during the settle time, start early only when the pitch
        // is near a note centre and not sliding. Otherwise wait for the scoop.
        bool sliding = false;
        if (params.attackSettleMs > 0.0f && voicedTime * 1000.0 < params.attackSettleMs) {
            const bool centred = std::abs(m - c) * 100.0 <= params.settleCents;
            bool moving = historyCount < 3;
            if (!moving) {
                // Least-squares slope over the newest points (semitones/second).
                double sx = 0, sy = 0, sxx = 0, sxy = 0, lo = 1e9, hi = -1e9;
                for (int k = 0; k < historyCount; ++k) {
                    const double x = k * hopSeconds;
                    const double y = history[(historyPos - historyCount + k) & 7];
                    sx += x; sy += y; sxx += x * x; sxy += x * y;
                    lo = std::min(lo, y); hi = std::max(hi, y);
                }
                const double den = historyCount * sxx - sx * sx;
                const double slope = den > 0 ? (historyCount * sxy - sx * sy) / den : 0.0;
                // Small early wobble (< 8 cents) is analysis noise, not a scoop.
                moving = std::abs(slope) > params.slideRate && (hi - lo) > 0.08;
            }
            sliding = !centred || moving;
        }
        if (candidateCount >= params.stableHops && !sliding) {
            startNotes(c, velocityFromLevel(), offset, sink);
            timeSinceOnset = 0.0;
            updateBend(raw, offset, sink, true);
        }
        return;
    }

    bool changed = false;
    if (c != held) {
        const bool heldStillAllowed = scaleLock.allows(held) || params.snapStrength < 1.0f;
        const double margin = std::abs(m - held) - std::abs(m - c);
        bool clearlyNew = !heldStillAllowed || margin > 2.0 * params.hysteresisCents / 100.0;
        // Slow drift inside a held note is intonation, not a new note. A real change is a
        // fast pitch move or a new attack. Far deviations always count.
        if (clearlyNew && heldStillAllowed && params.moveSt > 0.0f
            && std::abs(m - held) < params.farSt && timeSinceArticulation * 1000.0 > params.moveWindowMs) {
            const int back = std::min(longCount - 1, (int) std::lround(params.moveWindowMs / 1000.0 / hopSeconds));
            double lo = m, hi = m;
            for (int k = 1; k <= back; ++k) {
                const double v = longHist[(longPos - 1 - k) & longMask];
                lo = std::min(lo, v); hi = std::max(hi, v);
            }
            if (hi - lo < params.moveSt) clearlyNew = false;
        }
        if (clearlyNew) {
            // The new pitch must hold for the change time, and must not be moving fast.
            // A glide between two notes passes other notes. They never hold long enough.
            if (c == candidate) changeTime += hopSeconds; else { candidate = c; changeTime = hopSeconds; }
            if (pitchSpeed() > params.glideSpeed) changeTime = 0.0;
            // A jump of one octave is the most common tracking error. Ask for more proof.
            const int jump = std::abs(c - held);
            const double needMs = params.changeMs * ((jump == 12 || jump == 11 || jump == 13) ? 1.6 : 1.0);
            if (changeTime * 1000.0 >= needMs && heldTime * 1000.0 >= params.minNoteMs) {
                changeNotes(c, velocityFromLevel(), offset, sink);
                changed = true;
            }
        } else {
            candidate = held; changeTime = 0.0;
        }
    } else {
        candidate = held; changeTime = 0.0;
    }

    // Repeated syllables on the same pitch ("da da da") retrigger the note.
    // Only when the pitch is the held note. If the pitch differs, a note change is
    // pending and replaces the held note, so a retrigger of the old note would be wrong.
    if (changed) onsetPending = 0.0;
    if (!changed && onsetPending > 0.0 && c == held && params.retrigger && timeSinceOnset > 0.08
        && heldTime * 1000.0 >= params.minNoteMs) {
        onsetPending = 0.0;
        const int n = held;
        stopNotes(offset, sink);
        startNotes(n, velocityFromLevel(), offset, sink);
        changed = true;
    }
    if (onset || onsetPending > 0.0) timeSinceOnset = 0.0;

    // Drift compensation: slowly learn the singer's tuning offset. Only steady pitch
    // teaches it: glides and scoops do not show the intended note.
    if (params.driftCompensation && !changed && heldTime > 0.08 && pitchSpeed() < params.driftMaxSpeed) {
        const double err = m - std::round(m); // semitones vs. nearest chromatic note
        if (std::abs(err) < 0.35) {
            const double alpha = hopSeconds / std::max(0.5f, params.driftSeconds);
            drift = (float) std::clamp(drift + err * 100.0 * alpha, -100.0, 100.0);
        }
    }

    meters.centsOff.store((float) ((m - held) * 100.0));
    updateBend(raw, offset, sink, changed);
}

// Pitch speed in semitones per second over the last 8 voiced hops.
double VoiceEngine::pitchSpeed() const {
    if (historyCount < 8) return 0.0;
    const double newest = history[(historyPos - 1) & 7];
    const double oldest = history[historyPos & 7];
    return std::abs(newest - oldest) / (7.0 * hopSeconds);
}

void VoiceEngine::updateBend(double sung, int offset, EventSink& sink, bool force) {
    if (!params.bendEnabled || held < 0) return;
    const double target = std::clamp((sung - held) * params.bendAmount,
                                     (double) -params.bendRange, (double) params.bendRange);
    const double a = 1.0 - std::exp(-hopSeconds / std::max(0.001, params.bendSmoothMs / 1000.0));
    bendSmoothed = force ? target : bendSmoothed + a * (target - bendSmoothed);
    const int value = std::clamp((int) std::lround(8192.0 + bendSmoothed / params.bendRange * 8191.0), 0, 16383);
    ++hopsSinceBend;
    if (force || (std::abs(value - lastBendSent) >= 24 && hopsSinceBend >= 2)) {
        MidiEvent e;
        e.type = MidiEvent::PitchBend;
        e.sampleOffset = offset;
        e.channel = activeChannel;
        e.bend = value;
        sink.add(e);
        lastBendSent = value;
        hopsSinceBend = 0;
    }
}

Chord VoiceEngine::outputChordFor(int note) const {
    Chord base = ChordGenerator::build(note, params.chord, scaleLock, params.inversion, params.openVoicing);
    Chord out;
    const int shift = params.octave * 12 + params.transpose;
    for (int i = 0; i < base.count; ++i) out.add(base.notes[(size_t) i] + shift);
    return out;
}

int VoiceEngine::velocityFromLevel() const {
    if (!params.dynamicVelocity) return params.fixedVelocity;
    const float t = std::clamp((gate.level() - gateDb) / (-6.0f - gateDb), 0.0f, 1.0f);
    return std::clamp((int) std::lround(30.0f + t * 97.0f), 1, 127);
}

void VoiceEngine::startNotes(int note, int velocity, int offset, EventSink& sink) {
    activeChannel = params.channel;
    if (params.bendEnabled) {
        // Centre the bend before the new note so it starts in tune.
        MidiEvent b; b.type = MidiEvent::PitchBend; b.sampleOffset = offset; b.channel = activeChannel; b.bend = 8192;
        sink.add(b); lastBendSent = 8192; bendSmoothed = 0.0;
    }
    activeOut = outputChordFor(note);
    for (int i = 0; i < activeOut.count; ++i) {
        MidiEvent e; e.type = MidiEvent::NoteOn; e.sampleOffset = offset; e.channel = activeChannel;
        e.note = activeOut.notes[(size_t) i]; e.velocity = velocity;
        sink.add(e);
    }
    held = note;
    heldTime = 0.0;
    candidate = note; candidateCount = 0; changeTime = 0.0;
    meters.heldNote.store(note);
}

void VoiceEngine::changeNotes(int note, int velocity, int offset, EventSink& sink) {
    if (!params.legato) {
        stopNotes(offset, sink);
        startNotes(note, velocity, offset, sink);
        return;
    }
    // Legato: new notes first, then release old notes that are not shared.
    const Chord old = activeOut;
    const Chord next = outputChordFor(note);
    for (int i = 0; i < next.count; ++i) {
        const int n = next.notes[(size_t) i];
        if (old.contains(n)) continue;
        MidiEvent e; e.type = MidiEvent::NoteOn; e.sampleOffset = offset; e.channel = activeChannel;
        e.note = n; e.velocity = velocity;
        sink.add(e);
    }
    for (int i = 0; i < old.count; ++i) {
        const int n = old.notes[(size_t) i];
        if (next.contains(n)) continue;
        MidiEvent e; e.type = MidiEvent::NoteOff; e.sampleOffset = offset; e.channel = activeChannel; e.note = n;
        sink.add(e);
    }
    activeOut = next;
    held = note;
    heldTime = 0.0;
    candidate = note; candidateCount = 0; changeTime = 0.0;
    meters.heldNote.store(note);
}

void VoiceEngine::stopNotes(int offset, EventSink& sink) {
    for (int i = 0; i < activeOut.count; ++i) {
        MidiEvent e; e.type = MidiEvent::NoteOff; e.sampleOffset = offset; e.channel = activeChannel;
        e.note = activeOut.notes[(size_t) i];
        sink.add(e);
    }
    activeOut = Chord {};
    held = -1;
    candidate = -1; candidateCount = 0; changeTime = 0.0;
    unvoicedTime = 0.0;
    meters.heldNote.store(-1);
}

void VoiceEngine::allNotesOff(int sampleOffset, EventSink& sink) {
    if (held >= 0) stopNotes(sampleOffset, sink);
    medianCount = 0;
}

} // namespace v2m
