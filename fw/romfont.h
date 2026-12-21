/* 10.12. (Nutzer: Emulator-Schrift kleiner als am Geraet): echte Zeichenbreiten der ROM-Fonts 26/27 (FT800-Datenblatt Tab. 4-8,
 * ASCII 32…126; Spalte 26 ab 'V' korrigiert). Texte, die nicht ins Feld passen, werden gekuerzt („Long Sampl..“). */
#ifndef ROMFONT_H
#define ROMFONT_H
#include <stdint.h>
static const uint8_t ROMW26[95] = { 3, 4, 5, 9, 8, 10, 9, 3, 5, 5, 6, 8, 3, 6, 4, 6, 8, 8, 8, 8, 8, 8, 8, 8, 8, 8, 4, 4, 7, 8, 7, 7, 13, 9, 9, 9, 9, 8, 8, 9, 10, 4, 8, 9, 8, 12, 10, 10, 9, 10, 9, 9, 9, 9, 9, 12, 9, 9, 8, 4, 6, 4, 6, 7, 4, 8, 8, 7, 8, 7, 5, 8, 8, 4, 4, 8, 4, 12, 8, 8, 8, 8, 5, 7, 5, 8, 7, 11, 7, 7, 7, 5, 3, 5, 10 };
static const uint8_t ROMW27[95] = { 4, 4, 6, 11, 10, 12, 11, 4, 6, 6, 7, 10, 4, 8, 5, 7, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 4, 4, 9, 10, 9, 8, 15, 11, 11, 11, 12, 9, 9, 12, 12, 5, 9, 11, 9, 15, 12, 12, 11, 12, 11, 10, 10, 12, 11, 15, 11, 11, 10, 5, 7, 5, 7, 8, 5, 9, 10, 9, 10, 9, 6, 10, 10, 4, 4, 9, 4, 15, 10, 10, 10, 10, 6, 9, 6, 10, 9, 13, 9, 9, 9, 6, 4, 6, 12 };
static uint32_t rf_width(uint32_t font, const char *s) {
    const uint8_t *w = font == 27u ? ROMW27 : ROMW26; uint32_t n = 0;
    for (; *s; s++) { uint32_t c = (uint8_t)*s; n += (c >= 32u && c <= 126u) ? w[c - 32u] : w[0]; }
    return n;
}
/* s auf maxw Pixel kuerzen; zu lang → Ende durch ".." ersetzen */
static void rf_fit(uint32_t font, char *s, uint32_t maxw) {
    if (rf_width(font, s) <= maxw) return;
    uint32_t n = 0; while (s[n]) n++;
    const uint32_t n0 = n;
    if (n0 < 3u) return;                                  /* Review: sonst Schreiben hinter kurze Puffer */                                /* mindestens 2 Zeichen weg: ".." + Ende passen in den alten Platz */
    uint32_t dots = 2u * (font == 27u ? ROMW27['.' - 32] : ROMW26['.' - 32]);
    while (n > 1u) { s[--n] = 0; if (n0 - n >= 2u && rf_width(font, s) + dots <= maxw) break; }
    s[n] = '.'; s[n + 1u] = '.'; s[n + 2u] = 0;
}
#endif
