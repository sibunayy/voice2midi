// Unit tests for the Voice2Midi DSP engine. Synthetic voice-like signals.
#include "../src/dsp/VoiceEngine.h"
#include <cmath>
#include <cstdio>
#include <functional>
#include <random>
#include <vector>

using namespace v2m;

static int failures = 0, checks = 0;
#define CHECK(cond, ...) do { ++checks; if (!(cond)) { ++failures; std::printf("  FAIL %s:%d: ", __FILE__, __LINE__); std::printf(__VA_ARGS__); std::printf("\n"); } } while (0)

struct Recorder : EventSink {
    std::vector<MidiEvent> events;
    long blockStart = 0;
    std::vector<long> absTime;
    void add(const MidiEvent& e) override { events.push_back(e); absTime.push_back(blockStart + e.sampleOffset); }
    std::vector<size_t> ons() const { std::vector<size_t> r; for (size_t i = 0; i < events.size(); ++i) if (events[i].type == MidiEvent::NoteOn) r.push_back(i); return r; }
    int countType(MidiEvent::Type t) const { int n = 0; for (auto& e : events) if (e.type == t) ++n; return n; }
};

constexpr double kFs = 48000.0;
constexpr double kPi = 3.14159265358979323846;

static double midiToHz(double m) { return 440.0 * std::pow(2.0, (m - 69.0) / 12.0); }

// pitchAt(t) returns fractional MIDI note or <0 for silence.
static std::vector<float> synth(double seconds, const std::function<double(double)>& pitchAt, float amp = 0.3f, float noise = 0.0f) {
    std::vector<float> out((size_t) (seconds * kFs));
    std::mt19937 rng(7);
    std::normal_distribution<float> nd(0.0f, 1.0f);
    double phase = 0.0;
    for (size_t i = 0; i < out.size(); ++i) {
        const double t = i / kFs;
        const double m = pitchAt(t);
        float s = 0.0f;
        if (m >= 0) {
            phase += 2.0 * kPi * midiToHz(m) / kFs;
            // Voice-like spectrum: 6 harmonics with falling level.
            for (int h = 1; h <= 6; ++h) s += (float) (std::sin(h * phase) / (h * 1.2));
            s *= amp * 0.6f;
        }
        out[i] = s + noise * nd(rng);
    }
    return out;
}

static Recorder run(VoiceEngine& eng, const std::vector<float>& sig, int block = 128) {
    Recorder rec;
    for (size_t pos = 0; pos < sig.size(); pos += (size_t) block) {
        const int n = (int) std::min((size_t) block, sig.size() - pos);
        rec.blockStart = (long) pos;
        eng.process(sig.data() + pos, n, rec);
    }
    return rec;
}

static VoiceEngine* makeEngine(const EngineParams& p) {
    auto* e = new VoiceEngine();
    e->setParams(p);
    e->prepare(kFs);
    return e;
}

static void testAccuracyRange() {
    std::printf("Accuracy E2..C6 (harmonic tone)\n");
    for (int note = 40; note <= 84; note += 1) {
        EngineParams p; p.lowestHz = 75.0f;
        VoiceEngine* e = makeEngine(p);
        auto sig = synth(0.4, [&](double t) { return t < 0.05 ? -1.0 : (double) note; });
        Recorder r = run(*e, sig);
        auto ons = r.ons();
        CHECK(ons.size() == 1, "note %d: expected 1 note-on, got %zu", note, ons.size());
        if (!ons.empty()) CHECK(r.events[ons[0]].note == note, "note %d: got %d", note, r.events[ons[0]].note);
        const float cents = (e->meters.sungNote.load() - note) * 100.0f;
        CHECK(std::abs(cents) < 5.0f, "note %d: pitch error %.2f cents", note, cents);
        delete e;
    }
}

