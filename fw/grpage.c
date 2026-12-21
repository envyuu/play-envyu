/* 0.3 – Granular-Seite im Haupt-UI (Nutzerentscheidungen 08.12.2026 abends).
 *
 * In View auf einer Granular-Spur (ohne gehaltenen Step) gehoeren 13 Knobs dieser Seite, je Knob genau ein Parameter
 * (keine oberen/unteren Belegungen mehr). Alle 15 Knobs gehoeren der Seite (wie DS/LFO, Nutzer 08.12.): Master (0) und Tempo (5)
 * sind hier frei (spaeter Granular-Parameter), die Firmware-Anzeige wuerde die Seite verlassen.
 * Stil wie die LFO-Seite: Feldraster an den Knob-Positionen, Wolke in der Mitte, Klammer-Reiter links (Taste links oben/unten bzw. Encoder):
 *   CLOUD: Jitter, Speed, Sample, Pitch Spray, Density / –, Grains, Position, Size, Shape / Direction, Scan, Attack, Decay, Spray
 *   (10.12.: Window → Shape, Density = Grains/s, Jitter neu, Decay = Ausklingen nach Notenende)
 *   SOUND: –, Microtune, Sample, Reverb, Delay / –, Volume, Pan, Drive, Bits / Filter, Resonance
 * Klangwerte (Attack, Decay, Size, SOUND) sind Spurwerte (fixed.c gtv_*), Position ist die Vorlage (neue Steps, Pads).
 * Shift + Drehen = LFO-Tiefe des Feldes (LFO der Spur). Gehaltener Step: Knobs wie bisher an die Firmware.
 * Wolke: Sample gedimmt (Bitmap aus wave.c, skaliert), Spray-Zone, Klammer um den Bereich, den die Wolke liest,
 * jedes laufende Grain als Punkt: x = Leseposition, Hoehe = Tonhoehe, Groesse = Grain-Laenge, Helligkeit = eigene Huelle,
 * Farbe = Richtung (vorwaerts dunkelblau, rueckwaerts magenta). Neu gezeichnet nur bei Aenderung bzw. mit 30 Bildern/s, solange
 * die Wolke klingt oder ein LFO ein Feld bewegt. Die Firmware zeichnet auf dieser Seite nichts dazwischen (Messung 08.12.:
 * eigener Code < 0,2 ms je Durchlauf; das Ruckeln kam vom Wechsel Firmware-Anzeige ↔ Ausblenden ↔ Neuzeichnen). */
#include <stdint.h>
#include "slicer.h"
#include "wave.h"
#include "grpage.h"
#include "romfont.h"

#define RAM_OK(p)   ((p) >= 0x1FFF0000u && (p) < 0x2003FF00u)
#define VT_OK(v)    ((v) >= 0x9A000u && (v) < 0xAE000u)
#define WV          ((volatile wv_t *)0x1FFF9B00u)
#define SL          ((volatile sl_t *)0x1FFF9800u)
#define MILLIS()    (*(volatile uint32_t *)0x20000D7Cu)
#define PTAB        0x1FFF7918u                          /* Parametertabelle Audio (22 × 0x20) */
#define DFLT        (*(const volatile uint32_t *)(0x1FFF450Cu + 0x7Cu))

#define CO_BEGIN()   ((void (*)(void))0x00000809u)()
#define CO_END()     ((void (*)(void))0x00000829u)()
#define CMD_TEXT(x, y, f, o, s) ((void (*)(uint32_t, int32_t, uint32_t, int32_t, const char *))0x00000C71u)((x), (y), (f), (o), (s))
#define DL_COLOR(c)  ((void (*)(uint32_t))0x00000971u)(c)
#define DL_V2F(x, y) ((void (*)(uint32_t, uint32_t))0x00000991u)((x), (y))
#define DL_BEGIN(p)  ((void (*)(uint32_t))0x00000B9Du)(p)
#define DL_END()     ((void (*)(void))0x00000BBDu)()
#define DL_LINEW(w)  ((void (*)(uint32_t))0x00000B25u)(w)
#define DL_POINTSZ(w) ((void (*)(uint32_t))0x00000B05u)(w)
#define DL_HANDLE(h) ((void (*)(uint32_t))0x000009FDu)(h)
#define DL_SOURCE(a) ((void (*)(uint32_t))0x00000A1Du)(a)
#define DL_LAYOUT(f, s, h) ((void (*)(uint32_t, uint32_t, uint32_t))0x00000A3Du)((f), (s), (h))
#define DL_SIZE(fi, wx, wy, w, h) ((void (*)(uint32_t, uint32_t, uint32_t, uint32_t, uint32_t))0x00000A71u)((fi), (wx), (wy), (w), (h))
#define DL_SCXY(x, y) ((void (*)(uint32_t, uint32_t))0x00000B45u)((x), (y))
#define DL_SCSZ(w, h) ((void (*)(uint32_t, uint32_t))0x00000B71u)((w), (h))
static void dlw(uint32_t w) {
    ((void (*)(uint32_t))0x00000EFDu)(w);
    volatile uint16_t *wp = (volatile uint16_t *)0x2000002Au;
    *wp = ((uint16_t (*)(uint32_t, uint32_t))0x000010FDu)(*wp, 4u);
}
#define DL_ALPHA(a)  dlw(0x10000000u | ((uint32_t)(a) & 255u))
#define P_BITMAPS 1u
#define P_POINTS 2u
#define P_LINES  3u
#define P_RECTS  9u
#define OPT_CENTER  0x600
#define OPT_CENTERY 0x400
#define OPT_RIGHTX  0x800
#define BMP_HANDLE  6u
#define RAMG_BMP    0x000F0000u

/* Raster wie die LFO-Seite, aber in View: Firmware-Kopf (y < 24) und -Fuss (y > 210) bleiben sichtbar */
#define FX0 24u
#define FW  59u
#define R0Y 25u
#define R1Y 128u
#define R2Y 166u
#define CX0 28u               /* Wolke */
#define CX1 316u
#define CY0 64u
#define CH  60u
#define C_OFF   0x3A3A3Au   /* 10.12. (Nutzer: kein Orange): Step gehalten → nicht lockbare Felder ausgegraut */
#define C_FOC   0x38B4FFu   /* 10.12. (Nutzer: Gelb irritiert): leuchtendes kaltes Blau statt Gelb */
#define C_ACC   0x0F4FA8u   /* 10.12. (Nutzer: mehr Saettigung): dunkles kaltes Meerblau */
#define C_FWD   0x0F4FA8u   /* Nutzer 08.12.: dunkles Blau; 10.12.: gesaettigtes Meerblau */
#define C_REV   0xE07AD8u
#define C_DRONE 0x5C46E8u   /* Nutzer 09.12.: Indigo statt Lila, abgesetzt vom Dunkelblau */
#define C_BR    0x2268D8u   /* 10.12.: Meerblau, eine Stufe heller fuer duenne Linien */
#define C_LIVE  0x5FA8FFu   /* 10.12.: klingende Koerner, leuchtend kalt */
#define FRAME_MS 33u
#define MIN_MS   20u

