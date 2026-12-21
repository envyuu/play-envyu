/* 0.3 (11.12.2026) – Paarseite: die Zwei-Parameter-Seite der Firmware im neuen Stil (Nutzer 11.12.).
 *
 * Die Firmware entscheidet weiter, welches Paar gezeigt wird und welcher Block den Knob hat (Seite+200, linke Tasten). Wir zeichnen
 * nur anders: wave.c verbirgt die 6 Widgets der Seite und ruft pp_draw. Start/End, Attack/Decay, Sample/Folder bleiben Waveform-Seite.
 *   Links:  oben die obere Ebene des Knobs, unten die untere – wie die zwei Tasten links neben dem Display. Name, grosser Wert
 *           (Firmware-Schriften 30×45, wenn zu breit kleiner), Balken. Fokus weiss mit Strich am linken Rand, Partner grau.
 *   Rechts: je Paar eine kleine Grafik (Stereo-Buehne, Tastatur, Filterkurve, Raum/Echos, Saettigung/Stufen, Raster);
 *           bei Optionen (Chance/Action, Repeat/Grid) die Liste des gewaehlten Parameters mit je zwei Nachbarn.
 * Werte: gehaltener Step; in View sonst die Vorlage (nur sie aendert sich, sv_chg_hook); ausserhalb von View mit gewaehlter Spur
 * (Mehrfach-Edit) der erste Step der Spur mit "~"; sonst die Vorlage. LFO: Punkt in LFO-Farbe auf dem Balken (Nutzer 11.12.). */
#include <stdint.h>
#include "slicer.h"
#include "wave.h"
#include "pairpage.h"
#include "romfont.h"

#define RAM_OK(p)   ((p) >= 0x1FFF0000u && (p) < 0x2003FF00u)
#define VT_OK(v)    ((v) >= 0x9A000u && (v) < 0xAE000u)
#define WV          ((volatile wv_t *)0x1FFF9B00u)
#define SL          ((volatile sl_t *)0x1FFF9800u)
#define MILLIS()    (*(volatile uint32_t *)0x20000D7Cu)
#define PTAB        0x1FFF7918u                          /* Parametertabelle Audio (22 × 0x20): +0 Standardwert, +0x10 Formatter */
#define PLIM        0x000AA114u                          /* Flash: je Parameter 16 Byte, +8 min, +10 max */
#define DFLT        (*(const volatile uint32_t *)(0x1FFF450Cu + 0x7Cu))
#define SEL_MASK    (*(const volatile uint32_t *)0x1FFF4518u)
#define FONTTAB     0x0009A924u                          /* 5 Fonts × 0x1C: [0] Breiten (Flash), +8 Handle; Hoehen 22/33/45/54/22 */

#define CMD_TEXT(x, y, f, o, s) ((void (*)(uint32_t, int32_t, uint32_t, int32_t, const char *))0x00000C71u)((x), (y), (f), (o), (s))
#define DL_COLOR(c)  ((void (*)(uint32_t))0x00000971u)(c)
#define DL_V2F(x, y) ((void (*)(uint32_t, uint32_t))0x00000991u)((x), (y))
#define DL_BEGIN(p)  ((void (*)(uint32_t))0x00000B9Du)(p)
#define DL_END()     ((void (*)(void))0x00000BBDu)()
#define DL_LINEW(w)  ((void (*)(uint32_t))0x00000B25u)(w)
#define DL_POINTSZ(w) ((void (*)(uint32_t))0x00000B05u)(w)
static void dlw(uint32_t w) {
    ((void (*)(uint32_t))0x00000EFDu)(w);
    volatile uint16_t *wp = (volatile uint16_t *)0x2000002Au;
    *wp = ((uint16_t (*)(uint32_t, uint32_t))0x000010FDu)(*wp, 4u);
}
#define DL_ALPHA(a)  dlw(0x10000000u | ((uint32_t)(a) & 255u))
#define P_POINTS 2u
#define P_LINES  3u
#define P_LSTRIP 4u
#define P_RECTS  9u
#define OPT_CENTER  0x600
#define OPT_CENTERX 0x200
#define OPT_RIGHTX  0x800

/* Raster (logisch 320×240; Firmware-Kopf y < 24, Fuss y > 206) */
#define TX0  14u      /* Text links */
#define TXR  198u     /* Text rechts */
#define GX0  208u     /* Grafik */
#define GX1  312u
#define BH   88u      /* Blockhoehe */
static const uint32_t YB[2] = { 28u, 116u };
/* Farben: Fokus weiss, Partner grau (Regel 10.12.); keine Mischfarben fuer Akzente (Nutzer 11.12.: wirken am Geraet verwaschen) */
#define C_W     0xFFFFFFu
#define C_NAME2 0x6E6E6Eu
#define C_VAL2  0x8C8C8Cu
#define C_BG    0x262626u
#define C_DIM   0x4A4A4Au
#define C_MID   0x8C8C8Cu
#define FRAME_MS 33u

/* extern: slview.c / wave.c / lfo.c */
int      sv_view_on(void);
int      sv_multi_held(void);
uint32_t sv_cur_track(void);
uint32_t sv_held_first(uint32_t t);
uint32_t wv_first_step(uint32_t t);
uint32_t lfo_tgt_mark(uint32_t t, uint32_t k) __attribute__((weak));
int32_t  lfo_ui_value(uint32_t t, uint32_t k, int32_t base, int32_t lo, int32_t hi) __attribute__((weak));

static const int8_t KN_TOP[15] = { -1, 6, 9, 8, 18, -1, 0, 10, 5, -1, -1, 2, 13, 16, 21 };
static const int8_t KN_BOT[15] = { -1, 12, 15, 7, 19, -1, 1, 11, 4, -1, -1, 3, 14, 17, 20 };
static const char *const NAME[22] = {
    "Volume", "Pan", "Filter Cutoff", "Resonance", "Bit Depth", "Overdrive", "Note", "Delay Send", "Reverb Send", "Sample",
    "Sample Start", "Sample End", "Microtune", "Attack", "Decay", "Folder", "Repeat", "Repeat Grid", "Chance", "Action",
    "Micromove", "Move",
};
/* Parameter → LFO-Ziel (lfo.c PARAM_SLOT), −1 = keins */
static const int8_t PSLOT[22] = { 0, 7, 1, 2, 3, 4, 5, 8, 9, -1, 10, 11, 6, 12, 13, -1, -1, -1, -1, -1, -1, -1 };
static int is_opt(uint32_t idx) { return idx >= 16u && idx <= 19u; }
static int has_bar(uint32_t idx) { return !is_opt(idx) && idx != 21u && idx != 9u && idx != 15u; }

/* ------------------------------------------------------------------ Werte */
static int16_t step_get(uint32_t st, uint32_t idx, int *ok) {
    *ok = 0;
    if (!RAM_OK(st) || (st & 1u)) return 0;
    uint32_t vt = *(const volatile uint32_t *)st;
    if (!VT_OK(vt)) return 0;
    uint16_t v = 0;
    *ok = (int)((uint32_t (*)(uint32_t, uint32_t, uint16_t *))(((const uint32_t *)vt)[6]))(st, idx, &v) != 0;
    return (int16_t)v;
}
static uint32_t src_step(uint32_t t, int *approx) {
    *approx = 0;
    uint32_t h = sv_held_first(t);
    if (h) { *approx = sv_multi_held(); return h; }      /* Review 11.12.: mehrere gehaltene Steps → "~" */
    if (!sv_view_on() && (SEL_MASK & 0xFFu)) {            /* Mehrfach-Edit: Werte relativ, Bezug = erster Step */
        uint32_t f = wv_first_step(t);
        if (f) { *approx = 1; return f; }
    }
    return DFLT;
}
int gtv_has(uint32_t t, uint32_t idx, int32_t *x) __attribute__((weak));
int gp_tv_held(uint32_t t, uint32_t idx, int32_t *x) __attribute__((weak));   /* grpage.c */   /* fixed.c: Spurwert der Granular-Spur */
static int32_t pval(uint32_t t, uint32_t idx, int *approx) {
    int32_t x_;                                           /* 13.12.: Granular – Klangwerte gelten fuer die Spur (wie die Firmware-Seite, gtv_knob) */
    if (t < 8u && sl_is_granular(SL->mode[t]) && gp_tv_held && gp_tv_held(t, idx, &x_)) { *approx = 0; return x_; }   /* 14.12. B15: Lock des gehaltenen Steps */
    if (t < 8u && sl_is_granular(SL->mode[t]) && gtv_has && gtv_has(t, idx, &x_)) { *approx = 0; return x_; }
    int ok; int16_t v = step_get(src_step(t, approx), idx, &ok);
    return ok ? v : *(const volatile int16_t *)(PTAB + idx * 0x20u);
}
static void plim(uint32_t idx, int32_t *lo, int32_t *hi) {
    *lo = *(const int16_t *)(uintptr_t)(PLIM + idx * 16u + 8u);
    *hi = *(const int16_t *)(uintptr_t)(PLIM + idx * 16u + 10u);
    if (*hi <= *lo) { *lo = 0; *hi = 1; }
}
static void fmt_fw(uint32_t idx, int32_t x, char *d, uint32_t max) {   /* wie grpage.c: Notiz der Waveform sichern */
    uint32_t obj = ((const volatile uint32_t *)(PTAB + idx * 0x20u))[4];
    d[0] = 0;
    uint32_t vt0 = RAM_OK(obj) ? *(volatile uint32_t *)obj : 0u;
    if (!RAM_OK(obj) || !(RAM_OK(vt0) || (vt0 >= 0x1000u && vt0 < 0x100000u))) {
        uint32_t n = 0; char t_[10]; uint32_t k = 0, u;
        if (x < 0) { d[n++] = '-'; u = (uint32_t)(-x); } else u = (uint32_t)x;
        do { t_[k++] = (char)('0' + u % 10u); u /= 10u; } while (u && k < 10u);
        while (k && n + 1u < max) d[n++] = t_[--k];
        d[n] = 0; return;
    }
    const uint32_t *vt = (const uint32_t *)(uintptr_t)vt0;
    volatile wv_t *w = WV;
    uint8_t ok = w->rec_ok, hv = w->rec_have;
    uint32_t rt = w->rec_t, rs = w->rec_step; int32_t r10 = w->rec_v10, r11 = w->rec_v11;
    ((void (*)(uint32_t, int32_t, int32_t, char *, uint32_t, void *))vt[0])(obj, x, 0, d, max, 0);
    w->rec_ok = ok; w->rec_have = hv; w->rec_t = rt; w->rec_step = rs; w->rec_v10 = r10; w->rec_v11 = r11;
    d[max - 1u] = 0;
}

/* ------------------------------------------------------------------ Schrift (Firmware-Fonts im RAM_G) */
static uint32_t fh(uint32_t fi) { return ((const uint16_t *)(FONTTAB + 0x1Cu * fi))[4]; }
static uint32_t tw(uint32_t fi, const char *s) {
    const uint8_t *wt = (const uint8_t *)(((const uint32_t *)FONTTAB)[fi * 7u]);
    uint32_t n = 0;
    while (*s) { uint8_t c = (uint8_t)*s++; if (c < 128u) n += wt[c]; }
    return n;
}
static void fit(uint32_t fi, char *s, uint32_t maxw) {   /* kuerzen mit ".." (mindestens 2 Zeichen weg: Platz fuer die Punkte) */
    if (tw(fi, s) <= maxw) return;
    uint32_t n = 0; while (s[n]) n++;
    const uint32_t n0 = n, dw = 2u * tw(fi, ".");
    if (n0 < 3u) return;
    while (n > 1u && (n0 - n < 2u || tw(fi, s) + dw > maxw)) s[--n] = 0;
    s[n] = '.'; s[n + 1u] = '.'; s[n + 2u] = 0;
}

