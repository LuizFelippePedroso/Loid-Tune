// FFT de sinal real (radix-2), usada pela analise (envelope e aperiodicidade) e pela sintese.
// forward: n amostras -> n/2+1 bins. inverse: n/2+1 bins -> n amostras (ja dividido por n).
// Nada e alocado depois do init().
#pragma once
#include <cmath>
#include <utility>
#include <vector>

namespace loid {
constexpr double kPi = 3.14159265358979323846;

class RealFFT {
public:
    void init(int size) {
        n = size; m = n / 2;
        rev.assign(m, 0);
        int bits = 0; while ((1 << bits) < m) ++bits;
        for (int i = 0; i < m; ++i) { int r = 0; for (int b = 0; b < bits; ++b) if (i >> b & 1) r |= 1 << (bits - 1 - b); rev[i] = r; }
        twr.clear(); twi.clear();                       // fatores de cada estagio, em sequencia
        for (int len = 2; len <= m; len <<= 1)
            for (int j = 0; j < len / 2; ++j) { const double a = -2 * kPi * j / len; twr.push_back((float)std::cos(a)); twi.push_back((float)std::sin(a)); }
        cs.resize(m + 1); sn.resize(m + 1);
        for (int k = 0; k <= m; ++k) { cs[k] = (float)std::cos(-2 * kPi * k / n); sn[k] = (float)std::sin(-2 * kPi * k / n); }
        zr.assign(m, 0); zi.assign(m, 0);
    }
    int size() const { return n; }

    void forward(const float* x, float* re, float* im) {
        for (int k = 0; k < m; ++k) { zr[rev[k]] = x[2 * k]; zi[rev[k]] = x[2 * k + 1]; }
        butterflies(1.0f);
        for (int k = 0; k <= m; ++k) {
            const int a = k == m ? 0 : k, b = k == 0 ? 0 : m - k;
            const float er = 0.5f * (zr[a] + zr[b]), ei = 0.5f * (zi[a] - zi[b]);
            const float orr = 0.5f * (zi[a] + zi[b]), oi = -0.5f * (zr[a] - zr[b]);
            re[k] = er + cs[k] * orr - sn[k] * oi;
            im[k] = ei + cs[k] * oi + sn[k] * orr;
        }
    }

    void inverse(const float* re, const float* im, float* x) {
        for (int k = 0; k < m; ++k) {
            const float p = re[k], q = k == 0 ? 0.0f : im[k], r = re[m - k], s = k == 0 ? 0.0f : im[m - k];
            const float er = 0.5f * (p + r), ei = 0.5f * (q - s), dr = 0.5f * (p - r), di = 0.5f * (q + s);
            const float orr = dr * cs[k] + di * sn[k], oi = di * cs[k] - dr * sn[k];
            zr[rev[k]] = er - oi; zi[rev[k]] = ei + orr;
        }
        butterflies(-1.0f);
        const float g = 1.0f / m;
        for (int k = 0; k < m; ++k) { x[2 * k] = zr[k] * g; x[2 * k + 1] = zi[k] * g; }
    }

private:
    void butterflies(float sign) {
        const float* wr = twr.data();
        const float* wi = twi.data();
        float* re = zr.data();
        float* im = zi.data();
        // os dois primeiros estagios so somam e trocam: sem multiplicacao, bem mais rapido
        for (int i = 0; i + 1 < m; i += 2) {
            const float tr = re[i + 1], ti = im[i + 1];
            re[i + 1] = re[i] - tr; im[i + 1] = im[i] - ti; re[i] += tr; im[i] += ti;
        }
        for (int i = 0; i + 3 < m; i += 4) {
            float tr = re[i + 2], ti = im[i + 2];
            re[i + 2] = re[i] - tr; im[i + 2] = im[i] - ti; re[i] += tr; im[i] += ti;
            tr = -sign * -im[i + 3]; ti = -sign * re[i + 3];
            re[i + 3] = re[i + 1] - tr; im[i + 3] = im[i + 1] - ti; re[i + 1] += tr; im[i + 1] += ti;
        }
        wr += 3; wi += 3;
        for (int len = 8; len <= m; len <<= 1) {
            const int half = len / 2;
            for (int i = 0; i < m; i += len)
                for (int j = 0; j < half; ++j) {
                    const float cr = wr[j], ci = sign * wi[j];
                    const int a = i + j, b = a + half;
                    const float tr = re[b] * cr - im[b] * ci, ti = re[b] * ci + im[b] * cr;
                    re[b] = re[a] - tr; im[b] = im[a] - ti; re[a] += tr; im[a] += ti;
                }
            wr += half; wi += half;
        }
    }

    int n = 0, m = 0;
    std::vector<int> rev;
    std::vector<float> twr, twi, cs, sn, zr, zi;
};
} // namespace loid