/* extern: granular.c / slicer.c / slview.c / fixed.c / lfo.c */
gr_cfg_t *gr_cfg(uint32_t t);
gr_t *gr_state(uint32_t t);
uint32_t gr_f2q16(uint32_t fbits);
int32_t wv_touched_param(uint32_t idx);
void sl_tv_apply(uint32_t t, int *c);
void sl_live_param(uint32_t t, uint32_t idx, int32_t x);
int  gtv_has(uint32_t t, uint32_t idx, int32_t *x);
void gtv_set(uint32_t t, uint32_t idx, int32_t x);
int  sv_shift(void);
int  sv_steps_held_now(void);
volatile uint32_t *sv_dirty_flag(void);
void sv_page_sample(uint32_t t, int dir);
void wv_redraw(void);
void wv_cur_name(char *d, uint32_t max);
int  lfo_tgt_knob(uint32_t t, uint32_t k, int delta) __attribute__((weak));
uint32_t lfo_tgt_mark(uint32_t t, uint32_t k) __attribute__((weak));
int32_t lfo_ui_value(uint32_t t, uint32_t k, int32_t base, int32_t lo, int32_t hi) __attribute__((weak));

enum { K_NONE, K_CFG, K_TV, K_POS, K_SMP, K_DIR, K_GDIR };   /* 10.12.: K_DIR = Wolke (Scan-Richtung), K_GDIR = Koerner */
enum { C_SPEED, C_RATE, C_PSPR, C_N, C_SPRAY, C_WIN, C_SCAN, C_JIT, C_LEN };   /* C_RATE = Density 0…100 (10.12.) */
typedef struct { const char *name; uint8_t kind, idx; int8_t tgt; } fd_t;
#define NO { 0, K_NONE, 0, -1 }
static const fd_t FD[2][15] = {
    { { "Jitter", K_CFG, C_JIT, 29 }, { "Speed", K_CFG, C_SPEED, 26 }, { "Sample", K_SMP, 0, -1 }, { "Pitch Spr", K_CFG, C_PSPR, 24 }, { "Density", K_CFG, C_RATE, 27 },
      { "Length", K_CFG, C_LEN, -1 }, { "Grains", K_CFG, C_N, 30 }, { "Position", K_POS, 10, 21 }, { "Size", K_TV, 11, 22 }, { "Shape", K_CFG, C_WIN, 28 },
      { "Direction", K_DIR, 0, -1 }, { "Scan", K_CFG, C_SCAN, 25 }, { "Attack", K_TV, 13, 12 }, { "Decay", K_TV, 14, 13 }, { "Spray", K_CFG, C_SPRAY, 23 } },   /* 10.12. (Nutzer): Size neben Position, Spray nach unten rechts */
    { NO, { "Tune", K_TV, 12, 6 }, { "Sample", K_SMP, 0, -1 }, { "Reverb", K_TV, 8, 9 }, { "Delay", K_TV, 7, 8 },
      NO, { "Volume", K_TV, 0, 0 }, { "Pan", K_TV, 1, 7 }, { "Drive", K_TV, 5, 4 }, { "Bits", K_TV, 4, 3 },
      { "Grain Dir", K_GDIR, 0, -1 }, { "Filter", K_TV, 2, 1 }, { "Reso", K_TV, 3, 2 }, NO, NO },
};
static const char *const TAB_NAME[2] = { "CLOUD", "SOUND" };
static const char *const DIR_NAME[4] = { "Fwd", "Bwd", "Bounce", "Walk" };          /* 10.12.: Bewegung der Wolke; kurz (Nutzer: „Backward“ ragte in den Reiter) */
static const char *const GDIR_NAME[4] = { "Fwd", "Rev", "P-Pong", "Rand" };       /* 10.12.: Leserichtung der Koerner, kurz (Randfeld) */
static const char *const LEN_NAME[8] = { "1/16", "1/8", "1/4", "1/2", "1 bar", "2 bars", "4 bars", "Next" };

/* Wertebereiche der Spurwerte (gemessen 08.12. im Emulator ueber FUN_0002cf94) */
static void tv_range(uint32_t idx, int32_t *lo, int32_t *hi) {
    *lo = 0; *hi = 10000;
    if (idx == 1u || idx == 2u || idx == 12u) *lo = -10000;
    if (idx == 4u) { *lo = 4; *hi = 16; }
    if (idx == 11u) *hi = 32767;
}
static int32_t tv_val(uint32_t t, uint32_t idx) {
    int32_t x;
    if (gtv_has(t, idx, &x)) return x;
    x = wv_touched_param(idx);
    return x != -32768 ? x : *(const volatile int16_t *)(PTAB + idx * 0x20u);
}
static int32_t cfg_get(uint32_t t, uint32_t id) {
    gr_cfg_t *c = gr_cfg(t);
    switch (id) {
    case C_SPEED: return c->speed ? c->speed : 100;
    case C_RATE:  return c->dens <= 100u ? c->dens : (int32_t)GR_DENS_DEF;
    case C_JIT:   return c->jit;
    case C_LEN:   return c->nlen < GR_NLEN_N ? c->nlen : 0;
    case C_SCAN:  return c->scan < 0 ? -c->scan : c->scan;
    case C_PSPR:  return c->pspray;
    case C_N:     return c->n;
    case C_SPRAY: return c->spray;
    case C_WIN:   return c->win;
    default:      return c->scan;
    }
}
static void cfg_range(uint32_t id, int32_t *lo, int32_t *hi) {
    static const int16_t L[9] = { 5, 0, 0, 1, 0, 0, 0, 0, 0 }, H[9] = { 200, 100, 24, 8, 100, 100, 100, 100, 7 };
    *lo = L[id]; *hi = H[id];
}
static uint32_t dir_get(uint32_t t) { return gr_cdir(gr_cfg(t)); }
static uint32_t gdir_get(uint32_t t) { gr_cfg_t *c = gr_cfg(t); int32_t m = SL->mode[t] - SL_GRAN; return c->pmode == 1u ? 3u : (uint32_t)(m < 0 ? 0 : m > 2 ? 2 : m); }
static void cdir_set(gr_cfg_t *c, uint32_t d) {          /* alte Ablage (pmode 2/3, negativer Scan) aufloesen, dann neu setzen */
    if (c->pmode >= 2u) c->pmode = 0u;
    if (c->scan < 0) c->scan = (int8_t)-c->scan;
    c->cdir = (uint8_t)d;
}
/* Gehaltene Steps (Nutzer 09.12.: Step druecken → diese Seite, wie DS): Position = Step. 09.12. Geraet: nicht mehr ueber den
 * Stellvertreter *(Auswahl+0x80) (am Geraet eine Kopie, Wert sprang zurueck), sondern direkt in die Steps (slview sv_held_param). */
int32_t sv_held_param(uint32_t t, uint32_t idx, int32_t delta, int32_t lo, int32_t hi, int32_t dflt);
static int32_t pos_dflt(void) { int32_t x = wv_touched_param(10u); return x == -32768 ? 0 : x; }
static int32_t pos_get(void) {
    volatile gp_t *g = gp_state();
    if (g && sv_steps_held_now()) { int32_t x = sv_held_param(g->t, 10u, 0, 0, 0x7FFF, pos_dflt()); if (x != -32768) return x < 0 ? 0 : x; }
    return pos_dflt();
}
/* 10.12.: Step-Locks (slview.c) */
int32_t sv_held_lkbits(uint32_t t);
int32_t sv_held_lock(uint32_t t, uint32_t idx, int32_t delta, int32_t lo, int32_t hi, int32_t tv, int32_t ptv, int *lk);
int32_t sv_held_len(uint32_t t, int delta, uint32_t trk, int *lk);
static int32_t tv_ptv(uint32_t t, uint32_t idx) { int pi = lk_partner(idx); return pi >= 0 ? tv_val(t, (uint32_t)pi) : 0; }
/* angezeigter Klangwert: mit gehaltenem Step dessen Lock, sonst Spurwert; *lk = 1 wenn der Step ihn speichert */
static int32_t tv_show(uint32_t t, uint32_t idx, int *lk) {
    *lk = 0;
    if (sv_steps_held_now() && lk_group(idx) >= 0) {
        int32_t lo, hi; tv_range(idx, &lo, &hi);
        int32_t x = sv_held_lock(t, idx, 0, lo, hi, tv_val(t, idx), tv_ptv(t, idx), lk);
        if (x != -32768) return x;
    }
    return tv_val(t, idx);
}

