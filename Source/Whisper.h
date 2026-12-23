// Vocoder de ruido: mede o formato do sussurro em 24 faixas e refaz com ruido digital.
// Filtros de 4a ordem: a versao anterior (2a ordem) "vazava" os graves para as faixas agudas e
// criava um chiado que nao existia na voz.
#pragma once
#include "FFT.h"
#include <algorithm>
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
    void bandpass(double f, double sr, double q) {
        const double w = 2 * kPi * f / sr, al = std::sin(w) / (2 * q), a0 = 1 + al;
        b0 = (float)(al / a0); b1 = 0; b2 = (float)(-al / a0);
        a1 = (float)(-2 * std::cos(w) / a0); a2 = (float)((1 - al) / a0);
    }
    void highpass(double f, double sr, double q) {
        const double w = 2 * kPi * f / sr, c = std::cos(w), al = std::sin(w) / (2 * q), a0 = 1 + al;
        b0 = (float)((1 + c) / 2 / a0); b1 = (float)(-(1 + c) / a0); b2 = b0;
        a1 = (float)(-2 * c / a0); a2 = (float)((1 - al) / a0);
    }
};

class Whisper {
public:
    static constexpr int K = 24;
    void prepare(double sampleRate) {
        sr = sampleRate;
        for (int k = 0; k < K; ++k) {
            hz[k] = 140.0 * std::pow(10500.0 / 140.0, k / (double)(K - 1));
            const double f = std::min(hz[k], sr * 0.42);
            in1[k].bandpass(f, sr, Q); in2[k].bandpass(f, sr, Q);
        }
        shift = bright = followAmt = 1.0e9f; reset();
    }
    void reset() {
        for (int k = 0; k < K; ++k) { in1[k].clear(); in2[k].clear(); out1[k].clear(); out2[k].clear(); e[k] = 0; }
        total = 0; seed = 22222;
    }
    // synth = false: so analisa (economiza processamento quando o ruido nao sera usado)
    float process(float x, float formant, float br, float synthAmt, bool synth) {
        if (formant != shift || br != bright) {                     // so recalcula quando o controle muda
            shift = formant; bright = br;
            const double r = std::pow(2.0, formant / 12.0);
            for (int k = 0; k < K; ++k) {
                const double f = std::min(hz[k] * r, sr * 0.42);
                out1[k].bandpass(f, sr, Q); out2[k].bandpass(f, sr, Q);
                // potencia do ruido que passa em cada faixa (dois filtros em serie), para sair no mesmo volume da entrada
                const double noisePower = (1.0 / 3.0) * (kPi / 4) * f / Q / (sr / 2);
                gain[k] = (float)(std::pow(std::max(1.0, std::min(8.0, f / 1000.0)), 0.15 * br) / std::sqrt(noisePower));
            }
        }
        if (synthAmt != followAmt) {                                // calculo caro: so quando muda
            followAmt = synthAmt; follow = (float)(1.0 - std::exp(-1.0 / ((0.006 + 0.012 * synthAmt) * sr)));
        }
        float sum = 1.0e-12f;
        for (int k = 0; k < K; ++k) {
            const float a = in2[k].run(in1[k].run(x));
            e[k] += (a * a - e[k]) * follow;
            sum += e[k];
        }
        total += (x * x - total) * follow;
        if (!synth) return 0;
        seed = seed * 1664525u + 1013904223u;
        const float noise = (float)(seed >> 8) / 8388608.0f - 1.0f;
        float y = 0;
        for (int k = 0; k < K; ++k) y += out2[k].run(out1[k].run(noise)) * gain[k] * std::sqrt(e[k]);
        return y * std::min(1.0f, std::sqrt(total / sum));          // nunca mais alto que o original
    }
    // sussurro tem o peso nas vogais (graves/medios); "s" e "ch" tem o peso no agudo
    bool looksLikeWhisper() const {
        float low = 0, high = 0;
        for (int k = 0; k < K; ++k) { if (hz[k] > 250 && hz[k] < 3500) low += e[k]; else if (hz[k] > 4200) high += e[k]; }
        return total > 1.0e-5f && low > 1.3f * high;
    }

private:
    static constexpr double Q = 3.4;                  // dois em serie ~ Q 5
    double sr = 44100, hz[K] = {};
    Biquad in1[K], in2[K], out1[K], out2[K];
    float e[K] = {}, gain[K] = {}, total = 0, shift = 0, bright = 0, follow = 0, followAmt = 0;
    unsigned seed = 22222;
};
} // namespace loid
