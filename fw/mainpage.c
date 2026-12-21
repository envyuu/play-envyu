/* 0.3 – Hauptseite (Step-Parameter) im Granular-Layout (Nutzerentscheidungen 10.12.2026).
 *
 * In View auf einer normalen Sample-Spur (Normal/Fixed, kein DS-WAV) und auf Slicer-Spuren ersetzt diese Seite die
 * Zwei-Werte-Anzeige der Firmware:
 *   - 2 Reiter = obere/untere Knob-Belegung der Firmware (die linken Tasten schalten wie bisher, alt_focus()).
 *   - Jeder Knob = ein Feld an seiner Position (Name, Wert, Balken), alle Werte des Reiters gleichzeitig sichtbar.
 *   - Mitte: Sample-Waveform mit Start/End-Klammer und Attack/Decay-Huelle, Lesekopf beim Abspielen;
 *     Slicer: Slice-Grenzen, gewaehlter Slice hell mit Klammer und Huelle.
 *   - Farbe neutral weiss/grau (farbige Seiten wie Granular/LFO heben sich davon ab).
 * Die Knobs bleiben bei der Firmware (und den Slicer-Hooks in slview.c): diese Seite zeigt nur an. Master, Tempo, Random
 * und Track Length (Knob 0/5/9/10) sind Funktionen ohne Step-Wert → kurz die Firmware-Anzeige (sv_knob_hook, fw_until).
 * Werte: erster gehaltener Step, sonst die Vorlage (Standard-Step, den die Knobs in View aendern).
 * Zustand: 28 Byte im frueheren sv_t.frei_ (0x1FFFB954), kein Heap (Lehre ERR OPEN 10.12.). */
#include <stdint.h>
#include "slicer.h"
#include "wave.h"
#include "slview.h"
#include "romfont.h"

#define RAM_OK(p)   ((p) >= 0x1FFF0000u && (p) < 0x2003FF00u)
#define VT_OK(v)    ((v) >= 0x9A000u && (v) < 0xAE000u)
#define WV          ((volatile wv_t *)0x1FFF9B00u)
#define SL          ((volatile sl_t *)0x1FFF9800u)
#define MILLIS()    (*(volatile uint32_t *)0x20000D7Cu)
#define PTAB        0x1FFF7918u                          /* Parametertabelle Audio (22 × 0x20): +0 Standardwert, +0x10 Formatter */
#define PLIM        0x000AA114u                          /* Flash: je Parameter 16 Byte, +0 Art (1 s8, 2 u8, 3 s16), +8 min, +10 max */
#define DFLT        (*(const volatile uint32_t *)(0x1FFF450Cu + 0x7Cu))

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
#define P_LSTRIP 4u
#define OPT_CENTER  0x600
#define OPT_CENTERY 0x400
#define OPT_RIGHTX  0x800
#define BMP_HANDLE  6u
#define RAMG_BMP    0x000F0000u

/* Raster wie die Granular-Seite (grpage.c) */
#define FX0 24u
#define FW  59u
#define R0Y 25u
#define R1Y 128u
#define R2Y 166u
#define CX0 28u
#define CX1 316u
#define NY  64u   /* Namenszeile (Slice-Nummer + Sample-Name), Review 10.12.: eigene Zeile statt ueber der Waveform */
#define CY0 80u
#define CH  44u
/* Neutral weiss/grau (Nutzer 10.12.) */
#define C_NAME  0x8C8C8Cu
#define C_VAL   0xFFFFFFu
#define C_BARBG 0x262626u
#define C_BAR   0x6E6E6Eu
#define C_FOC   0xFFFFFFu
#define C_TAB   0xBDBDBDu
#define C_WDIM  0x343434u   /* Waveform ausserhalb des gespielten Bereichs */
#define C_WON   0x8A8A8Au   /* gespielter Bereich */
#define C_WSL   0x505050u   /* gewaehlter Slice (Slicer) */
#define C_BRK   0xBDBDBDu   /* Klammer Start … End */
#define C_ENV   0xE6E6E6u   /* Huelle */
#define C_TICK  0x4A4A4Au   /* Slice-Grenzen */
#define C_HEAD  0xFFFFFFu   /* Lesekopf */
#define FRAME_MS 33u
#define MIN_MS   20u

