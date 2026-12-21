// Loid-Tune: motor de audio (C++ puro, sem JUCE, para poder testar sozinho).
// Ideia: mede o tom (YIN) e o "formato" da voz e RECONSTROI as vogais com
// harmonicos sintetizados na nota certa. Consoantes passam do original.
#pragma once
#include <algorithm>
#include <cmath>
#include <vector>

namespace loid {
constexpr double kPi = 3.14159265358979323846;

struct Params {
    int key = 0, scale = 1;          // 0=C ... 11=B | cromatica, maior, menor, penta
    float transpose = 0, speed = 10, formant = 0, synth = 0.85f, timbre = 0,
          bright = 0.3f, humanize = 0.1f, consonant = 0.5f, vibrato = 0,
          mix = 1, outputDb = 0;
};

inline float quantize(float midi, int key, int scale) {
    static const int masks[4] = { 0xFFF, 0xAB5, 0x5AD, 0x295 };
    float best = std::round(midi), dist = 100.0f;
    for (int n = (int)midi - 3; n <= (int)midi + 4; ++n)
        if ((masks[scale] >> (((n - key) % 12 + 12) % 12)) & 1)
            if (std::abs(n - midi) < dist) { dist = std::abs(n - midi); best = (float)n; }
    return best;
}

class Engine {
public:
    static constexpr int kMaxH = 80;
    Params p;

    void prepare(double sampleRate) {
        sr = sampleRate;
        N = sr > 50000 ? 4096 : 2048;
        hop = N / 8;
        ring.assign(N, 0); frame.assign(N, 0); diff.assign(N / 2, 0);
        window.resize(N);
        for (int i = 0; i < N; ++i) window[i] = (float)(0.5 - 0.5 * std::cos(2 * kPi * i / N));
        reset();
    }
    void reset() {
        std::fill(ring.begin(), ring.end(), 0.0f);
        pos = count = pending = hold = 0; theta = vibPhase = 0;
        voiced = false; voiceGain = lp = 0; f0 = 0; outHz = 110; note = -1;
        for (int h = 0; h < kMaxH; ++h) amp[h] = target[h] = 0;
    }
    int latency() const { return N / 2; }
    float detectedHz() const { return f0; }
    float outputHz() const { return (float)outHz; }

    float process(float in) {
        ring[pos] = in;
        const float dry = ring[(pos + N - N / 2) % N];   // original atrasado, alinhado
        pos = (pos + 1) % N;
        if (++count >= hop) { count = 0; analyse(); }

        voiceGain += ((voiced ? 1.0f : 0.0f) - voiceGain) * (float)(1.0 - std::exp(-1.0 / (0.005 * sr)));
        vibPhase = std::fmod(vibPhase + 2 * kPi * 5.5 / sr, 2 * kPi);
        const double hz = outHz * std::pow(2.0, p.vibrato * 0.5 * std::sin(vibPhase) / 12.0);
        theta = std::fmod(theta + 2 * kPi * hz / sr, 2 * kPi);

        float synth = 0;
        const float glide = (float)(1.0 - std::exp(-1.0 / (0.004 * sr)));
        const int used = std::min(kMaxH, (int)(std::min(16000.0, sr * 0.45) / hz));
        for (int h = 0; h < kMaxH; ++h) {
            amp[h] += ((h < used ? target[h] : 0.0f) - amp[h]) * glide;
            if (amp[h] > 1.0e-6f) synth += amp[h] * (float)std::sin((h + 1) * theta + 0.5 * h);
        }
        lp += (dry - lp) * (float)(1.0 - std::exp(-2 * kPi * 3500.0 / sr));
        const float air = dry - lp;                      // agudos: ar e articulacao
        const float vowel = synth + air * 0.35f * p.consonant;
        const float unvoiced = dry * (0.8f + 0.5f * p.consonant);
        const float wet = voiceGain * vowel + (1 - voiceGain) * unvoiced;
        return (dry + (wet - dry) * p.mix) * std::pow(10.0f, p.outputDb / 20.0f);
    }

private:
    // YIN: procura o periodo em que o sinal mais se repete
    float detect() {
        const int W = N / 2, lo = std::max(2, (int)(sr / 1100.0)), hi = std::min(W - 1, (int)(sr / 65.0));
        float energy = 0;
        for (float v : frame) energy += v * v;
        if (std::sqrt(energy / N) < 0.002f) return 0;    // silencio
        double sum = 0;
        int bestT = 0; float bestV = 1e9f;
        for (int t = 1; t <= hi; ++t) {
            float d = 0;
            for (int i = 0; i < W; ++i) { const float x = frame[i] - frame[i + t]; d += x * x; }
            sum += d;
            diff[t] = sum > 0 ? (float)(d * t / sum) : 1.0f;
            if (t >= lo && diff[t] < bestV) { bestV = diff[t]; bestT = t; }
        }
        int pick = 0;
        for (int t = lo; t < hi; ++t) {
            if (diff[t] >= 0.2f) continue;
            while (t + 1 < hi && diff[t + 1] < diff[t]) ++t;
            pick = t; break;
        }
        if (!pick && bestV < 0.3f) {                     // voz ruidosa: melhor candidato, sem pegar sub-harmonico
            pick = bestT;
            for (int t = lo; t < hi; ++t)
                if (diff[t] <= bestV + 0.03f && diff[t] <= diff[t - 1] && diff[t] <= diff[t + 1]) { pick = t; break; }
        }
        if (!pick) return 0;
        float shift = 0;
        if (pick > 1 && pick < hi) {
            const float a = diff[pick - 1], b = diff[pick], c = diff[pick + 1], den = a - 2 * b + c;
            if (std::abs(den) > 1e-9f) shift = std::clamp(0.5f * (a - c) / den, -1.0f, 1.0f);
        }
        return (float)(sr / (pick + shift));
    }

