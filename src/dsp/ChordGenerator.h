#pragma once
// Builds scale-aware chords on top of the tracked root note.
#include "Scales.h"
#include <algorithm>
#include <array>

namespace v2m {

enum class ChordMode : int { Off = 0, Power, Triad, Seventh, Octave, Sus2, Sus4, Count };

inline const char* const* chordModeNames() {
    static const char* const names[] = { "Off (single note)", "Power (1-5)", "Triad", "Seventh",
                                          "Octave", "Sus2", "Sus4", nullptr };
    return names;
}

struct Chord {
    std::array<int, 4> notes {};
    int count = 0;
    void add(int n) { if (count < 4 && n >= 0 && n <= 127) notes[(size_t) count++] = n; }
    bool contains(int n) const {
        for (int i = 0; i < count; ++i) if (notes[(size_t) i] == n) return true;
        return false;
    }
};

class ChordGenerator {
public:
    // inversion: 0..3. openVoicing: second chord tone moves up one octave.
    static Chord build(int root, ChordMode mode, const ScaleLock& scale, int inversion, bool openVoicing) {
        int tones[4] = { root, 0, 0, 0 };
        int n = 1;
        const bool diatonic = !scale.isChromatic() && scale.allows(root);
        auto deg = [&](int steps, int fallbackSemis) {
            return diatonic ? scaleStep(root, steps, scale) : root + fallbackSemis;
        };
        switch (mode) {
            case ChordMode::Off:     break;
            case ChordMode::Power:   tones[n++] = root + 7; break;
            case ChordMode::Octave:  tones[n++] = root + 12; break;
            case ChordMode::Triad:   tones[n++] = deg(2, 4); tones[n++] = deg(4, 7); break;
            case ChordMode::Seventh: tones[n++] = deg(2, 4); tones[n++] = deg(4, 7); tones[n++] = deg(6, 10); break;
            case ChordMode::Sus2:    tones[n++] = deg(1, 2); tones[n++] = deg(4, 7); break;
            case ChordMode::Sus4:    tones[n++] = deg(3, 5); tones[n++] = deg(4, 7); break;
            case ChordMode::Count:   break;
        }
        if (n > 1) {
            if (openVoicing && n >= 3) tones[1] += 12;
            std::sort(tones, tones + n);
            const int inv = std::clamp(inversion, 0, n - 1);
            for (int i = 0; i < inv; ++i) tones[i] += 12;
            std::sort(tones, tones + n);
        }
        Chord c;
        for (int i = 0; i < n; ++i) c.add(tones[i]);
        return c;
    }

    // The note `steps` scale degrees above `root`.
    static int scaleStep(int root, int steps, const ScaleLock& scale) {
        int note = root;
        for (int s = 0; s < steps; ++s) {
            do { ++note; } while (!scale.allows(note) && note < root + 24);
        }
        return note;
    }
};

} // namespace v2m
