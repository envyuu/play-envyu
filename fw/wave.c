/* Patch 023 – Waveform-Ansicht fuer Slicer-/Granular-Spuren, Polyend Play Rev A, Firmware 1.6.0
 *
 * Grafik der Firmware (siehe Vault Firmware/Display_und_UI.md): Grafikchip FT81x ("EVE") an SPI2, Panel 240×320 im
 * RGB-Modus, logisch 320×240. Die UI besteht aus Widgets im Widget-Manager (HAL+0xB8C, vtable 0x9AA1C, 50 Plaetze).
 * Jedes Widget schreibt beim Zeichnen (vt[0]) Koprozessor-Befehle; das Ergebnis (Display-Liste) wird ins RAM_G kopiert
 * (vt[2] = FUN_00008750) und beim Bildaufbau per CMD_APPEND eingehaengt (vt[1] = FUN_0000877C).
 *
 * Patch 023 haengt sich an GENAU EINE Stelle: 0x2FEC8 in FUN_0002FD54 (Step-Parameter-Seite, Klasse 0xA0888),
 * "bl FUN_0002F36C" (Seite mit zwei Parametern fuellen) → wv_view_hook. Danach:
 *   - Stehen Sample Start (10) oder Sample End (11) auf der Seite und ist die Spur des Steps im Menue "Engines" auf
 *     Slicer/Granular, verbirgt wv_view_hook die 6 Original-Widgets der Seite und zeigt ein EIGENES Widget (Objekt im
 *     eigenen RAM, in einen freien Manager-Platz eingetragen): Waveform, Slice-Grenzen, aktueller Slice, Gate bzw.
 *     Position/Grain-Fenster/Spray, oben die Texte der Formatter ("Slice 3/16", "Gate 75%").
 *   - Sonst bleibt alles Original (das eigene Widget wird verborgen).
 * Die Waveform (Min/Max je Spalte) rechnet wv_poll in der Hauptschleife (loop_hook → sl_poll) in kleinen Stuecken,
 * einmal je Sample, und laedt sie als 1-Bit-Bitmap (304×120) nach RAM_G 0xF0000 (frei, siehe Vault). Gelesen wird
 * das Sample aus dem SDRAM (nur lesen). Gezeichnet wird nur aus der Hauptschleife (Widget-Manager, UI-Ereignisse).
 *
 * Quelle des Samples: wie der Original-Formatter FmtSampleRange_format 0x2AD38: step->vt[6](step, 9, &idx) →
 * Sample-Liste App+0x2514 (+4 = 255 Eintraege zu 0x38 Byte: {Datenzeiger-Vektor begin/end, cap, Frames, Rate(float)}).
 *
 * RAM: wv_t bei 0x1FFF9B00 (bis 0x1FFF9FFF frei hinter Patch 021).
 */
#include <stdint.h>
#include "slicer.h"
#include "wave.h"
#include "ds_play.h"
#include "ds_edit.h"
#include "slview.h"
#include "pairpage.h"
int sv_steps_held_now(void);              /* slview.c (17.11.) */
int sv_view_on(void);                     /* slview.c (11.12.): View aktiv (Tastatur-Editor, kein Menue) */

#ifdef HOST_TEST
extern uint8_t host_wv_ram[];
#define WV ((volatile wv_t *)(void *)host_wv_ram)
#else
#define WV ((volatile wv_t *)0x1FFF9B00u)
#define SLR ((volatile sl_t *)0x1FFF9800u)

/* EVE-Grundfunktionen der Firmware (Befehle in den RAM_CMD-Ring, siehe Vault) */
#define F(a, T) ((T)(a))
#define CO_BEGIN()      F(0x00000809u, void (*)(void))()               /* CS low, Schreibadresse RAM_CMD+wp */
#define CO_END()        F(0x00000829u, void (*)(void))()               /* CS high, REG_CMD_WRITE = wp */
#define CMD_DLSTART()   F(0x00000DD5u, void (*)(void))()
#define CMD_TEXT(x, y, f, o, s) F(0x00000C71u, void (*)(uint32_t, int32_t, uint32_t, int32_t, const char *))((x), (y), (f), (o), (s))
#define DL_COLOR(c)     F(0x00000971u, void (*)(uint32_t))(c)
#define DL_V2F(x, y)    F(0x00000991u, void (*)(uint32_t, uint32_t))((x), (y))
#define DL_BEGIN(p)     F(0x00000B9Du, void (*)(uint32_t))(p)
#define DL_END()        F(0x00000BBDu, void (*)(void))()
#define DL_SAVE()       F(0x00000BD9u, void (*)(void))()
#define DL_RESTORE()    F(0x00000BF5u, void (*)(void))()
#define DL_LINEW(w)     F(0x00000B25u, void (*)(uint32_t))(w)
#define DL_HANDLE(h)    F(0x000009FDu, void (*)(uint32_t))(h)
#define DL_SOURCE(a)    F(0x00000A1Du, void (*)(uint32_t))(a)
#define DL_LAYOUT(f, s, h) F(0x00000A3Du, void (*)(uint32_t, uint32_t, uint32_t))((f), (s), (h))
#define DL_SIZE(fi, wx, wy, w, h) F(0x00000A71u, void (*)(uint32_t, uint32_t, uint32_t, uint32_t, uint32_t))((fi), (wx), (wy), (w), (h))
#define DL_SCXY(x, y)   F(0x00000B45u, void (*)(uint32_t, uint32_t))((x), (y))
#define DL_SCSZ(w, h)   F(0x00000B71u, void (*)(uint32_t, uint32_t))((w), (h))
/* 052: rohes Display-Listen-Wort wie DL_COLOR (0x970): 0xEFC schreibt, 0x10FC rückt den Schreibzeiger (0x2000002A) weiter */
static void dlw(uint32_t w) {
    F(0x00000EFDu, void (*)(uint32_t))(w);
    volatile uint16_t *wp = (volatile uint16_t *)0x2000002Au;
    *wp = F(0x000010FDu, uint16_t (*)(uint32_t, uint32_t))(*wp, 4u);
}
#define V16P(x, y) dlw(0x40000000u | ((((uint32_t)(x) * 16u + 8u) & 0x7FFFu) << 15) | (((uint32_t)(y) * 16u + 8u) & 0x7FFFu))   /* 12.12.: Pixelmitte */
#define RAMG_WRITE(src, n, a) F(0x00000869u, void (*)(const void *, uint32_t, uint32_t))((src), (n), (a))
#define ORIG_SHOW2      ((void (*)(void *, void *, void *, void *, void *, void *, void *))0x0002F36Du)
#define APP_SAMPLES     0x1FFF69BCu                       /* App 0x1FFF44A8 + 0x2514 (FUN_0001A1C8) */
#define FONTTAB         0x0009A924u                       /* 5 Fonts × 0x1C: [0] Metrik im Flash, +8 Handle */
#define FIN_FN          0x00008751u                       /* Widget-vt[2]: REG_CMD_DL lesen, CMD_MEMCPY nach RAM_G */
#define APP_FN          0x0000877Du                       /* Widget-vt[1]: CMD_APPEND */
#define SDRAM_LO        0x70000000u
#define SDRAM_HI        0x72000000u
#define RAM_OK(p)       ((p) >= 0x1FFF0000u && (p) < 0x2003FF00u && ((p) & 3u) == 0u)
#endif

#define OPT_CENTER   0x600
#define OPT_RIGHTX   0x800
#define OPT_CENTERX  0x200     /* FT81x: nur waagrecht zentriert */
#define OPT_CENTERY  0x400
#define PRIM_BITMAPS 1
#define PRIM_LINES   3
#define PRIM_POINTS  2
#define DL_POINTSZ(w)   F(0x00000B05u, void (*)(uint32_t))(w)   /* 055k */
#define PRIM_RECTS   9
#define BMP_HANDLE   6                                    /* frei: Firmware nutzt 0 (Bilder) und 8…12 (Fonts) */
#define RAMG_BMP     0x000F0000u                          /* frei: Fonts/Bilder bis 0x4ADA8, Widget-Listen 0x7A120…0xDE120 */
#define COLS_PER_POLL 16u
#define ROWS_PER_POLL 15u   /* 045: L4 = 4× Daten je Zeile → halbe Zeilenzahl je Durchlauf */
#define SAMPLES_PER_COL 64u
#define C_BG     0x111111u                                /* Farben aus der Theme-Tabelle 0xA42EC */
#define C_HL     0x303030u
#define C_SPRAY  0x1E1E1Eu
#define C_DIM    0x5C5C5Cu   /* 13.11.: ausserhalb des gespielten Bereichs dunkler (kein heller Kasten mehr) */
#define C_LINE   0x4A4A4Au
#define C_GRID   0x34507Au   /* 045: Slice-Grenzen schieferblau, abgesetzt von der grauen 4-Bit-Waveform */
#define C_TEXT   0xFFFFFFu
#define C_INFO   0x666666u
#define C_ACC    0xE0000Cu   /* 11.12. (Nutzer: wirkte lachsfarben): reines Rot, kein Gruen/Blau beigemischt; Text darauf weiss */
#define C_LATCH  0x00CC66u   /* 045: View eingerastet (Gruen der Farbtabelle; Gelb ist der Play-Marker) */
#define C_ENV    0x9A9A9Au
#define C_TINT   0x1C1C1Cu   /* 13.11.: Grundton (in der Huellkurve bzw. im gespielten Bereich), dezent */
#define C_PLAY   0xFFD64Du                                /* Akzent Gelb der Theme-Tabelle */
#define C_DRONE  0x5C46E8u   /* 09.12.: Indigo (wie Granular-Seite) */                                /* 044: Drone an: wie das Pad */
#define C_DRONE0 0x2E2438u                                /* 044: Drone aus: ganz blass */
static int32_t step_param_ext(uint32_t idx);
static int16_t step_param(uint32_t step, uint32_t idx, int16_t dflt);

/* ------------------------------------------------------------------ reine Rechnung (Host-Test) */
void wv_column_range(uint32_t frames, uint32_t c, uint32_t *s0, uint32_t *s1) {
    uint32_t q = frames / WV_W, r = frames % WV_W;
    *s0 = c * q + (c * r) / WV_W;
    *s1 = (c + 1u) * q + ((c + 1u) * r) / WV_W;
    if (*s1 <= *s0) *s1 = *s0 + 1u;
    if (*s1 > frames) *s1 = frames;
}

void wv_column(const int16_t *d, uint32_t frames, uint32_t c, int8_t *mn, int8_t *mx) {
    uint32_t s0, s1;
    wv_column_range(frames, c, &s0, &s1);
    int32_t lo = 32767, hi = -32768;
    uint32_t n = s1 > s0 ? s1 - s0 : 0u, st = n / SAMPLES_PER_COL + 1u;
    for (uint32_t i = s0; i < s1; i += st) { int32_t v = d[i]; if (v < lo) lo = v; if (v > hi) hi = v; }
    if (s1 > s0 + 1u) { int32_t v = d[s1 - 1u]; if (v < lo) lo = v; if (v > hi) hi = v; }
    if (!n) lo = hi = 0;
    *mn = (int8_t)(lo >> 8); *mx = (int8_t)(hi >> 8);
}

/* 045: RMS einer Spalte (0…127, gleiche Skala wie Min/Max >> 8), aus denselben Stichproben wie wv_column */
uint8_t wv_column_rms(const int16_t *d, uint32_t frames, uint32_t c) {
    uint32_t s0, s1;
    wv_column_range(frames, c, &s0, &s1);
    uint32_t n = s1 > s0 ? s1 - s0 : 0u, st = n / SAMPLES_PER_COL + 1u, cnt = 0, sum = 0;
    for (uint32_t i = s0; i < s1; i += st) { int32_t v = d[i] >> 8; sum += (uint32_t)(v * v); cnt++; }
    if (!cnt) return 0;
    uint32_t m = sum / cnt, r = 0;                          /* ganzzahlige Wurzel, m <= 16384 */
    for (uint32_t b = 1u << 7; b; b >>= 1) if ((r + b) * (r + b) <= m) r += b;
    return (uint8_t)(r > 127u ? 127u : r);
}

/* 045: Zeile y (0 = oben) der 4-Bit-Bitmap (L4: hohes Nibble = linke Spalte). Koerper (RMS) voll, Spitzen (Min/Max) blass,
 * dazwischen ein Verlauf ueber alle Stufen (12 … 2). Ohne RMS (rms = 0) wie frueher: alles voll. */
#define LV_BODY 15u   /* Koerper (RMS) */
#define LV_RIM  12u   /* 045: Verlauf ausserhalb des RMS: am RMS-Rand 12 … */
#define LV_TIP  2u    /* … an der Spitze 2 (alle Stufen dazwischen) */
void wv_row(const volatile int8_t *mn, const volatile int8_t *mx, const volatile uint8_t *rms, uint32_t y, uint8_t *out) {
    const int32_t half = (int32_t)(WV_H / 2u), amp = half - 1, yy = (int32_t)y;
    for (uint32_t b = 0; b < WV_STRIDE; b++) out[b] = 0;
    for (uint32_t c = 0; c < WV_W; c++) {
        int32_t top = half - 1 - (mx[c] * amp) / 128, bot = half - (mn[c] * amp) / 128;   /* mn<0 → unten */
        if (top > bot) { int32_t t = top; top = bot; bot = t; }
        uint32_t lv = 0;
        if (yy >= top && yy <= bot) {
            if (!rms) lv = LV_BODY;
            else {
                int32_t r = (rms[c] * amp) / 128, rt = half - 1 - r, rb = half + r;
                if (yy >= rt && yy <= rb) lv = LV_BODY;
                else {                                   /* 045: Verlauf vom RMS-Rand (12) bis zur Spitze (2), alle Stufen dazwischen */
                    int32_t span = yy < rt ? rt - top : bot - rb, d = yy < rt ? yy - top : bot - yy;
                    lv = span > 0 ? (uint32_t)(LV_TIP + (d * (LV_RIM - LV_TIP + 1)) / (span + 1)) : LV_TIP;
                    if (lv > LV_RIM) lv = LV_RIM;
                }
            }
        }
        if (lv) out[c >> 1] |= (uint8_t)((c & 1u) ? lv : lv << 4);
    }
}

/* 045: Cache-Schluessel = Adresse + Stichproben des Inhalts. Ein neues Sample an derselben Adresse mit derselben Laenge
 * (Sample-Pool nach Laden/Loeschen) lieferte sonst die alte Waveform. 8 Lesezugriffe, nur beim Seitenaufbau. */
static uint32_t wv_key(volatile wv_t *w) {
    uint32_t k = w->data;
    if (!w->data || w->frames < 16u) return k;
    const volatile int16_t *d = (const volatile int16_t *)(uintptr_t)w->data;
    for (uint32_t i = 0; i < 8u; i++) {
        uint32_t x = (uint16_t)d[w->frames / 8u * i + w->frames / 16u];
        k ^= i ? (x << (i * 4u)) | (x >> (32u - i * 4u)) : x;
    }
    return k;
}

/* x-Pixel (relativ) fuer 0…0x7FFF */
uint32_t wv_x(int32_t u) {
    if (u < 0) u = 0;
    if (u > 0x7FFF) u = 0x7FFF;
    return ((uint32_t)u * WV_W + 0x3FFFu) / 0x7FFFu;          /* 12.12.: gerundet wie die Slice-Grenzen (Klammer genau auf der Grenze) */
}

/* float-Bitmuster (positiv) → ganze Zahl, ohne FPU/Bibliothek */
uint32_t wv_f2u(uint32_t b) {
    if (b >> 31) return 0;
    int32_t e = (int32_t)((b >> 23) & 0xFFu) - 150;
    uint32_t m = (b & 0x7FFFFFu) | 0x800000u;
    if (((b >> 23) & 0xFFu) == 0) return 0;
    if (e >= 8) return 0xFFFFFFFFu;
    return e >= 0 ? m << e : (e > -32 ? m >> (uint32_t)(-e) : 0u);
}

/* Markierungen aus den Parametern (alles in Pixeln relativ zur Box) */
void wv_layout(volatile wv_t *w) {
    w->hl0 = w->hl1 = w->br0 = w->br1 = w->mk = w->sp0 = w->sp1 = 0xFFFFu;
    uint32_t n = sl_slices(w->mode);
    if (n) {
        int32_t st, en, s2, e2;
        uint32_t k = sl_slice_index(w->v10, n);
        sl_bounds(w->track, k, n, 0x7FFF, &st, &en);
        sl_bounds(w->track, k, n, w->v11, &s2, &e2);
        if (sl_fine(w->v10)) { s2 += sl_fine(w->v10) * (en - st) / 64; if (s2 < 0) s2 = 0; if (s2 >= e2) s2 = e2 - 1; }   /* 045 */
        w->hl0 = (uint16_t)wv_x(st);
        w->hl1 = (uint16_t)(wv_x(en) ? wv_x(en) - 1u : 0u);
        w->br0 = (uint16_t)wv_x(s2);                      /* 045: = Slice-Anfang ohne Feinversatz */
        w->br1 = (uint16_t)(wv_x(e2) > w->br0 ? wv_x(e2) - 1u : w->br0);
        w->mk = (uint16_t)wv_x(e2);
        w->kidx = (uint8_t)k; w->nsl = (uint8_t)n;
    } else if (sl_is_granular(w->mode) && w->frames) {
        gr_par_t p;
        p.len = w->frames; p.inc = 1u << 16;
        gr_params(&p, w->v10, w->v11, (int32_t)gr_cfg(w->track)->win * 100, (int32_t)gr_cfg(w->track)->spray * 100, w->mode - SL_GRAN);   /* 040: v13 ist die Fokus-Anzeige */
        w->v14 = p.fade * 100u / (p.glen ? p.glen : 1u);
        uint32_t cx = wv_x(w->v10);
        uint32_t gw = p.glen * WV_W / w->frames;          /* glen <= 44100, spray <= 22050: kein Ueberlauf */
        uint32_t sw = p.spray * WV_W / w->frames;
        if (gw < 2u) gw = 2u;
        uint32_t a = cx, b = cx + gw;                     /* Grain liest ab der Position glen Frames (rueckwaerts dieselben) */
        if (b > WV_W - 1u) b = WV_W - 1u;
        w->hl0 = (uint16_t)a; w->hl1 = (uint16_t)b; w->br0 = w->hl0; w->br1 = w->hl1;
        w->mk = (uint16_t)cx;
        if (sw) {
            w->sp0 = (uint16_t)(cx > sw ? cx - sw : 0u);
            uint32_t e = b + sw; w->sp1 = (uint16_t)(e > WV_W - 1u ? WV_W - 1u : e);
        }
        w->nsl = 0;
    } else if (SL_PLAIN(w->mode)) {                           /* 045: normale Spur: gespielter Bereich Start…Ende hell, Marker am Ende */
        int32_t a = w->v10 < 0 ? 0 : w->v10, b = w->v11 > 0x7FFF ? 0x7FFF : w->v11;
        if (b < a) b = a;
        w->hl0 = (uint16_t)wv_x(a);
        w->hl1 = (uint16_t)(wv_x(b) > w->hl0 ? wv_x(b) - 1u : w->hl0);
        w->br0 = w->hl0; w->br1 = w->hl1;
        w->mk = (uint16_t)wv_x(b);
        w->nsl = 0;
    }
}

