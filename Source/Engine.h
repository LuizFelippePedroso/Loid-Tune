// Loid-Tune: motor de audio (C++ puro, sem JUCE).
// A voz que sai e toda ressintetizada, como num sintetizador de canto:
//   1) PitchTracker mede o tom (sem pular de oitava);
//   2) PitchCurve escolhe a nota e desenha a afinacao (Retune, Flex, Humanize, portamento, vibrato);
//   3) Analyzer (metodo WORLD) mede o formato das vogais e o ar de cada faixa de frequencia;
//   4) o timbre e moldado (formante, brilho, tensao, ar, quanto sintetico);
//   5) Synthesizer canta de novo: um pulso por periodo na nota certa + ruido para o ar e as consoantes.
// A sua voz original nao vaza: das consoantes so entram os agudos (acima de 2,5 kHz), para a letra ficar clara.
#pragma once
#include "Analysis.h"
#include "Biquad.h"
#include "Notes.h"
#include "Params.h"
#include "PitchCurve.h"
#include "PitchTracker.h"
#include "Synthesis.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace loid {

class Engine {
public:
    Params p;

    void prepare(double sampleRate) {
        sr = sampleRate;
        hop = std::max(16, (int)std::lround(sr * 0.004));            // um quadro a cada 4 ms
        centre = (int)std::lround(sr * 0.008);                       // centro da janela de tom
        delay = centre + (PitchTracker::kLag + PitchCurve::kLook) * hop;   // atraso da analise
        lat = delay + hop + 8;                                       // cerca de 32 ms
        maxCoast = (int)std::lround(0.12 * sr / hop);
        analyzer.prepare(sr);
        synth.prepare(analyzer.fftSize(), hop);
        tracker.prepare(sr);
        curve.prepare(hop / sr);
        int size = 1; while (size < lat + (int)(0.1 * sr)) size <<= 1;
        ring.assign(size, 0); hpRing.assign(size, 0); mask = size - 1;
        bins = analyzer.fftSize() / 2 + 1;
        for (auto* v : { &env, &ap, &lg, &prevLg, &sm, &periodic, &noise, &shifted, &apShifted }) v->assign(bins, 0.0f);
        for (auto& f : frames) f.pulse.assign(synth.impulseLength(), 0.0f);
        hp1.highpass(2500, sr, 0.5412); hp2.highpass(2500, sr, 1.3066);     // passa-altas de 4a ordem
        limAtt = (float)(1.0 - std::exp(-1.0 / (0.0005 * sr)));
        limRel = (float)(1.0 - std::exp(-1.0 / (0.08 * sr)));
        release = (float)std::exp(-1.0 / (0.08 * sr));
        reset();
    }

    void reset() {
        std::fill(ring.begin(), ring.end(), 0.0f); std::fill(hpRing.begin(), hpRing.end(), 0.0f);
        tracker.reset(); curve.reset(); synth.reset(); hp1.clear(); hp2.clear();
        for (auto& f : frames) { f.index = -1; f.voiced = false; f.natural = 0; }
        for (auto& m : meta) m = Meta{};
        for (int k = 0; k < bins; ++k) ap[k] = 1.0f;
        now = 0; coasted = sung = 0; prevVoiced = prevShaped = pulsing = odd = false;
        lastHz = 0; loudDb = avgDb = -100; dynamic = 0; phase = 0;
        inPeak = 0; limit = 1; lastDb = 1.0e9f; outGain = 1;
        shownDet = 0; shownOut = 110; shownTarget = -1;
    }

    int latency() const { return lat; }
    float detectedHz() const { return shownDet; }
    float outputHz() const { return shownOut; }
    float targetNote() const { return shownTarget; }

    float process(float in) {
        if (!std::isfinite(in)) in = 0;                             // protege contra lixo vindo do host
        in = std::max(-8.0f, std::min(8.0f, in));
        ring[now & mask] = in;
        hpRing[now & mask] = hp2.run(hp1.run(in));
        tracker.push(in);
        if (now % hop == 0) analyse();
        const int64_t t = now - lat;                                // o que sai agora
        float dry = 0, wet = 0;
        if (t >= 0) { dry = ring[t & mask]; wet = render(t); }
        ++now;
        return output(dry, in, wet);
    }

private:
    static constexpr int kFrames = 8, kMeta = 16;

