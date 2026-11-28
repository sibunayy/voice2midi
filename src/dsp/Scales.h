#pragma once
// Scale tables and scale lock. No JUCE dependency.
#include <cmath>
#include <cstdint>
#include <initializer_list>

namespace v2m {

enum class ScaleType : int {
    Chromatic = 0, Major, NaturalMinor, HarmonicMinor, MelodicMinor,
    Dorian, Phrygian, Lydian, Mixolydian, Locrian,
    MajorPentatonic, MinorPentatonic, Blues, Custom, Count
};

inline const char* const* scaleNames() {
    static const char* const names[] = {
        "Chromatic", "Major", "Natural Minor", "Harmonic Minor", "Melodic Minor",
        "Dorian", "Phrygian", "Lydian", "Mixolydian", "Locrian",
        "Major Pentatonic", "Minor Pentatonic", "Blues", "Custom", nullptr };
    return names;
}

inline const char* const* keyNames() {
    static const char* const names[] = { "C", "C#", "D", "D#", "E", "F",
                                          "F#", "G", "G#", "A", "A#", "B", nullptr };
    return names;
}

// Bit i set = interval i semitones above the key root is in the scale.
inline uint16_t scaleIntervalMask(ScaleType t) {
    auto m = [](std::initializer_list<int> iv) {
        uint16_t r = 0;
        for (int i : iv) r = (uint16_t) (r | (1u << i));
        return r;
    };
    switch (t) {
        case ScaleType::Major:           return m({0, 2, 4, 5, 7, 9, 11});
        case ScaleType::NaturalMinor:    return m({0, 2, 3, 5, 7, 8, 10});
        case ScaleType::HarmonicMinor:   return m({0, 2, 3, 5, 7, 8, 11});
        case ScaleType::MelodicMinor:    return m({0, 2, 3, 5, 7, 9, 11});
        case ScaleType::Dorian:          return m({0, 2, 3, 5, 7, 9, 10});
        case ScaleType::Phrygian:        return m({0, 1, 3, 5, 7, 8, 10});
        case ScaleType::Lydian:          return m({0, 2, 4, 6, 7, 9, 11});
        case ScaleType::Mixolydian:      return m({0, 2, 4, 5, 7, 9, 10});
        case ScaleType::Locrian:         return m({0, 1, 3, 5, 6, 8, 10});
        case ScaleType::MajorPentatonic: return m({0, 2, 4, 7, 9});
        case ScaleType::MinorPentatonic: return m({0, 3, 5, 7, 10});
        case ScaleType::Blues:           return m({0, 3, 5, 6, 7, 10});
        case ScaleType::Chromatic:
        case ScaleType::Custom:
        case ScaleType::Count:           return 0x0FFF;
    }
    return 0x0FFF;
}

inline int pitchClass(int note) { return ((note % 12) + 12) % 12; }

struct ScaleLock {
    // Bit i set = absolute pitch class i (0 = C) is allowed.
    uint16_t pcMask = 0x0FFF;

    // customMask uses absolute pitch classes (bit 0 = C). The key is ignored for Custom.
    void set(int key, ScaleType type, uint16_t customMask) {
        uint16_t rel = (type == ScaleType::Custom) ? customMask : scaleIntervalMask(type);
        if (type == ScaleType::Custom) {
            pcMask = (uint16_t) (rel & 0x0FFF);
        } else {
            const int k = pitchClass(key);
            pcMask = (uint16_t) (((rel << k) | (rel >> (12 - k))) & 0x0FFF);
        }
        if (pcMask == 0) pcMask = 0x0FFF; // an empty scale means "all notes"
    }

    bool allows(int note) const { return ((pcMask >> pitchClass(note)) & 1u) != 0; }
    bool isChromatic() const { return pcMask == 0x0FFF; }

    // Nearest allowed note to a fractional MIDI note number.
    int nearestAllowed(double m) const {
        const int lo = (int) std::floor(m) - 7, hi = (int) std::ceil(m) + 7;
        int best = (int) std::lround(m);
        double bestDist = 1e9;
        for (int n = lo; n <= hi; ++n) {
            if (!allows(n)) continue;
            const double d = std::abs(m - n);
            if (d < bestDist) { bestDist = d; best = n; }
        }
        return best;
    }
};

} // namespace v2m
