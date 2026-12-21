/* 056 – Engine „Fixed“: ein Sample pro Spur (Nutzerwunsch 25.11.2026, Entscheidungen 06./08.12.).
 *
 * Verhalten:
 *   - Wiedergabe: Parameter 9 (Sample) jedes Steps einer Fixed-Spur liefert das Spur-Sample (slicer.c sl_param_hook → fx_sample).
 *   - Neue Steps bekommen das Spur-Sample (die Firmware setzt das der Vorlage; fx_poll schreibt es um).
 *   - Sample an einem Step aendern (Step halten + Sample-Knob) → alle Steps der Spur bekommen dieses Sample.
 *     Aendern mehrere Steps gleichzeitig auf VERSCHIEDENE Samples (Randomize, Paste, Mutate), gewinnt das Spur-Sample.
 *   - Umschalten im Menue Engines: Spur leer oder ueberall dasselbe Sample → Eintrag „Fixed“. Gemischte Samples → je Sample
 *     ein Eintrag „Fixed Kick01 (12)“ (haeufigste zuerst, hoechstens FX_MAXC); das gewaehlte kommt auf alle Steps.
 *     Zurueck ohne Auswahl = Cancel (Menue der Firmware).
 *   - Gespeichert: Sample-Nummer weiter in jedem Step (Original-Firmware spielt dasselbe), Spur-Sample in sv_t.sample
 *     (engines.cfg), Modus SL_FIXED in engines.cfg.
 *
 * Zustand im Heap; Zeiger in lfo_t.r7 (0x1FFFB6FC, frei seit dem Ausbau des SysTick-Waechters, lfo_reset nullt ihn beim Start).
 * Step-Zugriff ueber die vtable der Audio-Steps (0xAA338): [3] an?, [4] setParam(step, idx, wert), [6] getParam(step, idx, &wert). */
#include <stdint.h>
#include "slicer.h"
#include "grpage.h"

#define FX_MAGIC   0x46495844u                          /* "FIXD" */
#define FX_MAXC    8u                                   /* Eintraege „Fixed …“ je Spur */
#define FX_NAMEL   26u
#define P_SAMPLE   9u

typedef struct {
    uint32_t magic;
    uint32_t base[8];                                   /* Spurobjekt, zu dem der Schnappschuss gehoert (Pattern-Wechsel) */
    uint16_t snap[8][64];                               /* Bit 15 = an, Bit 0…14 = Sample (0x7FFF = nicht gesetzt) */
    int16_t  choice[8][FX_MAXC];                        /* Sample je Menue-Eintrag „Fixed …“ */
    uint8_t  nchoice[8];
    uint8_t  nbase[8];                                  /* Eintraege vor „Fixed“; 0 = Liste nie gebaut */
    int8_t   applied[8];                                /* zuletzt uebernommener Menuewert (−1 = keiner) */
    const char *names[8][3u + FX_MAXC];                 /* Liste fuer EnumMenuItem je Spur */
    char     text[8][FX_MAXC][FX_NAMEL];
    uint32_t n_new, n_swap, n_revert;                   /* Zaehler (PEEK) */
    int16_t  tv[8][22];                                 /* 0.3: Spurwerte der Granular-Spuren (Index wie Step-Parameter) */
    uint32_t tvm[8];                                    /* Bit i = tv[t][i] gesetzt */
    gp_t     gp;                                        /* 0.3: Granular-Seite (grpage.c) */
    uint32_t ft;                                        /* 0.3 (11.12.): Filtertypen je Spur (filter.c, eigener kleiner Heap-Block) */
} fx_t;

