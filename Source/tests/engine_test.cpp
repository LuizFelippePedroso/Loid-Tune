// Testes com vozes artificiais. O tom e medido no AUDIO de saida (nao no que o motor diz), e tambem se
// verifica: oitava, drive, sussurro, silencio, volume, presets, e que o audio nao aloca memoria.
#include "../Source/Engine.h"
#include "../Source/Presets.h"
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <limits>
#include <new>
#include <string>
#include <vector>

// conta alocacoes para garantir que process() nunca aloca (causa classica de estalos na DAW)
static long alocacoes = 0;
static bool contando = false;
void* operator new(std::size_t n) { if (contando) ++alocacoes; if (void* p = std::malloc(n ? n : 1)) return p; throw std::bad_alloc(); }
void* operator new[](std::size_t n) { return operator new(n); }
void operator delete(void* p) noexcept { std::free(p); }
void operator delete[](void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }
void operator delete[](void* p, std::size_t) noexcept { std::free(p); }

namespace {
double SR = 44100.0;
int falhas = 0;
const double VOGAL_M[3][2] = { { 730, 80 }, { 1090, 90 }, { 2440, 120 } };    // "a" masculino
const double VOGAL_F[3][2] = { { 850, 90 }, { 1220, 110 }, { 2810, 160 } };   // "a" feminino (reforca o 2o harmonico)
const double VOGAL_O[3][2] = { { 500, 70 }, { 900, 100 }, { 2500, 160 } };

void confere(const std::string& nome, bool ok, double valor) {
    std::printf("%-58s %9.2f  %s\n", nome.c_str(), valor, ok ? "OK" : "FALHOU");
    falhas += !ok;
}

// voz artificial: harmonicos com o "formato" de uma vogal; f(t) = tom em Hz (0 = silencio);
// drive(t) enfraquece um pulso sim, outro nao (sub-tom, como num drive/growl)
std::vector<float> voz(double segundos, const double (*formantes)[2], const std::function<double(double)>& f,
                       const std::function<double(double)>& drive = {}) {
    std::vector<float> x((size_t)(segundos * SR));
    double fase = 0, pico = 1e-9;
    for (size_t i = 0; i < x.size(); ++i) {
        const double hz = f(i / SR);
        if (hz <= 0) continue;
        fase += 2 * loid::kPi * hz / SR;
        const double d = drive ? drive(i / SR) : 0.0;
        double v = 0;
        for (int k = 1; k * hz * 0.5 < 8000; ++k) {
            const double w = 0.5 * k * hz;                       // meias frequencias = sub-tom
            double g = (k % 2 == 0) ? 2.0 / k : d * 2.0 / k;
            if (g == 0) continue;
            for (int j = 0; j < 3; ++j) {
                const double F = formantes[j][0], B = formantes[j][1];
                g *= (F * F + B * B / 4) / std::sqrt(((w - F) * (w - F) + B * B / 4) * ((w + F) * (w + F) + B * B / 4));
            }
            v += g * std::cos(0.5 * k * fase);
        }
        x[i] = (float)v; pico = std::max(pico, std::abs(v));
    }
    for (auto& v : x) v = (float)(0.3 * v / pico);
    return x;
}

std::vector<float> ruido(size_t n, double nivel, unsigned seed = 7) {
    std::vector<float> x(n);
    for (auto& v : x) { seed = seed * 1664525u + 1013904223u; v = (float)(nivel * ((seed >> 8) / 8388608.0 - 1.0)); }
    return x;
}

// processa e devolve a saida ja sem o atraso do plugin
std::vector<float> roda(loid::Engine& e, const std::vector<float>& x, const std::function<void(size_t)>& cada = {}) {
    const size_t lat = (size_t)e.latency();
    std::vector<float> y(x.size());
    for (size_t i = 0; i < x.size() + lat; ++i) {
        const float in = i < x.size() ? x[i] : 0.0f;
        contando = true;
        const float s = e.process(in);
        contando = false;
        if (i >= lat) y[i - lat] = s;
        if (cada && i < x.size()) cada(i);
    }
    return y;
}

loid::Engine novo(int scale = 0, float speed = 0) {
    loid::Engine e; e.prepare(SR); e.p.scale = scale; e.p.speed = speed; e.p.humanize = 0;
    return e;
}

double rms(const std::vector<float>& v, double ini, double fim) {
    double e = 0; size_t a = (size_t)(ini * SR), b = std::min(v.size(), (size_t)(fim * SR));
    for (size_t i = a; i < b; ++i) e += (double)v[i] * v[i];
    return std::sqrt(e / std::max<size_t>(1, b - a));
}

// tom medido no audio (autocorrelacao; refinado em 8 periodos para precisao de cents)
double tomMedido(const std::vector<float>& y, double ini, double fim) {
    const size_t a = (size_t)(ini * SR), n = (size_t)((fim - ini) * SR);
    auto r = [&](int lag) {
        double s = 0, p = 0, q = 0;
        for (size_t i = 0; i + lag < n; ++i) { const double u = y[a + i], w = y[a + i + lag]; s += u * w; p += u * u; q += w * w; }
        return s / std::sqrt(p * q + 1e-30);
    };
    const int lo = (int)(SR / 1100), hi = (int)(SR / 60);
    std::vector<double> c(hi + 2, 0.0);
    double best = 0;
    for (int lag = lo - 1; lag <= hi + 1; ++lag) { c[lag] = r(lag); best = std::max(best, c[lag]); }
    int tau = 0;
    for (int lag = lo; lag <= hi; ++lag)
        if (c[lag] > 0.9 * best && c[lag] >= c[lag - 1] && c[lag] >= c[lag + 1]) { tau = lag; break; }
    if (!tau) return 0;
    const int k = 8, mid = tau * k;
    int pk = mid; double v = -2;
    for (int lag = mid - tau / 3; lag <= mid + tau / 3; ++lag) { const double z = r(lag); if (z > v) { v = z; pk = lag; } }
    const double ym = r(pk - 1), yp = r(pk + 1), den = ym - 2 * v + yp;
    const double frac = std::abs(den) > 1e-12 ? 0.5 * (ym - yp) / den : 0.0;
    return SR * k / (pk + frac);
}
double cents(double a, double b) { return 1200 * std::log2(std::max(1e-9, a) / b); }

// quantos dB de harmonicos "limpos" (no tom f0) a saida tem acima de todo o resto
double limpeza(const std::vector<float>& y, double f0, double ini, double fim) {
    const size_t a = (size_t)(ini * SR), L = (size_t)((fim - ini) * SR);
    std::vector<double> w(L), fit(L, 0.0);
    double sw = 0;
    for (size_t n = 0; n < L; ++n) { w[n] = 0.5 - 0.5 * std::cos(2 * loid::kPi * n / L); sw += w[n]; }
    for (int k = 1; k * f0 < 12000; ++k) {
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

// espectro medio em dB (para comparar presets)
std::vector<double> espectro(const std::vector<float>& y, double ini, double fim) {
    const int N = 2048;
    loid::RealFFT fft; fft.init(N);
    std::vector<float> buf(N), re(N / 2 + 1), im(N / 2 + 1);
    std::vector<double> acc(N / 2 + 1, 0.0);
    int quadros = 0;
    for (size_t p = (size_t)(ini * SR); p + N < (size_t)(fim * SR); p += N / 4, ++quadros) {
        for (int n = 0; n < N; ++n) buf[n] = y[p + n] * (float)(0.5 - 0.5 * std::cos(2 * loid::kPi * n / N));
        fft.forward(buf.data(), re.data(), im.data());
        for (int k = 0; k <= N / 2; ++k) acc[k] += re[k] * re[k] + im[k] * im[k];
    }
    std::vector<double> db;
    double media = 0;
    for (int k = (int)(100 * N / SR); k < (int)(8000 * N / SR); ++k) { db.push_back(10 * std::log10(acc[k] / quadros + 1e-12)); media += db.back(); }
    for (auto& v : db) v -= media / db.size();
    return db;
}

void testeFFT() {
    const int N = 512;
    loid::RealFFT fft; fft.init(N);
    auto x = ruido(N, 1.0, 3);
    std::vector<float> re(N / 2 + 1), im(N / 2 + 1), y(N);
    fft.forward(x.data(), re.data(), im.data());
    double erro = 0;
    for (int k = 0; k <= N / 2; ++k) {
        double a = 0, b = 0;
        for (int n = 0; n < N; ++n) { a += x[n] * std::cos(2 * loid::kPi * k * n / N); b -= x[n] * std::sin(2 * loid::kPi * k * n / N); }
        erro = std::max({ erro, std::abs(a - re[k]), std::abs(b - im[k]) });
    }
    fft.inverse(re.data(), im.data(), y.data());
    for (int n = 0; n < N; ++n) erro = std::max(erro, (double)std::abs(y[n] - x[n]));
    confere("FFT: erro maximo contra a conta direta", erro < 1e-3, erro);
}

void testeAfinacao() {
    // tom desafinado entra, a nota certa sai (medida no audio), em varias taxas de amostragem
    for (double sr : { 44100.0, 48000.0, 96000.0 }) {
        SR = sr;
        for (double hz : { 87.0, 114.0, 226.0, 452.0, 700.0 }) {
            auto e = novo();
            auto y = roda(e, voz(1.4, VOGAL_M, [&](double) { return hz; }));
            const double quero = 440 * std::pow(2.0, std::round(12 * std::log2(hz / 440.0)) / 12.0);
            const double erro = cents(tomMedido(y, 0.6, 1.2), quero);
            confere("afinacao sr=" + std::to_string((int)sr) + " in=" + std::to_string((int)hz) + " (cents)", std::abs(erro) < 8, erro);
        }
    }
    SR = 44100;
    // voz "real": vibrato + ruido, na escala de C maior, com silencio antes
    auto e = novo(1, 10);
    auto x = voz(1.6, VOGAL_M, [](double t) { return t < 0.4 ? 0.0 : 200.0 * std::pow(2.0, 0.3 / 12 * std::sin(2 * loid::kPi * 5.5 * t)); });
    auto n = ruido(x.size(), 0.01);
    for (size_t i = (size_t)(0.4 * SR); i < x.size(); ++i) x[i] += n[i];
    auto y = roda(e, x);
    const double erro = cents(tomMedido(y, 0.7, 1.5), 196.0);
    confere("voz com vibrato e ruido em C maior: G3 (cents)", std::abs(erro) < 10, erro);
}

void testeOitavaEDrive() {
    for (double hz : { 370.0, 440.0, 494.0 }) {
        auto e = novo();
        double pior = 0;
        roda(e, voz(1.2, VOGAL_F, [&](double) { return hz; }), [&](size_t i) {
            if (i > SR * 0.2) pior = std::max(pior, std::abs(cents(e.detectedHz(), hz))); });
        confere("vogal aguda " + std::to_string((int)hz) + " Hz: pior erro de tom (cents)", pior < 50, pior);
    }
    {   // nota limpa e, no meio, entra drive (sub-tom): o tom nao pode cair uma oitava
        auto e = novo();
        double fora = 0, total = 0;
        roda(e, voz(1.6, VOGAL_M, [](double) { return 200.0; }, [](double t) { return t < 0.8 ? 0.0 : 0.45; }), [&](size_t i) {
            if (i > SR * 1.0 && i < SR * 1.55) { ++total; fora += std::abs(cents(e.detectedHz(), 200)) > 60; } });
        confere("drive no meio da nota: tempo fora do tom (%)", fora / total < 0.02, 100 * fora / total);
    }
    {   // salto de oitava de verdade (yodel) tem de ser seguido
        auto e = novo();
        auto x = voz(1.6, VOGAL_O, [](double t) { return std::fmod(t, 0.8) < 0.4 ? 220.0 : 440.0; });
        auto y = roda(e, x);
        const double a = cents(tomMedido(y, 0.45, 0.75), 440), b = cents(tomMedido(y, 1.25, 1.55), 440);
        confere("salto 220->440: segue (cents)", std::abs(a) < 20 && std::abs(b) < 20, std::max(std::abs(a), std::abs(b)));
    }
}

void testeAtaqueRespiroSussurro() {
    {   // ataque de nota aguda: sem "pio" uma oitava acima e sem inicio fraco
        auto x = voz(0.8, VOGAL_F, [](double t) { return t < 0.3 ? 0.0 : 452.0; });
        auto e = novo();
        double pior = 0;
        auto y = roda(e, x, [&](size_t) { if (e.detectedHz() > 0) pior = std::max(pior, std::abs(cents(e.detectedHz(), 452))); });
        confere("ataque: pior erro de tom (cents)", pior < 60, pior);
        const double db = 20 * std::log10(rms(y, 0.3, 0.33) / rms(x, 0.3, 0.33));
        confere("ataque: volume dos primeiros 30 ms vs original (dB)", db > -5 && db < 4, db);
    }
    {   // respiro logo depois de cantar: sem chiado somado
        auto x = voz(1.0, VOGAL_M, [](double t) { return t < 0.6 ? 220.0 : 0.0; });
        auto n = ruido(x.size(), 0.02);
        float lp = 0;
        for (size_t i = (size_t)(0.65 * SR); i < (size_t)(0.9 * SR); ++i) { lp += 0.3f * (n[i] - lp); x[i] = lp; }
        auto e = novo(0, 15);
        auto y = roda(e, x);
        const double ganho = 10 * std::log10(agudos(y, 0.68, 0.88) / agudos(x, 0.68, 0.88));
        confere("agudos no respiro, saida vs entrada (dB)", ganho < 3, ganho);
    }
    {   // sussurro: vira sussurro sintetico (nao e a sua voz passando) e nao vira nota
        auto x = ruido((size_t)(1.6 * SR), 0.05, 11);
        float z1 = 0, z2 = 0;                                      // ressonancia perto de 1 kHz
        for (auto& v : x) { const float o = v + 1.9f * 0.985f * z1 * 0.99f - 0.97f * z2; z2 = z1; z1 = o; v = o * 0.05f; }
        auto e = novo();
        double comNota = 0, total = 0;
        auto y = roda(e, x, [&](size_t i) { if (i > SR * 0.2) { ++total; comNota += e.detectedHz() > 0; } });
        double c = 0, p = 0, q = 0;
        for (size_t i = (size_t)(0.3 * SR); i < (size_t)(1.5 * SR); ++i) { c += (double)x[i] * y[i]; p += (double)x[i] * x[i]; q += (double)y[i] * y[i]; }
        confere("sussurro: parecido com a propria entrada (correlacao)", std::abs(c / std::sqrt(p * q)) < 0.5, c / std::sqrt(p * q));
        confere("sussurro: tempo tratado como nota (%)", comNota / total < 0.1, 100 * comNota / total);
        const double db = 10 * std::log10(q / p);
        confere("sussurro: volume vs original (dB)", std::abs(db) < 4, db);
    }
    {   // silencio entra, silencio sai; e um valor invalido vindo do host nao quebra nada
        auto e = novo();
        std::vector<float> x(8000, 0.0f);
        x[100] = std::numeric_limits<float>::quiet_NaN(); x[200] = std::numeric_limits<float>::infinity();
        double pico = 0;
        for (float v : roda(e, x)) pico = std::isfinite(v) ? std::max(pico, (double)std::abs(v)) : 1.0;
        confere("silencio e valores invalidos: pico da saida", pico < 1e-4, pico);
    }
}

void testeControles() {
    for (const double (*v)[2] : { VOGAL_M, VOGAL_F }) {          // o volume nao pode mudar
        auto x = voz(1.4, v, [](double) { return 233.0; });
        auto e = novo();
        auto y = roda(e, x);
        const double db = 20 * std::log10(rms(y, 0.5, 1.3) / rms(x, 0.5, 1.3));
        confere("volume da saida vs entrada (dB)", std::abs(db) < 1.5, db);
    }
    {   // uma voz limpa continua limpa (o ar que aparece e pequeno)
        auto e = novo();
        auto y = roda(e, voz(1.8, VOGAL_M, [](double) { return 220.0; }));
        const double db = limpeza(y, 220, 0.6, 1.6);
        confere("voz limpa: harmonicos acima do ar (dB)", db > 25, db);
        auto r = novo(); r.p.breath = 1;
        auto yr = roda(r, voz(1.8, VOGAL_M, [](double) { return 220.0; }));
        const double dbr = limpeza(yr, 220, 0.6, 1.6);
        confere("Breath 100 adiciona ar de proposito (dB)", dbr < db - 10, dbr);
    }
    const double hz = 220 * std::pow(2.0, 0.45 / 12);             // quase no meio entre La e La#
    {
        auto a = novo(); auto ya = roda(a, voz(1.0, VOGAL_M, [&](double) { return hz; }));
        auto b = novo(); b.p.flex = 1; auto yb = roda(b, voz(1.0, VOGAL_M, [&](double) { return hz; }));
        confere("Flex 0 corrige ate a nota (cents)", std::abs(cents(tomMedido(ya, 0.5, 0.95), 220)) < 8, cents(tomMedido(ya, 0.5, 0.95), 220));
        confere("Flex 100 deixa o desvio grande em paz (cents)", std::abs(cents(tomMedido(yb, 0.5, 0.95), hz)) < 10, cents(tomMedido(yb, 0.5, 0.95), hz));
    }
    for (float keep : { 0.0f, 1.0f }) {
        auto e = novo(); e.p.keepVibrato = keep;
        double mn = 1e9, mx = 0;
        roda(e, voz(1.8, VOGAL_M, [](double t) { return 220 * std::pow(2.0, 0.5 / 12 * std::sin(2 * loid::kPi * 5.5 * t)); }),
             [&](size_t i) { if (i > SR * 0.9) { mn = std::min(mn, (double)e.outputHz()); mx = std::max(mx, (double)e.outputHz()); } });
        const double faixa = cents(mx, mn);
        confere(keep > 0 ? "Manter vibrato 100: oscilacao (cents)" : "Manter vibrato 0: oscilacao (cents)",
                keep > 0 ? faixa > 60 : faixa < 10, faixa);
    }
    {
        auto g = novo(); g.p.glide = 150;
        double meio = 0;
        auto y = roda(g, voz(1.4, VOGAL_M, [](double t) { return t < 0.7 ? 220.0 : 329.63; }),
                      [&](size_t i) { if (i == (size_t)(0.76 * SR)) meio = g.outputHz(); });
        confere("Portamento: a meio caminho 60 ms depois (Hz)", meio > 225 && meio < 325, meio);
        confere("Portamento: chega na nota (cents)", std::abs(cents(tomMedido(y, 1.0, 1.35), 329.63)) < 8, cents(tomMedido(y, 1.0, 1.35), 329.63));
    }
    {
        double brilho[2];
        for (int i = 0; i < 2; ++i) {
            auto t = novo(); t.p.tension = i ? 1.0f : -1.0f;
            auto y = roda(t, voz(1.0, VOGAL_M, [](double) { return 220.0; }));
            brilho[i] = agudos(y, 0.5, 0.95) / std::pow(rms(y, 0.5, 0.95), 2);
        }
        confere("Tensao +100 mais brilhante que -100 (razao)", brilho[1] > 1.5 * brilho[0], brilho[1] / brilho[0]);
    }
    {   // Mix 0 devolve a entrada exata, so atrasada (confere a latencia informada a DAW)
        auto e = novo(); e.p.mix = 0;
        auto x = voz(0.5, VOGAL_M, [](double) { return 220.0; });
        auto y = roda(e, x);
        double erro = 0;
        for (size_t i = 0; i < x.size(); ++i) erro = std::max(erro, (double)std::abs(x[i] - y[i]));
        confere("Mix 0: igual a entrada apos a latencia", erro < 1e-6, erro);
    }
}

void testePresets() {
    auto x = voz(1.6, VOGAL_F, [](double t) { return t < 0.8 ? 262.0 : 392.0; });
    std::vector<std::vector<double>> esp;
    double piorVolume = 0, piorXrt = 1e9;
    bool finito = true;
    for (int i = 0; i < loid::kNumPresets; ++i) {
        auto e = novo();
        e.p = loid::toParams(loid::presets[i]);
        const auto t0 = std::chrono::steady_clock::now();
        auto y = roda(e, x);
        const double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        piorXrt = std::min(piorXrt, x.size() / SR / s);
        for (float v : y) finito &= std::isfinite(v) && std::abs(v) <= 1.0f;
        const double db = 20 * std::log10(rms(y, 0.3, 1.5) / rms(x, 0.3, 1.5));
        if (std::abs(db) > std::abs(piorVolume)) piorVolume = db;
        esp.push_back(espectro(y, 0.3, 1.5));
    }
    confere("presets: saida sempre valida", finito, finito ? 1 : 0);
    confere("presets: maior diferenca de volume (dB)", std::abs(piorVolume) < 6, piorVolume);
    double menor = 1e9; int ma = 0, mb = 0;
    for (int a = 0; a < loid::kNumPresets; ++a)
        for (int b = a + 1; b < loid::kNumPresets; ++b) {
            double d = 0;
            for (size_t k = 0; k < esp[a].size(); ++k) d += std::abs(esp[a][k] - esp[b][k]);
            d /= esp[a].size();
            if (d < menor) { menor = d; ma = a; mb = b; }
        }
    confere(std::string("presets: os 2 mais parecidos (dB) ") + loid::presets[ma].name + " x " + loid::presets[mb].name, menor > 0.5, menor);
    std::printf("velocidade (preset mais pesado): %.1fx o tempo real\n", piorXrt);
}

void testeTaxasExtremas() {
    for (double sr : { 22050.0, 88200.0, 192000.0 }) {
        SR = sr;
        auto e = novo();
        auto y = roda(e, voz(0.8, VOGAL_M, [](double) { return 226.0; }));
        const double erro = cents(tomMedido(y, 0.4, 0.75), 220);
        confere("sr=" + std::to_string((int)sr) + " (cents)", std::abs(erro) < 10, erro);
    }
    SR = 44100;
}
} // namespace

int main() {
    testeFFT();
    testeAfinacao();
    testeOitavaEDrive();
    testeAtaqueRespiroSussurro();
    testeControles();
    testePresets();
    testeTaxasExtremas();
    confere("alocacoes de memoria durante o audio", alocacoes == 0, (double)alocacoes);
    std::printf("falhas: %d\n", falhas);
    return falhas;
}
