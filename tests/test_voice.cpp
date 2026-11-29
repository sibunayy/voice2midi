// Realistic voice tests for the Voice2Midi DSP engine.
// The signal model has vibrato, jitter, shimmer, breath noise, formants,
// portamento between notes, fades through the gate and room noise.
// These tests reproduce real singing problems that clean synthetic tones hide.
#include "../src/dsp/VoiceEngine.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <random>
#include <vector>

using namespace v2m;

static int failures = 0, checks = 0;
static bool verbose = false;
#define CHECK(cond, ...) do { ++checks; if (!(cond)) { ++failures; std::printf("  FAIL %s:%d: ", __FILE__, __LINE__); std::printf(__VA_ARGS__); std::printf("\n"); } } while (0)

constexpr double kFs = 48000.0;
constexpr double kPi = 3.14159265358979323846;

static double midiToHz(double m) { return 440.0 * std::pow(2.0, (m - 69.0) / 12.0); }

struct NoteSeg { double midi; double start; double end; };   // seconds. Gaps between segments are silence.

struct VoiceStyle {
    double vibratoCents = 35.0;    // peak
    double vibratoHz = 5.5;
    double vibratoDelay = 0.25;    // s from note start until vibrato is full
    double jitter = 0.004;         // relative random pitch noise per ms
    double shimmerDb = 0.5;        // random level wobble
    double tremoloDb = 2.0;        // level wobble in step with vibrato
    double breath = 0.05;          // noise relative to voice
    double glideMs = 70.0;         // portamento between notes
    double scoopCents = 0.0;       // start this far flat and glide in
    double attackMs = 25.0, releaseMs = 80.0;
    double amp = 0.25;
    double f1 = 650.0, f2 = 1500.0;
    double roomNoise = 0.0005;     // about -66 dBFS
    double fadeOutStart = -1.0;    // seconds. Decrescendo to silence over fadeOutLen.
    double fadeOutLen = 0.5;
    unsigned seed = 11;
};

// Render a sequence of notes. Notes that touch (end == next start) glide into each other.
static std::vector<float> renderVoice(const std::vector<NoteSeg>& notes, double total, const VoiceStyle& st) {
    std::vector<float> out((size_t) (total * kFs), 0.0f);
    std::mt19937 rng(st.seed);
    std::normal_distribution<double> nd(0.0, 1.0);
    double phase = 0.0, jit = 0.0, shim = 0.0, noiseLp = 0.0, noiseLp2 = 0.0;
    double lastMidi = notes.empty() ? 60.0 : notes[0].midi;
    for (size_t i = 0; i < out.size(); ++i) {
        const double t = (double) i / kFs;
        // Find the active note.
        int idx = -1;
        for (size_t k = 0; k < notes.size(); ++k) if (t >= notes[k].start && t < notes[k].end + st.releaseMs / 1000.0 * 0.0) { idx = (int) k; break; }
        double voice = 0.0;
        if (idx >= 0) {
            const NoteSeg& n = notes[(size_t) idx];
            const double age = t - n.start;
            // Target pitch with portamento from the previous note when notes touch.
            double base = n.midi;
            if (idx > 0 && std::abs(notes[(size_t) idx - 1].end - n.start) < 1e-6) {
                const double g = std::min(1.0, age / (st.glideMs / 1000.0));
                const double s = g * g * (3.0 - 2.0 * g);
                base = notes[(size_t) idx - 1].midi + (n.midi - notes[(size_t) idx - 1].midi) * s;
            } else if (st.scoopCents > 0.0) {
                const double g = std::min(1.0, age / 0.08);
                base = n.midi - st.scoopCents / 100.0 * (1.0 - g * g * (3.0 - 2.0 * g));
            }
            const double vibRamp = std::min(1.0, age / std::max(0.01, st.vibratoDelay));
            const double vibPhase = 2.0 * kPi * st.vibratoHz * t;
            const double vib = st.vibratoCents / 100.0 * vibRamp * std::sin(vibPhase);
            jit = 0.995 * jit + st.jitter * 0.1 * nd(rng);
            double m = base + vib + jit;
            lastMidi = m;
            phase += 2.0 * kPi * midiToHz(m) / kFs;
            const double f0 = midiToHz(m);
            // Harmonic source with formant shaping. Harmonics up to 4 kHz.
            double s = 0.0;
            const int hmax = (int) std::min(40.0, 4000.0 / f0);
            for (int h = 1; h <= hmax; ++h) {
                const double f = h * f0;
                const double src = 1.0 / h;     // glottal tilt
                const double r1 = 1.0 / (1.0 + std::pow((f - st.f1) / 180.0, 2.0));
                const double r2 = 0.6 / (1.0 + std::pow((f - st.f2) / 250.0, 2.0));
                const double w = src * (0.25 + 3.0 * r1 + 2.0 * r2);
                s += w * std::sin(h * phase);
            }
            s *= 0.04;
            // Envelope.
            double env = std::min(1.0, age / (st.attackMs / 1000.0));
            const double toEnd = n.end - t;
            const bool nextTouches = idx + 1 < (int) notes.size() && std::abs(notes[(size_t) idx + 1].start - n.end) < 1e-6;
            if (!nextTouches) env *= std::min(1.0, toEnd / (st.releaseMs / 1000.0));
            shim = 0.999 * shim + 0.02 * nd(rng);
            const double db = st.shimmerDb * shim * 6.0 + st.tremoloDb * vibRamp * std::sin(vibPhase + 0.8);
            env *= std::pow(10.0, db / 20.0);
            if (st.fadeOutStart >= 0.0 && t > st.fadeOutStart)
                env *= std::pow(10.0, -60.0 * std::min(1.0, (t - st.fadeOutStart) / st.fadeOutLen) / 20.0);
            voice = s * env * st.amp / 0.25;
            // Aspiration noise follows the voice level.
            noiseLp = 0.7 * noiseLp + 0.3 * nd(rng);
            noiseLp2 = 0.7 * noiseLp2 + 0.3 * noiseLp;
            voice += st.breath * 0.3 * env * noiseLp2 * (st.amp / 0.25) * 1.5;
        }
        out[i] = (float) (voice + st.roomNoise * nd(rng));
    }
    return out;
}