typedef struct {
    uint8_t  on, t, foc, mode;  /* angefordert, Spur, Knob + 1, Spur-Modus beim letzten Blick */
    uint32_t seen, drawn, sig;  /* letzte Anforderung, letztes Neuzeichnen (ms), Pruefsumme */
    uint32_t frames, polls;     /* Zaehler (Messung) */
    uint32_t px;                /* Lesekopf (Pixel + 1, 0 = keiner) */
    uint32_t hmove;             /* 15.12.: letzter Schritt des Lesekopfs (ms) – eigene Uhr, unabhaengig vom Neuzeichnen */
} mp_t;
#define MP ((volatile mp_t *)0x1FFFB954u)                /* sv_t.frei_ (32 Byte, seit 031 ungenutzt) */
_Static_assert(sizeof(mp_t) <= 32u, "mp_t passt in sv_t.frei_");
_Static_assert(__builtin_offsetof(sv_t, frei_) == 0x14 && sizeof(((sv_t *)0)->frei_) == 32u, "sv_t.frei_ bei 0x1FFFB954");

/* extern: slview.c / wave.c / lfo.c */
int      sv_alt_focus(void);
int      sv_steps_held_now(void);
uint32_t sv_held_first(uint32_t t);
int      sv_sl_field(uint32_t t, uint32_t knob, uint32_t alt, char *name, char *val);
int      sv_shift(void);
void     wv_redraw(void);
uint32_t lfo_tgt_mark(uint32_t t, uint32_t k) __attribute__((weak));
int32_t  lfo_ui_value(uint32_t t, uint32_t k, int32_t base, int32_t lo, int32_t hi) __attribute__((weak));

/* Knob → Parameter (Firmware g_knobActions 0x20001C2C oben / 0x20001C68 unten, ParamKnob_ctor), −1 = Funktion/leer */
static const int8_t KIDX[2][15] = {
    { -1, 6, 9, 8, 18, -1, 0, 10, 5, -1, -1, 2, 13, 16, 21 },
    { -1, 12, 15, 7, 19, -1, 1, 11, 4, -1, -1, 3, 14, 17, 20 },
};
static const char *const PNAME[22] = {
    "Volume", "Pan", "Cutoff", "Reso", "Bits", "Drive", "Note", "Delay", "Reverb", "Sample", "Start",
    "End", "Tune", "Attack", "Decay", "Folder", "Repeat", "Rpt Grid", "Chance", "Action", "Micro", "Move",   /* 10.12.: Namen <= 57 px (echte Fontbreiten) */
};
/* Parameter → LFO-Ziel (lfo.c PARAM_SLOT; Shift + Drehen), −1 = keins */
static const int8_t PSLOT[22] = { 0, 7, 1, 2, 3, 4, 5, 8, 9, -1, 10, 11, 6, 12, 13, -1, -1, -1, -1, -1, -1, -1 };
static const char *const TAB_NAME[2] = { "MAIN", "ALT" };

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
static uint32_t src_step(uint32_t t) { uint32_t s = sv_held_first(t); return s ? s : DFLT; }
static int32_t pval(uint32_t t, uint32_t idx) {
    int ok; int16_t v = step_get(src_step(t), idx, &ok);
    return ok ? v : *(const volatile int16_t *)(PTAB + idx * 0x20u);
}
static void plim(uint32_t idx, int32_t *lo, int32_t *hi) {
    *lo = *(const int16_t *)(uintptr_t)(PLIM + idx * 16u + 8u);
    *hi = *(const int16_t *)(uintptr_t)(PLIM + idx * 16u + 10u);
    if (*hi <= *lo) { *lo = 0; *hi = 1; }
}
static int has_bar(uint32_t idx) { return idx != 9u && idx != 15u && idx != 16u && idx != 17u && idx != 19u && idx != 21u; }

static uint32_t put_u(char *b, uint32_t n, uint32_t v) {
    char t[10]; uint32_t k = 0;
    do { t[k++] = (char)('0' + v % 10u); v /= 10u; } while (v && k < 10u);
    while (k && n < 15u) b[n++] = t[--k];
    return n;
}
/* Formatter der Firmware (wie grpage fmt_fw): Notiz der Waveform sichern (sonst Neuzeichnen-Schleife, Lehre 08.12.) */
static void fmt_fw(uint32_t idx, int32_t x, char *d, uint32_t max) {
    uint32_t obj = ((const volatile uint32_t *)(PTAB + idx * 0x20u))[4];
    d[0] = 0;
    uint32_t vt0 = RAM_OK(obj) ? *(volatile uint32_t *)obj : 0u;   /* Review: Vtable muss im RAM oder Flash liegen */
    if (!RAM_OK(obj) || !(RAM_OK(vt0) || (vt0 >= 0x1000u && vt0 < 0x100000u))) { uint32_t n = 0; if (x < 0) { d[n++] = '-'; x = -x; } n = put_u(d, n, (uint32_t)x); d[n] = 0; return; }
    const uint32_t *vt = (const uint32_t *)(uintptr_t)*(volatile uint32_t *)obj;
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
}

