// Loid-Tune: motor de audio (C++ puro, sem JUCE).
// 1) YIN mede o tom.  2) O tom e corrigido para a nota da escala (correcao suavizada, como em
// auto-tunes classicos).  3) Um envelope espectral SUAVE (cepstro) descreve as vogais.
// 4) As vogais sao reconstruidas com harmonicos sinteticos na nota certa. Consoantes passam do original.
#pragma once
#include <algorithm>
#include <cmath>
#include <vector>

namespace loid {
constexpr double kPi = 3.14159265358979323846;

struct Params {
    int key = 0, scale = 1, mask = -1;   // mask >= 0: notas permitidas (1 bit por nota, C = bit 0)
    float transpose = 0, speed = 20, formant = 0, synth = 0.85f, timbre = 0, bright = 0.3f,
          humanize = 0, consonant = 0.5f, vibrato = 0, mix = 1, outputDb = 0;
    bool hold = false;                    // trava a nota atual
    float expression = 0.7f;              // quanto sussurro/drive/falsete/yodel viram versoes sinteticas
};

inline int makeMask(int key, int scale) {
    static const int base[4] = { 0xFFF, 0xAB5, 0x5AD, 0x4A9 };   // cromatica, maior, menor, pentatonica menor
    int r = 0;
    for (int i = 0; i < 12; ++i) if ((base[scale & 3] >> i) & 1) r |= 1 << ((i + key) % 12);
    return r;
}
inline float quantize(float midi, int mask) {
    if ((mask & 0xFFF) == 0) return std::round(midi);
    float best = std::round(midi), dist = 100.0f;
    for (int n = (int)std::floor(midi) - 6; n <= (int)std::floor(midi) + 7; ++n)
        if ((mask >> (((n % 12) + 12) % 12)) & 1 && std::abs(n - midi) < dist) { dist = std::abs(n - midi); best = (float)n; }
    return best;
}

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

// Vocoder de ruido: mede o formato do sussurro em 24 faixas e refaz com ruido digital.
class Whisper {
public:
    static constexpr int K = 24;
    void prepare(double sampleRate) { sr = sampleRate; for (int k = 0; k < K; ++k) { hz[k] = 140.0 * std::pow(10500.0 / 140.0, k / (double)(K - 1)); set(in[k], hz[k]); } shift = bright = 1.0e9f; reset(); }
    void reset() { for (int k = 0; k < K; ++k) { in[k].z1 = in[k].z2 = out[k].z1 = out[k].z2 = 0; e[k] = 0; } total = 0; seed = 22222; }
    float process(float x, float formant, float br, float synthAmt) {
        if (formant != shift || br != bright) {                     // so recalcula quando o controle muda
            shift = formant; bright = br;
            const double r = std::pow(2.0, formant / 12.0);
            for (int k = 0; k < K; ++k) {
                const double f = std::min(hz[k] * r, sr * 0.42);
                set(out[k], f);
                const double noisePower = (1.0 / 3.0) * (kPi / 2) * f / Q / (sr / 2);        // deixa toda faixa com o mesmo volume
                gain[k] = (float)(std::pow(std::clamp(f / 1000.0, 1.0, 8.0), 0.5 * br) / std::sqrt(noisePower));
            }
        }
        const float follow = (float)(1.0 - std::exp(-1.0 / ((0.006 + 0.012 * synthAmt) * sr)));
        seed = seed * 1664525u + 1013904223u;
        const float noise = (float)(seed >> 8) / 8388608.0f - 1.0f;
        float y = 0, sum = 1.0e-12f;
        for (int k = 0; k < K; ++k) {
            const float a = in[k].run(x);
            e[k] += (a * a - e[k]) * follow;
            sum += e[k];
            y += out[k].run(noise) * gain[k] * std::sqrt(e[k]);
        }
        total += (x * x - total) * follow;
        return y * std::sqrt(total / sum);                          // mesmo volume do original
    }
    // sussurro tem o peso nas vogais (graves/medios); "s" e "ch" tem o peso no agudo
    bool looksLikeWhisper() const {
        float low = 0, high = 0;
        for (int k = 0; k < K; ++k) { if (hz[k] > 250 && hz[k] < 3500) low += e[k]; else if (hz[k] > 4200) high += e[k]; }
        return total > 1.0e-5f && low > 1.3f * high;
    }
private:
    static constexpr double Q = 5.0;
    struct Band { float b = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0;
        float run(float x) { const float y = b * x + z1; z1 = z2 - a1 * y; z2 = -b * x - a2 * y; return y; } };
    void set(Band& f, double freq) const {
        const double w = 2 * kPi * freq / sr, al = std::sin(w) / (2 * Q), a0 = 1 + al;
        f.b = (float)(al / a0); f.a1 = (float)(-2 * std::cos(w) / a0); f.a2 = (float)((1 - al) / a0);
    }
    double sr = 44100, hz[K] = {};
    Band in[K], out[K];
    float e[K] = {}, gain[K] = {}, total = 0, shift = 0, bright = 0;
    unsigned seed = 22222;
};

class Engine {
public:
    static constexpr int kMaxH = 80;
    Params p;