struct Note { int note; long on; long off; };   // sample positions

struct Run {
    std::vector<Note> notes;
    int bendCount = 0;
    float maxConfWhileGateClosed = 0.0f;
    long samples = 0;
    int confFlips = 0;
};

struct Recorder : EventSink {
    std::vector<MidiEvent> events;
    long blockStart = 0;
    std::vector<long> absTime;
    void add(const MidiEvent& e) override { events.push_back(e); absTime.push_back(blockStart + e.sampleOffset); }
};

static Run runEngine(const EngineParams& p, const std::vector<float>& sig, int block = 128) {
    VoiceEngine eng;
    eng.setParams(p);
    eng.prepare(kFs);
    Recorder rec;
    Run r; r.samples = (long) sig.size();
    float prevConf = 0.0f;
    for (size_t pos = 0; pos < sig.size(); pos += (size_t) block) {
        const int n = (int) std::min((size_t) block, sig.size() - pos);
        rec.blockStart = (long) pos;
        eng.process(sig.data() + pos, n, rec);
        const float conf = eng.meters.confidence.load();
        const float lvl = eng.meters.levelDb.load();
        // Meter check: the confidence meter must be quiet when the level is under the gate.
        if (lvl < -60.0f) { r.maxConfWhileGateClosed = std::max(r.maxConfWhileGateClosed, conf); }
        if (std::abs(conf - prevConf) > 0.5f) ++r.confFlips;
        prevConf = conf;
    }
    // Build notes from events.
    long open[128]; std::memset(open, -1, sizeof(open));
    for (size_t i = 0; i < rec.events.size(); ++i) {
        const MidiEvent& e = rec.events[i];
        if (e.type == MidiEvent::NoteOn) { open[e.note & 127] = rec.absTime[i]; }
        else if (e.type == MidiEvent::NoteOff) {
            if (open[e.note & 127] >= 0) { r.notes.push_back({ e.note, open[e.note & 127], rec.absTime[i] }); open[e.note & 127] = -1; }
        } else ++r.bendCount;
    }
    for (int n = 0; n < 128; ++n) if (open[n] >= 0) r.notes.push_back({ n, open[n], (long) sig.size() });
    std::sort(r.notes.begin(), r.notes.end(), [](const Note& a, const Note& b) { return a.on < b.on; });
    return r;
}

