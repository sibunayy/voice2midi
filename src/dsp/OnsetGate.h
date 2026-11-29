#pragma once
// Level gate and attack (onset) detection, evaluated once per hop.
#include <algorithm>
#include <array>
#include <cmath>

namespace v2m {

class OnsetGate {
public:
    void reset() { levels.fill(-120.0f); pos = 0; levelDb = -120.0f; open = false; armed = true; }

    // peak: peak envelope (linear), opens and closes the gate against gateDb.
    // power: short-term signal power (linear). Attacks are found on the power, because
    // the peak of a voiced sound changes with the phase of its harmonics.
    // Returns true when an attack (fast level rise) occurs on this hop.
    bool update(float peak, float power, float gateDb, float onsetDb) {
        levelDb = 20.0f * std::log10(std::max(peak, 1e-6f));
        open = open ? (levelDb > gateDb - 4.0f) : (levelDb > gateDb);
        const float powerDb = 10.0f * std::log10(std::max(power, 1e-12f));

        // Compare with the quietest level 4..12 hops ago.
        float minPast = 1e9f;
        for (int k = 4; k <= 12; ++k) minPast = std::min(minPast, levels[(size_t) ((pos - k) & mask)]);
        levels[(size_t) pos] = powerDb;
        pos = (pos + 1) & mask;
        // Fire once per attack. Re-arm when the rise falls back under half the threshold.
        const float rise = powerDb - minPast;
        if (armed && open && rise > onsetDb) { armed = false; return true; }
        if (!armed && rise < 0.5f * onsetDb) armed = true;
        return false;
    }

    bool isOpen() const { return open; }
    float level() const { return levelDb; }

private:
    static constexpr int size = 16, mask = size - 1;
    std::array<float, size> levels {};
    int pos = 0;
    float levelDb = -120.0f;
    bool open = false;
    bool armed = true;
};

} // namespace v2m
