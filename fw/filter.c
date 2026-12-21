/* 0.3 (11.12.2026) – Filtertypen je Spur (Nutzer 11.12.: "Filtertyp je Spur macht absolut Sinn", Encoder auf der Filter-Paarseite).
 *
 * Firmware: jede Audiospur hat ein Filterobjekt bei Spurknoten+0x140 (TrackNode_updateParams 0x16994). Cutoff < 0 = Modus 1
 * (Tiefpass), > 0 = Modus 2 (Hochpass), 0 = aus. Gerechnet wird in FUN_00017514 (Chamberlin-SVF wie Teensy filter_variable,
 * 2× ueberabgetastet, Festkomma): +0x18 f = sin(pi·fc/(2·fs))·2^31, +0x1C Daempfung = 2^30/Q (Q 0.7…5.0 aus Resonance),
 * +0x20/+0x24 Werte des letzten Blocks (Rampe), +0x3C Modus, +0x3D Modus des letzten Blocks (≠ → Ueberblendung).
 * Aufruf pro Block aus dem Audio-Update FUN_000177E4: 0x17918 "bl 0x17514" (filt, ein, aus, 128, Kanal) → flt_proc.
 *
 * Typ 0 "Classic 12dB" = Original (unveraendert). Eigene Typen rechnen in Gleitkomma aus denselben Werten f, Q, Modus:
 *   1 "Steep 24dB"   – zwei TPT-SVF hintereinander (Butterworth 4. Ordnung, Resonanz in der zweiten Stufe): LP24 / HP24
 *   2 "Ladder"       – 4 TPT-Einpoler mit Rueckkopplung (Zero-Delay-Feedback), weiche Saettigung am Eingang; HP aus der
 *                      Moden-Mischung x − 4y1 + 6y2 − 4y3 + y4
 *   3 "Band / Notch" – SVF: links Bandpass (Spitze 0 dB), rechts Kerbfilter
 *   4 "MS-20"        – Sallen-Key wie Korg 35 (Pirkle, TPT-Einpoler, Rueckkopplung K bis 2 = Selbstoszillation, gesaettigt): LP / HP
 *   5 "Vowel"        – drei Formant-Bandpaesse (SVF) parallel; Cutoff blendet A-E-I-O-U, rechts dieselben Vokale hoeher
 *                      (Formanten nach Peterson/Barney), Resonanz = Schaerfe der Formanten
 * Grundlagen: V. Zavalishin, "The Art of VA Filter Design" (TPT-SVF, ZDF-Ladder, Moden-Mischung); SVF-Form wie stmlib
 * (Mutable Instruments, MIT, siehe NOTICE.md) – dieselben Formeln wie im DS (050_drumsynth/ds.c).
 *
 * Speicher: ft_t im Heap (klein, nur aus der Hauptschleife angelegt: Encoder oder engines.cfg), Zeiger in fx_t.ft (fixed.c).
 * Audio liest nur. Ablage engines.cfg: "F=t:typ,…" (nur Spuren ≠ 0). */
#include <stdint.h>
#pragma GCC diagnostic ignored "-Wmaybe-uninitialized"   /* co_t: coef() setzt je Typ, was tick() liest */

#define SL_NODE(t)  (*(volatile uint32_t *)(0x1FFF9800u + 0xACu + 4u * (t)))   /* sl_t.node[8] (sl_begin) */
#define ORIG_SVF    ((void (*)(void *, const int16_t *, int16_t *, int, int))0x00017515u)
#define FT_MAGIC    0xF17E0003u
#define FT_N        6u

typedef struct { float a1, a2, b1, b2, l1, l2, l3, l4; } fst_t;
typedef struct {
    uint32_t magic;
    uint8_t  type[8];          /* gewaehlter Typ je Spur */
    uint8_t  last[8];          /* Typ beim letzten Block (Wechsel → Zustand loeschen) */
    fst_t    st[8];
    uint32_t blocks;           /* Zaehler (PEEK) */
} ft_t;

volatile uint32_t *fx_ft_slot(int make);   /* fixed.c: Zeigerplatz in fx_t */
#ifdef HOST_TEST
void *host_heap_alloc(uint32_t n);
#define HEAP_ALLOC(n) host_heap_alloc(n)
#else
#define HEAP_ALLOC(n) (((void *(*)(uint32_t))0x000030C1u)(n))
#endif
#define RAM_OK(p)   ((p) >= 0x1FFF0000u && (p) < 0x2003FF00u && ((p) & 3u) == 0u)

