// Analise da voz no estilo WORLD, um quadro por vez:
//   - envelope espectral (CheapTrick): janela de 3 periodos do tom, suavizacao de 2/3 do tom e
//     recuperacao no cepstro. E o "formato" das vogais, que carrega o timbre e a pronuncia.
//   - aperiodicidade por faixas (D4C): quanto de ar/ruido existe em cada regiao de frequencia.
// Portado de https://github.com/mmorise/World  -  Copyright (c) 2010 M. Morise
// (licenca BSD de 3 clausulas; texto completo em THIRD_PARTY_NOTICES.md).
// Mudancas para o Loid-Tune (dez/2026): float, sem alocacao no audio, um quadro por chamada.
#pragma once
#include "FFT.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace loid {

// Buffer circular de entrada (tamanho potencia de 2), lido pelo tempo absoluto em amostras.
struct Signal {
    const float* data = nullptr;
    int64_t mask = 0, newest = -1;
    float operator()(int64_t t) const { return (t < 0 || t > newest || t <= newest - mask - 1) ? 0.0f : data[t & mask]; }
};

class Analyzer {
public:
    static constexpr int kMaxBands = 5;          // aperiodicidade em 3, 6, 9, 12 e 15 kHz

    void prepare(double sampleRate) {
        sr = sampleRate;
        N = pow2Above(3.0 * sr / 71.0 + 1.0);                   // CheapTrick
        Nd = pow2Above(4.0 * sr / 90.0 + 1.0);                  // D4C (abaixo de ~87 Hz usa janela de 87 Hz)
        fft.init(N); fftD.init(Nd);
        bands = std::max(1, (int)(std::min(15000.0, sr / 2 - 3000.0) / 3000.0));
        bands = std::min(bands, (int)kMaxBands);
        const int cap = std::max(N, Nd);
        buf.assign(cap, 0); win.assign(cap, 0); re.assign(cap / 2 + 1, 0); im.assign(cap / 2 + 1, 0);
        pw.assign(cap / 2 + 1, 0); tmp.assign(cap / 2 + 1, 0); cen.assign(cap / 2 + 1, 0); gd.assign(cap / 2 + 1, 0);
        sorted.assign(cap / 2 + 1, 0); mirror.assign(cap + 8, 0); cum.assign(cap + 8, 0);
        const int wl = (int)(3000.0 * Nd / sr) * 2 + 1;
        nuttall.resize(wl);
        for (int i = 0; i < wl; ++i) {
            const double x = i / (wl - 1.0);
            nuttall[i] = (float)(0.355768 - 0.487396 * std::cos(2 * kPi * x) + 0.144232 * std::cos(4 * kPi * x)
                                 - 0.012604 * std::cos(6 * kPi * x));
        }
    }

    int fftSize() const { return N; }
    int numBands() const { return bands; }

    // sp: N/2+1 valores de potencia. f0 <= 0 (sem tom) usa janela curta, boa para consoantes.
    void envelope(const Signal& x, int64_t t, float f0, float* sp) {
        if (!(f0 > 3.0 * sr / (N - 3.0))) f0 = 500.0f;
        const int half = (int)std::lround(1.5 * sr / f0);
        const int len = 2 * half + 1;
        double norm = 0;
        const double step = kPi * f0 / (1.5 * sr);
        for (int i = 0; i < len; ++i) { win[i] = (float)(0.5 + 0.5 * std::cos(step * (i - half))); norm += win[i] * win[i]; }
        const float g = (float)(1.0 / std::sqrt(norm));
        for (int i = 0; i < len; ++i) win[i] *= g;
        windowed(x, t - half, len, N);
        fft.forward(buf.data(), re.data(), im.data());
        const int H = N / 2;
        for (int k = 0; k <= H; ++k) pw[k] = re[k] * re[k] + im[k] * im[k];
        dcCorrection(pw.data(), f0, N);
        smooth(pw.data(), f0 * 2.0 / 3.0, N, sp);
        // cepstro: suaviza (sinc) e devolve o que a suavizacao tirou dos picos (q1 = -0.15)
        for (int k = 0; k <= H; ++k) { re[k] = std::log(std::max(sp[k], 0.0f) + 1.0e-14f); im[k] = 0; }
        fft.inverse(re.data(), im.data(), buf.data());
        const double w = kPi * f0 / sr, q1 = -0.15;
        for (int i = 1; i <= H; ++i) {
            const double a = w * i;
            const float l = (float)(std::sin(a) / a * ((1.0 - 2.0 * q1) + 2.0 * q1 * std::cos(2.0 * a)));
            buf[i] *= l;
            if (i < H) buf[N - i] *= l;
        }
        fft.forward(buf.data(), re.data(), im.data());
        for (int k = 0; k <= H; ++k) sp[k] = std::exp(std::min(30.0f, re[k]));
    }