/* ------------------------------------------------------------------ Zeichnen: Grundformen */
static void line(uint32_t x0, uint32_t y0, uint32_t x1, uint32_t y1) { DL_V2F(x0, y0); DL_V2F(x1, y1); }
static void box(uint32_t x0, uint32_t y0, uint32_t x1, uint32_t y1, uint32_t c) {   /* Umriss */
    DL_COLOR(c); DL_LINEW(16u); DL_BEGIN(P_LSTRIP);
    DL_V2F(x0, y0); DL_V2F(x1, y0); DL_V2F(x1, y1); DL_V2F(x0, y1); DL_V2F(x0, y0); DL_END();
}
static void fill(uint32_t x0, uint32_t y0, uint32_t x1, uint32_t y1, uint32_t c) {
    DL_COLOR(c); DL_LINEW(16u); DL_BEGIN(P_RECTS); DL_V2F(x0, y0); DL_V2F(x1, y1); DL_END();
}
static uint32_t sc(int32_t v, int32_t lo, int32_t hi, uint32_t n) {   /* v in [lo,hi] → 0…n */
    if (v < lo) v = lo;
    if (v > hi) v = hi;
    return (uint32_t)(v - lo) * n / (uint32_t)(hi - lo);   /* (v−lo) ≤ 65535, n ≤ 400: passt in 32 Bit */
}

/* ------------------------------------------------------------------ Grafiken je Paar (rechte Spalte) */
static void g_stage(int32_t vol, int32_t pan, uint32_t foc) {   /* Volume/Pan: Stereo-Buehne, Punkt = Lage, Groesse = Lautstaerke */
    uint32_t y = 108u, xl = GX0 + 10u, xr = GX1 - 10u, xm = (xl + xr) / 2u;
    DL_COLOR(C_DIM); DL_LINEW(16u); DL_BEGIN(P_LINES); line(xl, y, xr, y); line(xm, y - 5u, xm, y + 5u); DL_END();
    DL_COLOR(C_MID); CMD_TEXT(GX0, (int32_t)y, 26u, 0x400, "L"); CMD_TEXT(GX1, (int32_t)y, 26u, 0x400 | OPT_RIGHTX, "R");
    uint32_t r = 3u + sc(vol, 0, 10000, 13u), x = xl + r + sc(pan, -10000, 10000, xr - xl - 2u * r);   /* Review: Punkt bleibt zwischen L und R */
    DL_COLOR(foc == 0u ? C_W : C_MID); DL_POINTSZ(16u * r); DL_BEGIN(P_POINTS); DL_V2F(x, y); DL_END();
    if (foc == 1u) { DL_COLOR(C_W); DL_LINEW(16u); DL_BEGIN(P_LINES); line(x, y + r + 4u, x, y + r + 14u); DL_END(); }
}
static void g_keys(int32_t note, int32_t tune, uint32_t foc) {   /* Note/Tune: eine Oktave, Taste der Note; darunter Feinstimmung */
    static const uint8_t WK[7] = { 0, 2, 4, 5, 7, 9, 11 }, BK[5] = { 1, 3, 6, 8, 10 }, BX[5] = { 1, 2, 4, 5, 6 };
    uint32_t n = (uint32_t)(note < 0 ? 0 : note) % 12u, kw = 14u, x0 = GX0 + 3u, y0 = 52u, y1 = 132u;
    uint32_t on = foc == 0u ? C_W : 0xBDBDBDu;
    for (uint32_t i = 0; i < 7u; i++) fill(x0 + i * kw, y0, x0 + i * kw + kw - 2u, y1, WK[i] == n ? on : 0x3A3A3Au);
    for (uint32_t i = 0; i < 5u; i++) {
        uint32_t xb = x0 + BX[i] * kw - 5u;
        fill(xb - 1u, y0, xb + 9u, y0 + 48u, 0x000000u);
        fill(xb, y0, xb + 8u, y0 + 46u, BK[i] == n ? on : 0x161616u);
    }
    uint32_t y = 160u, xl = GX0 + 6u, xr = GX1 - 6u, xm = (xl + xr) / 2u, x = xl + sc(tune, -10000, 10000, xr - xl);
    DL_COLOR(C_DIM); DL_LINEW(16u); DL_BEGIN(P_LINES); line(xl, y, xr, y); line(xm, y - 4u, xm, y + 4u); DL_END();
    DL_COLOR(foc == 1u ? C_W : C_MID); DL_LINEW(32u); DL_BEGIN(P_LINES); line(x, y - 8u, x, y + 8u); DL_END();
}
/* Reverb (Nutzer 11.12.: Wuerfel ja, aber als echter Koerper): Drahtwuerfel, verdeckte Kanten gestrichelt, darin durchscheinende
 * Fuellung mit Oberflaeche und Seitenflaeche; die Kanten liegen darueber und bleiben sichtbar. Hoehe = Send. */
static void dash(uint32_t x0, uint32_t y0, uint32_t x1, uint32_t y1) {   /* gestrichelt, 3 an / 3 aus */
    int32_t dx = (int32_t)x1 - (int32_t)x0, dy = (int32_t)y1 - (int32_t)y0;
    int32_t n = (dx < 0 ? -dx : dx) > (dy < 0 ? -dy : dy) ? (dx < 0 ? -dx : dx) : (dy < 0 ? -dy : dy);
    for (int32_t i = 0; i + 3 <= n; i += 6)
        line((uint32_t)((int32_t)x0 + dx * i / n), (uint32_t)((int32_t)y0 + dy * i / n), (uint32_t)((int32_t)x0 + dx * (i + 3) / n), (uint32_t)((int32_t)y0 + dy * (i + 3) / n));
}
static void g_room(int32_t rev, uint32_t on, uint32_t y0) {
    uint32_t s = 46u, d = 22u, x0 = GX0 + 10u, yt = y0 + 4u + d, yb = yt + s;   /* Vorderseite x0…x0+s, yt…yb; hinten +d, −d */
    uint32_t lv = sc(rev, 0, 10000, s), yl = yb - lv;
    uint32_t cf = on ? 0x8FB8FFu : 0x6E6E6Eu;              /* Fuellung: kaltes Hellblau (Raum/Luft), grau ohne Fokus */
    if (lv) {
        DL_COLOR(cf); DL_LINEW(16u);
        DL_ALPHA(70u); DL_BEGIN(P_RECTS); DL_V2F(x0, yl); DL_V2F(x0 + s, yb); DL_END();                    /* vorne */
        DL_ALPHA(45u); DL_BEGIN(P_LINES);
        for (uint32_t i = 1u; i <= d; i++) line(x0 + s + i, yb - i, x0 + s + i, yl - i);                   /* rechte Seite */
        DL_END();
        DL_ALPHA(110u); DL_BEGIN(P_LINES);
        for (uint32_t i = 1u; i <= d; i++) line(x0 + i, yl - i, x0 + s + i, yl - i);                       /* Oberflaeche */
        DL_END();
        DL_ALPHA(255u);
        DL_COLOR(on ? C_W : C_MID); DL_LINEW(16u); DL_BEGIN(P_LINES);                                       /* Rand der Oberflaeche */
        line(x0, yl, x0 + s, yl); line(x0 + s, yl, x0 + s + d, yl - d); line(x0, yl, x0 + d, yl - d); line(x0 + d, yl - d, x0 + s + d, yl - d);
        DL_END();
    }
    DL_COLOR(on ? 0x7A7A7Au : C_DIM); DL_LINEW(16u); DL_BEGIN(P_LINES);                                    /* verdeckte Kanten */
    dash(x0, yb, x0 + d, yb - d); dash(x0 + d, yb - d, x0 + s + d, yb - d); dash(x0 + d, yt - d, x0 + d, yb - d);
    DL_END();
    DL_COLOR(on ? C_W : C_MID); DL_LINEW(16u); DL_BEGIN(P_LINES);                                           /* sichtbare Kanten */
    line(x0, yt, x0 + s, yt); line(x0 + s, yt, x0 + s, yb); line(x0 + s, yb, x0, yb); line(x0, yb, x0, yt);
    line(x0, yt, x0 + d, yt - d); line(x0 + s, yt, x0 + s + d, yt - d); line(x0 + s, yb, x0 + s + d, yb - d);
    line(x0 + d, yt - d, x0 + s + d, yt - d); line(x0 + s + d, yt - d, x0 + s + d, yb - d);
    DL_END();
}
/* Delay (Nutzer 11.12.: Variante C): abklingende Echos auf einer Zeitachse; mehr Send = mehr und lautere Wiederholungen */
static void g_echo(int32_t del, uint32_t on, uint32_t y0) {
    uint32_t yb = y0 + 70u, x0 = GX0 + 6u, H = 54u, n = 1u + sc(del, 0, 10000, 6u), keep = 35u + sc(del, 0, 10000, 45u);
    DL_COLOR(C_DIM); DL_LINEW(16u); DL_BEGIN(P_LINES); line(x0 - 2u, yb, GX1, yb); DL_END();
    DL_LINEW(16u * 3u); DL_BEGIN(P_LINES);
    uint32_t h = H;
    for (uint32_t i = 0; i <= n && i < 7u; i++) {
        uint32_t g = i == 0u ? 0xFFu : 0xC8u - i * 0x18u;
        if (!on) g = g * 2u / 3u;
        DL_COLOR((g << 16) | (g << 8) | g);
        if (h > 1u) line(x0 + i * 16u, yb - 1u, x0 + i * 16u, yb - h);
        h = h * keep / 100u;
    }
    DL_END();
}
static const int16_t SIN96[96] = { 0, 268, 535, 799, 1060, 1317, 1567, 1812, 2048, 2276, 2493, 2701, 2896, 3080, 3250, 3406, 3547, 3674, 3784, 3879, 3956, 4017, 4061, 4087, 4096, 4087, 4061, 4017, 3956, 3879, 3784, 3674, 3547, 3406, 3250, 3080, 2896, 2701, 2493, 2276, 2048, 1812, 1567, 1317, 1060, 799, 535, 268, 0, -268, -535, -799, -1060, -1317, -1567, -1812, -2048, -2276, -2493, -2701, -2896, -3080, -3250, -3406, -3547, -3674, -3784, -3879, -3956, -4017, -4061, -4087, -4096, -4087, -4061, -4017, -3956, -3879, -3784, -3674, -3547, -3406, -3250, -3080, -2896, -2701, -2493, -2276, -2048, -1812, -1567, -1317, -1060, -799, -535, -268 };
/* Nutzer 11.12.: Kurven glatt – Punkte je Pixel, Koordinaten in 1/16 Pixel (VERTEX_FORMAT 4 wie die LFO-Seite) */
#define V16(x, y)  dlw(0x40000000u | (((uint32_t)(x) & 0x7FFFu) << 15) | ((uint32_t)(y) & 0x7FFFu))
/* 12.12. Schaerfe: LINE_WIDTH ist am FT81x der Radius. 16 = 2 px, 32 = 4 px (gerade Breiten auf ganzen Koordinaten = scharf).
 * 1 px scharf nur mit Radius 8 auf der Pixelmitte: line1 (innerhalb von PX1_BEGIN … PX1_END), deckt Pixel x0…x1 / y0…y1 genau. */