    struct Voice {                       // um quadro pronto para cantar
        std::vector<float> pulse;        // resposta ao impulso da parte periodica
        int64_t index = -1;
        bool voiced = false;
        float f0 = 0, detHz = 0, target = -1;
        float second = 0;                // pulso no meio do periodo (timbre par/impar)
        float grit = 0;                  // alterna a forca dos pulsos (drive / growl)
        float natural = 0;               // quanto do agudo original entra (consoantes)
    };
    struct Meta { float db = -100, hfr = 0, sub = 0; };

    static float clamp01(float v) { return std::max(0.0f, std::min(1.0f, v)); }
    static float hzOf(float midi) { return 440.0f * std::exp2((midi - 69.0f) / 12.0f); }

    void analyse() {
        const int64_t j = now / hop;
        const Signal sig { ring.data(), mask, now };

        // 1) tom (resultado do quadro kLag atras)
        PitchFrame pf = tracker.process(centre);
        const int64_t tp = now - centre - (int64_t)PitchTracker::kLag * hop;
        double e = 0, eh = 0;
        for (int64_t i = tp - 2 * hop; i < tp + 2 * hop; ++i) {
            const float x = sig(i), h = (i >= 0 && i <= now) ? hpRing[i & mask] : 0.0f;
            e += x * x; eh += h * h;
        }
        Meta& m = meta[j % kMeta];
        m.db = 10.0f * std::log10((float)(e / (4 * hop)) + 1.0e-12f);
        m.hfr = (float)(eh / (e + 1.0e-12));

        // 2) num trecho dificil (grito, drive, muito ar) segura o tom em vez de perder o efeito
        bool voiced = pf.voiced && pf.hz > 0 && m.db > -62.0f, coast = false;
        if (voiced) { lastHz = pf.hz; coasted = 0; ++sung; loudDb = std::max(loudDb - 0.02f, m.db); }
        else if (sung >= 10 && coasted < maxCoast && m.db > -50.0f && m.db > loudDb - 18.0f && m.hfr < 0.2f) {
            voiced = coast = true; ++coasted;
        } else sung = 0;
        m.sub = voiced && !coast ? pf.subharmonic : 0.0f;

        // 3) afinacao (resultado de kLook quadros atras)
        const CurveOutput c = curve.push({ voiced, coast, voiced ? 69.0f + 12.0f * std::log2(lastHz / 440.0f) : 0.0f }, p);
        const int64_t idx = j - PitchTracker::kLag - PitchCurve::kLook;
        if (idx >= 0) build(idx, c, meta[(j - PitchCurve::kLook) % kMeta], sig);
    }

    // 4) formato das vogais e ar, moldados, e o pulso do quadro
    void build(int64_t idx, const CurveOutput& c, const Meta& m, const Signal& sig) {
        const int64_t t = idx * hop - centre;
        Voice& v = frames[idx % kFrames];
        v.index = idx;
        v.voiced = c.voiced;
        v.target = c.target;
        const float f0 = c.voiced ? hzOf(c.in) : 0.0f;
        v.detHz = f0;
        v.f0 = c.voiced ? std::max(20.0f, std::min(hzOf(c.out), (float)(0.2 * sr))) : 0.0f;

        analyzer.envelope(sig, t, f0, env.data());
        if (c.voiced && (!prevVoiced || (idx & 1) == 0)) {
            const int64_t ta = std::min(t, now - (int64_t)std::ceil(2.3 * sr / f0));   // o D4C olha adiante
            float db[Analyzer::kMaxBands + 2];
            analyzer.aperiodicity(sig, ta, f0, db);
            const int nb = analyzer.numBands();
            const double df = sr / (2.0 * (bins - 1));
            for (int k = 0; k < bins; ++k) {
                const double f = k * df;
                const int band = std::min(nb, (int)(f / 3000.0));
                const double lo = band * 3000.0, hi = band == nb ? sr / 2 : lo + 3000.0;
                const double x = clamp01((float)((f - lo) / (hi - lo)));
                ap[k] = std::pow(10.0f, (float)(db[band] + (db[band + 1] - db[band]) * x) / 20.0f);
            }
        }

        // volume: energia de um numero inteiro de periodos ao redor de t (o ataque nao vaza antes nem o fim sobra)
        const double period = c.voiced ? sr / f0 : sr * 0.004;
        const int len = (int)std::lround(period * std::max(1.0, std::ceil(sr * 0.004 / period)));
        double e = 0;
        for (int i = -len / 2; i < len - len / 2; ++i) { const float x = sig(t + i); e += x * x; }
        shape(v, c, m, f0, (float)(e / len));

        if (c.voiced) synth.pulseResponse(periodic.data(), v.pulse.data());
        if (t - hop >= 0) synth.addNoise(noise.data(), t - hop);
        prevVoiced = c.voiced;
    }

