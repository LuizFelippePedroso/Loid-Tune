// Teste com vozes artificiais (grave, media e aguda): o tom de saida bate na nota?
#include "../Source/Engine.h"
#include <cstdio>

int main() {
    int failures = 0;
    for (double sr : { 44100.0, 48000.0, 96000.0 })
        for (double hz : { 85.0, 114.0, 226.0, 450.0 }) {
            loid::Engine e;
            e.prepare(sr);
            e.p.scale = 0; e.p.speed = 0; e.p.humanize = 0;
            double peak = 0, energy = 0;
            const int total = (int)sr;
            for (int i = 0; i < total; ++i) {
                double x = 0;
                for (int h = 1; h <= 12; ++h) x += std::sin(2 * loid::kPi * hz * h * i / sr) / h;
                const float y = e.process((float)(0.2 * x));
                if (i > total / 2) { energy += y * y; peak = std::max(peak, (double)std::abs(y)); }
            }
            const double midi = 69 + 12 * std::log2(hz / 440.0);
            const double want = 440 * std::pow(2.0, (std::round(midi) - 69) / 12.0);
            const double rms = std::sqrt(energy / (total / 2));
            const bool ok = std::abs(e.outputHz() - want) < want * 0.005 && rms > 0.03 && peak < 1.5;
            std::printf("sr=%6.0f in=%5.1f out=%6.2f want=%6.2f rms=%.3f peak=%.2f %s\n",
                        sr, hz, e.outputHz(), want, rms, peak, ok ? "OK" : "FALHOU");
            failures += !ok;
        }
    // voz "real": vibrato de +-30 cents + ruido, com silencio antes. Nao pode deslizar nem pular oitava.
    for (double sr : { 44100.0, 48000.0 }) {
        loid::Engine e; e.prepare(sr); e.p.scale = 1; e.p.speed = 10; e.p.humanize = 0;
        unsigned seed = 1; double ph = 0, worst = 0, atOnset = 0; bool seen = false;
        const double want = 196.0;                       // G3, na escala de C maior
        for (int i = 0; i < (int)(sr * 1.2); ++i) {
            double x = 0;
            if (i > sr * 0.4) {
                const double f = 200.0 * std::pow(2.0, 0.3 / 12 * std::sin(2 * loid::kPi * 5.5 * i / sr));
                ph += 2 * loid::kPi * f / sr;
                for (int h = 1; h <= 12; ++h) x += std::sin(h * ph) / h;
                seed = seed * 1664525u + 1013904223u; x += 0.05 * ((seed >> 8) / 8388608.0 - 1);
            }
            e.process((float)(0.2 * x));
            if (e.detectedHz() > 0 && !seen) { seen = true; atOnset = e.outputHz(); }
            if (i > sr * 0.7) worst = std::max(worst, std::abs(std::log2(e.outputHz() / want)) * 1200);
        }
        const bool ok = seen && std::abs(atOnset - want) < want * 0.012 && worst < 15;
        std::printf("voz real sr=%.0f: no inicio=%.2f Hz, pior desvio=%.1f cents %s\n", sr, atOnset, worst, ok ? "OK" : "FALHOU");
        failures += !ok;
    }
    return failures;
}