/* 14.12. (Geraet B15): Step gehalten ausserhalb der Granular-Seite (Paarseite, Firmware-Knob) → Lock im Step wie auf der
 * Granular-Seite. Vorher verwarf sv_chg_hook das Drehen ("Step traegt nur Position und Note"), Filter/Reso reagierten nicht.
 * delta = Firmware-Rasten (beschleunigt). 1 = verarbeitet. */
int gp_held_tv(uint32_t t, uint32_t idx, int delta) {
    if (t >= 8u || !delta || lk_group(idx) < 0 || !sv_steps_held_now()) return 0;
    int32_t lo, hi; tv_range(idx, &lo, &hi);
    int32_t st = idx == 4u ? 1 : (hi - lo) / 100;
    int ilk;
    int32_t x = sv_held_lock(t, idx, delta * st, lo, hi, tv_val(t, idx), tv_ptv(t, idx), &ilk);
    if (x == -32768) return 0;
    if (ilk) sl_live_param(t, idx, x); else sl_tv_apply(t, 0);
    { volatile uint32_t *d_ = sv_dirty_flag(); if (d_) *d_ = 1u; }
    wv_redraw();                                         /* 15.12. (Geraet: Bild stand still): die Firmware fuellt die Seite hier nicht neu → selbst zeichnen */
    return 1;
}

/* 14.12. B15: angezeigter Wert fuer die Paarseite: gehaltener Step mit Lock → Step-Wert (1), sonst 0 (Spurwert wie bisher) */
int gp_tv_held(uint32_t t, uint32_t idx, int32_t *x) {
    int lk; int32_t v;
    if (t >= 8u || lk_group(idx) < 0 || !sv_steps_held_now()) return 0;
    v = tv_show(t, idx, &lk);
    if (!lk) return 0;
    *x = v; return 1;
}

/* ------------------------------------------------------------------ Text */
static uint32_t put_s(char *b, uint32_t n, const char *s) { while (*s && n < 15u) b[n++] = *s++; return n; }
static uint32_t put_u(char *b, uint32_t n, uint32_t v) {
    char t[10]; uint32_t k = 0;
    do { t[k++] = (char)('0' + v % 10u); v /= 10u; } while (v && k < 10u);
    while (k && n < 15u) b[n++] = t[--k];
    return n;
}
static uint32_t put_i(char *b, uint32_t n, int32_t v) { if (v > 0) b[n++] = '+'; if (v < 0) { b[n++] = '-'; v = -v; } return put_u(b, n, (uint32_t)v); }
static void fmt_fw(uint32_t idx, int32_t x, char *d, uint32_t max) {      /* Formatter der Firmware (wie slview tmpl_text) */
    uint32_t obj = ((const volatile uint32_t *)(PTAB + idx * 0x20u))[4];
    d[0] = 0;
    if (!RAM_OK(obj)) { uint32_t n = put_i(d, 0, x); d[n] = 0; return; }
    const uint32_t *vt = (const uint32_t *)(uintptr_t)*(volatile uint32_t *)obj;
    /* Geraet 08.12.: Size/Attack/Decay laufen ueber unsere Formatter-Hooks (slicer.c fmt_any/fmt_gen → wv_note_fmt). Die
     * ueberschreiben die Notiz der Waveform (rec_t …), wv_kb sah „geaendert“ → neu zeichnen → wieder formatieren: Endlosschleife
     * (~150 Bilder/s, Widget-Manager setzt nie ein Bild zusammen → Anzeige steht, nur auf CLOUD). Notiz sichern und zurueck. */
    volatile wv_t *w = WV;
    uint8_t ok = w->rec_ok, hv = w->rec_have;
    uint32_t rt = w->rec_t, rs = w->rec_step; int32_t r10 = w->rec_v10, r11 = w->rec_v11;
    ((void (*)(uint32_t, int32_t, int32_t, char *, uint32_t, void *))vt[0])(obj, x, 0, d, max, 0);
    w->rec_ok = ok; w->rec_have = hv; w->rec_t = rt; w->rec_step = rs; w->rec_v10 = r10; w->rec_v11 = r11;
    d[max - 1u] = 0;
    uint32_t sk = 0, dl = 0;                              /* „High-Pass 6“ → „HP 6“, „Low-Pass …“ → „LP …“ (Feldbreite) */
    while (dl < max && d[dl]) dl++;
    if (dl > 10u && d[0] == 'H' && d[1] == 'i' && d[4] == '-' && d[9] == ' ') sk = 10u;
    if (dl > 9u && d[0] == 'L' && d[1] == 'o' && d[3] == '-' && d[8] == ' ') sk = 9u;
    if (sk) { d[0] = d[0] == 'H' ? 'H' : 'L'; d[1] = 'P'; d[2] = ' '; uint32_t i = 3; for (; d[sk + i - 3u] && i < max - 1u; i++) d[i] = d[sk + i - 3u]; d[i] = 0; }
    if (d[0] == 'G' && d[1] == 'r' && d[2] == 'a' && d[3] == 'i' && d[4] == 'n' && d[5] == ' ') {   /* Hook (sl_format) „Grain 120 ms“ → „120 ms“ */
        uint32_t i = 0; for (; d[i + 6u] && i < max - 1u; i++) d[i] = d[i + 6u]; d[i] = 0;
    }
}
/* Feld k: Name, Wert, Balken (0…1000, bi = um die Mitte), LFO-Ziel; 0 = leer */
static int field(uint32_t t, uint32_t tab, uint32_t k, char *val, int32_t *bar, int *bi, int32_t *live, int *lk) {
    const fd_t *f = &FD[tab][k];
    int32_t v = 0, lo = 0, hi = 1, n = 0;
    *bi = 0; *live = -100000; *lk = 0;
    switch (f->kind) {
    case K_NONE: return 0;
    case K_SMP: { char nm[24]; wv_cur_name(nm, sizeof nm); uint32_t i = 0; for (; nm[i] && i < 11u; i++) val[i] = nm[i]; val[i] = 0; *bar = -1; return 1; }
    case K_DIR: { uint32_t d = dir_get(t); n = put_s(val, 0, DIR_NAME[d < 4u ? d : 0u]); val[n] = 0; *bar = -1; return 1; }
    case K_GDIR: { uint32_t d = gdir_get(t); n = put_s(val, 0, GDIR_NAME[d < 4u ? d : 0u]); val[n] = 0; *bar = -1; return 1; }
    case K_POS: v = pos_get(); *lk = sv_steps_held_now(); lo = 0; hi = 0x7FFF; n = put_u(val, 0, (uint32_t)v * 100u / 0x7FFFu); val[n++] = '%'; break;
    case K_CFG:
        v = cfg_get(t, f->idx); cfg_range(f->idx, &lo, &hi);
        if (f->idx == C_LEN && sv_steps_held_now()) { int32_t x = sv_held_len(t, 0, (uint32_t)v, lk); if (x >= 0) v = x; }   /* 10.12.: Length-Lock */
        if (f->idx == C_SCAN) { if (v) { n = put_u(val, 0, (uint32_t)v); val[n++] = '%'; } else n = put_s(val, 0, "Freeze"); }   /* 10.12.: ohne Minus, Richtung = Direction */
        else if (f->idx == C_LEN) n = put_s(val, 0, LEN_NAME[v & 7]);
        else if (f->idx == C_PSPR) { n = put_u(val, 0, (uint32_t)v); n = put_s(val, n, " st"); }
        else if (f->idx == C_N) n = put_u(val, 0, (uint32_t)v);
        else if (f->idx == C_RATE) {                     /* 10.12.: Grains je Sekunde (0,5 … 200), ganz oben „Max“ = so dicht wie Grains/Size */
            uint32_t g10 = gr_dens_gps10((uint32_t)v);
            if (!g10) n = put_s(val, 0, "Max");
            else { n = put_u(val, 0, g10 / 10u); if (g10 < 100u) { val[n++] = '.'; n = put_u(val, n, g10 % 10u); } n = put_s(val, n, "/s"); }
        }
        else { n = put_u(val, 0, (uint32_t)v); val[n++] = '%'; }
        break;
    case K_TV: {
        v = tv_show(t, f->idx, lk); tv_range(f->idx, &lo, &hi);
        fmt_fw(f->idx, v, val, 16u);
        *bi = lo < 0;
        *bar = ((v - lo) * 1000 / (hi - lo));
        if (f->tgt >= 0 && lfo_ui_value && lfo_tgt_mark && lfo_tgt_mark(t, (uint32_t)f->tgt)) {
            int32_t m = lfo_ui_value(t, (uint32_t)f->tgt, v, lo, hi);
            *live = ((m - lo) * 1000 / (hi - lo));
        }
        return 1;
    }
    }
    val[n] = 0;
    *bar = ((v - lo) * 1000 / (hi - lo ? hi - lo : 1));
    if (f->tgt >= 0 && lfo_ui_value && lfo_tgt_mark && lfo_tgt_mark(t, (uint32_t)f->tgt)) {
        int32_t m = lfo_ui_value(t, (uint32_t)f->tgt, f->kind == K_CFG && f->idx == C_SPRAY ? v * 100 : v,
                                 f->kind == K_CFG && f->idx == C_SPRAY ? 0 : lo, f->kind == K_CFG && f->idx == C_SPRAY ? 10000 : hi);
        if (f->kind == K_CFG && f->idx == C_SPRAY) m /= 100;
        *live = ((m - lo) * 1000 / (hi - lo ? hi - lo : 1));
    }
    return 1;
}

