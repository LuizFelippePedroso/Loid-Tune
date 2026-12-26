// Controles do motor, ja normalizados (o Plugin.cpp converte os valores do painel).
#pragma once

namespace loid {
struct Params {
    int key = 0, scale = 1, mask = -1;   // mask >= 0: notas permitidas (1 bit por nota, C = bit 0)
    float transpose = 0;                  // semitons
    float speed = 20;                     // Retune em ms (0 = trava na nota)
    float formant = 0;                    // genero/formante, em semitons
    float synth = 0.85f;                  // 0 = mais natural ... 1 = mais sintetico
    float timbre = 0;                     // -1 ... +1 (equilibrio entre harmonicos pares e impares)
    float bright = 0.3f;
    float humanize = 0;                   // relaxa a correcao em notas sustentadas
    float consonant = 0.5f;               // quanto do agudo original entra nas consoantes
    float vibrato = 0;                    // vibrato sintetico
    float mix = 1, outputDb = 0;
    bool hold = false;                    // trava a nota atual
    float expression = 0.7f;              // quanto do ar, do drive e da intensidade da sua voz aparece
    float flex = 0;                       // so corrige perto da nota
    float keepVibrato = 0;                // preserva o vibrato natural
    float glide = 0;                      // transicao entre notas em ms (curva com leve overshoot)
    float tension = 0;                    // -1 relaxada ... +1 tensa
    float breath = 0;                     // ar sintetico intencional (o BRE de um Vocaloid)
    float vibRate = 5.5f;                 // velocidade do vibrato sintetico (Hz)
};
} // namespace loid