static void testLatency() {
    // A pitch tracker must see about 1.75 periods of a new note. The target per
    // note is 1.75 periods + 6 ms (gate hop, confirmation hop, block alignment).
    std::printf("Latency from tone start to note-on (lowest pitch does not change attack latency)\n");
    double sum = 0; int n = 0;
    for (int note = 40; note <= 84; note += 2) {
        double worst = 0;
        for (int phaseCase = 0; phaseCase < 4; ++phaseCase) {
            // Fastest settings: no attack settle, minimum start stability.
            EngineParams p; p.lowestHz = 75.0f; p.attackSettleMs = 0.0f; p.stableHops = 2;
            VoiceEngine* e = makeEngine(p);
            const double start = 0.1 + phaseCase * 0.00037; // vary hop alignment
            auto sig = synth(0.3, [&](double t) { return t < start ? -1.0 : (double) note; });
            Recorder r = run(*e, sig);
            auto ons = r.ons();
            CHECK(!ons.empty(), "note %d: no note-on", note);
            if (!ons.empty()) {
                const double ms = (r.absTime[ons[0]] - start * kFs) / kFs * 1000.0;
                worst = std::max(worst, ms); sum += ms; ++n;
            }
            delete e;
        }
        const double periodMs = 1000.0 / midiToHz(note);
        const double target = std::max(1.75 * periodMs + 6.0, 8.5);
        if (note % 12 == 0 || note == 40 || note == 45 || note == 57) std::printf("  note %d (%.0f Hz): worst %.1f ms (target <= %.1f)\n", note, midiToHz(note), worst, target);
        CHECK(worst <= target, "note %d: worst latency %.1f ms > %.1f ms", note, worst, target);
    }
    std::printf("  mean over E2..C6: %.1f ms\n", sum / n);

    // Attack settle must not slow down steady (unscooped) attacks much.
    for (int note : { 48, 60, 72 }) {
        EngineParams p; p.attackSettleMs = 40.0f;
        VoiceEngine* e = makeEngine(p);
        auto sig = synth(0.3, [&](double t) { return t < 0.1 ? -1.0 : (double) note; });
        Recorder r = run(*e, sig);
        auto ons = r.ons();
        const double ms = ons.empty() ? 999.0 : (r.absTime[ons[0]] - 0.1 * kFs) / kFs * 1000.0;
        const double target = std::max(1.75 * 1000.0 / midiToHz(note) + 6.0, 8.5) + 3.0;
        std::printf("  settle 40 ms, steady note %d: %.1f ms\n", note, ms);
        CHECK(ms <= target, "settle on, steady note %d: %.1f ms > %.1f", note, ms, target);
        delete e;
    }
}

static void testFlatSharpSnap() {
    std::printf("Flat/sharp singing snaps to intended note\n");
    const double detunes[] = { -0.40, -0.25, 0.25, 0.40 };
    for (double d : detunes) {
        EngineParams p; p.scale = ScaleType::Major; p.key = 0; // C major
        VoiceEngine* e = makeEngine(p);
        auto sig = synth(0.4, [&](double t) { return t < 0.05 ? -1.0 : 64.0 + d; }); // E4 detuned
        Recorder r = run(*e, sig);
        auto ons = r.ons();
        CHECK(ons.size() == 1 && r.events[ons[0]].note == 64, "detune %.2f: got %zu notes, first %d", d, ons.size(), ons.empty() ? -1 : r.events[ons[0]].note);
        delete e;
    }
    // Chromatic 40 cents flat still lands on the intended note.
    EngineParams p;
    VoiceEngine* e = makeEngine(p);
    auto sig = synth(0.4, [&](double t) { return t < 0.05 ? -1.0 : 61.0 - 0.40; });
    Recorder r = run(*e, sig);
    auto ons = r.ons();
    CHECK(ons.size() == 1 && r.events[ons[0]].note == 61, "chromatic -40c: first %d", ons.empty() ? -1 : r.events[ons[0]].note);
    delete e;
}

static void testVibrato() {
    std::printf("Vibrato +-50 cents at 5.5 Hz: no retriggers\n");
    EngineParams p; p.scale = ScaleType::Major;
    VoiceEngine* e = makeEngine(p);
    auto sig = synth(2.0, [&](double t) { return t < 0.05 ? -1.0 : 67.0 + 0.5 * std::sin(2 * kPi * 5.5 * t); });
    Recorder r = run(*e, sig);
    CHECK(r.ons().size() == 1, "vibrato: %zu note-ons", r.ons().size());
    delete e;
    // Chromatic with vibrato +-45 cents: hysteresis holds.
    EngineParams p2;
    e = makeEngine(p2);
    sig = synth(2.0, [&](double t) { return t < 0.05 ? -1.0 : 67.0 + 0.45 * std::sin(2 * kPi * 5.5 * t); });
    r = run(*e, sig);
    CHECK(r.ons().size() == 1, "chromatic vibrato: %zu note-ons", r.ons().size());
    delete e;
}

