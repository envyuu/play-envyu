/* Patch 021 – gemeinsame Typen fuer slicer.c / granular.c (RAM 0x1FFF9800–0x1FFF9FFF) */
#ifndef SLICER_H
#define SLICER_H
#include <stdint.h>

#define SL_MAGIC   0x511CE021u
#define SL_NMODES  13
#define SL_GRAN    9            /* 9 Granular, 10 Granular Rev, 11 Granular P-P */
#define SL_FIXED   12           /* 056: ein Sample pro Spur (fixed.c), sonst wie Normal */
/* 045: Release ohne Granular. Menue, engines.cfg und Pruefung kennen nur Normal + Slicer (0…8); Granular-Code bleibt tot. */
/* 045: groesste Slicer-Stufe im Menue (6 = Slicer 32, 8 = Slicer 64). Release: 32, darueber haette man drei Seiten. */
#ifndef SL_MAXSLMODE
#define SL_MAXSLMODE 6
#endif
#ifdef WITH_GRANULAR
#define SL_NMENU   (SL_GRAN + 3)
#else
#define SL_NMENU   (SL_MAXSLMODE + 1)
#endif
/* Slices der groessten Stufe (4, 8, 12, 16, 24, 32, 48, 64) */
#define SL_MAXSLICES (SL_MAXSLMODE >= 8 ? 64u : SL_MAXSLMODE == 7 ? 48u : SL_MAXSLMODE == 6 ? 32u : SL_MAXSLMODE == 5 ? 24u : 16u)
/* 045: Feinversatz des Slice-Anfangs je Step in den unteren 6 Bit von Sample Start (Slice = Wert >> 6).
 * 0, 32 und 63 = kein Versatz (bisher geschrieben: k*64+32, Vielfache von 64, Knob am Anschlag 0x7FFF),
 * 1…31 = +1…+31, 33…62 = −31…−2 (in 1/64 Slice); −1 gibt es nicht. */
static inline int32_t sl_fine(int32_t v) { uint32_t l = (uint32_t)v & 63u; return (l == 0u || l == 32u || l == 63u) ? 0 : l < 32u ? (int32_t)l : (int32_t)l - 64; }
static inline int32_t sl_fine_enc(int32_t o) { return o == 0 ? 32 : o > 0 ? o : 64 + o; }
/* Wert aus Datei/RAM auf das Menue abbilden: 48/64 → groesste Stufe, Unbekanntes → Normal */
#define SL_CLAMP_MODE(v) ((v) == SL_FIXED ? SL_FIXED : ((v) > SL_MAXSLMODE && (v) < SL_GRAN) ? SL_MAXSLMODE : ((v) < 0 || (v) >= SL_NMENU || (v) > SL_GRAN + 2) ? 0 : (v))
/* 056: Spur ohne eigene Ansicht (Normal oder Fixed) */
#define SL_PLAIN(m) ((m) == 0 || (m) == SL_FIXED)

typedef struct {
    uint32_t magic;             /* 000 */
    int32_t  mode[8];           /* 004 Menuewerte je Spur (EnumMenuItem schreibt int32) */
    int32_t  saved[8];          /* 024 Stand der Datei */
    int32_t  seen[8];           /* 044 zuletzt gesehen (Speicherverzoegerung) */
    uint32_t loaded, t_load, t_change, load_res;   /* 064 */
    uint32_t saves, save_err, save_fail, fmt_ok;   /* 074 */
    uint32_t fmt10[2], fmt11[2];                   /* 084 eigene Formatter-Objekte {vptr, Wort 1} */
    uint32_t vt[4];                                /* 094 deren vtable */
    uint32_t orig10, orig11;                       /* 0A4 Original-Formatter-Objekte */
    uint32_t node[8];                              /* 0AC Spur-Knoten (ctx[0]) je Spur, gemerkt in sl_begin */
    int32_t  v10[8];                               /* 0CC Sample Start des laufenden Steps */
    uint8_t  have10[8];                            /* 0EC 1 = v10 gilt fuer den laufenden Step */
    uint32_t n_begin, n_slice, n_gr;               /* 0F4 Zaehler (Diagnose per PEEK) */
} sl_t;                                            /* 0x100 */
_Static_assert(sizeof(sl_t) == 0x100, "sl_t");