static const char *const FT_NAME[FT_N] = { "Classic 12dB", "Steep 24dB", "Ladder", "Band / Notch", "MS-20", "Vowel" };
const char *flt_name(uint32_t k) { return k < FT_N ? FT_NAME[k] : ""; }
uint32_t flt_count(void) { return FT_N; }

static volatile ft_t *ft(int make) {
    volatile uint32_t *slot = fx_ft_slot(make);
    if (!slot) return 0;
    uint32_t p = *slot;
    if (p && RAM_OK(p) && ((volatile ft_t *)p)->magic == FT_MAGIC) return (volatile ft_t *)p;
    if (!make) return 0;
    volatile ft_t *f = (volatile ft_t *)HEAP_ALLOC(sizeof(ft_t));
    if (!f) return 0;
    for (uint32_t i = 0; i < sizeof(ft_t) / 4u; i++) ((volatile uint32_t *)f)[i] = 0;
    f->magic = FT_MAGIC;
    *slot = (uint32_t)(uintptr_t)f;
    return f;
}
uint32_t flt_type(uint32_t t) { volatile ft_t *f = ft(0); return f && t < 8u && f->type[t] < FT_N ? f->type[t] : 0u; }
void flt_set(uint32_t t, uint32_t k) {
    if (t >= 8u || k >= FT_N) return;
    volatile ft_t *f = ft(k != 0u);
    if (f) f->type[t] = (uint8_t)k;
}
void flt_cfg_reset(void) { volatile ft_t *f = ft(0); if (f) for (uint32_t t = 0; t < 8u; t++) f->type[t] = 0; }
/* "F=3:2,5:1" → 1 = Zeile gehoert hierher */
int flt_cfg_line(const char *b, uint32_t len) {
    if (len < 2u || b[0] != 'F' || b[1] != '=') return 0;
    for (uint32_t q = 2u; q + 2u < len + 1u;) {
        if (b[q] < '1' || b[q] > '8' || q + 2u >= len || b[q + 1u] != ':' || b[q + 2u] < '0' || b[q + 2u] > '9') return 1;
        flt_set((uint32_t)(b[q] - '1'), (uint32_t)(b[q + 2u] - '0'));
        q += 3u;
        if (q < len && b[q] != ',') return 1;
        q++;
    }
    return 1;
}
uint32_t flt_cfg_write(char *b, uint32_t n, uint32_t max) {
    volatile ft_t *f = ft(0);
    if (!f) return n;
    uint32_t any = 0;
    for (uint32_t t = 0; t < 8u; t++) {
        uint32_t k = f->type[t];
        if (!k || k >= FT_N || n + 6u >= max) continue;
        if (!any) { b[n++] = 'F'; b[n++] = '='; any = 1; } else b[n++] = ',';
        b[n++] = (char)('1' + t); b[n++] = ':'; b[n++] = (char)('0' + k);
    }
    if (any && n < max) b[n++] = '\n';
    return n;
}

