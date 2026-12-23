// Loid-Tune: motor de audio (C++ puro, sem JUCE).
// 1) PitchTracker mede o tom (sem pular de oitava).
// 2) O tom e corrigido para a nota da escala (Retune, Flex, Humanize, vibrato, portamento).
// 3) Um envelope espectral (Envelope.h) descreve o formato das vogais.
// 4) As vogais sao reconstruidas com harmonicos sinteticos na nota certa: a "voz Vocaloid".
//    Consoantes e respiros passam do original; ruido sintetico so quando a sua voz ja tem ar ou sussurro.
#pragma once
#include "Envelope.h"
#include "FFT.h"
#include "PitchTracker.h"
#include "Whisper.h"
#include <algorithm>
#include <cmath>
#include <vector>

namespace loid {

struct Params {
    int key = 0, scale = 1, mask = -1;   // mask >= 0: notas permitidas (1 bit por nota, C = bit 0)
    float transpose = 0, speed = 20, formant = 0, synth = 0.85f, timbre = 0, bright = 0.3f,
          humanize = 0, consonant = 0.5f, vibrato = 0, mix = 1, outputDb = 0;
    bool hold = false;                    // trava a nota atual
    float expression = 0.7f;              // quanto sussurro/drive/falsete/yodel viram versoes sinteticas
    // controles novos (no valor 0 o som fica como antes)
    float flex = 0;                       // so corrige perto da nota (estilo Flex Tune)
    float keepVibrato = 0;                // preserva o vibrato natural da sua voz
    float glide = 0;                      // portamento entre notas, em milissegundos
    float tension = 0;                    // -1 relaxada ... +1 tensa
    float breath = 0;                     // ar sintetico intencional (como o BRE de um Vocaloid)
    float vibRate = 5.5f;                 // velocidade do vibrato sintetico (Hz)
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

class Engine {
public:
    static constexpr int kMaxH = 80;
    Params p;

    void prepare(double sampleRate) {
        sr = sampleRate;
        N = sr > 100000 ? 8192 : sr > 50000 ? 4096 : 2048;
        hop = N / 16;
        ring.assign(N, 0); hpRing.assign(N, 0); frame.assign(N, 0);
        tracker.prepare(sr, N);
        envelope.prepare(sr, N);
        whisper.prepare(sr);
        for (int h = 0; h < kMaxH; ++h) {                        // fases de Schroeder espalham os picos
            const double ph = -kPi * h * (h + 1) / 40.0;
            cosPh[h] = (float)std::cos(ph); sinPh[h] = (float)std::sin(ph);
        }
        auto coef = [this](double ms) { return (float)(1.0 - std::exp(-1.0 / (ms * 0.001 * sr))); };
        vg = coef(6); airUp = coef(40); airDown = coef(15); gritCoef = coef(30);
        whUp = coef(60); whDown = coef(12); limAtt = coef(0.5); limRel = coef(80);
        lpk = (float)(1.0 - std::exp(-2 * kPi * 3500.0 / sr));
        release = (float)std::exp(-1.0 / (0.08 * sr));
        flipDecay = (float)std::exp(-1.0 / (0.012 * sr));
        hp1.highpass(3500, sr, 0.5412); hp2.highpass(3500, sr, 1.3066);      // passa-altas de 4a ordem
        reset();
    }

    void reset() {
        std::fill(ring.begin(), ring.end(), 0.0f); std::fill(hpRing.begin(), hpRing.end(), 0.0f);
        tracker.reset(); whisper.reset(); hp1.clear(); hp2.clear();
        pos = count = hold = activeH = ampLeft = rampLeft = 0;
        voiced = false; theta = subPhase = vibPhase = 0; outHz = hzNow = 110; hzRatio = 1;
        note = heldNote = prevNote = -1; corr = smooth = settle = noteAge = 0; lastMidi = 0; f0 = 0; slow = 0; onsetAge = 0;
        glidePos = glideVel = 0; hist[0] = hist[1] = hist[2] = 0;
        voiceGain = air = airTarget = apGate = apTarget = vocLp = 0;
        wh = whWant = whCount = 0; sinceVoiced = 10;
        grit = gritTarget = falsetto = dynTension = flip = vibAmt = satPrev = 0; noisiness = 0; avgDb = -100;
        inPeak = 0; limit = 1; lastDb = 1.0e9f; outGain = 1;
        for (int h = 0; h < kMaxH; ++h) amp[h] = step[h] = target[h] = 0;
    }