/* 039: Einstellungen je Spur (RAM 0x1FFF9900, 8 × 0x20) */
#define GR_MAXG 8u
typedef struct {
    uint8_t  n;                 /* Grains 1…8 */
    uint8_t  win;               /* Window 0…100 */
    uint8_t  spray;             /* Spray 0…100 (bis +/-500 ms) */
    uint8_t  pspray;            /* Pitch Spray 0…24 Halbtoene */
    int8_t   scan;              /* Scan -100…+100 % der Abspielgeschwindigkeit, 0 = Freeze */
    uint8_t  lrate;             /* LFO Rate: Index 0…31 */
    uint8_t  ldepth;            /* LFO Depth 0…100 */
    uint8_t  ltgt;              /* LFO Ziel: 0 Position, 1 Spray, 2 Size, 3 Pitch */
    uint8_t  pmode;             /* 040: 0 Richtung aus dem Menue, 1 Random, 2 Scan Bounce, 3 Random Walk */
    uint8_t  drone;             /* 040: Pad rastet ein (nicht gespeichert) */
    uint8_t  speed;             /* 044: Grain Speed 5…200 %, Lesegeschwindigkeit (Tonhoehe folgt) */
    uint8_t  rate;              /* 044: Grain Rate 10…100 (bis 0.3-Entwurf 09.12.; nicht mehr benutzt, alte engines.cfg-Zeilen landen hier) */
    uint8_t  dens;              /* 10.12.: Density 0…100 = 0,5…200 Grains/s (logarithmisch), 100 = so dicht wie Grains und Size erlauben */
    uint8_t  jit;               /* 10.12.: Jitter 0…100 % = Abstand gleichmaessig … zufaellig wie Regen */
    uint8_t  cdir;              /* 10.12.: Richtung der Wolke (Scan): 0 Forward, 1 Backward, 2 Bounce, 3 Walk (alt: pmode 2/3, scan < 0) */
    uint8_t  nlen;              /* 10.12.: Notenlaenge eines Steps: 0 1/16, 1 1/8, 2 1/4, 3 1/2, 4 1 Takt, 5 2, 6 4 Takte, 7 Next (bis zum naechsten Step) */
    uint8_t  slen;              /* 10.12.: Length-Lock des eben gestarteten Steps + 1 (0 = Spurwert), nur Laufzeit: sl_begin setzt, Engine verbraucht */
    uint8_t  pad_[15];
} gr_cfg_t;
_Static_assert(sizeof(gr_cfg_t) == 0x20, "gr_cfg_t");
/* 10.12.: Step-Locks auf Granular-Spuren. Jeder Step hat alle Parameter als „gesetzt“ (Vorlage, Geraet: Maske 0x801FFFFF), das
 * Firmware-Bit taugt also nicht als Lock. Frei sind die Bits 22…30 der Maske (Step+0x26…+0x29, Bit 31 = Step aktiv). Die Firmware
 * erhaelt sie beim Speichern (0x47308: f3 = Bits 0…30), Laden (0x47988) und Step-Kopieren (0x482F4); Setzen/Loeschen einzelner
 * Parameter (0x48270 …) laesst sie stehen, nur „Step leeren“ nullt alles ✅ statisch (decompiled.c).
 * Bits 22–24: Length + 1 (0 = Spur). Bits 25–30: Gruppen 0 Level (Volume+Pan), 1 Filter (+Resonance), 2 Size, 3 Envelope (Attack+Decay),
 * 4 Sends (Delay+Reverb), 5 Drive (+Bits). Microtune hat keinen Lock (Note des Steps). */