#define PX1_BEGIN(c) do { DL_COLOR(c); DL_LINEW(8u); dlw(0x27000004u); DL_BEGIN(P_LINES); } while (0)
#define PX1_END()    do { DL_END(); dlw(0x27000000u); } while (0)
static void line1(uint32_t x0, uint32_t y0, uint32_t x1, uint32_t y1) { V16(x0 * 16u + 8u, y0 * 16u + 8u); V16(x1 * 16u + 8u, y1 * 16u + 8u); }
static void wave16(uint32_t x0, uint32_t yc, uint32_t a, int32_t gain, int32_t q) {   /* gain in %, q = Stufen je Halbwelle (0 = glatt) */
    dlw(0x27000004u);
    DL_BEGIN(P_LSTRIP);
    int32_t prev = 0x7FFFFFFF;
    for (uint32_t i = 0; i <= 96u; i++) {
        int32_t v = SIN96[i % 96u] * gain / 100;
        if (v > 4096) v = 4096;
        if (v < -4096) v = -4096;
        if (q) { int32_t r = (v * q + (v >= 0 ? 2048 : -2048)) / 4096; v = r * 4096 / q; }
        int32_t y = (int32_t)yc * 16 - v * (int32_t)a * 16 / 4096;
        if (q) y = (y + 8) & ~15;                         /* 12.12.: Stufen auf ganze Pixel (2 px scharf) */
        int32_t x = (int32_t)(x0 + i) * 16;
        if (q && prev != 0x7FFFFFFF && y != prev) V16(x, prev);   /* Stufe: erst waagrecht, dann senkrecht */
        V16(x, y);
        prev = y;
    }
    DL_END();
    dlw(0x27000000u);
}
static void g_drive(int32_t drv, uint32_t on, uint32_t y0) {     /* Overdrive: Sinus, der oben/unten abflacht */
    uint32_t yc = y0 + 40u, x0 = GX0 + 4u;
    DL_COLOR(C_BG); DL_LINEW(16u); DL_BEGIN(P_LINES); line(x0, yc, x0 + 96u, yc); DL_END();
    DL_COLOR(on ? C_W : C_MID); DL_LINEW(16u);
    wave16(x0, yc, 30u, 100 + (int32_t)sc(drv, 0, 10000, 400u), 0);
}
static void g_bits(int32_t bits, uint32_t on, uint32_t y0) {     /* Bit Depth: Sinus in Stufen */
    uint32_t yc = y0 + 40u, x0 = GX0 + 4u;
    int32_t q = bits >= 12 ? 0 : 1 << ((bits > 2 ? bits - 2 : 1) / 2);   /* Stufen je Halbwelle (4 Bit: 2 … 10 Bit: 16), ab 12 Bit glatt */
    DL_COLOR(C_BG); DL_LINEW(16u); DL_BEGIN(P_LINES); line(x0, yc, x0 + 96u, yc); DL_END();
    DL_COLOR(on ? C_W : C_MID); DL_LINEW(16u);
    wave16(x0, yc, 30u, 100, q);
}
static void g_grid(int32_t move, int32_t micro, uint32_t foc) {  /* Move/Micromove: vier Steps, Note um Micromove (1/24) verschoben */
    uint32_t x0 = GX0 + 4u, cw = 24u, y0 = 140u, y1 = 170u;
    for (uint32_t i = 0; i < 4u; i++) box(x0 + i * cw, y0, x0 + i * cw + cw - 2u, y1, C_DIM);
    int32_t xm = (int32_t)(x0 + cw) + micro;
    fill((uint32_t)xm, y0 + 4u, (uint32_t)xm + 10u, y1 - 4u, foc == 1u ? C_W : C_MID);
    DL_COLOR(foc == 1u ? C_W : C_MID); DL_LINEW(16u); DL_BEGIN(P_LINES); line(x0 + cw, y0 - 6u, x0 + cw, y1 + 6u); DL_END();
    uint32_t c = foc == 0u ? C_W : C_MID, y = 72u, xl = GX0 + 10u, xr = GX1 - 10u;   /* Move: Spur verschieben ← → */
    (void)move;
    DL_COLOR(c); DL_LINEW(16u); DL_BEGIN(P_LINES);
    line(xl, y, xr, y); line(xl, y, xl + 10u, y - 8u); line(xl, y, xl + 10u, y + 8u); line(xr, y, xr - 10u, y - 8u); line(xr, y, xr - 10u, y + 8u);
    DL_END();
}
/* ------------------------------------------------------------------ Seite */
static int order(int32_t i0, int32_t i1, int32_t *up, int32_t *lo) {
    for (uint32_t k = 0; k < 15u; k++) {
        if (KN_TOP[k] == i0 && KN_BOT[k] == i1) { *up = i0; *lo = i1; return 0; }
        if (KN_TOP[k] == i1 && KN_BOT[k] == i0) { *up = i1; *lo = i0; return 1; }
    }
    return -1;
}
static int take(uint32_t view, int32_t i0, int32_t i1, uint32_t sel, uint32_t wt) {   /* wt < 8: Sample-Paar der Spur wt (wave.c) */
    volatile pp_t *p = PP;
    if (p->magic != PP_MAGIC || !RAM_OK(view)) return 0;
    if (*(const volatile uint32_t *)(view + 0x10Cu) != PTAB) return 0;   /* nur Audio-Spuren (MIDI hat eine andere Tabelle) */
    int32_t up, lo; int sw = order(i0, i1, &up, &lo);
    if (sw < 0) return 0;
    int wave = up == 9 || up == 10 || up == 13;
    if (wave != (wt < 8u)) return 0;                      /* Sample-Paare nur ueber wave.c (Sample-Daten, Waveform-Spalten) */
    uint32_t t = sv_cur_track(), m = SEL_MASK & 0xFFu;
    if (!sv_view_on() && m) { t = 0; while (!((m >> t) & 1u)) t++; }   /* Review 11.12.: Mehrfach-Edit → erste gewaehlte Spur wie wave.c */
    if (wave) t = wt;
    if (t >= 8u) return 0;
    /* 13.12. (Detektiv): Granular frueher hier ausgeschlossen → alte Firmware-Seite fuer alle Knobs ausser Start/Attack. Jetzt Paarseite,
     * Werte aus dem Spurwert (pval). */
    p->i0 = (int8_t)up; p->i1 = (int8_t)lo; p->t = (uint8_t)t;
    p->foc = (uint8_t)((sel != 0u) != (sw != 0));
    p->kind = !wave ? 0u : sl_slices(SL->mode[t]) ? 4u : 3u;   /* 12.12.: Slicer volle Breite (Slices brauchen Platz) */
    p->drawn = MILLIS();
    return 1;
}
int pp_take(uint32_t view, int32_t i0, int32_t i1, uint32_t sel) { return take(view, i0, i1, sel, 8u); }
/* Nutzer 12.12.: Sample Start/End, Attack/Decay, Sample/Folder als Paare (Werte links, Vorschau rechts) – nur normale/Fixed-Spuren */
int pp_take_wave(uint32_t view, int32_t i0, int32_t i1, uint32_t sel, uint32_t t) { return t < 8u ? take(view, i0, i1, sel, t) : 0; }
static int32_t live_of(uint32_t t, uint32_t idx, int32_t v, uint32_t *mk) {   /* LFO-Wert (−100000 = keiner) */
    *mk = 0;
    int32_t s = PSLOT[idx];
    if (s < 0 || !lfo_tgt_mark || !lfo_ui_value) return -100000;
    *mk = lfo_tgt_mark(t, (uint32_t)s);
    if (!*mk) return -100000;
    int32_t lo, hi; plim(idx, &lo, &hi);
    return lfo_ui_value(t, (uint32_t)s, v, lo, hi);
}
/* ein Block links: Name, grosser Wert (Schrift nach Breite), Balken mit LFO-Punkt (lo == hi: kein Balken) */
/* Nutzer 12.12. (Geraet): skalierte Ueberschrift (8/7, bilinear) war unscharf → native Firmware-Fonts, Pixel fuer Pixel */
static void htext(uint32_t fi, uint32_t x, uint32_t y, const char *s) { CMD_TEXT(x, (int32_t)y, fh(fi), 0, s); }
static void block(uint32_t b, uint32_t on, const char *nm, const char *vt, int32_t v, int32_t lo, int32_t hi, int32_t lv, uint32_t mk) {
    uint32_t yb = YB[b];
    char v_[32];
    { uint32_t i = 0, k = 0; while (vt[k] == ' ') k++;     /* 14.12. B12: Firmware-Listentexte haben Leerzeichen am Rand → kleinere Schrift als noetig */
      for (; vt[k] && i < sizeof v_ - 1u; i++, k++) v_[i] = vt[k];
      while (i && v_[i - 1u] == ' ') i--;
      v_[i] = 0; }
    DL_COLOR(on ? C_W : C_NAME2); htext(on ? 4u : 0u, TX0, yb, nm);
    uint32_t fi = 2u;
    if (tw(2u, v_) > TXR - TX0) fi = tw(1u, v_) <= TXR - TX0 ? 1u : 0u;
    if (fi == 0u) fit(0u, v_, TXR - TX0);
    DL_COLOR(on ? C_W : C_VAL2);
    CMD_TEXT(TX0, (int32_t)(yb + 24u + (fi == 2u ? 0u : fi == 1u ? 6u : 12u)), fh(fi), 0, v_);
    uint32_t by = yb + 78u;
    if (lo < hi) {
        uint32_t x1 = TXR, xv = TX0 + sc(v, lo, hi, x1 - TX0), xm = (TX0 + x1) / 2u;
        int bi = lo < 0;
        DL_LINEW(16u * 2u);
        DL_COLOR(C_BG); DL_BEGIN(P_LINES); line(TX0, by, x1, by); DL_END();
        DL_COLOR(on ? C_W : C_NAME2); DL_BEGIN(P_LINES);
        if (bi) line(xm < xv ? xm : xv, by, xm < xv ? xv : xm, by); else line(TX0, by, xv, by);
        DL_END();
        if (bi) { DL_COLOR(C_MID); DL_LINEW(16u); DL_BEGIN(P_LINES); line(xm, by - 4u, xm, by + 4u); DL_END(); }
        if (mk) {                                         /* Nutzer 11.12.: LFO nur als Punkt auf dem Balken (kein Punkt vor dem Namen) */
            if (lv == -100000) lv = v;
            DL_COLOR(mk & 0xFFFFFFu); DL_POINTSZ(16u * 4u); DL_BEGIN(P_POINTS); DL_V2F(TX0 + sc(lv, lo, hi, x1 - TX0), by); DL_END();
        }
    }
    if (on) { DL_COLOR(C_W); DL_LINEW(16u * 2u); DL_BEGIN(P_LINES); line(5u, yb + 2u, 5u, yb + 80u); DL_END(); }   /* zeigt auf die Taste links */
}
/* Liste rechts: Eintrag cur in der Mitte, je zwei Nachbarn; name(k) liefert den Text. Lage als Laufleiste. */
static void vlist(const char *(*name)(uint32_t, uint32_t, char *, uint32_t), uint32_t ctx, int32_t cur, int32_t lo, int32_t hi, uint32_t on, int approx) {
    char b[32];
    for (int32_t d = -2; d <= 2; d++) {
        int32_t x = cur + d;
        if (x < lo || x > hi) continue;
        uint32_t y = 111u + (uint32_t)(d * 30) - 11u;
        const char *s_ = name(ctx, (uint32_t)x, b, sizeof b);
        if (s_ != b) { uint32_t i = 0; for (; s_[i] && i < sizeof b - 1u; i++) b[i] = s_[i]; b[i] = 0; }
        rf_fit(26u, b, GX1 - GX0 - 6u);
        if (d == 0) {                                     /* Review 11.12.: ROM-Schrift 26 auch hier, sonst "Group With .." */
            /* Nutzer 11.12.: kein grauer Kasten – Klammer wie der Fokus-Strich der Paare, Schrift hellweiss */
            DL_COLOR(on ? C_W : C_MID); DL_LINEW(16u * 2u); DL_BEGIN(P_LINES); line(GX0 - 1u, y + 2u, GX0 - 1u, y + 24u); DL_END();
            DL_COLOR(approx || !on ? C_MID : C_W); CMD_TEXT(GX0 + 5u, (int32_t)y + 4, 26u, 0, b);
        } else {
            DL_COLOR(d == -1 || d == 1 ? (on ? C_MID : C_DIM) : C_DIM); CMD_TEXT(GX0 + 5u, (int32_t)y + 4, 26u, 0, b);
        }
    }
    uint32_t ty0 = 34u, ty1 = 188u, th = 14u, ty = ty0 + sc(cur, lo, hi, ty1 - ty0 - th);
    DL_COLOR(C_BG); DL_LINEW(16u); DL_BEGIN(P_LINES); line(GX1 + 3u, ty0, GX1 + 3u, ty1); DL_END();
    DL_COLOR(on ? C_W : C_MID); DL_BEGIN(P_LINES); line(GX1 + 3u, ty, GX1 + 3u, ty + th); DL_END();
}