    int latency() const { return N / 2; }
    float detectedHz() const { return voiced ? f0 : 0.0f; }
    float outputHz() const { return (float)outHz; }
    float targetNote() const { return note < 0 ? -1.0f : note + p.transpose; }

    float process(float in) {
        if (!std::isfinite(in)) in = 0;                          // protege contra lixo vindo do host
        ring[pos] = in;
        hpRing[pos] = hp2.run(hp1.run(in));
        const int d = (pos + N - N / 2) % N;                     // original atrasado, alinhado com a analise
        const float dry = ring[d], dryHp = hpRing[d];
        pos = (pos + 1) % N;
        if (++count >= hop) { count = 0; analyse(); }

        const float ex = p.expression;
        voiceGain += ((voiced ? 1.0f : 0.0f) - voiceGain) * vg;
        const float airT = voiced ? airTarget : 0.0f;
        air += (airT - air) * (airT > air ? airUp : airDown);   // 0 = voz limpa, 1 = soprosa/rouca
        apGate += (apTarget - apGate) * vg;
        grit += (gritTarget * ex - grit) * gritCoef;

        if (rampLeft > 0) { hzNow *= hzRatio; --rampLeft; }      // tom muda suavemente entre quadros
        vibAmt = voiced ? std::min(1.0f, vibAmt + (noteAge > 0.15f ? (float)(1.0 / (0.25 * sr)) : 0.0f)) : 0.0f;
        vibPhase += 2 * kPi * p.vibRate / sr; if (vibPhase > 2 * kPi) vibPhase -= 2 * kPi;
        const double hz = p.vibrato > 0 ? hzNow * std::exp2(p.vibrato * 0.5 * vibAmt * std::sin(vibPhase) / 12.0) : hzNow;
        theta += 2 * kPi * hz / sr; if (theta > 2 * kPi) theta -= 2 * kPi;

        float synth = 0;
        if (activeH > 0) {                                       // soma dos harmonicos (seno por recorrencia)
            const float c1 = (float)std::cos(theta), s1 = (float)std::sin(theta);
            float c = c1, s = s1;
            for (int h = 0; h < activeH; ++h) {
                amp[h] += step[h];
                synth += amp[h] * (s * cosPh[h] + c * sinPh[h]);
                const float cn = c * c1 - s * s1; s = s * c1 + c * s1; c = cn;
            }
            if (ampLeft > 0 && --ampLeft == 0) for (int h = 0; h < activeH; ++h) step[h] = 0;
        }

        // drive/growl: sub-tom uma oitava abaixo + saturacao leve (como o GWL de um banco de voz)
        subPhase += kPi * hz / sr; if (subPhase > 2 * kPi) subPhase -= 2 * kPi;
        if (grit <= 0.001f) satPrev = synth * 6.0f;               // parado: so guarda a amostra (poupa CPU)
        else {
            const float sat = saturate(synth * 6.0f) / 3.0f;
            synth *= 1.0f + 0.8f * grit * (float)std::sin(subPhase);
            synth += (sat - synth) * 0.5f * grit;
        }
        synth *= 1.0f - 0.7f * ex * flip;                        // yodel/virada de registro
        flip *= flipDecay;

        // ar: so o que a sua voz ja tem (soprosa ou falsete com ar), mais o controle Breath
        const float breath = std::min(1.0f, air + 0.45f * falsetto * ex * noisiness);
        const bool needNoise = breath > 1.0e-4f || p.breath > 0 || wh > 1.0e-4f || whWant > 0;
        const float voc = whisper.process(dry, p.formant, p.bright, p.synth, needNoise);
        vocLp += (voc - vocLp) * lpk;
        const float noiseHi = voc - vocLp;
        // consoantes: so os agudos com cara de chiado (nao os harmonicos da sua voz no tom antigo)
        const float residual = dryHp * (0.35f * p.consonant * apGate + 0.55f * air * (1 - ex));
        const float vowel = synth + residual + noiseHi * (0.7f * breath * ex + 0.35f * p.breath);

        // sussurro -> sussurro sintetico (so quando voce esta mesmo sussurrando)
        wh += (whWant - wh) * (whWant > wh ? whUp : whDown);
        const float natural = dry * (0.8f + 0.5f * p.consonant);
        const float unvoiced = natural + (voc * 0.82f - natural) * wh * std::min(1.0f, 1.5f * ex) * (0.6f + 0.4f * p.synth);
        const float wet = voiceGain * vowel + (1 - voiceGain) * unvoiced;

        // limitador suave: a saida nao passa muito do volume da entrada.
        // Olha tambem a amostra mais nova (que so vai sair daqui a pouco), para nao esmagar o ataque.
        inPeak = std::max({ std::abs(dry), std::abs(in), inPeak * release });
        const float ceiling = std::min(0.98f, inPeak * 1.6f + 0.001f);
        const float need = ceiling / std::max(std::abs(wet), ceiling);
        limit += (need - limit) * (need < limit ? limAtt : limRel);
        const float limited = std::max(-1.0f, std::min(1.0f, wet * limit));
        if (p.outputDb != lastDb) { lastDb = p.outputDb; outGain = std::pow(10.0f, p.outputDb / 20.0f); }
        return (dry + (limited - dry) * p.mix) * outGain;
    }

private:
    static float clamp01(float x) { return std::max(0.0f, std::min(1.0f, x)); }