#ifdef HOST_TEST
extern uint32_t host_fx_ptr;
extern void *host_heap_alloc(uint32_t n);
#define FX_PTR      host_fx_ptr
extern uint8_t host_sl_ram[];
#define SL          ((volatile sl_t *)(void *)host_sl_ram)
#define HEAP_ALLOC(n) host_heap_alloc(n)
#else
#define FX_PTR      (*(volatile uint32_t *)0x1FFFB6FCu)  /* lfo_t.r7 */
#define SL          ((volatile sl_t *)0x1FFF9800u)
#define HEAP_ALLOC(n) (((void *(*)(uint32_t))0x000030C1u)(n))
#endif
#define RAM_OK(p)   ((p) >= 0x1FFF0000u && (p) < 0x2003FF00u)
#ifdef HOST_TEST
#define FX_OK(p)    RAM_OK(p)
#define FX_ALLOC(n) HEAP_ALLOC(n)
#else                                                   /* 20.12.: 4,4 KB Oberflaechen-Daten ins SDRAM, der Heap war danach fast leer */
#include "projsafe.h"
#define FX_OK(p)    (RAM_OK(p) || ((p) >= 0x70000000u && (p) < 0x72000000u))
static void *fx_mem(uint32_t n) { void *p = ext_ram(XR_FX, n); return p ? p : HEAP_ALLOC(n); }
#define FX_ALLOC(n) fx_mem(n)
_Static_assert(sizeof(fx_t) <= XR_SV - XR_FX, "ext_ram: fx_t");
#endif
#define VT_OK(v)    ((v) >= 0x9A000u && (v) < 0xAE000u)
#define DFLT_STEP   (*(const volatile uint32_t *)(0x1FFF450Cu + 0x7Cu))
#define PAT_MGR     (*(const volatile uint32_t *)(0x1FFF450Cu + 0x5Cu))

/* slview.c / slicer.c */
int32_t sv_sample(uint32_t t);
void sv_set_sample(uint32_t t, int32_t smp);
uint32_t sl_orig_fmt(uint32_t idx);

static volatile fx_t *fx(int make) {
    uint32_t p = FX_PTR;
    if (p && FX_OK(p) && ((volatile fx_t *)p)->magic == FX_MAGIC) return (volatile fx_t *)p;
    if (!make) return 0;
    volatile fx_t *f = (volatile fx_t *)FX_ALLOC(sizeof(fx_t));
    if (!f) return 0;
    for (uint32_t i = 0; i < sizeof(fx_t) / 4u; i++) ((volatile uint32_t *)f)[i] = 0;
    for (uint32_t t = 0; t < 8u; t++) f->applied[t] = -1;
    f->magic = FX_MAGIC;
    FX_PTR = (uint32_t)(uintptr_t)f;
    return f;
}

/* ------------------------------------------------------------------ Steps */
static uint32_t track_obj(uint32_t t) {
    uint32_t pm = PAT_MGR;
    if (!RAM_OK(pm) || (pm & 3u) || !VT_OK(*(const volatile uint32_t *)pm)) return 0;
    uint32_t tr = ((uint32_t (*)(uint32_t, uint32_t))(((const uint32_t *)*(const volatile uint32_t *)pm)[0]))(pm, t);
    if (!RAM_OK(tr) || (tr & 3u) || !VT_OK(*(const volatile uint32_t *)tr)) return 0;
    return tr;
}
static uint32_t step_of(uint32_t tr, uint32_t i) {
    uint32_t sp = ((uint32_t (*)(uint32_t, uint32_t))(((const uint32_t *)*(const volatile uint32_t *)tr)[0]))(tr, i);
    if (!RAM_OK(sp) || (sp & 1u) || !VT_OK(*(const volatile uint32_t *)sp)) return 0;
    return sp;
}
#define SVT(sp)     ((const uint32_t *)*(const volatile uint32_t *)(sp))
static int st_on(uint32_t sp) { return (((uint32_t (*)(uint32_t))SVT(sp)[3])(sp) & 0xFFu) != 0u; }
static int32_t st_smp(uint32_t sp) {                    /* −1 = nicht gesetzt */
    uint16_t v = 0;
    uint32_t ok = ((uint32_t (*)(uint32_t, uint32_t, uint16_t *))SVT(sp)[6])(sp, P_SAMPLE, &v);
    return (ok & 0xFFu) ? (int32_t)(int16_t)v : -1;
}
static void st_set_smp(uint32_t sp, int32_t v) { ((void (*)(uint32_t, uint32_t, int32_t))SVT(sp)[4])(sp, P_SAMPLE, v); }