    void shape(Voice& v, const CurveOutput& c, const Meta& m, float f0, float power) {
        const int H = bins - 1;
        const double df = sr / (2.0 * H);
        const bool voiced = c.voiced;
        const float synthetic = clamp01(p.synth);

        // formante/genero: desloca o formato das vogais (e o ar) no eixo das frequencias
        const float ratio = std::pow(2.0f, p.formant / 12.0f);
        for (int k = 0; k < bins; ++k) {
            const float at = std::min((float)H - 0.001f, k / ratio);
            const int i = (int)at; const float fr = at - i;
            shifted[k] = env[i] + (env[i + 1] - env[i]) * fr;
            apShifted[k] = ap[i] + (ap[i + 1] - ap[i]) * fr;
            lg[k] = std::log(shifted[k] + 1.0e-20f);
        }
        // mais sintetico = vogais mais firmes, sem borrar quando o som muda de verdade
        if (voiced && prevShaped) {
            const int top = std::min(H, (int)(5000.0 / df));
            float diff = 0;
            for (int k = 1; k <= top; ++k) diff += std::abs(lg[k] - prevLg[k]);
            const float a = 0.5f * synthetic * clamp01(1.0f - diff / std::max(1, top) / 0.7f);
            for (int k = 0; k < bins; ++k) lg[k] += (prevLg[k] - lg[k]) * a;
        }
        for (int k = 0; k < bins; ++k) prevLg[k] = lg[k];
        prevShaped = voiced;
        // abaixo da fundamental nao existe harmonico: reta ali, para a fase minima ficar estavel
        if (voiced) {
            const int k0 = std::min(H, (int)(0.9 * v.f0 / df) + 1);
            for (int k = 0; k < k0; ++k) lg[k] = lg[k0];
        }

        // vogais mais "desenhadas": realca picos e vales em torno da media local
        if (voiced && synthetic > 0) {
            const int w = std::max(2, (int)(300.0 / df));
            double run = 0;
            for (int k = -w; k <= w; ++k) run += lg[std::min(H, std::abs(k))];
            for (int k = 0; k < bins; ++k) {
                sm[k] = (float)(run / (2 * w + 1));
                run += lg[std::min(H, k + w + 1)] - lg[std::abs(k - w) > H ? H : std::abs(k - w)];
            }
            for (int k = 0; k < bins; ++k) lg[k] = sm[k] + (1.0f + 0.3f * synthetic) * (lg[k] - sm[k]);
        }

        // grito/emocao: cantando mais forte que o normal, o timbre abre
        if (voiced) {
            if (avgDb < -90) avgDb = m.db; else avgDb += (m.db - avgDb) * (float)(1.0 - std::exp(-hop / (2.0 * sr)));
        }
        const float loud = voiced ? clamp01((m.db - avgDb - 2.0f) / 8.0f) : 0.0f;
        dynamic += (loud - dynamic) * 0.15f;
        const float bright = std::min(1.3f, p.bright + 0.6f * dynamic * p.expression);
        // tensao como no renderizador do OpenUtau: fundamental contra harmonicos ate ~5 kHz
        const float tens = std::max(-1.0f, std::min(1.0f, p.tension));
        const float s0 = -1.5f * tens, s1 = tens < 0 ? 4.0f * tens : 2.0f * tens;
        for (int k = 0; k < bins; ++k) {
            const float f = (float)(k * df);
            float g = 1.2f * bright * std::log(std::max(1.0f, std::min(8.0f, f / 800.0f)));
            if (voiced && tens != 0) {
                float t;
                if (f <= f0) t = s0;
                else if (f < 4 * f0) t = s0 + (s1 - s0) * (f - f0) / (3 * f0);
                else if (f < 5400) t = s1;
                else t = s1 * std::max(0.0f, (7500 - f) / 2100);
                g += t;
            }
            lg[k] += g;
        }

        // piso inaudivel (-70 dB): sem ele, o que oscila la no fundo mexe na fase (e na afinacao)
        float top = lg[0];
        for (int k = 1; k < bins; ++k) top = std::max(top, lg[k]);
        const float floorPower = std::exp(top - 16.1f);
        for (int k = 0; k < bins; ++k) lg[k] = std::log(std::exp(lg[k]) + floorPower);

        // ar: o natural da voz (menos quando mais sintetico) + o controle Breathiness
        const float apScale = 1.0f - synthetic * (0.65f - 0.35f * clamp01(p.expression));
        const float breath = clamp01(p.breath);
        const float tim = std::max(-1.0f, std::min(1.0f, p.timbre));
        v.second = voiced ? -tim * (tim > 0 ? 0.7f : 0.5f) : 0.0f;
        for (int k = 0; k < bins; ++k) {
            const float f = (float)(k * df);
            float a = voiced ? apShifted[k] * apScale : 1.0f;
            if (voiced && breath > 0) {
                const float x = clamp01(f / 4000.0f), b = breath * (0.15f + 0.85f * x * x * (3 - 2 * x));
                a = std::sqrt(a * a + (1 - a * a) * b * b);
            }
            apShifted[k] = a;
            shifted[k] = std::exp(lg[k]);
        }

        // o timbre muda, o volume nao: iguala a energia do trecho original. A parte periodica so soa nos
        // harmonicos da nota, entao a conta usa exatamente esses pontos.
        double pp = 0, pn = 0;
        for (int k = 0; k < bins; ++k)
            pn += (k == 0 || k == H ? 1.0 : 2.0) * shifted[k] * apShifted[k] * apShifted[k];
        pn /= 2 * H;
        if (voiced) {
            const double step = v.f0 / df;
            int harmonic = 1;
            for (double at = step; at < H; at += step, ++harmonic) {
                const int i = (int)at; const float fr = (float)(at - i);
                const float x0 = shifted[i] * (1 - apShifted[i] * apShifted[i]);
                const float x1 = shifted[i + 1] * (1 - apShifted[i + 1] * apShifted[i + 1]);
                const float w = 1.0f + v.second * (harmonic & 1 ? -1.0f : 1.0f);
                pp += (x0 + (x1 - x0) * fr) * w * w;
            }
            pp *= 2.0 * v.f0 / sr;
        }
        float gain = (float)std::min(16.0, power / std::max(1.0e-20, pp + pn));
        if (m.db < -70.0f) gain = 0;

        // consoantes: os agudos originais substituem a sintese acima de 2,5 kHz
        v.natural = clamp01(p.consonant) * 0.95f * (voiced ? 0.7f * clamp01((m.hfr - 0.3f) * 2.5f)
                                                           : clamp01(0.3f + 3.0f * m.hfr));
        const float keepOut = v.natural * v.natural;
        v.grit = voiced ? clamp01(p.expression) * clamp01((m.sub - 0.25f) / 0.35f) : 0.0f;
        for (int k = 0; k < bins; ++k) {
            const float f = (float)(k * df), a = apShifted[k];
            const float r = f / 2500.0f, r4 = r * r * r * r, hpShape = r4 * r4 / (1 + r4 * r4);
            const float total = shifted[k] * gain * (1.0f - keepOut * hpShape);
            periodic[k] = voiced ? total * (1.0f - a * a) : 0.0f;
            float nz = 1.0f;
            if (f < 70.0f) { const float x = f / 70.0f; nz = x * x * x * x; }
            noise[k] = total * a * a * nz;
        }
    }