    // tanh com antialiasing (ADAA), para o drive nao criar ruido digital
    float saturate(float x) {
        auto lnCosh = [](float v) { const float a = std::abs(v); return a + std::log1p(std::exp(-2 * a)) - 0.69314718f; };
        const float y = std::abs(x - satPrev) > 1.0e-3f ? (lnCosh(x) - lnCosh(satPrev)) / (x - satPrev)
                                                        : std::tanh(0.5f * (x + satPrev));
        satPrev = x;
        return y;
    }

    void analyse() {
        const int centerBack = N / 2 - (PitchTracker::kLag + 1) * hop;   // detector atrasa kLag, mediana mais 1
        const PitchFrame pf = tracker.process(ring, pos, centerBack);
        for (int i = 0; i < N; ++i) frame[i] = ring[(pos + i) % N];      // do mais antigo ao mais novo

        // volume e proporcao de agudos ao redor do ponto que esta saindo agora (indice N/2)
        float e = 0, eh = 0;
        for (int i = N / 2 - N / 8; i < N / 2 + N / 8; ++i) { const float h = hpRing[(pos + i) % N]; eh += h * h; e += frame[i] * frame[i]; }
        const float level = 10.0f * std::log10(e / (N / 4) + 1.0e-12f);
        const float hfRatio = eh / (e + 1.0e-12f);
        apTarget = clamp01((hfRatio - 0.06f) / 0.2f);
        const float hopSec = (float)(hop / sr);

        const bool was = voiced;
        // no ataque, so comeca quando o som chegou de fato ao ponto que esta saindo (nao antes)
        bool started = was;
        if (!was && pf.voiced) {
            float now = 0, next = 0;
            for (int i = N / 2 - hop; i < N / 2 + hop; ++i) now += frame[i] * frame[i];
            for (int i = N / 2 + hop; i < N / 2 + 5 * hop; ++i) next += frame[i] * frame[i];
            started = now / (2 * hop) > 0.2f * next / (4 * hop);
        }
        if (pf.voiced && pf.hz > 0 && started) { voiced = true; hold = 4; }
        else if (was && hold > 0) { --hold; return; }                    // aguenta falhas curtas
        else {
            voiced = false; f0 = 0; note = -1; gritTarget = falsetto = 0; glidePos = glideVel = 0;
            sinceVoiced += hopSec;
            // respiro ou fim de nota logo depois de cantar fica natural; sussurro de verdade dura
            const bool breathOrTail = sinceVoiced < 1.5f && level < avgDb - 15.0f;
            const bool whisperNow = pf.aperiodicity > 0.45f && level > -45.0f && !breathOrTail && whisper.looksLikeWhisper();
            whCount = whisperNow ? std::min(0.3f, whCount + hopSec) : std::max(0.0f, whCount - 2 * hopSec);
            whWant = whCount > 0.12f ? 1.0f : 0.0f;
            return;
        }
        sinceVoiced = 0; whCount = whWant = 0;
        if (pf.voiced) {                                                  // ar/soprosidade desta voz
            noisiness = clamp01((pf.aperiodicity - 0.12f) / 0.25f) * clamp01((hfRatio - 0.01f) / 0.05f);
            airTarget = (0.9f - 0.6f * p.synth) * noisiness;
        }

        float midi = pf.voiced ? 69 + 12 * std::log2(pf.hz / 440.0f) : hist[2];
        const bool jumped = was && std::abs(midi - hist[2]) > 3.5f;
        if (!was || jumped) hist[0] = hist[1] = hist[2] = midi;
        hist[0] = hist[1]; hist[1] = hist[2]; hist[2] = midi;
        midi = std::max(std::min(hist[0], hist[1]), std::min(std::max(hist[0], hist[1]), hist[2]));   // mediana de 3
        f0 = 440.0f * std::pow(2.0f, (midi - 69) / 12.0f);

        // nota alvo, com histerese para nao ficar trocando entre duas notas
        const int mask = p.mask >= 0 ? p.mask : makeMask(p.key, p.scale);
        if (!was || jumped || std::abs(midi - smooth) > 1.5f) smooth = midi;
        else smooth += (midi - smooth) * (float)(1.0 - std::exp(-hop / (0.09 * sr)));
        onsetAge = was ? onsetAge + hopSec : 0.0f;
        if (onsetAge < 0.04f) smooth = midi;                             // ataque: nota ainda livre
        const float q = quantize(smooth, mask);
        if (note < 0 || onsetAge < 0.04f || ((mask >> (((int)std::lround(note) % 12 + 12) % 12)) & 1) == 0
            || (q != note && std::abs(smooth - note) > std::abs(smooth - q) + 0.5f)) note = q;
        // ...mas se a voz pousou numa nota nova e ficou 60 ms nela, troca logo
        const float near = quantize(midi, mask);
        if (near != note && std::abs(midi - near) < 0.2f) { settle += hopSec; if (settle > 0.06f) { note = near; smooth = midi; } }
        else settle = 0;
        if (p.hold) { if (heldNote < 0) heldNote = note; note = heldNote; } else heldNote = -1;

        const bool newNote = !was || note != prevNote;
        if (newNote) {
            if (was && p.glide > 0.5f) glidePos += prevNote - note;       // comeca na nota antiga e desliza
            noteAge = 0; vibAmt = 0; slow = midi;
        } else noteAge += hopSec;
        prevNote = note;

        // portamento de 2a ordem, levemente sub-amortecido (transicao tipica de cantor virtual)
        if (p.glide > 0.5f) {
            const float w = 5.0f / (p.glide * 0.001f), dt = hopSec / 4;
            for (int i = 0; i < 4; ++i) { glideVel += (-w * w * glidePos - 2 * 0.8f * w * glideVel) * dt; glidePos += glideVel * dt; }
        } else glidePos = glideVel = 0;

        // correcao = (onde deve ficar) - (onde esta), suavizada. Retune 0 = trava na nota.
        slow += (midi - slow) * (float)(1.0 - std::exp(-hop / (0.12 * sr)));    // tom sem o vibrato
        float fix = note + glidePos - midi + p.keepVibrato * (midi - slow);
        if (p.flex > 0) {                                                        // longe da nota, corrige menos
            const float th = 1.1f - p.flex;
            fix *= clamp01((th + 0.3f - std::abs(note - slow)) / 0.3f);
        }
        const float desired = fix + p.transpose;
        const double tau = p.speed / 3.0 * 0.001 * (1.0 + p.humanize * 10.0 * std::min(1.0f, noteAge / 0.5f));
        const bool leap = was && lastMidi > 0 && std::abs(midi - lastMidi) > 3.5f;    // virada de yodel
        lastMidi = midi;
        if (leap) flip = 1.0f;
        if (!was || leap || p.speed <= 0.5f) corr = desired;
        else corr += (desired - corr) * (float)(1.0 - std::exp(-hop / (tau * sr)));

        outHz = 440.0 * std::pow(2.0, (midi + corr - 69) / 12.0);
        if (!was || jumped) { hzNow = outHz; rampLeft = 0; }
        else { hzRatio = std::pow(outHz / hzNow, 1.0 / hop); rampLeft = hop; }

        // drive: so em nota ja firme com sub-tom claro
        gritTarget = pf.voiced && noteAge > 0.1f ? pf.subharmonic : 0.0f;
        buildVowel(was);
    }