/* Feld k des Reiters: Name, Wert, Balken 0…1000 (−1 = keiner), bi = um die Mitte, live = LFO-Wert; 0 = leer */
static int field(uint32_t t, uint32_t tab, uint32_t k, const char **name, char *nb, char *val, int32_t *bar, int *bi, int32_t *live, uint32_t *mk) {
    *bar = -1; *bi = 0; *live = -100000; *mk = 0; val[0] = 0;
    if (sl_slices(SL->mode[t]) && sv_sl_field(t, k, tab, nb, val)) { *name = nb; return 1; }   /* Slicer: Start/Gate, Slices/Grid, Offset/BPM */
    int32_t ix = KIDX[tab][k];
    if (ix < 0) return 0;
    uint32_t idx = (uint32_t)ix;
    *name = PNAME[idx];
    int32_t v = pval(t, idx), lo, hi;
    fmt_fw(idx, v, val, 16u);
    if (idx == 17u) {                                      /* Rpt Grid „2 Hits | 1/16“ → „2x 1/16“ (Feldbreite) */
        uint32_t i = 0; while (val[i] && val[i] != ' ') i++;
        if (val[i] == ' ' && val[i + 1u] == 'H') { uint32_t j = i + 1u; while (val[j] && val[j] != '|') j++;
            if (val[j] == '|') { val[i++] = 'x'; j++; while (val[j] == ' ') j++; val[i++] = ' '; while (val[j] && i < 15u) val[i++] = val[j++]; val[i] = 0; } }
    }
    if (!has_bar(idx)) return 1;
    plim(idx, &lo, &hi);
    *bi = lo < 0;
    if (v < lo) v = lo;
    if (v > hi) v = hi;
    *bar = (v - lo) * 1000 / (hi - lo);
    int32_t tg = PSLOT[idx];
    if (tg >= 0 && lfo_tgt_mark && lfo_ui_value && (*mk = lfo_tgt_mark(t, (uint32_t)tg)) != 0u) {
        int32_t m = lfo_ui_value(t, (uint32_t)tg, v, lo, hi);
        *live = (m - lo) * 1000 / (hi - lo);
    }
    return 1;
}

/* Infozeile (Nutzer 10.12.): Name ausgeschrieben + voller Wert, Feldkuerzungen (Rpt Grid) entfallen */
static const char *const LNAME[22] = {
    "Volume", "Pan", "Cutoff", "Resonance", "Bit Depth", "Overdrive", "Note", "Delay", "Reverb", "Sample", "Start",
    "End", "Tune", "Attack", "Decay", "Folder", "Repeat", "Repeat Grid", "Chance", "Action", "Micromove", "Move",
};
static int info(uint32_t t, uint32_t tab, uint32_t k, const char **name, char *nb, char *val) {
    val[0] = 0;
    if (sl_slices(SL->mode[t]) && sv_sl_field(t, k, tab, nb, val)) { *name = nb; return 1; }
    int32_t ix = KIDX[tab][k];
    if (ix < 0) return 0;
    *name = LNAME[ix];
    fmt_fw((uint32_t)ix, pval(t, (uint32_t)ix), val, 20u);
    return val[0] != 0;
}