    void prepare(double sampleRate) {
        sr = sampleRate;
        N = sr > 50000 ? 4096 : 2048;
        hop = N / 16;
        fft.init(N);
        ring.assign(N, 0); frame.assign(N, 0); yin.assign(N, 0); diff.assign(N / 2 + 2, 0);
        re.assign(N, 0); im.assign(N, 0); env.assign(N / 2 + 2, 0); window.resize(N);
        for (int i = 0; i < N; ++i) window[i] = (float)(0.5 - 0.5 * std::cos(2 * kPi * i / N));
        window2.resize(N / 2);
        for (int i = 0; i < N / 2; ++i) window2[i] = (float)(0.5 - 0.5 * std::cos(2 * kPi * i / (N / 2)));
        for (int h = 0; h < kMaxH; ++h) phaseOff[h] = (float)(-kPi * h * (h + 1) / 40.0);   // espalha os picos
        release = (float)std::exp(-1.0 / (0.08 * sr));
        vg = (float)(1.0 - std::exp(-1.0 / (0.006 * sr)));
        ag = (float)(1.0 - std::exp(-1.0 / (0.0025 * sr)));
        lpk = (float)(1.0 - std::exp(-2 * kPi * 3500.0 / sr));
        whUp = (float)(1.0 - std::exp(-1.0 / (0.035 * sr)));
        whDown = (float)(1.0 - std::exp(-1.0 / (0.012 * sr)));
        flipDecay = (float)std::exp(-1.0 / (0.012 * sr));
        whisper.prepare(sr);
        reset();
    }
    void reset() {
        whisper.reset(); wh = grit = gritTarget = falsetto = tension = flip = 0; avgDb = -100; subPhase = 0; airLp = 0; subness = 0;
        std::fill(ring.begin(), ring.end(), 0.0f);
        pos = count = pending = hold = 0; theta = vibPhase = 0; vibAmt = 0;
        voiced = false; voiceGain = lp = 0; f0 = 0; outHz = 110; note = heldNote = -1; corr = 0;
        histN = 0; settle = smooth = 0; air = inPeak = 0; limit = 1; lastD = 0; vs = 1; noteAge = 0; prevNote = -1;
        for (int h = 0; h < kMaxH; ++h) amp[h] = target[h] = 0;
    }
    int latency() const { return N / 2; }
    float detectedHz() const { return voiced ? f0 : 0.0f; }
    float outputHz() const { return (float)outHz; }
    float targetNote() const { return note < 0 ? -1.0f : note + p.transpose; }