    // 5) sintese do que sai agora
    float render(int64_t t) {
        const int64_t c = (t + centre) / hop;
        const float frac = (float)((t + centre) - c * hop) / hop;
        const Voice& a = frames[c % kFrames];
        const Voice& b = frames[(c + 1) % kFrames];
        const bool ha = a.index == c, hb = b.index == c + 1;
        const bool va = ha && a.voiced, vb = hb && b.voiced;
        if (va || vb) {
            const float f0 = va && vb ? a.f0 * std::pow(b.f0 / a.f0, frac) : va ? a.f0 : b.f0;
            if (!pulsing) { phase = 1.0; pulsing = true; odd = false; }
            const double inc = f0 / sr;
            phase += inc;
            if (phase >= 1.0) {
                phase -= std::floor(phase);
                const double when = t + 1.0 - phase / inc;          // instante exato do pulso
                const float grit = va ? a.grit : b.grit;
                const float g = std::sqrt((float)(sr / f0)) * (odd ? 1.0f - 0.5f * grit : 1.0f + 0.5f * grit);
                odd = !odd;
                const float* ia = va ? a.pulse.data() : nullptr;
                const float* ib = vb ? b.pulse.data() : nullptr;
                synth.addPulse(ia, ib, frac, when, g);
                const float second = va ? a.second : b.second;
                if (std::abs(second) > 0.01f) synth.addPulse(ia, ib, frac, when + 0.5 * sr / f0, g * second);
            }
        } else pulsing = false;
        if (ha) {
            const Voice& s = hb && frac > 0.5f ? b : a;
            shownDet = s.voiced ? s.detHz : 0.0f;
            shownTarget = s.voiced ? s.target : -1.0f;
            if (s.voiced) shownOut = s.f0;
        }
        const float na = ha ? a.natural : 0.0f, nb = hb ? b.natural : na;
        return synth.read(t) + hpRing[t & mask] * (na + (nb - na) * frac);
    }