/* ------------------------------------------------------------------ Zustand */
static const volatile uint8_t *voice(uint32_t t) {
    uint32_t node = t < 8u ? SL->node[t] : 0u;
    if (!RAM_OK(node) || *(const volatile uint32_t *)node != 0x0009C59Cu) return 0;
    return (const volatile uint8_t *)(node + 0xD8u);
}
static int page_mode(uint32_t m) { return SL_PLAIN(m) || sl_slices(m); }
int mp_active(void) {
    volatile mp_t *p = MP;
    volatile wv_t *w = WV;
    return p->on && w->magic == WV_MAGIC && w->on && w->view == 1u && w->track == p->t && p->t < 8u &&
           page_mode((uint32_t)SL->mode[p->t]) && MILLIS() - p->seen < 250u;
}
/* wave.c wv_kb: Step, dessen Sample die Waveform zeigt (gehaltener Step, sonst Vorlage); 0 = wie bisher */
uint32_t mp_step(uint32_t t) {
    volatile mp_t *p = MP;
    if (!p->on || p->t != t || MILLIS() - p->seen >= 250u || !SL_PLAIN(SL->mode[t])) return 0u;
    uint32_t s = src_step(t);
    return RAM_OK(s) ? s : 0u;
}
static uint32_t head_px(uint32_t t) {                      /* Lesekopf in Pixeln der Mitte + 1, 0 = keiner */
    const volatile uint8_t *st = voice(t);
    if (!st || !st[0x18]) return 0u;
    uint32_t len = *(const volatile uint32_t *)(st + 0x24), pos = *(const volatile uint32_t *)(st + 0x44);
    if (len < 2u || pos >= len) return 0u;
    uint32_t sh = 0; while ((len >> sh) >= (1u << 22)) sh++;
    return ((pos >> sh) * (CX1 - CX0)) / (len >> sh) + 1u;
}
static uint32_t sig_now(uint32_t t) {
    volatile mp_t *p = MP;
    volatile wv_t *w = WV;
    uint32_t h = 2166136261u, tab = sv_alt_focus() ? 1u : 0u;
#define MIX(x) (h = (h ^ (uint32_t)(x)) * 16777619u)
    MIX(tab); MIX(p->foc); MIX(t); MIX(SL->mode[t]); MIX(sv_steps_held_now()); MIX(sv_shift());
    MIX(w->upl); MIX(w->data); MIX(w->frames); MIX(w->br0); MIX(w->br1); MIX(w->hl0); MIX(w->hl1); MIX(w->nsl); MIX(w->kidx); MIX(sv_beat_thr(p->t));
    for (uint32_t i = 0; i < 24u && w->t0[i]; i++) MIX(w->t0[i]);   /* Review: gezeichnet wird t0 */
    for (uint32_t i = 0; i < 22u; i++) MIX(pval(t, i));
    if (sl_slices(SL->mode[t])) {                         /* Slicer-Felder: Texte (Versatz, Grid, Beat …) */
        char nb[16], vb[16];
        for (uint32_t k = 0; k < 15u; k++) if (sv_sl_field(t, k, tab, nb, vb)) for (uint32_t i = 0; i < 16u && vb[i]; i++) MIX(vb[i]);
    }
    if (lfo_tgt_mark) for (uint32_t k = 0; k < 14u; k++) MIX(lfo_tgt_mark(t, k));
    MIX(p->px);
    return h;
}
static int any_live(uint32_t t) {
    if (!lfo_tgt_mark) return 0;
    for (uint32_t k = 0; k < 14u; k++) if (lfo_tgt_mark(t, k)) return 1;
    return 0;
}
/* sv_poll: View auf Normal/Fixed/Slicer-Spur t → Seite. 1 = Seite angefordert (wave.c zeichnet sie). */
uint32_t sv_knob_age(void) __attribute__((weak));   /* slview.c */
int mp_view(uint32_t t) {
    volatile mp_t *p = MP;
    if (t >= 8u) return 0;
    uint32_t now = MILLIS();
    if (p->t != t || p->mode != SL->mode[t]) { p->t = (uint8_t)t; p->mode = SL->mode[t]; p->foc = 0; p->sig = 0; }
    p->on = 1; p->seen = now; p->polls++;
    if (!mp_active()) return 1;                           /* Widget noch nicht da (wv_kb im selben Durchlauf) */
    /* 14.12. (Geraet: Slicer in View bei laufendem Sequencer „mega haengend“): sig_now (22 Parameter + auf Slicer 15 Textfelder mit
     * Slice-/Beat-Rechnung) lief in JEDER Hauptschleife und frass die Zeit der Knob-Verarbeitung. Jetzt hoechstens alle MIN_MS;
     * Lesekopf/LFO-Animation 30/s, waehrend gedreht wird 10/s (geaenderte Werte zeichnen weiter sofort). */
    if (now - p->drawn < MIN_MS) return 1;
    uint32_t hp = head_px(t);
    int anim = hp != 0u || p->px != 0u || any_live(t);
    /* 15.12. (Geraet, Ring-Messung: Schleife nie > 36 ms, trotzdem stand der Lesekopf beim Drehen lange): die Drossel hing an
     * p->drawn – jede Wert-Aenderung zeichnet neu und setzte die Uhr zurueck → beim Drehen lief der Lesekopf gar nicht weiter.
     * Jetzt eigene Uhr: Lesekopf 30/s, auch beim Drehen; Wert-Neuzeichnungen nehmen die aktuelle Position mit. */
    if (anim && hp != p->px) { if (now - p->hmove >= FRAME_MS) p->hmove = now; else hp = p->px; }
    p->px = hp;
    uint32_t s = sig_now(t);
    if (s != p->sig || (anim && now - p->drawn >= FRAME_MS))   /* Review 10.12.: LFO-Punkte laufen auch bei gleicher Signatur */ {
        p->sig = s; p->drawn = now; wv_redraw();
    }
    return 1;
}
/* sv_knob_hook (beobachtet nur): Fokus merken. 1 = Funktions-Knob (Master/Tempo/Random/Track Length) auf Normal/Fixed →
 * slview zeigt kurz die Firmware-Anzeige. Die Firmware bekommt den Knob in jedem Fall. */