    float process(float in) {
        ring[pos] = in;
        const float dry = ring[(pos + N - N / 2) % N];       // original atrasado, alinhado com a analise
        pos = (pos + 1) % N;
        if (++count >= hop) { count = 0; analyse(); }

        voiceGain += ((voiced ? 1.0f : 0.0f) - voiceGain) * vg;
        air += ((voiced ? 1.0f - vs : 0.0f) - air) * vg;          // 0 = voz limpa, 1 = soprosa/rouca
        vibAmt = voiced ? std::min(1.0f, vibAmt + (float)(1.0 / (0.3 * sr))) : 0.0f;
        vibPhase += 2 * kPi * 5.5 / sr; if (vibPhase > 2 * kPi) vibPhase -= 2 * kPi;
        const double hz = p.vibrato > 0 ? outHz * std::exp2(p.vibrato * 0.5 * vibAmt * std::sin(vibPhase) / 12.0) : outHz;
        theta += 2 * kPi * hz / sr; if (theta > 2 * kPi) theta -= 2 * kPi;

        float synth = 0;
        const int used = std::min(kMaxH, (int)(std::min(16000.0, sr * 0.45) / std::max(40.0, hz)));
        for (int h = 0; h < kMaxH; ++h) {
            amp[h] += ((h < used ? target[h] : 0.0f) - amp[h]) * ag;
            if (amp[h] > 1.0e-7f) synth += amp[h] * (float)std::sin((h + 1) * theta + phaseOff[h]);
        }
        lp += (dry - lp) * lpk;
        const float ex = p.expression;
        const float voc = whisper.process(dry, p.formant, p.bright, p.synth);
        airLp += (voc - airLp) * lpk;

        // drive/growl: sub-tom uma oitava abaixo + leve saturacao (como o GWL de um banco de voz)
        grit += (gritTarget * ex - grit) * ag;
        subPhase += kPi * hz / sr; if (subPhase > 2 * kPi) subPhase -= 2 * kPi;
        if (grit > 0.001f) {
            synth *= 1.0f + 0.8f * grit * (float)std::sin(subPhase);
            synth += (std::tanh(synth * 6.0f) / 3.0f - synth) * 0.5f * grit;
        }
        // yodel/virada de registro: uma "quebra" curtinha e marcada
        synth *= 1.0f - 0.7f * ex * flip;
        flip *= flipDecay;
        // ar da voz soprosa e do falsete: vira ruido sintetico conforme a Expression
        const float breath = std::min(1.0f, air + 0.45f * falsetto * ex);
        const float vowel = synth + (dry - lp) * (0.35f * p.consonant + 0.55f * air * (1 - ex)) + (voc - airLp) * 0.7f * breath * ex;
        // sussurro -> sussurro sintetico (consoantes curtas e "s" continuam naturais, para entender a letra)
        const float want = !voiced && whisper.looksLikeWhisper() ? 1.0f : 0.0f;
        wh += (want - wh) * (want > wh ? whUp : whDown);
        const float natural = dry * (0.8f + 0.5f * p.consonant);
        const float unvoiced = natural + (voc * 0.82f - natural) * wh * std::min(1.0f, 1.5f * ex) * (0.6f + 0.4f * p.synth);
        const float wet = voiceGain * vowel + (1 - voiceGain) * unvoiced;
        // limitador: a saida nao passa do volume da entrada (grito e voz forte nao estouram)
        inPeak = std::max(std::abs(dry), inPeak * release);
        const float ceiling = std::min(0.98f, inPeak * 1.6f + 0.001f);
        limit = std::min(std::min(1.0f, limit + (1.0f - limit) * (1.0f - release)), ceiling / std::max(std::abs(wet), ceiling));
        return (dry + (wet * limit - dry) * p.mix) * std::pow(10.0f, p.outputDb / 20.0f);
    }

private:
    // YIN: procura o periodo em que o sinal mais se repete
    float detect(float thr) {
        float energy = 0;
        for (int i = N / 4; i < N - N / 4; ++i) energy += frame[i] * frame[i];
        if (std::sqrt(energy / (N / 2)) < 0.002f) return 0;
        const int D = sr > 50000 ? 4 : 2, M = N / D;          // YIN roda no sinal reduzido (bem mais leve)
        const double sr2 = sr / D;
        for (int j = 0; j < M; ++j) { float a = 0; for (int k = 0; k < D; ++k) a += frame[j * D + k]; yin[j] = a / D; }
        const int W = M / 2, lo = std::max(2, (int)(sr2 / 1100.0)), hi = std::min(W - 1, (int)(sr2 / 65.0));
        double sum = 0; int bestT = 0; float bestV = 1e9f;
        for (int t = 1; t <= hi; ++t) {
            float d = 0;
            for (int i = 0; i < W; ++i) { const float x = yin[i] - yin[i + t]; d += x * x; }
            sum += d;
            diff[t] = sum > 0 ? (float)(d * t / sum) : 1.0f;
            if (t >= lo && diff[t] < bestV) { bestV = diff[t]; bestT = t; }
        }
        // entre os candidatos realmente bons, o de menor periodo (evita oitavas e quintas erradas)
        const float limit = voiced ? 0.35f : thr * 2.0f;
        if (bestV > limit) return 0;
        int pick = bestT;
        auto repeats = [&](int L) {                      // um periodo verdadeiro tambem se repete no dobro do tempo
            const int L2 = 2 * L, tol = L2 / 30 + 1;
            if (L2 + tol > hi) return true;
            float m = 1e9f;
            for (int u = L2 - tol; u <= L2 + tol; ++u) m = std::min(m, diff[u]);
            return m <= diff[L] + 0.12f;
        };
        for (int t = lo + 1; t < hi; ++t)
            if (diff[t] <= bestV + 0.08f && diff[t] <= diff[t - 1] && diff[t] <= diff[t + 1] && repeats(t)) { pick = t; break; }
        if (!pick) return 0;
        // drive/rouquidao: aparece um sub-tom uma oitava abaixo. Se o periodo da METADE ainda repete
        // razoavelmente, fica nele (com mais tolerancia se era a nota que ja estava soando).
        for (int oct = 0; oct < 2 && pick / 2 >= lo; ++oct) {
            int best = pick / 2;
            const int tol = pick / 50 + 2;
            for (int t = std::max(lo, pick / 2 - tol); t <= std::min(hi, pick / 2 + tol); ++t) if (diff[t] < diff[best]) best = t;
            const bool same = f0 > 0 && std::abs(12 * std::log2((float)(sr2 / best) / f0)) < 2.0f;
            if (diff[best] > (same ? 0.65f : 0.3f)) break;
            pick = best;
        }
        float shift = 0;
        if (pick > 1 && pick < hi) {
            const float a = diff[pick - 1], b = diff[pick], c = diff[pick + 1], den = a - 2 * b + c;
            if (std::abs(den) > 1e-9f) shift = std::clamp(0.5f * (a - c) / den, -1.0f, 1.0f);
        }
        lastD = diff[pick];
        subness = 0;                                        // o dobro do periodo repete bem melhor = drive
        if (2 * pick + 2 <= hi) {
            float twice = 1.0f;
            for (int t = 2 * pick - 2; t <= 2 * pick + 2; ++t) twice = std::min(twice, diff[t]);
            subness = std::clamp((lastD - twice - 0.02f) / 0.12f, 0.0f, 1.0f);
        }
        return (float)(sr2 / (pick + shift));
    }