static void dump(const char* name, const Run& r) {
    std::printf("  [%s] %zu notes:", name, r.notes.size());
    for (auto& n : r.notes) std::printf(" %d@%.3f-%.3f", n.note, n.on / kFs, n.off / kFs);
    std::printf("\n");
}

// Count notes shorter than minMs. These are the "extra notes".
static int shortNotes(const Run& r, double minMs) {
    int c = 0;
    for (auto& n : r.notes) if ((n.off - n.on) / kFs * 1000.0 < minMs) ++c;
    return c;
}

// Check the note list against expected notes in order. Returns the number of unexpected notes.
static int extraNotes(const Run& r, const std::vector<int>& expected) {
    return (int) r.notes.size() - (int) expected.size();
}

static bool sequenceMatches(const Run& r, const std::vector<int>& expected) {
    if (r.notes.size() != expected.size()) return false;
    for (size_t i = 0; i < expected.size(); ++i) if (r.notes[i].note != expected[i]) return false;
    return true;
}

// Fraction of [t0, t1] covered by the note `note`.
static double coverage(const Run& r, int note, double t0, double t1) {
    double on = 0.0;
    for (auto& n : r.notes) {
        if (n.note != note) continue;
        const double a = std::max(t0, n.on / kFs), b = std::min(t1, n.off / kFs);
        if (b > a) on += b - a;
    }
    return on / (t1 - t0);
}

// ---------- Scenarios ----------

static void testMelodyWithGlides() {
    std::printf("Melody with portamento between notes (no extra notes)\n");
    // Chromatic scale lock off (worst case: every semitone is a valid passing note).
    const double glides[] = { 40.0, 70.0, 110.0 };
    const double vib[] = { 0.0, 35.0 };
    for (double g : glides) for (double v : vib) {
        VoiceStyle st; st.glideMs = g; st.vibratoCents = v;
        std::vector<NoteSeg> melody = {
            { 57, 0.10, 0.60 }, { 60, 0.60, 1.10 }, { 64, 1.10, 1.60 }, { 67, 1.60, 2.10 },
            { 62, 2.10, 2.60 }, { 69, 2.60, 3.20 } };
        auto sig = renderVoice(melody, 3.6, st);
        EngineParams p; // defaults, chromatic
        Run r = runEngine(p, sig);
        std::vector<int> want = { 57, 60, 64, 67, 62, 69 };
        if (verbose || !sequenceMatches(r, want)) dump("melody", r);
        CHECK(sequenceMatches(r, want), "glide %.0f ms vib %.0f: %zu notes (expected %zu)", g, v, r.notes.size(), want.size());
    }
}

static void testScaleMelodyGlides() {
    std::printf("Major-scale melody with glides and flat/sharp singing\n");
    const double glides[] = { 50.0, 90.0 };
    for (double g : glides) {
        VoiceStyle st; st.glideMs = g; st.vibratoCents = 25.0;
        std::vector<NoteSeg> melody = {
            { 60.0 - 0.25, 0.10, 0.60 }, { 64.0 + 0.30, 0.60, 1.10 }, { 67.0 - 0.20, 1.10, 1.60 },
            { 72.0 + 0.10, 1.60, 2.10 }, { 69.0 - 0.35, 2.10, 2.60 }, { 65.0, 2.60, 3.20 } };
        auto sig = renderVoice(melody, 3.6, st);
        EngineParams p; p.scale = ScaleType::Major; p.key = 0;
        Run r = runEngine(p, sig);
        std::vector<int> want = { 60, 64, 67, 72, 69, 65 };
        if (verbose || !sequenceMatches(r, want)) dump("scale", r);
        CHECK(sequenceMatches(r, want), "glide %.0f ms: %zu notes", g, r.notes.size());
    }
}