#ifndef HOST_TEST
/* ------------------------------------------------------------------ Geraet */
static uint32_t mgr_call(uint32_t mgr, uint32_t off, uint32_t a) {
    const uint32_t *vt = (const uint32_t *)(*(const uint32_t *)mgr);
    return ((uint32_t (*)(uint32_t, uint32_t))vt[off / 4u])(mgr, a);
}
static uint32_t slot_ptr(uint32_t mgr, uint32_t k) {
    uint32_t arr = *(const volatile uint32_t *)(mgr + 8u);
    if (!RAM_OK(arr) || k >= 50u) return 0;
    return ((const volatile uint32_t *)arr)[k];
}
static int vis(uint32_t mgr, uint32_t k) {
    uint32_t o = slot_ptr(mgr, k);
    return RAM_OK(o) && (((const volatile uint32_t *)o)[3] & 1u);
}

static uint32_t text_w(uint32_t fidx, const volatile char *s) {
    const uint8_t *wt = (const uint8_t *)(((const uint32_t *)FONTTAB)[fidx * 7u]);
    uint32_t n = 0;
    while (*s) { uint8_t c = (uint8_t)*s++; if (c < 128u) n += wt[c]; }
    return n;
}
static uint32_t font_h(uint32_t fidx) { return ((const uint16_t *)(FONTTAB + 0x1Cu * fidx))[4]; }

/* vt[0]: Display-Liste schreiben (Aufruf aus dem Widget-Manager, Hauptschleife) */
/* Huellkurve aus dem gehaltenen Step bzw. der Vorlage (Standard-Step): dieselben Werte nutzt das Vorhoeren */
static uint32_t env_val(uint32_t idx) {
    volatile wv_t *w_ = WV;
    /* 045: Step-Seite (view != 1) → Werte des angezeigten Steps; View → Vorlage bzw. gehaltener Step wie bisher */
    int32_t v = (w_->view != 1u && w_->rec_step) ? step_param(w_->rec_step, idx, 0) : step_param_ext(idx);   /* step_param prueft die Adresse (Steps nur 2-Byte-ausgerichtet) */
    return v < 0 ? 0u : v > 10000 ? 10000u : (uint32_t)v;
}
/* 12.12.: Werte fuer das Sample-Paar (pairpage.c kind 3) – dieselben wie Texte/Marker der Waveform-Seite */
int32_t wv_pair_val(uint32_t idx) {
    volatile wv_t *w = WV;
    if (idx == 10u) return w->v10;
    if (idx == 11u) return w->v11;
    if (idx == 13u || idx == 14u) return (int32_t)env_val(idx);
    return -32768;
}
static uint32_t env_a(volatile wv_t *w) { (void)w; return env_val(13u); }
static uint32_t env_d(volatile wv_t *w) { (void)w; return env_val(14u); }
/* 13.11.: Huellkurve je Bereich (normale Spur: Start…Ende, Slicer: jeder Slice): Pixel x0 < xa <= xd < x1 */
typedef struct { uint16_t x0, xa, xd, x1; } wv_env_t;
static uint32_t env_list(volatile wv_t *w, wv_env_t *e, uint32_t max) {
    uint32_t nenv = w->nsl ? w->nsl : (SL_PLAIN(w->mode) ? 1u : 0u), n = 0;
    uint32_t ea = env_a(w), ed = env_d(w), Wd = WV_W;
    if (!nenv || !(ea || ed)) return 0;
    for (uint32_t k = 0; k < nenv && n < max; k++) {
        int32_t a, b;
        if (w->nsl) sl_bounds(w->track, k, w->nsl, w->v11, &a, &b);   /* 045: Huelle ueber den gespielten (gegateten) Teil */
        else { a = w->v10; b = w->v11 > w->v10 ? w->v11 : w->v10; }
        if (a >= 0x7FFE) break;
        uint32_t x0 = ((uint32_t)a * Wd + 0x3FFFu) / 0x7FFFu, x1 = ((uint32_t)b * Wd + 0x3FFFu) / 0x7FFFu;
        if (x1 >= Wd) x1 = Wd - 1u;
        if (x1 <= x0 + 1u) continue;
        uint32_t dx = x1 - x0, xa = x0 + dx * ea / 10000u, xd = x1 - dx * ed / 10000u;
        if (ed && ea && xd < xa) xa = xd = x0 + dx * ea / (ea + ed);
        if (w->nsl) {                                         /* 13.11.: Slicer – Huelle nur am gewaehlten Slice (gilt fuer alle gleich) */
            uint32_t c = w->br0 != 0xFFFFu ? ((uint32_t)w->br0 + w->br1) / 2u : 0xFFFFu;
            if (c == 0xFFFFu ? k != 0u : (c < x0 || c > x1)) continue;
            if (w->br0 != 0xFFFFu) {                          /* 14.11.: vom tatsaechlichen Start (Slice + Feinversatz) bis zum Gate */
                x0 = w->br0; x1 = (uint32_t)w->br1 + 1u > Wd - 1u ? Wd - 1u : (uint32_t)w->br1 + 1u;
                if (x1 <= x0 + 1u) continue;
                dx = x1 - x0; xa = x0 + dx * ea / 10000u; xd = x1 - dx * ed / 10000u;
                if (ed && ea && xd < xa) xa = xd = x0 + dx * ea / (ea + ed);
            }
        }
        e[n].x0 = (uint16_t)x0; e[n].xa = (uint16_t)xa; e[n].xd = (uint16_t)xd; e[n].x1 = (uint16_t)x1; n++;
    }
    return n;
}
/* ---------- 052: DS-Seite (View, Sample = DS-WAV) ----------
 * 3 Reihen × 5 Felder wie die Knobs (Knob-Nummer = Feld, zeilenweise wie auf dem Bedienfeld). Je Feld Name (grau), Wert
 * (weiß), Balken; berührter Knob hervorgehoben (gelb). Free belegt alle 15, die Rezepte die Mitte der zweiten Reihe.
 * Werte stehen im Preset-Kopf des Samples im SDRAM: Drehen ändert sie sofort (der DS liest den Kopf je Block). */
static void redraw_me(uint32_t mgr);
#define DSV_MILLIS() (*(volatile uint32_t *)0x20000D7Cu)
static uint32_t touched_step(void);
static uint32_t track_step(uint32_t t);
ds_play_t *ds_fw_state(void);                              /* dsfw.c: DS-Zustand (Heap) oder 0 */
static volatile ds_play_t *dsst(void) { ds_play_t *p = ds_fw_state(); return (p && p->magic == DS_PLAY_MAGIC) ? p : 0; }
#define DSP_Y0  30u
#define DSP_H   50u
#define DSP_W   59u
#define DSP_X0  24u                                   /* Platz für die Tasten-Reiter links (wie FreePlay) */
static int32_t ds_slot_param(uint32_t model, uint32_t slot) { return ds_edit_slot_param(model, slot); }   /* ds_edit.c */
static int ds_read(volatile wv_t *w, ds_par_t *p) {
    const int16_t *d = (const int16_t *)(uintptr_t)w->data;
    if (!w->data || w->frames < DS_HDR_LEN) return -1;
    int m = ds_sig_model(d, w->frames);
    if (m < 0) return -1;
    ds_defaults((uint32_t)m, p);
    ds_sig_preset(d, w->frames, p);
    return m;
}
/* Reiter für die zwei Tasten links neben dem Display (wie FreePlay cfw_key_tile, MIT): bündig am linken Rand, 22 px breit,
 * oben y 26…118, unten 124…216 (zwischen Kopfleiste und Live Rec), weiß wie die Softkey-Leiste, Schrift 90° gedreht.
 * Schrift = Font 4 der Firmware (Handle 12, 16 × 22, dieselbe wie bei FreePlay), Glyphen einzeln als Bitmap-Zellen mit Drehung. */
#define TILE_W 22u
static void key_tile(int bottom, const char *label) {
    const uint32_t y0 = bottom ? 124u : 26u, y1 = bottom ? 216u : 118u;
    const uint8_t *met = (const uint8_t *)(((const uint32_t *)FONTTAB)[4u * 7u]);   /* Font 4 = Handle 12, 16 × 22 – wie FreePlay */
    const uint32_t h = font_h(4);
    const uint32_t fw = *(const uint32_t *)(met + 136), fh = *(const uint32_t *)(met + 140);
    uint32_t len = 0;
    for (const char *p = label; *p; p++) len += met[(uint8_t)*p & 127u];
    DL_COLOR(0xFFFFFFu); DL_LINEW(16u * 4u); DL_BEGIN(PRIM_RECTS); DL_V2F(4u, y0 + 4u); DL_V2F(TILE_W - 4u, y1 - 4u); DL_END();
    dlw(0x22000000u);                                     /* SAVE_CONTEXT */
    DL_COLOR(0x000000u);
    dlw(0x05000000u | h);                                 /* BITMAP_HANDLE */
    dlw(0x08000000u | ((fh & 511u) << 9) | (fw & 511u));  /* BITMAP_SIZE getauscht (hoch × breit) */
    dlw(0x15000000u); dlw(0x16000000u | 256u); dlw(0x17000000u);                     /* A = 0, B = 1, C = 0 */
    dlw(0x18000000u | (0x1FFFFu & (uint32_t)-256)); dlw(0x19000000u);               /* D = −1, E = 0 */
    dlw(0x1A000000u | (((fh - 1u) * 256u) & 0xFFFFFFu));                             /* F = (Höhe − 1) */
    DL_BEGIN(1u);                                         /* BITMAPS */
    uint32_t y = (y0 + y1 - len) / 2u, x = (TILE_W - fh) / 2u + 2u;
    for (const char *p = label; *p; p++) {
        uint8_t c = (uint8_t)*p & 127u;
        dlw(0x06000000u | c);                             /* CELL = Zeichencode */
        DL_V2F(x, y);
        y += met[c];
    }
    DL_END();
    dlw(0x08000000u | ((fw & 511u) << 9) | (fh & 511u));  /* Größe des Handles zurück */
    dlw(0x23000000u);                                     /* RESTORE_CONTEXT */
}
void wv_key_tile(int bottom, const char *label) { key_tile(bottom, label); }   /* 055: LFO-Seite (lfo.c) */
int lfo_ds_knob(uint32_t t, uint32_t model, uint32_t par, int delta) __attribute__((weak));   /* 055k: lfo.c */
uint32_t lfo_ds_mark(uint32_t t, uint32_t model, uint32_t par) __attribute__((weak));
/* 13.12.: Save new – Kategorien/Namen aus dssave.c (ext) */
void ds_name_gen(char *d, uint32_t max, uint32_t seed) __attribute__((weak));        /* dssave.c (ext) */
/* 14.12. B7: Name Nr. ix der Folge des Startwerts b (beide in msg[24..27], Name in msg[0..23]) */
void ds_name_next(char *d, const char *cur, uint32_t cat) __attribute__((weak));
static void ds_name_at(volatile ds_play_t *q) {
    uint32_t ix = (uint32_t)(uint8_t)q->msg[24] | (uint32_t)(uint8_t)q->msg[25] << 8;
    uint32_t b = (uint32_t)(uint8_t)q->msg[26] | (uint32_t)(uint8_t)q->msg[27] << 8;
    if (!ds_name_gen) { q->msg[0] = 0; return; }
    if (q->own && ix == 0u && ds_name_next) {          /* 15.12.: eigener Sound: "Ghost Heart" → "Ghost Heart 2"; gedreht = neue Namen */
        ds_name_next((char *)q->msg, (const char *)q->cur, q->pg_r2 < 5u ? q->pg_r2 : 0u); return;
    }
    char nm[24]; ds_name_gen(nm, sizeof nm, b * 2654435761u + (ix & 0xFFFFu) * 40503u + 1u);
    uint32_t i = 0; for (; nm[i] && i < 23u; i++) q->msg[i] = nm[i];
    q->msg[i] = 0;
}
uint32_t ds_cat_default(int32_t si, uint32_t model) __attribute__((weak));
const char *ds_cat_name(uint32_t c) __attribute__((weak));
#define DS_NCAT 5u
void ds_ed_touch(const int16_t *d) __attribute__((weak));                    /* 15.12.: vor jeder Aenderung des Kopfes (Ausgangsstand, Autosave) */
int32_t ds_si_of(const int16_t *d) __attribute__((weak));
uint32_t ds_own(int32_t si, char *cur, uint32_t max) __attribute__((weak));  /* 1 = eigener Sound ("My ..."), Name nach cur */
#define DS_UPD DS_NCAT                                  /* pg_r2: Zeile "Update <Name>" (nur eigene Sounds), steht ueber den Ordnern */
static void ds_draw_page(volatile wv_t *w) {
    ds_par_t p;
    int m = ds_read(w, &p);
    uint32_t f0 = font_h(0);
    if (m < 0) { DL_COLOR(C_INFO); CMD_TEXT(160, 120, f0, OPT_CENTER, "No DS sample"); return; }
    char nm[16], val[16];
    volatile ds_play_t *qq = dsst();
    if (qq && qq->pg_r == 1u) {                           /* 13.12.: Save-new-Liste (Stil der Listen: Klammer, gewaehlt hellweiss) */
        uint32_t up_ = qq->own && qq->pg_r2 == DS_UPD;
        DL_COLOR(C_INFO); CMD_TEXT(40, qq->own ? 32 : 34, 27u, OPT_CENTERY, "Save sound");
        char n_[24]; uint32_t i_ = 0; { volatile const char *sn_ = up_ ? qq->cur : qq->msg; for (; sn_[i_] && i_ < 23u; i_++) n_[i_] = sn_[i_]; }
        n_[i_] = 0;
        uint32_t fi_ = text_w(1, n_) <= 270u ? 1u : 0u;
        DL_COLOR(0xFFFFFFu); CMD_TEXT(40, qq->own ? 46 : 50, font_h(fi_), 0, n_);
        for (uint32_t c = 0; c < DS_NCAT; c++) {
            uint32_t y = qq->own ? 121u + c * 21u : 110u + c * 22u, on = c == qq->pg_r2;
            char l_[12]; const char *cn = ds_cat_name ? ds_cat_name(c) : "";
            l_[0] = 'M'; l_[1] = 'y'; l_[2] = ' ';
            uint32_t j = 3; while (*cn && j < 11u) l_[j++] = *cn++;
            l_[j] = 0;
            if (on) { DL_COLOR(0xFFFFFFu); DL_LINEW(32u); DL_BEGIN(PRIM_LINES); DL_V2F(42u, y - 9u); DL_V2F(42u, y + 9u); DL_END(); }
            DL_COLOR(on ? 0xFFFFFFu : 0x6E6E6Eu); CMD_TEXT(54, (int32_t)y, 27u, OPT_CENTERY, l_);
        }
        if (qq->own) {                                    /* 15.12.: Bibliotheks-Datei des eigenen Sounds ueberschreiben, mit Rueckfrage */
            char l_[40]; uint32_t j = 0; const char *a_ = qq->upd ? "Overwrite " : "Update ";
            while (*a_) l_[j++] = *a_++;
            for (uint32_t q_ = 0; qq->cur[q_] && q_ < 23u; q_++) l_[j++] = qq->cur[q_];
            if (qq->upd) l_[j++] = '?';
            l_[j] = 0;
            if (up_) { DL_COLOR(0xFFFFFFu); DL_LINEW(32u); DL_BEGIN(PRIM_LINES); DL_V2F(42u, 89u); DL_V2F(42u, 107u); DL_END(); }
            DL_COLOR(qq->upd ? 0xFFD400u : up_ ? 0xFFFFFFu : 0x6E6E6Eu); CMD_TEXT(54, 98, 27u, OPT_CENTERY, l_);
        }
        DL_COLOR(C_INFO);
        CMD_TEXT(312, 132, 26u, OPT_RIGHTX | OPT_CENTERY, "Turn: folder");
        if (!up_) CMD_TEXT(312, 152, 26u, OPT_RIGHTX | OPT_CENTERY, "Shift+turn: name");
        CMD_TEXT(312, 172, 26u, OPT_RIGHTX | OPT_CENTERY, qq->upd ? "Push: overwrite" : up_ ? "Push: update" : "Push: save");
        DL_COLOR(C_LATCH); CMD_TEXT(WV_X + WV_W, WV_IY + 8u, f0, OPT_RIGHTX, "VIEW");
        return;
    }
    for (uint32_t slot = 0; slot < 15u; slot++) {
        int32_t k = ds_slot_param((uint32_t)m, slot);
        if (k < 0) continue;
        uint32_t x0 = DSP_X0 + (slot % 5u) * DSP_W, y0 = DSP_Y0 + (slot / 5u) * DSP_H, cx = x0 + DSP_W / 2u, on = dsst() && dsst()->pg_foc == slot + 1u;
        const char *n = ds_edit_name((uint32_t)m, (uint32_t)k);
        uint32_t i = 0; for (; n[i] && i < 15u; i++) nm[i] = n[i];
        nm[i] = 0;
        ds_edit_text(&p, (uint32_t)k, val, sizeof val);
        DL_SCXY(x0 + 1u, y0); DL_SCSZ(DSP_W - 2u, DSP_H);
        DL_COLOR(on ? 0xFFFFFFu : 0x8C8C8Cu);
        CMD_TEXT(cx, (int32_t)(y0 + 8u), 26u, OPT_CENTER, nm);
        DL_COLOR(0xFFFFFFu);
        CMD_TEXT(cx, (int32_t)(y0 + 24u), 27u, OPT_CENTER, val);
        uint32_t b0 = x0 + 8u, b1 = x0 + DSP_W - 8u, bf = b0 + (b1 - b0) * ds_edit_get(&p, (uint32_t)k) / 255u, by = y0 + 40u;
        DL_LINEW(16u * 2u);
        DL_COLOR(0x2A2A2Au); DL_BEGIN(PRIM_LINES); DL_V2F(b0, by); DL_V2F(b1, by); DL_END();
        if (bf > b0) { DL_COLOR(on ? 0xFFD400u : 0x3D5A85u); DL_BEGIN(PRIM_LINES); DL_V2F(b0, by); DL_V2F(bf, by); DL_END(); }
        uint32_t mk = (lfo_ds_mark && dsst()) ? lfo_ds_mark(dsst()->pg_t, (uint32_t)m, (uint32_t)k) : 0u;   /* 055k: LFO-Farbe */
        if (mk) { DL_COLOR(mk & 0xFFFFFFu); DL_POINTSZ(16u * 3u); DL_BEGIN(PRIM_POINTS); DL_V2F(bf, by); DL_END(); }   /* 11.12.: LFO-Punkt auf dem Balken statt vor dem Namen */
    }
    DL_SCXY(0u, 0u); DL_SCSZ(2048u, 2048u);
    if (sv_shift()) {                                     /* Nutzer 24.11.: Reiter für die linken Tasten wie FreePlay */
        key_tile(0, "Save");
        key_tile(1, "Mutate");
    }
    {                                                     /* Kopf unten: DS-Modell + Sample-Name links, VIEW rechts */
        char h[40]; uint32_t j = 0;
        const char *a = "DS ", *b = ds_model_name((uint32_t)m);
        while (*a && j < 38u) h[j++] = *a++;
        while (*b && j < 38u) h[j++] = *b++;
        if (w->t0[0] && j < 22u) { h[j++] = ' '; h[j++] = '-'; h[j++] = ' '; for (uint32_t q = 0; w->t0[q] && j < 27u; q++) h[j++] = w->t0[q]; }   /* 14.12.: Platz fuer SHIFT */
        h[j] = 0;
        volatile ds_play_t *q = dsst();
        if (q && (q->save_req || q->save_busy)) { DL_COLOR(0xFFD400u); CMD_TEXT(DSP_X0 + 4u, WV_IY + 8u, f0, 0, "Saving..."); }   /* 13.12.: msg = Name bis fertig */
        else if (q && q->msg_until && (int32_t)(q->msg_until - DSV_MILLIS()) > 0) { DL_COLOR(0xFFD400u); CMD_TEXT(DSP_X0 + 4u, WV_IY + 8u, f0, 0, (const char *)q->msg); }
        else { DL_COLOR(C_INFO); CMD_TEXT(DSP_X0 + 4u, WV_IY + 8u, f0, 0, h); }
        if (q && q->mod) {                                /* 16.12. (Nutzer): Leuchtpunkt = Sound weicht vom zuletzt gespeicherten ab (dssave.c ref_poll) */
            DL_COLOR(0x4A3D00u); DL_POINTSZ(16u * 6u); DL_BEGIN(PRIM_POINTS); DL_V2F(DSP_X0 - 7u, WV_IY + 21u); DL_END();
            DL_COLOR(0xFFD400u); DL_POINTSZ(16u * 3u); DL_BEGIN(PRIM_POINTS); DL_V2F(DSP_X0 - 7u, WV_IY + 21u); DL_END();
        }
        DL_COLOR(C_LATCH); CMD_TEXT(WV_X + WV_W, WV_IY + 8u, f0, OPT_RIGHTX, "VIEW");
        if (!sv_shift()) { DL_COLOR(0x4D4D4Du); CMD_TEXT(WV_X + WV_W - 52u, WV_IY + 8u, f0, OPT_RIGHTX, "SHIFT"); }   /* 14.12. F8 (Nutzer): Optionen hinter Shift */
    }
}
void wv_ds(uint32_t t) {
    volatile wv_t *w = WV;
    volatile ds_play_t *q = dsst();
    if (w->magic != WV_MAGIC || !q) return;
    q->pg_req = 1u;
    wv_kb(1, t, -1, 0x7FFF, "", "", "", 0u);
}
static int32_t ds_pick(uint32_t t);
static int sample_at(int32_t si, uint32_t *data, uint32_t *frames);
int wv_ds_current(const int16_t **data, uint32_t *frames) {
    volatile wv_t *w = WV;
    if (!wv_ds_on() || !w->data) return 0;
    *data = (const int16_t *)(uintptr_t)w->data; *frames = w->frames;
    return 1;
}
static void ds_msg(volatile ds_play_t *q, const char *t, uint32_t ms) {
    uint32_t i = 0; for (; t[i] && i < 27u; i++) q->msg[i] = t[i];
    q->msg[i] = 0; q->msg_until = DSV_MILLIS() + ms;
}
int sv_shift(void);                                         /* slview.c: Shift gehalten */
/* Mutate (sanfte Zufallsvariation) mit Rückschritt-Ring; Undo = letzten Stand zurück */
static void ds_mutate(volatile wv_t *w, volatile ds_play_t *q, int undo) {
    int32_t si_ = ds_si_of ? ds_si_of((const int16_t *)(uintptr_t)w->data) : -1;
    if (q->und_si != si_) { q->un = 0; q->und_si = (int16_t)si_; }   /* 15.12.: Rueckschritte gehoeren zu einem Sound (sonst bekam ein anderer dessen Kopf) */
    if (undo) {
        if (!q->un) { ds_msg(q, "Nothing to undo", 800u); return; }
        q->uh = (uint8_t)((q->uh + 7u) & 7u); q->un--;
        if (ds_ed_touch) ds_ed_touch((const int16_t *)(uintptr_t)w->data);
        volatile int16_t *dst = (volatile int16_t *)(uintptr_t)w->data;
        for (uint32_t i = 0; i < DS_HDR_LEN; i++) dst[i] = q->undo[q->uh][i];
        ds_msg(q, "Undo", 800u);
        return;
    }
    ds_par_t p;
    if (ds_read(w, &p) < 0) return;
    { const volatile int16_t *src = (const volatile int16_t *)(uintptr_t)w->data; for (uint32_t i = 0; i < DS_HDR_LEN; i++) q->undo[q->uh][i] = src[i]; }
    q->uh = (uint8_t)((q->uh + 1u) & 7u); if (q->un < 8u) q->un++;
    if (ds_ed_touch) ds_ed_touch((const int16_t *)(uintptr_t)w->data);
    ds_edit_mutate(&p, DSV_MILLIS() * 2654435761u ^ ((uint32_t)q->uh << 24), 40u);
    ds_sig_write_preset((int16_t *)(uintptr_t)w->data, &p);
    ds_msg(q, "Mutate", 800u);
}
/* Encoder auf der DS-Seite (Nutzer 07.12.): kein Mutate/Undo mehr, Encoder bleibt frei für Navigation (Seitenwechsel).
 * Bis dahin wird das Ereignis nur geschluckt, damit die Firmware in View nichts an Steps ändert. 1 = Ereignis gehört der Seite. */