    // envelope espectral suave (cepstro): ignora os harmonicos, guarda so o formato das vogais
    void computeEnvelope(float lifter) {
        for (int i = 0; i < N; ++i) { re[i] = i < N / 2 ? frame[N / 4 + i] * window2[i] : 0.0f; im[i] = 0; }   // so a parte central (23 ms)
        fft.run(re.data(), im.data(), false);
        for (int k = 0; k <= N / 2; ++k) {
            const float l = std::log(std::sqrt(re[k] * re[k] + im[k] * im[k]) + 1.0e-6f);
            re[k] = l; im[k] = 0;
            if (k > 0 && k < N / 2) { re[N - k] = l; im[N - k] = 0; }
        }
        fft.run(re.data(), im.data(), true);
        for (int q = 0; q < N; ++q) {
            const float d = (float)std::min(q, N - q);
            const float w = d >= lifter ? 0.0f : d > lifter * 0.7f ? 0.5f + 0.5f * (float)std::cos(kPi * (d - lifter * 0.7f) / (lifter * 0.3f)) : 1.0f;
            re[q] *= w; im[q] = 0;
        }
        fft.run(re.data(), im.data(), false);
        for (int k = 0; k <= N / 2; ++k) env[k] = std::exp(re[k]);
    }

    void analyse() {
        for (int i = 0; i < N; ++i) frame[i] = ring[(pos + i) % N];
        float raw = detect(0.15f);
        const bool was = voiced;
        bool jumped = false;
        if (raw > 0 && f0 > 0 && was) {                      // a voz nao salta de oitava em 6 ms
            if (std::abs(12 * std::log2(raw / f0)) > 3.5f) { if (++pending < (lastD < 0.1f ? 3 : 8)) raw = f0; else { pending = 0; jumped = true; } }
            else pending = 0;
        } else pending = 0;
        if (raw > 0) { voiced = true; hold = 8; vs = 1.0f - (0.9f - 0.6f * p.synth) * std::clamp((lastD - 0.1f) / 0.3f, 0.0f, 1.0f); }
        else if (hold > 0 && was) { --hold; return; }        // aguenta falhas curtas de deteccao
        else { voiced = false; f0 = 0; note = -1; histN = 0; gritTarget = falsetto = 0; return; }
        gritTarget = subness;

        float midi = 69 + 12 * std::log2(raw / 440.0f);
        if (!was || jumped || histN == 0) { hist[0] = hist[1] = hist[2] = midi; histN = 3; }
        hist[0] = hist[1]; hist[1] = hist[2]; hist[2] = midi;
        midi = std::max(std::min(hist[0], hist[1]), std::min(std::max(hist[0], hist[1]), hist[2]));   // mediana de 3
        f0 = 440.0f * std::pow(2.0f, (midi - 69) / 12.0f);

        // nota alvo, com histerese para nao ficar trocando entre duas notas
        const int mask = p.mask >= 0 ? p.mask : makeMask(p.key, p.scale);
        if (!was || jumped || std::abs(midi - smooth) > 1.5f) smooth = midi;
        else smooth += (midi - smooth) * (float)(1.0 - std::exp(-hop / (0.09 * sr)));
        const float q = quantize(smooth, mask);
        if (note < 0 || ((mask >> (((int)std::lround(note) % 12 + 12) % 12)) & 1) == 0
            || (q != note && std::abs(smooth - note) > std::abs(smooth - q) + 0.5f)) note = q;
        // ...mas se a voz pousou numa nota nova e ficou 60 ms nela, troca logo
        const float near = quantize(midi, mask);
        if (near != note && std::abs(midi - near) < 0.2f) { settle += (float)(hop / sr); if (settle > 0.06f) { note = near; smooth = midi; } }
        else settle = 0;

        if (p.hold) { if (heldNote < 0) heldNote = note; note = heldNote; } else heldNote = -1;

        // correcao = (onde deve ficar) - (onde esta), suavizada. Velocidade 0 = trava na nota.
        if (!was || note != prevNote) noteAge = 0; else noteAge += (float)(hop / sr);
        prevNote = note;
        const float desired = note + p.transpose - midi;
        const double tau = p.speed / 3.0 * 0.001 * (1.0 + p.humanize * 10.0 * std::min(1.0f, noteAge / 0.5f));
        const bool leap = was && lastMidi > 0 && std::abs(midi - lastMidi) > 3.5f;    // virada de yodel
        lastMidi = midi;
        if (leap) flip = 1.0f;
        if (!was || leap || p.speed <= 0.5f) corr = desired;
        else corr += (desired - corr) * (float)(1.0 - std::exp(-hop / (tau * sr)));
        outHz = 440.0 * std::pow(2.0, (midi + corr - 69) / 12.0);

        // vogais: envelope suave. "Synthetic" = mais suave e uniforme.
        computeEnvelope(std::clamp((float)(sr / f0) * 0.6f * (1.0f - 0.35f * p.synth), 16.0f, 120.0f));
        float pw = 0;
        for (int i = N / 2 - N / 6; i < N / 2 + N / 6; ++i) pw += frame[i] * frame[i];
        pw /= (N / 3);

        const double ratio = std::pow(2.0, p.formant / 12.0);
        // grito/emocao: bem mais forte que o seu normal = timbre mais aberto e brilhante
        const float db = 10.0f * std::log10(pw + 1.0e-9f);
        if (avgDb < -90) avgDb = db; else avgDb += (db - avgDb) * (float)(1.0 - std::exp(-hop / (2.0 * sr)));
        tension += (std::clamp((db - avgDb - 2.0f) / 8.0f, 0.0f, 1.0f) - tension) * 0.1f;
        const float brightNow = std::min(1.2f, p.bright + 0.6f * tension * p.expression);
        const int used = std::min(kMaxH, (int)(std::min(16000.0, sr * 0.45) / outHz));
        float a[kMaxH] = {}, amax = 1e-9f, ss = 0;
        for (int h = 0; h < used; ++h) {
            const double freq = (h + 1) * outHz, bin = freq / ratio * N / sr;
            if (bin >= N / 2 - 1) continue;
            const int i = (int)bin; const float fr = (float)(bin - i);
            a[h] = env[i] + (env[i + 1] - env[i]) * fr;
            amax = std::max(amax, a[h]);
        }
        // falsete: tom alto em que quase so a fundamental soa
        float upper = 0;
        for (int h = 1; h < used; ++h) upper += a[h] * a[h];
        const bool head = f0 > 300.0f && upper < 0.35f * a[0] * a[0];
        falsetto += ((head ? 1.0f : 0.0f) - falsetto) * 0.08f;
        for (int h = 0; h < used; ++h) {
            const double freq = (h + 1) * outHz;
            float v = amax * std::pow(a[h] / amax, 1.0f + 0.3f * p.synth);   // vogais mais "desenhadas"
            v *= std::pow((float)std::clamp(freq / 800.0, 1.0, 8.0), 0.6f * brightNow);
            v *= (h % 2 == 1) ? 1.0f - 0.7f * std::max(0.0f, p.timbre) : 1.0f + 0.5f * std::min(0.0f, p.timbre);
            a[h] = v; ss += v * v;
        }
        const float scale = ss > 0 ? std::sqrt(2.0f * pw / ss) : 0.0f;      // mantem a energia da voz original
        const float follow = was ? 1.0f - std::sqrt(0.3f + 0.3f * p.synth) : 1.0f;   // vogais estaveis
        for (int h = 0; h < kMaxH; ++h) target[h] += (a[h] * scale - target[h]) * follow;
        if (!was) for (int h = 0; h < kMaxH; ++h) amp[h] = 0;
    }

    double sr = 44100, theta = 0, vibPhase = 0, outHz = 110;
    int N = 2048, hop = 256, pos = 0, count = 0, pending = 0, hold = 0, histN = 0;
    bool voiced = false;
    Whisper whisper;
    float wh = 0, whUp = 0, whDown = 0, airLp = 0, grit = 0, gritTarget = 0, subness = 0, falsetto = 0, tension = 0, flip = 0, flipDecay = 0, avgDb = -100, lastMidi = 0;
    double subPhase = 0;
    float settle = 0, smooth = 0, air = 0, inPeak = 0, limit = 1, release = 0, lastD = 0, vs = 1, noteAge = 0, prevNote = -1, f0 = 0, note = -1, heldNote = -1, corr = 0, voiceGain = 0, lp = 0, vibAmt = 0, vg = 0, ag = 0, lpk = 0, hist[3] = {};
    float amp[kMaxH] = {}, target[kMaxH] = {}, phaseOff[kMaxH] = {};
    std::vector<float> ring, frame, yin, diff, window, window2, re, im, env;
    FFT fft;
};
} // namespace loid