static void testSustained() {
    std::printf("Long sustained notes with vibrato, breath and level drift\n");
    for (int note : { 45, 52, 60, 67, 74 }) {
        VoiceStyle st; st.vibratoCents = 40.0; st.shimmerDb = 1.0; st.breath = 0.12;
        std::vector<NoteSeg> melody = { { (double) note, 0.10, 4.10 } };
        auto sig = renderVoice(melody, 4.4, st);
        EngineParams p;
        Run r = runEngine(p, sig);
        const double cov = coverage(r, note, 0.25, 4.0) ;
        if (verbose || r.notes.size() != 1 || cov < 0.99) dump("sustain", r);
        CHECK(r.notes.size() == 1, "note %d: %zu notes for one held note", note, r.notes.size());
        CHECK(cov > 0.99, "note %d: held note covers only %.0f%% of the sustain", note, cov * 100.0);
    }
    // Quiet singing close to the gate.
    for (double amp : { 0.02, 0.01 }) {
        VoiceStyle st; st.amp = amp; st.vibratoCents = 30.0;
        std::vector<NoteSeg> melody = { { 60.0, 0.10, 3.10 } };
        auto sig = renderVoice(melody, 3.4, st);
        EngineParams p;
        Run r = runEngine(p, sig);
        const double cov = coverage(r, 60, 0.3, 3.0);
        if (verbose || r.notes.size() != 1 || cov < 0.97) dump("quiet", r);
        CHECK(r.notes.size() == 1, "quiet amp %.3f: %zu notes", amp, r.notes.size());
        CHECK(cov > 0.97, "quiet amp %.3f: coverage %.0f%%", amp, cov * 100.0);
    }
}

static void testFadeOut() {
    std::printf("Decrescendo into the gate: one note, no stutter\n");
    VoiceStyle st; st.fadeOutStart = 1.0; st.fadeOutLen = 1.2; st.vibratoCents = 30.0;
    std::vector<NoteSeg> melody = { { 62.0, 0.10, 3.0 } };
    auto sig = renderVoice(melody, 3.4, st);
    EngineParams p;
    Run r = runEngine(p, sig);
    if (verbose || r.notes.size() != 1) dump("fade", r);
    CHECK(r.notes.size() == 1, "fade out gave %zu notes", r.notes.size());
}

static void testRepeatedSyllables() {
    std::printf("Repeated syllables on one pitch (da da da)\n");
    VoiceStyle st; st.vibratoCents = 10.0; st.attackMs = 12.0; st.releaseMs = 40.0;
    std::vector<NoteSeg> melody;
    for (int i = 0; i < 4; ++i) melody.push_back({ 60.0, 0.1 + i * 0.3, 0.1 + i * 0.3 + 0.22 });
    auto sig = renderVoice(melody, 1.6, st);
    EngineParams p; // retrigger on
    Run r = runEngine(p, sig);
    if (verbose || r.notes.size() != 4) dump("syll", r);
    CHECK(r.notes.size() == 4, "got %zu notes, expected 4", r.notes.size());
}

static void testQuietNoise() {
    std::printf("Room noise and breath: no notes, confidence meter stays low\n");
    // Pure room noise.
    {
        std::mt19937 rng(3); std::normal_distribution<float> nd(0.0f, 1.0f);
        std::vector<float> sig((size_t) (2.0 * kFs));
        for (auto& s : sig) s = 0.002f * nd(rng);     // about -54 dBFS
        EngineParams p;
        Run r = runEngine(p, sig);
        CHECK(r.notes.empty(), "room noise made %zu notes", r.notes.size());
        std::printf("  room noise: max confidence meter %.2f, flips %d\n", r.maxConfWhileGateClosed, r.confFlips);
        CHECK(r.maxConfWhileGateClosed < 0.05f, "confidence meter shows %.2f under the gate", r.maxConfWhileGateClosed);
        CHECK(r.confFlips == 0, "confidence meter jumped %d times on noise", r.confFlips);
    }
    // Very quiet voice (under the gate): meter must not jump.
    {
        VoiceStyle st; st.amp = 0.0008; st.roomNoise = 0.0003;
        auto sig = renderVoice({ { 60.0, 0.2, 2.0 } }, 2.4, st);
        EngineParams p;
        Run r = runEngine(p, sig);
        std::printf("  quiet voice under gate: notes %zu, max confidence meter %.2f, flips %d\n", r.notes.size(), r.maxConfWhileGateClosed, r.confFlips);
        CHECK(r.notes.empty(), "under-gate voice made %zu notes", r.notes.size());
        CHECK(r.confFlips <= 2, "confidence meter jumped %d times under the gate", r.confFlips);
    }
}

