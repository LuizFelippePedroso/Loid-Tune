// Filtro biquad simples (formulas do "Audio EQ Cookbook" de R. Bristow-Johnson).
#pragma once
#include "FFT.h"
#include <cmath>

namespace loid {
struct Biquad {
    float b0 = 0, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0;
    float run(float x) {
        const float y = b0 * x + z1;
        z1 = b1 * x - a1 * y + z2;
        z2 = b2 * x - a2 * y;
        return y;
    }
    void clear() { z1 = z2 = 0; }
    void highpass(double f, double sr, double q) {
        const double w = 2 * kPi * f / sr, al = std::sin(w) / (2 * q), c = std::cos(w), a0 = 1 + al;
        b0 = (float)((1 + c) / 2 / a0); b1 = (float)(-(1 + c) / a0); b2 = b0;
        a1 = (float)(-2 * c / a0); a2 = (float)((1 - al) / a0);
    }
    void lowpass(double f, double sr, double q) {
        const double w = 2 * kPi * f / sr, al = std::sin(w) / (2 * q), c = std::cos(w), a0 = 1 + al;
        b0 = (float)((1 - c) / 2 / a0); b1 = (float)((1 - c) / a0); b2 = b0;
        a1 = (float)(-2 * c / a0); a2 = (float)((1 - al) / a0);
    }
};
} // namespace loid