/* Sample der Vorlage (Standard-Step) – das, was ein neuer Step bekaeme */
static int32_t tpl_smp(void) { uint32_t d = DFLT_STEP; return (RAM_OK(d) && !(d & 1u) && VT_OK(*(const volatile uint32_t *)d)) ? st_smp(d) : -1; }

/* alle belegten Steps der Spur auf smp, Schnappschuss neu */
static void write_all(volatile fx_t *f, uint32_t t, int32_t smp) {
    uint32_t tr = track_obj(t);
    f->base[t] = tr;
    if (!tr) return;
    for (uint32_t i = 0; i < 64u; i++) {
        uint32_t sp = step_of(tr, i);
        if (!sp) { f->snap[t][i] = 0; continue; }
        int on = st_on(sp);
        if (on && smp >= 0 && st_smp(sp) != smp) st_set_smp(sp, smp);
        int32_t v = st_smp(sp);
        f->snap[t][i] = (uint16_t)((on ? 0x8000u : 0u) | (uint16_t)(v < 0 ? 0x7FFFu : ((uint32_t)v & 0x7FFFu)));
    }
}

/* Spur-Sample (fuer sl_param_hook); −1 = keins */
int32_t fx_sample(uint32_t t) { return t < 8u ? sv_sample(t) : -1; }

static void set_track_sample(uint32_t t, int32_t smp) { if (smp >= 0) sv_set_sample(t, smp); }

/* Umschalten auf Fixed mit Auswahl c (Index in choice; FX_MAXC = „Fixed“ ohne Liste) */
void fx_enter(uint32_t t, uint32_t c) {
    volatile fx_t *f = fx(1);
    if (!f || t >= 8u) return;
    int32_t smp = c < f->nchoice[t] ? f->choice[t][c] : -1;
    if (smp < 0) {                                      /* leer oder einheitlich: erster belegter Step, sonst Vorlage */
        uint32_t tr = track_obj(t);
        for (uint32_t i = 0; tr && i < 64u && smp < 0; i++) { uint32_t sp = step_of(tr, i); if (sp && st_on(sp)) smp = st_smp(sp); }
        if (smp < 0) smp = sv_sample(t);
        if (smp < 0) smp = tpl_smp();
    }
    set_track_sample(t, smp);
    write_all(f, t, smp);
}

/* Hauptschleife (sl_poll): neue Steps aufs Spur-Sample, Aenderung an einem Step → alle */
void fx_poll(void) {
    volatile sl_t *s = SL;
    if (s->magic != SL_MAGIC) return;
    volatile fx_t *f = 0;
    for (uint32_t t = 0; t < 8u; t++) if (sl_is_granular(s->mode[t])) { f = fx(1); break; }   /* 0.3: Spurwerte vor dem ersten Step anlegen (nie im Abspielpfad) */
    for (uint32_t t = 0; t < 8u; t++) {
        if (s->mode[t] != SL_FIXED) continue;
        if (!f && !(f = fx(1))) return;
        int32_t S = sv_sample(t);
        uint32_t tr = track_obj(t);
        if (!tr) continue;
        if (S < 0) { fx_enter(t, FX_MAXC); continue; }
        if (tr != f->base[t]) { write_all(f, t, S); continue; }   /* anderes Pattern: angleichen */
        int32_t edit = -1; uint32_t nedit = 0, mixed = 0, nnew = 0;
        for (uint32_t i = 0; i < 64u; i++) {
            uint32_t sp = step_of(tr, i);
            if (!sp) continue;
            int on = st_on(sp);
            int32_t v = on ? st_smp(sp) : -1;
            uint16_t pv = f->snap[t][i];
            if (on && v >= 0 && v != S) {
                if ((pv & 0x8000u) && (pv & 0x7FFFu) == ((uint32_t)S & 0x7FFFu)) {   /* war S, jetzt anders: Bearbeitung */
                    if (nedit && v != edit) mixed = 1;
                    edit = v; nedit++;
                } else nnew++;                            /* neu gesetzt (oder eingefuegt): Vorlage → Spur-Sample */
            }
        }
        if (nedit && !mixed) { set_track_sample(t, edit); write_all(f, t, edit); f->n_swap++; continue; }
        if (nedit || nnew) { write_all(f, t, S); if (nedit) f->n_revert++; else f->n_new++; continue; }
        for (uint32_t i = 0; i < 64u; i++) {            /* Schnappschuss nachfuehren (an/aus) */
            uint32_t sp = step_of(tr, i);
            if (!sp) continue;
            int on = st_on(sp); int32_t v = st_smp(sp);
            f->snap[t][i] = (uint16_t)((on ? 0x8000u : 0u) | (uint16_t)(v < 0 ? 0x7FFFu : ((uint32_t)v & 0x7FFFu)));
        }
    }
}

