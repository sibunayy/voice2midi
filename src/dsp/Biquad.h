#pragma once
// RBJ biquad filter (transposed direct form II).
#include <cmath>

namespace v2m {

struct Biquad {
    double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;
    double z1 = 0, z2 = 0;

    void setLowpass(double fs, double fc, double q) { design(fs, fc, q, true); }
    void setHighpass(double fs, double fc, double q) { design(fs, fc, q, false); }
    void reset() { z1 = z2 = 0; }

    inline float process(float x) {
        const double y = b0 * x + z1;
        z1 = b1 * x - a1 * y + z2;
        z2 = b2 * x - a2 * y;
        return (float) y;
    }

private:
    void design(double fs, double fc, double q, bool lowpass) {
        const double pi = 3.14159265358979323846;
        const double w0 = 2.0 * pi * fc / fs;
        const double c = std::cos(w0), s = std::sin(w0);
        const double alpha = s / (2.0 * q);
        const double a0 = 1.0 + alpha;
        if (lowpass) {
            b0 = (1.0 - c) / 2.0 / a0; b1 = (1.0 - c) / a0; b2 = b0;
        } else {
            b0 = (1.0 + c) / 2.0 / a0; b1 = -(1.0 + c) / a0; b2 = b0;
        }
        a1 = -2.0 * c / a0;
        a2 = (1.0 - alpha) / a0;
    }
};

} // namespace v2m