#define LK_LEN_SH  22u
#define LK_G_SH    25u
#define LK_MAXLEN  6u              /* gelockt: 1/16 … 4 Takte; „Next“ nur als Spurwert */
static inline int lk_group(uint32_t idx) {
    switch (idx) { case 0: case 1: return 0; case 2: case 3: return 1; case 11: return 2; case 13: case 14: return 3;
                   case 7: case 8: return 4; case 4: case 5: return 5; default: return -1; }
}
static inline int lk_partner(uint32_t idx) {
    switch (idx) { case 0: return 1; case 1: return 0; case 2: return 3; case 3: return 2; case 13: return 14; case 14: return 13;
                   case 7: return 8; case 8: return 7; case 4: return 5; case 5: return 4; default: return -1; }
}
static inline int lk_step_ok(uintptr_t st) {
    return st >= 0x1FFF0000u && st < 0x2003FF00u && !(st & 1u) && *(const volatile uint32_t *)st == 0x000AA338u;   /* Audio-Step */
}
static inline uint32_t lk_bits(uintptr_t st) {           /* 9 Lock-Bits (0 = keine), Bit 0…2 Length+1, Bit 3…8 Gruppen */
    if (!lk_step_ok(st)) return 0u;
    const volatile uint8_t *p = (const volatile uint8_t *)st;
    uint32_t m = (uint32_t)p[0x26] | (uint32_t)p[0x27] << 8 | (uint32_t)p[0x28] << 16 | (uint32_t)(p[0x29] & 0x7Fu) << 24;
    return (m >> LK_LEN_SH) & 0x1FFu;
}
static inline void lk_set_bits(uintptr_t st, uint32_t b) {
    if (!lk_step_ok(st)) return;
    volatile uint8_t *p = (volatile uint8_t *)st;
    uint32_t m = (uint32_t)p[0x26] | (uint32_t)p[0x27] << 8 | (uint32_t)p[0x28] << 16 | (uint32_t)(p[0x29] & 0x7Fu) << 24;
    m = (m & ~(0x1FFu << LK_LEN_SH)) | ((b & 0x1FFu) << LK_LEN_SH);
    p[0x28] = (uint8_t)(m >> 16); p[0x29] = (uint8_t)((p[0x29] & 0x80u) | ((m >> 24) & 0x7Fu));   /* Bits 22/23 in +0x28, 24…30 in +0x29 */
}
static inline int lk_locked(uintptr_t st, uint32_t idx) { int g = lk_group(idx); return g >= 0 && ((lk_bits(st) >> (3u + (uint32_t)g)) & 1u); }

/* Granular-Zustand je Spur (Heap, einmal beim Start) */
typedef struct {
    int32_t  ipos[GR_MAXG];     /* Leseposition (Frames) je Grain */
    uint32_t frac[GR_MAXG];     /* Nachkomma Q16 */
    uint32_t age[GR_MAXG];      /* Ausgabe-Samples seit Grain-Start */
    uint32_t gl[GR_MAXG], gf[GR_MAXG];   /* Laenge/Ueberblendung des Grains (beim Start festgelegt) */
    uint32_t ginc[GR_MAXG];     /* Schrittweite Q16 des Grains */
    int8_t   dir[GR_MAXG];      /* +1 vorwaerts, -1 rueckwaerts */
    uint8_t  act[GR_MAXG];      /* Grain laeuft */
    uint8_t  slot, pp, live, rel;  /* naechster Grain-Platz, Ping-Pong-Umschalter, 1 = initialisiert, 1 = Stop: ausblenden */
    uint8_t  hold, rel2, stage, sdir;   /* Pad gehalten, Pad losgelassen, Huelle: 0 Attack, 1 Halten, 2 Decay; Scan Bounce: 1 = rueckwaerts */
    uint32_t next;              /* Samples bis zum naechsten Grain */
    uint32_t rnd;               /* xorshift32 */
    uint32_t jrnd;              /* 10.12. (Nutzer): Jitter-Zufall, bei jeder Note fest neu gesaet → jeder Step spielt dasselbe Muster (vorher Diagnose „blocks“) */
    uint32_t n_rel;             /* Ausblendungen nach Stop (Diagnose) */
    uint32_t lvl;               /* Huelle Q16 */
    uint32_t scan;              /* Versatz durch Scan (Frames) */
    int32_t  gip;               /* 10.12.: letzter Pegel-Index (+0x52): neue Note blendet nicht ueber 0 ein (Knackser am Step); vorher ungenutzte LFO-Phase */
    uint32_t cshow, sshow;      /* Anzeige: Position, Spray (Frames) */
    uint32_t gate;              /* 10.12.: Bloecke bis Notenende (Step = 1/16 im Tempo), danach Decay als Ausklingen */
} gr_t;