/* ------------------------------------------------------------------ Menue Engines */
static uint32_t cpy(char *d, uint32_t n, uint32_t max, const char *s) { while (*s && n + 1u < max) d[n++] = *s++; d[n] = 0; return n; }
static uint32_t cpu(char *d, uint32_t n, uint32_t max, uint32_t v) {
    char b[10]; uint32_t k = 0; do { b[k++] = (char)('0' + v % 10u); v /= 10u; } while (v && k < 10u);
    while (k && n + 1u < max) d[n++] = b[--k];
    d[n] = 0; return n;
}
typedef void (*fmt_fn)(void *, int32_t, int32_t, char *, uint32_t, void *);
/* Name eines Samples ueber den Original-Formatter von Parameter 9 (wie die Fokuszeile), sonst „Sample n“ */
static void smp_name(int32_t smp, char *b, uint32_t max) {
    b[0] = 0;
#ifndef HOST_TEST
    uint32_t o = sl_orig_fmt(P_SAMPLE), d = DFLT_STEP;
    if (o && RAM_OK(o) && RAM_OK(d)) {
        char tmp[40]; tmp[0] = 0;
        ((fmt_fn)(*(const uint32_t *)(uintptr_t)(*(const uint32_t *)(uintptr_t)o)))((void *)(uintptr_t)o, smp, 0, tmp, sizeof(tmp), (void *)(uintptr_t)d);
        tmp[sizeof(tmp) - 1u] = 0;
        int empty = tmp[0] == 'E' && tmp[1] == 'm' && tmp[2] == 'p' && tmp[3] == 't' && tmp[4] == 'y' && !tmp[5];
        if (tmp[0] && !empty) { cpy(b, 0, max, tmp); return; }
    }
#endif
    uint32_t n = cpy(b, 0, max, "Sample "); cpu(b, n, max, (uint32_t)smp + 1u);
}
/* Liste der Menue-Eintraege fuer Spur t: base[0…nb−1] (Normal, Slicer, …), dann „Fixed“ bzw. „Fixed <Name> (n)“.
 * Liefert die Anzahl Eintraege und den Menuewert des aktuellen Modus. */