/* 13.12.: Save-new-Liste offen (pg_r): Encoder wählt die Kategorie, Shift + Drehen würfelt einen neuen Namen */
int wv_ds_enc(int delta, int shift) {
    volatile ds_play_t *q = dsst();
    if (!wv_ds_on() || !q) return 0;
    if (q->pg_r == 1u && delta) {
        q->upd = 0;                                        /* 15.12.: Drehen nimmt die Rueckfrage zurueck */
        if (shift) {                                       /* 14.12. B7: vor/zurueck in der Namensfolge */
            if (q->pg_r2 == DS_UPD) return 1;
            int32_t ix = (int32_t)(int16_t)((uint16_t)(uint8_t)q->msg[24] | (uint16_t)((uint16_t)(uint8_t)q->msg[25] << 8)) + (delta > 0 ? 1 : -1);
            q->msg[24] = (char)((uint32_t)ix & 0xFFu); q->msg[25] = (char)(((uint32_t)ix >> 8) & 0xFFu);
            ds_name_at(q);
        }
        else {                                             /* Reihenfolge: (Update,) Kick … Free */
            int32_t lo = q->own ? -1 : 0, c = q->pg_r2 == DS_UPD ? -1 : (int32_t)q->pg_r2;
            c += delta > 0 ? 1 : -1;
            c = c < lo ? lo : c >= (int32_t)DS_NCAT ? (int32_t)DS_NCAT - 1 : c;
            q->pg_r2 = (uint8_t)(c < 0 ? (int32_t)DS_UPD : c);
        }
        if (WV->mgr) redraw_me(WV->mgr);
    }
    return 1;
}
/* Tasten (Nutzer 24.11.): Shift halten zeigt links am Display „Save new“ (Taste 0, oben) und „Mutate“ (Taste 3, unten).
 * Shift + Taste 0 = Save as new (ds_save_poll), Shift + Taste 3 = Mutate. Shift selbst: nur neu zeichnen. 1 = verbraucht.
 * 07.12.: Shift + Live Rec (Taste 7, = Undo der Firmware) nimmt auf der DS-Seite das letzte Mutate zurück (8 Stufen);
 * das Firmware-Undo bekommt das Ereignis dann nicht (sonst würde zugleich das Pattern zurückgesetzt). */
int wv_ds_button(uint32_t btn, uint32_t ev, uint32_t shift) {
    volatile wv_t *w = WV;
    volatile ds_play_t *q = dsst();
    if (!wv_ds_on() || !q) return 0;
    if (btn == 10u) { if (w->mgr) redraw_me(w->mgr); return 0; }
    if (q->pg_r == 2u) {                                  /* gespeichert: Loslassen der Taste noch schlucken (sonst oeffnet Encoder-Druck das Menue) */
        if ((btn == 6u || btn == 0u) && ev != 0u) { q->pg_r = 0; return 1; }
        q->pg_r = 0;
    }
    if (q->pg_r == 1u) {                                  /* 13.12.: Save-new-Liste offen */
        if (btn == 6u || btn == 0u) {                     /* Encoder-Druck (oder nochmal Taste oben) = speichern */
            if (ev == 0u && !q->save_busy && !q->save_req) {
                if (q->pg_r2 == DS_UPD && !q->upd) q->upd = 1;                  /* erst fragen */
                else { q->hold = (uint8_t)(sv_steps_held_now() != 0); q->save_req = (uint8_t)(1u + q->pg_r2); q->upd = 0; q->pg_r = 2; q->msg_until = 0; }
            }
            if (w->mgr) redraw_me(w->mgr);
            return 1;
        }
        if (ev == 0u) { q->pg_r = 0; q->msg[0] = 0; if (w->mgr) redraw_me(w->mgr); }   /* jede andere Taste: abbrechen */
        return btn == 3u ? 1 : 0;                         /* Taste unten links nur schliessen, sonst normal weiter */
    }
    if (btn == 7u && ev != 0u && q->un_r) { q->un_r = 0; return 1; }   /* Loslassen zum verbrauchten Druck */
    if (btn == 7u && ev == 0u) q->un_r = 0;
    if (!shift || (btn != 0u && btn != 3u && btn != 7u)) return 0;
    /* 20.12. (Geraetetest): nichts zum Zuruecknehmen am Sound → normales Undo der Firmware (Steps). Vorher auf der DS-Seite wirkungslos. */
    if (btn == 7u) {
        if (ev != 0u || !q->un || (ds_si_of && q->und_si != ds_si_of((const int16_t *)(uintptr_t)w->data))) return 0;
        q->un_r = 1;
    }
    if (ev == 0u) {
        if (btn == 7u) ds_mutate(w, q, 1);
        else if (btn == 0u) {                             /* 13.12. (Nutzer): Liste "Save new to …" – Kategorie vor dem Schreiben */
            if (!q->save_busy && !q->save_req) {
                ds_par_t p_; int m_ = ds_read(w, &p_);
                q->pg_r2 = (uint8_t)(ds_cat_default ? ds_cat_default(ds_si_of ? ds_si_of((const int16_t *)(uintptr_t)w->data) : q->pg_si, m_ < 0 ? 0u : (uint32_t)m_) : 4u);
                if (q->pg_r2 >= DS_NCAT) q->pg_r2 = DS_NCAT - 1u;
                q->upd = 0; q->cur[0] = 0;
                q->own = (uint8_t)(ds_own && ds_si_of ? ds_own(ds_si_of((const int16_t *)(uintptr_t)w->data), (char *)q->cur, sizeof q->cur) : 0u);
                {   /* 14.12. B7: Name = Folge (Startwert + Index in msg[24..27]), Drehen vor/zurueck geht dieselben Namen durch */
                    uint32_t b_ = DSV_MILLIS() & 0xFFFFu;
                    q->msg[24] = 0; q->msg[25] = 0; q->msg[26] = (char)(b_ & 0xFFu); q->msg[27] = (char)(b_ >> 8);
                    ds_name_at(q);
                }
                q->msg_until = 0; q->pg_r = 1;
            }
        }
        else ds_mutate(w, q, 0);
        if (w->mgr) redraw_me(w->mgr);
    }
    return 1;
}
int wv_ds_on(void) { volatile wv_t *w = WV; volatile ds_play_t *q = dsst(); return w->magic == WV_MAGIC && q && w->on && w->view == 1u && q->pg_on; }
int wv_ds_knob(uint32_t knob, int delta) {
    volatile wv_t *w = WV;
    if (!wv_ds_on() || knob >= 15u) return 0;
    ds_par_t p;
    int m = ds_read(w, &p);
    if (m < 0) return 0;
    int32_t k = ds_slot_param((uint32_t)m, knob);
    dsst()->pg_foc = (uint8_t)(knob + 1u);
    if (k >= 0 && delta && sv_shift() && lfo_ds_knob) {   /* 055k: Shift + Drehen = LFO-Tiefe (Preset bleibt) */
        lfo_ds_knob(dsst()->pg_t, (uint32_t)m, (uint32_t)k, delta);
    } else if (k >= 0 && delta) {
        int32_t v = (int32_t)ds_edit_get(&p, (uint32_t)k);
        if (ds_edit_kind((uint32_t)m, (uint32_t)k) == DS_PK_CHOICE) v += delta > 0 ? 85 : -85;
        else v += delta * 2;                              /* 128 Rasten über den ganzen Bereich */
        ds_edit_set(&p, (uint32_t)k, (uint32_t)(v < 0 ? 0 : v > 255 ? 255 : v));
        if (ds_ed_touch) ds_ed_touch((const int16_t *)(uintptr_t)w->data);
        ds_sig_write_preset((int16_t *)(uintptr_t)w->data, &p);   /* Kopf im SDRAM: DS hört es im nächsten Block */
    }
    if (w->mgr) redraw_me(w->mgr);
    return 1;                                             /* auch unbelegte Felder gehören der Seite (kein Seitenwechsel) */
}
int wv_ds_touch(uint32_t knob, int ev) {
    volatile wv_t *w = WV;
    if (!wv_ds_on()) return 0;
    if (ev == 0 && knob < 15u) { dsst()->pg_foc = (uint8_t)(knob + 1u); if (w->mgr) redraw_me(w->mgr); }
    return 1;
}