/* ------------------------------------------------------------------ Zustand */
static volatile gp_t *gs(void) { return gp_state(); }
int gp_active(void) {
    volatile gp_t *g = gs();
    volatile wv_t *w = WV;
    return g && g->on && w->magic == WV_MAGIC && w->on && w->view == 1u && w->track == g->t && g->t < 8u &&
           sl_is_granular(SL->mode[g->t]) && MILLIS() - g->seen < 250u;
}
static const volatile uint8_t *voice(uint32_t t) {
    uint32_t node = t < 8u ? SL->node[t] : 0u;
    if (!RAM_OK(node) || *(const volatile uint32_t *)node != 0x0009C59Cu) return 0;
    return (const volatile uint8_t *)(node + 0xD8u);
}
static uint32_t lvl_of(uint32_t t) {                     /* Pegel der Wolke (Attack/Decay), 0…65536; ohne Stimme voll (Nachleuchten) */
    gr_t *g = gr_state(t); const volatile uint8_t *st = voice(t);
    if (!g || !st || !st[0x18]) return 65536u;
    return g->lvl > 65536u ? 65536u : g->lvl;
}
static int cloud_on(uint32_t t) { const volatile uint8_t *st = voice(t); return st && st[0x18] && gr_state(t); }

/* Pruefsumme alles Angezeigten (ohne Texte) */
static uint32_t sig_now(uint32_t t, volatile gp_t *g) {
    uint32_t h = 2166136261u;
#define MIX(x) (h = (h ^ (uint32_t)(x)) * 16777619u)
    MIX(g->tab); MIX(g->foc); MIX(sv_shift()); MIX(t); MIX(WV->upl); MIX(WV->data); MIX(SL->mode[t]);
    const volatile uint8_t *c = (const volatile uint8_t *)gr_cfg(t);
    for (uint32_t i = 0; i < 16u; i++) MIX(c[i]);   /* 10.12. (Geraet): alle Bedienbytes bis Length (15) – vorher fehlten Direction/Length → kein Neuzeichnen */
    if (sv_steps_held_now()) {                          /* 10.12.: Step-Locks und Werte des gehaltenen Steps */
        MIX(0x5EEDu); MIX(sv_held_lkbits(t));
        for (uint32_t i = 0; i < 15u; i++) if (lk_group(i) >= 0) { int lk; MIX(tv_show(t, i, &lk)); }
    }
    MIX(cloud_on(t));
    MIX(pos_get());
    for (uint32_t i = 0; i < 22u; i++) { int32_t x; if (gtv_has(t, i, &x)) MIX(x); }
    if (lfo_tgt_mark) for (uint32_t k = 0; k < 34u; k++) MIX(lfo_tgt_mark(t, k));
    return h;
}
static int any_live(uint32_t t) {
    if (!lfo_tgt_mark) return 0;
    for (uint32_t k = 0; k < 15u; k++) { int8_t tg = FD[0][k].tgt; if (tg >= 0 && lfo_tgt_mark(t, (uint32_t)tg)) return 1; tg = FD[1][k].tgt; if (tg >= 0 && lfo_tgt_mark(t, (uint32_t)tg)) return 1; }
    return 0;
}

/* a·b/c ohne 64-Bit-Division (Bibliothek fehlt): a vorher so weit verkleinern, dass das Produkt in 32 Bit passt (Anzeige) */
static uint32_t mdiv(uint32_t a, uint32_t b, uint32_t c) {
    uint32_t sh = 0;
    while (b && (a >> sh) > 0xFFFFFFFFu / b) sh++;
    uint32_t cc = c >> sh;
    return cc ? ((a >> sh) * b) / cc : 0u;
}
static const uint16_t SEMI100[25] = { 100, 106, 112, 119, 126, 133, 141, 150, 159, 168, 178, 189, 200, 212, 224, 238, 252, 267, 283, 300, 317, 336, 356, 378, 400 };
/* 09.12. abends: Tonhoehe in Halbtoenen (1 px je Halbton) statt linear (1 Oktave tiefer war −40 px → alles am Rand) */
static int32_t semis(uint32_t num, uint32_t den) {
    if (!num || !den) return 0;
    int neg = num < den; uint32_t pct = neg ? mdiv(den, 100u, num) : mdiv(num, 100u, den);
    int32_t st = 0;
    while (pct >= 200u && st < 36) { pct /= 2u; st += 12; }
    uint32_t i = 0; while (i < 11u && SEMI100[i + 1u] <= pct) i++;
    st += (int32_t)i;
    return neg ? -st : st;
}
#define PITCH_M 16
/* 09.12. (Nutzer: „richtige Grains, Koerner“): jedes neu gestartete Grain merken – Lesebereich (Frames), Tonhoehe, Richtung,
 * Dauer, Window. Erkannt am Alter der Stimme (kleiner als beim letzten Blick = neues Grain); sv_poll laeuft oefter als das Bild. */
