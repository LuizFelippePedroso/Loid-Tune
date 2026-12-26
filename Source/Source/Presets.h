// Presets do Loid-Tune, nas unidades do painel. Sem JUCE, para os testes usarem os mesmos valores.
// Retune em ms, formante em semitons, "glide" (Portamento) em ms, vibHz em Hz; o resto em %.
#pragma once
#include "Params.h"

namespace loid {
struct Preset {
    const char* name;
    float transpose, speed, formant, synth, timbre, bright, humanize, consonant, vibrato,
          flex, keepvib, glide, tension, breath, vibrate;
};

inline const Preset presets[] = {
    //                       tr  spd  fm  syn   tim  bri hum  con vib | flex keep glide ten  bre  vibHz
    // VOZES CLARAS
    { "Classic Vocaloid",     0,  12,  1,  85,    0,  35,  0,  50,  0,    0,   0,   50,   0,   0,  5.5f },
    { "Anime Idol",           0,  10,  4,  80,  -30,  70,  0,  60, 30,    0,   0,   40,  25,   0,  6.0f },
    { "Hyper Vocaloid",       0,   0,  7, 100,   35,  85,  0,  55,  0,    0,   0,    0,  45,   0,  5.5f },
    { "Soft Breath Diva",     0,  20,  3,  60,  -40,  30, 10,  45, 20,    0,  30,   60, -50,  45,  5.5f },
    { "Natural Singer",       0,  35,  1,  30,    0,  30, 40,  70,  0,   35,  80,   40,   0,   0,  5.5f },
    // GRAVES E EFEITOS
    { "Vocaloid Tenor",       0,  12, -1,  80,    0,  55,  5,  55, 20,    0,   0,   60,   0,   0,  5.5f },
    { "Vocaloid Bass",        0,  18, -7,  80,    0,  10,  5,  45, 10,    0,   0,   80, -10,   0,  5.0f },
    { "Darkloid",             0,  12, -5,  90,   50,   0,  0,  35, 15,    0,   0,   60, -25,   0,  5.0f },
    { "Robot Singer",         0,   0,  0, 100,   75,  40,  0,  40,  0,    0,   0,    0,   0,   0,  5.5f },
    { "Glitchloid",           0,   0,  9, 100,  100,  85,  0,  90,  0,    0,   0,    0,  60,   0,  5.5f },
};
inline constexpr int kNumPresets = (int)(sizeof(presets) / sizeof(presets[0]));
inline const char* const presetIds[] = { "transpose", "speed", "formant", "synth", "timbre", "bright", "humanize",
                                         "consonant", "vibrato", "flex", "keepvib", "glide", "tension", "breath", "vibrate" };

// mesma conversao que o plugin faz do painel para o motor
inline Params toParams(const Preset& s) {
    Params p;
    p.transpose = s.transpose; p.speed = s.speed; p.formant = s.formant; p.synth = s.synth / 100;
    p.timbre = s.timbre / 100; p.bright = s.bright / 100; p.humanize = s.humanize / 100;
    p.consonant = s.consonant / 100; p.vibrato = s.vibrato / 100; p.flex = s.flex / 100;
    p.keepVibrato = s.keepvib / 100; p.glide = s.glide; p.tension = s.tension / 100;
    p.breath = s.breath / 100; p.vibRate = s.vibrate;
    return p;
}
} // namespace loid