int gp_active(void) __attribute__((weak));                  /* 0.3: Granular-Seite (grpage.c, ext) */
void gp_draw(void) __attribute__((weak));
int mp_active(void) __attribute__((weak));                  /* 0.3: Hauptseite (mainpage.c, ext) */
int pp_take(uint32_t view, int32_t i0, int32_t i1, uint32_t sel) __attribute__((weak));   /* 11.12.: Paarseite (pairpage.c, ext) */
int pp_take_wave(uint32_t view, int32_t i0, int32_t i1, uint32_t sel, uint32_t t) __attribute__((weak));   /* 12.12.: Sample-Paare */
void pp_draw(void) __attribute__((weak));
void pp_view_slicer(void) __attribute__((weak));       /* 13.12.: pairpage.c */
int pp_poll(void) __attribute__((weak));
static int pp_on(void);                                     /* 11.12.: weiter unten */
void mp_draw(void) __attribute__((weak));
uint32_t mp_step(uint32_t t) __attribute__((weak));
void wv_redraw(void) { volatile wv_t *w = WV; if (w->magic == WV_MAGIC && w->on && w->mgr) redraw_me(w->mgr); }
static uint32_t wv_draw_(void *self);
static uint32_t wv_draw(void *self) {                    /* 15.12.: Zeitmessung (Ruckeln-Diagnose, sv_x_t.pf_d*) */
    uint32_t t0 = (uint32_t)((uint64_t (*)(void))0x000139A9u)();
    uint32_t r = wv_draw_(self);
    sv_x_t *x = sv_xget(0);
    if (x) { uint32_t d = (uint32_t)((uint64_t (*)(void))0x000139A9u)() - t0; x->pf_dn++; if (d > x->pf_dmax) x->pf_dmax = d; }
    return r;
}
static uint32_t wv_draw_(void *self) {
    (void)self;
    volatile wv_t *w = WV;
    if (gp_active && gp_draw && gp_active()) { CO_BEGIN(); CMD_DLSTART(); DL_SAVE(); gp_draw(); DL_RESTORE(); CO_END(); return 0; }   /* 0.3 */
    if (mp_active && mp_draw && mp_active()) { CO_BEGIN(); CMD_DLSTART(); DL_SAVE(); mp_draw(); DL_RESTORE(); CO_END(); return 0; }   /* 0.3: Hauptseite */
    if (dsst() && dsst()->pg_on) { CO_BEGIN(); CMD_DLSTART(); DL_SAVE(); ds_draw_page(w); DL_RESTORE(); CO_END(); return 0; }   /* 052 */
    if (pp_on() && pp_draw) { CO_BEGIN(); CMD_DLSTART(); DL_SAVE(); pp_draw(); DL_RESTORE(); CO_END(); return 0; }   /* 11.12.: Paarseite */
    if (w->view == 1u && w->nsl && pp_view_slicer) { CO_BEGIN(); CMD_DLSTART(); DL_SAVE(); pp_view_slicer(); DL_RESTORE(); CO_END(); return 0; }   /* 13.12.: Slicer in View, neuer Stil */
    const uint32_t X = WV_X, Y = WV_Y, Wd = WV_W, Hd = WV_H;
    wv_env_t env[2];                                      /* 13.11.: Huelle nur an einem Bereich → wenig Stack */
    uint32_t nenv = env_list(w, env, 2u);
    CO_BEGIN(); CMD_DLSTART();
    DL_SAVE();
    if (w->sp0 != 0xFFFFu) { DL_LINEW(16); DL_BEGIN(PRIM_RECTS); DL_COLOR(C_SPRAY); DL_V2F(X + w->sp0, Y); DL_V2F(X + w->sp1, Y + Hd - 1u); DL_END(); }
    /* 13.11.: kein heller Kasten. Grundton nur INNERHALB der Huellkurve (unten verankert: Anstieg von unten links, oben gerade,
     * Abfall nach unten rechts) – zeigt "das wird gespielt"; ohne Huelle der ganze gespielte Bereich. Rechtecke statt Bitmap-Streifen
     * (billig fuer den FT81x: vorher 76 Bitmap-Aufrufe je Bild → Ruckeln beim Drehen). */
    {
        DL_LINEW(16); DL_BEGIN(PRIM_RECTS); DL_COLOR(C_TINT);
        uint32_t yb = Y + Hd - 1u;
        if (nenv) {
            for (uint32_t k = 0; k < nenv; k++) {
                uint32_t x0 = env[k].x0, xa = env[k].xa, xd = env[k].xd, x1 = env[k].x1;
                if (xd > xa) { DL_V2F(X + xa, Y); DL_V2F(X + xd, yb); }
                for (uint32_t r = 0; r < 2u; r++) {              /* Treppe fuer Anstieg (r 0) und Abfall (r 1), hoechstens 16 Stufen */
                    uint32_t a = r ? xd : x0, b = r ? x1 : xa;
                    if (b <= a) continue;
                    uint32_t wv = b - a, st = wv / 16u + 1u;
                    for (uint32_t x = a; x < b; x += st) {
                        uint32_t xe = x + st > b ? b : x + st;
                        uint32_t xm = (x + xe) / 2u - a;
                        uint32_t h = r ? (Hd * (wv - xm)) / wv : (Hd * xm) / wv;
                        if (h) { DL_V2F(X + x, Y + Hd - h); DL_V2F(X + xe, yb); }
                    }
                }
            }
        } else if (w->br0 != 0xFFFFu) { DL_V2F(X + w->br0, Y); DL_V2F(X + w->br1, yb); }
        DL_END();
    }
    if (w->upl) {
        DL_HANDLE(BMP_HANDLE); DL_SOURCE(RAMG_BMP); DL_LAYOUT(2u, WV_STRIDE, Hd); DL_SIZE(0, 0, 0, Wd, Hd);
        DL_COLOR(C_DIM); DL_BEGIN(PRIM_BITMAPS); DL_V2F(X, Y); DL_END();
        if (w->br0 != 0xFFFFu) {
            DL_SCXY(X + w->br0, Y); DL_SCSZ((uint32_t)(w->br1 - w->br0) + 1u, Hd);
            DL_COLOR(C_TEXT); DL_BEGIN(PRIM_BITMAPS); DL_V2F(X, Y); DL_END();
        }
    }
    DL_RESTORE();
    if (w->br0 != 0xFFFFu && !w->nsl) {                      /* duenne Linien an Start und Ende (normale Spur) */
        DL_COLOR(C_LINE); DL_LINEW(16); DL_BEGIN(PRIM_LINES);   /* 12.12. Schaerfe: gerade Breite (2 px) auf ganzen Pixeln */
        DL_V2F(X + w->br0, Y); DL_V2F(X + w->br0, Y + Hd - 1u); DL_V2F(X + w->br1, Y); DL_V2F(X + w->br1, Y + Hd - 1u);
        DL_END();
    }
    if (nenv) {                                               /* Umriss der Huellkurve, unten verankert */
        DL_COLOR(C_ENV); DL_LINEW(16); DL_BEGIN(PRIM_LINES);
        uint32_t yt = Y + 1u, yb = Y + Hd - 2u;
        for (uint32_t k = 0; k < nenv; k++) {
            uint32_t x0 = env[k].x0, xa = env[k].xa, xd = env[k].xd, x1 = env[k].x1;
            if (xa > x0) { DL_V2F(X + x0, yb); DL_V2F(X + xa, yt); }
            if (xd > xa) { DL_V2F(X + xa, yt); DL_V2F(X + xd, yt); }
            if (x1 > xd) { DL_V2F(X + xd, yt); DL_V2F(X + x1, yb); }
        }
        DL_END();
    }
    if (w->nsl > 1u) {
        /* 13.11.: feinere Slice-Grenzen (Nutzerwunsch); 12.12. Schaerfe: 1 px voll statt halb hell ueber zwei Pixel – Radius 8 auf der
         * Pixelmitte (VERTEX_FORMAT 1/16 px) */
        DL_COLOR(C_GRID); DL_LINEW(8); dlw(0x27000004u); DL_BEGIN(PRIM_LINES);
        for (uint32_t k = 0; k < w->nsl; k++) {               /* 031: Linien aus den echten Grenzen (Grid, Breite, Versatz, Beat) */
            int32_t a, b;
            sl_bounds(w->track, k, w->nsl, 0x7FFF, &a, &b);
            if (a >= 0x7FFE) break;                           /* hinter dem Sample-Ende */
            uint32_t px = ((uint32_t)a * Wd + 0x3FFFu) / 0x7FFFu;   /* gerundet: Grenzen fallen auf k·304/N */
            if (a > 0 && px > 0u && px < Wd) { V16P(X + px, Y); V16P(X + px, Y + Hd - 1u); }
            uint32_t pe = ((uint32_t)b * Wd + 0x3FFFu) / 0x7FFFu;
            if (k + 1u == w->nsl && b < 0x7FFF && pe < Wd) { V16P(X + pe, Y); V16P(X + pe, Y + Hd - 1u); }
        }
        DL_END(); dlw(0x27000000u);
    }
    if ((w->v13 == 3 || w->v13 == 4) && sv_focus_knob() == 11u && sv_beat_thr(w->track)) {   /* 036: Schwelle der Sensitivity */
        int32_t half = (int32_t)(Hd / 2u), amp = half - 1, off_ = ((int32_t)(sv_beat_thr(w->track) >> 8) * amp) / 128;
        if (off_ > amp) off_ = amp;
        DL_COLOR(C_ACC); DL_LINEW(16); DL_BEGIN(PRIM_LINES);
        DL_V2F(X, Y + (uint32_t)(half - 1 - off_)); DL_V2F(X + Wd - 1u, Y + (uint32_t)(half - 1 - off_));
        DL_V2F(X, Y + (uint32_t)(half + off_)); DL_V2F(X + Wd - 1u, Y + (uint32_t)(half + off_));
        DL_END();
    }
    if (w->mk != 0xFFFFu) {
        DL_COLOR(C_ACC); DL_LINEW(32); DL_BEGIN(PRIM_LINES);
        uint32_t x = X + (w->mk > Wd - 1u ? Wd - 1u : w->mk);
        DL_V2F(x, Y); DL_V2F(x, Y + Hd - 1u); DL_END();
    }
    {                                                         /* 038: Play-Marker */
        uint32_t pp = sv_play_state()[0];
        if (!w->nsl && pp && w->track < 8u && sl_is_granular(SLR->mode[w->track]) && gr_state(w->track)) {   /* 039: jeder Grain eine Linie */
            gr_t *g = gr_state(w->track);
            uint32_t node = SLR->node[w->track];
            uint32_t len = RAM_OK(node) ? *(const volatile uint32_t *)(node + 0xD8u + 0x24u) : 0u;
            if (len >= 2u) {
                uint32_t sh = 0;
                while ((len >> sh) >= (1u << 22)) sh++;
                DL_COLOR(C_PLAY); DL_LINEW(16); DL_BEGIN(PRIM_LINES);
                for (uint32_t j = 0; j < GR_MAXG; j++) {
                    if (!g->act[j] || g->ipos[j] < 0 || (uint32_t)g->ipos[j] >= len) continue;
                    uint32_t xg = X + (((uint32_t)g->ipos[j] >> sh) * Wd) / (len >> sh);
                    DL_V2F(xg, Y); DL_V2F(xg, Y + Hd - 1u);
                }
                DL_END();
            }
        }
        if (!w->nsl && w->hl0 != 0xFFFFu && w->hl1 > w->hl0 && w->track < 8u && sl_is_granular(SLR->mode[w->track])) {   /* 040: Grain-Fenster (13.11.: nur Granular, zeichnete auf normalen Spuren einen Rahmen) */
            uint32_t x0 = w->hl0, x1 = w->hl1, fw = (x1 - x0) * w->v14 / 100u, yb = Y + Hd - 2u, yt = Y + 1u;
            DL_COLOR(C_ENV); DL_LINEW(16); DL_BEGIN(PRIM_LINES);
            DL_V2F(X + x0, yb); DL_V2F(X + x0 + fw, yt);
            DL_V2F(X + x0 + fw, yt); DL_V2F(X + x1 - fw, yt);
            DL_V2F(X + x1 - fw, yt); DL_V2F(X + x1, yb);
            DL_END();
        }
        if (w->nsl && pp) {
            uint32_t xp = X + pp - 1u;
            DL_COLOR(C_PLAY); DL_LINEW(16); DL_BEGIN(PRIM_LINES);
            DL_V2F(xp, Y); DL_V2F(xp, Y + Hd - 1u); DL_END();
        }
    }
    if (w->view == 1u && !w->nsl && w->track < 8u && sl_is_granular(SLR->mode[w->track])) {   /* 044: Schriftzug */
        DL_COLOR(gr_cfg(w->track)->drone ? C_DRONE : C_DRONE0);
        CMD_TEXT(X + Wd - 4u, Y + 2u, font_h(0), OPT_RIGHTX, "DRONE");
    }
    /* 033: Fokus w->v13 (nach wv_layout): 0 keiner, 1/2 Step-Ansicht oben/unten, 3/4 Slicer-Seite oben/unten. Die zwei Tasten fuer den
     * Fokus liegen links neben dem Display uebereinander, deshalb steht der obere Parameter ueber, der untere unter der Waveform. */
    uint32_t fix4 = (SL_PLAIN(w->mode) && !w->nsl && w->v13 >= 11 && w->v13 <= 14) ? (uint32_t)w->v13 - 10u : 0u;   /* 045 */
    uint32_t foc = fix4 ? 0u : w->v13 > 0 && w->v13 <= 4 ? (uint32_t)w->v13 : 0u;
    uint32_t f0 = font_h(0);
    const volatile char *tl, *tr, *bl, *br;                    /* oben links/rechts, unten links/rechts */
    if (foc == 3u || foc == 4u) { tl = w->i0; tr = w->t1; bl = w->i1; br = w->t0; }
    else if (foc == 1u || foc == 2u) { tl = w->t0; tr = w->i1; bl = w->t1; br = w->i0; }
    else { tl = w->t0; tr = w->t1; bl = w->i0; br = w->i1; }
    /* Ohne Fokus oben gross, wenn es passt (Font 1 = 22×33); mit Fokus beide Parameter gleich gross (Font 0), direkt an der Waveform */
    uint32_t fi = (!foc && !fix4 && text_w(1, tl) + text_w(1, tr) + 12u <= Wd) ? 1u : 0u;
    uint32_t fh = ((const uint16_t *)(FONTTAB + 0x1Cu * fi))[4];
    uint32_t yt = (foc || fix4) ? 40u : WV_TY;
    for (uint32_t i = 0; i < 4u; i++) {
        const volatile char *tx = i == 0u ? tl : i == 1u ? tr : i == 2u ? bl : br;
        if (!tx[0]) continue;
        uint32_t upper = i < 2u, right = i & 1u;
        uint32_t fx = upper ? fi : 0u, y = upper ? yt : WV_IY, tw = text_w(fx, tx);
        uint32_t x = right ? X + Wd : X;
        uint32_t c = (upper && !foc) ? C_TEXT : C_INFO;
        uint32_t act = (foc == 1u || foc == 3u) ? 0u : (foc == 2u || foc == 4u) ? 2u : 9u;   /* aktives Feld */
        if (fix4) {                                       /* 045: feste Felder TL/TR/BL/BR, aktives mit Kasten (auch rechts) */
            uint32_t a4 = fix4 == 1u ? 0u : fix4 == 2u ? 1u : fix4 == 3u ? 2u : 3u;
            c = C_TEXT;
            if (i == a4) {
                uint32_t x0 = right ? X + Wd - tw - 2u : (X > 3u ? X - 3u : 0u), x1 = right ? X + Wd + 3u : X + tw + 2u;
                DL_COLOR(C_ACC); DL_LINEW(16); DL_BEGIN(PRIM_RECTS); DL_V2F(x0, y); DL_V2F(x1, y + 21u); DL_END();
                c = 0xFFFFFFu;                              /* 11.12.: weiss auf Rot (schwarz auf Rot war schlecht lesbar) */
            }
            DL_COLOR(c);
            CMD_TEXT(x, y, f0, right ? OPT_RIGHTX : 0, (const char *)tx);
            continue;
        }
        if (foc && i == act) {
            DL_COLOR(C_ACC); DL_LINEW(16); DL_BEGIN(PRIM_RECTS);
            DL_V2F(X > 3u ? X - 3u : 0u, y); DL_V2F(X + tw + 2u, y + 21u); DL_END();
            c = 0xFFFFFFu;
        } else if (foc && !right && (i == 0u || i == 2u)) c = C_TEXT;   /* der andere Wert desselben Knobs: lesbar, nicht markiert */
        DL_COLOR(c);
        CMD_TEXT(x, y, upper ? fh : f0, right ? OPT_RIGHTX : 0, (const char *)tx);
    }
    if (w->nsl) {                                        /* 045: View-Rastung unten zwischen den Texten: grau = einrastbar, gruen = eingerastet */
        uint32_t wl = text_w(0, bl), wr = text_w(0, br), wv = text_w(0, "VIEW");
        uint32_t xm = X + Wd / 2u, h = wv / 2u + 8u;      /* fest in der Mitte (Nutzer: sprang mit dem rechten Text) */
        if (X + wl <= xm - h && X + Wd - wr >= xm + h) {  /* nur wenn es keinen Text beruehrt */
            DL_COLOR(w->view == 1u ? C_LATCH : C_LINE);
            CMD_TEXT(xm, WV_IY, f0, OPT_CENTERX, "VIEW");
        }
    }
    if (!w->frames) { DL_COLOR(C_TEXT); CMD_TEXT(X + Wd / 2u, Y + Hd / 2u, f0, OPT_CENTER, "No Sample"); }
    else if (!w->upl) { DL_COLOR(C_INFO); CMD_TEXT(X + Wd / 2u, Y + Hd / 2u, f0, OPT_CENTER, "..."); }
    CO_END();
    return 0;
}
static uint32_t wv_nop(void *self) { (void)self; return 0; }

/* vtable im eigenen RAM wie die Widget-Klassen 0x9AF58 … (10 Methoden): [0] zeichnen, [1] anhaengen (Original
 * 0x877C), [2] abschliessen (Original 0x8750), [3…8] Setter (vom Manager nur fuer eigene Plaetze gerufen → nie),
 * [9] Zerstoeren (Objekt liegt im eigenen RAM → nichts freigeben) */
static uint32_t vt_addr(void) { return (uint32_t)(uintptr_t)&WV->vt[0]; }

static void build_vt(void) {
    volatile wv_t *w = WV;
    for (uint32_t i = 0; i < 10u; i++) w->vt[i] = (uint32_t)(uintptr_t)wv_nop | 1u;
    w->vt[0] = (uint32_t)(uintptr_t)wv_draw | 1u;
    w->vt[1] = APP_FN;
    w->vt[2] = FIN_FN;
}

/* eigenes Widget in einen freien Platz (hoechster freier zuerst: wird zuerst angehaengt = ganz unten) */
static uint32_t ensure_slot(uint32_t mgr) {
    volatile wv_t *w = WV;
    uint32_t me = (uint32_t)(uintptr_t)&w->obj[0];
    if (w->slot < 50u && slot_ptr(mgr, w->slot) == me) return w->slot;
    uint32_t arr = *(const volatile uint32_t *)(mgr + 8u);
    if (!RAM_OK(arr)) return 0xFFFFFFFFu;
    for (uint32_t k = 50u; k-- > 0u;) {
        if (((volatile uint32_t *)arr)[k] == 0u) {
            for (uint32_t i = 0; i < 16u; i++) w->obj[i] = 0;
            build_vt();
            w->obj[0] = vt_addr();
            w->obj[13] = 12u;                            /* +0x34 Typ (eigener, ausserhalb 0…11) */
            ((volatile uint32_t *)arr)[k] = me;
            w->slot = k;
            return k;
        }
    }
    w->slot = 0xFFFFFFFFu;
    return 0xFFFFFFFFu;
}