#define GLOW_MS 350u                                      /* Nachleuchten nach dem Ende des Grains */
static void grains_watch(uint32_t t, volatile gp_t *gp, uint32_t now) {
    gr_t *g = gr_state(t);
    const volatile uint8_t *st = voice(t);
    if (!g || !st || !st[0x18]) { gp->gact = 0; return; }
    uint32_t len = WV->frames, base = gr_f2q16(*(const volatile uint32_t *)(st + 0x3C));
    if (!len) return;
    gr_cfg_t *c = gr_cfg(t);
    for (uint32_t j = 0; j < GR_MAXG; j++) {
        uint32_t a = g->age[j], was = (gp->gact >> j) & 1u, on = g->act[j] && g->gl[j];
        if (on && (!was || a < gp->gage[j])) {
            uint32_t k = gp->gnext % GP_NP; gp->gnext = (uint8_t)((k + 1u) % GP_NP);
            uint32_t ginc = g->ginc[j], span = (uint32_t)(((uint64_t)g->gl[j] * ginc) >> 16), done = (uint32_t)(((uint64_t)a * ginc) >> 16);
            int32_t ip = g->ipos[j], d = g->dir[j] < 0 ? -1 : 1;
            int32_t L = (int32_t)len, dn = (int32_t)(done % len), sp = (int32_t)(span % len);   /* ohne 64-Bit-Division */
            int32_t lo = ip - d * dn;                                     /* Startpunkt des Grains */
            if (d < 0) lo -= sp;                                          /* rueckwaerts: liest von hinten zur Position */
            while (lo < 0) lo += L;
            while (lo >= L) lo -= L;
            int32_t dy = base ? semis(ginc, base) : 0;    /* Halbtoene gegen den gespielten Ton (Speed + Pitch Spray) */
            if (dy > PITCH_M) dy = PITCH_M;
            if (dy < -PITCH_M) dy = -PITCH_M;
            uint32_t ms = g->gl[j] / 441u; if (ms < 1u) ms = 1u; if (ms > 255u) ms = 255u;
            gp->gr[k].born = now - a / 44u; gp->gr[k].lo = (uint32_t)lo; gp->gr[k].span = span > len ? len : span;
            gp->gr[k].dy = (int8_t)dy; gp->gr[k].dir = (int8_t)d; gp->gr[k].ms10 = (uint8_t)ms; gp->gr[k].win = c->win;
            gp->gseed = (uint8_t)(gp->gseed * 73u + 41u); gp->gr[k].seed = gp->gseed;
            gp->glast = now;
        }
        gp->gage[j] = a;
        if (on) gp->gact = (uint8_t)(gp->gact | (1u << j)); else gp->gact = (uint8_t)(gp->gact & ~(1u << j));
    }
}

/* sv_poll: View auf Granular-Spur t, kein gehaltener Step → Seite. 1 = Seite aktiv (wave.c zeichnet sie). */
int gp_view(uint32_t t) {
    volatile gp_t *g = gs();
    if (!g || t >= 8u) return 0;
    uint32_t now = MILLIS();
    if (g->t != t) { g->t = (uint8_t)t; g->foc = 0; g->sig = 0; }
    g->on = 1; g->seen = now; g->polls++;
    if (!gp_active()) return 1;                          /* Widget noch nicht da (wv_kb im selben Durchlauf) */
    grains_watch(t, g, now);
    uint32_t s = sig_now(t, g);
    int anim = cloud_on(t) || any_live(t) || now - g->glast < GLOW_MS + 1000u;
    if ((s != g->sig && now - g->drawn >= MIN_MS) || (anim && now - g->drawn >= FRAME_MS)) {
        g->sig = s; g->drawn = now; wv_redraw();
    }
    return 1;
}

/* ------------------------------------------------------------------ Zeichnen */
static void tabs(uint32_t cur) {
    const uint32_t X = 13u;
    uint32_t n0 = 5u, n1 = 5u, lh[2] = { cur == 0u ? 15u : 12u, cur == 1u ? 15u : 12u };
    uint32_t h0 = n0 * lh[0], h1 = n1 * lh[1], tot = h0 + h1 + 14u, y = 117u - tot / 2u;
    for (uint32_t i = 0; i < 2u; i++) {
        uint32_t h = i ? h1 : h0, on = i == cur;
        DL_COLOR(on ? 0xFFFFFFu : 0x737373u);
        for (uint32_t j = 0; j < 5u; j++) { char ch[2] = { TAB_NAME[i][j], 0 }; CMD_TEXT(X, (int32_t)(y + j * lh[i] + lh[i] / 2u), on ? 27u : 26u, OPT_CENTER, ch); }
        if (on) {                                         /* Klammer wie die Reiter der LFO-Seite */
            int32_t y0 = (int32_t)y - 4, y1 = (int32_t)(y + h) + 2;
            const int32_t X0 = 3, X1 = 23, CL = 5;
            DL_COLOR(C_BR); DL_LINEW(16u); DL_BEGIN(P_LINES);
            DL_V2F(X0, y0); DL_V2F(X0 + CL, y0); DL_V2F(X0, y0); DL_V2F(X0, y0 + CL);
            DL_V2F(X1, y0); DL_V2F(X1 - CL, y0); DL_V2F(X1, y0); DL_V2F(X1, y0 + CL);
            DL_V2F(X0, y1); DL_V2F(X0 + CL, y1); DL_V2F(X0, y1); DL_V2F(X0, y1 - CL);
            DL_V2F(X1, y1); DL_V2F(X1 - CL, y1); DL_V2F(X1, y1); DL_V2F(X1, y1 - CL);
            DL_END();
        }
        y += h + 14u;
    }
}
/* 09.12. abends (Nutzer: Weite nicht sichtbar): Wolke zeigt hoechstens 2 s um die Position (Zoom), sonst das ganze Sample.
 * V0 = erster sichtbarer Frame, VS = sichtbare Frames; xof/xin rechnen in diesem Ausschnitt. */