/* ------------------------------------------------------------------ DSP */
/* g = tan(pi·fc/fs) aus dem Firmware-Wert s = sin(pi·fc/(2fs)): tan(2a) = 2s·sqrt(1−s²)/(1−2s²); oben bei 0.45·fs begrenzt */
static float g_of(int32_t f) {
    float s = (float)f * (1.0f / 2147483648.0f);
    if (s < 0.0f) s = 0.0f;
    float c2 = 1.0f - 2.0f * s * s;
    if (c2 < 0.16f) return 6.0f;
    float g = 2.0f * s * __builtin_sqrtf(1.0f - s * s) / c2;
    return g > 6.0f ? 6.0f : g;
}
/* Resonanz 0…1 aus der Daempfung (Q = 2^30/d, Firmware 0.7…5.0) */
static float res_of(int32_t d) {
    if (d <= 0) return 1.0f;
    float q = 1073741824.0f / (float)d, r = (q - 0.7f) * (1.0f / 4.3f);
    return r < 0.0f ? 0.0f : r > 1.0f ? 1.0f : r;
}
static inline float sat(float x) {          /* weich, Steigung 1 bei 0, Grenze ±1 bei |x| = 1.5 */
    if (x > 1.5f) return 1.0f;
    if (x < -1.5f) return -1.0f;
    return x - (4.0f / 27.0f) * x * x * x;
}
typedef struct { float g, h1, r1, h2, r2, G, k, comp, G1m, G2, G3, G4, inv; float vg[3], vr[3], vh[3], vr2[3]; } co_t;
static inline float tan_fast(float f) { float f2 = f * f; return f * (3.14159265f + f2 * (10.10805f + f2 * 55.78739f)); }   /* stmlib */
static inline float log2_fast(float x) {   /* grob: Exponent + linearer Rest (reicht fuer die Lage auf dem Regler) */
    union { float f; uint32_t u; } v = { x };
    return (float)(int32_t)((v.u >> 23) & 255u) - 127.0f + (float)(v.u & 0x7FFFFFu) * (1.0f / 8388608.0f);
}
static const float VOW[5][3] = { { 800, 1150, 2900 }, { 400, 1700, 2600 }, { 270, 2140, 2950 }, { 450, 800, 2830 }, { 325, 700, 2530 } };
static const float VGAIN[3] = { 1.0f, 0.5f, 0.25f };
static inline __attribute__((always_inline)) void coef(uint32_t type, float g, float res, co_t *c, uint32_t hi) {
    c->g = g;
    if (type == 5u) {                          /* Vokal aus der Reglerlage: log2 g ≈ −7 (tief) … +1 (hoch) → A … U */
        float pos = (log2_fast(g) + 7.0f) * 0.125f * 4.0f;
        if (pos < 0.0f) pos = 0.0f;
        if (pos > 3.999f) pos = 3.999f;
        uint32_t k = (uint32_t)pos; float fr = pos - (float)k, sh = hi ? 1.25f : 1.0f;
        float r = 1.0f / (4.0f + 12.0f * res);
        for (uint32_t i = 0; i < 3u; i++) {
            float F = (VOW[k][i] + (VOW[k + 1u][i] - VOW[k][i]) * fr) * sh * (1.0f / 44100.0f);
            float gg = tan_fast(F > 0.3f ? 0.3f : F);
            c->vg[i] = gg; c->vr[i] = r + gg; c->vh[i] = 1.0f / (1.0f + r * gg + gg * gg); c->vr2[i] = r * VGAIN[i] * 1.6f;
        }
        c->r2 = r;
        return;
    }
    if (type == 4u) {                          /* Korg 35: K 0.01 … 1.98 */
        float G = g / (1.0f + g), K = 0.01f + 1.97f * res, b = 1.0f / (1.0f + g);
        c->G = G; c->k = K; c->inv = 1.0f / (1.0f - K * G + K * G * G);
        c->h1 = (K - K * G) * b;               /* LPF2.beta (LP) */
        c->h2 = -b;                            /* HPF1.beta (LP) */
        c->r1 = -G * b;                        /* HPF2.beta (HP) */
        c->r2 = b;                             /* LPF1.beta (HP) */
        c->comp = 1.0f / K;
        return;
    }
    if (type == 1u) {                          /* Butterworth: Q 0.541 / 1.307, Resonanz erhoeht nur Stufe 2 (bis Q 10) */
        float r1 = 1.848f, r2 = 0.765f - 0.665f * res;
        c->r1 = r1 + g; c->h1 = 1.0f / (1.0f + r1 * g + g * g);
        c->r2 = r2 + g; c->h2 = 1.0f / (1.0f + r2 * g + g * g);
    } else if (type == 2u) {
        c->G = g / (1.0f + g);
        c->k = 3.9f * res;
        c->comp = 1.0f + 0.5f * c->k;          /* Bassverlust der Rueckkopplung ausgleichen */
        c->G1m = 1.0f - c->G; c->G2 = c->G * c->G; c->G3 = c->G2 * c->G; c->G4 = c->G2 * c->G2;
        c->inv = 1.0f / (1.0f + c->k * c->G4);  /* je Block-Achtel statt je Wert */
    } else {                                   /* Band/Notch: Q 0.7 … 6.7 */
        float r = 1.4f - 1.25f * res;
        c->r2 = r; c->r1 = r + g; c->h1 = 1.0f / (1.0f + r * g + g * g);
    }
}
/* ein Abtastwert, x in ±1; liefert Tiefpass-Seite (*a) und Hochpass-Seite (*b) */
static inline void tick(uint32_t type, fst_t *s, const co_t *c, float x, float *a, float *b) {
    if (type == 1u) {
        float h = (x - c->r1 * s->a1 - s->a2) * c->h1, bp = c->g * h + s->a1; s->a1 = c->g * h + bp;
        float l = c->g * bp + s->a2; s->a2 = c->g * bp + l;
        /* Stufe 2 je Seite: Tiefpass-Zweig (b1/b2) bekommt den Tiefpass, Hochpass-Zweig (l1/l2) den Hochpass der Stufe 1 */
        float in2 = l, hpa = h;
        float h2 = (in2 - c->r2 * s->b1 - s->b2) * c->h2, bp2 = c->g * h2 + s->b1; s->b1 = c->g * h2 + bp2;
        float l2 = c->g * bp2 + s->b2; s->b2 = c->g * bp2 + l2;
        float H = (hpa - c->r2 * s->l1 - s->l2) * c->h2, B = c->g * H + s->l1; s->l1 = c->g * H + B;
        float L = c->g * B + s->l2; s->l2 = c->g * B + L;
        *a = l2; *b = H;
    } else if (type == 2u) {
        float G = c->G;
        float y4p = (c->G4 * x + c->G1m * (c->G3 * s->l1 + c->G2 * s->l2 + G * s->l3 + s->l4)) * c->inv;
        float u = sat(x - c->k * y4p);
        float v, y1, y2, y3, y4;
        v = (u - s->l1) * G;  y1 = v + s->l1;  s->l1 = y1 + v;
        v = (y1 - s->l2) * G; y2 = v + s->l2; s->l2 = y2 + v;
        v = (y2 - s->l3) * G; y3 = v + s->l3; s->l3 = y3 + v;
        v = (y3 - s->l4) * G; y4 = v + s->l4; s->l4 = y4 + v;
        *a = y4 * c->comp;
        *b = (u - 4.0f * y1 + 6.0f * y2 - 4.0f * y3 + y4) * c->comp;
    } else if (type == 4u) {                   /* Korg 35 (Pirkle): LP und HP getrennt, je drei TPT-Einpoler */
        float G = c->G, v, lp;
        /* LP: y1 = LPF1(x); u = a0·(y1 + S35); y = K·LPF2(sat u); HPF1(y) */
        v = (x - s->a1) * G; float y1 = v + s->a1; s->a1 = y1 + v;
        float u = sat((y1 + c->h1 * s->a2 + c->h2 * s->b1) * c->inv);
        v = (u - s->a2) * G; lp = v + s->a2; s->a2 = lp + v;
        float y = c->k * lp;
        v = (y - s->b1) * G; lp = v + s->b1; s->b1 = lp + v;
        *a = y * c->comp;
        /* HP: y1 = HPF1(x); u = a0·y1 + S35; y = sat(K·u); LPF1(HPF2(y)) */
        v = (x - s->b2) * G; lp = v + s->b2; s->b2 = lp + v; float h1 = x - lp;
        float yh = sat(c->k * (c->inv * h1 + c->r1 * s->l1 + c->r2 * s->l2));
        v = (yh - s->l1) * G; lp = v + s->l1; s->l1 = lp + v; float h2 = yh - lp;
        v = (h2 - s->l2) * G; lp = v + s->l2; s->l2 = lp + v;
        *b = yh * c->comp;
    } else if (type == 5u) {
        float y = 0.0f, *st = &s->a1;
        for (uint32_t i = 0; i < 3u; i++) {
            float h = (x - c->vr[i] * st[2u * i] - st[2u * i + 1u]) * c->vh[i], bp = c->vg[i] * h + st[2u * i];
            st[2u * i] = c->vg[i] * h + bp;
            float l = c->vg[i] * bp + st[2u * i + 1u]; st[2u * i + 1u] = c->vg[i] * bp + l;
            y += c->vr2[i] * bp;
        }
        *a = y; *b = y;
    } else {
        float h = (x - c->r1 * s->a1 - s->a2) * c->h1, bp = c->g * h + s->a1; s->a1 = c->g * h + bp;
        float l = c->g * bp + s->a2; s->a2 = c->g * bp + l;
        float bn = c->r2 * bp;
        *a = bn; *b = x - bn;
    }
}
static inline int16_t s16(float y) {
    float v = y * 32768.0f;
    if (v > 32767.0f) return 32767;
    if (v < -32768.0f) return -32768;
    return (int16_t)(int32_t)v;
}

