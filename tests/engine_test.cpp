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
    return failures;
}