/* ------------------------------------------------------------------ Filtertypen (filter.c) */
const char *flt_name(uint32_t k) __attribute__((weak));
uint32_t flt_count(void) __attribute__((weak));
uint32_t flt_type(uint32_t t) __attribute__((weak));
void flt_set(uint32_t t, uint32_t k) __attribute__((weak));
int wv_pp_on(void);
volatile uint32_t *sv_dirty_flag(void);
static uint32_t ftype(uint32_t t) { return flt_type ? flt_type(t) : 0u; }
/* Firmware-Text "Low-Pass 40" / "High-Pass 40" → Name der Seite des Typs */
static void cut_text(uint32_t type, char *v, uint32_t max) {
    static const char *const SIDE[6][2] = { { 0, 0 }, { "LP 24dB", "HP 24dB" }, { "Ladder LP", "Ladder HP" }, { "Band-Pass", "Notch" },
                                            { "MS-20 LP", "MS-20 HP" }, { "Vowel", "Vowel Hi" } };
    if (type == 0u || type > 5u) return;
    uint32_t hp = v[0] == 'H', sp = 0;
    if (v[0] != 'L' && v[0] != 'H') return;
    while (v[sp] && v[sp] != ' ') sp++;
    if (!v[sp]) return;
    char num[12]; uint32_t k = 0;
    for (uint32_t i = sp; v[i] && k < sizeof num - 1u; i++) num[k++] = v[i];
    num[k] = 0;
    const char *p = SIDE[type][hp]; uint32_t n = 0;
    while (*p && n < max - 1u) v[n++] = *p++;
    for (uint32_t i = 0; num[i] && n < max - 1u; i++) v[n++] = num[i];
    v[n] = 0;
}
/* Vowel: Lage der Formanten auf der Kurve (log. 50 Hz … 25 kHz, in 1/1000 der Breite), Zeilen A E I O U */
static const int16_t VOWX[5][3] = { { 444, 503, 651 }, { 333, 565, 633 }, { 270, 602, 654 }, { 352, 444, 647 }, { 300, 423, 629 } };
static int32_t vow_x(int32_t cut, uint32_t i, uint32_t w) {
    int32_t a = cut < 0 ? 10000 + cut : cut;               /* Reglerlage 0 … 10000 je Seite */
    int32_t pos = a * 4, k = pos / 10000, fr = pos % 10000;
    if (k > 3) { k = 3; fr = 10000; }
    int32_t v = VOWX[k][i] + (VOWX[k + 1][i] - VOWX[k][i]) * fr / 10000;
    if (cut > 0) v += 36;                                   /* rechts: Formanten ×1.25 ≈ +0.32 Oktaven */
    return v * (int32_t)w / 1000;
}
/* Kurve oben rechts (Form je Typ), darunter alle Typen; der Encoder waehlt (Nutzer 11.12.) */
static void g_filter(int32_t cut, int32_t res, uint32_t foc, uint32_t type) {
    uint32_t x0 = GX0 + 2u, x1 = GX1 - 2u, w = x1 - x0, yf = 70u, yb = 124u;
    uint32_t f = (uint32_t)(cut < 0 ? -cut : cut);
    uint32_t xk = cut < 0 ? x0 + w - (w * f) / 10000u : x0 + (w * f) / 10000u;
    uint32_t pk = sc(res, 0, 10000, 30u);
    int32_t sl = type == 1u || type == 2u ? 6 : 3;          /* 24 dB: doppelt so steil */
    if (type == 4u) pk = pk * 3u / 2u;                      /* MS-20: kraeftigere Spitze */
    DL_COLOR(C_BG); DL_LINEW(16u); DL_BEGIN(P_LINES); line(x0, yf, x1, yf); DL_END();
    DL_COLOR(foc == 0u ? C_W : 0xBDBDBDu); DL_LINEW(32u); DL_BEGIN(P_LSTRIP);
    for (uint32_t x = x0; x <= x1; x += 2u) {
        int32_t y = (int32_t)yf, d = (int32_t)x - (int32_t)xk, ad = d < 0 ? -d : d;
        if (type == 5u) {                                   /* Vowel: drei Formant-Spitzen, Lage aus dem Regler (wie filter.c) */
            y = (int32_t)yb - 6;
            int32_t best = 0;
            for (uint32_t i = 0; i < 3u; i++) {
                int32_t fx = vow_x(cut, i, w), dd = (int32_t)x - (int32_t)(x0 + (uint32_t)fx); if (dd < 0) dd = -dd;
                int32_t hh = (i == 0u ? 52 : i == 1u ? 40 : 28) + (int32_t)pk / 2, wd = 10 - (int32_t)pk / 5;
                if (dd < wd) { int32_t v_ = hh * (wd - dd) / wd; if (v_ > best) best = v_; }
            }
            y -= best;
        } else if (type == 3u && cut < 0) {                        /* Bandpass: Spitze bei xk, beidseitig abfallend */
            int32_t wd = 6 + (int32_t)(30u - pk) / 2;
            y += ad <= wd ? ad * ad / (2 * wd) : ad * 2 - wd * 3 / 2;
        } else if (type == 3u && cut > 0) {                 /* Notch: Kerbe bei xk */
            int32_t wd = 4 + (int32_t)(30u - pk) / 3;
            if (ad < wd) y += (wd - ad) * 54 / wd;
        } else {
            if (cut < 0 && x > xk) y += (int32_t)(x - xk) * sl;
            if (cut > 0 && x < xk) y += (int32_t)(xk - x) * sl;
            if (cut != 0 && ad < 14) y -= (int32_t)pk * (14 - ad) / 14;
        }
        if (y > (int32_t)yb) y = (int32_t)yb;
        if (y < 30) y = 30;
        DL_V2F(x, (uint32_t)y);
    }
    DL_END();
    if (cut != 0 && type != 3u && type != 5u) {
        DL_COLOR(foc == 1u ? C_W : C_DIM); DL_POINTSZ(16u * 4u); DL_BEGIN(P_POINTS); DL_V2F(xk, yf - pk); DL_END();
    }
    uint32_t n = flt_count ? flt_count() : 1u, k0 = type >= 1u ? type - 1u : 0u;   /* Fenster aus vier Zeilen, scrollt mit */
    if (n > 4u && k0 > n - 4u) k0 = n - 4u;
    if (n <= 4u) k0 = 0u;
    if (n > 4u) {                                           /* Laufleiste wie bei den Listen */
        uint32_t ty0 = 134u, ty1 = 202u, th = (ty1 - ty0) * 4u / n, ty = ty0 + (ty1 - ty0 - th) * k0 / (n - 4u);
        DL_COLOR(C_BG); DL_LINEW(16u); DL_BEGIN(P_LINES); line(GX1 + 3u, ty0, GX1 + 3u, ty1); DL_END();
        DL_COLOR(C_MID); DL_BEGIN(P_LINES); line(GX1 + 3u, ty, GX1 + 3u, ty + th); DL_END();
    }
    for (uint32_t k = k0; k < n && k < k0 + 4u; k++) {     /* gewaehlter Typ hell hinterlegt */
        uint32_t y = 134u + 17u * (k - k0);
        char b[24]; const char *s_ = flt_name ? flt_name(k) : "Classic 12dB"; uint32_t i = 0;
        for (; s_[i] && i < sizeof b - 1u; i++) b[i] = s_[i];
        b[i] = 0; rf_fit(26u, b, GX1 - GX0 - 6u);
        if (k == type) { DL_COLOR(C_W); DL_LINEW(16u * 2u); DL_BEGIN(P_LINES); line(GX0 - 1u, y + 1u, GX0 - 1u, y + 17u); DL_END(); }   /* Klammer statt Kasten */
        else DL_COLOR(C_DIM);
        CMD_TEXT(GX0 + 5u, (int32_t)y, 26u, 0, b);
    }
}
static const char *opt_name(uint32_t idx, uint32_t x, char *b, uint32_t n) { fmt_fw(idx, (int32_t)x, b, n); return b; }

/* ------------------------------------------------------------------ Randomize (wave.c rz_view_hook) */
static uint32_t rz_list(const volatile pp_t *p) { return *(const volatile uint32_t *)(p->rz_midi ? PP_RZ_LIST_MIDI : PP_RZ_LIST_AUD); }
static const char *rz_name(uint32_t base, uint32_t k, char *b, uint32_t n) {
    (void)b; (void)n;
    uint32_t q = *(const volatile uint32_t *)(base + 100u * k);
    return (q >= 0x1FFF0000u && q < 0x20040000u) || (q >= 0x400u && q < 0x100000u) ? (const char *)(uintptr_t)q : "";
}
static void txt(uint32_t src, char *d, uint32_t n) {
    uint32_t i = 0;
    for (; i < n - 1u; i++) { char c = *(const volatile char *)(src + i); if (!c) break; d[i] = c; }
    d[i] = 0;
}
static void rz_draw(volatile pp_t *p) {
    uint32_t v = p->view, foc = p->foc ? 1u : 0u;
    char n0[24], n1[24], v0[28], v1[34];
    txt(v + 0x74u, n0, sizeof n0); txt(v + 0x95u, n1, sizeof n1);
    if (!n0[0]) { n0[0] = 'A'; n0[1] = 'm'; n0[2] = 'o'; n0[3] = 'u'; n0[4] = 'n'; n0[5] = 't'; n0[6] = 0; }
    if (!n1[0]) { n1[0] = 'T'; n1[1] = 'y'; n1[2] = 'p'; n1[3] = 'e'; n1[4] = 0; }
    txt(v + 0x32u, v0, sizeof v0); txt(v + 0x53u, v1, sizeof v1);
    block(0u, foc == 0u, n0, v0, p->rz_amt, 0, 100, -100000, 0u);
    block(1u, foc == 1u, n1, v1, 0, 0, 0, -100000, 0u);
    if (p->rz_amt) {                                      /* Nutzer 11.12.: Vorschau laeuft → Hinweis (die Firmware setzt nach dem Einbacken 0 %) */
        uint32_t y = YB[1] + 70u;
        DL_COLOR(0xE0000Cu); DL_POINTSZ(16u * 4u); DL_BEGIN(P_POINTS); DL_V2F(TX0 + 4u, y + 9u); DL_END();
        DL_COLOR(C_W); CMD_TEXT(TX0 + 14u, (int32_t)y, 26u, 0, "Save to apply");
    }
    uint32_t base = rz_list(p);
    if (RAM_OK(base) || (base >= 0x400u && base < 0x100000u)) vlist(rz_name, base, p->rz_type, 0, p->rz_max, foc == 1u, 0);   /* Liste gehoert zum Typ: hell, wenn er den Knob hat */
}

