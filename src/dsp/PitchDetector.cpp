#include "PitchDetector.h"
#include <algorithm>
#include <cmath>

namespace v2m {

void PitchDetector::prepare(double inputSampleRate) {
    fs = inputSampleRate > 0 ? inputSampleRate : 48000.0;
    decimation = std::max(1, (int) std::lround(fs / 16000.0));
    fsd = fs / decimation;
    hp.setHighpass(fs, 50.0, 0.707);
    const double lpHz = std::min(3000.0, 0.4 * fsd);
    lp1.setLowpass(fs, lpHz, 0.541);
    lp2.setLowpass(fs, lpHz, 1.307);
    ring.assign((size_t) ringSize, 0.0f);
    frame.assign((size_t) ringSize, 0.0f);
    cmnd.assign((size_t) ringSize / 2 + 2, 1.0f);
    setRange(lowestHz, highestHz);
    reset();
}

void PitchDetector::reset() {
    hp.reset(); lp1.reset(); lp2.reset();
    std::fill(ring.begin(), ring.end(), 0.0f);
    writePos = 0; filled = 0; decimCounter = 0;
    forgetPitch();
}

void PitchDetector::setRange(float lo, float hi) {
    lowestHz = std::clamp(lo, 30.0f, 1000.0f);
    highestHz = std::clamp(hi, lowestHz * 2.0f, 4000.0f);
    tauMax = std::min((int) std::ceil(fsd / lowestHz), ringSize / 2 - 2);
    tauMin = std::max(2, (int) std::floor(fsd / highestHz));
}

PitchDetector::Result PitchDetector::analyze(int newestOnly) {
    Result r;
    int N = 2 * tauMax + 1;
    // Adaptive frame: with a known pitch, test periods up to 2x the last period
    // (one octave down). A short frame follows slides and note changes faster.
    if (lastTau > 0.0) {
        const int lim = std::min(tauMax, (int) std::ceil(2.0 * lastTau));
        const int byPeriod = (int) std::ceil((1.0 + overlapRatio) * lim) + 1;
        const int byTime = (int) std::ceil(2.0 * lastTau + 0.003 * fsd) + 4; // keep the 3 ms rule
        N = std::min(N, std::max(byPeriod, byTime));
    }
    if (newestOnly > 0) N = std::min(N, newestOnly);
    N = std::min(N, filled);
    // Longest period this frame can test: the window must cover overlapRatio x period.
    const int tauLimit = std::min(tauMax, (int) std::floor(N / (1.0 + overlapRatio)));
    if (tauLimit < tauMin + 3) return r;
    const int W = N - tauLimit;
    const bool attack = N < 2 * tauMax + 1;
    const bool shortFrame = newestOnly > 0 || lastTau > 0.0;

    // Copy the newest N samples into a linear frame (oldest first).
    int start = (writePos - N) & ringMask;
    for (int i = 0; i < N; ++i) frame[(size_t) i] = ring[(size_t) ((start + i) & ringMask)];

    // Signal energy check: skip pure silence.
    double energy = 0.0;
    for (int i = 0; i < N; ++i) energy += (double) frame[(size_t) i] * frame[(size_t) i];
    if (energy < 1e-10) return r;

    // YIN difference function + cumulative mean normalisation.
    const float* f = frame.data();
    cmnd[0] = 1.0f;
    double running = 0.0;
    for (int tau = 1; tau <= tauLimit; ++tau) {
        // Full-frame attack analysis: each lag uses every overlapping sample,
        // normalised by the count. Steady state: classic fixed window W.
        const int len = attack ? N - tau : W;
        double d = 0.0;
        const float* a = f;
        const float* b = f + tau;
        for (int j = 0; j < len; ++j) {
            const float diff = a[j] - b[j];
            d += (double) diff * diff;
        }
        if (attack) d *= (double) W / len;
        running += d;
        cmnd[(size_t) tau] = running > 0.0 ? (float) (d * tau / running) : 1.0f;
    }

    // Absolute threshold: first dip under the threshold, then walk to its minimum.
    int tau = -1;
    for (int t = tauMin; t < tauLimit; ++t) {
        if (cmnd[(size_t) t] < yinThreshold) {
            while (t + 1 < tauLimit && cmnd[(size_t) t + 1] < cmnd[(size_t) t]) ++t;
            tau = t;
            break;
        }
    }
    if (tau < 0) {
        // No clear dip (breathy or vibrato voice). Find the deepest dip. Then take the
        // first local minimum that is almost as deep. This avoids octave-down errors,
        // where the dip at 2 periods is slightly deeper than the dip at 1 period.
        float best = 1e9f;
        for (int t = tauMin; t < tauLimit; ++t) best = std::min(best, cmnd[(size_t) t]);
        if (best > 0.55f) {
            // Noise or an unvoiced sound.
            if (shortFrame) { if (++badFrames >= 3) forgetPitch(); }
            return r;
        }
        for (int t = tauMin + 1; t < tauLimit - 1; ++t) {
            if (cmnd[(size_t) t] <= best + 0.10f && cmnd[(size_t) t] <= cmnd[(size_t) t - 1] && cmnd[(size_t) t] < cmnd[(size_t) t + 1]) { tau = t; break; }
        }
        if (tau < 0) return r;
    }

    // Short attack frames read high notes flat. Wait until the frame holds the
    // period plus at least 3 ms (or 0.75 periods for low notes).
    if (shortFrame && tau >= tauLimit - 1) { if (++badFrames >= 3) forgetPitch(); return r; } // minimum may lie past the frame edge
    if (shortFrame && (N - tau) < std::max(overlapRatio * tau, 0.003 * fsd)) return r;

    // Parabolic interpolation for sub-sample period.
    double betterTau = tau;
    if (tau > 1 && tau < tauLimit) {
        const double s0 = cmnd[(size_t) tau - 1], s1 = cmnd[(size_t) tau], s2 = cmnd[(size_t) tau + 1];
        const double den = s0 + s2 - 2.0 * s1;
        if (std::abs(den) > 1e-12) betterTau = tau + 0.5 * (s0 - s2) / den;
    }

    r.frequency = (float) (fsd / betterTau);
    r.confidence = std::clamp(1.0f - cmnd[(size_t) tau], 0.0f, 1.0f);
    if (r.frequency < lowestHz * 0.97f || r.frequency > highestHz * 1.03f) r.confidence = 0.0f;
    if (r.confidence >= 0.7f) { lastTau = betterTau; badFrames = 0; }
    else if (++badFrames >= 3) forgetPitch();
    return r;
}

} // namespace v2m