static inline __attribute__((always_inline)) void run(uint32_t type, fst_t *s, const int16_t *in, int16_t *out, int n, uint32_t mode,
                                                      uint32_t pm, float g0, float g1, float r0, float r1) {
    float inv = 1.0f / (float)n, xf = pm != mode ? inv : 0.0f, wx = 0.0f;
    co_t c;                                             /* coef() laeuft bei i = 0 immer zuerst (kein Initialisierer: der waere ein memset) */
    for (int i = 0; i < n; i++) {
        if ((i & 15) == 0) {                            /* Rampe wie die Firmware, Koeffizienten alle 16 Werte */
            float a = (float)(i + 8) * inv;
            coef(type, g0 + (g1 - g0) * a, r0 + (r1 - r0) * a, &c, mode == 2u);
        }
        float x = (float)in[i] * (1.0f / 32768.0f), lo, hi;
        tick(type, s, &c, x, &lo, &hi);
        float yn = mode == 1u ? lo : mode == 2u ? hi : x;
        if (xf != 0.0f) {                               /* Moduswechsel (LP ↔ HP ↔ aus): ueber den Block ueberblenden */
            float yo = pm == 1u ? lo : pm == 2u ? hi : x;
            wx += xf;
            yn = yo + (yn - yo) * wx;
        }
        out[i] = s16(yn);
    }
}