/* ------------------------------------------------------------------ Funktions-Popup (wave.c fp_view_hook) */
static int has(const char *s, const char *w) {
    for (uint32_t i = 0; s[i]; i++) {
        uint32_t k = 0;
        while (w[k] && s[i + k] == w[k]) k++;
        if (!w[k]) return 1;
    }
    return 0;
}
static int32_t num(const char *s, uint32_t *q) {          /* erste Zahl ab *q (mit Vorzeichen), *q danach */
    uint32_t i = *q; int32_t x = 0, neg = 0;
    while (s[i] && !(s[i] >= '0' && s[i] <= '9')) { neg = s[i] == '-'; i++; }
    while (s[i] >= '0' && s[i] <= '9') x = x * 10 + (s[i++] - '0');
    *q = i;
    return neg ? -x : x;
}
static void ticks(uint32_t y0, uint32_t on, const int32_t *xs, const uint8_t *hs, uint32_t n) {   /* senkrechte Striche auf einer Grundlinie */
    /* 14.12. B1 (Nutzer: Linien nie deckend): auf das Pixelraster – Grundlinie 1 px, Striche 2 px, alle enden auf der Grundlinie */
    uint32_t yb = y0 + 62u, x0 = GX0 + 4u;
    PX1_BEGIN(C_BG); line1(x0, yb, x0 + 97u, yb); PX1_END();
    PX1_BEGIN(on ? C_W : C_MID);
    for (uint32_t i = 0; i < n; i++) if (xs[i] >= 0 && xs[i] <= 96) {
        uint32_t x = x0 + (uint32_t)xs[i];
        line1(x, yb, x, yb - hs[i]); line1(x + 1u, yb, x + 1u, yb - hs[i]);
    }
    PX1_END();
}
static void g_tempo(int32_t bpm, uint32_t on, uint32_t y0) {     /* Schlaege in einem festen Fenster von 2 s: schneller = dichter */
    int32_t xs[16]; uint8_t hs[16]; uint32_t n = 0;
    if (bpm < 20) bpm = 20;
    for (int32_t x = 0; n < 16u && x <= 96; n++) { xs[n] = x; hs[n] = 44u; x = (int32_t)(n + 1u) * 96 * 30 / bpm; }
    ticks(y0, on, xs, hs, n);
}
static void g_swing(int32_t sw, uint32_t on, uint32_t y0) {      /* acht Sechzehntel, jede zweite um den Swing verschoben (50 % = gerade) */
    /* 15.12. (Geraet, Nutzer: Striche ueberlappen bei 25 %): massstabsgetreu – das Off-Beat-Sechzehntel liegt bei sw % des Achtel-Paars
     * (24 px), also 6 … 18 px nach dem Schlag (vorher doppelt uebertrieben: bei 25 % 1 px neben dem Schlag, 2-px-Striche deckten sich).
     * Firmware-Bereich 25 … 75 % (Formatter der Firmware). */
    int32_t xs[8]; uint8_t hs[8];
    if (sw < 25) sw = 25;
    if (sw > 75) sw = 75;
    int32_t off = (sw * 24 + 50) / 100;                      /* 6 … 18 */
    for (uint32_t i = 0; i < 8u; i++) { xs[i] = (int32_t)(i / 2u) * 24 + 2 + ((i & 1u) ? off : 0); hs[i] = (i & 1u) ? 24u : 44u; }
    ticks(y0, on, xs, hs, 8u);
}
static void g_level(uint32_t pc, uint32_t on, uint32_t y0) {     /* Master: Pegel als zehn steigende Balken */
    uint32_t lit = (pc * 10u + 50u) / 100u, yb = y0 + 62u;
    DL_LINEW(16u * 3u); DL_BEGIN(P_LINES);
    for (uint32_t i = 0; i < 10u; i++) {
        uint32_t x = GX0 + 8u + i * 10u, h = 8u + i * 4u;
        DL_COLOR(i < lit ? (on ? C_W : C_MID) : C_BG); line(x, yb, x, yb - h);
    }
    DL_END();
}
static void g_limit(uint32_t pc, const char *vt, uint32_t on, uint32_t y0) {   /* Limiter: Kennlinie, flach ab der Schwelle */
    uint32_t x0 = GX0 + 8u, yb = y0 + 66u, w = 88u, h = 56u;
    int off_ = has(vt, "Off") || pc == 255u;
    uint32_t kx = off_ ? w : w - (pc > 100u ? 100u : pc) * (w - 16u) / 100u;   /* mehr Limiter = frueher flach */
    DL_COLOR(C_BG); DL_LINEW(16u); DL_BEGIN(P_LINES); line(x0, yb, x0 + w, yb); line(x0, yb, x0, yb - h); DL_END();
    DL_COLOR(on ? C_W : C_MID); DL_LINEW(16u * 2u); DL_BEGIN(P_LSTRIP);
    DL_V2F(x0, yb); DL_V2F(x0 + kx, yb - kx * h / w); DL_V2F(x0 + w, yb - kx * h / w);
    DL_END();
}
static void g_length(int32_t len, uint32_t on, uint32_t y0) {    /* Track Length: 4 × 16 Steps, gefuellt bis zur Laenge */
    for (uint32_t r = 0; r < 4u; r++) for (uint32_t c = 0; c < 16u; c++) {
        uint32_t k = r * 16u + c, x = GX0 + 4u + c * 6u, y = y0 + 22u + r * 11u;
        fill(x, y, x + 4u, y + 8u, (int32_t)k < len ? (on ? C_W : C_MID) : C_BG);
    }
}
static void g_speed(const char *vt, uint32_t on, uint32_t y0) {  /* Track Speed "a/b": Abstand der Steps */
    uint32_t q = 0; int32_t a = num(vt, &q), b = 1;
    if (vt[q] == '/') b = num(vt, &q);
    if (a <= 0) a = 1;
    if (b <= 0) b = 1;
    int32_t sp = 12 * b / a; if (sp < 4) sp = 4; if (sp > 48) sp = 48;   /* 15.12.: min. 4 px – 2-px-Striche behalten 2 px Luecke */
    int32_t xs[16]; uint8_t hs[16]; uint32_t n = 0;
    for (int32_t x = 0; x <= 96 && n < 16u; x += sp) { xs[n] = x; hs[n++] = 30u; }
    ticks(y0, on, xs, hs, n);
}
static void fp_gfx(const char *nm, const char *vt, uint32_t pc, uint32_t on, uint32_t y0) {
    uint32_t q = 0;
    if (has(nm, "Tempo")) g_tempo(num(vt, &q), on, y0);
    else if (has(nm, "Swing")) g_swing(num(vt, &q), on, y0);
    else if (has(nm, "Master")) g_level(pc > 100u ? 0u : pc, on, y0);
    else if (has(nm, "Limiter")) g_limit(pc, vt, on, y0);
    else if (has(nm, "Length")) g_length(num(vt, &q), on, y0);
    else if (has(nm, "Speed")) g_speed(vt, on, y0);
}
#define PM_TAB 0x0009F870u                                 /* Play-Mode-Namen (Flash), 0 Forward … 34 Pixelizer */
#define PM_N   35
static const char *pm_name(uint32_t base, uint32_t k, char *b, uint32_t n) {
    (void)b; (void)n;
    return (const char *)(uintptr_t)*(const volatile uint32_t *)(base + 4u * k);
}
static void fp_draw(volatile pp_t *p) {
    uint32_t v = p->view, foc = p->foc ? 1u : 0u;
    char nm[2][24], vt[2][28];
    txt(v + 0x74u, nm[0], sizeof nm[0]); txt(v + 0x95u, nm[1], sizeof nm[1]);
    txt(v + 0x32u, vt[0], sizeof vt[0]); txt(v + 0x53u, vt[1], sizeof vt[1]);
    for (uint32_t b = 0; b < 2u; b++) {
        uint32_t pc = b ? p->rz_type : p->rz_amt;
        if (!nm[b][0] && !vt[b][0]) continue;             /* Popup mit nur einem Block */
        int lst = has(nm[b], "Play Mode");
        block(b, b == foc, nm[b], vt[b], pc > 100u ? 0 : (int32_t)pc, 0, pc > 100u || lst ? 0 : 100, -100000, 0u);
    }
    for (uint32_t b = 0; b < 2u; b++) {                   /* Play Mode im Fokus: Liste rechts wie Repeat; sonst je Block eine Grafik */
        if (b == foc && has(nm[b], "Play Mode")) {
            int32_t k = b ? p->i1 : p->i0, hi = b && p->rz_max ? (int32_t)p->rz_max : PM_N - 1;
            if (hi > PM_N - 1) hi = PM_N - 1;
            if (k < 0) k = 0;
            if (k > hi) k = hi;
            vlist(pm_name, PM_TAB, k, 0, hi, 1u, 0);
            return;
        }
    }
    for (uint32_t b = 0; b < 2u; b++) fp_gfx(nm[b], vt[b], b ? p->rz_type : p->rz_amt, b == foc, YB[b]);
}

/* ------------------------------------------------------------------ Sample-Paare (Nutzer 12.12.)
 * Uebersicht aus den Min/Max-Spalten von wave.c (304 → 104 px), Zoom direkt aus den Sample-Daten, Hüllkurve wie sie klingt. */
#define GW (GX1 - GX0)
static uint32_t ux_(int32_t v, uint32_t idx) {            /* Parameterwert → x der Grafik */
    int32_t lo, hi; plim(idx, &lo, &hi);
    if (v < lo) v = lo;
    if (v > hi) v = hi;
    return GX0 + (uint32_t)(v - lo) * GW / (uint32_t)(hi - lo);
}
int32_t wv_pair_val(uint32_t idx);
volatile uint32_t *sv_play_state(void);
/* Texte der Waveform-Seite (wave.c): normale/Fixed-Spur und Sample/Folder ueber fixed4/fixed4_sample (t0 Start/Name, i0 Ende/Ordner,
 * t1 Attack/Laenge, i1 Decay/Position); Granular/Slicer: t0 = oberer, t1 = unterer Parameter, i0/i1 = Info */