static void testDrift() {
    std::printf("Slow drift down 70 cents over 10 s\n");
    // Singer starts on A4 and drifts flat. Melody steps every 0.5 s around A minor.
    const int melody[] = { 69, 71, 72, 74, 72, 71, 69, 67 };
    auto pitch = [&](double t) {
        const double local = std::fmod(t, 0.5);
        if (local < 0.04) return -1.0; // short gap between notes
        const int idx = (int) (t / 0.5) % 8;
        return melody[idx] - 0.70 * (t / 10.0);
    };
    for (int comp = 0; comp <= 1; ++comp) {
        EngineParams p; p.driftCompensation = comp == 1; p.driftSeconds = 3.0f;
        VoiceEngine* e = makeEngine(p);
        auto sig = synth(10.0, pitch);
        Recorder r = run(*e, sig);
        int wrong = 0, total = 0;
        for (size_t i : r.ons()) {
            const double t = r.absTime[i] / kFs;
            const int expect = melody[(int) (t / 0.5) % 8];
            ++total; if (r.events[i].note != expect) ++wrong;
        }
        std::printf("  drift compensation %s: %d/%d wrong, learned drift %.1f cents\n", comp ? "on " : "off", wrong, total, e->driftCents());
        if (comp) CHECK(wrong == 0 && total >= 18, "drift comp: %d wrong of %d", wrong, total);
        else CHECK(wrong > 0, "expected errors without compensation");
        delete e;
    }
}

static void testScaleLockAndChords() {
    std::printf("Scale lock maps off-scale input to scale notes; chords stay in key\n");
    EngineParams p; p.scale = ScaleType::Major; p.key = 2; // D major
    ScaleLock lock; lock.set(2, ScaleType::Major, 0);
    for (double m = 50.0; m < 80.0; m += 0.1) {
        const int n = lock.nearestAllowed(m);
        CHECK(lock.allows(n), "nearestAllowed(%.1f)=%d not in scale", m, n);
        CHECK(std::abs(n - m) <= 1.0, "nearestAllowed(%.1f)=%d too far", m, n);
    }
    // C natural sung (off-scale in D major) maps to C# or D.
    VoiceEngine* e = makeEngine(p);
    auto sig = synth(0.3, [&](double t) { return t < 0.05 ? -1.0 : 60.0 + 0.2; });
    Recorder r = run(*e, sig);
    auto ons = r.ons();
    CHECK(!ons.empty() && lock.allows(r.events[ons[0]].note), "off-scale note not locked");
    delete e;

    const ChordMode modes[] = { ChordMode::Triad, ChordMode::Seventh, ChordMode::Sus2, ChordMode::Sus4 };
    for (ChordMode cm : modes)
        for (int root = 50; root < 75; ++root) {
            if (!lock.allows(root)) continue;
            Chord c = ChordGenerator::build(root, cm, lock, 0, false);
            CHECK(c.count >= 3, "chord count %d", c.count);
            for (int i = 0; i < c.count; ++i) CHECK(lock.allows(c.notes[(size_t) i]), "chord tone %d out of key", c.notes[(size_t) i]);
        }
    // D major triad on D = D F# A
    Chord c = ChordGenerator::build(62, ChordMode::Triad, lock, 0, false);
    CHECK(c.count == 3 && c.notes[0] == 62 && c.notes[1] == 66 && c.notes[2] == 69, "D triad wrong");
    // E minor triad on E = E G B
    c = ChordGenerator::build(64, ChordMode::Triad, lock, 0, false);
    CHECK(c.count == 3 && c.notes[1] == 67 && c.notes[2] == 71, "Em triad wrong");
    // First inversion of D: F# A D
    c = ChordGenerator::build(62, ChordMode::Triad, lock, 1, false);
    CHECK(c.notes[0] == 66 && c.notes[2] == 74, "inversion wrong");

    // Engine chord output: note-on count 3 and matching note-offs.
    EngineParams pc = p; pc.chord = ChordMode::Triad;
    e = makeEngine(pc);
    sig = synth(0.5, [&](double t) { return (t < 0.05 || t > 0.35) ? -1.0 : 62.0; });
    r = run(*e, sig);
    CHECK(r.countType(MidiEvent::NoteOn) == 3 && r.countType(MidiEvent::NoteOff) == 3, "chord on/off %d/%d", r.countType(MidiEvent::NoteOn), r.countType(MidiEvent::NoteOff));
    delete e;
}

static void testSilenceAndNoise() {
    std::printf("Silence and noise give no MIDI\n");
    EngineParams p;
    VoiceEngine* e = makeEngine(p);
    std::vector<float> silence((size_t) kFs, 0.0f);
    Recorder r = run(*e, silence);
    CHECK(r.events.empty(), "silence produced %zu events", r.events.size());
    delete e;
    e = makeEngine(p);
    auto noise = synth(2.0, [](double) { return -1.0; }, 0.0f, 0.05f);
    r = run(*e, noise);
    CHECK(r.ons().empty(), "noise produced %zu note-ons", r.ons().size());
    delete e;
    // Quiet background noise under a note: still one clean note.
    e = makeEngine(p);
    auto noisy = synth(1.0, [](double t) { return t < 0.1 ? -1.0 : 57.0; }, 0.3f, 0.002f);
    r = run(*e, noisy);
    CHECK(r.ons().size() == 1, "noisy note: %zu note-ons", r.ons().size());
    delete e;
}

