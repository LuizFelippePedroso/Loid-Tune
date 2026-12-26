// Detector de tom.
// 1) A entrada passa por passa-altas e passa-baixas (tira ronco e harmonicos agudos que confundem a medida;
//    ideia do Quackapella) e e reduzida para perto de 22 kHz.
// 2) YIN: mede quanto o sinal se repete em cada periodo possivel.
// 3) Cada "vale" do YIN vira um candidato com uma probabilidade (ideia do pYIN).
// 4) Escolha do caminho mais estavel no tempo (Viterbi curto, olhando kLag quadros adiante). Saltos de
//    oitava custam mais caro, para a nota nao pular quando uma vogal reforca o 2o harmonico.
#pragma once
#include "Biquad.h"
#include <algorithm>
#include <cmath>
#include <vector>

namespace loid {

struct PitchFrame {
    bool voiced = false;
    float hz = 0;            // tom escolhido
    float aperiodicity = 1;  // 0 = periodico perfeito (voz limpa); alto = ar/ruido
    float subharmonic = 0;   // 0..1: sub-tom uma oitava abaixo (drive/growl)
};

class PitchTracker {
public:
    static constexpr int kCand = 6, kLag = 3, kThr = 60;

    void prepare(double sampleRate) {
        D = std::max(1, (int)std::lround(sampleRate / 22050.0));     // trabalha perto de 22 kHz (bem mais leve)
        sr = sampleRate / D;
        W = (int)(0.020 * sr);
        tauMin = std::max(2, (int)(sr / 1100.0));
        tauMax = (int)(sr / 60.0) + 1;
        M = W + tauMax + 8 + (int)(0.010 * sr);
        int size = 1; while (size < M) size <<= 1;
        dec.assign(size, 0.0f);
        buf.assign(M, 0.0f); d.assign(tauMax + 2, 0.0f); cm.assign(tauMax + 2, 1.0f);
        dips.reserve(tauMax);
        hp.highpass(60.0, sampleRate, 0.7071);
        lp1.lowpass(2000.0, sampleRate, 0.5412); lp2.lowpass(2000.0, sampleRate, 1.3066);
        // prior dos limiares: maior parte Beta(2,18), um pouco de Beta(2,8) para vozes soprosas
        double prior[kThr], sum = 0;
        for (int i = 0; i < kThr; ++i) {
            const double s = (i + 1) / 100.0;
            prior[i] = 0.7 * 342 * s * std::pow(1 - s, 17) + 0.3 * 72 * s * std::pow(1 - s, 7);
            sum += prior[i];
        }
        cdfT[0] = 0;
        for (int i = 0; i < kThr; ++i) cdfT[i + 1] = cdfT[i] + (float)(prior[i] / sum);
        reset();
    }
    void reset() {
        t = 0; prevPeriod = 0; dpos = 0; phase = 0; cleanRun = kept = 0;
        std::fill(dec.begin(), dec.end(), 0.0f);
        hp.clear(); lp1.clear(); lp2.clear();
        for (auto& n : hist) n = Node{};
    }

    // uma amostra de entrada
    void push(float x) {
        const float y = lp2.run(lp1.run(hp.run(x)));
        if (++phase >= D) { phase = 0; dec[dpos] = y; dpos = (dpos + 1) & ((int)dec.size() - 1); }
    }

    // centerBack: centro da analise, em amostras a partir da amostra mais nova. O resultado e o do quadro
    // kLag chamadas atras.
    PitchFrame process(int centerBack) {
        const int size = (int)dec.size(), mask = size - 1;
        for (int j = 0; j < M; ++j) buf[j] = dec[(dpos - M + j + 2 * size) & mask];
        const int c = M - centerBack / D;
        float e = 0; int ne = 0;
        for (int i = std::max(0, c - W / 2); i < std::min(M, c + W / 2); ++i) { e += buf[i] * buf[i]; ++ne; }
        // no ataque, a janela ainda e quase so silencio e a medida sai uma oitava acima: espera a voz
        // chegar na metade anterior da janela
        float before = 0, after = 0;
        for (int i = std::max(0, c - W / 2); i < c; ++i) before += buf[i] * buf[i];
        for (int i = c; i < std::min(M, c + W / 2); ++i) after += buf[i] * buf[i];
        const bool silent = std::sqrt(e / std::max(1, ne)) < 0.0014f || before < 0.12f * after;   // ~-57 dB

        Node& cur = hist[t % (kLag + 1)];
        cur.n = 0;
        if (!silent) findCandidates(c, cur);
        const int best = viterbi(cur, silent);
        const float period = best < cur.n ? (float)(sr / cur.hz[best]) : 0.0f;
        if (period <= 0) cleanRun = kept = 0;                        // ha quanto tempo o tom esta firme
        else if (prevPeriod > 0 && std::abs(period - prevPeriod) < 0.06f * prevPeriod) cleanRun += cur.ap[best] < 0.05f;
        else { cleanRun = cur.ap[best] < 0.05f; kept = 0; }
        prevPeriod = period;

        // volta kLag quadros pelo melhor caminho
        int s = best, tt = t;
        for (int k = 0; k < kLag && tt > 0; ++k, --tt) s = hist[tt % (kLag + 1)].back[s];
        const Node& o = hist[tt % (kLag + 1)];
        ++t;
        PitchFrame out;
        if (s < o.n) { out.voiced = true; out.hz = o.hz[s]; out.aperiodicity = o.ap[s]; out.subharmonic = o.sub[s]; }
        else for (int i = 0; i < o.n; ++i) out.aperiodicity = std::min(out.aperiodicity, o.ap[i]);
        return out;
    }

private:
    struct Dip { int tau; float mass, v; };
    struct Node {
        int n = 0;
        float hz[kCand] = {}, p[kCand] = {}, ap[kCand] = {}, sub[kCand] = {}, cost[kCand + 1] = {};
        int back[kCand + 1] = {};
    };