#define VIEW_MAX 88200u
#define V0 (gs()->vv0)
#define VS (gs()->vvs ? gs()->vvs : 1u)
static int32_t xrel(uint32_t f) {                         /* Frame → x relativ zu CX0 (kann ausserhalb liegen) */
    uint32_t v0 = V0, vs = VS;
    return f >= v0 ? (int32_t)mdiv(f - v0, CX1 - CX0, vs) : -(int32_t)mdiv(v0 - f, CX1 - CX0, vs);
}
static uint32_t xof(uint32_t f, uint32_t len) {          /* Frame → x in der Wolke, an den Rand geklemmt */
    (void)len; int32_t x = xrel(f);
    return CX0 + (uint32_t)(x < 0 ? 0 : x > (int32_t)(CX1 - CX0) ? (int32_t)(CX1 - CX0) : x);
}
static void half_bracket(uint32_t x, uint32_t y0, uint32_t y1, uint32_t col, int left) {
    const uint32_t CL = 5u;
    uint32_t xe = left ? x + CL : x - CL;
    DL_COLOR(col); DL_LINEW(16u); DL_BEGIN(P_LINES);
    DL_V2F(x, y0); DL_V2F(xe, y0); DL_V2F(x, y0); DL_V2F(x, y0 + CL);
    DL_V2F(x, y1); DL_V2F(xe, y1); DL_V2F(x, y1); DL_V2F(x, y1 - CL);
    DL_END();
}
static void bracket(uint32_t x0, uint32_t x1, uint32_t y0, uint32_t y1, uint32_t col) {
    uint32_t CL = (x1 - x0) / 3u; if (CL > 5u) CL = 5u; if (CL < 2u) CL = 2u;   /* schmale Klammer: kuerzere Ecken (sonst ueberlappend, „kaputt“) */
    DL_COLOR(col); DL_LINEW(16u); DL_BEGIN(P_LINES);
    DL_V2F(x0, y0); DL_V2F(x0 + CL, y0); DL_V2F(x0, y0); DL_V2F(x0, y0 + CL);
    DL_V2F(x1, y0); DL_V2F(x1 - CL, y0); DL_V2F(x1, y0); DL_V2F(x1, y0 + CL);
    DL_V2F(x0, y1); DL_V2F(x0 + CL, y1); DL_V2F(x0, y1); DL_V2F(x0, y1 - CL);
    DL_V2F(x1, y1); DL_V2F(x1 - CL, y1); DL_V2F(x1, y1); DL_V2F(x1, y1 - CL);
    DL_END();
}
/* Tonhoehe → Hoehe in der Wolke (wie die Grain-Punkte): Prozent der Grundtonhoehe → Pixel, begrenzt */
static void cloud(uint32_t t) {
    volatile wv_t *w = WV;
    const uint32_t W = CX1 - CX0, YM = CY0 + CH / 2u;
    uint32_t len = w->frames;
    if (!len) {
        gs()->vv0 = 0; gs()->vvs = 1u;
        DL_COLOR(0x262626u); DL_LINEW(16u); DL_BEGIN(P_LINES); DL_V2F(CX0, YM); DL_V2F(CX1, YM); DL_END();
        return;
    }
    /* Bereich der Wolke: Position … Position + Size; Spray streut darum */
    gr_cfg_t *c = gr_cfg(t);
    gr_par_t p; p.len = len; p.inc = 1u << 16;
    int lk11; int32_t pos = pos_get(), size = tv_show(t, 11u, &lk11);   /* 10.12. (Geraet): mit gehaltenem Step dessen Size-Lock */
    if (lfo_ui_value) { pos = lfo_ui_value(t, 21u, pos, 0, 0x7FFF); size = lfo_ui_value(t, 22u, size, 0, 0x7FFF); }
    gr_params(&p, pos, size, (int32_t)c->win * 100, (int32_t)c->spray * 100, 0);
    gr_t *g = gr_state(t);
    int on = cloud_on(t);
    uint32_t ctr = (on && g) ? g->cshow : p.center;
    /* Ausschnitt: hoechstens 2 s */
    /* 09.12. abends (Nutzer: „Position laeuft nicht“): Ausschnitt NICHT mittig um die Position (dann stand die Klammer still),
     * sondern proportional: Klammer bei x = Position/Laenge · Breite (0 % links, 100 % rechts); Zoom bleibt fuer Size/Spray */
    { uint32_t vs = len < VIEW_MAX ? len : VIEW_MAX, v0 = mdiv(ctr, len - vs, len);
      gs()->vv0 = v0; gs()->vvs = vs; }
    /* 09.12. abends (Nutzer): kein Hintergrund und keine Uebersichtsleiste, solange die Wolke klingt – Klammer + Koerner reichen.
     * 10.12. (Geraet: „Vorschau der Waveform fehlt“, ohne Klang sah man nichts): Sample gedimmt, solange die Wolke still ist,
     * heller bei Fokus auf Sample (Knob 2). Bitmap 304×120 (L4) aus wave.c, gezoomt auf den Ausschnitt V0…V0+VS. */
    { uint32_t sf = gs()->tab == 0u && gs()->foc == 3u;
      if (w->upl) {                                      /* 10.12. (Nutzer): Sample immer sichtbar (gedimmt), nicht nur bei stiller Wolke */
        uint32_t ta = mdiv(256u * WV_W, VS, len) / W; if (ta < 1u) ta = 1u;
        uint32_t tc = mdiv(V0, WV_W * 256u, len);
        DL_SCXY(CX0, CY0); DL_SCSZ(W, CH);
        DL_HANDLE(BMP_HANDLE); DL_SOURCE(RAMG_BMP); DL_LAYOUT(2u, WV_STRIDE, WV_H); DL_SIZE(1u, 0u, 0u, W, CH);
        dlw(0x15000000u | (ta & 0x1FFFFu)); dlw(0x17000000u | (tc & 0xFFFFFFu)); dlw(0x19000000u | (256u * WV_H / CH));   /* BITMAP_TRANSFORM_A / _C / _E */
        DL_COLOR(sf ? 0x6A6A6Au : 0x2E2E2Eu); DL_BEGIN(P_BITMAPS); DL_V2F(CX0, CY0); DL_END();
        dlw(0x15000100u); dlw(0x17000000u); dlw(0x19000100u);   /* Transform zurueck */
        DL_SCXY(0u, 0u); DL_SCSZ(2048u, 2048u);
      } }
    /* 09.12. (Nutzer): Klammer = Position … Position + Size; Spray streut die Koerner sichtbar daraus hinaus.
     * 10.12. (Nutzer: „wartet am Ende, sloppy“): die Engine liest im Kreis – ragt die Klammer ueber das Ende, kommt ihre rechte
     * Haelfte vorne wieder heraus (statt am Rand zusammengedrueckt zu werden). */
    uint32_t ce = ctr + (p.glen < len ? p.glen : len - 1u), xa = xof(ctr, len), colb = c->drone ? C_DRONE : C_BR;
    if (ce < len) {
        uint32_t xb = xof(ce < len ? ce : len, len);
        uint32_t b1 = xb < CX1 ? xb : CX1; if (b1 < xa + 4u) b1 = xa + 4u;
        bracket(xa, b1, CY0, CY0 + CH, colb);
    } else {
        uint32_t xb = CX0 + mdiv(ce - len, W, VS); if (xb < CX0 + 2u) xb = CX0 + 2u;   /* Ueberhang links ab dem Rand (auch gezoomt) */
        if (xb > CX1) xb = CX1;
        half_bracket(xa, CY0, CY0 + CH, colb, 1);          /* Anfang: Ecken nach rechts offen */
        half_bracket(xb, CY0, CY0 + CH, colb, 0);          /* Ende vorne: Ecken nach links */
    }
    /* 10.12. (Nutzer): kein weisser Lesekopf-Strich mehr – die linke Klammerkante ist die Position (Strich machte die Klammer „kaputt“) */
    /* 09.12. abends (Nutzer: „zerstoert die Immersion“): keine Tonhoehenachse/kein Band mehr – Hoehe der Koerner zeigt Speed/Pitch */
    /* 10.12. (Nutzer): kein Scan-Pfeil mehr – die Bewegung sieht man an der wandernden Klammer */
    /* 10.12. (Nutzer: „Punkt UND Schweif, ueberladen … Effekthascherei“): EIN Punkt je Grain. Er laeuft waehrend das Grain
     * klingt ueber dessen Lesestrecke (Richtung = Laufrichtung, Tempo = Speed), Hoehe = Tonhoehe (2 px je Halbton → Pitch Spray
     * streut die Punkte sichtbar auf und ab), Helligkeit = Huelle des Grains (Window), danach kurzes Nachleuchten am Endpunkt.
     * Keine Zufallshoehe, keine Pixelwolke, kein eigener Lesekopf mehr. Farbe: vorwaerts blau, rueckwaerts magenta, Fokus weiss. */
    volatile gp_t *gp = gs();
    if (!gp) return;
    uint32_t now = MILLIS(), fo = gp->foc, tb = gp->tab < 2u ? gp->tab : 0u;
    int hot = tb == 0u && (fo == 1u || fo == 2u || fo == 4u || fo == 5u || fo == 7u || fo == 9u || fo == 10u || fo == 15u);   /* Jitter, Speed, Pitch Spray, Density, Grains, Spray, Shape, Size */
    (void)on; (void)g;
    DL_LINEW(8u);                                         /* 10.12. (Nutzer: „kantiger, nicht rundlich-verschwommen“): Quadrate 3×3 px statt runder Punkte */
    DL_BEGIN(P_RECTS);
    for (uint32_t i = 0; i < GP_NP; i++) {
        uint32_t el = now - gp->gr[i].born, dur = (uint32_t)gp->gr[i].ms10 * 10u;
        if (!gp->gr[i].born || el >= dur + GLOW_MS) continue;
        uint32_t a, live = el < dur, ph = live ? el * 1000u / (dur ? dur : 1u) : 1000u;
        if (live) {                                       /* Huelle mit Window: Ein-/Ausblendung je win/2 % der Dauer */
            uint32_t f = (uint32_t)gp->gr[i].win * 5u; if (f < 20u) f = 20u; if (f > 500u) f = 500u;
            uint32_t env = ph < f ? ph * 1000u / f : ph > 1000u - f ? (1000u - ph) * 1000u / f : 1000u;
            a = 90u + 165u * env / 1000u;
        } else a = 90u * (GLOW_MS - (el - dur)) / GLOW_MS;
        a = a * (lvl_of(t) >> 8) / 256u;
        if (a < 8u) continue;
        int rev = gp->gr[i].dir < 0;
        uint32_t off = mdiv(gp->gr[i].span, rev ? 1000u - ph : ph, 1000u), f_ = gp->gr[i].lo + off;
        if (f_ >= len) f_ -= len;                         /* Lesestrecke laeuft im Kreis */
        int32_t xr_ = xrel(f_);
        if (xr_ < 0 || xr_ > (int32_t)W) continue;        /* ausserhalb des Ausschnitts */
        int32_t y = (int32_t)YM - 2 * gp->gr[i].dy;
        if (y < (int32_t)CY0 + 3) y = (int32_t)CY0 + 3;
        if (y > (int32_t)(CY0 + CH) - 3) y = (int32_t)(CY0 + CH) - 3;
        DL_COLOR(hot ? 0xFFFFFFu : live ? (rev ? 0xF2A9EEu : C_LIVE) : (rev ? C_REV : C_BR));
        DL_ALPHA(a);
        DL_V2F(CX0 + (uint32_t)xr_ - 1u, (uint32_t)y - 1u); DL_V2F(CX0 + (uint32_t)xr_ + 2u, (uint32_t)y + 2u);   /* Review: sonst nur 2 px */
    }
    DL_END();
    DL_ALPHA(255u);
}
void gp_draw(void) {
    volatile gp_t *g = gs();
    if (!g) return;
    uint32_t t = g->t, tab = g->tab < 2u ? g->tab : 0u;
    g->frames++;
    tabs(tab);
    cloud(t);
    char val[16];
    int held = sv_steps_held_now();
    for (uint32_t k = 0; k < 15u; k++) {
        int32_t bar, live; int bi, lk;
        if (!field(t, tab, k, val, &bar, &bi, &live, &lk)) continue;
        const fd_t *f = &FD[tab][k];
        uint32_t row = k / 5u, x0 = FX0 + (k % 5u) * FW, cx = x0 + FW / 2u, on = g->foc == k + 1u;
        uint32_t y0 = row == 0u ? R0Y : row == 1u ? R1Y : R2Y;
        /* 10.12. (Nutzer): Step gehalten → nicht lockbar = ausgegraut, lockbar = grau, im Step gespeichert = weiss + hellblau */
        int lkb = f->kind == K_POS || (f->kind == K_TV && lk_group(f->idx) >= 0) || (f->kind == K_CFG && f->idx == C_LEN);
        uint32_t cn = !held ? (on ? 0xFFFFFFu : 0x8C8C8Cu) : !lkb ? C_OFF : lk ? 0xFFFFFFu : 0x7A7A7Au;
        char nf[18]; { uint32_t i = 0; for (; f->name[i] && i < 15u; i++) nf[i] = f->name[i]; nf[i] = 0; }
        rf_fit(26u, nf, FW - 3u);                         /* 10.12.: echte Fontbreite */
        DL_COLOR(cn);
        CMD_TEXT(cx, (int32_t)(y0 + 6u), 26u, OPT_CENTER, nf);
        /* 11.12. (Nutzer): kein Lock-Punkt vor dem Namen mehr (hing in langen Namen); Lock = weisser Text + hellblauer, dickerer Balken */
        DL_COLOR(!held ? 0xFFFFFFu : !lkb ? C_OFF : lk ? 0xFFFFFFu : 0x8C8C8Cu);
        { uint32_t vf = rf_width(27u, val) <= FW - 4u ? 27u : 26u;   /* 10.12.: nach echter Breite: gross, sonst klein und notfalls gekuerzt */
          if (vf == 26u) rf_fit(26u, val, FW - 4u);
          CMD_TEXT(cx, (int32_t)(y0 + 20u), vf, OPT_CENTER, val); }
        uint32_t mk = (f->tgt >= 0 && lfo_tgt_mark) ? lfo_tgt_mark(t, (uint32_t)f->tgt) : 0u;
        if (bar < 0) continue;
        uint32_t b0 = x0 + 7u, b1 = x0 + FW - 7u, by = y0 + 31u, bm = (b0 + b1) / 2u;
        if (bar > 1000) bar = 1000;
        uint32_t xv = b0 + (b1 - b0) * (uint32_t)bar / 1000u;
        DL_LINEW(16u * 2u);
        DL_COLOR(0x262626u); DL_BEGIN(P_LINES); DL_V2F(b0, by); DL_V2F(b1, by); DL_END();
        if (held && lk) DL_LINEW(16u * 4u);                 /* 11.12.: gelockt = dicker */
        DL_COLOR(held && !lkb ? 0x262626u : held && lk ? C_LIVE : on ? C_FOC : C_ACC); DL_BEGIN(P_LINES);
        if (bi) { DL_V2F(bm, by); DL_V2F(xv, by); } else { DL_V2F(b0, by); DL_V2F(xv, by); }
        DL_END();
        if (bi) { DL_COLOR(0x6E6E6Eu); DL_LINEW(16u); DL_BEGIN(P_LINES); DL_V2F(bm, by - 3u); DL_V2F(bm, by + 3u); DL_END(); }
        if (mk) {                                          /* LFO: Punkt in seiner Farbe auf dem Balken (11.12.: nur dort) */
            if (live <= -100000) live = bar;
            if (live < 0) live = 0;
            if (live > 1000) live = 1000;
            DL_COLOR(mk & 0xFFFFFFu); DL_POINTSZ(16u * 3u); DL_BEGIN(P_POINTS); DL_V2F(b0 + (b1 - b0) * (uint32_t)live / 1000u, by); DL_END();
        }
    }
    if (gr_cfg(t)->drone) { DL_COLOR(C_DRONE); CMD_TEXT(CX0 + 3u, (int32_t)(CY0 + 6u), 26u, OPT_CENTERY, "DRONE"); }
}

