#pragma once
// Low-latency YIN pitch detector.
// The input is filtered and decimated to about 16 kHz. Analysis uses the
// newest 2 periods of the lowest allowed frequency, so latency follows the
// "Lowest pitch" setting. No allocation after prepare().
#include "Biquad.h"
#include <vector>

namespace v2m {

class PitchDetector {
public:
    struct Result {
        float frequency = 0.0f;  // Hz, 0 = no pitch
        float confidence = 0.0f; // 0..1 (1 - YIN aperiodicity)
    };

    void prepare(double inputSampleRate);
    void reset();
    void setRange(float lowestHz, float highestHz);

    // Push one input sample (at the input sample rate).
    inline void pushInput(float x) {
        float y = hp.process(x);
        y = lp1.process(y);
        y = lp2.process(y);
        if (++decimCounter >= decimation) {
            decimCounter = 0;
            ring[(size_t) writePos] = y;
            writePos = (writePos + 1) & ringMask;
            if (filled < ringSize) ++filled;
        }
    }

    // newestOnly: use at most this many decimated samples (samples since the
    // attack). 0 = use the full frame. A short frame detects high notes sooner.
    Result analyze(int newestOnly = 0);
    int decimationFactor() const { return decimation; }

    // Forget the last pitch (frame returns to full length). Call on silence.
    void forgetPitch() { lastTau = 0.0; badFrames = 0; }

    double analysisRate() const { return fsd; }
    // Length of the analysis frame in seconds (2 periods of the lowest pitch).
    double frameSeconds() const { return (2.0 * tauMax) / fsd; }

private:
    double fs = 48000.0, fsd = 16000.0;
    int decimation = 3, decimCounter = 0;
    Biquad hp, lp1, lp2;

    static constexpr int ringSize = 4096;
    static constexpr int ringMask = ringSize - 1;
    std::vector<float> ring, frame, cmnd;
    int writePos = 0, filled = 0;

    float lowestHz = 80.0f, highestHz = 1500.0f;
    int tauMin = 10, tauMax = 200;
    double lastTau = 0.0; // period of the last confident pitch (0 = none)
    int badFrames = 0;
    static constexpr float yinThreshold = 0.2f;
    static constexpr double overlapRatio = 0.75; // window >= 0.75 x period
};

} // namespace v2m
