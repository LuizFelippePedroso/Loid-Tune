// Envelope espectral das vogais. Mantem o mesmo "desenho" do Loid-Tune original (janela de meia
// analise, logaritmo e filtragem no cepstro), porque e ele que da o brilho caracteristico da voz.
// A diferenca: a potencia e a media de duas janelas deslocadas meio ciclo (ideia do TANDEM-STRAIGHT).
// Assim o envelope nao depende de onde a janela caiu dentro do ciclo, o que acaba com o "tremor"
// (zumbido) que a versao anterior criava.
#pragma once
#include "FFT.h"
#include <algorithm>
#include <cmath>
#include <vector>

namespace loid {

class Envelope {
public:
    void prepare(double sampleRate, int fftSize) {
        sr = sampleRate; N = fftSize; fft.init(N);
        re.assign(N, 0); im.assign(N, 0); amp.assign(N / 2 + 2, 0); lg.assign(N / 2 + 1, 0);
        hann.resize(N / 2);
        for (int i = 0; i < N / 2; ++i) hann[i] = (float)(0.5 - 0.5 * std::cos(2 * kPi * i / (N / 2 - 1)));
    }

    // x[0..len): audio; center: ponto analisado; cut: corte do cepstro (vem do "Synthetic Amount").
    void compute(const float* x, int len, int center, float f0, float cut) {
        const int L = N / 2, shift = (int)std::lround(0.25 * sr / std::max(50.0f, f0));
        const int s1 = center - L / 2 - shift, s2 = center - L / 2 + shift;
        for (int i = 0; i < L; ++i) {
            const int a = s1 + i, b = s2 + i;
            re[i] = a >= 0 && a < len ? x[a] * hann[i] : 0.0f;           // as duas janelas vao juntas
            im[i] = b >= 0 && b < len ? x[b] * hann[i] : 0.0f;           // numa unica FFT complexa
        }
        std::fill(re.begin() + L, re.end(), 0.0f); std::fill(im.begin() + L, im.end(), 0.0f);
        fft.run(re.data(), im.data(), false);
        for (int k = 0; k <= L; ++k) {
            const int m = (N - k) % N;
            const float p = 0.25f * (re[k] * re[k] + im[k] * im[k] + re[m] * re[m] + im[m] * im[m]);
            lg[k] = 0.5f * std::log(p + 1.0e-12f);
        }
        for (int k = 0; k <= L; ++k) { re[k] = lg[k]; if (k > 0 && k < L) re[N - k] = lg[k]; }
        std::fill(im.begin(), im.end(), 0.0f);
        fft.run(re.data(), im.data(), true);
        for (int i = 0; i < N; ++i) {                                     // "lifter": so o formato das vogais
            const int d = std::min(i, N - i);
            if (d >= cut) re[i] = 0;
            else if (d > cut * 0.7f) re[i] *= (float)(0.5 + 0.5 * std::cos(kPi * (d - cut * 0.7f) / (cut * 0.3f)));
        }
        std::fill(im.begin(), im.end(), 0.0f);
        fft.run(re.data(), im.data(), false);
        for (int k = 0; k <= L; ++k) amp[k] = std::exp(std::min(20.0f, re[k]));
        amp[L + 1] = amp[L];
    }

    // energia media em 3 ciclos (janela Hann): estavel entre quadros, usada para manter o volume
    float energy(const float* x, int len, int center, float f0) const {
        const int half = std::min(N / 2 - 1, (int)std::lround(1.5 * sr / std::max(50.0f, f0)));
        const double a = kPi / (half + 1), c1 = std::cos(a), s1 = std::sin(a);
        double c = std::cos(-a * half), s = std::sin(-a * half), num = 0, den = 0;
        for (int k = -half; k <= half; ++k) {
            const double w = 0.5 + 0.5 * c, w2 = w * w;
            const int j = center + k;
            const double v = j >= 0 && j < len ? x[j] : 0.0;
            num += w2 * v * v; den += w2;
            const double cn = c * c1 - s * s1; s = s * c1 + c * s1; c = cn;
        }
        return (float)(num / std::max(1e-9, den));
    }

    // amplitude do envelope numa frequencia (Hz)
    float at(double hz) const {
        const double bin = hz * N / sr;
        if (bin < 0 || bin >= N / 2) return 0;
        const int i = (int)bin; const float f = (float)(bin - i);
        return amp[i] + (amp[i + 1] - amp[i]) * f;
    }

private:
    double sr = 44100; int N = 2048;
    FFT fft;
    std::vector<float> re, im, amp, lg, hann;
};
} // namespace loid