uint32_t fx_menu(uint32_t t, const char *const *base, uint32_t nb, const char *const **list, int32_t *cur) {
    volatile fx_t *f = fx(1);
    volatile sl_t *s = SL;
    if (!f || t >= 8u || nb > 3u) { *list = base; return nb; }
    for (uint32_t i = 0; i < nb; i++) f->names[t][i] = base[i];
    f->nbase[t] = (uint8_t)nb;
    int16_t smp[64]; uint8_t cnt[64]; uint32_t nd = 0;
    uint32_t tr = s->mode[t] == SL_FIXED ? 0u : track_obj(t);   /* schon Fixed: nur „Fixed“ */
    for (uint32_t i = 0; tr && i < 64u; i++) {
        uint32_t sp = step_of(tr, i);
        if (!sp || !st_on(sp)) continue;
        int32_t v = st_smp(sp);
        if (v < 0) continue;
        uint32_t k = 0; while (k < nd && smp[k] != v) k++;
        if (k == nd) { smp[nd] = (int16_t)v; cnt[nd] = 0; nd++; }
        cnt[k]++;
    }
    f->nchoice[t] = 0;
    if (nd <= 1u) {
        f->names[t][nb] = "Fixed";
        *list = (const char *const *)f->names[t];
        f->applied[t] = (int8_t)*cur;
        return nb + 1u;
    }
    for (uint32_t a = 0; a + 1u < nd; a++)                 /* haeufigste zuerst, bei Gleichstand kleinere Nummer */
        for (uint32_t b = a + 1u; b < nd; b++)
            if (cnt[b] > cnt[a] || (cnt[b] == cnt[a] && smp[b] < smp[a])) { int16_t x = smp[a]; smp[a] = smp[b]; smp[b] = x; uint8_t y = cnt[a]; cnt[a] = cnt[b]; cnt[b] = y; }
    if (nd > FX_MAXC) nd = FX_MAXC;
    for (uint32_t k = 0; k < nd; k++) {
        char nm[FX_NAMEL]; smp_name(smp[k], nm, 15u);
        for (uint32_t j = 0; j < k; j++) {               /* gleicher Name zweimal (z. B. gleich benannte Dateien) → Nummer */
            const char *o = (const char *)f->text[t][j] + 6; uint32_t q = 0;
            while (nm[q] && o[q] == nm[q]) q++;
            if (!nm[q] && o[q] == ' ') { uint32_t n2 = cpy(nm, 0, 15u, "Sample "); cpu(nm, n2, 15u, (uint32_t)smp[k] + 1u); break; }
        }
        char *d = (char *)f->text[t][k];
        uint32_t n = cpy(d, 0, FX_NAMEL, "Fixed "); n = cpy(d, n, FX_NAMEL, nm); n = cpy(d, n, FX_NAMEL, " ("); n = cpu(d, n, FX_NAMEL, cnt[k]); cpy(d, n, FX_NAMEL, ")");
        f->choice[t][k] = smp[k];
        f->names[t][nb + k] = d;
    }
    f->nchoice[t] = (uint8_t)nd;
    f->applied[t] = (int8_t)*cur;
    *list = (const char *const *)f->names[t];
    return nb + nd;
}
/* Menuewert k der Spur t schon uebernommen? (sonst merken) */
int fx_menu_applied(uint32_t t, int32_t k) {
    volatile fx_t *f = fx(0);
    if (!f || t >= 8u) return 1;
    uint32_t nf = f->nchoice[t] ? f->nchoice[t] : 1u;   /* ohne gebaute Liste oder ausserhalb: nichts tun */
    if (!f->nbase[t] || k < 0 || (uint32_t)k >= f->nbase[t] + nf) return 1;
    if (f->applied[t] == (int8_t)k) return 1;
    f->applied[t] = (int8_t)k;
    return 0;
}

/* ------------------------------------------------------------------ 0.3: Spurwerte der Granular-Spuren
 * Nutzerentscheidung 08.12.2026: Auf Granular-Spuren tragen Steps nur Start, Position (Sample Start, 10) und Note (6).
 * Alle anderen Klangwerte gelten fuer die ganze Spur. Gespeichert in engines.cfg als "V<Spur>=Index:Wert,…".
 * Ohne gespeicherten Wert legt ihn der erste abgespielte Step fest (alte Projekte, Umschalten auf Granular: kein Sprung). */
#define GTV_MASK   ((1u << 0) | (1u << 1) | (1u << 2) | (1u << 3) | (1u << 4) | (1u << 5) | (1u << 7) | (1u << 8) | \
                    (1u << 11) | (1u << 12) | (1u << 13) | (1u << 14))