static const volatile char *wtext(uint32_t t, uint32_t idx) {
    volatile wv_t *w = WV;
    if (SL_PLAIN(SL->mode[t]) || idx == 9u || idx == 15u)
        return idx == 10u || idx == 9u ? w->t0 : idx == 11u || idx == 15u ? w->i0 : idx == 13u ? w->t1 : w->i1;
    return idx == 10u || idx == 13u ? w->t0 : w->t1;
}
static int32_t sval(uint32_t t, uint32_t idx) { int ap; int32_t v = wv_pair_val(idx); return v != -32768 ? v : pval(t, idx, &ap); }
static void no_wave(uint32_t y0, uint32_t y1, const char *s) {
    uint32_t ym = (y0 + y1) / 2u;
    PX1_BEGIN(C_BG); line1(GX0, ym, GX1 - 1u, ym); PX1_END();
    DL_COLOR(C_NAME2); CMD_TEXT((GX0 + GX1) / 2u, (int32_t)ym - 9, 26u, OPT_CENTER, s);
}
/* Uebersicht: Spalten c0…c1 (von 304) auf x0…x1, innerhalb xa…xb hell; g = Huellkurve (0: keine) */
typedef struct { uint32_t x0, xa, xd, x1; } envg_t;
static uint32_t env_gain(const envg_t *e, uint32_t x) {    /* 0…256 */
    if (!e) return 256u;
    if (x < e->x0 || x > e->x1) return 0u;
    if (x < e->xa) return (x - e->x0) * 256u / (e->xa - e->x0);
    if (x > e->xd) return (e->x1 - x) * 256u / (e->x1 - e->xd);
    return 256u;
}
static void cols(uint32_t y0, uint32_t y1, uint32_t c0, uint32_t c1, uint32_t xa, uint32_t xb, const envg_t *e) {
    volatile wv_t *w = WV;
    uint32_t ym = (y0 + y1) / 2u, hh = (y1 - y0) / 2u, done = w->col < WV_W ? w->col : WV_W;
    if (c1 <= c0) c1 = c0 + 1u;
    for (uint32_t pass = 0; pass < 2u; pass++) {          /* 0: ausserhalb/ungeformt dunkel, 1: gespielt hell; 1 px je Spalte */
        PX1_BEGIN(pass ? C_W : (e ? C_BG : C_DIM));
        for (uint32_t x = GX0; x < GX1; x++) {
            uint32_t k0 = c0 + (x - GX0) * (c1 - c0) / GW, k1 = c0 + (x + 1u - GX0) * (c1 - c0) / GW;
            if (k1 <= k0) k1 = k0 + 1u;
            if (k1 > done) break;
            int32_t lo = 127, hi = -128;
            for (uint32_t k = k0; k < k1; k++) { if (w->mn[k] < lo) lo = w->mn[k]; if (w->mx[k] > hi) hi = w->mx[k]; }
            uint32_t in = x >= xa && x <= xb, g = 256u;
            if (pass && e) { g = env_gain(e, x); if (!g) continue; }
            else if (pass != in && !e) continue;
            int32_t a = ym - (hi * (int32_t)hh * (int32_t)g) / (128 * 256), b = ym - (lo * (int32_t)hh * (int32_t)g) / (128 * 256);
            if (b < a) b = a;
            line1(x, (uint32_t)a, x, (uint32_t)b);
        }
        PX1_END();
    }
}
/* Marker als Klammer (wie die Listen-Auswahl): Strich + Haken oben/unten zur Innenseite (dir +1 rechts, −1 links) */
static void marker(uint32_t x, uint32_t y0, uint32_t y1, uint32_t on, int dir) {
    /* Nutzer 12.12. (Geraet): filigraner – 1 px Strich + 1 px Haken (4 px) nach innen, 1 px schwarzer Abstand aussen */
    uint32_t xh = dir > 0 ? x + 4u : x - 4u;
    PX1_BEGIN(0x000000u); line1(dir > 0 ? x - 1u : x + 1u, y0, dir > 0 ? x - 1u : x + 1u, y1); PX1_END();   /* Abstand nur aussen: innen bleibt der Anschlag sichtbar */
    PX1_BEGIN(on ? C_W : C_MID); line1(x, y0, x, y1); line1(x, y0, xh, y0); line1(x, y1, xh, y1); PX1_END();
}
static void zwin(uint32_t y0, uint32_t y1, uint32_t w0, uint32_t span, uint32_t xa, uint32_t xb);
static void marker(uint32_t x, uint32_t y0, uint32_t y1, uint32_t on, int dir);
static void zoom(uint32_t y0, uint32_t y1, int32_t u, uint32_t idx, int end) {   /* Ausschnitt 1/16 um den Marker */
    volatile wv_t *w = WV;
    uint32_t fr = w->frames; const int16_t *d = (const int16_t *)(uintptr_t)w->data;
    if (!fr || !d) return;
    int32_t lo_, hi_; plim(idx, &lo_, &hi_);
    if (u < lo_) u = lo_;
    if (u > hi_) u = hi_;
    uint32_t f = (uint32_t)(((uint64_t)fr * (uint32_t)(u - lo_) * (0x10000u / (uint32_t)(hi_ - lo_ + 1))) >> 16);
    if (f >= fr) f = fr - 1u;
    uint32_t span = fr / 16u; if (span < 256u) span = fr < 256u ? fr : 256u;
    uint32_t w0 = f > span / 2u ? f - span / 2u : 0u;
    if (w0 + span > fr) w0 = fr - span;
    uint32_t xm = GX0 + (f - w0) * GW / span;
    zwin(y0, y1, w0, span, end ? GX0 : xm, end ? xm : GX1);
    marker(xm, y0, y1, 1u, end ? -1 : 1);
}
/* Ausschnitt w0 … w0+span der Sample-Daten auf 104 px, x in xa…xb hell, sonst gedimmt (1 px je Spalte) */
static void zwin(uint32_t y0, uint32_t y1, uint32_t w0, uint32_t span, uint32_t xa, uint32_t xb) {
    volatile wv_t *w = WV;
    uint32_t fr = w->frames; const int16_t *d = (const int16_t *)(uintptr_t)w->data;
    if (!fr || !d || !span) return;
    uint32_t ym = (y0 + y1) / 2u, hh = (y1 - y0) / 2u;
    PX1_BEGIN(C_BG); line1(GX0, ym, GX1 - 1u, ym); PX1_END();
    for (uint32_t pass = 0; pass < 2u; pass++) {
        PX1_BEGIN(pass ? C_W : C_DIM);
        for (uint32_t x = GX0; x < GX1; x++) {
            uint32_t in = x >= xa && x <= xb;
            if (in != pass) continue;
            uint32_t s0 = w0 + (x - GX0) * span / GW, s1 = w0 + (x + 1u - GX0) * span / GW;
            if (s1 <= s0) s1 = s0 + 1u;
            uint32_t st = (s1 - s0) / 24u + 1u;
            int32_t lo = 32767, hi = -32768;
            for (uint32_t i = s0; i < s1 && i < fr; i += st) { int32_t v = d[i]; if (v < lo) lo = v; if (v > hi) hi = v; }
            if (s1 < fr) { int32_t v = d[s1]; if (v < lo) lo = v; if (v > hi) hi = v; }   /* 14.12. B5: erstes Sample der naechsten Spalte → Linie ohne Luecke */
            if (lo > hi) continue;
            int32_t a = ym - ((hi >> 8) * (int32_t)hh) / 128, b = ym - ((lo >> 8) * (int32_t)hh) / 128;
            if (b < a) b = a;
            line1(x, (uint32_t)a, x, (uint32_t)b);
        }
        PX1_END();
    }
}
static uint32_t wave_ok(uint32_t y0, uint32_t y1) {
    volatile wv_t *w = WV;
    if (!w->frames || !w->data) { no_wave(y0, y1, "No Sample"); return 0u; }
    if (!w->col) { no_wave(y0, y1, "..."); return 0u; }
    return 1u;
}
static void g_se(uint32_t t, int32_t a, int32_t b, uint32_t foc) {   /* oben Uebersicht + Marker, unten Zoom um den gewaehlten Marker */
    const uint32_t ya0 = YB[0] + 4u, ya1 = YB[0] + 80u, yb0 = YB[1] + 4u, yb1 = YB[1] + 80u;
    (void)t;
    if (!wave_ok(ya0, ya1)) return;
    uint32_t xa = ux_(a, 10u), xb = ux_(b, 11u);
    if (xb < xa) xb = xa;
    cols(ya0, ya1, 0u, WV_W, xa, xb, 0);
    marker(xb, ya0, ya1, foc == 1u, -1); marker(xa, ya0, ya1, foc == 0u, 1);
    zoom(yb0, yb1, foc ? b : a, foc ? 11u : 10u, (int)foc);
}
static void g_ad(uint32_t t, int32_t ea, int32_t ed, uint32_t foc) {   /* gespielter Bereich gross, Waveform mal Huellkurve */
    const uint32_t y0 = YB[0] + 4u, y1 = YB[1] + 80u;
    if (!wave_ok(y0, y1)) return;
    int32_t a = sval(t, 10u), b = sval(t, 11u);
    uint32_t c0 = (ux_(a, 10u) - GX0) * WV_W / GW, c1 = (ux_(b, 11u) - GX0) * WV_W / GW;
    volatile wv_t *w = WV;
    if (sl_is_granular(SL->mode[t]) && w->br0 != 0xFFFFu) { c0 = w->br0; c1 = (uint32_t)w->br1 + 1u; }   /* Granular: Grain-Fenster */
    if (c1 <= c0 + 1u) c1 = c0 + 2u;
    if (c1 > WV_W) { c1 = WV_W; if (c0 >= c1 - 1u) c0 = c1 - 2u; }
    if (ea < 0) ea = 0;
    if (ed < 0) ed = 0;
    if (ea > 10000) ea = 10000;
    if (ed > 10000) ed = 10000;
    envg_t e; e.x0 = GX0; e.x1 = GX1 - 1u;
    uint32_t dx = e.x1 - e.x0;
    e.xa = e.x0 + dx * (uint32_t)ea / 10000u; e.xd = e.x1 - dx * (uint32_t)ed / 10000u;
    if (ea && ed && e.xd < e.xa) e.xa = e.xd = e.x0 + dx * (uint32_t)ea / (uint32_t)(ea + ed);
    cols(y0, y1, c0, c1, GX0, GX1, &e);
    uint32_t yt = y0 + 2u, yb = y1;
    PX1_BEGIN(C_MID); line1(e.xa, yt, e.xd, yt); PX1_END();   /* 12.12.: Plateau 1 px scharf, Rampen schraeg (geglaettet), gewaehlte 2 px */
    DL_COLOR(foc == 0u ? C_W : C_MID); DL_LINEW(foc == 0u ? 16u : 10u); DL_BEGIN(P_LINES); line(e.x0, yb, e.xa, yt); DL_END();
    DL_COLOR(foc == 1u ? C_W : C_MID); DL_LINEW(foc == 1u ? 16u : 10u); DL_BEGIN(P_LINES); line(e.xd, yt, e.x1, yb); DL_END();
}
static void g_sf(uint32_t t) {                            /* Sample/Folder: ganzes Sample, gespielter Bereich hell; Laenge oben, Position unten */
    const uint32_t y0 = YB[0] + 24u, y1 = YB[1] + 60u;
    volatile wv_t *w = WV;
    if (!wave_ok(y0, y1)) return;
    char s_[24]; txt((uint32_t)(uintptr_t)w->t1, s_, sizeof s_);
    DL_COLOR(C_MID); CMD_TEXT(GX0, (int32_t)YB[0] + 2, 26u, 0, s_);
    txt((uint32_t)(uintptr_t)w->i1, s_, sizeof s_); rf_fit(26u, s_, GW);
    CMD_TEXT(GX0, (int32_t)(YB[1] + 64u), 26u, 0, s_);
    int32_t a = sval(t, 10u), b = sval(t, 11u);
    uint32_t xa = ux_(a, 10u), xb = ux_(b, 11u);
    cols(y0, y1, 0u, WV_W, xa, xb < xa ? xa : xb, 0);
}
static void g_gr(uint32_t foc) {                          /* Granular: oben Sample + Grain-Fenster (Position … Size), unten das Grain gross */
    const uint32_t ya0 = YB[0] + 4u, ya1 = YB[0] + 80u, yb0 = YB[1] + 4u, yb1 = YB[1] + 80u;
    volatile wv_t *w = WV;
    if (!wave_ok(ya0, ya1)) return;
    if (w->br0 == 0xFFFFu) return;
    uint32_t xa = GX0 + (uint32_t)w->br0 * GW / WV_W, xb = GX0 + ((uint32_t)w->br1 + 1u) * GW / WV_W;
    if (xb < xa + 2u) xb = xa + 2u;
    if (xb > GX1 - 1u) xb = GX1 - 1u;
    cols(ya0, ya1, 0u, WV_W, xa, xb, 0);
    marker(xb, ya0, ya1, foc == 1u, -1); marker(xa, ya0, ya1, foc == 0u, 1);
    uint32_t fr = w->frames, q = fr / WV_W, r = fr % WV_W, c0 = w->br0, c1 = (uint32_t)w->br1 + 1u;   /* ohne 64-Bit-Division */
    uint32_t f0 = q * c0 + r * c0 / WV_W, f1 = q * c1 + r * c1 / WV_W;
    zwin(yb0, yb1, f0, f1 > f0 ? f1 - f0 : 1u, GX0, GX1);
}
/* Slicer (Nutzer 12.12.: volle Breite, wird der Engine gerecht): oben die zwei Werte nebeneinander wie die Paare (Fokus-Strich, Name,
 * Wert), darunter Infozeile und die Waveform 1:1 (304 × 120, Bitmap aus wave.c): ganzer Slice grau, gespielter Teil weiss, Klammern
 * an Start und Ende, Slice-Grenzen als kurze Striche oben/unten, Lesekopf. */
