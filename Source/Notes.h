// Escalas e escolha de nota. chooseTargetNote/nearestAllowedNote seguem o SnapTune (AGPL-3.0).
#pragma once
#include <cmath>

namespace loid {
inline int makeMask(int key, int scale) {
    static const int base[4] = { 0xFFF, 0xAB5, 0x5AD, 0x4A9 };   // cromatica, maior, menor, pentatonica menor
    int r = 0;
    for (int i = 0; i < 12; ++i) if ((base[scale & 3] >> i) & 1) r |= 1 << ((i + key) % 12);
    return r;
}
inline bool maskContains(int mask, int note) { return (mask >> (((note % 12) + 12) % 12)) & 1; }

// nota permitida mais proxima (mascara vazia = todas)
inline int nearestAllowedNote(float note, int mask) {
    if ((mask & 0xFFF) == 0) mask = 0xFFF;
    const int base = (int)std::lround(note);
    int best = base;
    float dist = 1.0e9f;
    for (int c = base - 6; c <= base + 6; ++c)
        if (maskContains(mask, c) && std::abs(note - c) < dist) { dist = std::abs(note - c); best = c; }
    return best;
}

// mantem a nota atual ate outra ficar mais perto por mais que 'hysteresis' semitons
inline int chooseTargetNote(float note, int mask, int current, float hysteresis) {
    const int nearest = nearestAllowedNote(note, mask);
    if (current < 0 || nearest == current || !maskContains((mask & 0xFFF) ? mask : 0xFFF, current)) return nearest;
    return std::abs(note - current) <= std::abs(note - nearest) + hysteresis ? current : nearest;
}
} // namespace loid