int gtv_is(uint32_t idx) { return idx < 22u && ((GTV_MASK >> idx) & 1u); }
int gtv_has(uint32_t t, uint32_t idx, int32_t *x) {
    volatile fx_t *f = fx(0);
    if (!f || t >= 8u || !gtv_is(idx) || !((f->tvm[t] >> idx) & 1u)) return 0;
    if (x) *x = f->tv[t][idx];
    return 1;
}
void gtv_set(uint32_t t, uint32_t idx, int32_t x) {
    volatile fx_t *f = fx(1);
    if (!f || t >= 8u || !gtv_is(idx)) return;
    f->tv[t][idx] = (int16_t)(x < -32768 ? -32768 : x > 32767 ? 32767 : x);
    f->tvm[t] |= 1u << idx;
}
/* Abspielpfad: Spurwert, ohne einen den Step-Wert uebernehmen. Kein Anlegen hier (fx_poll legt an). */
int32_t gtv_get(uint32_t t, uint32_t idx, int32_t step_v) {
    volatile fx_t *f = fx(0);
    if (!f || t >= 8u || !gtv_is(idx)) return step_v;
    if (!((f->tvm[t] >> idx) & 1u)) { f->tv[t][idx] = (int16_t)step_v; f->tvm[t] |= 1u << idx; return step_v; }
    return f->tv[t][idx];
}
void gtv_reset(void) {
    volatile fx_t *f = fx(0);
    if (f) for (uint32_t t = 0; t < 8u; t++) f->tvm[t] = 0;
}
void gtv_clear_track(uint32_t t) {
    volatile fx_t *f = fx(0);
    if (f && t < 8u) f->tvm[t] = 0;
}
/* "V3=0:7000,2:-1200" → 1 = Zeile gehoert hierher */
int gtv_cfg_line(const char *b, uint32_t len) {
    if (len < 3u || b[0] != 'V' || b[2] != '=') return 0;
    if (b[1] < '1' || b[1] > '8') return 1;
    uint32_t t = (uint32_t)(b[1] - '1'), q = 3u;
    while (q < len) {
        uint32_t k = 0, dk = 0; int neg = 0; int32_t x = 0; uint32_t dx = 0;
        while (q < len && b[q] >= '0' && b[q] <= '9' && dk < 3u) { k = k * 10u + (uint32_t)(b[q++] - '0'); dk++; }
        if (!dk || q >= len || b[q] != ':') return 1;
        q++;
        if (q < len && b[q] == '-') { neg = 1; q++; }
        while (q < len && b[q] >= '0' && b[q] <= '9' && dx < 6u) { x = x * 10 + (b[q++] - '0'); dx++; }
        if (!dx) return 1;
        if (gtv_is(k)) gtv_set(t, k, neg ? -x : x);
        if (q < len && b[q] != ',') return 1;
        q++;
    }
    return 1;
}
uint32_t gtv_cfg_write(char *b, uint32_t n, uint32_t max) {
    volatile fx_t *f = fx(0);
    if (!f) return n;
    for (uint32_t t = 0; t < 8u; t++) {
        uint32_t m = f->tvm[t] & GTV_MASK;
        if (!m || n + 4u >= max) continue;
        b[n++] = 'V'; b[n++] = (char)('1' + t); b[n++] = '=';
        uint32_t first = 1;
        for (uint32_t i = 0; i < 22u; i++) {
            if (!((m >> i) & 1u)) continue;
            if (n + 16u >= max) break;
            if (!first) b[n++] = ',';
            first = 0;
            n = cpu(b, n, max, i); b[n++] = ':';
            int32_t x = f->tv[t][i];
            if (x < 0) { b[n++] = '-'; x = -x; }
            n = cpu(b, n, max, (uint32_t)x);
        }
        b[n++] = '\n';
    }
    return n;
}
volatile uint32_t *fx_ft_slot(int make) { volatile fx_t *f = fx(make); return f ? &f->ft : 0; }   /* 11.12.: filter.c */
volatile gp_t *gp_state(void) { volatile fx_t *f = fx(0); return f ? &f->gp : 0; }