    float cdf(float x) const { return cdfT[std::max(0, std::min(kThr, (int)(x * 100.0f)))]; }

    float dipNear(float period, float tol) const {           // melhor valor de cm perto de um periodo
        float m = 1.0f;
        const int a = std::max(tauMin, (int)(period * (1 - tol))), b = std::min(tauMax, (int)std::ceil(period * (1 + tol)));
        for (int u = a; u <= b; ++u) m = std::min(m, cm[u]);
        return m;
    }

    void findCandidates(int c, Node& cur) {
        for (int tau = 1; tau <= tauMax; ++tau) {            // diferenca YIN com janela centrada em c
            const int len = W + tau;
            const int s = std::max(0, std::min(c - len / 2, M - len));
            const float* a = buf.data() + s;
            const float* b = a + tau;
            float s0 = 0, s1 = 0, s2 = 0, s3 = 0;              // 4 somas independentes: o compilador vetoriza
            int i = 0;
            for (; i + 4 <= W; i += 4) {
                const float x0 = a[i] - b[i], x1 = a[i + 1] - b[i + 1], x2 = a[i + 2] - b[i + 2], x3 = a[i + 3] - b[i + 3];
                s0 += x0 * x0; s1 += x1 * x1; s2 += x2 * x2; s3 += x3 * x3;
            }
            for (; i < W; ++i) { const float x = a[i] - b[i]; s0 += x * x; }
            d[tau] = (s0 + s1) + (s2 + s3);
        }
        double run = 0;
        for (int tau = 1; tau <= tauMax; ++tau) { run += d[tau]; cm[tau] = run > 0 ? (float)(d[tau] * tau / run) : 1.0f; }

        // "o primeiro vale abaixo do limiar ganha": cada vale fica com a chance dos limiares que o escolhem
        dips.clear();
        float best = 1.0f; int globalDip = -1;
        for (int tau = std::max(2, tauMin); tau < tauMax; ++tau) {
            const float v = cm[tau];
            if (v < 0.8f && v < cm[tau - 1] && v <= cm[tau + 1]) {
                float mass = 0;
                if (v < best) { mass = cdf(best) - cdf(v); best = v; globalDip = (int)dips.size(); }
                dips.push_back({ tau, mass, v });
            }
        }
        if (dips.empty()) return;
        dips[globalDip].mass += 0.01f * cdf(best);

        // sub-periodo (erro de uma oitava acima): se o dobro/triplo do periodo explica muito melhor o sinal
        // e a nota atual nao e essa, a probabilidade vai para o periodo mais longo
        for (auto& x : dips) {
            if (x.mass <= 0 || x.v < 0.03f) continue;
            if (prevPeriod > 0 && std::abs(x.tau - prevPeriod) < 0.06f * prevPeriod) continue;
            for (int mult = 2; mult <= 3; ++mult) {
                Dip* longer = nullptr;
                for (auto& y : dips)
                    if (std::abs(y.tau - mult * x.tau) <= 0.05f * mult * x.tau && (!longer || y.v < longer->v)) longer = &y;
                if (longer && longer->v < 0.5f * x.v - 0.01f) { longer->mass += 0.8f * x.mass; x.mass *= 0.2f; break; }
            }
        }

        // continuidade: se voce ja canta num periodo e aparece um sub-tom (drive/growl/rouquidao), o tom
        // continua o mesmo (o sub-tom vira drive sintetico, nao um pulo de oitava para baixo)
        // (so depois de 40 ms firmes nesse tom, e por no maximo 1 s, para um salto de oitava real passar)
        if (prevPeriod > 0 && cleanRun >= 10 && kept < 250) {
            Dip* same = nullptr;
            for (auto& y : dips)
                if (std::abs(y.tau - prevPeriod) < 0.06f * prevPeriod && (!same || y.v < same->v)) same = &y;
            if (same && same->v < 0.7f)
                for (auto& z : dips)
                    if (std::abs(z.tau - 2 * prevPeriod) < 0.12f * prevPeriod && z.v < same->v) {
                        same->mass += 0.8f * z.mass; z.mass *= 0.2f; ++kept;
                    }
        }

        std::partial_sort(dips.begin(), dips.begin() + std::min((int)dips.size(), kCand), dips.end(),
                          [](const Dip& a, const Dip& b) { return a.mass > b.mass; });
        cur.n = std::min((int)dips.size(), kCand);
        for (int i = 0; i < cur.n; ++i) {
            const int tau = dips[i].tau;
            const float a = d[tau - 1], b = d[tau], cc = d[tau + 1], den = a - 2 * b + cc;
            const float shift = std::abs(den) > 1e-12f ? std::max(-1.0f, std::min(1.0f, 0.5f * (a - cc) / den)) : 0.0f;
            cur.hz[i] = (float)(sr / (tau + shift));
            cur.p[i] = dips[i].mass;
            cur.ap[i] = dips[i].v;
            float sub = 0;
            if (dips[i].v > 0.08f && 2 * tau + 2 <= tauMax) {
                const float twice = dipNear(2.0f * tau, 0.02f);
                if (twice < 0.6f * dips[i].v) sub = std::max(0.0f, std::min(1.0f, (dips[i].v - twice - 0.04f) / 0.12f));
            }
            cur.sub[i] = sub;
        }
    }