#define FS_Y   106u
static void fs_block(uint32_t x, uint32_t xr, uint32_t on, const char *nm, const char *v) {
    char b[28]; uint32_t i = 0;
    for (; v[i] && i < sizeof b - 1u; i++) b[i] = v[i];
    b[i] = 0;
    DL_COLOR(on ? C_W : C_NAME2); CMD_TEXT(x, 26, fh(on ? 4u : 0u), 0, nm);
    uint32_t fi = tw(1u, b) <= xr - x ? 1u : 0u;
    if (!fi) fit(0u, b, xr - x);
    DL_COLOR(on ? C_W : C_VAL2); CMD_TEXT(x, fi ? 48 : 54, fh(fi), 0, b);
    if (on) { DL_COLOR(C_W); DL_LINEW(16u * 2u); DL_BEGIN(P_LINES); line(x - 9u, 28u, x - 9u, 84u); DL_END(); }
}
/* "Start +0%" → Name "Start", Wert "+0%"; mit dflt: Name = dflt, Wert = ganzer Text (Sample/Folder) */
static void split_txt(const volatile char *s, char *nm, uint32_t nn, char *v, uint32_t nv, const char *dflt) {
    uint32_t q = 0, j = 0, k = 0;
    if (dflt) { for (; dflt[k] && k < nn - 1u; k++) nm[k] = dflt[k]; }
    else {
        while (s[q] && s[q] != ' ' && q < 23u) q++;
        if (s[q] == ' ') { for (; k < q && k < nn - 1u; k++) nm[k] = s[k]; q++; } else q = 0;
    }
    nm[k] = 0;
    for (; s[q] && j < nv - 1u && q < 24u; q++) v[j++] = s[q];
    v[j] = 0;
}
#define DL_HANDLE(h) ((void (*)(uint32_t))0x000009FDu)(h)
#define DL_SOURCE(a) ((void (*)(uint32_t))0x00000A1Du)(a)
#define DL_LAYOUT(f, s, h) ((void (*)(uint32_t, uint32_t, uint32_t))0x00000A3Du)((f), (s), (h))
#define DL_SIZE(fi, wx, wy, w, h) ((void (*)(uint32_t, uint32_t, uint32_t, uint32_t, uint32_t))0x00000A71u)((fi), (wx), (wy), (w), (h))
#define DL_SCXY(x, y) ((void (*)(uint32_t, uint32_t))0x00000B45u)((x), (y))
#define DL_SCSZ(w, h) ((void (*)(uint32_t, uint32_t))0x00000B71u)((w), (h))
#define FS_BMP_HANDLE 6u
#define FS_RAMG_BMP   0x000F0000u
static void fs_part(uint32_t x0, uint32_t x1, uint32_t c) {   /* Bitmap-Spalten x0…x1 (relativ, 0…303) in Farbe c */
    if (x1 < x0) return;
    DL_SCXY(8u + x0, FS_Y); DL_SCSZ(x1 - x0 + 1u, WV_H);
    DL_COLOR(c); DL_BEGIN(1u); DL_V2F(8u, FS_Y); DL_END();
}
static void fs_draw(volatile pp_t *p) {
    volatile wv_t *w = WV;
    uint32_t t = p->t, up = (uint32_t)p->i0, foc = p->foc ? 1u : 0u;
    char n0[16], v0[28], n1[16], v1[28];
    const char *N0 = up == 10u ? 0 : up == 13u ? 0 : "Sample", *N1 = up == 9u ? "Folder" : 0;
    split_txt(w->t0, n0, sizeof n0, v0, sizeof v0, N0);
    split_txt(up == 9u ? w->i0 : w->t1, n1, sizeof n1, v1, sizeof v1, N1);
    fs_block(14u, 156u, foc == 0u, n0, v0);
    fs_block(174u, 312u, foc == 1u, n1, v1);
    /* Infozeile: links Engine ("Slicer 16") bzw. Position im Ordner, rechts Laenge (Slice / Sample) */
    {
        char l_[24], r_[24];
        txt((uint32_t)(uintptr_t)(up == 9u ? w->i1 : w->i0), l_, sizeof l_); rf_fit(26u, l_, 140u);
        txt((uint32_t)(uintptr_t)(up == 9u ? w->t1 : w->i1), r_, sizeof r_); rf_fit(26u, r_, 150u);
        DL_COLOR(C_MID); CMD_TEXT(14, (int32_t)FS_Y - 20, 26u, 0, l_);
        CMD_TEXT(312, (int32_t)FS_Y - 20, 26u, OPT_RIGHTX, r_);
    }
    if (!w->frames || !w->upl) { DL_COLOR(C_NAME2); CMD_TEXT(160, (int32_t)FS_Y + 50, 26u, OPT_CENTER, w->frames ? "..." : "No Sample"); return; }
    if (w->nsl > 1u) {                                    /* 14.12. B3 (Nutzer): Slice-Grenzen durchgehend, schwaechstes Grau, 1 px, UNTER der Wellenform */
        uint32_t ya = FS_Y, yb = FS_Y + WV_H - 1u;
        PX1_BEGIN(C_BG);
        for (uint32_t k = 1; k < w->nsl && k < 64u; k++) {
            int32_t a, b; sl_bounds(t, k, w->nsl, 0x7FFF, &a, &b);
            if (a >= 0x7FFE) break;
            uint32_t px = 8u + ((uint32_t)a * WV_W + 0x3FFFu) / 0x7FFFu;
            line1(px, ya, px, yb);
        }
        PX1_END();
    }
    dlw(0x22000000u);                                     /* SAVE_CONTEXT (Scissor) */
    DL_HANDLE(FS_BMP_HANDLE); DL_SOURCE(FS_RAMG_BMP); DL_LAYOUT(2u, WV_STRIDE, WV_H); DL_SIZE(0u, 0u, 0u, WV_W, WV_H);
    fs_part(0u, WV_W - 1u, C_DIM);
    if (w->hl0 != 0xFFFFu && w->hl1 >= w->hl0) fs_part(w->hl0, w->hl1, C_MID);      /* ganzer Slice */
    if (w->br0 != 0xFFFFu && w->br1 >= w->br0) fs_part(w->br0, w->br1, C_W);        /* gespielter Teil */
    dlw(0x23000000u);                                     /* RESTORE_CONTEXT */
    uint32_t y0 = FS_Y, y1 = FS_Y + WV_H - 1u;
    if (w->br0 != 0xFFFFu && w->br1 >= w->br0) {
        uint32_t xa = 8u + w->br0, xb = 8u + w->br1 + 1u;
        if (up == 13u) {                                  /* Attack/Decay: Huelle ueber dem gespielten Teil */
            int32_t ea = sval(t, 13u), ed = sval(t, 14u);
            if (ea < 0) ea = 0;
            if (ed < 0) ed = 0;
            if (ea > 10000) ea = 10000;
            if (ed > 10000) ed = 10000;
            uint32_t dx = xb - xa, ea_ = xa + dx * (uint32_t)ea / 10000u, ed_ = xb - dx * (uint32_t)ed / 10000u;
            if (ea && ed && ed_ < ea_) ea_ = ed_ = xa + dx * (uint32_t)ea / (uint32_t)(ea + ed);
            PX1_BEGIN(C_MID); line1(ea_, y0 + 2u, ed_, y0 + 2u); PX1_END();
            DL_COLOR(foc == 0u ? C_W : C_MID); DL_LINEW(foc == 0u ? 16u : 10u); DL_BEGIN(P_LINES); line(xa, y1, ea_, y0 + 2u); DL_END();
            DL_COLOR(foc == 1u ? C_W : C_MID); DL_LINEW(foc == 1u ? 16u : 10u); DL_BEGIN(P_LINES); line(ed_, y0 + 2u, xb, y1); DL_END();
            marker(xb, y0, y1, 0u, -1); marker(xa, y0, y1, 0u, 1);
        } else {
            marker(xb, y0, y1, up == 10u && foc == 1u, -1); marker(xa, y0, y1, up == 10u && foc == 0u, 1);
        }
    }
    uint32_t pp = sv_play_state()[0];                    /* Lesekopf (px + 1) */
    if (pp && pp <= WV_W) { PX1_BEGIN(0xE0000Cu); line1(8u + pp - 1u, y0, 8u + pp - 1u, y1); PX1_END(); }
}
/* 13.12.: Slicer-Seite in View im Stil der Slicer-Step-Seite (Nutzer 12.12.: letzte Seite im alten Stil – roter Kasten, blaue Linien).
 * Texte aus wv_kb (slview.c): i0 = oberer Parameter, i1 = unterer, t1 = "Slice 3/16", t0 = Sample-Name; w->v13 3/4 = Fokus oben/unten,
 * 0 = Ruhe. Bedienung unveraendert, nur die Optik. */