    // envelope das vogais -> volume de cada harmonico sintetico
    void buildVowel(bool was) {
        const float scaleSr = (float)(sr / 44100.0);
        const float lifter = std::max(16.0f * scaleSr, std::min(120.0f * scaleSr, (float)(sr / f0) * 0.6f * (1.0f - 0.35f * p.synth)));
        envelope.compute(frame.data(), N, N / 2, f0, lifter);
        // nos primeiros 30 ms mede o volume um ciclo a frente, para o ataque nao sair fraco
        const int ahead = onsetAge < 0.03f ? std::min(N / 4, (int)(sr / f0)) : 0;
        const float pw = envelope.energy(frame.data(), N, N / 2 + ahead, f0);
        // grito/emocao: bem mais forte que o seu normal = timbre mais aberto e brilhante
        const float db = 10.0f * std::log10(pw + 1.0e-9f);
        if (avgDb < -90) avgDb = db; else avgDb += (db - avgDb) * (float)(1.0 - std::exp(-hop / (2.0 * sr)));
        dynTension += (clamp01((db - avgDb - 2.0f) / 8.0f) - dynTension) * 0.1f;
        const float brightNow = std::min(1.2f, p.bright + 0.6f * dynTension * p.expression);

        const double ratio = std::pow(2.0, p.formant / 12.0);
        const int used = std::max(0, std::min(kMaxH, (int)(std::min(16000.0, sr * 0.45) / outHz)));
        float a[kMaxH] = {}, amax = 1e-9f, ss = 0;
        for (int h = 0; h < used; ++h) { a[h] = envelope.at((h + 1) * outHz / ratio); amax = std::max(amax, a[h]); }
        // falsete: tom alto em que quase so a fundamental soa
        float upper = 0;
        for (int h = 1; h < used; ++h) upper += a[h] * a[h];
        const bool head = f0 > 300.0f && upper < 0.35f * a[0] * a[0];
        falsetto += ((head ? 1.0f : 0.0f) - falsetto) * 0.08f;

        const float ten = p.tension;
        for (int h = 0; h < used; ++h) {
            const double freq = (h + 1) * outHz;
            float v = amax * std::pow(a[h] / amax, 1.0f + 0.3f * p.synth);       // vogais mais "desenhadas"
            v *= std::pow((float)std::max(1.0, std::min(8.0, freq / 800.0)), 0.6f * brightNow);
            v *= (h % 2 == 1) ? 1.0f - 0.7f * std::max(0.0f, p.timbre) : 1.0f + 0.5f * std::min(0.0f, p.timbre);
            if (ten != 0) {                                                       // tensao: inclinacao do timbre
                v *= std::pow((float)std::max(0.5, std::min(8.0, freq / 1000.0)), 0.6f * ten);
                const float x = (float)((freq - 3000.0) / 900.0);
                if (ten > 0) v *= 1.0f + 1.0f * ten * std::exp(-x * x);            // "formante do cantor"
                else if (h == 0) v *= 1.0f - 0.8f * ten;                           // voz relaxada: mais fundamental
            }
            a[h] = v; ss += v * v;
        }
        const float scale = ss > 0 ? std::sqrt(2.0f * pw / ss) : 0.0f;           // mantem a energia da voz original
        const float follow = was ? 1.0f - std::sqrt(0.3f + 0.3f * p.synth) : 1.0f;   // vogais estaveis
        activeH = 0;
        for (int h = 0; h < kMaxH; ++h) {
            target[h] += ((h < used ? a[h] * scale : 0.0f) - target[h]) * follow;
            if (target[h] < 1.0e-7f) target[h] = 0;
            if (!was) amp[h] = 0;
            if (amp[h] != 0 && std::abs(amp[h]) < 1.0e-7f) amp[h] = 0;
            step[h] = (target[h] - amp[h]) / hop;                                  // rampa sem degraus
            if (amp[h] != 0 || target[h] != 0) activeH = h + 1;
        }
        ampLeft = hop;
    }