static void hide_view(uint32_t mgr, uint32_t view) {
    for (uint32_t i = 0; i < 6u; i++) {
        uint32_t id = *(const volatile uint32_t *)(view + 0xDCu + 4u * i);
        if (id < 50u) mgr_call(mgr, 0x28u, id);          /* vt+0x28 (0x3968): Sichtbar-Bit loeschen */
    }
}
static void show_view(uint32_t mgr, uint32_t view) {    /* 045: Gegenstueck zu hide_view */
    if (!RAM_OK(view)) return;
    for (uint32_t i = 0; i < 6u; i++) {
        uint32_t id = *(const volatile uint32_t *)(view + 0xDCu + 4u * i);
        if (id < 50u && RAM_OK(slot_ptr(mgr, id))) mgr_call(mgr, 0x24u, id);
    }
}
static int view_any_visible(uint32_t mgr, uint32_t view) {
    for (uint32_t i = 0; i < 6u; i++) {
        uint32_t id = *(const volatile uint32_t *)(view + 0xDCu + 4u * i);
        if (id < 50u && vis(mgr, id)) return 1;
    }
    return 0;
}
/* 15.12. (Geraet: ganzes Bild stand, solange gedreht wurde; Ring-Messung: Schleife nie > 36 ms). WidgetMgr_process 0x3C90 zeichnet
 * je Aufruf EIN Widget; das Bild (Zustand 2) wird nur zusammengesetzt, wenn kein Commit offen ist (+0x15 = 0). WidgetMgr_commit 0x3A48
 * setzt die Marke jedes Mal auf das Ende der Warteschlange (+0x18 = Schreibindex). Jeder Knob-Schritt reihte unsere grosse Seite neu ein
 * und committete → die Marke lief der Warteschlange davon, kein Bild wurde fertig. Jetzt: einreihen nur, wenn der Manager fertig ist
 * (Zustand 0, kein Commit offen, Warteschlange leer); sonst merken (obj[14] = Zeit, obj[15] = Platz + 1) und in wv_flush_rq nachholen,
 * spaetestens nach RQ_MAX_MS. Zwischen zwei unserer Bilder liegt so immer ein fertiges Bild; Anforderungen dazwischen fallen zusammen. */
#define RQ_MAX_MS 100u
static int mgr_idle(uint32_t mgr) {
    const volatile uint8_t *m = (const volatile uint8_t *)(uintptr_t)mgr;
    return m[0x14] == 0u && m[0x15] == 0u && *(const volatile uint32_t *)(mgr + 0x20u) == *(const volatile uint32_t *)(mgr + 0x24u);
}
static void redraw_now(uint32_t mgr, uint32_t slot) {
    { sv_x_t *x = sv_xget(0); if (x) { x->pf_rq++; x->rq_t = DSV_MILLIS(); } }      /* 15.12.: Diagnose (tatsaechlich eingereiht) */
    mgr_call(mgr, 0x08u, slot);                          /* vt+0x08 (0x3C28): in die Zeichen-Warteschlange */
    mgr_call(mgr, 0x0Cu, 0);                             /* vt+0x0C (0x3A48): Bild nach der Warteschlange */
}
#define RQ_MIN_MS 20u                                       /* 16.12.: seit wv_steps (loopx.c) ist der Manager schnell fertig → Obergrenze 50 Bilder/s */
static int rq_soon(void) { sv_x_t *x = sv_xget(0); return x && DSV_MILLIS() - x->rq_t < RQ_MIN_MS; }
static void redraw_me(uint32_t mgr) {
    volatile wv_t *w = WV;
    if (w->slot >= 50u) return;
    if (!w->obj[15] && mgr_idle(mgr) && !rq_soon()) { redraw_now(mgr, w->slot); return; }
    if (!w->obj[15]) w->obj[14] = DSV_MILLIS();
    w->obj[15] = w->slot + 1u;
}
/* jede Hauptschleife (wv_poll, vor allem anderen): gemerktes Neuzeichnen nachholen */
static void wv_flush_rq(void) {
    volatile wv_t *w = WV;
    uint32_t sl = w->obj[15], mgr = w->mgr;
    if (!sl) return;
    if (!RAM_OK(mgr) || sl - 1u >= 50u || slot_ptr(mgr, sl - 1u) != (uint32_t)(uintptr_t)&w->obj[0]) { w->obj[15] = 0u; return; }
    if ((!mgr_idle(mgr) || rq_soon()) && DSV_MILLIS() - w->obj[14] < RQ_MAX_MS) return;
    w->obj[15] = 0u;
    redraw_now(mgr, sl - 1u);
}

/* 045: Plaetze, die die Slicer-Seite in View verborgen hat. Beim Verlassen von View wieder einblenden, sonst bleibt die Seite
 * der Firmware leer, bis ein Parameter gewaehlt wird (Nutzer 09.11.: View zweimal druecken → alles leer). */
typedef struct { uint32_t magic, lo, hi; } hid_t;
#define HID ((volatile hid_t *)0x1FFFB7C0u)
_Static_assert(0x1FFFB7C0u + sizeof(hid_t) <= 0x1FFFB900u, "hid_t vor NIS");
#define HID_MAGIC 0x41D00450u
static void hid_note(uint32_t k) {
    volatile hid_t *h = HID;
    if (h->magic != HID_MAGIC) { h->lo = 0; h->hi = 0; h->magic = HID_MAGIC; }
    if (k < 32u) h->lo |= 1u << k; else if (k < 64u) h->hi |= 1u << (k - 32u);
}
static void hid_restore(uint32_t mgr) {
    volatile hid_t *h = HID;
    if (h->magic != HID_MAGIC) return;
    for (uint32_t k = 0; k < 50u; k++) {
        uint32_t on = k < 32u ? (h->lo >> k) & 1u : (h->hi >> (k - 32u)) & 1u;
        if (on && RAM_OK(slot_ptr(mgr, k))) mgr_call(mgr, 0x24u, k);       /* vt+0x24: sichtbar */
    }
    h->lo = 0; h->hi = 0;
}

uint32_t sv_fw_screen(void) __attribute__((weak));   /* slview.c (13.11.): aktiver Bildschirm der Firmware */
void sv_fw_redraw(void) __attribute__((weak));      /* slview.c (045): aktiven Bildschirm der Firmware neu zeichnen */
static void off(uint32_t mgr) {
    volatile wv_t *w = WV;
    if (w->on && w->slot < 50u && slot_ptr(mgr, w->slot) == (uint32_t)(uintptr_t)&w->obj[0]) mgr_call(mgr, 0x28u, w->slot);
    w->on = 0;
    if (PP->magic == PP_MAGIC) PP->on = 0;               /* 11.12. */
}

static void copy_txt(volatile char *d, const volatile char *s, uint32_t n) {
    uint32_t i = 0;
    while (i + 1u < n && s[i]) { d[i] = s[i]; i++; }
    d[i] = 0;
}
static uint32_t put_u(volatile char *b, uint32_t k, uint32_t max, uint32_t v, uint32_t mind) {
    char t[10]; uint32_t n = 0;
    do { t[n++] = (char)('0' + v % 10u); v /= 10u; } while ((v || n < mind) && n < 10u);
    while (n && k + 1u < max) b[k++] = t[--n];
    b[k] = 0;
    return k;
}
static uint32_t put_s(volatile char *b, uint32_t k, uint32_t max, const char *s) {
    while (*s && k + 1u < max) b[k++] = *s++;
    b[k] = 0;
    return k;
}

#define MEM_SD(p) ((p) >= SDRAM_LO && (p) < SDRAM_HI - 0x40u && ((p) & 3u) == 0u)

static int16_t step_param(uint32_t step, uint32_t idx, int16_t dflt) {
    /* Steps sind 42 Byte gross → nur 2-Byte-ausgerichtet (z. B. 0x200027DA) */
    if (step < 0x1FFF0000u || step >= 0x2003FF00u || (step & 1u)) return dflt;
    uint32_t vt = *(const volatile uint32_t *)step;
    if (vt < 0x9A000u || vt >= 0xAE000u) return dflt;    /* vtable im Flash */
    uint16_t v = 0;
    uint32_t ok = ((uint32_t (*)(uint32_t, uint32_t, uint16_t *))(((const uint32_t *)vt)[6]))(step, idx, &v);
    return ok ? (int16_t)v : dflt;
}

/* Sample des Steps wie im Original-Formatter: Parameter 9 → Sample-Liste */
static int32_t find_sample(uint32_t step, uint32_t t) {
    volatile wv_t *w = WV;
    int16_t si = step_param(step, 9u, 0);
    if (t < 8u && (sl_slices(SLR->mode[t]) || sl_is_granular(SLR->mode[t]) || SLR->mode[t] == SL_FIXED) && sv_sample(t) >= 0) si = (int16_t)sv_sample(t);   /* 056: Fixed */   /* 029/041: Sample der Spur */
    w->data = 0; w->frames = 0; w->rate = 44100u;
    uint32_t base = *(const volatile uint32_t *)(APP_SAMPLES + 4u);
    if (si < 0 || si >= 255 || !(RAM_OK(base) || MEM_SD(base))) return -1;   /* Liste liegt am Geraet im SDRAM (0x704D52B4) */
    const volatile uint32_t *rec = (const volatile uint32_t *)(base + 0x38u * (uint32_t)si);
    uint32_t b = rec[0], e = rec[1], fr = rec[3];
    if (b == e || !(RAM_OK(b) || MEM_SD(b)) || (b & 3u)) return -1;
    uint32_t d = *(const volatile uint32_t *)b;
    if (d < SDRAM_LO || (d & 1u) || fr < 2u || fr > (SDRAM_HI - d) / 2u) return -1;
    uint32_t r = wv_f2u(rec[4]);
    w->data = d; w->frames = fr; w->rate = (r >= 4000u && r <= 192000u) ? r : 44100u;
    return si;
}

/* 028: erster gesetzter Step der Spur t im aktiven Pattern (wie FUN_0002c51c: Auswahl+0x5C → vt[0](spur) → vt[0](step),
 * Step an = vt[3]); keiner → Standard-Step (Auswahl+0x7C, wird erst beim Beruehren eines Steps mit dessen Werten gefuellt). */
static uint32_t track_step(uint32_t t) {
    uint32_t dflt = *(const volatile uint32_t *)(0x1FFF450Cu + 0x7Cu);
    uint32_t pm = *(const volatile uint32_t *)(0x1FFF450Cu + 0x5Cu);
    if (!RAM_OK(pm)) return dflt;
    uint32_t vt = *(const volatile uint32_t *)pm;
    if (vt < 0x9A000u || vt >= 0xAE000u) return dflt;
    uint32_t tr = ((uint32_t (*)(uint32_t, uint32_t))(((const uint32_t *)vt)[0]))(pm, t);
    if (!RAM_OK(tr) || (tr & 1u)) return dflt;
    uint32_t tvt = *(const volatile uint32_t *)tr;
    if (tvt < 0x9A000u || tvt >= 0xAE000u) return dflt;
    for (uint32_t i = 0; i < 64u; i++) {
        uint32_t sp = ((uint32_t (*)(uint32_t, uint32_t))(((const uint32_t *)tvt)[0]))(tr, i);
        if (sp < 0x1FFF0000u || sp >= 0x2003FF00u || (sp & 1u)) continue;
        uint32_t svt = *(const volatile uint32_t *)sp;
        if (svt < 0x9A000u || svt >= 0xAE000u) continue;
        if (((uint32_t (*)(uint32_t))(((const uint32_t *)svt)[3]))(sp) & 0xFFu) return sp;
    }
    return dflt;
}

static void make_info(void) {
    volatile wv_t *w = WV;
    uint32_t k = put_s(w->i0, 0, sizeof(w->i0), sl_mode_name(w->mode));
    (void)k;
    w->i1[0] = 0;
    if (!w->frames) return;
    uint32_t r100 = w->rate / 100u;                       /* Frames <= 2^24: alles 32 Bit */
    uint32_t cs = w->frames / r100;                       /* Hundertstel Sekunden */
    if (w->nsl) {                                        /* Slice-Laenge in ms */
        uint32_t ms = (w->frames / w->nsl) * 10u / r100;
        k = put_u(w->i1, 0, sizeof(w->i1), ms, 1);
        k = put_s(w->i1, k, sizeof(w->i1), " ms / ");
    } else k = 0;
    k = put_u(w->i1, k, sizeof(w->i1), cs / 100u, 1);
    k = put_s(w->i1, k, sizeof(w->i1), ".");
    k = put_u(w->i1, k, sizeof(w->i1), cs % 100u, 2);
    put_s(w->i1, k, sizeof(w->i1), " s");
}

/* 045: normale Spur, vier feste Felder wie die Knobs: links Start/End (Knob Sample Start), rechts Attack/Decay (Knob Attack).
 * t0 oben links, t1 oben rechts, i0 unten links, i1 unten rechts; v13 = 10 + aktives Feld (1 TL, 2 TR, 3 BL, 4 BR). */
static uint32_t put_ms(volatile char *b, uint32_t k, uint32_t max, int32_t v) {
    volatile wv_t *w = WV;
    uint32_t tot = (w->rate >= 1000u) ? w->frames / (w->rate / 1000u) : 0u;   /* Gesamtlaenge in ms */
    uint32_t u = v < 0 ? 0u : v > 0x7FFF ? 0x7FFFu : (uint32_t)v;
    k = put_u(b, k, max, tot * (u >> 3) / 4096u, 1);                           /* tot <= 4·10^5, (u>>3) < 4096: kein Ueberlauf */
    return put_s(b, k, max, " ms");
}
static uint32_t put_pc(volatile char *b, uint32_t k, uint32_t max, uint32_t v) {   /* 0…10000 → "20.0%" */
    k = put_u(b, k, max, v / 100u, 1);
    k = put_s(b, k, max, ".");
    k = put_u(b, k, max, v % 100u / 10u, 1);
    return put_s(b, k, max, "%");
}
/* Bezeichnung voranstellen, wenn der Text mit Zahl/Vorzeichen/~ beginnt (Firmware-Werte ohne Namen) */
static void label_txt(volatile char *t, const char *lab) {
    char c = t[0];
    if (!((c >= '0' && c <= '9') || c == '+' || c == '-' || c == '~')) return;
    char tmp[24]; uint32_t k = 0, j = 0;
    while (lab[k] && k < 23u) { tmp[k] = lab[k]; k++; }
    while (t[j] && k < 23u) tmp[k++] = t[j++];
    tmp[k] = 0;
    for (j = 0; j <= k; j++) t[j] = tmp[j];
}
/* 11.12. (Nutzer): alle vier Felder immer mit Wert, immer dieselbe Einheit (Start/End ms, Attack/Decay %), egal welcher Knob
 * gerade beruehrt ist. Vorher: Felder der Seite = Text der Firmware (bei gewaehlter Spur relativ "+0.0%"), die anderen "~",
 * und ohne Spurwahl ms – je nach Knob wechselte die Einheit. Bezug: gehaltener Step, in View sonst die Vorlage (nur sie aendert
 * sich, sv_chg_hook), bei Mehrfach-Edit ausserhalb von View der erste Step der Spur mit "~" (Steps koennen verschieden sein). */
static void fixed4(volatile wv_t *w, int pg_ad, uint32_t fi_) {
    (void)pg_ad;
    const char *ap = (w->rec_have & 0x10u) ? "~" : "";
    uint32_t k;
    k = put_s(w->t0, 0, sizeof(w->t0), "Start "); k = put_s(w->t0, k, sizeof(w->t0), ap); put_ms(w->t0, k, sizeof(w->t0), w->v10);
    k = put_s(w->i0, 0, sizeof(w->i0), "End ");   k = put_s(w->i0, k, sizeof(w->i0), ap); put_ms(w->i0, k, sizeof(w->i0), w->v11);
    k = put_s(w->t1, 0, sizeof(w->t1), "Attack "); k = put_s(w->t1, k, sizeof(w->t1), ap); put_pc(w->t1, k, sizeof(w->t1), env_a(w));
    k = put_s(w->i1, 0, sizeof(w->i1), "Decay ");  k = put_s(w->i1, k, sizeof(w->i1), ap); put_pc(w->i1, k, sizeof(w->i1), env_d(w));
    w->v13 = 10 + (int32_t)(fi_ == 10u ? 1 : fi_ == 13u ? 2 : fi_ == 11u ? 3 : fi_ == 14u ? 4 : 1);
}

/* 045: Sample-/Ordner-Seite einer normalen Spur: t0 = Name (Seitentext), i0 = Ordner (Seitentext), t1 = Laenge, i1 = Position */
static void fixed4_sample(volatile wv_t *w, uint32_t fi_) {
    char nm_[24], fo_[24]; uint32_t k;
    for (k = 0; k < 23u && w->t0[k]; k++) nm_[k] = w->t0[k];
    nm_[k] = 0;
    for (k = 0; k < 23u && w->t1[k]; k++) fo_[k] = w->t1[k];
    fo_[k] = 0;
    copy_txt(w->t0, nm_, sizeof(w->t0));
    copy_txt(w->i0, fo_, sizeof(w->i0));
    uint32_t r100 = w->rate / 100u, cs = r100 ? w->frames / r100 : 0u;
    k = put_u(w->t1, 0, sizeof(w->t1), cs / 100u, 1); k = put_s(w->t1, k, sizeof(w->t1), ".");
    k = put_u(w->t1, k, sizeof(w->t1), cs % 100u, 2); put_s(w->t1, k, sizeof(w->t1), " s");
    uint8_t cls[255];
    wv_sample_classes(cls);
    int32_t cur = step_param(w->rec_step, 9u, -1);
    uint32_t n = 0, pos = 0;
    for (uint32_t i = 0; i < 255u; i++) if (cls[i]) { n++; if ((int32_t)i == cur) pos = n; }
    k = put_s(w->i1, 0, sizeof(w->i1), "Sample ");
    if (pos) { k = put_u(w->i1, k, sizeof(w->i1), pos, 1); k = put_s(w->i1, k, sizeof(w->i1), "/"); put_u(w->i1, k, sizeof(w->i1), n, 1); }
    else put_s(w->i1, k, sizeof(w->i1), "-");
    w->v13 = 10 + (fi_ == 15u ? 3 : 1);
}