    // forca do sinal numa frequencia exata (Goertzel)
    float measure(double hz) const {
        const double w = 2 * kPi * hz / sr, k = 2 * std::cos(w);
        double s1 = 0, s2 = 0;
        for (int i = 0; i < N; ++i) { const double s = frame[i] * window[i] + k * s1 - s2; s2 = s1; s1 = s; }
        return (float)(4.0 * std::sqrt(std::max(0.0, s1 * s1 + s2 * s2 - k * s1 * s2)) / N);
    }
    float measureNear(double hz) const {                 // tolera pequeno erro no tom medido
        return std::max({ measure(hz * 0.994), measure(hz), measure(hz * 1.006) });
    }

    void analyse() {
        for (int i = 0; i < N; ++i) frame[i] = ring[(pos + i) % N];
        float raw = detect();
        const bool was = voiced;
        if (raw > 0 && f0 > 0) {                         // a voz nao salta de oitava em 6 ms
            if (std::abs(12 * std::log2(raw / f0)) > 3.5f) { if (++pending < 4) raw = f0; else pending = 0; }
            else pending = 0;
        } else pending = 0;
        if (raw > 0) { f0 = raw; hold = 3; voiced = true; }
        else if (hold > 0 && f0 > 0) --hold;             // aguenta falhas curtas de deteccao
        else { f0 = 0; voiced = false; note = -1; return; }

        const float midi = 69 + 12 * std::log2(f0 / 440.0f);
        const float q = quantize(midi, p.key, p.scale);
        if (note < 0 || std::abs(midi - note) > std::abs(midi - q) + 0.2f
            || quantize(note, p.key, p.scale) != note) note = q;
        const float wanted = note + (midi - note) * p.humanize + p.transpose;
        const double goal = 440.0 * std::pow(2.0, (wanted - 69) / 12.0);
        if (!was) outHz = goal;                          // comeco de frase: sem deslizar do tom antigo
        else {
            const double a = p.speed <= 0 ? 1.0 : 1.0 - std::exp(-hop / (p.speed * 0.001 * sr));
            outHz *= std::pow(goal / outHz, a);
        }

        float env[kMaxH] = {};
        const int nIn = std::min(kMaxH, (int)(std::min(16000.0, sr * 0.45) / f0));
        if (nIn < 1) return;
        for (int h = 0; h < nIn; ++h) env[h] = measureNear((h + 1) * (double)f0);

        const double ratio = std::pow(2.0, p.formant / 12.0);
        float before = 0, after = 0;
        for (int h = 0; h < nIn; ++h) before += env[h] * env[h];

        float next[kMaxH] = {};
        for (int h = 0; h < kMaxH; ++h) {
            const double freq = (h + 1) * outHz;
            const double x = freq / ratio / f0 - 1;
            if (x > nIn - 1) continue;
            const int i = (int)std::max(0.0, x);
            const float fr = (float)std::max(0.0, x - i);
            float v = env[i] + (env[std::min(i + 1, nIn - 1)] - env[i]) * fr;
            v = std::pow(v, 1.0f + 0.25f * p.synth);
            v *= std::pow((float)std::clamp(freq / 800.0, 1.0, 8.0), 0.6f * p.bright);
            v *= (h % 2 == 1) ? 1.0f - 0.7f * std::max(0.0f, p.timbre)
                              : 1.0f + 0.5f * std::min(0.0f, p.timbre);
            next[h] = v;
            after += v * v;
        }
        const float level = after > 0 ? std::sqrt(before / after) : 0.0f;
        const float follow = was ? 1.0f - 0.75f * p.synth : 1.0f;
        for (int h = 0; h < kMaxH; ++h) target[h] += (next[h] * level - target[h]) * follow;
    }

    double sr = 44100, theta = 0, vibPhase = 0, outHz = 110;
    int N = 2048, hop = 256, pos = 0, count = 0, pending = 0, hold = 0;
    bool voiced = false;
    float f0 = 0, note = -1, voiceGain = 0, lp = 0;
    float amp[kMaxH] = {}, target[kMaxH] = {};
    std::vector<float> ring, frame, diff, window;
};
} // namespace loid