static void testNoteOffsBalanced() {
    std::printf("Every note-on gets a note-off; melody with retrigger\n");
    EngineParams p; p.legato = false;
    VoiceEngine* e = makeEngine(p);
    // "da da da" on the same pitch: level dips with short gaps.
    std::vector<float> sig = synth(1.2, [](double t) {
        const double local = std::fmod(t, 0.3);
        return local < 0.06 ? -1.0 : 60.0;
    });
    Recorder r = run(*e, sig);
    Recorder tail; e->allNotesOff(0, tail);
    const int ons = r.countType(MidiEvent::NoteOn);
    const int offs = r.countType(MidiEvent::NoteOff) + tail.countType(MidiEvent::NoteOff);
    CHECK(ons == 4, "repeated syllables: %d note-ons (want 4)", ons);
    CHECK(ons == offs, "unbalanced %d on / %d off", ons, offs);
    delete e;

    // Legato: overlapping notes, still balanced.
    p.legato = true;
    e = makeEngine(p);
    sig = synth(1.0, [](double t) { return t < 0.05 ? -1.0 : (t < 0.4 ? 60.0 : (t < 0.7 ? 64.0 : 67.0)); });
    r = run(*e, sig);
    tail = Recorder(); e->allNotesOff(0, tail);
    CHECK(r.countType(MidiEvent::NoteOn) == 3, "legato: %d note-ons", r.countType(MidiEvent::NoteOn));
    CHECK(r.countType(MidiEvent::NoteOn) == r.countType(MidiEvent::NoteOff) + tail.countType(MidiEvent::NoteOff), "legato unbalanced");
    delete e;
}

static void testPitchBend() {
    std::printf("Pitch bend follows sung pitch\n");
    EngineParams p; p.bendEnabled = true; p.bendRange = 2.0f; p.bendSmoothMs = 5.0f; p.hysteresisCents = 45.0f;
    VoiceEngine* e = makeEngine(p);
    auto sig = synth(0.6, [](double t) { return t < 0.05 ? -1.0 : 60.0 + 0.3; });
    Recorder r = run(*e, sig);
    int last = 8192;
    for (auto& ev : r.events) if (ev.type == MidiEvent::PitchBend) last = ev.bend;
    const double semis = (last - 8192) / 8191.0 * 2.0;
    CHECK(std::abs(semis - 0.3) < 0.05, "bend %.3f semitones (want 0.30)", semis);
    delete e;
}

static void testSampleRates() {
    std::printf("Other sample rates (44.1k, 96k)\n");
    const double rates[] = { 44100.0, 96000.0 };
    for (double fs : rates) {
        EngineParams p;
        VoiceEngine e; e.setParams(p); e.prepare(fs);
        std::vector<float> sig((size_t) (0.4 * fs));
        double ph = 0;
        for (size_t i = 0; i < sig.size(); ++i) {
            if (i > fs * 0.05) { ph += 2 * kPi * midiToHz(57) / fs; for (int h = 1; h <= 5; ++h) sig[i] += 0.2f * (float) std::sin(h * ph) / h; }
        }
        Recorder r;
        for (size_t pos = 0; pos < sig.size(); pos += 256) { r.blockStart = (long) pos; e.process(sig.data() + pos, (int) std::min<size_t>(256, sig.size() - pos), r); }
        auto ons = r.ons();
        CHECK(ons.size() == 1 && r.events[ons[0]].note == 57, "fs %.0f: wrong", fs);
    }
}


