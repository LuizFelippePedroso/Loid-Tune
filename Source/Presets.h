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
    // CLASSIC
    { "Classic Vocaloid",     0,  12,  1,  85,    0,  35,  0,  50,  0,    0,   0,   50,   0,   0,  5.5f },
    { "Anime Idol",           0,  10,  4,  80,  -30,  70,  0,  60, 30,    0,   0,   40,  25,   0,  6.0f },
    { "Digital Diva",         0,   6,  5, 100,   10,  60,  0,  55, 20,    0,   0,   40,  10,   0,  5.8f },
    { "Synthetic Boy",        0,  10, -3,  90,   30,  45,  0,  50, 10,    0,   0,   40,  10,   0,  5.2f },
    { "Androgynoid",          0,   8,  2, 100,   60,  30,  0,  45,  0,    0,   0,   60, -10,   0,  5.5f },
    // MODERN
    { "Crystal Voice",        0,  10,  2,  70,  -55,  90,  0,  70, 15,    0,   0,   60,  15,   8,  5.5f },
    { "Soft Vocaloid",        0,  30,  3,  50,  -60,   5, 20,  35, 30,    0,   0,   90, -55,  30,  5.0f },
    { "Hyper Vocaloid",       0,   0,  7, 100,   35,  85,  0,  55,  0,    0,   0,    0,  45,   0,  5.5f },
    { "Future Diva",          0,   5,  5,  90,  -20,  90,  0,  60, 50,    0,   0,   40,  25,   0,  6.2f },
    { "Darkloid",             0,  12, -5,  90,   50,   0,  0,  35, 15,    0,   0,   60, -25,   0,  5.0f },
    // EXPERIMENTAL
    { "Robot Singer",         0,   0,  0, 100,   75,  40,  0,  40,  0,    0,   0,    0,   0,   0,  5.5f },
    { "Vocal Synth",          0,   0,  1, 100,  100,  60,  0,  10,  0,    0,   0,    0,  20,   0,  5.5f },
    { "Glitchloid",           0,   0,  9, 100,  100,  85,  0,  90,  0,    0,   0,    0,  60,   0,  5.5f },
    { "Retro Synth Vocal",    0,   5, -2, 100,  100,   0,  0,   0,  0,    0,   0,    0, -40,   0,  5.5f },
    { "Cyber Diva",           0,   3,  3, 100,   45,  85,  0,  70, 45,    0,   0,   30,  40,   0,  6.0f },
    // MALE
    { "Vocaloid Tenor",       0,  12, -1,  80,    0,  55,  5,  55, 20,    0,   0,   60,   0,   0,  5.5f },
    { "Vocaloid Baritone",    0,  15, -4,  80,   15,  30,  5,  50, 15,    0,   0,   70,   0,   0,  5.2f },
    { "Vocaloid Bass",        0,  18, -7,  80,    0,  10,  5,  45, 10,    0,   0,   80, -10,   0,  5.0f },
    { "Male Idol",            0,  12, -2,  65,  -40,  55, 10,  60, 30,    0,   0,   50,  15,   0,  5.8f },
    { "Digital Prince",       0,  25, -2,  55,  -35,  15, 20,  40, 40,    0,   0,   80, -10,  10,  5.2f },
    // NEW VOICES
    { "Soft Breath Diva",     0,  20,  3,  60,  -40,  30, 10,  45, 20,    0,  30,   60, -50,  45,  5.5f },
    { "Bright Idol",          0,   5,  4,  90,  -10,  85,  0,  60, 30,    0,   0,   40,  40,   0,  6.0f },
    { "Deep Synth Male",      0,  10, -7,  90,   20,  15,  5,  45, 10,    0,   0,   80,  20,   0,  5.0f },
    { "Androgyne Glide",      0,   8,  1,  95,   40,  40,  0,  45, 15,    0,   0,  140,   0,  10,  5.5f },
    { "Natural Singer",       0,  35,  1,  30,    0,  30, 40,  70,  0,   35,  80,   40,   0,   0,  5.5f },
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