/* ------------------------------------------------------------------ Bedienung */
static void dirty(void) { volatile uint32_t *d = sv_dirty_flag(); if (d) *d = 1u; }
static uint32_t accel(volatile gp_t *g, uint32_t knob) {
    uint32_t now = MILLIS(), dt = now - g->kms[knob];
    g->kms[knob] = now;
    return dt < 40u ? 4u : 1u;
}
static void tpl_set(uint32_t idx, int32_t v) {
    uint32_t d = DFLT;
    if (!RAM_OK(d) || (d & 1u) || !VT_OK(*(const volatile uint32_t *)d)) return;
    ((void (*)(uint32_t, uint32_t, int32_t, int))(((const uint32_t *)(uintptr_t)*(const volatile uint32_t *)d)[0x44 / 4]))(d, idx, v, 1);
}
int gp_knob(uint32_t knob, int delta) {
    volatile gp_t *g = gs();
    if (!gp_active() || knob >= 15u) return 0;            /* 09.12.: auch mit gehaltenem Step (Position = Step, Rest = Spurwerte) */
    uint32_t t = g->t, tab = g->tab < 2u ? g->tab : 0u;
    const fd_t *f = &FD[tab][knob];
    if (f->kind == K_NONE) return 1;                     /* leere Felder (auch Master/Tempo) gehoeren der Seite: nichts tun */
    g->foc = (uint8_t)(knob + 1u);
    if (!delta) return 1;
    int d = delta > 0 ? 1 : -1, n = delta > 0 ? delta : -delta;
    if (sv_shift()) {                                    /* LFO-Tiefe */
        if (f->tgt >= 0 && lfo_tgt_knob) lfo_tgt_knob(t, (uint32_t)f->tgt, delta);
        return 1;
    }
    uint32_t ac = accel(g, knob) * (uint32_t)n;
    gr_cfg_t *c = gr_cfg(t);
    switch (f->kind) {
    case K_SMP: sv_page_sample(t, d); break;
    case K_DIR: {
        int32_t ix = (int32_t)dir_get(t) + d;
        cdir_set(c, (uint32_t)(ix < 0 ? 0 : ix > 3 ? 3 : ix));
        break;
    }
    case K_GDIR: {
        int32_t ix = (int32_t)gdir_get(t) + d;
        ix = ix < 0 ? 0 : ix > 3 ? 3 : ix;
        if (c->pmode >= 2u) cdir_set(c, c->pmode);       /* alte Bounce/Walk-Ablage zuerst in cdir uebernehmen */
        if (ix <= 2) { c->pmode = 0u; SL->mode[t] = SL_GRAN + ix; }
        else { c->pmode = 1u; SL->mode[t] = SL_GRAN; }
        break;
    }
    case K_POS: {
        if (sv_steps_held_now()) {                                /* 09.12.: gehaltene Steps direkt (Stellvertreter ist am Geraet nur eine Kopie) */
            if (sv_held_param(t, 10u, d * (int32_t)(256u * ac), 0, 0x7FFF, pos_dflt()) != -32768) {
                sl_live_param(t, 10u, pos_get());
                break;
            }
        }
        int32_t x = pos_get() + d * (int32_t)(256u * ac);
        x = x < 0 ? 0 : x > 0x7FFF ? 0x7FFF : x;
        tpl_set(10u, x);
        sl_live_param(t, 10u, x);
        break;
    }
    case K_CFG: {
        int32_t lo, hi, v = cfg_get(t, f->idx), st = 2;
        cfg_range(f->idx, &lo, &hi);
        if (f->idx == C_SPEED) st = v <= 20 ? 1 : 5;
        if (f->idx == C_PSPR || f->idx == C_N || f->idx == C_RATE || f->idx == C_LEN) st = 1;
        if (f->idx == C_LEN) ac = 1u;
        if (f->idx == C_LEN && sv_steps_held_now()) { int lk; if (sv_held_len(t, d, (uint32_t)v, &lk) >= 0) break; }   /* 10.12.: Length-Lock im Step */
        v += d * st * (int32_t)(f->idx == C_N || f->idx == C_PSPR ? 1u : f->idx == C_RATE ? (uint32_t)n * (ac > (uint32_t)n ? 2u : 1u) : ac);   /* Density: 1 je Rastung, schnell 2 */
        v = v < lo ? lo : v > hi ? hi : v;
        switch (f->idx) {
        case C_SPEED: c->speed = (uint8_t)v; break;
        case C_RATE:  c->dens = (uint8_t)v; break;
        case C_JIT:   c->jit = (uint8_t)v; break;
        case C_PSPR:  c->pspray = (uint8_t)v; break;
        case C_N:     c->n = (uint8_t)v; break;
        case C_SPRAY: c->spray = (uint8_t)v; break;
        case C_WIN:   c->win = (uint8_t)v; break;
        case C_LEN:   c->nlen = (uint8_t)v; break;
        case C_SCAN:  if (c->scan < 0 && !c->cdir) c->cdir = 1u; c->scan = (int8_t)v; break;   /* altes Vorzeichen → Backward */
        default:      break;
        }
        break;
    }
    case K_TV: {
        int32_t lo, hi, v = tv_val(t, f->idx);
        tv_range(f->idx, &lo, &hi);
        int32_t st = f->idx == 4u ? 1 : (hi - lo) / 100;
        if (sv_steps_held_now() && lk_group(f->idx) >= 0) {   /* 10.12.: Step gehalten → Lock im Step, Spurwert bleibt */
            int lk;
            int32_t x = sv_held_lock(t, f->idx, d * st * (int32_t)(f->idx == 4u ? 1u : ac), lo, hi, v, tv_ptv(t, f->idx), &lk);
            if (x != -32768) {
                if (lk) sl_live_param(t, f->idx, x); else sl_tv_apply(t, 0);   /* sofort hoerbar */
                break;
            }
        }
        v += d * st * (int32_t)(f->idx == 4u ? 1u : ac);
        v = v < lo ? lo : v > hi ? hi : v;
        gtv_set(t, f->idx, v);
        tpl_set(f->idx, v);                              /* Vorlage folgt: Firmware-Anzeigen (gehaltener Step, Menues) stimmen */
        sl_tv_apply(t, 0);
        break;
    }
    }
    dirty();
    return 1;
}
int gp_touch(uint32_t knob, int ev) {
    volatile gp_t *g = gs();
    if (!gp_active() || knob >= 15u) return 0;
    if (ev == 0) g->foc = (uint8_t)(knob + 1u);
    return 1;
}
/* Tasten links (wie die Reiter der LFO-Seite): oben = CLOUD, unten = SOUND. Druck und Loslassen werden geschluckt. */
int gp_button(uint32_t btn, uint32_t ev, uint32_t shift) {
    volatile gp_t *g = gs();
    if (!g || btn >= 16u) return 0;
    uint32_t bit = 1u << btn;
    if (g->key_own & bit) { if (ev == 1u) g->key_own = (uint16_t)(g->key_own & ~bit); return 1; }
    if (ev != 0u || shift || (btn != 0u && btn != 3u) || !gp_active()) return 0;
    g->key_own = (uint16_t)(g->key_own | bit);
    g->tab = btn == 0u ? 0u : 1u; g->foc = 0;
    return 1;
}
int gp_enc(int delta) {
    volatile gp_t *g = gs();
    if (!gp_active()) return 0;
    if (delta) { g->tab = delta > 0 ? 1u : 0u; g->foc = 0; }
    return 1;
}