/* ---------- 11.12.: Ebene je Knob + Paarseite (pairpage.h) ----------
 * Knob → Parameter wie die Firmware (g_knobActions 0x20001C2C oben / 0x20001C68 unten), −1 = Funktion. */
static const int8_t KN_TOP[15] = { -1, 6, 9, 8, 18, -1, 0, 10, 5, -1, -1, 2, 13, 16, 21 };
static const int8_t KN_BOT[15] = { -1, 12, 15, 7, 19, -1, 1, 11, 4, -1, -1, 3, 14, 17, 20 };
static int knob_of(int32_t idx, uint32_t *lower) {
    if (idx < 0) return -1;                               /* Review 11.12.: −1 (leerer Block) traf sonst Knob 0 */
    for (uint32_t k = 0; k < 15u; k++) {
        if (KN_TOP[k] == idx) { *lower = 0; return (int)k; }
        if (KN_BOT[k] == idx) { *lower = 1; return (int)k; }
    }
    return -1;
}
static volatile pp_t *pp_st(void) {
    volatile pp_t *p = PP;
    if (p->magic != PP_MAGIC) {
        volatile uint32_t *z = (volatile uint32_t *)(void *)p;
        for (uint32_t i = 0; i < sizeof(pp_t) / 4u; i++) z[i] = 0;
        p->last0 = -1; p->last1 = -1; p->magic = PP_MAGIC;
    }
    return p;
}
/* Ebene des Knobs merken: Block sel (0 = i0, 1 = i1) der Seite → Bit "unten" */
/* Knob nur fuer echte Paare (a, b = oben/unten desselben Knobs) auf Audio-Seiten (Review 11.12.: MIDI-Tabellen haben andere Indizes) */
static int pair_knob(uint32_t v, int8_t a, int8_t b, uint32_t *la) {
    if (*(const volatile uint32_t *)(v + 0x10Cu) != 0x1FFF7918u) return -1;
    int k = knob_of(a, la);
    if (k < 0 || (*la ? KN_TOP[k] : KN_BOT[k]) != b) return -1;
    return k;
}
static void foc_note(volatile pp_t *p, uint32_t v, int8_t a, int8_t b, uint32_t sel) {
    uint32_t la; int k = pair_knob(v, a, b, &la);
    if (k < 0) return;
    uint32_t low = sel ? !la : la;                        /* Block 0 ist a; a selbst oben (la 0) oder unten (la 1) */
    if (low) p->mem |= 1u << k; else p->mem &= ~(1u << k);
}
/* Nutzer 11.12.: "auf End umgeschaltet, zu Attack und zurueck → wieder Start". Die Firmware setzt Seite+200 bei jedem neuen Paar
 * auf 0 (0x2FEFE). Hier, vor dem Fuellen der Seite: neues Paar → gemerkte Ebene des Knobs zurueck nach Seite+200. Drehen liest
 * Seite+200 (FUN_0001FF7C → 0x2F474), damit gilt die Ebene auch fuer den Knob, nicht nur fuer die Anzeige. */
static void foc_restore(uint32_t v) {
    volatile pp_t *p = pp_st();
    int8_t a = *(const volatile int8_t *)(v + 0x104u), b = *(const volatile int8_t *)(v + 0x105u);
    int same = a == p->last0 && b == p->last1;            /* Review 11.12.: vertauscht setzt die Firmware auch zurueck → wie neu */
    uint32_t la; int k = pair_knob(v, a, b, &la);
    if (!same && k >= 0) {
        uint32_t low = (p->mem >> k) & 1u;
        *(volatile uint32_t *)(v + 200u) = low ? !la : la;   /* Block des gemerkten Parameters */
    } else if (same) foc_note(p, v, a, b, *(const volatile uint32_t *)(v + 200u) != 0u);   /* Taste hat umgeschaltet und die Seite neu gefuellt */
    p->last0 = a; p->last1 = b;
    p->sel = (uint8_t)(*(const volatile uint32_t *)(v + 200u) != 0u);
    if (!p->on) p->view = v;                              /* 15.12.: Seite fuer wv_guard (Ebene merken), auch ohne Paarseite */
}
static int pp_on(void) { volatile pp_t *p = PP; volatile wv_t *w = WV; return p->magic == PP_MAGIC && p->on && w->on && w->view != 1u && p->view == w->view; }
int wv_pp_on(void) { return pp_on(); }
/* Nutzer 12.12. (Geraet): Randomize/Tempo/Master/Track Length beim ersten Druck alte Seite. Die Firmware fuellt das Popup (unser Hook)
 * und zeigt es erst eine Hauptschleife spaeter (0x2E8D4 → 0x2E834 → 0x307C4: neue Widgets). Dazwischen hat die Seite keine Widgets:
 * wv_poll schaltete ab ("abgebaut") und wv_kb holte sich die Hauptseite zurueck → beim Zeigen uebernahm niemand. Wartet: Popup
 * gefuellt, aber noch nie mit Widgets gesehen (alle gemerkten Widget-Zeiger 0). */
static int pp_pending(uint32_t v) {
    volatile pp_t *p = PP; volatile wv_t *w = WV;
    if (p->magic != PP_MAGIC || !p->on || (p->kind != 1u && p->kind != 2u) || p->view != v || !w->on || w->view != v) return 0;
    for (uint32_t i = 0; i < 6u; i++) if (w->vobj[i]) return 0;
    return 1;
}                    /* pairpage.c: Encoder nur bei sichtbarer Paarseite */
static int own_widget(uint32_t mgr, uint32_t v) {          /* eigenes Widget statt der 6 Widgets der Seite */
    volatile wv_t *w = WV;
    if (ensure_slot(mgr) >= 50u) { w->on = 0; return 0; }
    w->view = v; w->mgr = mgr;
    for (uint32_t i = 0; i < 6u; i++) {
        uint32_t id = *(const volatile uint32_t *)(v + 0xDCu + 4u * i);
        w->vobj[i] = id < 50u ? slot_ptr(mgr, id) : 0u;
    }
    hide_view(mgr, v);
    mgr_call(mgr, 0x24u, w->slot);                       /* vt+0x24 (0x3950): sichtbar */
    w->on = 1;
    w->todo = 1;
    redraw_me(mgr);
    return 1;
}

/* ersetzt bei 0x2FEC8 "bl FUN_0002F36C" (FUN_0002FD54, Step-Parameter-Seite) */
static void wv_view_apply(void *view);
__attribute__((used, section(".text.entry_wvview")))
void wv_view_hook(void *view, void *names, void *vals, void *prog, void *max, void *flags, void *styles) {
    if (WV->magic == WV_MAGIC && RAM_OK((uint32_t)(uintptr_t)view)) foc_restore((uint32_t)(uintptr_t)view);   /* 11.12. */
    ORIG_SHOW2(view, names, vals, prog, max, flags, styles);
    wv_view_apply(view);
}
/* 0.3 (11.12.): Randomize-Seite als Liste (Nutzer 11.12.: "Listen fuer Repeat und Randomize finde ich gut").
 * Ersetzt bei 0x38E24 "bl FUN_0002F36C" in FUN_00038D74 (Randomize-Anzeige): prog = {Amount %, Typindex}, max = {100, hoechster
 * Typ (MIDI 14 / Audio 17, gepatcht)}. Die Firmware fuellt die Seite wie immer (Texte, Knob, Fokus Seite+200); wir verbergen
 * ihre Widgets und zeichnen oben Amount mit Balken, unten den Typ, rechts die Typenliste. */
void nis_refresh(void) __attribute__((weak));
__attribute__((used, section(".text.entry_rzview")))
void rz_view_hook(void *view, void *names, void *vals, void *prog, void *max, void *flags, void *styles) {
    ORIG_SHOW2(view, names, vals, prog, max, flags, styles);
    volatile wv_t *w = WV;
    uint32_t v = (uint32_t)(uintptr_t)view;
    if (w->magic != WV_MAGIC || !pp_draw || !RAM_OK(v)) return;
    uint32_t mgr = *(const volatile uint32_t *)(v + 4u);
    if (!RAM_OK(mgr) || *(const volatile uint32_t *)mgr != 0x0009AA1Cu) return;
    const int32_t *pg = (const int32_t *)prog, *mx = (const int32_t *)max;
    volatile pp_t *p = pp_st();
    int32_t a = pg[0], ty = pg[1], m = mx[1];
    p->kind = 1;
    p->rz_amt = (uint8_t)(a < 0 ? 0 : a > 100 ? 100 : a);
    p->rz_max = (uint8_t)(m < 0 ? 0 : m > 60 ? 60 : m);
    p->rz_type = (uint8_t)(ty < 0 ? 0 : ty > m ? m : ty);
    p->rz_midi = m < 17;                                  /* build.sh: MIDI 14, Audio 17 */
    if (p->rz_midi && nis_refresh) nis_refresh();         /* Nachbarzeilen: "In <Skala>" sonst nur fuer den aktuellen Typ gefuellt */
    p->foc = p->sel = (uint8_t)(*(const volatile uint32_t *)(v + 200u) != 0u);
    p->view = v; p->on = 1;
    if (own_widget(mgr, v)) return;
    p->on = 0; p->kind = 0;
}
/* 0.3 (11.12.): Funktions-Knob-Popup (PerformParams FUN_000204D4: Tempo/Track Swing, Master Volume/Limiter, Track Length/Play Mode,
 * Track Speed/…) im Paarseiten-Stil (Nutzer 11.12.: "Track Length und Play Mode fehlt jede Angleichung"). Ersetzt bei 0x20664
 * "bl FUN_0002F36C". prog/max je Block → Balken in %; welche Grafik, entscheidet pairpage.c an den Namen der Seite. */
__attribute__((used, section(".text.entry_fpview")))
void fp_view_hook(void *view, void *names, void *vals, void *prog, void *max, void *flags, void *styles) {
    ORIG_SHOW2(view, names, vals, prog, max, flags, styles);
    volatile wv_t *w = WV;
    uint32_t v = (uint32_t)(uintptr_t)view;
    if (w->magic != WV_MAGIC || !pp_draw || !RAM_OK(v)) return;
    uint32_t mgr = *(const volatile uint32_t *)(v + 4u);
    if (!RAM_OK(mgr) || *(const volatile uint32_t *)mgr != 0x0009AA1Cu) return;
    const int32_t *pg = (const int32_t *)prog, *mx = (const int32_t *)max;
    volatile pp_t *p = pp_st();
    for (uint32_t b = 0; b < 2u; b++) {
        int32_t m = mx[b], x = pg[b];
        uint8_t pc = 255u;                                /* 255 = kein Balken */
        if (m > 0) { if (x < 0) x = 0; if (x > m) x = m; pc = (uint8_t)((x * 100 + m / 2) / m); }
        if (b) p->rz_type = pc; else p->rz_amt = pc;
    }
    {   /* Rohwerte fuer Listen (Play Mode: Index in 0x9F870) */
        int32_t a0 = pg[0], a1 = pg[1], m1 = mx[1];
        p->i0 = (int8_t)(a0 < -128 ? -128 : a0 > 127 ? 127 : a0);
        p->i1 = (int8_t)(a1 < -128 ? -128 : a1 > 127 ? 127 : a1);
        p->rz_max = (uint8_t)(m1 < 0 ? 0 : m1 > 255 ? 255 : m1);
    }
    p->kind = 2;
    p->foc = p->sel = (uint8_t)(*(const volatile uint32_t *)(v + 200u) != 0u);
    p->view = v; p->on = 1;
    if (own_widget(mgr, v)) return;
    p->on = 0; p->kind = 0;
}
/* 13.11.: Ansicht auf eine (schon formatierte) Step-Seite legen – aus dem Hook und beim Verlassen von View */
static void wv_view_apply(void *view) {
    volatile wv_t *w = WV;
    if (w->magic != WV_MAGIC || SLR->magic != SL_MAGIC) return;
    uint32_t v = (uint32_t)(uintptr_t)view;
    if (!RAM_OK(v)) return;
    uint32_t mgr = *(const volatile uint32_t *)(v + 4u);
    if (!RAM_OK(mgr) || *(const volatile uint32_t *)mgr != 0x0009AA1Cu) return;
    w->seq++;
    /* 030: In View auf einer Slicer-Spur bleibt die Slicer-Seite stehen (wv_kb), sonst blockiert die Step-Ansicht die
     * Slice-Anzeige, nachdem ein Step beruehrt wurde. Die Werte gehen in die Fokuszeile. */
    if (sv_page_track() < 8u) {
        if (PP->magic == PP_MAGIC) PP->on = 0;           /* Review 11.12.: Slicer-Seite, keine Paarseite mehr */
        sv_capture(*(const volatile uint8_t *)(v + 0x104u), *(const volatile uint8_t *)(v + 0x105u),
                   (const volatile char *)(v + 0x74u), (const volatile char *)(v + 0x32u),
                   (const volatile char *)(v + 0x95u), (const volatile char *)(v + 0x53u),
                   *(const volatile uint32_t *)(v + 200u));
        w->rec_ok = 0;
        hide_view(mgr, v);
        redraw_me(mgr);
        return;
    }
    uint8_t i0 = *(const volatile uint8_t *)(v + 0x104u), i1 = *(const volatile uint8_t *)(v + 0x105u);
    int want = 0;
    uint32_t t = w->rec_t;
    int pg_se = i0 == 10u || i0 == 11u || i1 == 10u || i1 == 11u;
    int pg_ad = i0 == 13u || i0 == 14u || i1 == 13u || i1 == 14u;   /* 045: Attack/Decay */
    int pg_sf = i0 == 9u || i0 == 15u || i1 == 9u || i1 == 15u;     /* 045: Sample/Folder (nur normale Spuren) */
    if (!w->rec_ok && (pg_se || pg_ad || pg_sf) && !sv_multi_held() && sv_view_on() && !sv_steps_held_now() && sv_cur_track() < 8u) {
        w->rec_ok = 1; w->rec_t = sv_cur_track(); t = w->rec_t;   /* 11.12.: View ohne Halten → Vorlage (wie wv_note_fmt) */
        w->rec_step = *(const volatile uint32_t *)(0x1FFF450Cu + 0x7Cu); w->rec_have = 0;
    }
    if (!w->rec_ok && (pg_se || pg_ad || pg_sf) && !sv_multi_held()) {
        /* 13.11.: kein Formatter-Hinweis (View verlassen, leere Spur, Spur ohne Steps): gewaehlte Spur, sonst zuletzt benutzte;
         * Bezug = erster Step der Spur (gewaehlt, relativ) bzw. die Vorlage (nichts gewaehlt, so wie die Firmware-Seite) */
        uint32_t mk = *(const volatile uint32_t *)0x1FFF4518u & 0xFFFFu, tf = 8u;
        if (mk & 0xFFu) { tf = 0; while (!((mk >> tf) & 1u)) tf++; }   /* erste gewaehlte Audio-Spur */
        else if (!mk) tf = sv_cur_track();
        if (tf < 8u) {
            w->rec_ok = 1; w->rec_t = tf; t = tf;
            w->rec_step = mk ? track_step(tf) : *(const volatile uint32_t *)(0x1FFF450Cu + 0x7Cu);
            w->rec_have = mk ? 0x10u : 0u;
        }
    }
    if (w->rec_ok && t < 8u && (pg_se || pg_ad || pg_sf) && !sv_multi_held()) {   /* 045: mehrere gehaltene Steps → keine */
        int32_t m = SLR->mode[t];
        if (m >= 0 && m < SL_NMODES && (!pg_sf || SL_PLAIN(m) || sl_slices(m) || sl_is_granular(m))) want = 1;   /* 13.12.: Granular Sample/Folder als Paar */   /* 056: Fixed wie Normal */  /* 045: normale Spuren; 12.11.: Sample/Folder auch auf Slicer-Spuren ohne Anheften */
    }
    w->rec_ok = 0;
    if (!want) {                                          /* 11.12.: alle anderen Paare → Paarseite (pairpage.c, ext) */
        volatile pp_t *p = pp_st();
        uint32_t bs = *(const volatile uint32_t *)(v + 200u);
        if (pp_take && pp_draw && pp_take(v, (int8_t)i0, (int8_t)i1, bs)) {
            p->view = v; p->on = 1;
            if (own_widget(mgr, v)) return;
        }
        p->on = 0;
        if (w->on) off(mgr);
        return;
    }
    pp_st()->on = 0;
    /* Werte: angezeigter Wert (Formatter) vor dem Step */
    uint32_t st = w->rec_step;
    w->mode = SLR->mode[t]; w->track = t;
    w->v10 = (w->rec_have & 1u) ? w->rec_v10 : step_param(st, 10u, 0);
    w->v11 = (w->rec_have & 2u) ? w->rec_v11 : step_param(st, 11u, 0x7FFF);
    w->v13 = (int32_t)gr_cfg(t)->win * 100;              /* 039: Window, Spray je Spur */
    w->v14 = (int32_t)gr_cfg(t)->spray * 100;
    find_sample(st, t);
    if (wv_key(w) != w->c_data || w->frames != w->c_frames) {
        w->c_data = wv_key(w); w->c_frames = w->frames; w->col = 0; w->row = 0; w->upl = 0;
    }
    /* Texte der Seite (nach FUN_0002F36C): Wert Block 0 bei +0x32, Block 1 bei +0x53 */
    uint32_t a0 = pg_ad ? 13u : pg_sf ? 9u : 10u, a1 = pg_ad ? 14u : pg_sf ? 15u : 11u;   /* 045: Texte der Seite */
    uint32_t o10 = i0 == a0 ? 0x32u : i1 == a0 ? 0x53u : 0u, o11 = i0 == a1 ? 0x32u : i1 == a1 ? 0x53u : 0u;
    if (o10) copy_txt(w->t0, (const volatile char *)(v + o10), sizeof(w->t0)); else w->t0[0] = 0;
    if (o11) copy_txt(w->t1, (const volatile char *)(v + o11), sizeof(w->t1)); else w->t1[0] = 0;
    if (!SL_PLAIN(w->mode) && !pg_sf) {                         /* 13.11.: Slicer – Bezeichnung vor nackte Werte ("20.0%" → "Attack 20.0%") */
        label_txt(w->t0, pg_ad ? "Attack " : "Start ");
        label_txt(w->t1, pg_ad ? "Decay " : "Gate ");
    }
    wv_layout(w);
    make_info();
    /* 030: Fokus wie die Firmware (Seite+200 = gewaehlter Block, Block 0 = i0) */
    {
        uint32_t bsel = *(const volatile uint32_t *)(v + 200u);
        uint32_t fi_ = bsel ? i1 : i0;
        w->v13 = (fi_ == 10u || fi_ == 13u) ? 1 : (fi_ == 11u || fi_ == 14u) ? 2 : 0;
        if (pg_sf && (SL_PLAIN(w->mode) || sl_slices(w->mode) || sl_is_granular(w->mode))) fixed4_sample(w, fi_); /* 045: Sample suchen: Name/Ordner links, Laenge/Position rechts (12.11.: auch Slicer) */
        else if (SL_PLAIN(w->mode)) fixed4(w, pg_ad, fi_);     /* 045: normale Spur: vier feste Felder */
        /* Nutzer 12.12.: Sample-Seiten normaler/Fixed-Spuren im Paar-Stil (pairpage.c kind 3); Waveform-Spalten rechnet weiter wv_poll */
        volatile pp_t *p = pp_st();
        /* 12.12.: auch Granular (Paar) und Slicer (volle Breite, kind 4) – keine dritte Darstellung mehr */
        if (pp_draw && pp_take_wave && pp_take_wave(v, (int32_t)(int8_t)i0, (int32_t)(int8_t)i1, bsel, t)) { p->view = v; p->on = 1; }
    }
    own_widget(mgr, v);
}