typedef struct {
    const int16_t *data;        /* Mono-Sampledaten (Stimme +0x1C) */
    uint32_t len;               /* Frames (Stimme +0x24) */
    uint32_t inc;               /* Schrittweite Q16 (aus Stimme +0x3C float) */
    uint32_t center;            /* Position (Frames) */
    uint32_t glen;              /* Grain-Laenge in Ausgabe-Samples */
    uint32_t fade;              /* Ein-/Ausblendung in Samples (<= glen/2) */
    uint32_t spray;             /* max. Versatz in Frames (+/-) */
    int32_t  dirmode;           /* 0 vorwaerts, 1 rueckwaerts, 2 Ping-Pong */
    uint32_t n;                 /* Grains */
    uint32_t pspray;            /* Pitch Spray in Halbtoenen */
    int32_t  gain;              /* Q15, gleicht die Ueberlappung aus */
    uint32_t iv;                /* 10.12.: Wunschabstand der Grains in Samples (Density); 0 = so dicht wie moeglich */
    uint32_t xf;                /* 0.3: Ueberblendung am Schleifenpunkt (Frames); len = Schleifenlaenge, Daten reichen bis len + xf */
    uint32_t jit;               /* 10.12.: Jitter 0…100 */
} gr_par_t;

/* slicer.c */
uint32_t sl_slices(int32_t m);
#if defined(WITH_GRANULAR) || defined(HOST_TEST)
int      sl_is_granular(int32_t m);
#else
/* 045: Granular ausgeblendet → zur Uebersetzungszeit 0, der Compiler entfernt die Granular-Zweige, --gc-sections den Code */
static inline int sl_is_granular(int32_t m) { (void)m; return 0; }
#endif
uint32_t sl_slice_index(int32_t v, uint32_t n);
void     sl_slice_bounds(uint32_t k, uint32_t n, int32_t gate, int32_t *start, int32_t *end);
void     sl_bounds(uint32_t t, uint32_t k, uint32_t n, int32_t gate, int32_t *start, int32_t *end);   /* 029: mit Raster-Versatz der Spur; 031: Grid-Breite, Beat */
int      sl_slice_outside(uint32_t t, uint32_t k, uint32_t n);
int     *sl_track_ctx(uint32_t t);                                  /* 035: Wiedergabe-Kontext aus dem Spurobjekt oder 0 */
void     sl_preview_params(uint32_t t);                             /* 032: Standard-Step + Spur fuers Vorhoeren */
uint32_t sl_step_track(uintptr_t step);
int      sl_format(uint32_t idx, int32_t value, int32_t rel, char *buf, uint32_t size, uintptr_t step);
void     sl_reset(void);
void     sl_init(void);
void     sl_begin(int *step, int *ctx, uint8_t *ev);
uint32_t sl_param_hook(int *step, uint32_t idx, int *ctx, uint8_t *ev);
void     sl_build(void *menu, void *parent);
void     sl_menu_add(void *parent);
void     sl_poll(void);
const char *sl_mode_name(int32_t m);
void sl_kind_apply(void);

/* granular.c */
uint32_t gr_grain_ms(int32_t v);
void     gr_params(gr_par_t *p, int32_t v_pos, int32_t v_len, int32_t v_shape, int32_t v_spray, int32_t dirmode);   /* p->len, p->inc vorher setzen */
void     gr_reset(gr_t *g, uint32_t seed);
void     gr_clear(void);
gr_t    *gr_state(uint32_t t);
gr_cfg_t *gr_cfg(uint32_t t);
void     gr_cfg_default(uint32_t t);
void     gr_set_count(gr_par_t *p, uint32_t n);
int      gr_lfo_tri(uint32_t phase);
void     gr_set_playing(int playing);
uint32_t gr_lfo_mhz(uint32_t idx);
uint32_t gr_attack_blocks(int32_t v);
#define GR_NLEN_N 8u
uint32_t gr_cdir(const volatile gr_cfg_t *c);         /* 10.12.: wirksame Wolken-Richtung (alte Werte eingerechnet) */
#define GR_DENS_DEF 70u                             /* 10.12.: Density-Standard ~33 Grains/s */
uint32_t gr_dens_iv(uint32_t x);
uint32_t gr_dens_gps10(uint32_t x);
/* 024: Engines pro Projekt, Stopp */
void     sl_load_dir(const char *dir, int ws);
void     sl_save_project(const char *dir, const char *name);
void     sl_new_project(void);
void     sl_transport(int playing);
void     gr_render(gr_t *g, const gr_par_t *p, int16_t *out, uint32_t n);
uint32_t gr_f2q16(uint32_t fbits);
void     gr_update(uint8_t *stream);
void     sl_fade_fix(uint8_t *stream);
void     sl_stop_fade(uint8_t *stream);
#endif