    // db: valores em dB (<= 0) nas frequencias 0, 3k, 6k, ... e sr/2 (bands + 2 valores)
    void aperiodicity(const Signal& x, int64_t t, float f0, float* db) {
        f0 = std::max((float)(4.0 * sr / (Nd - 4)), f0);
        const int H = Nd / 2;
        const double quarter = 0.25 * sr / f0;
        centroid(x, t - (int64_t)std::llround(quarter), f0, cen.data());
        centroid(x, t + (int64_t)std::llround(quarter), f0, gd.data());
        for (int k = 0; k <= H; ++k) cen[k] += gd[k];
        dcCorrection(cen.data(), f0, Nd);
        // espectro de potencia suavizado (janela Hann de 4 periodos)
        const int half = (int)std::lround(2.0 * sr / f0), len = std::min(Nd, 2 * half + 1);
        const double step = kPi * f0 / (2.0 * sr);
        for (int i = 0; i < len; ++i) win[i] = (float)(0.5 + 0.5 * std::cos(step * (i - half)));
        windowed(x, t - half, len, Nd);
        fftD.forward(buf.data(), re.data(), im.data());
        for (int k = 0; k <= H; ++k) pw[k] = re[k] * re[k] + im[k] * im[k];
        dcCorrection(pw.data(), f0, Nd);
        smooth(pw.data(), f0, Nd, tmp.data());
        // atraso de grupo estatico
        for (int k = 0; k <= H; ++k) cen[k] /= tmp[k] + 1.0e-12f;
        smooth(cen.data(), f0 / 2.0, Nd, gd.data());
        smooth(gd.data(), f0, Nd, tmp.data());
        for (int k = 0; k <= H; ++k) gd[k] -= tmp[k];
        const int wl = (int)nuttall.size(), hw = wl / 2;
        const int boundary = (int)std::lround(Nd * 8.0 / wl);
        for (int i = 0; i < bands; ++i) {
            const int center = (int)(3000.0 * (i + 1) * Nd / sr);
            for (int j = 0; j < Nd; ++j) buf[j] = 0;
            for (int j = 0; j < wl; ++j) { const int k = center - hw + j; if (k >= 0 && k <= H) buf[j] = gd[k] * nuttall[j]; }
            fftD.forward(buf.data(), re.data(), im.data());
            double total = 0;
            for (int k = 0; k <= H; ++k) { sorted[k] = re[k] * re[k] + im[k] * im[k]; total += sorted[k]; }
            const int pos = std::max(1, H - boundary);
            std::nth_element(sorted.begin(), sorted.begin() + pos, sorted.begin() + H + 1);
            double lower = 0;
            for (int k = 0; k < pos; ++k) lower += sorted[k];
            const double v = 10.0 * std::log10((lower + 1.0e-20) / (total + 1.0e-20));
            db[i + 1] = (float)std::max(-60.0, std::min(0.0, v + (f0 - 100.0) / 50.0));
        }
        db[0] = -60.0f;
        db[bands + 1] = -0.0001f;
    }

private:
    static int pow2Above(double v) { int n = 1; while (n < v) n <<= 1; return n; }

