// Sintese da voz a partir da analise (formato das vogais + ar por faixas + tom):
//   - parte periodica: um pulso de fase minima por periodo, na posicao exata (fracao de amostra),
//     por isso a afinacao sai exata;
//   - parte de ruido: ruido continuo filtrado por quadro, como no renderizador WORLDLINE do OpenUtau (MIT).
// A sintese de fase minima segue o WORLD (https://github.com/mmorise/World, Copyright (c) 2010 M. Morise,
// licenca BSD de 3 clausulas; texto em THIRD_PARTY_NOTICES.md). Tudo pre-alocado.
#pragma once
#include "FFT.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace loid {

class Synthesizer {
public:
    void prepare(int fftSize, int hopSize) {
        N = fftSize; H = N / 2; hop = hopSize; irLen = N / 2;
        fft.init(N);
        time.assign(N, 0); re.assign(H + 1, 0); im.assign(H + 1, 0); nre.assign(H + 1, 0); nim.assign(H + 1, 0);
        lg.assign(H + 1, 0); blend.assign(irLen + 3, 0); fade.resize(irLen);
        for (int n = 0; n < irLen; ++n) {                          // o fim da resposta some suavemente
            const int start = irLen * 3 / 4;
            fade[n] = n < start ? 1.0f : (float)(0.5 + 0.5 * std::cos(kPi * (n - start) / (double)(irLen - start)));
        }
        remover.resize(irLen);
        double sum = 0;
        for (int n = 0; n < irLen; ++n) { remover[n] = 0.5f - 0.5f * (float)std::cos(2 * kPi * (n + 0.5) / irLen); sum += remover[n]; }
        for (auto& v : remover) v = (float)(v / sum);
        win.resize(2 * hop);                                       // seno: a soma das potencias fica constante
        for (int n = 0; n < 2 * hop; ++n) win[n] = (float)std::sin(kPi * (n + 0.5) / (2 * hop));
        int size = 1; while (size < 4 * N) size <<= 1;
        ola.assign(size, 0); mask = size - 1;
        reset();
    }
    void reset() { std::fill(ola.begin(), ola.end(), 0.0f); seed = 0x12345678u; }
    int impulseLength() const { return irLen; }

    // potencia da parte periodica (N/2+1 bins) -> resposta ao impulso de fase minima
    void pulseResponse(const float* power, float* ir) {
        minimumPhase(power, re.data(), im.data());
        fft.inverse(re.data(), im.data(), time.data());
        double dc = 0;
        for (int n = 0; n < irLen; ++n) { ir[n] = time[n] * fade[n]; dc += ir[n]; }
        for (int n = 0; n < irLen; ++n) ir[n] -= (float)(dc * remover[n]);    // tira o DC (como no WORLD)
    }

    // ruido de um quadro (2*hop amostras a partir de 'start'), com o espectro de potencia 'power'
    void addNoise(const float* power, int64_t start) {
        minimumPhase(power, nre.data(), nim.data());
        for (int n = 0; n < N; ++n) time[n] = 0;
        for (int n = 0; n < 2 * hop; ++n) time[n] = uniform() * win[n];
        fft.forward(time.data(), re.data(), im.data());
        for (int k = 0; k <= H; ++k) {
            const float a = re[k], b = im[k];
            re[k] = a * nre[k] - b * nim[k];
            im[k] = a * nim[k] + b * nre[k];
        }
        fft.inverse(re.data(), im.data(), time.data());
        const int len = std::min(N, 2 * hop + irLen), tail = irLen / 4;
        for (int n = 0; n < len; ++n) {
            const float g = n < len - tail ? 1.0f : (float)(len - n) / tail;
            ola[(start + n) & mask] += time[n] * g;
        }
    }

    // soma um pulso no instante 'when' (fracionario). irA/irB: quadros vizinhos (nullptr = sem voz)
    void addPulse(const float* irA, const float* irB, float mixB, double when, float gain) {
        const int64_t n0 = (int64_t)std::floor(when);
        const float frac = (float)(when - (double)n0);
        float* h = blend.data() + 2;                               // h[-2] e h[-1] = 0
        const float a = irA ? (1.0f - mixB) * gain : 0.0f, b = irB ? mixB * gain : 0.0f;
        for (int n = 0; n < irLen; ++n) h[n] = (irA ? a * irA[n] : 0.0f) + (irB ? b * irB[n] : 0.0f);
        h[irLen] = 0;
        // atraso fracionario com interpolacao cubica (Lagrange)
        const float u = 1.0f - frac;
        const float c0 = -u * (u - 1) * (u - 2) / 6, c1 = (u + 1) * (u - 1) * (u - 2) / 2,
                    c2 = -(u + 1) * u * (u - 2) / 2, c3 = (u + 1) * u * (u - 1) / 6;
        for (int k = 0; k < irLen; ++k)
            ola[(n0 + k) & mask] += c0 * h[k - 2] + c1 * h[k - 1] + c2 * h[k] + c3 * h[k + 1];
    }

    float read(int64_t t) {
        const float v = ola[t & mask];
        ola[t & mask] = 0;
        return v;
    }

private:
    // espectro de fase minima (re/im) a partir do espectro de potencia, via cepstro
    void minimumPhase(const float* power, float* outRe, float* outIm) {
        for (int k = 0; k <= H; ++k) { lg[k] = 0.5f * std::log(std::max(power[k], 1.0e-18f)); outIm[k] = 0; }
        fft.inverse(lg.data(), outIm, time.data());
        for (int n = 1; n < H; ++n) time[n] *= 2.0f;
        for (int n = H + 1; n < N; ++n) time[n] = 0;
        fft.forward(time.data(), outRe, outIm);
        for (int k = 0; k <= H; ++k) {
            const float m = std::exp(std::min(30.0f, outRe[k]));
            const float ph = outIm[k];
            outRe[k] = m * std::cos(ph);
            outIm[k] = m * std::sin(ph);
        }
    }

    float uniform() {                                              // ruido branco de variancia 1
        seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5;
        return (float)((seed * (1.0 / 4294967296.0)) - 0.5) * 3.4641016f;
    }

    int N = 2048, H = 1024, hop = 176, irLen = 1024;
    int64_t mask = 0;
    uint32_t seed = 1;
    RealFFT fft;
    std::vector<float> time, re, im, nre, nim, lg, blend, fade, remover, win, ola;
};
} // namespace loid
