// Testes com vozes artificiais: o tom de saida bate na nota? O plugin soma ruido? Pula de oitava?
#include "../Source/Engine.h"
#include <cstdio>
#include <functional>
#include <string>
#include <vector>
#include <limits>

namespace {
constexpr double SR = 44100.0;
const double VOGAL_M[3][2] = { { 730, 80 }, { 1090, 90 }, { 2440, 120 } };    // "a" masculino
const double VOGAL_F[3][2] = { { 850, 90 }, { 1220, 110 }, { 2810, 160 } };   // "a" feminino (reforca o 2o harmonico)

// voz artificial limpa: harmonicos com o "formato" de uma vogal; f(t) = tom em Hz (0 = silencio)
std::vector<float> voz(double segundos, const double (*formantes)[2], const std::function<double(double)>& f) {
    std::vector<float> x((size_t)(segundos * SR));
    double fase = 0, pico = 1e-9;
    for (size_t i = 0; i < x.size(); ++i) {
        const double hz = f(i / SR);
        if (hz <= 0) continue;
        fase += 2 * loid::kPi * hz / SR;
        double v = 0;
        for (int k = 1; k * hz < 10000; ++k) {
            double g = 1.0 / k;
            for (int j = 0; j < 3; ++j) {
                const double F = formantes[j][0], B = formantes[j][1], w = k * hz;
                g *= (F * F + B * B / 4) / std::sqrt(((w - F) * (w - F) + B * B / 4) * ((w + F) * (w + F) + B * B / 4));
            }
            v += g * std::cos(k * fase);
        }
        x[i] = (float)v; pico = std::max(pico, std::abs(v));
    }
    for (auto& v : x) v = (float)(0.3 * v / pico);
    return x;
}

// processa e devolve a saida ja sem o atraso do plugin
std::vector<float> roda(loid::Engine& e, const std::vector<float>& x, std::function<void(size_t)> cada = {}) {
    const size_t lat = (size_t)e.latency();
    std::vector<float> y(x.size());
    for (size_t i = 0; i < x.size() + lat; ++i) {
        const float s = e.process(i < x.size() ? x[i] : 0.0f);
        if (i >= lat) y[i - lat] = s;
        if (cada && i < x.size()) cada(i);
    }
    return y;
}

// quantos dB a saida tem de "harmonicos limpos" acima de todo o resto (ruido, chiado, zumbido)
double limpeza(const std::vector<float>& y, double f0, double ini, double fim) {
    const size_t a = (size_t)(ini * SR), L = (size_t)((fim - ini) * SR);
    std::vector<double> w(L), fit(L, 0.0);
    double sw = 0;
    for (size_t n = 0; n < L; ++n) { w[n] = 0.5 - 0.5 * std::cos(2 * loid::kPi * n / L); sw += w[n]; }
    for (int k = 1; k * f0 < 16000; ++k) {
        double c = 0, s = 0;
        for (size_t n = 0; n < L; ++n) { const double p = 2 * loid::kPi * k * f0 * n / SR; c += w[n] * y[a + n] * std::cos(p); s += w[n] * y[a + n] * std::sin(p); }
        c *= 2 / sw; s *= 2 / sw;
        for (size_t n = 0; n < L; ++n) { const double p = 2 * loid::kPi * k * f0 * n / SR; fit[n] += c * std::cos(p) + s * std::sin(p); }
    }
    double sinal = 0, resto = 0;
    for (size_t n = 0; n < L; ++n) { sinal += w[n] * fit[n] * fit[n]; const double r = y[a + n] - fit[n]; resto += w[n] * r * r; }
    return 10 * std::log10(sinal / (resto + 1e-30));
}

double agudos(const std::vector<float>& v, double ini, double fim) {          // energia dos agudos (diferenca)
    double e = 0;
    for (size_t i = (size_t)(ini * SR) + 1; i < (size_t)(fim * SR); ++i) { const double d = v[i] - v[i - 1]; e += d * d; }
    return e;
}

int confere(const char* nome, bool ok, double valor) {
    std::printf("%-52s %9.2f  %s\n", nome, valor, ok ? "OK" : "FALHOU");
    return ok ? 0 : 1;
}

loid::Engine novo(int scale = 0, float speed = 0) {
    loid::Engine e; e.prepare(SR); e.p.scale = scale; e.p.speed = speed; e.p.humanize = 0; e.p.formant = 1;
    return e;
}

int testesNovos() {
    int falhas = 0;
    // 1) o plugin nao pode somar ruido a uma voz limpa, afinada ou nao
    struct Caso { const char* nome; double hz; const double (*v)[2]; };
    for (const Caso& c : { Caso { "limpeza grave 110 Hz (dB)", 110, VOGAL_M }, Caso { "limpeza feminina 261 Hz", 261.63, VOGAL_F },
                           Caso { "limpeza feminina 440 Hz", 440, VOGAL_F }, Caso { "limpeza desafinada 230 Hz", 230, VOGAL_M },
                           Caso { "limpeza desafinada 452 Hz", 452, VOGAL_F } }) {
        auto e = novo();
        double f0 = 0;                                          // tom de saida no meio do trecho
        auto y = roda(e, voz(1.8, c.v, [&](double) { return c.hz; }), [&](size_t i) { if (i == (size_t)(1.1 * SR)) f0 = e.outputHz(); });
        const double db = limpeza(y, f0, 0.6, 1.6);
        falhas += confere(c.nome, db > 40, db);
    }
    // 2) vogal que reforca o 2o harmonico nao pode fazer o tom pular uma oitava
    for (double hz : { 370.0, 440.0, 494.0 }) {
        auto e = novo();
        double pior = 0;
        roda(e, voz(1.2, VOGAL_F, [&](double) { return hz; }), [&](size_t i) {
            if (i > SR * 0.2) pior = std::max(pior, std::abs(1200 * std::log2(std::max(1.0f, e.detectedHz()) / hz))); });
        falhas += confere(("erro de tom em voz aguda (cents) " + std::to_string((int)hz)).c_str(), pior < 50, pior);
    }
    // 3) ataque de nota aguda: sem "pio" uma oitava acima e sem o inicio fraco
    {
        auto x = voz(0.8, VOGAL_F, [](double t) { return t < 0.3 ? 0.0 : 452.0; });
        auto e = novo();
        double pior = 0;
        auto y = roda(e, x, [&](size_t) { if (e.detectedHz() > 0) pior = std::max(pior, std::abs(1200 * std::log2(e.detectedHz() / 452.0))); });
        double in = 0, out = 0;
        for (size_t i = (size_t)(0.3 * SR); i < (size_t)(0.32 * SR); ++i) { in += x[i] * x[i]; out += y[i] * y[i]; }
        falhas += confere("ataque: pior erro de tom (cents)", pior < 60, pior);
        falhas += confere("ataque: volume dos primeiros 20 ms vs original (dB)", 10 * std::log10(out / in) > -4, 10 * std::log10(out / in));
    }
    // 4) respiro logo depois de cantar continua natural (sem chiado somado)
    {
        auto x = voz(1.0, VOGAL_M, [](double t) { return t < 0.6 ? 220.0 : 0.0; });
        unsigned seed = 7; float lp = 0;
        for (size_t i = (size_t)(0.65 * SR); i < (size_t)(0.9 * SR); ++i) {
            seed = seed * 1664525u + 1013904223u; lp += 0.3f * ((seed >> 8) / 8388608.0f - 1.0f - lp); x[i] = 0.02f * lp;
        }
        auto e = novo(0, 15);
        auto y = roda(e, x);
        const double ganho = 10 * std::log10(agudos(y, 0.68, 0.88) / agudos(x, 0.68, 0.88));
        falhas += confere("agudos no respiro, saida vs entrada (dB)", ganho < 3, ganho);
    }
    // 5) silencio entra, silencio sai; e um valor invalido vindo do host nao quebra nada
    {
        auto e = novo();
        std::vector<float> x(8000, 0.0f);
        x[100] = std::numeric_limits<float>::quiet_NaN(); x[200] = std::numeric_limits<float>::infinity();
        double pico = 0;
        for (float v : roda(e, x)) pico = std::isfinite(v) ? std::max(pico, (double)std::abs(v)) : 1.0;
        falhas += confere("silencio: pico da saida", pico < 1e-4, pico);
    }
    // 6) controles novos
    {
        const double hz = 220 * std::pow(2.0, 0.45 / 12);          // quase no meio entre La e La#
        auto a = novo(); roda(a, voz(0.8, VOGAL_M, [&](double) { return hz; }));
        auto b = novo(); b.p.flex = 1; roda(b, voz(0.8, VOGAL_M, [&](double) { return hz; }));
        falhas += confere("Flex 0 corrige ate a nota (Hz)", std::abs(a.outputHz() - 220) < 1, a.outputHz());
        falhas += confere("Flex 100 deixa o desvio grande em paz (Hz)", std::abs(b.outputHz() - hz) < 2, b.outputHz());
        for (float keep : { 0.0f, 1.0f }) {
            auto e = novo(); e.p.keepVibrato = keep;
            double mn = 1e9, mx = 0;
            roda(e, voz(1.5, VOGAL_M, [](double t) { return 220 * std::pow(2.0, 0.5 / 12 * std::sin(2 * loid::kPi * 5.5 * t)); }),
                 [&](size_t i) { if (i > SR * 0.5) { mn = std::min(mn, (double)e.outputHz()); mx = std::max(mx, (double)e.outputHz()); } });
            const double faixa = 1200 * std::log2(mx / mn);
            falhas += confere(keep > 0 ? "Manter vibrato 100: oscilacao (cents)" : "Manter vibrato 0: oscilacao (cents)", keep > 0 ? faixa > 60 : faixa < 10, faixa);
        }
        auto g = novo(); g.p.glide = 150;
        double meio = 0;
        roda(g, voz(1.4, VOGAL_M, [](double t) { return t < 0.7 ? 220.0 : 329.63; }), [&](size_t i) { if (i == (size_t)(0.76 * SR)) meio = g.outputHz(); });
        falhas += confere("Portamento: a meio caminho 40 ms depois (Hz)", meio > 225 && meio < 320, meio);
        falhas += confere("Portamento: chega na nota (Hz)", std::abs(g.outputHz() - 329.63) < 2, g.outputHz());
        auto r = novo(); r.p.breath = 1;
        auto yr = roda(r, voz(1.8, VOGAL_M, [](double) { return 220.0; }));
        const double db = limpeza(yr, 220, 0.6, 1.6);
        falhas += confere("Breath 100 adiciona ar de proposito (limpeza dB)", db < 35, db);
        double brilho[2];
        for (int i = 0; i < 2; ++i) {
            auto t = novo(); t.p.tension = i ? 1.0f : -1.0f;
            auto y = roda(t, voz(1.0, VOGAL_M, [](double) { return 220.0; }));
            double tot = 0; for (size_t n = SR / 2; n < y.size() - 100; ++n) tot += y[n] * y[n];
            brilho[i] = agudos(y, 0.5, 0.99) / tot;
        }
        falhas += confere("Tensao +100 mais brilhante que -100 (razao)", brilho[1] > 1.5 * brilho[0], brilho[1] / brilho[0]);
    }
    return falhas;
}
}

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
    failures += testesNovos();
    std::printf("falhas: %d\n", failures);
    return failures;
}