    // janela aplicada em buf[0..len), sem componente continua, completada com zeros ate total
    void windowed(const Signal& x, int64_t start, int len, int total) {
        double s = 0, sw = 0;
        for (int i = 0; i < len; ++i) { buf[i] = x(start + i) * win[i]; s += buf[i]; sw += win[i]; }
        const float dc = (float)(s / std::max(1e-12, sw));
        for (int i = 0; i < len; ++i) buf[i] -= win[i] * dc;
        for (int i = len; i < total; ++i) buf[i] = 0;
    }

    // abaixo do tom, soma o espelho do espectro (correcao de componente continua do WORLD)
    void dcCorrection(float* p, float f0, int n) {
        const double fb = f0 * n / sr;                    // tom em bins
        const int upper = std::min(n / 2, (int)fb + 1);
        for (int i = 0; i < upper; ++i) {
            const double at = fb - i;
            if (at < 0) break;
            const int j = (int)at; const float fr = (float)(at - j);
            tmp[i] = p[j] + (p[std::min(n / 2, j + 1)] - p[j]) * fr;
        }
        for (int i = 0; i < upper && fb - i >= 0; ++i) p[i] += tmp[i];
    }

    // media movel retangular de largura 'width' Hz (espelhando nas bordas)
    void smooth(const float* p, double width, int n, float* out) {
        const int H = n / 2;
        const int b = (int)(width * n / sr) + 1;
        const int total = H + 2 * b + 1;
        for (int i = 0; i < b; ++i) mirror[i] = p[std::min(H, b - i)];
        for (int i = b; i < H + b; ++i) mirror[i] = p[i - b];
        for (int i = H + b; i < total; ++i) mirror[i] = p[std::max(0, H - (i - (H + b)))];
        const double df = sr / n;
        double acc = 0;
        for (int i = 0; i < total; ++i) { acc += mirror[i] * df; cum[i] = acc; }
        const double origin = -(b - 0.5) * df;
        auto level = [&](double f) {
            const double at = (f - origin) / df;
            const int j = std::max(0, std::min(total - 2, (int)at));
            const double fr = std::max(0.0, std::min(1.0, at - j));
            return cum[j] + (cum[j + 1] - cum[j]) * fr;
        };
        for (int k = 0; k <= H; ++k) {
            const double f = k * df - width / 2;
            out[k] = (float)((level(f + width) - level(f)) / width);
        }
    }

    // centroide de energia no tempo (janela Blackman de 4 periodos)
    void centroid(const Signal& x, int64_t t, float f0, float* out) {
        const int half = (int)std::lround(2.0 * sr / f0), len = std::min(Nd, 2 * half + 1);
        const double step = kPi * f0 / (2.0 * sr);
        for (int i = 0; i < len; ++i) {
            const double a = step * (i - half);
            win[i] = (float)(0.42 + 0.5 * std::cos(a) + 0.08 * std::cos(2 * a));
        }
        windowed(x, t - half, len, Nd);
        double power = 0;
        for (int i = 0; i < len; ++i) power += buf[i] * buf[i];
        const float g = (float)(1.0 / std::sqrt(power + 1.0e-20));
        for (int i = 0; i < len; ++i) buf[i] *= g;
        fftD.forward(buf.data(), re.data(), im.data());
        const int H = Nd / 2;
        for (int k = 0; k <= H; ++k) { tmp[k] = re[k]; sorted[k] = im[k]; }
        for (int i = 0; i < len; ++i) buf[i] *= (float)(i + 1);
        fftD.forward(buf.data(), re.data(), im.data());
        for (int k = 0; k <= H; ++k) out[k] = re[k] * tmp[k] + sorted[k] * im[k];
    }

    double sr = 44100;
    int N = 2048, Nd = 4096, bands = 5;
    RealFFT fft, fftD;
    std::vector<float> buf, win, re, im, pw, tmp, cen, gd, sorted, mirror, nuttall;
    std::vector<double> cum;
};
} // namespace loid