    double sr = 44100, theta = 0, subPhase = 0, vibPhase = 0, outHz = 110, hzNow = 110, hzRatio = 1;
    int N = 2048, hop = 128, pos = 0, count = 0, hold = 0, activeH = 0, ampLeft = 0, rampLeft = 0;
    bool voiced = false;
    PitchTracker tracker;
    Envelope envelope;
    Whisper whisper;
    Biquad hp1, hp2;
    std::vector<float> ring, hpRing, frame;
    float amp[kMaxH] = {}, step[kMaxH] = {}, target[kMaxH] = {}, cosPh[kMaxH] = {}, sinPh[kMaxH] = {};
    float hist[3] = {}, f0 = 0, note = -1, heldNote = -1, prevNote = -1, corr = 0, smooth = 0, settle = 0, noteAge = 0,
          lastMidi = 0, slow = 0, glidePos = 0, glideVel = 0, onsetAge = 0;
    float voiceGain = 0, air = 0, airTarget = 0, noisiness = 0, apGate = 0, apTarget = 0, vocLp = 0,
          wh = 0, whWant = 0, whCount = 0, sinceVoiced = 10, grit = 0, gritTarget = 0, satPrev = 0,
          falsetto = 0, dynTension = 0, flip = 0, vibAmt = 0, avgDb = -100,
          inPeak = 0, limit = 1, lastDb = 1.0e9f, outGain = 1;
    float vg = 0, airUp = 0, airDown = 0, gritCoef = 0, whUp = 0, whDown = 0, limAtt = 0, limRel = 0,
          lpk = 0, release = 0, flipDecay = 0;
};
} // namespace loid