/* 038: Play-Marker. Position der klingenden Stimme, hoechstens alle 20 ms neu zeichnen (das Display schafft rund 50 Bilder/s). */
#define PLAY_MS 20u
#ifdef HOST_TEST
extern uint32_t host_millis;
#define WV_NOW() host_millis
#else
#define WV_NOW() (*(const volatile uint32_t *)0x20000D7Cu)
#endif
uint32_t sv_knob_age(void) __attribute__((weak));   /* slview.c */
static void play_tick(uint32_t mgr) {
    volatile wv_t *w = WV;
    volatile uint32_t *ps = sv_play_state();
    uint32_t px = 0u;
    if (gp_active && gp_active()) { ps[0] = 0u; return; }   /* 0.3: Granular-Seite zeichnet ihre Wolke selbst (sonst 76 statt 30 Bilder/s, Ruckeln) */
    if (mp_active && mp_active()) { ps[0] = 0u; return; }   /* 0.3: Hauptseite fuehrt ihren Lesekopf selbst (mp_view) */
    if (pp_on()) { ps[0] = 0u; return; }                 /* 11.12.: Paarseite hat keine Waveform */
    uint32_t node = w->track < 8u ? SLR->node[w->track] : 0u;
    if (!w->nsl && w->track < 8u && sl_is_granular(SLR->mode[w->track]) && RAM_OK(node) && *(const volatile uint32_t *)node == 0x0009C59Cu) {
        const volatile uint8_t *st = (const volatile uint8_t *)(node + 0xD8u);
        gr_t *g = gr_state(w->track);
        uint32_t len = *(const volatile uint32_t *)(st + 0x24);
        if (g && st[0x18] && len >= 2u) {                     /* 039: laufend neu, solange die Wolke klingt */
            uint32_t now = WV_NOW();
            if (now - ps[1] < PLAY_MS) return;
            uint32_t sh = 0;
            while ((len >> sh) >= (1u << 22)) sh++;
            uint32_t cx = ((g->cshow >> sh) * WV_W) / (len >> sh);
            wv_layout(w);                                     /* 040: Breite frisch, sonst schrumpft sie am rechten Rand */
            uint32_t gw = (uint32_t)w->hl1 - (uint32_t)w->hl0;
            uint32_t sw = ((g->sshow >> sh) * WV_W) / (len >> sh);
            w->mk = (uint16_t)cx; w->hl0 = (uint16_t)cx; w->hl1 = (uint16_t)(cx + gw > WV_W - 1u ? WV_W - 1u : cx + gw);
            w->br0 = w->hl0; w->br1 = w->hl1;
            if (sw) { w->sp0 = (uint16_t)(cx > sw ? cx - sw : 0u); w->sp1 = (uint16_t)(w->hl1 + sw > WV_W - 1u ? WV_W - 1u : w->hl1 + sw); } else w->sp0 = w->sp1 = 0xFFFFu;
            ps[0] = 1u; ps[1] = now;
            redraw_me(mgr);
            return;
        }
        if (ps[0]) { ps[0] = 0u; ps[1] = WV_NOW(); wv_layout(w); redraw_me(mgr); }
        return;
    }
    if (w->nsl && RAM_OK(node) && *(const volatile uint32_t *)node == 0x0009C59Cu) {
        const volatile uint8_t *st = (const volatile uint8_t *)(node + 0xD8u);
        uint32_t len = *(const volatile uint32_t *)(st + 0x24), pos = *(const volatile uint32_t *)(st + 0x44);
        if (st[0x18] && len >= 2u && pos < len) {
            uint32_t sh = 0;
            while ((len >> sh) >= (1u << 22)) sh++;           /* pos × 304 passt in 32 Bit */
            px = ((pos >> sh) * WV_W) / (len >> sh) + 1u;
        }
    }
    if (px == ps[0]) return;
    uint32_t now = WV_NOW();
    /* 14.12. (Geraet: Slicer in View bei laufendem Sequencer „mega haengend“): 50 Bilder/s Lesekopf frassen die Hauptschleife
     * (Granular ist seit 0.3 auf 30 begrenzt). Jetzt 30/s, waehrend gedreht wird 10/s – Werte haben Vorrang. */
    uint32_t pms = (sv_knob_age && sv_knob_age() < 400u) ? 50u : 33u;   /* 15.12.: beim Drehen 20/s statt 10/s (Nutzer: Lesekopf ruckelt stark) */
    if (px && ps[0] && now - ps[1] < pms) return;
    ps[0] = px; ps[1] = now;
    redraw_me(mgr);
}

/* Hauptschleife (sl_poll): Waveform rechnen/hochladen, Seite beobachten */
void wv_poll(void) {
    volatile wv_t *w = WV;
    if (w->magic != WV_MAGIC) return;
    wv_flush_rq();                                       /* 15.12.: vor play_tick (sonst stets neu gemerkt) */
    if (!w->on) { w->todo = 0; return; }
    play_tick(w->mgr);
    uint32_t mgr = w->mgr, v = w->view;
    if (v == 1u) goto compute;                           /* 026: View-Modus (wv_kb), keine Seite zu beobachten */
    if (!RAM_OK(mgr) || !RAM_OK(v)) { w->on = 0; if (PP->magic == PP_MAGIC) PP->on = 0; return; }
    /* Seite abgebaut (vt[2] 0x2F14C setzt die Widget-Nummern auf −1) oder Plaetze neu vergeben → aus */
    int gone = 0;
    for (uint32_t i = 0; i < 6u; i++) {
        uint32_t id = *(const volatile uint32_t *)(v + 0xDCu + 4u * i);
        if (id >= 50u || slot_ptr(mgr, id) != w->vobj[i]) gone = 1;
    }
    if (gone) {   /* Nutzer 11.12.: Popups (Randomize, Perform) fuellt die Firmware VOR dem Zeigen; beim Zeigen bekommt die Seite neue
                   * Widgets → nicht abschalten, sondern die neuen uebernehmen (sonst alte Seite bis zum zweiten Druck) */
        int ids_ok = 1;
        for (uint32_t i = 0; i < 6u; i++) if (*(const volatile uint32_t *)(v + 0xDCu + 4u * i) >= 50u) ids_ok = 0;
        volatile pp_t *p = PP;
        if (ids_ok && p->magic == PP_MAGIC && p->on && p->view == v && own_widget(mgr, v)) { w->todo = 0; return; }
        if (!ids_ok && pp_pending(v)) { w->todo = 0; return; }   /* Popup noch nicht gezeigt: warten statt abschalten */
    }
    if (gone || ensure_slot(mgr) >= 50u) { off(mgr); w->todo = 0; return; }
    if (view_any_visible(mgr, v)) { hide_view(mgr, v); redraw_me(mgr); }      /* Seite hat sich neu gezeichnet */
    if (PP->magic == PP_MAGIC && (PP->kind == 1u || PP->kind == 2u) && pp_on()) {   /* 11.12.: Randomize/Funktions-Popup – Fokus folgt Seite+200 */
        volatile pp_t *p = PP;
        uint8_t sel = (uint8_t)(*(const volatile uint32_t *)(v + 200u) != 0u);
        if (sel != p->foc) { p->foc = p->sel = sel; redraw_me(mgr); }
        w->todo = 0;
        return;
    }
    {   /* 11.12.: linke Taste (oben/unten) aendert Seite+200 ohne neues Fuellen → Ebene merken, Seite neu (Fokus) */
        volatile pp_t *p = pp_st();
        int8_t a = *(const volatile int8_t *)(v + 0x104u), b = *(const volatile int8_t *)(v + 0x105u);
        uint8_t sel = (uint8_t)(*(const volatile uint32_t *)(v + 200u) != 0u);
        if (a == p->last0 && b == p->last1 && sel != p->sel) {
            p->sel = sel; foc_note(p, v, a, b, sel);
            w->rec_ok = 1;                                /* Bezug (Spur/Step) der letzten Notiz behalten */
            wv_view_apply((void *)(uintptr_t)v);
            w->todo = 0;
            return;
        }
    }
    if (pp_on()) {                                        /* 11.12.: Paarseite – nur der LFO-Punkt bewegt sich */
        if (pp_poll && pp_poll()) redraw_me(mgr);
        if (PP->kind == 4u) { if (w->col >= WV_W && w->upl) { w->todo = 0; return; } goto compute; }   /* 12.12.: Slicer – Bitmap 1:1 */
        if (PP->kind != 3u || w->col >= WV_W) { w->todo = 0; return; }   /* 12.12.: Sample-Paar – Spalten fertig rechnen */
        if (!w->frames || !w->data) { w->todo = 0; return; }
        const int16_t *d = (const int16_t *)(uintptr_t)w->data;
        for (uint32_t n = 0; n < COLS_PER_POLL && w->col < WV_W; n++, w->col++) {
            int8_t a, b;
            wv_column(d, w->frames, w->col, &a, &b);
            w->mn[w->col] = a; w->mx[w->col] = b;
            sv_x_t *xr = sv_xget(1);
            if (xr) xr->rms[w->col] = wv_column_rms(d, w->frames, w->col);   /* wie unten: Cache bleibt fuer andere Seiten gueltig */
        }
        if (w->col >= WV_W || !(w->col & 31u)) redraw_me(mgr);
        w->todo = w->col < WV_W;
        return;
    }
compute:
    if (!w->frames || !w->data) { w->todo = 0; return; }
    if (w->col < WV_W) {
        const int16_t *d = (const int16_t *)(uintptr_t)w->data;
        sv_x_t *xr = sv_xget(1);
        for (uint32_t n = 0; n < COLS_PER_POLL && w->col < WV_W; n++, w->col++) {
            int8_t a, b;
            wv_column(d, w->frames, w->col, &a, &b);
            w->mn[w->col] = a; w->mx[w->col] = b;
            if (xr) xr->rms[w->col] = wv_column_rms(d, w->frames, w->col);   /* 045 */
        }
        w->todo = 1;
        return;
    }
    if (!w->upl) {
        if (*(const volatile uint32_t *)(mgr + 4u) != 1u) return;      /* EVE noch nicht initialisiert */
        uint8_t row[WV_STRIDE];
        sv_x_t *xr_ = sv_xget(0);
        for (uint32_t n = 0; n < ROWS_PER_POLL && w->row < WV_H; n++, w->row++) {
            wv_row(w->mn, w->mx, xr_ ? (const volatile uint8_t *)xr_->rms : 0, w->row, row);
            RAMG_WRITE(row, WV_STRIDE, RAMG_BMP + WV_STRIDE * w->row);
        }
        if (w->row >= WV_H) { w->upl = 1; redraw_me(mgr); }
        w->todo = 1;
        return;
    }
    w->todo = 0;
}

/* 13.12. (Detektiv, emu_blitz): Die Hauptschleife zeichnet zuerst (Hal_update → WidgetMgr_process), dann wv_poll, dann verarbeitet
 * die Firmware Tasten/Knobs. Linke Taste (FUN_0002F2D4), Popup zeigen (0x307C4) u. a. rufen ParamView_redraw → Firmware-Felder wieder
 * sichtbar → ein Bild alte + neue Seite uebereinander, bevor wv_poll sie verbirgt. Darum aus loop_boot VOR Hal_update: nur verbergen bzw.
 * neue Widgets eines gezeigten Popups uebernehmen (billig, kein Rechnen). Alles andere bleibt in wv_poll. */
void wv_guard(void) {
    volatile wv_t *w = WV;
    {   /* 15.12. (Geraet, Nutzer: „Parameter 2 gewaehlt, anderer Knob, zurueck → Parameter 1“): die Ebene wurde nur in wv_poll gemerkt,
         * das in View (w->view == 1) und bei vielen Seitenlagen vorher aussteigt. Hier jede Schleife: gleiches Paar, anderer Block → merken. */
        volatile pp_t *p = PP;
        uint32_t pv = p->view;
        if (w->magic == WV_MAGIC && p->magic == PP_MAGIC && RAM_OK(pv)) {
            int8_t a = *(const volatile int8_t *)(pv + 0x104u), b = *(const volatile int8_t *)(pv + 0x105u);
            uint8_t sel = (uint8_t)(*(const volatile uint32_t *)(pv + 200u) != 0u);
            if (a == p->last0 && b == p->last1) foc_note(p, pv, a, b, sel);
        }
    }
    if (w->magic != WV_MAGIC || !w->on || w->view == 1u) return;
    uint32_t mgr = w->mgr, v = w->view;
    if (!RAM_OK(mgr) || !RAM_OK(v) || *(const volatile uint32_t *)mgr != 0x0009AA1Cu) return;
    int gone = 0, ids_ok = 1;
    for (uint32_t i = 0; i < 6u; i++) {
        uint32_t id = *(const volatile uint32_t *)(v + 0xDCu + 4u * i);
        if (id >= 50u) { ids_ok = 0; gone = 1; } else if (slot_ptr(mgr, id) != w->vobj[i]) gone = 1;
    }
    if (gone) {                                           /* Popup jetzt gezeigt: neue Widgets gleich uebernehmen (sonst wv_poll) */
        volatile pp_t *p = PP;
        if (ids_ok && p->magic == PP_MAGIC && p->on && p->view == v) own_widget(mgr, v);
        return;
    }
    if (view_any_visible(mgr, v)) { hide_view(mgr, v); redraw_me(mgr); }
}

/* 026: View/Tastatur auf einer Slicer-Spur – Waveform dauerhaft in der freien Bildmitte (View belegt nur Kopf- und
 * Fusszeile, Plaetze 10–18). k = gewaehlter Slice (oder −1), gate = Gate des Slices (0x7FFF = ganz), on = 0 → aus.
 * Aufruf jede Hauptschleife aus slview.c; neu gezeichnet wird nur bei Aenderung. */