int mp_knob(uint32_t knob, int delta) {
    volatile mp_t *p = MP;
    (void)delta;
    if (!p->on || p->t >= 8u || knob >= 15u) return 0;
    p->foc = (uint8_t)(knob + 1u);                        /* Review 10.12.: auch waehrend der Firmware-Anzeige, sonst alter Fokus danach */
    if (!mp_active()) return 0;
    return SL_PLAIN(SL->mode[p->t]) && (knob == 0u || knob == 5u || knob == 9u || knob == 10u);
}
int mp_touch(uint32_t knob, int ev) {
    volatile mp_t *p = MP;
    if (!p->on || p->t >= 8u || knob >= 15u) return 0;
    if (ev == 0) p->foc = (uint8_t)(knob + 1u);
    return 0;
}

/* ------------------------------------------------------------------ Zeichnen */
static uint32_t slen(const char *s) { uint32_t n = 0; while (s[n]) n++; return n; }
static void tabs(uint32_t cur) {                           /* wie grpage tabs(), Laenge der Namen frei */
    const uint32_t X = 13u;
    uint32_t n[2] = { slen(TAB_NAME[0]), slen(TAB_NAME[1]) }, lh[2] = { cur == 0u ? 15u : 12u, cur == 1u ? 15u : 12u };
    uint32_t h0 = n[0] * lh[0], h1 = n[1] * lh[1], tot = h0 + h1 + 14u, y = 117u - tot / 2u;
    for (uint32_t i = 0; i < 2u; i++) {
        uint32_t h = i ? h1 : h0, on = i == cur;
        DL_COLOR(on ? 0xFFFFFFu : 0x737373u);
        for (uint32_t j = 0; j < n[i]; j++) { char ch[2] = { TAB_NAME[i][j], 0 }; CMD_TEXT(X, (int32_t)(y + j * lh[i] + lh[i] / 2u), on ? 27u : 26u, OPT_CENTER, ch); }
        if (on) {
            int32_t y0 = (int32_t)y - 4, y1 = (int32_t)(y + h) + 2;
            const int32_t X0 = 3, X1 = 23, CL = 5;
            DL_COLOR(C_TAB); DL_LINEW(16u); DL_BEGIN(P_LINES);
            DL_V2F(X0, y0); DL_V2F(X0 + CL, y0); DL_V2F(X0, y0); DL_V2F(X0, y0 + CL);
            DL_V2F(X1, y0); DL_V2F(X1 - CL, y0); DL_V2F(X1, y0); DL_V2F(X1, y0 + CL);
            DL_V2F(X0, y1); DL_V2F(X0 + CL, y1); DL_V2F(X0, y1); DL_V2F(X0, y1 - CL);
            DL_V2F(X1, y1); DL_V2F(X1 - CL, y1); DL_V2F(X1, y1); DL_V2F(X1, y1 - CL);
            DL_END();
        }
        y += h + 14u;
    }
}
static void bracket(uint32_t x0, uint32_t x1, uint32_t y0, uint32_t y1, uint32_t col) {
    uint32_t CL = (x1 - x0) / 3u; if (CL > 5u) CL = 5u; if (CL < 2u) CL = 2u;
    DL_COLOR(col); DL_LINEW(16u); DL_BEGIN(P_LINES);
    DL_V2F(x0, y0); DL_V2F(x0 + CL, y0); DL_V2F(x0, y0); DL_V2F(x0, y0 + CL);
    DL_V2F(x1, y0); DL_V2F(x1 - CL, y0); DL_V2F(x1, y0); DL_V2F(x1, y0 + CL);
    DL_V2F(x0, y1); DL_V2F(x0 + CL, y1); DL_V2F(x0, y1); DL_V2F(x0, y1 - CL);
    DL_V2F(x1, y1); DL_V2F(x1 - CL, y1); DL_V2F(x1, y1); DL_V2F(x1, y1 - CL);
    DL_END();
}
/* Bitmap 304×120 (L4, wave.c) im Bereich x0…x1 der Mitte zeichnen (ganzes Sample auf CX0…CX1) */
static void wave_part(uint32_t x0, uint32_t x1, uint32_t col) {
    const uint32_t W = CX1 - CX0;
    if (x1 <= x0) return;
    DL_SCXY(x0, CY0); DL_SCSZ(x1 - x0, CH);
    DL_HANDLE(BMP_HANDLE); DL_SOURCE(RAMG_BMP); DL_LAYOUT(2u, WV_STRIDE, WV_H); DL_SIZE(1u, 0u, 0u, W, CH);
    dlw(0x15000000u | ((256u * WV_W / W) & 0x1FFFFu)); dlw(0x17000000u); dlw(0x19000000u | (256u * WV_H / CH));   /* BITMAP_TRANSFORM_A / _C / _E */
    DL_COLOR(col); DL_BEGIN(P_BITMAPS); DL_V2F(CX0, CY0); DL_END();
    dlw(0x15000100u); dlw(0x17000000u); dlw(0x19000100u);
    DL_SCXY(0u, 0u); DL_SCSZ(2048u, 2048u);
}
static uint32_t ux(int32_t u) {                            /* Parameter 0…0x7FFF → x der Mitte */
    if (u < 0) u = 0;
    if (u > 0x7FFF) u = 0x7FFF;
    return CX0 + (uint32_t)u * (CX1 - CX0) / 0x7FFFu;
}
static uint32_t wx(uint32_t px304) { return CX0 + px304 * (CX1 - CX0) / WV_W; }   /* wave.c-Pixel (0…303) → x der Mitte */
static void envelope(uint32_t t, uint32_t x0, uint32_t x1) {   /* Attack/Decay ueber den gespielten Bereich (wie wave.c env_list) */
    int32_t ea = pval(t, 13u), ed = pval(t, 14u);
    if (ea < 0) ea = 0;
    if (ed < 0) ed = 0;
    if (ea > 10000) ea = 10000;
    if (ed > 10000) ed = 10000;
    if (x1 <= x0 + 1u || !(ea || ed)) return;
    uint32_t dx = x1 - x0, xa = x0 + dx * (uint32_t)ea / 10000u, xd = x1 - dx * (uint32_t)ed / 10000u;
    if (ed && ea && xd < xa) xa = xd = x0 + dx * (uint32_t)ea / (uint32_t)(ea + ed);
    const uint32_t yt = CY0 + 3u, yb = CY0 + CH - 1u;
    DL_COLOR(C_ENV); DL_LINEW(16u); DL_BEGIN(P_LSTRIP);
    DL_V2F(x0, yb); DL_V2F(xa, yt); DL_V2F(xd, yt); DL_V2F(x1, yb);
    DL_END();
}
static void middle(uint32_t t) {
    volatile wv_t *w = WV;
    const uint32_t YM = CY0 + CH / 2u;
    if (!w->frames || !w->upl) {
        DL_COLOR(C_BARBG); DL_LINEW(16u); DL_BEGIN(P_LINES); DL_V2F(CX0, YM); DL_V2F(CX1, YM); DL_END();
        DL_COLOR(C_NAME); CMD_TEXT((CX0 + CX1) / 2u, (int32_t)(YM - 9u), 26u, OPT_CENTER, w->frames ? "..." : "No Sample");   /* wie wave.c */
        if (!w->frames) return;
    }
    uint32_t x0, x1;
    uint32_t n = sl_slices(SL->mode[t]);
    if (n) {                                              /* Slicer: gespielter Bereich (Slice + Feinversatz … Gate) aus wave.c */
        if (w->br0 == 0xFFFFu) { x0 = CX0; x1 = CX0; }
        else { x0 = wx(w->br0); x1 = wx((uint32_t)w->br1 + 1u); }
    } else {
        int32_t a = pval(t, 10u), b = pval(t, 11u);
        if (b < a) b = a;
        x0 = ux(a); x1 = ux(b);
    }
    if (x1 > CX1) x1 = CX1;
    if (w->upl) {
        wave_part(CX0, CX1, C_WDIM);
        if (n && w->hl0 != 0xFFFFu && w->hl1 >= w->hl0) wave_part(wx(w->hl0), wx((uint32_t)w->hl1 + 1u), C_WSL);   /* Review 10.12.: ganzer gewaehlter Slice schwach */
        wave_part(x0, x1, C_WON);
    }
    if (n) {                                              /* Slice-Grenzen: kurze Striche oben und unten */
        uint32_t nn = n > 64u ? 64u : n;
        DL_COLOR(C_TICK); DL_LINEW(16u); DL_BEGIN(P_LINES);
        for (uint32_t k = 0; k < nn; k++) {
            int32_t s0, e0; sl_bounds(t, k, n, 0x7FFF, &s0, &e0);
            if (s0 >= 0x7FFE) break;                      /* wie wave.c: hinter dem Sample-Ende (Beat-Modus, breites Grid) */
            if (k == 0u) continue;                        /* Anfang ist der Rand */
            uint32_t x = ux(s0);
            DL_V2F(x, CY0); DL_V2F(x, CY0 + 6u); DL_V2F(x, CY0 + CH - 6u); DL_V2F(x, CY0 + CH);
        }
        DL_END();
    }
    uint32_t thr = sv_beat_thr(t);                        /* 036 aus wave.c: Schwelle der Sensitivity, solange das Feld im Fokus ist */
    if (n && thr && MP->foc == 11u && !sv_alt_focus()) {
        int32_t amp = (int32_t)(CH / 2u) - 1, off_ = ((int32_t)(thr >> 8) * amp) / 128;
        if (off_ > amp) off_ = amp;
        DL_COLOR(C_FOC); DL_LINEW(12u); DL_BEGIN(P_LINES);
        DL_V2F(CX0, (uint32_t)((int32_t)YM - off_)); DL_V2F(CX1, (uint32_t)((int32_t)YM - off_));
        DL_V2F(CX0, (uint32_t)((int32_t)YM + off_)); DL_V2F(CX1, (uint32_t)((int32_t)YM + off_));
        DL_END();
    }
    if (w->t0[0] || n) {                                  /* 10.12.: voller Name (Nutzer: wichtig, oft lang) in eigener Zeile ueber der Waveform; Slicer davor die Slice-Nummer */
        char nm[26], sn[8]; uint32_t i = 0, sw = 0;
        for (; i < 23u && w->t0[i]; i++) nm[i] = w->t0[i];
        nm[i] = 0; sn[0] = 0;
        if (n && w->nsl) {
            uint32_t a = (uint32_t)w->kidx + 1u, b = w->nsl, j = 0;
            if (a > b) a = b;
            if (a >= 10u) sn[j++] = (char)('0' + a / 10u);
            sn[j++] = (char)('0' + a % 10u); sn[j++] = '/';
            if (b >= 10u) sn[j++] = (char)('0' + b / 10u);
            sn[j++] = (char)('0' + b % 10u); sn[j] = 0;
            sw = rf_width(26u, sn) + 8u;
        }
        const int32_t Y = (int32_t)(NY + 6u);
        uint32_t x = CX0 + 1u, avail = CX1 - CX0 - 4u - sw;
        if (sw) { DL_COLOR(C_VAL); CMD_TEXT((int32_t)x, Y, 26u, OPT_CENTERY, sn); x += sw; }
        /* Nutzer 10.12.: Zeile = Infozeile des zuletzt angefassten Knobs (bleibt stehen, kein Zeitablauf), daneben derselbe Knob
           der anderen Ebene (Chance ↔ Action usw.). Sample-Name, solange kein Knob angefasst wurde oder der Sample-Knob. */
        uint32_t k = MP->foc ? MP->foc - 1u : 15u, tab = sv_alt_focus() ? 1u : 0u;
        const char *n1 = 0, *n2 = 0; char b1[16], b2[16], v1[20], v2[20];
        int h1 = k < 15u && k != 2u && info(t, tab, k, &n1, b1, v1);
        int h2 = h1 && info(t, tab ^ 1u, k, &n2, b2, v2);
        if (!h1) {
            rf_fit(26u, nm, avail);
            if (nm[0]) { DL_COLOR(0xD0D0D0u); CMD_TEXT((int32_t)x, Y, 26u, OPT_CENTERY, nm); }
        } else {
            const uint32_t SP = 5u, GAP = 16u;
            uint32_t w1 = rf_width(26u, n1) + SP + rf_width(26u, v1);
            uint32_t w2n = h2 ? rf_width(26u, n2) + SP : 0u;
            if (h2 && w1 + GAP + w2n + rf_width(26u, v2) > avail) {        /* zuerst den Partnerwert kuerzen, notfalls Partner weg */
                if (w1 + GAP + w2n + 24u <= avail) rf_fit(26u, v2, avail - w1 - GAP - w2n); else h2 = 0;
            }
            if (!h2 && w1 > avail) rf_fit(26u, v1, avail - (w1 - rf_width(26u, v1)));
            DL_COLOR(C_NAME); CMD_TEXT((int32_t)x, Y, 26u, OPT_CENTERY, n1); x += rf_width(26u, n1) + SP;
            DL_COLOR(C_VAL);  CMD_TEXT((int32_t)x, Y, 26u, OPT_CENTERY, v1); x += rf_width(26u, v1) + GAP;
            if (h2) {
                DL_COLOR(0x5A5A5Au); CMD_TEXT((int32_t)x, Y, 26u, OPT_CENTERY, n2); x += w2n;
                DL_COLOR(0xA0A0A0u); CMD_TEXT((int32_t)x, Y, 26u, OPT_CENTERY, v2);
            }
        }
    }
    if (x1 > x0 + 1u) { bracket(x0, x1 < x0 + 4u ? x0 + 4u : x1, CY0, CY0 + CH, C_BRK); envelope(t, x0, x1); }
    uint32_t hp = MP->px;
    if (hp) {
        uint32_t x = CX0 + hp - 1u;
        DL_COLOR(C_HEAD); DL_LINEW(16u); DL_BEGIN(P_LINES); DL_V2F(x, CY0 + 2u); DL_V2F(x, CY0 + CH - 2u); DL_END();
    }
}
void mp_draw(void) {
    volatile mp_t *p = MP;
    uint32_t t = p->t, tab = sv_alt_focus() ? 1u : 0u;
    p->frames++;
    tabs(tab);
    middle(t);
    char val[20], nb[16];
    for (uint32_t k = 0; k < 15u; k++) {
        const char *nm = ""; int32_t bar, live; int bi; uint32_t mk;
        if (!field(t, tab, k, &nm, nb, val, &bar, &bi, &live, &mk)) continue;
        uint32_t row = k / 5u, x0 = FX0 + (k % 5u) * FW, cx = x0 + FW / 2u, on = p->foc == k + 1u;
        uint32_t y0 = row == 0u ? R0Y : row == 1u ? R1Y : R2Y;
        char nf[18]; { uint32_t i = 0; for (; nm[i] && i < 15u; i++) nf[i] = nm[i]; nf[i] = 0; }
        rf_fit(26u, nf, FW - 3u);                         /* 10.12.: echte Breite (Feld 59 px), sonst kuerzen */
        DL_COLOR(on ? 0xFFFFFFu : C_NAME);
        CMD_TEXT(cx, (int32_t)(y0 + 6u), 26u, OPT_CENTER, nf);
        uint32_t vf = rf_width(27u, val) <= FW - 4u ? 27u : 26u;   /* Wert gross, wenn er passt, sonst klein und notfalls gekuerzt */
        if (vf == 26u) rf_fit(26u, val, FW - 4u);
        DL_COLOR(C_VAL);
        CMD_TEXT(cx, (int32_t)(y0 + 20u), vf, OPT_CENTER, val);
        if (mk) { DL_COLOR(mk & 0xFFFFFFu); DL_POINTSZ(16u * 3u); DL_BEGIN(P_POINTS); DL_V2F(x0 + 5u, y0 + 6u); DL_END(); }
        if (bar < 0) continue;
        uint32_t b0 = x0 + 7u, b1 = x0 + FW - 7u, by = y0 + 31u, bm = (b0 + b1) / 2u;
        if (bar > 1000) bar = 1000;
        uint32_t xv = b0 + (b1 - b0) * (uint32_t)bar / 1000u;
        DL_LINEW(16u * 2u);
        DL_COLOR(C_BARBG); DL_BEGIN(P_LINES); DL_V2F(b0, by); DL_V2F(b1, by); DL_END();
        DL_COLOR(on ? C_FOC : C_BAR); DL_BEGIN(P_LINES);
        if (bi) { DL_V2F(bm, by); DL_V2F(xv, by); } else { DL_V2F(b0, by); DL_V2F(xv, by); }
        DL_END();
        if (bi) { DL_COLOR(0x6E6E6Eu); DL_LINEW(16u); DL_BEGIN(P_LINES); DL_V2F(bm, by - 3u); DL_V2F(bm, by + 3u); DL_END(); }
        if (live > -100000 && mk) {
            if (live < 0) live = 0;
            if (live > 1000) live = 1000;
            DL_COLOR(mk & 0xFFFFFFu); DL_POINTSZ(16u * 3u); DL_BEGIN(P_POINTS); DL_V2F(b0 + (b1 - b0) * (uint32_t)live / 1000u, by); DL_END();
        }
    }
}