    // mistura, saida e um limitador suave (a saida nao passa muito do volume da entrada)
    float output(float dry, float in, float wet) {
        inPeak = std::max({ std::abs(dry), std::abs(in), inPeak * release });
        const float ceiling = std::min(0.98f, inPeak * 1.6f + 0.001f);
        const float need = ceiling / std::max(std::abs(wet), ceiling);
        limit += (need - limit) * (need < limit ? limAtt : limRel);
        const float limited = std::max(-1.0f, std::min(1.0f, wet * limit));
        if (p.outputDb != lastDb) { lastDb = p.outputDb; outGain = std::pow(10.0f, p.outputDb / 20.0f); }
        return (dry + (limited - dry) * p.mix) * outGain;
    }

    double sr = 44100, phase = 0;
    int hop = 176, centre = 353, delay = 1233, lat = 1417, bins = 1025, maxCoast = 30, coasted = 0, sung = 0;
    int64_t now = 0, mask = 0;
    bool prevVoiced = false, prevShaped = false, pulsing = false, odd = false;
    float lastHz = 0, loudDb = -100, avgDb = -100, dynamic = 0;
    float inPeak = 0, limit = 1, lastDb = 1.0e9f, outGain = 1, limAtt = 0, limRel = 0, release = 0;
    float shownDet = 0, shownOut = 110, shownTarget = -1;
    Analyzer analyzer;
    Synthesizer synth;
    PitchTracker tracker;
    PitchCurve curve;
    Biquad hp1, hp2;
    Voice frames[kFrames];
    Meta meta[kMeta];
    std::vector<float> ring, hpRing, env, ap, lg, prevLg, sm, periodic, noise, shifted, apShifted;
};
} // namespace loid