static int txt_same(const volatile char *a, const char *b) {
    for (uint32_t i = 0; i < 23u; i++) { if (a[i] != b[i]) return 0; if (!b[i]) return 1; }
    return 1;
}
void wv_kb(int on, uint32_t t, int32_t k, int32_t gate, const char *txt0, const char *ileft, const char *txt1, uint32_t foc) {   /* 030: oben rechts, Infozeile links/rechts, Fokus */
    volatile wv_t *w = WV;
    if (w->magic != WV_MAGIC || SLR->magic != SL_MAGIC) return;
    uint32_t mgr = 0x1FFF42CCu;
    if (*(const volatile uint32_t *)mgr != 0x0009AA1Cu) return;
    volatile ds_play_t *dq = dsst();                       /* 052: DS-Seite nur, wenn wv_ds sie gerade anfordert */
    uint8_t dsr = dq ? dq->pg_req : 0u; if (dq) dq->pg_req = 0u;
    if (!on || t >= 8u) {
        if (dq) dq->pg_on = 0u;
        if (w->on && w->view == 1u) {
            off(mgr); hid_restore(mgr); redraw_me(mgr); w->view = 0; if (sv_fw_redraw) sv_fw_redraw();   /* 045 */
            /* 13.11.: steht danach die Step-Seite (Klasse 0xA0888, z. B. Sample Start), gleich unsere Ansicht darauf statt der alten */
            uint32_t scr = sv_fw_screen ? sv_fw_screen() : 0u;
            if (scr && *(const volatile uint32_t *)scr == 0x000A0888u) wv_view_apply((void *)(uintptr_t)scr);
        }
        return;
    }
    if (w->on && w->view != 1u && pp_pending(w->view)) return;   /* 12.12.: Popup wartet aufs Zeigen → nicht zuruecknehmen */
    if (w->on && w->view != 1u) {                         /* 030: Slicer-Seite hat in View Vorrang vor der Step-Ansicht */
        uint32_t pg = w->view;
        off(mgr); show_view(mgr, pg); redraw_me(mgr);     /* 045: Felder der Step-Seite freigeben (sonst nach View leer) */
    }
    uint32_t st = track_step(t);                      /* 028: Sample aus einem Step DIESER Spur (Standard-Step erst nach Step-Beruehrung gueltig) */
    if (mp_step) { uint32_t ms_ = mp_step(t); if (ms_) st = ms_; }   /* 0.3: Hauptseite: Sample des gehaltenen Steps bzw. der Vorlage (Sample-Knob in View) */
    int32_t v10 = k < 0 ? 0 : k * 64 + 32;
    if (k >= 0 && sl_slices(SLR->mode[t]) && sv_steps_held_now()) {   /* 17.11.: gehaltener Step in View: dessen Feinversatz zeigen (wie ausserhalb von View) */
        int32_t pv_ = wv_touched_param(10u);
        if (pv_ != -32768 && sl_slice_index(pv_, sl_slices(SLR->mode[t])) == (uint32_t)k) v10 = pv_;
    }
    else if (k >= 0 && sl_slices(SLR->mode[t])) {        /* 17.11.: ohne Halten: Feinversatz der Vorlage am gewaehlten Slice zeigen */
        int32_t pv_ = wv_touched_param(10u);
        if (pv_ != -32768) v10 = k * 64 + (pv_ & 63);
    }
    uint32_t key = ((uint32_t)sl_fine(v10) * 2246822519u) ^ (((uint32_t)k & 0xFFu) | ((uint32_t)gate << 8)) ^ (t << 28) ^ ((uint32_t)SLR->mode[t] << 24) ^ ((uint32_t)(sv_off(t) & 0xFF) << 16) ^ (sv_grid_gen(t) * 2654435761u) ^ ((uint32_t)env_a(w) * 40503u) ^ ((uint32_t)env_d(w) * 7919u)
        ^ (sl_is_granular(SLR->mode[t]) ? (uint32_t)wv_touched_param(10u) * 31u + (uint32_t)wv_touched_param(11u) * 131u + gr_cfg(t)->win * 977u + gr_cfg(t)->spray * 8191u + gr_cfg(t)->drone * 524287u : 0u);
    int changed = !w->on || w->view != 1u || w->track != t || w->mode != SLR->mode[t] || (uint32_t)w->rec_t != key;
    int32_t si = find_sample(st, t);
    if (dsr) { int32_t ps = ds_pick(t); uint32_t dd, ff; if (sample_at(ps, &dd, &ff)) { si = ps; w->data = dd; w->frames = ff; } }   /* 052 */
    if (wv_key(w) != w->c_data || w->frames != w->c_frames) {
        w->c_data = wv_key(w); w->c_frames = w->frames; w->col = 0; w->row = 0; w->upl = 0; changed = 1;
    }
    if ((uint32_t)w->v13 != foc) changed = 1;
    if (dq && dq->pg_on != dsr) { dq->pg_on = dsr; changed = 1; }   /* 052 */
    if (!txt_same(w->t1, txt0) || !txt_same(w->i0, ileft) || !txt_same(w->i1, txt1)) changed = 1;
    /* View blendet beim Spielen eigene Anzeigen in der Bildmitte ein (Sample-Name, Balken): solange die Waveform steht,
     * alles Sichtbare mit y in 24…210 ausblenden – ausser uns und den Meldungen (Plaetze 7–9, Toast). */
    if (w->on && w->view == 1u) {
        int hid = 0;
        for (uint32_t k2 = 0; k2 < 50u; k2++) {
            if (k2 == w->slot || (k2 >= 7u && k2 <= 9u)) continue;
            uint32_t o = slot_ptr(mgr, k2);
            if (!RAM_OK(o) || !(((const volatile uint32_t *)o)[3] & 1u)) continue;
            int32_t y = ((const volatile int32_t *)o)[8];          /* +0x20 */
            if (y >= 24 && y <= 210) { mgr_call(mgr, 0x28u, k2); hid = 1; hid_note(k2); }
        }
        if (hid) redraw_me(mgr);
    }
    if (!changed) return;
    w->rec_t = key;
    w->mode = SLR->mode[t]; w->track = t;
    w->v10 = v10; w->v11 = gate; w->v13 = 0; w->v14 = 0;
    if (sl_is_granular(SLR->mode[t])) {                  /* 039: Vorlage bzw. gehaltener Step */
        int32_t pv_ = wv_touched_param(10u), sz_ = wv_touched_param(11u);
        w->v10 = pv_ == -32768 ? 0 : pv_; w->v11 = sz_ == -32768 ? 0x7FFF : sz_;
        w->v13 = (int32_t)gr_cfg(t)->win * 100; w->v14 = (int32_t)gr_cfg(t)->spray * 100;
    }
    copy_txt(w->t1, txt0, sizeof(w->t1));
    wv_layout(w);
    {                                                     /* 030: oben Sample-Name + Slice, Infozeile von slview.c */
        uint32_t base = *(const volatile uint32_t *)(APP_SAMPLES + 4u);
        w->t0[0] = 0;
        if (si >= 0) copy_txt(w->t0, (const volatile char *)(base + 0x38u * (uint32_t)si + 0x14u), sizeof(w->t0));   /* 10.12.: voller Puffer (Hauptseite zeigt lange Namen) */
        copy_txt(w->i0, ileft, sizeof(w->i0));
        copy_txt(w->i1, txt1, sizeof(w->i1));
        w->v13 = (int32_t)foc;
    }
    if (ensure_slot(mgr) >= 50u) { w->on = 0; return; }
    w->mgr = mgr; w->view = 1u;
    mgr_call(mgr, 0x24u, w->slot);
    w->on = 1; w->todo = 1;
    redraw_me(mgr);
}

/* 030: Standard-Step = zuletzt beruehrter Step (FUN_0002c644) */
uint32_t sv_held_first(uint32_t t) __attribute__((weak));   /* slview.c */
/* 14.12. (Geraet B14/B2): gehaltener Step direkt statt Stellvertreter *(0x1FFF450C+0x7C) – den laedt die Firmware erst ~700 ms
 * spaeter aus dem Step nach (Slice 1 blitzte, Gate traege). Ohne Halten wie bisher der Stellvertreter (Vorlage). */
static uint32_t touched_step(void) {
    if (sv_held_first) for (uint32_t t = 0; t < 8u; t++) { uint32_t s = sv_held_first(t); if (s) return s; }
    return *(const volatile uint32_t *)(0x1FFF450Cu + 0x7Cu);
}
int32_t wv_touched_slice(uint32_t n) {
    int16_t v = step_param(touched_step(), 10u, 0);
    return n ? (int32_t)sl_slice_index(v, n) : -1;
}
void wv_cur_name(char *d, uint32_t max) {
    volatile wv_t *w = WV; uint32_t i = 0;
    for (; i + 1u < max && w->t0[i]; i++) d[i] = w->t0[i];
    d[i] = 0;
}
int32_t wv_touched_gate(void) { return step_param(touched_step(), 11u, 0x7FFF); }
static int32_t step_param_ext(uint32_t idx) { return step_param(touched_step(), idx, 0); }
int32_t wv_touched_note(void) { int16_t n = step_param(touched_step(), 6u, 60); return n < 1 ? 60 : n; }
int32_t wv_touched_param(uint32_t idx) { return step_param(touched_step(), idx, -32768); }   /* -32768 = im Standard-Step nicht gesetzt */
uint32_t wv_off_ms(uint32_t t, uint32_t n) {
    volatile wv_t *w = WV;
    int32_t o = sv_off(t);
    if (!n || w->rate < 1000u) return 0u;
    uint32_t sl = (w->frames / n) / 1024u * (uint32_t)(1024 + sv_wid(t));  /* Slice in Frames */
    uint32_t fr = sl / 64u * (uint32_t)(o < 0 ? -o : o);
    return fr / (w->rate / 1000u);
}
uint32_t wv_bpm10(uint32_t t, uint32_t n) {
    volatile wv_t *w = WV;
    if (!n || !w->frames) return 0u;
    uint32_t sl = (uint32_t)(((uint64_t)w->frames * (uint32_t)(1024 + sv_wid(t))) >> 10) / n;   /* >> statt Division: keine Bibliothek */
    if (!sl) return 0u;
    uint32_t bpm = 150u * w->rate / sl;                  /* 60 s × 10 / (4 Slices je Schlag) */
    while (bpm >= 1800u) bpm /= 2u;
    while (bpm && bpm < 700u) bpm *= 2u;
    return bpm;
}
int wv_sample_data(uint32_t t, uint32_t *data, uint32_t *frames, uint32_t *rate) {
    int32_t si = sv_sample(t);
    if (si < 0) si = step_param(track_step(t), 9u, -1);
    uint32_t base = *(const volatile uint32_t *)(APP_SAMPLES + 4u);
    if (si < 0 || si >= 255 || !(RAM_OK(base) || MEM_SD(base))) return 0;
    const volatile uint32_t *rec = (const volatile uint32_t *)(base + 0x38u * (uint32_t)si);
    uint32_t b = rec[0], e = rec[1], fr = rec[3];
    if (b == e || !(RAM_OK(b) || MEM_SD(b)) || (b & 3u)) return 0;
    uint32_t d = *(const volatile uint32_t *)b;
    if (d < SDRAM_LO || (d & 1u) || fr < 2u || fr > (SDRAM_HI - d) / 2u) return 0;
    uint32_t r = wv_f2u(rec[4]);
    *data = d; *frames = fr; *rate = (r >= 4000u && r <= 192000u) ? r : 44100u;
    return 1;
}

/* 029: Klassen aller Samples (usbrec.c: Liste+8 → {u32 ordner[256]; u32 anzahl @0x400; char name[20][17] @0x404}) */
int wv_sample_classes(uint8_t *cls) {
    uint32_t base = *(const volatile uint32_t *)(APP_SAMPLES + 4u);
    uint32_t meta = *(const volatile uint32_t *)(APP_SAMPLES + 8u);
    static const char LR_NAME[] = "Live Recordings";
    uint32_t lr = 0xFFFFFFFFu;
    if (RAM_OK(meta) || MEM_SD(meta)) {
        uint32_t cnt = *(const volatile uint32_t *)(meta + 0x400u);
        for (uint32_t i = 0; i < cnt && i < 20u; i++) {
            const volatile char *nm = (const volatile char *)(meta + 0x404u + 17u * i);
            uint32_t k = 0; while (k < 16u && LR_NAME[k] && nm[k] == LR_NAME[k]) k++;
            if (!LR_NAME[k] && !nm[k]) { lr = i; break; }
        }
    } else meta = 0;
    int any = 0;
    for (uint32_t i = 0; i < 255u; i++) {
        cls[i] = 0;
        if (!(RAM_OK(base) || MEM_SD(base))) continue;
        const volatile uint32_t *rec = (const volatile uint32_t *)(base + 0x38u * i);
        if (rec[0] == rec[1] || rec[3] < 2u) continue;
        cls[i] = 1u;
        if (meta && *(const volatile uint32_t *)(meta + 4u * i) == lr) { cls[i] = 2u; any = 1; }
    }
    return any;
}
int32_t wv_first_param(uint32_t t, uint32_t idx) {   /* 13.11.: fuer slicer.c fmt_bulk */
    uint32_t st = track_step(t);
    return st ? step_param(st, idx, -1) : -1;
}
uint32_t wv_first_step(uint32_t t) { return track_step(t); }   /* 11.12.: pairpage.c (Mehrfach-Edit: Bezug) */
int32_t wv_track_sample(uint32_t t) {
    int16_t si = step_param(track_step(t), 9u, -1);
    return si;
}

/* aus fmt_any (slicer.c): welcher Step/Spur/Wert gerade formatiert wird */
void wv_note_fmt(uint32_t idx, int32_t value, int32_t rel, uintptr_t step) {
    volatile wv_t *w = WV;
    if (w->magic != WV_MAGIC) return;
    uint32_t dflt = *(const volatile uint32_t *)(0x1FFF450Cu + 0x7Cu);
    if (sv_view_on() && !sv_steps_held_now()) {           /* 11.12. (Nutzer: "End 85 %, auf Start: +0.0 %"): in View ohne gehaltenen Step
                                                           * aendern die Knobs nur die Vorlage (sv_chg_hook); die Firmware formatiert
                                                           * trotzdem relativ, weil die Spur gewaehlt ist → Bezug = Vorlage, absolut */
        uint32_t t = sv_cur_track();
        if (t >= 8u || !dflt) { w->rec_ok = 0; return; }
        if (!w->rec_ok || w->rec_step != dflt) w->rec_have = 0;
        w->rec_have &= 3u;
        w->rec_ok = 1; w->rec_t = t; w->rec_step = dflt;
        if (!rel && (!step || step == dflt)) {            /* nur echte Vorlagenwerte merken, nie relative */
            if (idx == 10u) { w->rec_v10 = value; w->rec_have |= 1u; }
            else if (idx == 11u) { w->rec_v11 = value; w->rec_have |= 2u; }
        } else w->rec_have = 0;                           /* relativ formatiert: Werte aus dem Speicher der Vorlage lesen */
        return;
    }
    {   /* 13.11.: genau EINE Audio-Spur gewaehlt (Bulk: Werte relativ, oder ohne Step) → diese Spur zeigen, Bezug = ihr erster
         * gesetzter Step (sonst Vorlage); Texte der Seite sind dann relativ ("Slices +2", "+5.0 %"). Vorher: keine Ansicht. */
        uint32_t m = *(const volatile uint32_t *)0x1FFF4518u & 0xFFFFu;
        if ((rel || !step) && (m & 0xFFu)) {               /* 13.11.: auch mehrere Spuren → die erste gewaehlte Audio-Spur */
            uint32_t t1 = 0; while (!((m >> t1) & 1u)) t1++;
            uint32_t st = track_step(t1);
            w->rec_ok = 1; w->rec_t = t1; w->rec_step = st;
            w->rec_have = rel ? 0x10u : 0u;               /* 0x10 = relativ (Bulk); 11.12.: Formatter-Werte sind dann Deltas → aus dem Step lesen */
            return;
        }
    }
    if (rel) { w->rec_ok = 0; return; }                   /* mehrere Spuren/Steps (relativ): keine eindeutige Waveform */
    if (!step) step = dflt;                               /* 045: ohne Step gilt die Vorlage (das Sample, das gerade gesetzt wuerde) */
    uint32_t t = step ? sl_step_track(step) : 8u;
    if (t >= 8u && step && step == dflt) t = sv_cur_track();   /* 045: Vorlage: zuletzt gewaehlte Spur */
    if (!step || t >= 8u) { w->rec_ok = 0; return; }
    if (!w->rec_ok || w->rec_step != (uint32_t)step) { w->rec_have = 0; }
    w->rec_have &= (uint8_t)~0x10u;
    w->rec_ok = 1; w->rec_t = t; w->rec_step = (uint32_t)step;
    if (idx == 10u) { w->rec_v10 = value; w->rec_have |= 1u; }
    else if (idx == 11u) { w->rec_v11 = value; w->rec_have |= 2u; }
}
#endif

void wv_reset(void) {
    volatile wv_t *w = WV;
    volatile uint32_t *z = (volatile uint32_t *)(void *)w;
    for (uint32_t i = 0; i < sizeof(wv_t) / 4u; i++) z[i] = 0;
    w->slot = 0xFFFFFFFFu;
    w->magic = WV_MAGIC;
#ifndef HOST_TEST
    HID->magic = 0;                                       /* 045 */
#endif
}

/* 052 (Nutzer 24.11.): Die Seite folgt dem zuletzt GEHALTENEN DS-Step und bleibt nach dem Loslassen dort (kein Zurückspringen,
 * kein kurzes Aufblitzen des vorigen Samples). Spurwechsel → wieder das Sample der Spur. */
#ifndef HOST_TEST   /* 10.12.: Geraeteadressen (APP_SAMPLES, SDRAM, DS) – Host-Test sl_test baute seit 052 nicht */
static int sample_at(int32_t si, uint32_t *data, uint32_t *frames) {
    uint32_t base = *(const volatile uint32_t *)(APP_SAMPLES + 4u);
    if (si < 0 || si >= 255 || !(RAM_OK(base) || MEM_SD(base))) return 0;
    const volatile uint32_t *rec = (const volatile uint32_t *)(base + 0x38u * (uint32_t)si);
    uint32_t b = rec[0], e = rec[1], fr = rec[3];
    if (b == e || !(RAM_OK(b) || MEM_SD(b)) || (b & 3u)) return 0;
    uint32_t d = *(const volatile uint32_t *)b;
    if (d < SDRAM_LO || (d & 1u) || fr < 2u || fr > (SDRAM_HI - d) / 2u) return 0;
    *data = d; *frames = fr;
    return 1;
}
static int is_ds(int32_t si) { uint32_t d, f; return sample_at(si, &d, &f) && ds_sig_model((const int16_t *)(uintptr_t)d, f) >= 0; }
static int32_t ds_pick(uint32_t t) {
    volatile ds_play_t *q = dsst();
    int32_t tr = step_param(track_step(t), 9u, -1);
    if (tr < 0) tr = sv_sample(t);
    if (!q) return tr;
    if (q->pg_t != t) { q->pg_t = (uint8_t)t; q->pg_si = -1; }
    if (sv_steps_held_now()) {
        int32_t h = step_param(touched_step(), 9u, -1);
        if (h >= 0 && is_ds(h)) q->pg_si = (int16_t)h;
    }
    return (q->pg_si >= 0 && is_ds(q->pg_si)) ? q->pg_si : tr;
}
int wv_ds_sample(uint32_t t, uint32_t *data, uint32_t *frames) { return sample_at(ds_pick(t), data, frames); }
/* 16.12.: dssave.c hat den Klang an d neu gerendert → Waveform neu rechnen (Stichproben in wv_key treffen nicht jede Aenderung) */
void wv_ds_body(uint32_t d) {
    volatile wv_t *w = WV;
    if (w->magic != WV_MAGIC || w->data != d) return;
    w->c_data = 0;
    if (w->on && w->frames && !wv_ds_on()) { w->c_data = wv_key(w); w->col = 0; w->row = 0; w->upl = 0; redraw_me(w->mgr); }
}
/* 15.12.: nach Save new/Update (dssave.c): Seite auf Sample si, Daten und Name neu holen (der Import kann Samples verschieben) */
void wv_ds_refresh(int32_t si) {
    volatile wv_t *w = WV; volatile ds_play_t *q = dsst();
    if (!wv_ds_on() || q->pg_t >= 8u) return;
    if (si >= 0) q->pg_si = (int16_t)si;
    w->c_data = 0;
    wv_ds(q->pg_t);
}
#else
int wv_ds_sample(uint32_t t, uint32_t *data, uint32_t *frames) { (void)t; (void)data; (void)frames; return 0; }
#endif
