// FFT radix-2 simples (usada pelo envelope das vogais).
#pragma once
#include <cmath>
#include <utility>
#include <vector>

namespace loid {
constexpr double kPi = 3.14159265358979323846;

class FFT {
public:
    void init(int size) {
        n = size; rev.resize(n); cs.resize(n / 2); sn.resize(n / 2);
        int bits = 0; while ((1 << bits) < n) ++bits;
        for (int i = 0; i < n; ++i) { int r = 0; for (int b = 0; b < bits; ++b) if (i >> b & 1) r |= 1 << (bits - 1 - b); rev[i] = r; }
        for (int i = 0; i < n / 2; ++i) { cs[i] = (float)std::cos(2 * kPi * i / n); sn[i] = (float)std::sin(2 * kPi * i / n); }
    }
    void run(float* re, float* im, bool inverse) const {
        for (int i = 0; i < n; ++i) if (i < rev[i]) { std::swap(re[i], re[rev[i]]); std::swap(im[i], im[rev[i]]); }
        for (int len = 2; len <= n; len <<= 1) {
            const int half = len / 2, step = n / len;
            for (int i = 0; i < n; i += len)
                for (int j = 0; j < half; ++j) {
                    const float wr = cs[j * step], wi = inverse ? sn[j * step] : -sn[j * step];
                    const int a = i + j, b = a + half;
                    const float tr = re[b] * wr - im[b] * wi, ti = re[b] * wi + im[b] * wr;
                    re[b] = re[a] - tr; im[b] = im[a] - ti; re[a] += tr; im[a] += ti;
                }
        }
        if (inverse) for (int i = 0; i < n; ++i) { re[i] /= n; im[i] /= n; }
    }
private:
    int n = 0; std::vector<int> rev; std::vector<float> cs, sn;
};
} // namespace loid