// Voice-like melody: soft attack, scoop, vibrato, jitter, breath noise, weak fundamental.
static std::vector<float> voiceMelody(const std::vector<int>& notes, double noteSec, double gapSec, unsigned seed) {
    std::vector<float> out((size_t) ((noteSec + gapSec) * notes.size() * kFs + 0.1 * kFs), 0.0f);
    std::mt19937 rng(seed);
    std::normal_distribution<float> nd(0.0f, 1.0f);
    std::uniform_real_distribution<double> ud(-1.0, 1.0);
    const double harm[] = { 0.5, 1.0, 0.8, 0.35, 0.25, 0.15, 0.1, 0.05 }; // 2nd harmonic strongest
    double phase = 0.0, jitter = 0.0;
    size_t pos = (size_t) (0.05 * kFs);
    for (int note : notes) {
        const double scoop = -0.6 + 0.2 * ud(rng);      // start 40..80 cents flat
        const double detune = 0.25 * ud(rng);           // sung up to 25 cents off
        const size_t len = (size_t) (noteSec * kFs);
        for (size_t i = 0; i < len && pos + i < out.size(); ++i) {
            const double t = i / kFs;
            jitter = 0.995 * jitter + 0.0005 * nd(rng);
            double m = note + detune + jitter;
            if (t < 0.06) m += scoop * (1.0 - t / 0.06);
            if (t > 0.25) m += 0.35 * std::sin(2 * kPi * 5.5 * t);
            phase += 2 * kPi * midiToHz(m) / kFs;
            double s = 0;
            for (int h = 0; h < 8; ++h) s += harm[h] * std::sin((h + 1) * phase);
            const double env = std::min(1.0, t / 0.015) * std::min(1.0, (noteSec - t) / 0.02);
            out[pos + i] = (float) (0.12 * env * s) + 0.002f * nd(rng);
        }
        pos += len;
        for (size_t i = 0; i < (size_t) (gapSec * kFs) && pos + i < out.size(); ++i) out[pos + i] = 0.002f * nd(rng);
        pos += (size_t) (gapSec * kFs);
    }
    return out;
}

struct MelodyScore { int wrongFirst = 0, extra = 0, missing = 0; double latency = 0; int n = 0; };

static MelodyScore scoreMelody(const Recorder& r, const std::vector<int>& melody, double noteSec, double gapSec) {
    MelodyScore sc;
    auto ons = r.ons();
    for (size_t k = 0; k < melody.size(); ++k) {
        const double t0 = 0.05 + k * (noteSec + gapSec), t1 = t0 + noteSec + gapSec * 0.5;
        int count = 0;
        for (size_t i : ons) {
            const double t = r.absTime[i] / kFs;
            if (t < t0 || t >= t1) continue;
            if (count == 0) {
                if (r.events[i].note != melody[k]) ++sc.wrongFirst;
                sc.latency += (t - t0) * 1000.0; ++sc.n;
            }
            ++count;
        }
        if (count == 0) ++sc.missing;
        if (count > 1) sc.extra += count - 1;
    }
    return sc;
}

static void testVoiceMelody() {
    std::printf("Voice-like melody (scoop 40-80 cents, detune +-25, vibrato, weak fundamental, breath noise)\n");
    const std::vector<int> melody = { 48, 52, 55, 57, 60, 62, 64, 67, 69, 72, 69, 65, 62, 59, 55, 50 };
    const double noteSec = 0.45, gapSec = 0.08;
    for (float settle : { 0.0f, 20.0f, 40.0f, 60.0f }) {
        MelodyScore total;
        for (unsigned seed = 1; seed <= 8; ++seed) {
            EngineParams p; p.scale = ScaleType::Major; p.lowestHz = 80.0f; p.attackSettleMs = settle;
            VoiceEngine* e = makeEngine(p);
            auto sig = voiceMelody(melody, noteSec, gapSec, seed);
            Recorder r = run(*e, sig);
            MelodyScore sc = scoreMelody(r, melody, noteSec, gapSec);
            total.wrongFirst += sc.wrongFirst; total.extra += sc.extra; total.missing += sc.missing;
            total.latency += sc.latency; total.n += sc.n;
            delete e;
        }
        std::printf("  attack settle %2.0f ms: 128 notes: %d wrong first note, %d extra, %d missing, mean latency %.1f ms\n",
                    settle, total.wrongFirst, total.extra, total.missing, total.latency / std::max(1, total.n));
        CHECK(total.missing == 0, "settle %.0f: %d missing notes", settle, total.missing);
        // Every wrong first note must be corrected (shows as one extra note), never more.
        CHECK(total.extra <= total.wrongFirst, "settle %.0f: %d extra > %d wrong", settle, total.extra, total.wrongFirst);
        if (settle >= 60.0f) CHECK(total.wrongFirst <= 4, "settle %.0f: %d wrong first notes", settle, total.wrongFirst);
    }
}

int main() {
    testAccuracyRange();
    testLatency();
    testFlatSharpSnap();
    testVibrato();
    testDrift();
    testScaleLockAndChords();
    testSilenceAndNoise();
    testNoteOffsBalanced();
    testPitchBend();
    testSampleRates();
    testVoiceMelody();
    std::printf("\n%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