uint32_t sv_beat_thr(uint32_t t);
uint32_t sv_focus_knob(void);
static void vs_split(const volatile char *s, char *nm, uint32_t nn, char *v, uint32_t nv) {
    if ((s[0] >= '0' && s[0] <= '9') || s[0] == '+' || s[0] == '-') {   /* Zahl vorn ("16 Slices  +46 ms", "115.7 BPM"): Name = erstes Wort */
        uint32_t q = 0, a = 0, b = 0;                     /* mit Buchstaben, Wert = Rest ohne dieses Wort */
        while (s[q] && q < 23u) {
            if ((q == 0u || s[q - 1u] == ' ') && ((s[q] >= 'A' && s[q] <= 'Z') || (s[q] >= 'a' && s[q] <= 'z'))) { a = q; b = q; while (s[b] && s[b] != ' ' && b < 23u) b++; break; }
            q++;
        }
        if (b > a) {
            uint32_t k = 0, j = 0;
            for (uint32_t i = a; i < b && k < nn - 1u; i++) nm[k++] = s[i];
            nm[k] = 0;
            for (uint32_t i = 0; s[i] && i < 24u && j < nv - 1u; i++) {
                if (i >= a && i <= b) continue;           /* Wort und ein Leerzeichen danach weg */
                v[j++] = s[i];
            }
            while (j && v[j - 1u] == ' ') j--;
            v[j] = 0;
            return;
        }
    }
    split_txt(s, nm, nn, v, nv, 0);
}
void pp_view_slicer(void) {
    volatile wv_t *w = WV;
    uint32_t t = w->track < 8u ? w->track : 0u, f = (uint32_t)w->v13;
    char n0[16], v0[28], n1[16], v1[28];
    vs_split(w->i0, n0, sizeof n0, v0, sizeof v0);
    vs_split(w->i1, n1, sizeof n1, v1, sizeof v1);
    fs_block(14u, 156u, f == 3u, n0, v0);
    fs_block(174u, 312u, f == 4u, n1, v1);
    {                                                     /* Infozeile: Slice links, Sample-Name rechts, VIEW (eingerastet) dazwischen */
        char l_[24], r_[24];
        txt((uint32_t)(uintptr_t)w->t1, l_, sizeof l_); rf_fit(26u, l_, 120u);
        txt((uint32_t)(uintptr_t)w->t0, r_, sizeof r_); rf_fit(26u, r_, 120u);
        DL_COLOR(C_MID); CMD_TEXT(14, (int32_t)FS_Y - 20, 26u, 0, l_);
        CMD_TEXT(312, (int32_t)FS_Y - 20, 26u, OPT_RIGHTX, r_);
        DL_COLOR(0x00CC66u); CMD_TEXT(160, (int32_t)FS_Y - 20, 26u, OPT_CENTERX, "VIEW");
    }
    if (!w->frames || !w->upl) { DL_COLOR(C_NAME2); CMD_TEXT(160, (int32_t)FS_Y + 50, 26u, OPT_CENTER, w->frames ? "..." : "No Sample"); return; }
    if (w->nsl > 1u) {                                    /* 14.12. B3 (Nutzer): Slice-Grenzen durchgehend, schwaechstes Grau, 1 px, UNTER der Wellenform */
        uint32_t ya = FS_Y, yb = FS_Y + WV_H - 1u;
        PX1_BEGIN(C_BG);
        for (uint32_t k = 1; k < w->nsl && k < 64u; k++) {
            int32_t a, b; sl_bounds(t, k, w->nsl, 0x7FFF, &a, &b);
            if (a >= 0x7FFE) break;
            uint32_t px = 8u + ((uint32_t)a * WV_W + 0x3FFFu) / 0x7FFFu;
            line1(px, ya, px, yb);
        }
        PX1_END();
    }
    dlw(0x22000000u);
    DL_HANDLE(FS_BMP_HANDLE); DL_SOURCE(FS_RAMG_BMP); DL_LAYOUT(2u, WV_STRIDE, WV_H); DL_SIZE(0u, 0u, 0u, WV_W, WV_H);
    fs_part(0u, WV_W - 1u, C_DIM);
    if (w->hl0 != 0xFFFFu && w->hl1 >= w->hl0) fs_part(w->hl0, w->hl1, C_MID);
    if (w->br0 != 0xFFFFu && w->br1 >= w->br0) fs_part(w->br0, w->br1, C_W);
    dlw(0x23000000u);
    uint32_t y0 = FS_Y, y1 = FS_Y + WV_H - 1u;
    if (w->br0 != 0xFFFFu && w->br1 >= w->br0) {           /* gewaehlter/gespielter Slice: Klammern, Huelle wenn gesetzt */
        uint32_t xa = 8u + w->br0, xb = 8u + w->br1 + 1u;
        int32_t ea = sval(t, 13u), ed = sval(t, 14u);
        if (ea < 0) ea = 0;
        if (ed < 0) ed = 0;
        if (ea > 10000) ea = 10000;
        if (ed > 10000) ed = 10000;
        if (ea || ed) {
            uint32_t dx = xb - xa, ea_ = xa + dx * (uint32_t)ea / 10000u, ed_ = xb - dx * (uint32_t)ed / 10000u;
            if (ea && ed && ed_ < ea_) ea_ = ed_ = xa + dx * (uint32_t)ea / (uint32_t)(ea + ed);
            DL_COLOR(C_MID); DL_LINEW(10u); DL_BEGIN(P_LINES);
            if (ea) line(xa, y1, ea_, y0 + 2u);
            if (ed) line(ed_, y0 + 2u, xb, y1);
            DL_END();
        }
        marker(xb, y0, y1, 0u, -1); marker(xa, y0, y1, 0u, 1);
    }
    if ((f == 3u || f == 4u) && sv_focus_knob() == 11u && sv_beat_thr(t)) {   /* Beat: Schwelle der Sensitivity, 1 px rot */
        int32_t half = (int32_t)(WV_H / 2u), amp = half - 1, o = ((int32_t)(sv_beat_thr(t) >> 8) * amp) / 128;
        if (o > amp) o = amp;
        PX1_BEGIN(0xE0000Cu);
        line1(8u, y0 + (uint32_t)(half - 1 - o), 8u + WV_W - 1u, y0 + (uint32_t)(half - 1 - o));
        line1(8u, y0 + (uint32_t)(half + o), 8u + WV_W - 1u, y0 + (uint32_t)(half + o));
        PX1_END();
    }
    uint32_t pp = sv_play_state()[0];                    /* Lesekopf */
    if (pp && pp <= WV_W) { PX1_BEGIN(0xE0000Cu); line1(8u + pp - 1u, y0, 8u + pp - 1u, y1); PX1_END(); }
}
void pp_draw(void) {
    volatile pp_t *p = PP;
    if (p->magic != PP_MAGIC) return;
    p->drawn = MILLIS();
    if (p->kind == 1u) { rz_draw(p); return; }
    if (p->kind == 2u) { fp_draw(p); return; }
    if (p->kind == 4u) { fs_draw(p); return; }            /* 12.12.: Slicer volle Breite */
    if (p->i0 < 0 || p->i0 > 21 || p->i1 < 0 || p->i1 > 21) return;
    uint32_t t = p->t, foc = p->foc ? 1u : 0u, fty = ftype(t);
    int32_t val[2]; int ap = 0;
    for (uint32_t b = 0; b < 2u; b++) {
        uint32_t idx = (uint32_t)(b ? p->i1 : p->i0);
        int a_; val[b] = pval(t, idx, &a_); ap |= a_;
        if (p->kind == 3u && wv_pair_val(idx) != -32768) val[b] = wv_pair_val(idx);   /* 12.12.: wie Texte und Marker der Waveform */
        char nm_[24], v_[28];
        { const char *n_ = p->kind == 3u && sl_is_granular(SL->mode[t]) && (idx == 10u || idx == 11u) ? (idx == 10u ? "Position" : "Size") : NAME[idx];   /* 12.12.: wie die Granular-Seite */
          uint32_t i = 0; for (; n_[i] && i < 23u; i++) nm_[i] = n_[i]; nm_[i] = 0; }
        uint32_t k = 0;
        if (a_) v_[k++] = '~';
        fmt_fw(idx, val[b], v_ + k, sizeof v_ - k);
        if (idx == 2u) cut_text(fty, v_ + k, sizeof v_ - k);
        if (p->kind == 3u) {                              /* 12.12.: Sample-Paar – Texte aus wave.c fixed4/fixed4_sample (ms, Ordnername) */
            const volatile char *s_ = wtext(t, idx);
            uint32_t q = 0;
            if (idx != 9u && idx != 15u) { while (s_[q] && s_[q] != ' ' && q < 23u) q++; if (s_[q] == ' ') q++; else q = 0; }   /* "Start 244 ms" → "244 ms" */
            if (s_[q]) { uint32_t j = 0; for (; s_[q] && j < sizeof v_ - 1u && q < 24u; q++) v_[j++] = s_[q]; v_[j] = 0; }
        }
        if (idx == 21u) {                                 /* Nutzer 11.12.: Move steht nicht im Step, die Firmware zaehlt selbst → ihr Text */
            uint32_t vw = p->view, o = *(const volatile int8_t *)(vw + 0x104u) == 21 ? 0x32u : *(const volatile int8_t *)(vw + 0x105u) == 21 ? 0x53u : 0u;
            if (o && RAM_OK(vw)) {
                txt(vw + o, v_, sizeof v_);
                int32_t x = 0, neg = 0; uint32_t q = 0;
                while (v_[q] && (v_[q] < '0' || v_[q] > '9') && v_[q] != '-') q++;
                if (v_[q] == '-') { neg = 1; q++; }
                while (v_[q] >= '0' && v_[q] <= '9') x = x * 10 + (v_[q++] - '0');
                val[b] = neg ? -x : x;
            }
        }
        int32_t lo = 0, hi = 0;
        if (has_bar(idx)) plim(idx, &lo, &hi);
        uint32_t mk = 0; int32_t lv = has_bar(idx) ? live_of(t, idx, val[b], &mk) : -100000;
        block(b, b == foc, nm_, v_, val[b], lo, hi, lv, mk);
    }
    uint32_t up = (uint32_t)p->i0;
    if (is_opt(up)) {
        uint32_t oi = (uint32_t)(foc ? p->i1 : p->i0);
        int32_t lo, hi; plim(oi, &lo, &hi);
        vlist(opt_name, oi, val[foc], lo, hi, 1u, ap);
        return;
    }
    switch (up) {
    case 0u:  g_stage(val[0], val[1], foc); break;
    case 6u:  g_keys(val[0], val[1], foc); break;
    case 2u:  g_filter(val[0], val[1], foc, fty); break;
    case 8u:  g_room(val[0], foc == 0u, YB[0]); g_echo(val[1], foc == 1u, YB[1]); break;
    case 5u:  g_drive(val[0], foc == 0u, YB[0]); g_bits(val[1], foc == 1u, YB[1]); break;
    case 21u: g_grid(val[0], val[1], foc); break;
    case 10u: if (p->kind == 3u) { if (sl_is_granular(SL->mode[t])) g_gr(foc); else g_se(t, val[0], val[1], foc); } break;
    case 13u: if (p->kind == 3u) g_ad(t, val[0], val[1], foc); break;
    case 9u:  if (p->kind == 3u) g_sf(t); break;
    default: break;
    }
}
/* Encoder auf der Filterseite: Filtertyp der Spur (Nutzer 11.12.). Eine Raste = ein Typ, am Ende stehen bleiben. */
int pp_enc(int delta) {
    volatile pp_t *p = PP;
    if (!delta || p->magic != PP_MAGIC || p->kind != 0u || p->i0 != 2 || !wv_pp_on() || !flt_set || !flt_count) return 0;
    uint32_t t = p->t, n = flt_count();
    int32_t k = (int32_t)ftype(t) + (delta > 0 ? 1 : -1);
    if (k < 0) k = 0;
    if (k >= (int32_t)n) k = (int32_t)n - 1;
    if ((uint32_t)k != ftype(t)) {
        flt_set(t, (uint32_t)k);
        volatile uint32_t *d = sv_dirty_flag();
        if (d && !*d) *d = 1u;                            /* engines.cfg speichern (slicer.c, nach SAVE_DELAY_MS) */
        p->dirty = 1;
    }
    return 1;
}
/* Hauptschleife: neu zeichnen nur, wenn ein LFO einen der beiden Werte bewegt (hoechstens 30 Bilder/s) */
int pp_poll(void) {
    volatile pp_t *p = PP;
    if (p->magic == PP_MAGIC && p->on && p->dirty) { p->dirty = 0; return 1; }   /* Filtertyp gewechselt */
    if (p->magic != PP_MAGIC || !p->on || p->kind != 0u || p->i0 < 0 || p->i0 > 21 || p->i1 < 0 || p->i1 > 21) return 0;
    if (MILLIS() - p->drawn < FRAME_MS) return 0;
    uint32_t sig = 0, any = 0;
    for (uint32_t b = 0; b < 2u; b++) {
        uint32_t idx = (uint32_t)(b ? p->i1 : p->i0), mk; int a_;
        int32_t lv = live_of(p->t, idx, pval(p->t, idx, &a_), &mk);
        if (mk) { any = 1; sig = sig * 31u + (uint32_t)lv + mk; }
    }
    if (!any || sig == p->sig) return 0;
    p->sig = sig;
    return 1;
}
