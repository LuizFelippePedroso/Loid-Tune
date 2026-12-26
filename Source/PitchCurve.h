// Curva de afinacao: escolhe a nota, separa o vibrato, aplica Retune/Humanize/Flex e faz a troca de nota
// em curva (o "portamento" do Vocaloid). Trabalha quadro a quadro, com kLook quadros de antecipacao.
// Ideias e trechos vindos de:
//   SnapTune (NicoFerni, AGPL-3.0): escolha de nota com histerese, correcao suavizada, troca em curva,
//     notas curtas ignoradas e o rastreador de vibrato (VibratoTracker.h);
//   Flayr Tune (FlayrLabs, AGPL-3.0): formula de Flex e Humanize;
//   Cantor (MIT/Apache-2.0): duracao do portamento pelo intervalo, overshoot e vibrato com atraso.
#pragma once
#include "Notes.h"
#include "Params.h"
#include "VibratoTracker.h"
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace loid {

struct CurveInput {
    bool voiced = false;
    bool coast = false;   // tom mantido num trecho dificil (grito, drive, muito ar)
    float midi = 0;
};
struct CurveOutput {
    bool voiced = false, coast = false;
    float in = 0;         // tom da sua voz (MIDI)
    float out = 0;        // tom que vai ser cantado (MIDI)
    float target = -1;    // nota alvo (MIDI)
};

class PitchCurve {
public:
    static constexpr int kLook = 2;      // quadros de antecipacao

    void prepare(double hopSeconds) { hop = (float)hopSeconds; vib.prepare(hopSeconds); reset(); }

    void reset() {
        vib.reset();
        for (auto& q : line) q = CurveInput{};
        head = 0; count = 0; target = held = previous = -1; wasVoiced = false; settle = 0;
        corr = offset = vel = omega = noteAge = vibPhase = choice = lastRef = lastCentre = age = 0;
        zeta = 0.7f; gap = 10.0f;
    }

    // recebe o quadro mais novo e devolve o resultado do quadro kLook atras
    CurveOutput push(const CurveInput& in, const Params& p) {
        line[head] = in;
        head = (head + 1) % kSize;
        const int64_t index = count++ - kLook;
        const CurveInput &prev = at(kLook + 1), &x = at(kLook), &next = at(kLook - 1), &next2 = at(0);
        CurveOutput o;
        if (!x.voiced) {
            wasVoiced = false;
            gap += hop;
            if (gap > 0.12f) { target = -1; held = -1; vib.reset(); offset = vel = 0; }
            advanceGlide();
            return o;
        }
        float midi = x.midi;
        if (prev.voiced && next.voiced)                                   // mediana de 3 contra leituras soltas
            midi = std::max(std::min(prev.midi, x.midi), std::min(std::max(prev.midi, x.midi), next.midi));
        // consoante curta no meio da frase nao conta como nota nova
        const bool onset = !wasVoiced && !(target >= 0 && gap < 0.08f);
        // comeco de nota exige 3 quadros seguidos com voz (ruido e sussurro nao viram notas soltas)
        if (!wasVoiced && !(next.voiced && next2.voiced)) { gap += hop; advanceGlide(); return o; }
        wasVoiced = true;
        gap = 0;
        if (onset) {
            vib.reset();
            noteAge = vibPhase = offset = vel = age = 0;
            choice = midi; lastCentre = midi;
            target = previous = -1; settle = 0;
        }
        age += hop;
        VibratoTracker::Output v;
        v.centre = x.coast ? lastCentre : midi;
        const int mask = p.mask >= 0 ? p.mask : makeMask(p.key, p.scale);
        if (!x.coast) v = vib.push(midi, index, mask);
        const float centre = v.centre;
        // a nota e escolhida numa media de ~30 ms (o tremor natural da voz nao fica trocando de nota);
        // saltos grandes e o comeco da frase passam direto
        if (age < 0.04f || std::abs(midi - choice) > 1.3f) choice = midi;
        else choice += (midi - choice) * (1.0f - std::exp(-hop / 0.03f));
        const float pick = v.locked ? centre : choice;

        // no ataque (primeiros 50 ms) a medida ainda esta assentando: a nota fica livre, sem histerese
        const bool settling = age < 0.05f;
        int cand = chooseTargetNote(pick, mask, settling ? -1 : target, 0.3f);
        // ...mas quando a voz pousa firme no meio de outra nota, troca logo
        const int landing = nearestAllowedNote(midi, mask);
        if (!v.locked && target >= 0 && landing != target && std::abs(midi - landing) < 0.25f) ++settle;
        else settle = 0;
        if (settle >= 7) { cand = landing; choice = midi; }
        // sem vai-e-volta: voltar logo para a nota anterior exige ir bem na direcao dela
        if (cand != target && cand == previous && noteAge < 0.12f && std::abs(pick - target) < 0.8f) cand = target;
        if (onset && next.voiced && next2.voiced && std::abs(next2.midi - midi) > 0.4f) {
            const int a = nearestAllowedNote(next.midi, mask), b = nearestAllowedNote(next2.midi, mask);
            if (a == b) cand = a;                                         // o ataque ainda esta chegando na nota
        }
        // notas de passagem curtissimas (escorregada, scoop) nao trocam a nota
        if (!onset && target >= 0 && cand != target && !v.locked && next.voiced && next2.voiced
            && chooseTargetNote(next2.midi, mask, cand, 0.15f) == target)
            cand = target;
        if (p.hold) { if (held < 0) held = cand; cand = held; }
        else held = -1;

        // referencia da correcao: com Keep Vibrato, o vibrato natural separado continua na saida
        const float natural = v.locked ? midi - centre : 0.0f;
        const float ref = midi - clamp01(p.keepVibrato) * natural;
        float wanted = (float)cand - ref;
        if (p.flex > 0.001f) {                                            // Flex: longe da nota, corrige menos
            const float away = std::abs(centre - (float)cand), outer = 0.05f + (1.0f - p.flex) * 1.1f, inner = 0.4f * outer;
            wanted *= clamp01((outer - away) / (outer - inner));
        }
        const float sustain = clamp01((noteAge - 0.12f) / 0.4f);          // Humanize: relaxa nas notas longas
        const float tau = (std::max(0.0f, p.speed) + p.humanize * 200.0f * sustain) / 3.0f;     // ms
        const float alpha = tau < 0.2f ? 1.0f : 1.0f - std::exp(-hop * 1000.0f / tau);
        if (onset || (settling && cand != target)) {
            corr = wanted;
        } else if (target >= 0 && cand != target) {
            noteAge = 0;
            previous = target;
            if (p.glide > 0.5f) {                                          // vai em curva ate a nota nova
                corr += ((float)cand - ref) - ((float)target - lastRef);   // sem salto na saida
                startGlide((float)(cand - target), p.glide);
            }
        }
        target = cand;
        corr += (wanted - corr) * alpha;
        advanceGlide();
        float out = midi + corr + offset;

        noteAge += hop;
        if (p.vibrato > 0.001f) {                      // vibrato sintetico: comeca atrasado e entra aos poucos
            const float env = clamp01((noteAge - 0.22f) / 0.3f);
            vibPhase += 6.2831853f * p.vibRate * hop;
            if (vibPhase > 6.2831853f) vibPhase -= 6.2831853f;
            out += p.vibrato * 0.5f * env * std::sin(vibPhase);
        }
        lastRef = ref;
        lastCentre = centre;
        o.voiced = true;
        o.coast = x.coast;
        o.in = midi;
        o.target = target + p.transpose;
        o.out = out + p.transpose;
        return o;
    }

private:
    static constexpr int kSize = 8;
    static float clamp01(float v) { return std::max(0.0f, std::min(1.0f, v)); }
    const CurveInput& at(int back) const { return line[(head - 1 - back + 2 * kSize) % kSize]; }

    // portamento: a saida comeca na nota antiga e chega na nova passando um pouquinho (ate ~45 cents)
    void startGlide(float interval, float ms) {
        offset -= interval;
        const float a = std::abs(interval);
        const float seconds = ms * 0.001f * std::min(1.6f, std::max(0.8f, 0.7f + 0.1f * a));
        const float over = std::min(0.07f, 0.45f / std::max(1.0f, a));
        const float l = std::log(over);
        zeta = -l / std::sqrt(9.8696044f + l * l);
        omega = 4.3f / std::max(0.01f, seconds);
    }
    void advanceGlide() {
        if (offset == 0 && vel == 0) return;
        if (omega <= 0) { offset = vel = 0; return; }
        const float wd = omega * std::sqrt(1.0f - zeta * zeta), e = std::exp(-zeta * omega * hop);
        const float c = std::cos(wd * hop), s = std::sin(wd * hop);
        const float x = e * (offset * c + (vel + zeta * omega * offset) / wd * s);
        const float dx = e * (vel * c - (omega * omega * offset + zeta * omega * vel) / wd * s);
        offset = x; vel = dx;
        if (std::abs(offset) < 0.002f && std::abs(vel) < 0.05f) offset = vel = 0;
    }

    VibratoTracker vib;
    CurveInput line[kSize];
    int head = 0, target = -1, held = -1, previous = -1, settle = 0;
    int64_t count = 0;
    bool wasVoiced = false;
    float hop = 0.004f, corr = 0, offset = 0, vel = 0, omega = 0, zeta = 0.7f, noteAge = 0, vibPhase = 0,
          choice = 0, lastRef = 0, lastCentre = 0, gap = 10.0f, age = 0;
};
} // namespace loid