/* ersetzt bei 0x17918 "bl 0x17514" (FUN_000177E4, Filter-Update je Block) */
__attribute__((used, section(".text.entry_flt")))
void flt_proc(void *filt, const int16_t *in, int16_t *out, int n, int ch) {
    volatile ft_t *f = ft(0);
    uint32_t fp = (uint32_t)(uintptr_t)filt, t = 8u;
    if (f) for (uint32_t k = 0; k < 8u; k++) if (SL_NODE(k) && SL_NODE(k) + 0x140u == fp) { t = k; break; }
    uint32_t type = t < 8u ? f->type[t] : 0u;
    volatile uint8_t *fb = (volatile uint8_t *)filt;
    uint32_t mode = fb[0x3C], pm = fb[0x3D];
    if (type == 0u || type >= FT_N || mode > 2u || pm > 2u || n <= 0 || n > 256) {
        if (t < 8u && f->last[t] != 0u) {               /* zurueck auf Classic: Festkomma-Zustand loeschen (kein Knacks aus alten Werten) */
            volatile uint32_t *z = (volatile uint32_t *)(fp + 0x28u + 16u * (uint32_t)ch);
            z[0] = 0; z[2] = 0; z[3] = 0;
            f->last[t] = 0;
        }
        ORIG_SVF(filt, in, out, n, ch);
        return;
    }
    volatile fst_t *sv = &f->st[t];
    if (f->last[t] != type) { volatile uint32_t *z = (volatile uint32_t *)sv; for (uint32_t i = 0; i < 8u; i++) z[i] = 0; f->last[t] = (uint8_t)type; }
    fst_t st_ = { sv->a1, sv->a2, sv->b1, sv->b2, sv->l1, sv->l2, sv->l3, sv->l4 }, *s = &st_;   /* lokal rechnen, am Ende zurueck */
    f->blocks++;
    const volatile int32_t *w = (const volatile int32_t *)filt;
    float g0 = g_of(w[0x20 / 4]), g1 = g_of(w[0x18 / 4]);
    float r0 = res_of(w[0x24 / 4]), r1 = res_of(w[0x1C / 4]);
    switch (type) {                                     /* je Typ eine eigene Schleife (Typ konstant → kein Vergleich je Wert) */
    case 1u: run(1u, s, in, out, n, mode, pm, g0, g1, r0, r1); break;
    case 2u: run(2u, s, in, out, n, mode, pm, g0, g1, r0, r1); break;
    case 4u: run(4u, s, in, out, n, mode, pm, g0, g1, r0, r1); break;
    case 5u: run(5u, s, in, out, n, mode, pm, g0, g1, r0, r1); break;
    default: run(3u, s, in, out, n, mode, pm, g0, g1, r0, r1); break;
    }
    sv->a1 = s->a1; sv->a2 = s->a2; sv->b1 = s->b1; sv->b2 = s->b2; sv->l1 = s->l1; sv->l2 = s->l2; sv->l3 = s->l3; sv->l4 = s->l4;
}