    int viterbi(Node& cur, bool silent) {
        const int n = cur.n;
        // "e voz?" vem da periodicidade do melhor candidato; "qual nota?" vem das probabilidades relativas
        float sumP = 1.0e-6f, minAp = 1.0f;
        for (int i = 0; i < n; ++i) { sumP += cur.p[i]; minAp = std::min(minAp, cur.ap[i]); }
        // comecar a cantar exige um pouco mais de certeza (no ataque a janela ainda tem silencio)
        const bool wasVoiced = prevPeriod > 0;
        const float pv = std::max(0.02f, std::min(0.98f, wasVoiced ? (0.55f - minAp) / 0.35f : (0.45f - minAp) / 0.30f));
        float obs[kCand + 1];
        for (int i = 0; i < n; ++i) obs[i] = -std::log(pv * cur.p[i] / sumP + 0.005f);
        obs[n] = silent ? 0.0f : -std::log(1.0f - pv + 0.005f);
        const Node* prev = t > 0 ? &hist[(t - 1) % (kLag + 1)] : nullptr;
        int bestState = n; float bestCost = 1e30f;
        for (int j = 0; j <= n; ++j) {
            float m = 0; int arg = 0;
            if (prev) {
                m = 1e30f;
                for (int k = 0; k <= prev->n; ++k) {
                    float tr;
                    if (j < n && k < prev->n) {
                        const float st = std::abs(12.0f * std::log2(cur.hz[j] / prev->hz[k]));
                        tr = 0.45f * std::min(st, 14.0f) + (st > 6.0f ? 0.6f : 0.0f)
                             + (std::abs(st - 12.0f) < 1.0f ? 3.0f : 0.0f);   // erro tipico: oitava
                    } else tr = (j == n && k == prev->n) ? 0.0f : 1.0f;
                    const float v = prev->cost[k] + tr;
                    if (v < m) { m = v; arg = k; }
                }
            }
            cur.cost[j] = obs[j] + m; cur.back[j] = arg;
            if (cur.cost[j] < bestCost) { bestCost = cur.cost[j]; bestState = j; }
        }
        for (int j = 0; j <= n; ++j) cur.cost[j] -= bestCost;      // evita crescer sem limite
        return bestState;
    }

    double sr = 22050;
    int D = 2, W = 441, M = 0, tauMin = 20, tauMax = 368, t = 0, dpos = 0, phase = 0, cleanRun = 0, kept = 0;
    float prevPeriod = 0, cdfT[kThr + 1] = {};
    Biquad hp, lp1, lp2;
    std::vector<float> dec, buf, d, cm;
    std::vector<Dip> dips;
    Node hist[kLag + 1];
};
} // namespace loid