static void testOctaveJumps() {
    std::printf("Octave and fifth leaps (no wrong octave notes)\n");
    VoiceStyle st; st.glideMs = 60.0; st.vibratoCents = 30.0;
    std::vector<NoteSeg> melody = { { 52, 0.1, 0.6 }, { 64, 0.6, 1.1 }, { 55, 1.1, 1.6 }, { 67, 1.6, 2.1 } };
    auto sig = renderVoice(melody, 2.5, st);
    EngineParams p;
    Run r = runEngine(p, sig);
    std::vector<int> want = { 52, 64, 55, 67 };
    if (verbose || !sequenceMatches(r, want)) dump("octave", r);
    CHECK(sequenceMatches(r, want), "leaps gave %zu notes", r.notes.size());
}


// Many random voices and melodies. Each melody is sung with glides between notes.
static void testRandomSweep() {
    std::printf("Random sweep: 60 voices, 6-note melodies, scale lock off and on\n");
    std::mt19937 rng(2024);
    auto uni = [&](double a, double b) { return std::uniform_real_distribution<double>(a, b)(rng); };
    int bad = 0, total = 0, extraSum = 0;
    for (int trial = 0; trial < 60; ++trial) {
        VoiceStyle st;
        st.seed = 100 + trial;
        st.vibratoCents = uni(0, 50);
        st.vibratoHz = uni(4.5, 6.5);
        st.glideMs = uni(30, 120);
        st.breath = uni(0.0, 0.15);
        st.shimmerDb = uni(0.2, 1.2);
        st.tremoloDb = uni(0.0, 2.5);
        st.f1 = uni(350, 900);
        st.f2 = uni(1100, 2400);
        st.scoopCents = trial % 3 == 0 ? uni(0, 60) : 0.0;
        st.amp = uni(0.05, 0.5);
        const bool scaleLock = trial % 2 == 1;
        // Notes of a C major scale between G2 and G4. Random steps and leaps.
        const int degrees[] = { 43, 45, 47, 48, 50, 52, 53, 55, 57, 59, 60, 62, 64, 65, 67 };
        std::vector<int> want; std::vector<NoteSeg> melody;
        int idx = (int) uni(3, 11);
        double t = 0.12;
        for (int k = 0; k < 6; ++k) {
            int step = (int) uni(-5, 6); if (step == 0) step = 2;
            idx = std::clamp(idx + step, 0, 14);
            if (k > 0 && degrees[idx] == want.back()) idx = std::clamp(idx + 2, 0, 14);
            if (k > 0 && degrees[idx] == want.back()) idx -= 4;
            const double len = uni(0.30, 0.70);
            const double detune = scaleLock ? uni(-0.3, 0.3) : 0.0;
            melody.push_back({ degrees[idx] + detune, t, t + len });
            want.push_back(degrees[idx]);
            t += len;                       // notes touch: glide between them
        }
        auto sig = renderVoice(melody, t + 0.4, st);
        EngineParams p; if (scaleLock) { p.scale = ScaleType::Major; p.key = 0; }
        Run r = runEngine(p, sig);
        ++total;
        const bool ok = sequenceMatches(r, want);
        if (!ok) {
            ++bad; extraSum += std::abs((int) r.notes.size() - (int) want.size());
            if (verbose) { std::printf("  trial %d (vib %.0f glide %.0f breath %.2f lock %d) ", trial, st.vibratoCents, st.glideMs, st.breath, scaleLock); dump("sweep", r); }
        }
    }
    std::printf("  %d of %d melodies exact, %d wrong\n", total - bad, total, bad);
    // Limit 4: the defaults are tuned on real singing (bench/run_bench.py). Change Time 15 ms
    // finds real note changes sooner, but very slow synthetic glides can show one passing note.
    CHECK(bad <= 4, "%d of %d random melodies were wrong (limit 4)", bad, total);
}

int main(int argc, char** argv) {
    for (int i = 1; i < argc; ++i) if (!std::strcmp(argv[i], "-v")) verbose = true;
    testMelodyWithGlides();
    testScaleMelodyGlides();
    testSustained();
    testFadeOut();
    testRepeatedSyllables();
    testQuietNoise();
    testOctaveJumps();
    testRandomSweep();
    std::printf("\n%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
