/* 055 (06.12.2026) – LFO v0.3: 8 LFOs, Tiefe je Spur und Parameter, Shift + Drehen, Seite "LFO", engines.cfg.
 * Grundlage: Spike 047 (Hook + Seite), Bauplan Vault LFO_Konzept_v0.3 §6.
 *
 * Weg (✅ 047, Emulator): TrackNode_updateParams 0x16994 liest die Spur-Slots 0…6 (Volume, Cutoff, Reso, Bit Depth,
 * Overdrive, Note, Microtune) mit ParamSlot_readIfDirty 0x14728 (7 bl). Diese bl gehen auf lfo_read. Alle Spur-Slots
 * stehen in Modus 2 (Summe der Quellen, FUN_00019454 → ParamSlot_init(…, 2), ✅ 06.12.); Quelle 3 = Offset je Parameter
 * aus der Tabelle 0xA9B9C (Sequencer, 🔶), wird mitsummiert. Der LFO addiert NACH der Original-Verrechnung, vor dem
 * Klemmen, und schreibt keine Quelle → Steps, Perform, Quelle 3 bleiben unberuehrt (non-destruktiv).
 * Cutoff ist bipolar (< 0 Hochpass, > 0 Tiefpass, 0 aus): Vorzeichen bleibt, Grundwert 0 wird nicht moduliert.
 *
 * Formen: Sinus-Naeherung nach FreePlay cfw_lfo_eval (github.com/sloppyjoo/freeplay, MIT, (c) sloppyjoo), Rest eigen.
 * RAM: lfo_t bei 0x1FFFB6E0 (hinter ab_t, bis 0x1FFFB6FF). Grosser Zustand ls_t und Seite lp_t auf dem Heap,
 * angelegt nur in der Hauptschleife (nie im Audio-Pfad).
 * Nebenlaeufigkeit: Phasen/Werte schreibt nur lfo_read (Audio); Einstellungen schreibt nur die Hauptschleife.
 */
#include <stdint.h>
#include "ds_play.h"   /* 055i: DS-Ziele (ds_sig_model, ds_edit_*) – nur Ganzzahl-Schnittstellen */
#include "ds_edit.h"

#define LFO_N     8u
#define SLOT_N    7u          /* Volume, Cutoff, Reso, Bit Depth, Overdrive, Note, Microtune (TrackNode_updateParams) */
#define TGT_N     34u         /* 055h: + Seite 2: Pan, Delay, Reverb, Start, End, Attack, Decay; 15.12. F17: + 28…30 Grain Shape/Jitter/Grains, 31…33 DS-Plaetze 8…10
                                 055i: + Seite DS (14…20); 055k: Plaetze, belegt per Shift + Drehen in der DS-Ansicht */
#define TGT_DS    14u
#define TGT_GR    21u         /* 0.3: Granular-Ziele 21…27 (Seite „Grain“ nur auf Granular-Spuren), ersetzen den eigenen Granular-LFO */
#define GR_TGT_N  10u        /* 15.12. F17: Grain-Ziel k: 0…6 → 21…27, 7…9 → 28…30 */
#define GR_ID(k)  ((k) < 7u ? TGT_GR + (k) : 28u + (k) - 7u)
#define DS_SLOTS  10u        /* 15.12. F17: DS-Plaetze 0…6 → 14…20, 7…9 → 31…33 */
#define DS_ID(i)  ((i) < 7u ? TGT_DS + (i) : 31u + (i) - 7u)
#define DSP(s, t, i) (*((i) < 7u ? &(s)->dsp[t][i] : &(s)->dsp2[t][(i) - 7u]))
#define FORM_N    7u
#define RATE_N    32u
#define SYNC_N    12u

typedef struct {
    uint32_t magic;
    uint8_t  form[LFO_N], rate[LFO_N], sync[LFO_N], restart[LFO_N];
    int8_t   amt[LFO_N][8][8];        /* [LFO][Spur][Slot 0…6] −100…100 */
    uint8_t  mask[8];                 /* je Spur: Slots mit irgendeiner Tiefe */
    uint32_t ph[LFO_N];               /* Phase, 2^32 = eine Periode */
    int32_t  val[LFO_N];              /* −32768…32767 */
    uint32_t rnd;
    int16_t  r0[LFO_N], r1[LFO_N];    /* Zufall: vorher / naechster (S&H, Drift) */
    uint32_t last_ms, bpm10;
    uint32_t inc[LFO_N];              /* Phasenschritt je ms (Hauptschleife rechnet, Audio liest) */
    uint8_t  sel, view_t, foc, chg;   /* Seite: gewaehlter LFO, gezeigte Spur, Fokusfeld (0 = keins), geaendert */
    uint8_t  reset_req, first_t, prev_sel, pad_;   /* first_t: zuerst markierte Spur (8 = keine), prev_sel: Auswahl zuletzt */
    uint32_t calls, modded;
    char     toast[40];
    uint32_t wrap_ms[LFO_N];          /* Beginn der laufenden Periode (Puls auf der Seite) */
    uint8_t  clip_ok, clip_src, clip_form, clip_rate, clip_sync, clip_restart, holding, hold_done;
    uint8_t  sync_mask, sync_src, pad2_[2];   /* Paste: Phase dieser LFOs auf die von sync_src setzen (im Schreiber-Kontext) */
    uint32_t hold_t, msg_until;
    char     msg[40];                 /* Meldung unten auf der Seite */
    uint8_t  mod_to[LFO_N];           /* 055b: LFO → LFO, Ziel 1…8 (0 = aus): moduliert dessen Rate */
    int8_t   mod_amt[LFO_N];          /*        −100…100 = ±2 Oktaven */
    uint8_t  clip_mto; int8_t clip_mamt;
    uint16_t key_own;                 /* Tasten, deren Rest-Ereignisse (Loslassen/Wiederholung) uns gehoeren */
    uint32_t node;                    /* eigener Menue-Knoten der Seite (nicht im Hauptmenue) */
    uint32_t back;                    /* 055c (unbenutzt seit 055d) */
    uint8_t  pol[LFO_N];              /* 055d: 0 = Bi (um den Wert), 1 = Uni (0 … Tiefe) */
    uint8_t  clip_pol, tab_cur, tab_from, last_tab;   /* 055d: Reiter 0 = FX, 1 = LFO; last_tab fuer Shift + View */
    uint32_t tab_t;                   /* Beginn der Band-Animation */
    uint8_t  rs_k, rs_done, del_k, del_v;   /* 055d: Reset per Halten: Knob + 1 (0 = keiner); 20.12. F19: Loeschen eines DS-Ziels: Knob + 1, Balken 0…99 (DEL_LOCK = geloescht, Knob noch in der Hand) */
    uint32_t rs_t;
    uint32_t dbg_t0, dbg_lat, dbg_frames;   /* frei (vor 0.3: Messungen entfernt, Layout bleibt fuer gespeicherte Offsets) */
    uint32_t dbg_n;                   /* 055f: Eingabe-Protokoll (PEEK @912): Zaehler, dann 16 Eintraege */
    uint32_t dbg_log[16];             /*   Art<<24 | a<<16 | b<<8 | Ergebnis; Art 1 Taste, 2 Encoder, 3 Touch, 4 Knob */
    uint32_t rfs[8];                  /* 055g: Kopie des System Register File beim Start (PEEK @976) */
    uint32_t gap_last, gap_n, gap_log[16];   /* 055g: Luecken im Bildaufbau > 60 ms (PEEK @1008): ms<<16 | Ereignis<<8 | Fokus */
    uint32_t gap_ev;                  /*   letztes Eingabe-Ereignis (Art<<4 | Knob) */
    int8_t   amt2[LFO_N][8][8];       /* 055h: Tiefen der Ziele 8…13 (Ziel 7 = Pan steht in amt[..][7]) */
    uint8_t  mask2[8];                /* 055h: je Spur Bits der Ziele 8…13 */
    uint8_t  pg, mix_prev, pad5_[2];  /* 055h: Seite der Ziele (0/1); Mixer-Ziele im letzten Block (Bit t) */
    uint32_t mix;                     /* 055h: Mixer-Objekt im laufenden AudioMixer_updateGains */
    uint16_t mhz[LFO_N];              /* 055i: freie Rate fein in mHz (0 = Tabellenstufe rate[]) */
    uint16_t clip_mhz, pad6_;
    int8_t   amt3[LFO_N][8][8];       /* 055i: Tiefen der Ziele 16…23 */
    uint8_t  mask3[8];
    uint8_t  dsp[8][7];               /* 055k: DS-Plaetze je Spur (Ziele 14…20): Parameter + 1, 0 = frei, nach Parameter sortiert */
    uint8_t  dsm[8];                  /* 055k: DS-Modell + 1 der Plaetze (0 = keine) */
    int8_t   amt4[LFO_N][8][8];       /* 0.3: Tiefen der Ziele 24…31 (Granular 24…27) */
    uint8_t  mask4[8];
    uint8_t  dsp2[8][3];              /* 15.12. F17: DS-Plaetze 8…10 je Spur (Ziele 31…33) */
    uint8_t  mask5[8];                /*   Bits der Ziele 32, 33 */
    int8_t   amt5[LFO_N][8][2];       /*   Tiefen der Ziele 32, 33 */
} ls_t;

_Static_assert(__builtin_offsetof(ls_t, mod_to) == 844u && __builtin_offsetof(ls_t, key_own) == 862u && __builtin_offsetof(ls_t, node) == 864u,
               "ls_t: Offsets fuer emu_lfo/emu_lfopage");
_Static_assert(__builtin_offsetof(ls_t, pol) == 872u && __builtin_offsetof(ls_t, tab_cur) == 881u && __builtin_offsetof(ls_t, last_tab) == 883u
               && __builtin_offsetof(ls_t, tab_t) == 884u && __builtin_offsetof(ls_t, rs_k) == 888u && __builtin_offsetof(ls_t, rs_t) == 892u,
               "ls_t 055d: Offsets fuer emu_lfopage");
typedef struct { uint32_t magic, st, page, calls, modded, ready, any, r7; } lfo_t;   /* any: irgendeine Tiefe ≠ 0 (Schnellweg) */
_Static_assert(__builtin_offsetof(ls_t, rfs) == 976u && __builtin_offsetof(ls_t, gap_n) == 1012u, "ls_t 055g");
_Static_assert(__builtin_offsetof(ls_t, amt2) == 1084u && __builtin_offsetof(ls_t, pg) == 1604u, "ls_t 055h: Offsets fuer emu_lfopage");
_Static_assert(__builtin_offsetof(ls_t, mhz) == 1612u && __builtin_offsetof(ls_t, amt3) == 1632u, "ls_t 055i: mhz, amt3 fuer emu_lfopage");
_Static_assert(__builtin_offsetof(ls_t, dsp) == 2152u && __builtin_offsetof(ls_t, dsm) == 2208u, "ls_t 055k: dsp, dsm fuer emu_lfopage");
_Static_assert(__builtin_offsetof(ls_t, amt4) == 2216u && __builtin_offsetof(ls_t, mask4) == 2728u, "ls_t 0.3: amt4 (Grain) fuer emu_granular/emu_lfopage");
_Static_assert(sizeof(lfo_t) <= 0x20, "lfo_t 0x1FFFB6E0..0x1FFFB6FF");
#define LS_MAGIC    0x1F0A0555u
#define LFO_MAGIC   0x1F0A0570u

#ifdef HOST_TEST
extern lfo_t host_lfo; extern uint32_t host_ms;
#define LFO         ((volatile lfo_t *)&host_lfo)
#define MILLIS()    (host_ms)
#else
#define LFO         ((volatile lfo_t *)0x1FFFB6E0u)
#define MILLIS()    (*(volatile uint32_t *)0x20000D7Cu)
#endif
#define READ_DIRTY  ((int (*)(volatile uint8_t *, int16_t *))0x00014729u)
#define SL_NODE(t)  (*(volatile uint32_t *)(0x1FFF9800u + 0xACu + 4u * (t)))   /* sl_t.node[8] (sl_begin) */
#define RAM_OK(p)    ((p) >= 0x1FFF0000u && (p) < 0x2003FF00u && ((p) & 3u) == 0u)
#define R32(a)       (*(volatile uint32_t *)(uintptr_t)(a))
#define HEAP_ALLOC(n) (((void *(*)(uint32_t))0x000030C1u)(n))

/* Freie Raten in mHz (geometrisch 0,05 … 42 Hz), Sync in 96tel Viertel (8 Takte … 1/32, mit Triolen) */
static const uint16_t RATE_MHZ_LO[RATE_N] = { 50, 62, 77, 96, 120, 150, 180, 230, 280, 350, 440, 550, 680, 840, 1000, 1300,
                                              1600, 2000, 2500, 3100, 3900, 4800, 5900, 7400, 9200, 11000, 14000, 18000,
                                              22000, 27000, 34000, 42000 };
static const uint16_t SYNC_TICKS[SYNC_N] = { 3072, 1536, 768, 384, 192, 96, 64, 48, 32, 24, 16, 12 };
static const char *const SYNC_NAME[SYNC_N] = { "8 Bars", "4 Bars", "2 Bars", "1 Bar", "1/2", "1/4", "1/4T", "1/8", "1/8T",
                                               "1/16", "1/16T", "1/32" };
static const char *const FORM_NAME[FORM_N] = { "Sine", "Triangle", "Ramp Up", "Ramp Dn", "Square", "S&H", "Drift" };
static const char *const SLOT_NAME[TGT_N] = { "Volume", "Cutoff", "Reso", "Bits", "Drive", "Note", "Fine",
                                              "Pan", "Delay", "Reverb", "Start", "End", "Attack", "Decay",
                                              "DS 1", "DS 2", "DS 3", "DS 4", "DS 5", "DS 6", "DS 7",
                                              "Position", "Size", "Spray", "Pitch Spr", "Scan", "Speed", "Density",
                                              "Shape", "Jitter", "Grains", "DS 8", "DS 9", "DS 10" };
/* 055h: Tiefe je Ziel k (0…13): 0…7 in amt, 8…13 in amt2 (Offsets von amt bleiben fuer die Tests) */
#define AMT(s, L, t, k) (*((k) < 8u ? &(s)->amt[L][t][k] : (k) < 16u ? &(s)->amt2[L][t][(k) - 8u] : (k) < 24u ? &(s)->amt3[L][t][(k) - 16u] : (k) < 32u ? &(s)->amt4[L][t][(k) - 24u] : &(s)->amt5[L][t][((k) - 32u) & 1u]))
static inline int has_mod(volatile ls_t *s, uint32_t t, uint32_t k) {
    return k < 8u ? (s->mask[t] >> k) & 1u : k < 16u ? (s->mask2[t] >> (k - 8u)) & 1u : k < 24u ? (s->mask3[t] >> (k - 16u)) & 1u : k < 32u ? (s->mask4[t] >> (k - 24u)) & 1u : (s->mask5[t] >> (k - 32u)) & 1u;
}
#define RATE_DEF 14u   /* 1 Hz */
#define MHZ_LO   50u
#define MHZ_HI   42000u
#define SYNC_DEF 5u    /* 1/4 */

/* ------------------------------------------------------------------ Formen */
/* −32768 … 32767; p = Phase 0 … 65535 */
int32_t lfo_sine(uint32_t p) {
    int32_t a = p < 32768u ? (int32_t)p : (int32_t)p - 32768, h = (a * (32768 - a)) >> 13;
    h = (h * (25395 + ((7373 * h) >> 15))) >> 15;
    if (h > 32767) h = 32767;
    return p < 32768u ? h : -h;
}
static int16_t rnd16(volatile ls_t *s) { s->rnd = s->rnd * 1664525u + 1013904223u; return (int16_t)(s->rnd >> 16); }

int32_t lfo_shape(uint32_t form, uint32_t p, int32_t r0, int32_t r1) {
    switch (form) {
    case 0: return lfo_sine(p);
    case 1: return p < 32768u ? -32768 + 2 * (int32_t)p : 32767 - 2 * ((int32_t)p - 32768);   /* Dreieck, startet unten */
    case 2: return (int32_t)p - 32768;
    case 3: return 32767 - (int32_t)p;
    case 4: return p < 32768u ? 32767 : -32768;
    case 5: return r1;
    case 6: {                                             /* Drift: weich (smoothstep) von r0 nach r1 */
        int32_t x = (int32_t)(p >> 1);                    /* Q15 */
        int32_t sm = (int32_t)(((int64_t)x * x >> 15) * (3 * 32768 - 2 * x) >> 15);   /* 0…32768 */
        return r0 + (int32_t)(((int64_t)(r1 - r0) * sm) >> 15);
    }
    }
    return 0;
}

/* ------------------------------------------------------------------ Zustand */
static volatile ls_t *st(void) {
    volatile lfo_t *l = LFO;
    if (l->magic != LFO_MAGIC || !l->ready) return 0;
    volatile ls_t *s = (volatile ls_t *)l->st;
    return (s && s->magic == LS_MAGIC) ? s : 0;
}
static void defaults(volatile ls_t *s) {
    for (uint32_t L = 0; L < LFO_N; L++) {
        s->form[L] = 0; s->rate[L] = RATE_DEF; s->sync[L] = 0; s->restart[L] = 1; s->mhz[L] = 0;
        s->ph[L] = 0; s->val[L] = 0; s->r0[L] = 0; s->r1[L] = 0;
        for (uint32_t t = 0; t < 8u; t++) for (uint32_t k = 0; k < TGT_N; k++) AMT(s, L, t, k) = 0;
        s->mod_to[L] = 0; s->mod_amt[L] = 0; s->pol[L] = 0;
    }
    for (uint32_t t = 0; t < 8u; t++) { s->mask[t] = 0; s->mask2[t] = 0; s->mask3[t] = 0; s->mask4[t] = 0; s->mask5[t] = 0; s->dsm[t] = 0; for (uint32_t i = 0; i < DS_SLOTS; i++) DSP(s, t, i) = 0; }
    LFO->any = 0;
    s->sel = 0; s->view_t = 8u; s->foc = 0; s->chg = 0; s->first_t = 8u; s->prev_sel = 0;
}
static void recalc(volatile ls_t *s);
/* 055g: beim Start (sl_init). lfo_t liegt ausserhalb des .bss der Firmware (0x1FFF370C…0x1FFF869C) und ueberlebt einen
 * Software-Neustart (Flash, Absturz-Faenger); der alte Heap-Zeiger zeigte dann in fremden Speicher (am Geraet: Text ab ls_t+1016). */
void lfo_reset(void) {
    volatile lfo_t *l = LFO;
    l->magic = 0; l->st = 0; l->page = 0; l->ready = 0; l->any = 0; l->r7 = 0;
}
/* Hauptschleife bzw. Lade-Pfad (nie Audio) */
volatile ls_t *lfo_state(void) {
    volatile lfo_t *l = LFO;
    volatile ls_t *s = st();
    if (s) return s;
    if (l->magic != LFO_MAGIC) { l->st = 0; l->page = 0; l->calls = 0; l->modded = 0; l->ready = 0; l->any = 0; l->magic = LFO_MAGIC; }
    s = (volatile ls_t *)HEAP_ALLOC(sizeof(ls_t));
    if (!s) return 0;
    for (uint32_t i = 0; i < sizeof(ls_t); i++) ((volatile uint8_t *)s)[i] = 0;
    defaults(s);
    s->rnd = 0x2545F491u; s->bpm10 = 1200u; s->last_ms = MILLIS();
    recalc(s);
    s->magic = LS_MAGIC;
    l->st = (uint32_t)(uintptr_t)s;
    l->ready = 1;
    return s;
}
volatile uint32_t *sv_dirty_flag(void);                /* slview.c: engines.cfg im Workspace neu schreiben (sl_poll, 1,5 s Ruhe) */
static void lfo_dirty(void) { volatile uint32_t *d = sv_dirty_flag(); if (d) *d = 1u; }   /* 15.12.: LFO-Aenderungen gingen ohne Projekt-Save verloren */
static void remask(volatile ls_t *s) {
    uint32_t any = 0;
    for (uint32_t t = 0; t < 8u; t++) {
        uint32_t m = 0, m5 = 0;
        for (uint32_t L = 0; L < LFO_N; L++) for (uint32_t k = 0; k < TGT_N; k++) if (AMT(s, L, t, k)) { if (k < 32u) m |= 1u << k; else m5 |= 1u << (k - 32u); }
        s->mask[t] = (uint8_t)m; s->mask2[t] = (uint8_t)(m >> 8); s->mask3[t] = (uint8_t)(m >> 16); s->mask4[t] = (uint8_t)(m >> 24); s->mask5[t] = (uint8_t)m5;
        any |= m | m5;
    }
    LFO->any = any;
}

/* 055i: freie Rate in mHz: feiner Wert, sonst Tabellenstufe */
static uint32_t rate_mhz(volatile ls_t *s, uint32_t L) {
    uint32_t m = s->mhz[L];
    if (m >= MHZ_LO && m <= MHZ_HI) return m;
    return RATE_MHZ_LO[s->rate[L] < RATE_N ? s->rate[L] : RATE_DEF];
}
static uint32_t rate_idx(uint32_t m) { uint32_t i = 0; while (i + 1u < RATE_N && RATE_MHZ_LO[i + 1u] <= m) i++; return i; }
/* Periode in µs */
static uint32_t period_us(volatile ls_t *s, uint32_t L) {
    if (s->sync[L]) {
        uint32_t b = s->bpm10 >= 200u && s->bpm10 <= 4000u ? s->bpm10 : 1200u;          /* 20 … 400 BPM */
        return (uint32_t)SYNC_TICKS[s->sync[L] - 1u < SYNC_N ? s->sync[L] - 1u : SYNC_DEF] * 625000u / b * 10u;   /* ticks/96 · 60 s/BPM, ≤ 1,92e9 */
    }
    return 1000000000u / rate_mhz(s, L);
}

/* 2^32 · 1000 / per (64/32 ohne libgcc, nur Hauptschleife) */
static uint32_t inc_ms(uint32_t per) {
    if (per < 1000u) per = 1000u;
    uint64_t num = (uint64_t)1000u << 32; uint64_t q = 0, r = 0;
    for (int i = 63; i >= 0; i--) { r = (r << 1) | ((num >> i) & 1u); if (r >= per) { r -= per; q |= (uint64_t)1 << i; } }
    return q > 0xFFFFFFFFu ? 0xFFFFFFFFu : (uint32_t)q;
}
static void recalc(volatile ls_t *s) { for (uint32_t L = 0; L < LFO_N; L++) s->inc[L] = inc_ms(period_us(s, L)); }

/* 055b: LFO → LFO. Faktor fuer die Rate von L in Q14: 2^x, x = Σ amt·val der Quellen mit Ziel L, 100 % = ±2 Oktaven,
 * Summe auf ±2 Oktaven begrenzt. Tabelle 2^x fuer x = −2 … +2 in halben Oktaven, dazwischen linear (≤ 2 % Abweichung). */
static const uint32_t EXP2_Q14[9] = { 4096, 5793, 8192, 11585, 16384, 23170, 32768, 46341, 65536 };
static uint32_t exp2_fac(int32_t e) {
    if (!e) return 16384u;
    int32_t x = e / 50;                                   /* 100 % · Wert 1 = 65536 = 2 Oktaven */
    if (x > 65536) x = 65536;
    if (x < -65536) x = -65536;
    uint32_t u = (uint32_t)(x + 65536), i = u >> 14, fr = u & 16383u;
    if (i >= 8u) return EXP2_Q14[8];
    return EXP2_Q14[i] + (((EXP2_Q14[i + 1u] - EXP2_Q14[i]) * fr) >> 14);
}
/* Summe je Ziel in einem Durchgang ueber die Quellen (|e| ≤ 7·100·32768 < 2^25); 0 = keine Modulation */
static uint32_t mod_sums(volatile ls_t *s, int32_t *e) {
    uint32_t m = 0;
    for (uint32_t L = 0; L < LFO_N; L++) e[L] = 0;
    for (uint32_t S = 0; S < LFO_N; S++) {
        uint32_t T = s->mod_to[S];
        if (T - 1u < LFO_N && T - 1u != S && s->mod_amt[S]) { e[T - 1u] += s->mod_amt[S] * s->val[S]; m |= 1u << (T - 1u); }
    }
    return m;
}
uint32_t lfo_rate_fac(volatile ls_t *s, uint32_t L) { int32_t e[LFO_N]; mod_sums(s, e); return L < LFO_N ? exp2_fac(e[L]) : 16384u; }

/* Phasen vorruecken (nur Audio-Pfad, lfo_read) */
static void advance(volatile ls_t *s, uint32_t now) {
    if (s->reset_req) {                                   /* Transport-Start: Phasen mit Restart = Play zuruecksetzen */
        for (uint32_t L = 0; L < LFO_N; L++) if (s->restart[L]) { s->ph[L] = 0; s->r0[L] = s->r1[L]; s->r1[L] = rnd16(s); s->wrap_ms[L] = now; }
        s->reset_req = 0; s->last_ms = now;
    }
    if (s->sync_mask) {                                   /* Paste: Phase uebernehmen → laufen deckungsgleich */
        uint32_t m = s->sync_mask, src = s->sync_src < LFO_N ? s->sync_src : 0u;
        for (uint32_t L = 0; L < LFO_N; L++) if ((m & (1u << L)) && L != src) {
            s->ph[L] = s->ph[src]; s->r0[L] = s->r0[src]; s->r1[L] = s->r1[src]; s->val[L] = s->val[src]; s->wrap_ms[L] = s->wrap_ms[src];
        }
        s->sync_mask = 0;
    }
    uint32_t dt = now - s->last_ms;
    if (!dt) return;
    if (dt > 1000u) dt = 1000u;
    s->last_ms = now;
    int32_t e[LFO_N];                                     /* 055b: LFO → LFO (Werte des letzten Schritts) */
    uint32_t mm = mod_sums(s, e);
    for (uint32_t L = 0; L < LFO_N; L++) {
        uint64_t d = (uint64_t)s->inc[L] * dt;            /* ≤ 1,8e11 */
        if (mm & (1u << L)) d = (d * exp2_fac(e[L])) >> 14;   /* Faktor ≤ 4 (Q14) → ≤ 1,2e16 */
        uint32_t o = s->ph[L], n = o + (uint32_t)d;       /* mod 2^32 = Phase mod Periode */
        if (n < o || d >= 0x80000000u) { s->r0[L] = s->r1[L]; s->r1[L] = rnd16(s); s->wrap_ms[L] = now; }   /* neue Periode */
        s->ph[L] = n;
        s->val[L] = lfo_shape(s->form[L], n >> 16, s->r0[L], s->r1[L]);
    }
}

/* Slot → Spur und Index: Bereich je Spurknoten (node+4 … node+4+13·16) */
static int slot_of(volatile uint8_t *slot, uint32_t *t, uint32_t *idx) {
    uint32_t a = (uint32_t)(uintptr_t)slot;
    for (uint32_t k = 0; k < 8u; k++) {
        uint32_t n = SL_NODE(k);
        if (!n || a < n + 4u || a >= n + 4u + 13u * 16u || ((a - n - 4u) & 15u)) continue;
        *t = k; *idx = (a - n - 4u) >> 4;
        return 1;
    }
    return 0;
}

/* Aenderung des Ergebnisses: Summe der LFOs, skaliert auf den halben Bereich des Slots */
int32_t lfo_apply(volatile ls_t *s, uint32_t t, uint32_t idx, int32_t base, int32_t lo, int32_t hi) {
    if (idx == 1u) {
        if (base == 0) return 0;                          /* Filter aus: nicht anfassen */
        if (base > 0 && lo < 1) lo = 1;                   /* Tiefpass bleibt Tiefpass */
        if (base < 0 && hi > -1) hi = -1;                 /* Hochpass bleibt Hochpass */
    }
    int32_t m = 0;                                        /* |m| ≤ 8·100·32768 < 2^25 */
    for (uint32_t L = 0; L < LFO_N; L++) {
        int32_t a = AMT(s, L, t, idx);
        if (a) { int32_t v = s->val[L]; if (s->pol[L]) v = (v + 32768) >> 1; m += a * v; }   /* 055d: Uni 0…+1 */
    }
    int32_t range = idx == 5u ? 1200 : (hi - lo) / 2;     /* Note in Cent: 100 % = ±12 Halbtoene */
    int32_t v = base + (int32_t)(((int64_t)(m / 100) * range) >> 15);
    if (v < lo) v = lo;
    if (v > hi) v = hi;
    return v;
}

__attribute__((used, section(".text.entry_lfo")))
int lfo_read(volatile uint8_t *slot, int16_t *out) {
    volatile lfo_t *l = LFO;
    if (!l->any) return READ_DIRTY(slot, out);            /* Schnellweg: keine Tiefe gesetzt */
    volatile ls_t *s = st();
    uint32_t t, idx;
    if (!s || !slot_of(slot, &t, &idx) || idx >= SLOT_N || !(s->mask[t] & (1u << idx)))
        return READ_DIRTY(slot, out);
    l->calls++;
    advance(s, MILLIS());
    slot[0xE] = 1;                                        /* jedes Mal neu verrechnen lassen */
    READ_DIRTY(slot, out);
    *out = (int16_t)lfo_apply(s, t, idx, *out, *(volatile int16_t *)(slot + 8), *(volatile int16_t *)(slot + 0xA));
    l->modded++;
    return 1;
}

/* ------------------------------------------------------------------ 055h: Seite 2 der Ziele
 * Start/End/Attack/Decay (Spur-Slots 8…11) liest TrackNode_trigger 0x166F4 nur beim Anschlag mit ParamSlot_value 0x14658
 * (bl 0x1676C, 0x16798, 0x16834, 0x1685E) → lfo_trig_value: Wert des LFO im Moment des Anschlags.
 * Pan/Delay/Reverb stehen im Mixer: AudioMixer_updateGains 0x15308 (vtable 0x9BEA0 +0x0C, je Audioblock wie
 * TrackNode_updateParams) rechnet Kanal t nur neu, wenn dessen Slot dirty ist (+0x0E). lfo_mix_gains setzt dirty fuer
 * modulierte Kanaele (und einmal nach dem Abschalten, damit der Grundwert zurueckkommt) und merkt sich den Mixer;
 * die bl ParamSlot_value fuer Pan (0x153BC) und Sends (0x15462) gehen auf lfo_mix_value.
 * Kanal-Slots: Mixer + 0x200 + t·0x40: +0x00 Pegel, +0x10 Pan (−10000…10000), +0x20 Delay, +0x30 Reverb (0…10000). */
#define PARAM_VALUE ((int32_t (*)(volatile uint8_t *))0x00014659u)
#define MIX_GAINS   ((void (*)(uint32_t))0x00015309u)
int32_t lfo_trig_value(volatile uint8_t *slot) {
    int32_t v = PARAM_VALUE(slot);
    if (!LFO->any) return v;
    volatile ls_t *s = st();
    uint32_t t, idx;
    if (!s || !slot_of(slot, &t, &idx) || idx < 8u || idx > 11u || !has_mod(s, t, idx + 2u)) return v;
    return lfo_apply(s, t, idx + 2u, v, *(volatile int16_t *)(slot + 8), *(volatile int16_t *)(slot + 0xA));
}
static uint32_t mix_bits(volatile ls_t *s) {
    uint32_t m = 0;
    for (uint32_t t = 0; t < 8u; t++) if (((s->mask[t] >> 7) & 1u) || (s->mask2[t] & 3u)) m |= 1u << t;
    return m;
}
void lfo_mix_gains(uint32_t mx) {
    volatile ls_t *s = st();
    uint32_t n = R32(mx + 8u);
    if (s && n >= 8u && n <= 16u) {
        uint32_t cur = LFO->any ? mix_bits(s) : 0u, d = cur | s->mix_prev;
        if (cur) advance(s, MILLIS());
        for (uint32_t t = 0; t < 8u; t++) {
            if (!((d >> t) & 1u)) continue;
            uint32_t c = mx + 0x200u + t * 0x40u;
            *(volatile uint8_t *)(c + 0x1Eu) = 1; *(volatile uint8_t *)(c + 0x2Eu) = 1; *(volatile uint8_t *)(c + 0x3Eu) = 1;
        }
        s->mix_prev = (uint8_t)cur; s->mix = mx;
        MIX_GAINS(mx);
        s->mix = 0;
        return;
    }
    MIX_GAINS(mx);
}
int32_t lfo_mix_value(volatile uint8_t *slot) {
    int32_t v = PARAM_VALUE(slot);
    volatile ls_t *s;
    if (!LFO->any || !(s = st()) || !s->mix) return v;
    uint32_t o = (uint32_t)(uintptr_t)slot - s->mix - 0x200u, t = o >> 6, kind = (o >> 4) & 3u;
    if (o >= 8u * 0x40u || (o & 15u) || !kind || !has_mod(s, t, 6u + kind)) return v;
    return lfo_apply(s, t, 6u + kind, v, *(volatile int16_t *)(slot + 8), *(volatile int16_t *)(slot + 0xA));
}

/* 055i: DS-Modell der Spur t (Sample der Stimme im SDRAM mit DS-Signatur), sonst −1 */
/* 055k: DS-Ziele (Nutzer 07.12.): Die Seite DS zeigt nur Parameter, die per Shift + Drehen in der DS-Ansicht zugewiesen
 * sind. Je Spur bis 7 Plaetze (Ziele 14…20), nach Parameter sortiert; Tiefen je LFO in amt[] wie alle Ziele.
 * 20.12. F19 (Nutzer): Ziele mit Tiefe 0 bleiben stehen; weg nur per Shift + Drehen auf der LFO-Seite („Delete“, del_turn).
 * ds_compact schliesst nur die Luecken – beim Oeffnen der LFO-Seite und beim Zuweisen, nie waehrend auf der Seite gedreht
 * wird (kein anderes Feld unter dem Finger). */
static int32_t ds_slot_par(volatile ls_t *s, uint32_t t, uint32_t i) { return (t < 8u && i < DS_SLOTS && DSP(s, t, i)) ? (int32_t)DSP(s, t, i) - 1 : -1; }
/* Ziel → DS-Platz (−1 = kein DS-Ziel) */
static int32_t ds_idx(uint32_t sl) { return sl >= TGT_DS && sl < TGT_GR ? (int32_t)(sl - TGT_DS) : sl >= 31u && sl < 34u ? (int32_t)(sl - 31u + 7u) : -1; }
static int is_gr_tgt(uint32_t sl) { return sl >= TGT_GR && sl < 31u; }
static uint32_t ds_n(volatile ls_t *s, uint32_t t) {
    uint32_t n = 0;
    if (t < 8u) for (uint32_t i = 0; i < DS_SLOTS; i++) if (DSP(s, t, i)) n++;
    return n;
}
static void ds_compact(volatile ls_t *s, uint32_t t) {
    uint32_t j = 0;
    for (uint32_t i = 0; i < DS_SLOTS; i++) {
        if (!DSP(s, t, i)) continue;
        if (j != i) { DSP(s, t, j) = DSP(s, t, i); for (uint32_t L = 0; L < LFO_N; L++) AMT(s, L, t, DS_ID(j)) = AMT(s, L, t, DS_ID(i)); }
        j++;
    }
    for (uint32_t i = j; i < DS_SLOTS; i++) { DSP(s, t, i) = 0; for (uint32_t L = 0; L < LFO_N; L++) AMT(s, L, t, DS_ID(i)) = 0; }
    if (!j) s->dsm[t] = 0;
}
static void ds_compact_all(volatile ls_t *s) { for (uint32_t t = 0; t < 8u; t++) ds_compact(s, t); remask(s); }

/* 055i/k: aus ds_voice_update je Block (Audio): belegte Plaetze verschieben ihren Parameter (0…255, ±halber Bereich) */
void ds_lfo_par(uint32_t node, ds_par_t *p) {
    if (!LFO->any) return;
    volatile ls_t *s = st();
    if (!s) return;
    uint32_t t = 0;
    while (t < 8u && SL_NODE(t) != node) t++;
    if (t >= 8u || s->dsm[t] != (uint32_t)p->model + 1u || (!s->mask3[t] && !(s->mask2[t] & 0xC0u) && !(s->mask4[t] & 0x80u) && !s->mask5[t])) return;
    advance(s, MILLIS());
    uint32_t nk = ds_edit_count(p->model);
    for (uint32_t i = 0; i < DS_SLOTS; i++) {
        int32_t k = ds_slot_par(s, t, i);
        if (k < 0 || (uint32_t)k >= nk || !has_mod(s, t, DS_ID(i))) continue;
        int32_t v = lfo_apply(s, t, DS_ID(i), (int32_t)ds_edit_get(p, (uint32_t)k), 0, 255);
        ds_edit_set(p, (uint32_t)k, (uint32_t)v);
    }
}

/* 0.3: aus gr_update je Block (Audio): Granular-Ziel k (0…6) der Spur t, Wert base im Bereich lo…hi */
int32_t lfo_gr(uint32_t t, uint32_t k, int32_t base, int32_t lo, int32_t hi) {
    if (!LFO->any || t >= 8u || k >= GR_TGT_N) return base;
    volatile ls_t *s = st();
    if (!s || !has_mod(s, t, GR_ID(k))) return base;
    advance(s, MILLIS());
    return lfo_apply(s, t, GR_ID(k), base, lo, hi);
}
/* 0.3: Spur spielt Granular (Seite „Grain“ statt DS) */
int sl_is_granular(int32_t m) __attribute__((weak));
static int gr_track(uint32_t t) {
#ifdef HOST_TEST
    (void)t; return 0;
#else
    return t < 8u && sl_is_granular && R32(0x1FFF9800u) == 0x511CE021u && sl_is_granular((int32_t)R32(0x1FFF9804u + 4u * t));
#endif
}

/* Hauptschleife: ohne Zuweisung ruft der Audio-Pfad advance nicht → Phasen hier weiterschieben (Seite laeuft live).
 * Mit Zuweisung schreibt nur lfo_read (ein Schreiber). */
#ifndef HOST_TEST
static inline uint32_t irq_off(void) { uint32_t p; __asm volatile("mrs %0, primask\n\tcpsid i" : "=r"(p) :: "memory"); return p; }
static inline void irq_on(uint32_t p) { __asm volatile("msr primask, %0" :: "r"(p) : "memory"); }
#else
static inline uint32_t irq_off(void) { return 0; }
static inline void irq_on(uint32_t p) { (void)p; }
#endif
/* 055d: Mit Zuweisung ruft lfo_read advance nur, solange Spuren rechnen (Stimme aktiv). Ruht der Audio-Pfad
 * (> IDLE_MS kein Schritt), schiebt die Hauptschleife – sonst friert die Kurve ein (Geraet 07.12.). Interrupts aus,
 * damit nie zwei Schreiber gleichzeitig. */
#define IDLE_MS 30u
void lfo_idle_advance(void) {
    volatile ls_t *s = st();
    if (!s) return;
    uint32_t now = MILLIS();
    if (LFO->any && now - s->last_ms < IDLE_MS) return;
    uint32_t pm = irq_off();
    advance(s, now);
    irq_on(pm);
}

/* slicer.c sl_transport: Start → Phasen-Reset (im Audio-Pfad ausgefuehrt) */
void lfo_transport(int playing) {
    volatile ls_t *s = st();
    if (s && playing) s->reset_req = 1;
}

/* ------------------------------------------------------------------ Shift + Drehen = Tiefe */
/* Knob → Param-Index ueber g_knobActions (oben 0x20001C2C / unten 0x20001C68, Objekt vtable 0x9DDA0, Byte +4) */
static const int8_t PARAM_SLOT[16] = { 0, 7, 1, 2, 3, 4, 5, 8, 9, -1, 10, 11, 6, 12, 13, -1 };   /* 055h: + Pan, Delay, Reverb, Start, End, Attack, Decay */
uint32_t sv_ui(void) __attribute__((weak));
uint32_t sv_cur_track(void) __attribute__((weak));
int sv_alt_focus(void) __attribute__((weak));
int sv_menu_on(void) __attribute__((weak));
int sv_shift(void) __attribute__((weak));
static void reset_field(volatile ls_t *s, uint32_t k, uint32_t shift);
#define TOAST(t)    do { if (*(const volatile uint32_t *)0x1FFF6CF8u == 0x1FFF42CCu) ((void (*)(uint32_t, const char *))0x0002A395u)(0x1FFF6CF8u, (t)); } while (0)

static uint32_t put_u(char *b, uint32_t n, uint32_t v) { char t[10]; uint32_t k = 0; do { t[k++] = (char)('0' + v % 10u); v /= 10u; } while (v && k < 10u); while (k) b[n++] = t[--k]; return n; }
static uint32_t put_s(char *b, uint32_t n, const char *s) { while (*s) b[n++] = *s++; return n; }
static uint32_t put_i(char *b, uint32_t n, int32_t v) { if (v > 0) b[n++] = '+'; if (v < 0) { b[n++] = '-'; v = -v; } return put_u(b, n, (uint32_t)v); }

#ifdef HOST_TEST
extern uint32_t host_sel_mask;
#define SEL_MASK    (host_sel_mask)
#else
#define SEL_MASK    (*(volatile uint32_t *)0x1FFF4518u)   /* gewaehlte Spuren, Bit t (slview.c, am Geraet bestaetigt) */
#endif
int um_multi_lfo(void) __attribute__((weak));   /* usbmenu.c: 0 Per Track, 1 Page LFO, 2 First Track, 3…10 = LFO 1…8, 11 Last LFO */
/* 16.12. (Nutzer): „Last LFO“ = Shift + Drehen nimmt ueberall den zuletzt auf der LFO-Seite gewaehlten LFO, auch bei einer Spur und auf den
 * DS-/Granular-Seiten. Alle anderen Werte gelten weiter nur fuer mehrere Spuren (Entscheidung 08.12.: eine Spur = ihr LFO). */
#define LAST_LFO()  (um_multi_lfo && um_multi_lfo() == 11)
static uint32_t home_lfo(volatile ls_t *s, uint32_t t) { return LAST_LFO() && s->sel < LFO_N ? (uint32_t)s->sel : t; }
/* Toast-Anfang „LFO3 “ bzw. „LFO3 > T1 “, wenn es nicht der LFO der Spur ist */
static uint32_t put_home(char *b, uint32_t L, uint32_t t) {
    uint32_t n = put_s(b, 0, "LFO"); n = put_u(b, n, L + 1u);
    if (L != t) { n = put_s(b, n, " > T"); n = put_u(b, n, t + 1u); }
    b[n++] = ' '; return n;
}

/* Hauptschleife: zuerst markierte Spur merken (die Firmware kennt nur die Maske, keine Reihenfolge) */
static void track_first(volatile ls_t *s) {
    uint32_t m = SEL_MASK & 0xFFu, p = s->prev_sel;
    if (m == p) return;
    if (!m) s->first_t = 8u;
    else if (!p || s->first_t >= 8u || !(m & (1u << s->first_t))) {
        uint32_t nw = p ? (m & ~p) : m; if (!nw) nw = m;          /* neu dazu (gleichzeitig: niedrigste), sonst niedrigste uebrige */
        uint32_t t = 0; while (!(nw & 1u)) { nw >>= 1; t++; }
        s->first_t = (uint8_t)t;
    }
    s->prev_sel = (uint8_t)m;
}

/* "3-8" bzw. "1,3,5-7" */
static uint32_t put_tracks(char *b, uint32_t n, uint32_t m) {
    uint32_t first = 1;
    for (uint32_t t = 0; t < 8u; t++) {
        if (!(m & (1u << t))) continue;
        uint32_t e = t; while (e + 1u < 8u && (m & (1u << (e + 1u)))) e++;
        if (!first) b[n++] = ',';
        first = 0;
        b[n++] = (char)('1' + t);
        if (e > t) { b[n++] = e == t + 1u ? ',' : '-'; b[n++] = (char)('1' + e); }
        t = e;
    }
    return n;
}

static int32_t knob_param(uint32_t knob, int alt) {
#ifdef HOST_TEST
    extern int32_t host_knob_param[2][16];
    return knob < 16u ? host_knob_param[alt ? 1 : 0][knob] : -1;
#else
    if (knob >= 15u) return -1;
    uint32_t o = R32((alt ? 0x20001C68u : 0x20001C2Cu) + 4u * knob);
    if (!RAM_OK(o) || R32(o) != 0x0009DDA0u) return -1;
    return *(volatile uint8_t *)(o + 4u);
#endif
}
int32_t lfo_knob_slot(uint32_t knob, int alt) {
    int32_t p = knob_param(knob, alt);
    return p >= 0 && p < 16 ? PARAM_SLOT[p] : -1;
}
/* 0.3: Granular-Spur in der Ansicht: Knob → Granular-Ziel (Knob 9 = Speed / unten Density, sonst ueber den Parameter:
 * 10 Position, 11 Size, 20 Spray, 17 Pitch Spray, 21 Scan – wie sv_chg_hook), sonst die normalen Ziele (Volume, Cutoff …) */
int32_t lfo_gr_knob_slot(uint32_t knob, int alt) {
    if (knob == 9u) return (int32_t)TGT_GR + (alt ? 6 : 5);
    if (knob == 10u) return -1;                           /* Grains / Direction: keine LFO-Ziele */
    switch (knob_param(knob, alt)) {
    case 10: return (int32_t)TGT_GR + 0; case 11: return (int32_t)TGT_GR + 1; case 20: return (int32_t)TGT_GR + 2;
    case 17: return (int32_t)TGT_GR + 3; case 21: return (int32_t)TGT_GR + 4;
    case 16: case 18: case 19: return -1;                 /* Window; frueher eigener LFO */
    default: return lfo_knob_slot(knob, alt);
    }
}

int lfo_page_open(void);
static int step_of(int delta) { int a = delta < 0 ? -delta : delta; return a >= 3 ? 5 : 1; }

/* aus sv_knob_hook: Shift gehalten, kein Menue → Tiefe des LFO der aktuellen Spur. 1 = verbraucht. */
int lfo_knob(uint32_t ui, uint32_t knob, int delta) {
    if (!delta || !RAM_OK(ui) || !*(volatile uint8_t *)(ui + 0x18u)) return 0;
    if (lfo_page_open() || (sv_menu_on && sv_menu_on())) return 0;
    uint32_t m = SEL_MASK & 0xFFu;
    if (!m) {                                             /* keine Spur gewaehlt → aktuelle Spur */
        uint32_t t = sv_cur_track ? sv_cur_track() : 8u;
        if (t >= 8u) return 0;
        m = 1u << t;
    }
    uint32_t lo = 0; while (!(m & (1u << lo))) lo++;
    int alt = sv_alt_focus ? sv_alt_focus() : 0;
    int32_t k = gr_track(lo) ? lfo_gr_knob_slot(knob, alt) : lfo_knob_slot(knob, alt);
    if (k < 0) return 0;                                  /* kein LFO-Ziel: Shift + Drehen bleibt Original */
    if (is_gr_tgt((uint32_t)k)) { for (uint32_t t = 0; t < 8u; t++) if (((m >> t) & 1u) && !gr_track(t)) m &= ~(1u << t); }   /* Grain-Ziele nur auf Granular-Spuren */
    volatile ls_t *s = lfo_state();
    if (!s) return 0;
    track_first(s);
    int multi = (m & (m - 1u)) != 0u, mode = LAST_LFO() ? 1 : (multi && um_multi_lfo) ? um_multi_lfo() : 0;   /* eine Spur: ihr LFO, ausser Last LFO */
    int32_t src = mode == 1 ? (int32_t)s->sel : mode == 2 ? (s->first_t < 8u && (m & (1u << s->first_t)) ? (int32_t)s->first_t : (int32_t)lo)
                : mode >= 3 && mode <= 10 ? mode - 3 : -1;   /* −1 = Per Track: jede Spur ihr LFO */
    int32_t d = (delta > 0 ? 1 : -1) * step_of(delta), shown = 0;
    for (uint32_t t = 0; t < 8u; t++) {                   /* relativ wie Bulk-Drehen der Play */
        if (!(m & (1u << t))) continue;
        uint32_t L = src < 0 ? t : (uint32_t)src;
        int32_t a = AMT(s, L, t, (uint32_t)k) + d;
        a = a < -100 ? -100 : a > 100 ? 100 : a;
        AMT(s, L, t, (uint32_t)k) = (int8_t)a;
        if (t == lo) shown = a;
    }
    remask(s); s->chg = 1; lfo_dirty();
    char *b = (char *)s->toast; uint32_t n = 0;
    n = put_s(b, n, "LFO");
    if (src < 0) { if (multi) b[n++] = ' '; n = put_tracks(b, n, m); }
    else { n = put_u(b, n, (uint32_t)src + 1u); if (multi || (uint32_t)src != lo) { n = put_s(b, n, " > T"); n = put_tracks(b, n, m); } }
    b[n++] = ' ';
    n = put_s(b, n, SLOT_NAME[k]); b[n++] = ' ';
    n = shown ? put_i(b, n, shown) : put_s(b, n, "Off");
    b[n] = 0;
    TOAST(b);
    return 1;
}

/* ------------------------------------------------------------------ engines.cfg: Ln=form,rate,sync,restart  An=t:s:amt,… */
void lfo_cfg_reset(void) {
    volatile ls_t *s = lfo_state();
    if (!s) return;
    uint8_t sel = s->sel;
    defaults(s); s->sel = sel;
}
uint32_t lfo_cfg_write(char *b, uint32_t n, uint32_t max) {
    volatile ls_t *s = st();
    if (!s) return n;
    for (uint32_t t = 0; t < 8u && n + 32u < max; t++) {   /* 055k: Dt=Modell,Parameter… (vor den An=, Plaetze 0…6) */
        if (!s->dsm[t] || !ds_n(s, t)) continue;
        b[n++] = 'D'; b[n++] = (char)('1' + t); b[n++] = '='; n = put_u(b, n, s->dsm[t] - 1u);
        for (uint32_t i = 0; i < DS_SLOTS; i++) { b[n++] = ','; n = put_u(b, n, DSP(s, t, i)); }
        b[n++] = '\n';
    }
    for (uint32_t L = 0; L < LFO_N && n + 32u < max; L++) {
        uint32_t fine = s->mhz[L] && s->mhz[L] != RATE_MHZ_LO[s->rate[L] < RATE_N ? s->rate[L] : RATE_DEF];
        if (s->form[L] || s->rate[L] != RATE_DEF || s->sync[L] || s->restart[L] != 1u || s->mod_to[L] || s->mod_amt[L] || s->pol[L] || fine) {
            b[n++] = 'L'; b[n++] = (char)('1' + L); b[n++] = '=';
            n = put_u(b, n, s->form[L]); b[n++] = ','; n = put_u(b, n, s->rate[L]); b[n++] = ',';
            n = put_u(b, n, s->sync[L]); b[n++] = ','; n = put_u(b, n, s->restart[L]);
            if (s->mod_to[L] || s->mod_amt[L] || s->pol[L]) {   /* 055b: ,Ziel,Staerke (aeltere Dateien ohne) */
                b[n++] = ','; n = put_u(b, n, s->mod_to[L]); b[n++] = ',';
                int32_t a = s->mod_amt[L]; if (a < 0) { b[n++] = '-'; a = -a; }
                n = put_u(b, n, (uint32_t)a);
                if (s->pol[L]) { b[n++] = ','; b[n++] = '1'; }   /* 055d: ,Uni */
            }
            b[n++] = '\n';
            if (fine) { b[n++] = 'R'; b[n++] = (char)('1' + L); b[n++] = '='; n = put_u(b, n, s->mhz[L]); b[n++] = '\n'; }   /* 055i */
        }
        uint32_t any = 0;
        for (uint32_t t = 0; t < 8u; t++) for (uint32_t k = 0; k < TGT_N; k++) {
            int32_t a = AMT(s, L, t, k);
            if (!a || n + 16u >= max) continue;
            if (!any) { b[n++] = 'A'; b[n++] = (char)('1' + L); b[n++] = '='; any = 1; }
            else b[n++] = ',';
            n = put_u(b, n, t); b[n++] = ':'; n = put_u(b, n, k); b[n++] = ':';
            if (a < 0) { b[n++] = '-'; a = -a; }
            n = put_u(b, n, (uint32_t)a);
        }
        if (any) b[n++] = '\n';
    }
    return n;
}
static uint32_t rd_u(const char *b, uint32_t *q, uint32_t e, int32_t *v) {
    int neg = 0; int32_t x = 0; uint32_t d = 0;
    if (*q < e && b[*q] == '-') { neg = 1; (*q)++; }
    while (*q < e && b[*q] >= '0' && b[*q] <= '9' && d < 6u) { x = x * 10 + (b[(*q)++] - '0'); d++; }
    *v = neg ? -x : x;
    return d;
}
/* eine Zeile (ohne \n); 1 = gehoert dem LFO */
int lfo_cfg_line(const char *b, uint32_t len) {
    if (len < 4u || (b[0] != 'L' && b[0] != 'A' && b[0] != 'R' && b[0] != 'D') || b[1] < '1' || b[1] > '8' || b[2] != '=') return 0;
    volatile ls_t *s = lfo_state();
    if (!s) return 1;
    uint32_t L = (uint32_t)(b[1] - '1'), q = 3u;
    int32_t v[7];
    v[0] = v[1] = v[2] = v[3] = v[4] = v[5] = v[6] = 0;
    if (b[0] == 'D') {                                    /* 055k: Dt=Modell,p0…p6 (Parameter + 1, 0 = frei) */
        uint32_t t = L; int32_t x;
        if (!rd_u(b, &q, len, &x) || x < 0 || x > 30) return 1;
        s->dsm[t] = (uint8_t)(x + 1);
        for (uint32_t i = 0; i < DS_SLOTS; i++) {   /* 15.12.: bis 10 Plaetze (aeltere Dateien 7) */
            DSP(s, t, i) = 0;
            if (q < len && b[q] == ',') { q++; if (rd_u(b, &q, len, &x) && x >= 0 && x <= (int32_t)DS_EDIT_MAX) DSP(s, t, i) = (uint8_t)x; }
        }
        return 1;
    }
    if (b[0] == 'R') {                                    /* 055i: Rn=mHz (feine freie Rate, nach Ln=) */
        if (rd_u(b, &q, len, &v[0]) && q == len && v[0] >= (int32_t)MHZ_LO && v[0] <= (int32_t)MHZ_HI) {
            s->mhz[L] = (uint16_t)v[0]; s->rate[L] = (uint8_t)rate_idx((uint32_t)v[0]);
        }
        return 1;
    }
    if (b[0] == 'L') {
        uint32_t i = 0;
        for (; i < 7u; i++) { if (!rd_u(b, &q, len, &v[i])) return 1; if (q == len) break; if (b[q] != ',') return 1; q++; }
        if (i < 3u || i == 4u || q != len) return 1;      /* 4 Werte (054), 6 (055b: + Mod-Ziel, -Staerke), 7 (055d: + Uni) */
        s->pol[L] = (uint8_t)(v[6] ? 1 : 0);
        s->mod_to[L] = (uint8_t)(v[4] >= 1 && v[4] <= 8 && v[4] != (int32_t)L + 1 ? v[4] : 0);
        s->mod_amt[L] = (int8_t)(v[5] < -100 ? -100 : v[5] > 100 ? 100 : v[5]);
        s->form[L] = (uint8_t)(v[0] >= 0 && v[0] < (int32_t)FORM_N ? v[0] : 0);
        s->rate[L] = (uint8_t)(v[1] >= 0 && v[1] < (int32_t)RATE_N ? v[1] : (int32_t)RATE_DEF);
        s->mhz[L] = 0;
        s->sync[L] = (uint8_t)(v[2] >= 0 && v[2] <= (int32_t)SYNC_N ? v[2] : 0);
        s->restart[L] = (uint8_t)(v[3] ? 1 : 0);
        return 1;
    }
    while (q < len) {
        if (!rd_u(b, &q, len, &v[0]) || q >= len || b[q++] != ':') break;
        if (!rd_u(b, &q, len, &v[1]) || q >= len || b[q++] != ':') break;
        if (!rd_u(b, &q, len, &v[2])) break;
        if (v[0] >= 0 && v[0] < 8 && v[1] >= 0 && v[1] < (int32_t)TGT_N)
            AMT(s, L, (uint32_t)v[0], (uint32_t)v[1]) = (int8_t)(v[2] < -100 ? -100 : v[2] > 100 ? 100 : v[2]);
        if (q < len && b[q] == ',') q++; else break;
    }
    remask(s);
    return 1;
}

/* ------------------------------------------------------------------ Seite "LFO" (Technik wie 047/nm.c)
 * Leeres Untermenue im Hauptmenue; ist es offen, verdeckt ein eigenes Widget die leere Liste.
 * Knob-Raster wie die DS-Seite (Knob k = Spalte k%5, Reihe k/5):
 *   Reihe 1: LFO | Form | Rate | Sync | Restart          (Kurve live darunter)
 *   Reihe 2: Volume | Cutoff | Reso | Drive | Bits       (Tiefe auf der gezeigten Spur)
 *   Reihe 3: Note | Fine | Track | Mod To | Rate Mod (055b: LFO → LFO)
 * 055b: Seite als Reiter hinter FX: Fokus unten (FX) + Taste links unten → LFO; dort Taste links oben oder Back → zurueck.
 * Eigener Menue-Knoten ohne Eintrag im Hauptmenue (MenuItem_ctor mit item == parent, wie die Wurzel), geoeffnet mit
 * FUN_00032D70(ctl, Knoten) (dasselbe wie die Menue-Taste mit der Wurzel), geschlossen mit FUN_00032DBC(ctl).
 * Copy-Taste = Copy, Shift + Copy = Paste, lang (0,7 s) = an alle.
 */
#define MGR          0x1FFF42CCu
#define MGR_VT       0x0009AA1Cu
#define MENU_VT      0x000A97E0u
#define ITEM_VT      0x000A4928u
#define MENU_ADD     ((void *(*)(void *, void *, const char *, uint32_t, uint32_t))0x0003350Du)
#define CO_BEGIN()   ((void (*)(void))0x00000809u)()
#define CO_END()     ((void (*)(void))0x00000829u)()
#define CMD_DLSTART() ((void (*)(void))0x00000DD5u)()
#define CMD_TEXT(x, y, f, o, s) ((void (*)(uint32_t, int32_t, uint32_t, int32_t, const char *))0x00000C71u)((x), (y), (f), (o), (s))
#define DL_COLOR(c)  ((void (*)(uint32_t))0x00000971u)(c)
#define DL_V2F(x, y) ((void (*)(uint32_t, uint32_t))0x00000991u)((x), (y))
#define DL_BEGIN(p)  ((void (*)(uint32_t))0x00000B9Du)(p)
#define DL_END()     ((void (*)(void))0x00000BBDu)()
#define DL_LINEW(w)  ((void (*)(uint32_t))0x00000B25u)(w)
#define DL_POINTSZ(w) ((void (*)(uint32_t))0x00000B05u)(w)
#define P_POINTS 2u
#define P_LINES 3u
#define P_STRIP 4u
#define OPT_CENTER  0x600
#define OPT_CENTERY 0x400
#define OPT_RIGHTX  0x800
#define LP_MAGIC 0x1F0A0572u
#define LP_FRAME_MS 40u
#define FX0 24u               /* wie DS-Seite: links Platz fuer die Tasten-Reiter */
#define FW  59u
#define R1Y 28u
#define PG_X 160u             /* 055h: Seitenpunkte */
#define PG_Y 21u
#define PG_NY 9u
#define PG_GAP 10u
#define R2Y 132u
#define R3Y 178u
#define CX0 30u               /* Kurve */
#define CX1 266u
#define CY  97u
#define CAMP 22u
#define NPTS 118u             /* 055d: doppelt so viele Punkte, 1/16 Pixel */
#define FILL_DX 3u            /* Flaeche unter der Kurve: senkrechte Striche */
#define MX0 277u              /* 8 Mini-Anzeigen (alle LFOs live) */
#define MDX 5u
#define C_ACC   0x3D5A85u     /* Akzent (wie Waveform/DS) */
#define C_ACC2  0x6F9BDDu     /* Akzent hell (live) */
#define C_FOC   0xFFD400u     /* Fokus / Playhead (Gelb wie Play-Marker) */
#define C_DEL        0xFF2000u   /* F19: Loeschen */
#define C_SHARE 0x00CC66u     /* gemeinsamer LFO (Gruen wie VIEW eingerastet) */
/* 055j: eine Farbe je LFO (Okabe-Ito, farbenblind-tauglich; Gelb bleibt Fokus/Bedienung) */
static const uint32_t LFO_COL[8] = { 0xE69F00u, 0x56B4E9u, 0xD55E00u, 0x3FD0C9u, 0xE040D0u, 0x009E73u, 0x3A6FE0u, 0xBDBDBDu };   /* 055l: warm/kalt abwechselnd, Magenta statt Rosa */
#define COL(L)  LFO_COL[(L) & 7u]
#define DIM(c)  (((c) >> 1) & 0x7F7F7Fu)        /* halbe Helligkeit */
/* 0.3: Granular-Seite (grpage.c): Shift + Drehen an einem Feld = Tiefe des LFO der Spur fuer Ziel k (eine Spur, ihr LFO) */
int lfo_tgt_knob(uint32_t t, uint32_t k, int delta) {
    volatile ls_t *s = lfo_state();
    if (!s || t >= 8u || k >= TGT_N || !delta) return 0;
    uint32_t L = home_lfo(s, t);
    int32_t a = AMT(s, L, t, k) + (delta > 0 ? 1 : -1) * step_of(delta);
    a = a < -100 ? -100 : a > 100 ? 100 : a;
    AMT(s, L, t, k) = (int8_t)a;
    remask(s); s->chg = 1; lfo_dirty();
    char *b = (char *)s->toast; uint32_t n = put_home(b, L, t);
    n = put_s(b, n, SLOT_NAME[k]); b[n++] = ' ';
    n = a ? put_i(b, n, a) : put_s(b, n, "Off"); b[n] = 0;
    TOAST(b);
    return 1;
}
/* Farbe des LFO, der Ziel k der Spur t moduliert (zuerst LFO t) | 1<<24; 0 = keiner */
uint32_t lfo_tgt_mark(uint32_t t, uint32_t k) {
    volatile ls_t *s = st();
    if (!s || t >= 8u || k >= TGT_N) return 0;
    { uint32_t h = home_lfo(s, t); if (AMT(s, h, t, k)) return 0x1000000u | LFO_COL[h & 7u]; }
    for (uint32_t L = 0; L < LFO_N; L++) if (AMT(s, L, t, k)) return 0x1000000u | LFO_COL[L & 7u];
    return 0;
}
/* Anzeige: modulierter Wert (ohne die LFOs weiterzurechnen) */
int32_t lfo_ui_value(uint32_t t, uint32_t k, int32_t base, int32_t lo, int32_t hi) {
    volatile ls_t *s = st();
    if (!LFO->any || !s || t >= 8u || k >= TGT_N || !has_mod(s, t, k)) return base;
    return lfo_apply(s, t, k, base, lo, hi);
}

#define PULSE_MS 220u
#define HOLD_MS  700u         /* Paste lang halten = an alle */

typedef struct {
    uint32_t obj[16];           /* 00 Widget-Objekt (+0 vptr) */
    uint32_t vt[10];            /* 40 */
    uint32_t magic;             /* 68 */
    uint32_t slot;              /* 6C Platz im Widget-Manager */
    uint32_t shown;             /* 70 */
    uint32_t list;              /* 74 ausgeblendeter Platz der Liste */
    uint32_t t_draw;            /* 78 */
    uint32_t frames;            /* 7C gezeichnete Bilder (Test/PEEK) */
    uint32_t mode;              /* 80 055d: 1 = LFO-Seite, 2 = Reiter ueber „Master FX“ */
    uint32_t fx_obj, fx_slot;   /* 84 verschobenes Listen-Widget von Master FX */
    uint32_t fx_x, fx_w;        /* 8C Originalwerte */
} lp_t;
static const char LFO_PAGE[] = "LFO";

static volatile lp_t *lp(void) {
    volatile lfo_t *l = LFO;
    volatile lp_t *p = (l->magic == LFO_MAGIC && l->page) ? (volatile lp_t *)l->page : 0;
    return (p && p->magic == LP_MAGIC) ? p : 0;
}
int lfo_page_open(void) { volatile lp_t *p = lp(); return p && p->shown && p->mode == 1u; }   /* 055d: nicht die Reiter ueber FX */

static uint32_t mgr_call(uint32_t off, uint32_t a) {
    const uint32_t *vt = (const uint32_t *)R32(MGR);
    return ((uint32_t (*)(uint32_t, uint32_t))vt[off / 4u])(MGR, a);
}
static void lp_build(void *menu, void *parent) { (void)menu; (void)parent; }
static int is_lfo_node(uint32_t n) {
    if (!RAM_OK(n) || R32(n) != ITEM_VT || *(volatile uint8_t *)(n + 8u) != 0u) return 0;
    const char *nm = (const char *)R32(n + 0x10u);
    if (nm == LFO_PAGE) return 1;
    uint32_t a = (uint32_t)(uintptr_t)nm;
    if (a < 0x1000u || a >= 0x20040000u) return 0;
    return nm[0] == 'L' && nm[1] == 'F' && nm[2] == 'O' && nm[3] == 0;
}

/* Gemeinsamer LFO laut envyu Settings „Multi LFO“: Page LFO → der gewaehlte, LFO n → n; sonst −1 (Per Track, First Track) */
int32_t lfo_shared(volatile ls_t *s) {
    int m = um_multi_lfo ? um_multi_lfo() : 0;
    return m == 1 ? (int32_t)s->sel : (m >= 3 && m <= 10) ? m - 3 : -1;
}
/* Seite: Knob → Ziel. Seite 1: Reihe 2 Volume Cutoff Reso Drive Bits, Reihe 3 Note Fine;
 * 055h Seite 2: Reihe 2 Pan Delay Reverb Start End, Reihe 3 Attack Decay */
/* 15.12. F17 (Nutzer): Polarity, Mod To, Rate Mod (Knobs 12…14) nur auf Seite 1; auf den anderen Seiten sind es Ziele */
static const int8_t K2S_PAGE[4][15] = { { -1, -1, -1, -1, -1, 0, 1, 2, 4, 3, 5, 6, -1, -1, -1 },
                                        { -1, -1, -1, -1, -1, 7, 8, 9, 10, 11, 12, 13, -1, -1, -1 },
                                        { -1, -1, -1, -1, -1, 14, 15, 16, 17, 18, 19, 20, 31, 32, 33 },
                                        { -1, -1, -1, -1, -1, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30 } };   /* 0.3: Grain */
#define MODK(s, k) ((k) >= 12u && (k) < 15u && pg_row(s) == 0u)   /* Knob 12…14 = LFO-Einstellung (nur Seite 1) */
/* 055i: Seiten der Ziele. Gruppen zu je 7 (Knobs 5…11); LFO-Einstellungen bleiben auf jeder Seite. Feste Seiten: Sound,
 * Mix/Env; dazu Engine-Seiten nur, wenn die gezeigte Spur die Engine spielt (heute DS; spaeter Grain/Slice, dann FX). */
static const char *const PG_NAME[4] = { "Sound", "Mix/Env", "DS", "Grain" };
static uint32_t show_t(volatile ls_t *s);
static int gr_track(uint32_t t);
static uint32_t pg_n(volatile ls_t *s) { uint32_t t = show_t(s); return (gr_track(t) || ds_n(s, t)) ? 3u : 2u; }   /* 055k: DS nur mit belegten Plaetzen; 0.3: Granular-Spur immer */
static uint32_t pg_cur(volatile ls_t *s) { uint32_t n = pg_n(s); return s->pg < n ? s->pg : n - 1u; }
static uint32_t pg_row(volatile ls_t *s) { uint32_t c = pg_cur(s); return c == 2u && gr_track(show_t(s)) ? 3u : c; }   /* Seite 3: Grain oder DS */
#define K2S(s, k) ((k) < 15u ? K2S_PAGE[pg_row(s)][k] : -1)
static uint32_t show_t(volatile ls_t *s) { return s->view_t < 8u ? s->view_t : s->sel; }

/* Feldtext fuer Knob k; 0 = leer. bar: −100…100 (bipolar) bzw. 0…100, bi = bipolar */
uint32_t lfo_field(volatile ls_t *s, uint32_t k, char *nm, char *val, int32_t *bar, int *bi) {
    uint32_t L = s->sel, n = 0; const char *a = 0; *bi = 0; *bar = -1; nm[0] = val[0] = 0;
    switch (k >= 12u && !MODK(s, k) ? 99u : k) {
    case 0:
        a = lfo_shared(s) == (int32_t)L ? "Multi" : "LFO"; n = put_u(val, 0, L + 1u); *bar = (int32_t)(L * 100u / 7u);
        if (s->view_t < 8u) { n = put_s(val, n, " T"); n = put_u(val, n, s->view_t + 1u); }   /* 055d: fremde Spur (Shift + Drehen) */
        break;
    case 1: a = "Form"; n = put_s(val, 0, FORM_NAME[s->form[L] < FORM_N ? s->form[L] : 0]); break;
    case 2: {
        if (s->sync[L]) { a = "Sync"; n = put_s(val, 0, SYNC_NAME[s->sync[L] - 1u < SYNC_N ? s->sync[L] - 1u : 0]); *bar = (int32_t)((SYNC_N - s->sync[L]) * 100u / (SYNC_N - 1u)); }
        else {
            a = "Rate"; uint32_t r = rate_mhz(s, L), i = rate_idx(r);   /* 055i: 12.4 / 1.07 / 0.350 Hz */
            n = put_u(val, 0, r / 1000u); val[n++] = '.'; val[n++] = (char)('0' + r / 100u % 10u);
            if (r < 10000u) val[n++] = (char)('0' + r / 10u % 10u);
            if (r < 1000u) val[n++] = (char)('0' + r % 10u);
            n = put_s(val, n, " Hz");
            uint32_t lo = RATE_MHZ_LO[i], hi = i + 1u < RATE_N ? RATE_MHZ_LO[i + 1u] : lo + 1u;
            *bar = (int32_t)((i * 100u + (r - lo) * 100u / (hi - lo)) / (RATE_N - 1u));
        }
        break; }
    case 3: a = "Clock"; n = put_s(val, 0, s->sync[L] ? "Sync" : "Free"); break;
    case 4: a = "Restart"; n = put_s(val, 0, s->restart[L] ? "Play" : "Free"); break;
    case 12: a = "Polarity"; n = put_s(val, 0, s->pol[L] ? "Uni" : "Bi"); break;   /* 055d (Track → Shift + LFO-Knob) */
    case 13: a = "Mod To"; if (s->mod_to[L] >= 1u && s->mod_to[L] <= LFO_N) { n = put_s(val, 0, "LFO "); n = put_u(val, n, s->mod_to[L]); } else n = put_s(val, 0, "Off"); break;
    case 14: a = "Rate Mod"; { int32_t v = s->mod_amt[L]; n = v ? put_i(val, 0, v) : put_s(val, 0, "Off"); *bar = v; *bi = 1; } break;
    default: {
        int32_t sl = K2S(s, k);
        if (sl < 0) return 0;
        a = SLOT_NAME[sl];
        if (ds_idx((uint32_t)sl) >= 0) {   /* 055i: Name aus der DS-Seite des Modells */
            uint32_t t = show_t(s); int32_t k = ds_slot_par(s, t, (uint32_t)ds_idx((uint32_t)sl));   /* 055k: nur belegte Plaetze */
            if (k < 0 || !s->dsm[t] || (uint32_t)k >= ds_edit_count(s->dsm[t] - 1u)) return 0;
            a = ds_edit_name(s->dsm[t] - 1u, (uint32_t)k);
        }
        int32_t v = AMT(s, L, show_t(s), (uint32_t)sl);
        n = v ? put_i(val, 0, v) : put_s(val, 0, "Off");
        *bar = v; *bi = 1;
    } }
    val[n] = 0;
    uint32_t i = 0; while (a[i] && i < 11u) { nm[i] = a[i]; i++; }
    nm[i] = 0;
    return 1;
}
static int32_t curve_y(volatile ls_t *s, uint32_t L, uint32_t ph) {
    int32_t r0 = s->r0[L], r1 = s->r1[L];
    if (s->form[L] == 5u) { r0 = r1; }
    return (int32_t)CY - (lfo_shape(s->form[L], ph, r0, r1) * (int32_t)CAMP) / 32768;
}

static void dlw(uint32_t w) {                            /* rohes DL-Wort (wie wave.c) */
#ifndef HOST_TEST
    ((void (*)(uint32_t))0x00000EFDu)(w);
    volatile uint16_t *wp = (volatile uint16_t *)0x2000002Au;
    *wp = ((uint16_t (*)(uint32_t, uint32_t))0x000010FDu)(*wp, 4u);
#else
    (void)w;
#endif
}
#define DL_ALPHA(a)  dlw(0x10000000u | ((a) & 255u))
#define V16(x, y)    dlw(0x40000000u | (((uint32_t)(x) & 0x7FFFu) << 15) | ((uint32_t)(y) & 0x7FFFu))   /* VERTEX2F in 1/16 px */
static int32_t curve_y16(volatile ls_t *s, uint32_t L, uint32_t ph) {
    int32_t r0 = s->r0[L], r1 = s->r1[L];
    if (s->form[L] == 5u) { r0 = r1; }
    return (int32_t)(CY * 16u) - (lfo_shape(s->form[L], ph, r0, r1) * (int32_t)(CAMP * 16u)) / 32768;
}
/* ------------------------------------------------------------------ 055d: Reiter-Band links (Stil „Klammer“)
 * Klammer fest links in der Mitte, Hoehe passt sich dem aktiven Reiter an; Reiter laufen als Band durch (oben voriger,
 * Mitte aktiv, unten naechster; Pfeile, wenn dahinter mehr kommt). Wechsel gleitet TB_ANIM ms. */
#define TAP_MAX 300u          /* 055h: Reset per Doppel-Tippen: ein Tippen ist hoechstens so lang … */
#define TAP_GAP 350u          /*   … und das zweite beginnt so bald nach dem Loslassen des ersten */
#define LP_MIN_MS 25u         /* 055h: Neuzeichnen auf Ereignis hoechstens alle 25 ms (beim Halten kamen 66 Bilder/s → Animation hakte) */
#define TB_N    2u
#define TB_CY   118
#define TB_GAP  62
#define TB_X    13u
#define TB_W    32u           /* Firmware-Liste von Master FX beginnt hier (statt x = 10) */
#define TB_ANIM 0u            /* 055e: kein Gleiten – Wechsel muss sofort sein (Nutzer: „so instant wie moeglich“) */
static const char *const TB_NAME[TB_N] = { "FX", "LFO" };
static uint32_t tb_len(const char *t) { uint32_t n = 0; while (t[n]) n++; return n; }
static void band_draw(volatile ls_t *s, uint32_t now) {
    uint32_t cur = s->tab_cur < TB_N ? s->tab_cur : 0u, from = s->tab_from < TB_N ? s->tab_from : cur;
    uint32_t el = now - s->tab_t;
    int32_t q = el >= TB_ANIM ? 1024 : (int32_t)(el * 1024u / (TB_ANIM ? TB_ANIM : 1u));
    { int32_t r = 1024 - q; q = 1024 - (int32_t)(((int64_t)r * r * r) >> 20); }   /* ease-out kubisch, 0…1024 */
    int32_t p = (int32_t)from * 1024 + ((int32_t)cur - (int32_t)from) * q;
    for (uint32_t i = 0; i < TB_N; i++) {
        int32_t d = (int32_t)i * 1024 - p, ad = d < 0 ? -d : d;
        if (ad > 1638) continue;
        int32_t y = TB_CY + d * TB_GAP / 1024;
        int32_t a = ad >= 1024 ? 0 : 1024 - ad;
        uint32_t c = 0x73u + (uint32_t)((0xFF - 0x73) * a / 1024);
        if (ad > 1024) c = c * (uint32_t)(1638 - ad) / 614u;                /* hinter dem Nachbarn ausblenden */
        uint32_t big = ad < 512, font = big ? 27u : 26u, lh = big ? 15u : 12u, n = tb_len(TB_NAME[i]);
        DL_COLOR((c << 16) | (c << 8) | c);
        int32_t yt = y - (int32_t)(lh * (n - 1u)) / 2;
        for (uint32_t j = 0; j < n; j++) { char ch[2] = { TB_NAME[i][j], 0 }; CMD_TEXT(TB_X, yt + (int32_t)(j * lh), font, OPT_CENTER, ch); }
    }
    int32_t hf = (int32_t)(15u * tb_len(TB_NAME[from])), hc = (int32_t)(15u * tb_len(TB_NAME[cur]));
    int32_t h = hf + (hc - hf) * q / 1024 + 8, y0 = TB_CY - h / 2, y1 = TB_CY + h / 2;
    DL_COLOR(C_FOC); DL_LINEW(16u); DL_BEGIN(P_LINES);
    const int32_t X0 = 3, X1 = 23, CL = 5;
    DL_V2F(X0, y0); DL_V2F(X0 + CL, y0); DL_V2F(X0, y0); DL_V2F(X0, y0 + CL);
    DL_V2F(X1, y0); DL_V2F(X1 - CL, y0); DL_V2F(X1, y0); DL_V2F(X1, y0 + CL);
    DL_V2F(X0, y1); DL_V2F(X0 + CL, y1); DL_V2F(X0, y1); DL_V2F(X0, y1 - CL);
    DL_V2F(X1, y1); DL_V2F(X1 - CL, y1); DL_V2F(X1, y1); DL_V2F(X1, y1 - CL);
    DL_END();
    int32_t c0 = (p + 512) / 1024;                        /* Pfeile, wenn hinter dem Nachbarn mehr kommt */
    if (c0 - 2 >= 0 || c0 + 2 <= (int32_t)TB_N - 1) {
        DL_COLOR(0x737373u); DL_POINTSZ(16u * 2u); DL_BEGIN(P_POINTS);
        if (c0 - 2 >= 0) DL_V2F(TB_X, 4u);
        if (c0 + 2 <= (int32_t)TB_N - 1) DL_V2F(TB_X, 235u);
        DL_END();
    }
}
static void tab_go(volatile ls_t *s, uint32_t from, uint32_t to) {
    s->tab_from = (uint8_t)from; s->tab_cur = (uint8_t)to; s->tab_t = MILLIS(); s->chg = 1;
}
static int has_targets(volatile ls_t *s, uint32_t L) {
    for (uint32_t t = 0; t < 8u; t++) for (uint32_t k = 0; k < TGT_N; k++) if (AMT(s, L, t, k)) return 1;
    return 0;
}
/* 055k: aus der DS-Ansicht (wave.c wv_ds_knob): Shift + Drehen an Parameter par = Tiefe des LFO der Spur (LFO t wie in
 * der Hauptansicht). Legt den Platz an (sortiert), max. 7 je Spur. Anderes Modell auf der Spur → alte Plaetze weg. 1 = verbraucht. */
int lfo_ds_knob(uint32_t t, uint32_t model, uint32_t par, int delta) {
    volatile ls_t *s = lfo_state();
    if (!s || t >= 8u || par >= DS_EDIT_MAX || !delta) return 0;
    if (s->dsm[t] && s->dsm[t] != model + 1u) { for (uint32_t i = 0; i < DS_SLOTS; i++) DSP(s, t, i) = 0; }
    ds_compact(s, t);
    uint32_t i = 0;
    while (i < DS_SLOTS && DSP(s, t, i) && DSP(s, t, i) < par + 1u) i++;
    if (i >= DS_SLOTS || DSP(s, t, i) != par + 1u) {
        if (DSP(s, t, DS_SLOTS - 1u)) { TOAST("DS: max 10 LFO targets"); return 1; }
        for (uint32_t j = DS_SLOTS - 1u; j > i; j--) {
            DSP(s, t, j) = DSP(s, t, j - 1u);
            for (uint32_t L = 0; L < LFO_N; L++) AMT(s, L, t, DS_ID(j)) = AMT(s, L, t, DS_ID(j - 1u));
        }
        DSP(s, t, i) = (uint8_t)(par + 1u);
        for (uint32_t L = 0; L < LFO_N; L++) AMT(s, L, t, DS_ID(i)) = 0;
    }
    s->dsm[t] = (uint8_t)(model + 1u);
    uint32_t L = home_lfo(s, t);                         /* eine Spur: ihr LFO, ausser „Last LFO“ */
    int32_t a = AMT(s, L, t, DS_ID(i)) + (delta > 0 ? 1 : -1) * step_of(delta);
    a = a < -100 ? -100 : a > 100 ? 100 : a;
    AMT(s, L, t, DS_ID(i)) = (int8_t)a;
    remask(s); s->chg = 1; lfo_dirty();
    char *b = (char *)s->toast; uint32_t n = put_home(b, L, t);
    n = put_s(b, n, ds_edit_name(model, par)); b[n++] = ' ';
    n = a ? put_i(b, n, a) : put_s(b, n, "Off"); b[n] = 0;
    TOAST(b);
    return 1;
}
/* 055k: Markierung in der DS-Ansicht: Farbe des LFO, der Parameter par der Spur t moduliert (zuerst LFO t), | 1<<24; 0 = keiner */
uint32_t lfo_ds_mark(uint32_t t, uint32_t model, uint32_t par) {
    volatile ls_t *s = st();
    if (!s || t >= 8u || s->dsm[t] != model + 1u) return 0;
    for (uint32_t i = 0; i < DS_SLOTS; i++) {
        if (DSP(s, t, i) != par + 1u) continue;
        { uint32_t h = home_lfo(s, t); if (AMT(s, h, t, DS_ID(i))) return 0x1000000u | COL(h); }
        for (uint32_t L = 0; L < LFO_N; L++) if (AMT(s, L, t, DS_ID(i))) return 0x1000000u | COL(L);
    }
    return 0;
}

static int del_on(volatile ls_t *s, uint32_t k);          /* F19 */
#ifndef HOST_TEST
static uint32_t lp_draw(void *self) {
    (void)self;
    volatile ls_t *s = st();
    volatile lp_t *p = lp();
    if (!s || !p) return 0;
    uint32_t L = s->sel, ph = s->ph[L] >> 16, now = MILLIS(), f0 = ((const uint16_t *)0x0009A924u)[4];
    int32_t vL = s->val[L], shared = lfo_shared(s);
    p->frames++;
    CO_BEGIN(); CMD_DLSTART();
    if (p->mode == 2u) { band_draw(s, now); CO_END(); return 0; }   /* 055d: nur Reiter ueber Master FX */
    band_draw(s, now);
    {                                                    /* 055h/i: Seitenname und -punkte mittig in der Kopfzeile */
        uint32_t np = pg_n(s), pc = pg_cur(s), x0 = PG_X - (np - 1u) * PG_GAP / 2u;
        char pn[20]; const char *pa = PG_NAME[pg_row(s)];
        if (pg_row(s) == 2u && s->dsm[show_t(s)]) {             /* 055k: „DS Kick“ */
            uint32_t j = put_s(pn, 0, "DS "); const char *mn = ds_model_name(s->dsm[show_t(s)] - 1u);
            while (*mn && j < 18u) pn[j++] = *mn++;
            pn[j] = 0; pa = pn;
        }
        DL_COLOR(0x8C8C8Cu); CMD_TEXT(PG_X, PG_NY, 26u, OPT_CENTER, pa);
        DL_POINTSZ(16u * 3u);
        for (uint32_t i = 0; i < np; i++) {
            DL_COLOR(i == pc ? 0xFFFFFFu : 0x4A4A4Au);
            DL_BEGIN(P_POINTS); DL_V2F(x0 + i * PG_GAP, PG_Y); DL_END();
        }
    }
    /* ---- Felder: Name, Wert, Balken; Tiefen schwingen live mit */
    char nm[12], val[16];
    for (uint32_t k = 0; k < 15u; k++) {
        int32_t bar; int bi;
        if (!lfo_field(s, k, nm, val, &bar, &bi)) continue;
        uint32_t row = k / 5u, x0 = FX0 + (k % 5u) * FW, cx = x0 + FW / 2u, on = s->foc == k + 1u;
        uint32_t y0 = row == 0u ? R1Y : row == 1u ? R2Y : R3Y, del = (uint32_t)del_on(s, k);
        if (del) { uint32_t j = put_s(nm, 0, "Delete"); nm[j] = 0; bar = s->del_v; bi = 0; }   /* F19 */
        DL_COLOR(del ? C_DEL : k == 0u && shared == (int32_t)L ? C_SHARE : on ? 0xFFFFFFu : 0x8C8C8Cu);
        CMD_TEXT(cx, (int32_t)(y0 + 6u), 26u, OPT_CENTER, nm);
        if (k == 0u) { DL_COLOR(COL(L)); DL_POINTSZ(16u * 3u); DL_BEGIN(P_POINTS); DL_V2F(x0 + 8u, y0 + 21u); DL_END(); }
        DL_COLOR(0xFFFFFFu);
        CMD_TEXT(cx, (int32_t)(y0 + 21u), 27u, OPT_CENTER, val);
        if (k == 2u && now - s->wrap_ms[L] < PULSE_MS) {  /* Puls bei jedem Periodenbeginn */
            uint32_t a = 255u * (PULSE_MS - (now - s->wrap_ms[L])) / PULSE_MS;
            DL_COLOR(C_FOC); DL_ALPHA(a / 3u); DL_POINTSZ(16u * 7u); DL_BEGIN(P_POINTS); DL_V2F(x0 + FW - 6u, y0 + 6u); DL_END();
            DL_ALPHA(a); DL_POINTSZ(16u * 3u); DL_BEGIN(P_POINTS); DL_V2F(x0 + FW - 6u, y0 + 6u); DL_END();
            DL_ALPHA(255u);
        }
        uint32_t b0 = x0 + 7u, b1 = x0 + FW - 7u, by = y0 + 34u, bm = (b0 + b1) / 2u;
        if (bar < (bi ? -100 : 0)) continue;
        DL_LINEW(16u * 2u);
        DL_COLOR(0x262626u); DL_BEGIN(P_LINES); DL_V2F(b0, by); DL_V2F(b1, by); DL_END();
        if (bi) {
            if (bar) {
                int32_t span = (int32_t)(b1 - bm), xe = (int32_t)bm + bar * span / 100;
                int32_t vv = (k >= 5u && K2S(s, k) >= 0 && s->pol[L]) ? (vL + 32768) >> 1 : vL;   /* 055d: Uni 0…Tiefe */
                int32_t xv = (int32_t)bm + bar * span / 100 * vv / 32768;     /* Tiefe × aktueller Wert */
                DL_COLOR(on ? 0x7A6A1Au : DIM(COL(L))); DL_BEGIN(P_LINES); DL_V2F(bm, by); DL_V2F((uint32_t)xe, by); DL_END();
                DL_LINEW(16u * 3u);
                DL_COLOR(on ? C_FOC : COL(L)); DL_BEGIN(P_LINES); DL_V2F(bm, by); DL_V2F((uint32_t)xv, by); DL_END();
                DL_COLOR(0xFFFFFFu); DL_ALPHA(70u); DL_POINTSZ(16u * 5u); DL_BEGIN(P_POINTS); DL_V2F((uint32_t)xv, by); DL_END();
                DL_ALPHA(255u); DL_POINTSZ(16u * 2u); DL_BEGIN(P_POINTS); DL_V2F((uint32_t)xv, by); DL_END();
            }
            DL_COLOR(0x6E6E6Eu); DL_LINEW(16u); DL_BEGIN(P_LINES); DL_V2F(bm, by - 3u); DL_V2F(bm, by + 3u); DL_END();
        } else if (bar > 0) {
            DL_COLOR(del ? C_DEL : on ? C_FOC : COL(L)); DL_BEGIN(P_LINES); DL_V2F(b0, by); DL_V2F(b0 + (b1 - b0) * (uint32_t)bar / 100u, by); DL_END();
        }
    }
    /* ---- Kurve: Flaeche bis zum Playhead im Akzent, Rest gedimmt; Linie hell/grau; Playhead mit Glühen
     * 055d: Kurve in 1/16 Pixel (VERTEX_FORMAT 4), danach zurueck auf ganze Pixel wie die Firmware */
    uint32_t xh = CX0 + (uint32_t)(((uint64_t)ph * (CX1 - CX0)) >> 16);
    uint32_t xh16 = CX0 * 16u + (uint32_t)(((uint64_t)ph * (CX1 - CX0) * 16u) >> 16);
    int32_t yh = curve_y(s, L, ph), yh16 = curve_y16(s, L, ph);
    DL_LINEW(16u * 2u);
    for (uint32_t pass = 0; pass < 2u; pass++) {
        DL_COLOR(pass ? 0x6E6E6Eu : COL(L)); DL_ALPHA(pass ? 45u : 110u); DL_BEGIN(P_LINES);
        for (uint32_t x = CX0 + 1u; x < CX1; x += FILL_DX) {
            if ((x <= xh) != (pass == 0u)) continue;
            int32_t y = curve_y(s, L, (uint32_t)((x - CX0) * 65536u / (CX1 - CX0)));
            if (y == (int32_t)CY) continue;
            DL_V2F(x, CY); DL_V2F(x, (uint32_t)y);
        }
        DL_END();
    }
    DL_ALPHA(255u);
    DL_LINEW(16u); DL_COLOR(0x3A3A3Au); DL_BEGIN(P_LINES); DL_V2F(CX0, CY); DL_V2F(CX1, CY); DL_END();
    DL_LINEW(16u * 2u);
    dlw(0x27000004u);                                     /* VERTEX_FORMAT(4): 1/16 Pixel */
    for (uint32_t pass = 0; pass < 2u; pass++) {
        DL_COLOR(pass ? 0x6E6E6Eu : COL(L)); DL_BEGIN(P_STRIP);
        for (uint32_t i = 0; i <= NPTS; i++) {
            uint32_t x16 = CX0 * 16u + i * (CX1 - CX0) * 16u / NPTS;
            if (pass == 0 && x16 > xh16) { V16(xh16, yh16); break; }
            if (pass == 1 && x16 < xh16) { if (i < NPTS && CX0 * 16u + (i + 1u) * (CX1 - CX0) * 16u / NPTS > xh16) V16(xh16, yh16); continue; }
            V16(x16, curve_y16(s, L, (uint32_t)(i * 65536u / NPTS)));
        }
        DL_END();
    }
    DL_COLOR(C_FOC); DL_ALPHA(110u); DL_LINEW(16u); DL_BEGIN(P_LINES); V16(xh16, (CY - CAMP - 4u) * 16u); V16(xh16, (CY + CAMP + 4u) * 16u); DL_END();
    DL_COLOR(COL(L)); DL_ALPHA(80u); DL_POINTSZ(16u * 11u); DL_BEGIN(P_POINTS); V16(xh16, yh16); DL_END();
    DL_COLOR(C_FOC); DL_ALPHA(255u); DL_POINTSZ(16u * 4u); DL_BEGIN(P_POINTS); V16(xh16, yh16); DL_END();
    dlw(0x27000000u);                                     /* VERTEX_FORMAT(0): zurueck */
    (void)yh;
    /* ---- alle 8 LFOs live: gewaehlt gelb, gemeinsam gruen, mit Zielen weiss, sonst grau */
    for (uint32_t m = 0; m < LFO_N; m++) {
        uint32_t x = MX0 + m * MDX, on = m == L, sh = shared == (int32_t)m, tg = has_targets(s, m);
        DL_LINEW(16u); DL_COLOR(on ? DIM(COL(m)) : 0x2A2A2Au); DL_BEGIN(P_LINES); DL_V2F(x, CY - CAMP); DL_V2F(x, CY + CAMP); DL_END();
        int32_t y = (int32_t)CY - s->val[m] * (int32_t)CAMP / 32768;
        uint32_t c = on || tg ? COL(m) : sh ? C_SHARE : DIM(COL(m));
        DL_COLOR(c); DL_POINTSZ(16u * (on || sh ? 3u : 2u)); DL_BEGIN(P_POINTS); DL_V2F(x, (uint32_t)y); DL_END();
    }
    /* ---- Meldung unten, Reiter bei Shift */
    if (s->msg_until && (int32_t)(s->msg_until - now) > 0) { DL_COLOR(C_FOC); CMD_TEXT(FX0 + 6u, 226, f0, OPT_CENTERY, (const char *)s->msg); }
    if (s->holding && !s->hold_done && now - s->hold_t >= HOLD_MS / 2u && !(s->msg_until && (int32_t)(s->msg_until - now) > 0)) {
        DL_COLOR(C_FOC); CMD_TEXT(FX0 + 6u, 226, f0, OPT_CENTERY, "Hold: paste to all");
    }
    CO_END();
    return 0;
}
static uint32_t lp_nop(void *self) { (void)self; return 0; }

static volatile lp_t *lp_get(void) {
    volatile lfo_t *l = LFO;
    volatile lp_t *p = lp();
    if (p) return p;
    if (!lfo_state()) return 0;
    p = (volatile lp_t *)HEAP_ALLOC(sizeof(lp_t));
    if (!p) return 0;
    for (uint32_t i = 0; i < sizeof(lp_t) / 4u; i++) ((volatile uint32_t *)p)[i] = 0;
    for (uint32_t i = 0; i < 10u; i++) p->vt[i] = (uint32_t)(uintptr_t)lp_nop | 1u;
    p->vt[0] = (uint32_t)(uintptr_t)lp_draw | 1u;
    p->vt[1] = 0x0000877Du; p->vt[2] = 0x00008751u;      /* wie tapw.c */
    p->obj[0] = (uint32_t)(uintptr_t)&p->vt[0];
    p->obj[13] = 13u;
    p->slot = 0xFFFFFFFFu; p->list = 0xFFFFFFFFu;
    p->magic = LP_MAGIC;
    l->page = (uint32_t)(uintptr_t)p;
    return p;
}
static uint32_t lp_slot(volatile lp_t *p) {
    uint32_t me = (uint32_t)(uintptr_t)&p->obj[0], arr = R32(MGR + 8u);
    if (!RAM_OK(arr)) return 0xFFFFFFFFu;
    if (p->slot < 50u && ((volatile uint32_t *)arr)[p->slot] == me) return p->slot;
    for (uint32_t k = 0; k < 50u; k++)
        if (((volatile uint32_t *)arr)[k] == 0u) { ((volatile uint32_t *)arr)[k] = me; p->slot = k; return k; }
    return 0xFFFFFFFFu;
}
static int slot_visible(uint32_t k) {
    uint32_t arr = R32(MGR + 8u);
    if (!RAM_OK(arr) || k >= 50u) return 0;
    uint32_t o = ((volatile uint32_t *)arr)[k];
    return RAM_OK(o) && (R32(o + 0xCu) & 1u);
}

/* 055d: Master FX: Firmware-Liste nach rechts ruecken (Platz fuer die Reiter), beim Verlassen zurueck */
static void fx_list(volatile lp_t *p, uint32_t scr, int on) {
    uint32_t arr = R32(MGR + 8u);
    if (!RAM_OK(arr)) return;
    if (on) {
        if (p->fx_obj) return;
        uint32_t k = R32(scr + 0x3Cu);
        if (k >= 50u) return;
        uint32_t o = ((volatile uint32_t *)arr)[k];
        if (!RAM_OK(o)) return;
        uint32_t x = R32(o + 0x1Cu), w = R32(o + 0x24u);
        if (x >= TB_W || w < 100u || w > 400u) return;    /* unerwartet: nichts anfassen */
        p->fx_obj = o; p->fx_slot = k; p->fx_x = x; p->fx_w = w;
        R32(o + 0x1Cu) = TB_W; R32(o + 0x24u) = w - (TB_W - x);   /* wie WidgetMgr_setPos/setSize */
        mgr_call(0x08u, k);
    } else if (p->fx_obj) {
        uint32_t k = p->fx_slot, o = p->fx_obj;
        p->fx_obj = 0;
        if (k < 50u && ((volatile uint32_t *)arr)[k] == o && R32(o + 0x1Cu) == TB_W) {
            R32(o + 0x1Cu) = p->fx_x; R32(o + 0x24u) = p->fx_w;
            mgr_call(0x08u, k);
        }
    }
}

static int is_fx_node(uint32_t n);
/* scr = offener Menue-Bildschirm oder 0. Zeigt/verbirgt die Seite (Modus 1) bzw. die Reiter ueber Master FX (Modus 2). */
/* ------------------------------------------------------------------ 055g: Absturz-Faenger (bleibt im Release)
 * HardFault (RAM-Vektor 0x1FFF0600[3]): haelt Ort und Ruecksprung im System Register File 0x40041000 (8 Worte,
 * ueberlebt Software-Reset) fest und startet neu, statt einzufrieren. Auslesen per PEEK nach dem Neustart.
 * [0] 'FALT' [1] PC [2] LR [4] CFSR [5] HFSR [6] Code-Adresse vom Stapel. Debug-Waechter/Messungen vor 0.3 entfernt. */
#ifndef HOST_TEST
#define RFS         ((volatile uint32_t *)0x40041000u)
#define VT_RAM      ((volatile uint32_t *)0x1FFF0600u)
static uint32_t stack_code(const uint32_t *fr) {
    for (uint32_t i = 8; i < 64; i++) {
        uint32_t w = fr[i];
        if ((w & 1u) && w > 0x400u && w < 0x00100000u) return w;
    }
    return 0;
}
static void wd_record(uint32_t tag, const uint32_t *fr) {
    RFS[0] = tag; RFS[1] = fr[6]; RFS[2] = fr[5]; RFS[3] = 0; RFS[7] = 0;
    RFS[4] = *(volatile uint32_t *)0xE000ED28u; RFS[5] = *(volatile uint32_t *)0xE000ED2Cu;
    RFS[6] = stack_code(fr);
    *(volatile uint32_t *)0xE000ED0Cu = 0x05FA0004u;
    for (;;) {}
}
void lfo_fault_c(const uint32_t *fr) { wd_record(0x46414C54u, fr); }
__attribute__((naked)) void lfo_fault(void) {
    __asm volatile("tst lr, #4\n ite eq\n mrseq r0, msp\n mrsne r0, psp\n b lfo_fault_c\n");
}
static void wd_install(void) {
    if (*(volatile uint32_t *)0xE000ED08u != 0x1FFF0600u) return;
    if (VT_RAM[3] != (uint32_t)(uintptr_t)lfo_fault) {
        volatile ls_t *s = st();
        if (!s) return;
        for (uint32_t i = 0; i < 8u; i++) s->rfs[i] = RFS[i];
        VT_RAM[3] = (uint32_t)(uintptr_t)lfo_fault;
    }
}
#else
static void wd_install(void) {}
#endif

void lfo_page_sync(uint32_t scr) {
    wd_install();
    lfo_idle_advance();
    if (R32(MGR) != MGR_VT) return;
    volatile lp_t *p = lp();
    volatile ls_t *s = st();
    uint32_t node = (RAM_OK(scr) && R32(scr) == MENU_VT) ? R32(scr + 0x2Cu) : 0u;
    uint32_t mode = is_lfo_node(node) ? 1u : is_fx_node(node) ? 2u : 0u;
    if (s && mode) {
        s->last_tab = (uint8_t)(mode == 1u ? 1u : 0u);
        if (s->tab_cur != s->last_tab) { s->tab_cur = s->tab_from = s->last_tab; s->chg = 1; }   /* von aussen geoeffnet: ohne Gleiten */
    }
    if (p && mode != 2u) fx_list(p, scr, 0);
    if (!mode) {
        if (p && p->shown) {
            if (p->slot < 50u) { mgr_call(0x28u, p->slot); mgr_call(0x08u, p->slot); }
            p->shown = 0; p->list = 0xFFFFFFFFu; p->mode = 0;
            mgr_call(0x0Cu, 0);
        }
        if (s) s->rs_k = 0;
        return;
    }
    if (!p && !(p = lp_get())) return;
    if (mode == 2u) {
        if (p->list < 50u && p->list == R32(scr + 0x3Cu) && !slot_visible(p->list)) mgr_call(0x24u, p->list);   /* von LFO verdeckt */
        p->list = 0xFFFFFFFFu;
        fx_list(p, scr, 1);
    }
    uint32_t k = lp_slot(p);
    if (k >= 50u) return;
    uint32_t changed = 0;
    if (mode == 1u) {
        uint32_t list = R32(scr + 0x3Cu);
        if (list < 50u && list != k && slot_visible(list)) { mgr_call(0x28u, list); p->list = list; changed = 1; }
    }
    if (s && mode == 1u && (p->mode != 1u || !p->shown)) ds_compact_all(s);   /* 055k: LFO-Seite geht auf: Luecken in den DS-Plaetzen schliessen */
    if (p->mode != mode) { p->mode = mode; changed = 1; }
    if (!p->shown) { mgr_call(0x24u, k); p->shown = 1; changed = 1; }
    uint32_t now = MILLIS();
    int anim = s && s->tab_t && s->tab_from != s->tab_cur && now - s->tab_t < TB_ANIM + 40u;
    if (changed || anim || (s && s->chg && now - p->t_draw >= LP_MIN_MS) || (mode == 1u && now - p->t_draw >= LP_FRAME_MS)) {
        if (s) s->chg = 0;
        p->t_draw = now;
        mgr_call(0x08u, k);
        mgr_call(0x0Cu, 0);
    }
}
#endif

/* ---- 20.12. F19 (Nutzer): DS-Ziel loeschen: Shift halten + Knob beruehren → „Delete“, nach rechts drehen fuellt den Balken, bei
 * 100 % ist das Ziel weg (Feld gilt fuer alle LFOs der Spur → alle Tiefen). Loslassen von Knob oder Shift bricht ab. Danach nimmt
 * der Knob nichts an, bis er losgelassen wird: verschwindet die Seite mit dem letzten Ziel, laege sonst ein anderes Ziel darunter. */
#define DEL_LOCK 255u
#define DEL_MS   700u
static void page_msg(volatile ls_t *s, const char *a, uint32_t n1, const char *b, uint32_t n2);
static int32_t del_slot(volatile ls_t *s, uint32_t k) {   /* Knob → belegter DS-Platz, sonst −1 */
    int32_t sl = K2S(s, k), i = sl < 0 ? -1 : ds_idx((uint32_t)sl);
    return i >= 0 && ds_slot_par(s, show_t(s), (uint32_t)i) >= 0 ? i : -1;
}
static int del_on(volatile ls_t *s, uint32_t k) { return s->del_k == k + 1u && s->del_v != DEL_LOCK && sv_shift && sv_shift() && del_slot(s, k) >= 0; }
static int del_turn(volatile ls_t *s, uint32_t k, int delta) {   /* 1 = verbraucht */
    uint32_t now = MILLIS();
    if (s->del_k == k + 1u && s->del_v == DEL_LOCK) {
        if (now - s->rs_t <= DEL_MS) { s->rs_t = now; return 1; }
        s->del_k = 0;                                     /* Loslassen verpasst: nach einer Pause wieder frei */
    }
    int32_t i = sv_shift && sv_shift() ? del_slot(s, k) : -1;
    if (i < 0) { s->del_k = 0; s->del_v = 0; return 0; }
    if (s->del_k != k + 1u) { s->del_k = (uint8_t)(k + 1u); s->del_v = 0; }
    int32_t v = (int32_t)s->del_v + (delta > 0 ? 1 : -1) * (step_of(delta) > 1 ? 20 : 10);
    if (v < 100) { s->del_v = (uint8_t)(v < 0 ? 0 : v); return 1; }
    char nm[12], val[16]; int32_t bar; int bi; uint32_t t = show_t(s), n = 0;
    lfo_field(s, k, nm, val, &bar, &bi);
    for (uint32_t L = 0; L < LFO_N; L++) AMT(s, L, t, DS_ID((uint32_t)i)) = 0;
    DSP(s, t, (uint32_t)i) = 0;                           /* Luecke bleibt bis zum naechsten Oeffnen */
    if (!ds_n(s, t)) s->dsm[t] = 0;
    remask(s); lfo_dirty();
    s->del_v = DEL_LOCK; s->rs_t = now;
    char m[24]; n = put_s(m, 0, nm); n = put_s(m, n, " deleted"); m[n] = 0;
    page_msg(s, m, 0, 0, 0);
    return 1;
}

/* Knob auf der offenen Seite (aus sv_knob_hook, vor Tap Tempo). 1 = verbraucht. */
int lfo_page_knob(uint32_t knob, int delta) {
    volatile ls_t *s;
    if (!lfo_page_open() || knob >= 15u || !(s = st())) return 0;
    s->foc = (uint8_t)(knob + 1u);
    s->chg = 1;
    if (!delta) return 1;
    s->rs_k = 0;                                          /* 055d: Drehen bricht Reset-Halten ab */
    if (del_turn(s, knob, delta)) return 1;               /* 20.12. F19 */
    if (knob) lfo_dirty();
    int d = delta > 0 ? 1 : -1;
    uint32_t L = s->sel;
    switch (knob >= 12u && !MODK(s, knob) ? 99u : knob) {
    case 0:
        if (sv_shift && sv_shift()) {                     /* 055d: Shift + LFO-Knob = Spur, deren Tiefen gezeigt werden */
            int32_t x = (int32_t)show_t(s) + d; x = x < 0 ? 0 : x > 7 ? 7 : x;
            s->view_t = (uint8_t)((uint32_t)x == s->sel ? 8u : (uint32_t)x);
        } else {
            int32_t x = (int32_t)L + d; uint32_t t = show_t(s);
            s->sel = (uint8_t)(x < 0 ? 0 : x > 7 ? 7 : x);
            if (LAST_LFO()) s->view_t = (uint8_t)(t == s->sel ? 8u : t);   /* 16.12.: die Spur bleibt stehen, nur der LFO wechselt */
        }
        break;
    case 1: { int32_t x = (int32_t)s->form[L] + d; s->form[L] = (uint8_t)(x < 0 ? 0 : x >= (int32_t)FORM_N ? (int32_t)FORM_N - 1 : x); break; }
    case 2:
        if (s->sync[L]) { int32_t x = (int32_t)s->sync[L] + d; s->sync[L] = (uint8_t)(x < 1 ? 1 : x > (int32_t)SYNC_N ? (int32_t)SYNC_N : x); }
        else {                                            /* 055i: fein in Promille: Shift 2, langsam 10, schneller 50 / 120 */
            uint32_t m = rate_mhz(s, L), a = (uint32_t)(delta < 0 ? -delta : delta);
            uint32_t pm = (sv_shift && sv_shift()) ? 2u : a < 3u ? 10u : a < 6u ? 50u : 120u, st_ = m * pm / 1000u;
            if (!st_) st_ = 1u;
            m = d > 0 ? m + st_ : (m > st_ ? m - st_ : MHZ_LO);
            if (m < MHZ_LO) m = MHZ_LO;
            if (m > MHZ_HI) m = MHZ_HI;
            s->mhz[L] = (uint16_t)m; s->rate[L] = (uint8_t)rate_idx(m);
        }
        break;
    case 3: s->sync[L] = d > 0 ? (uint8_t)(s->sync[L] ? s->sync[L] : SYNC_DEF + 1u) : 0u; break;
    case 4: s->restart[L] = d > 0 ? 1u : 0u; break;
    case 13: {                                            /* 055b: Ziel Off, LFO 1…8 ohne sich selbst */
        int32_t x = (int32_t)s->mod_to[L] + d;
        if (x == (int32_t)L + 1) x += d;
        if (x < 0) x = 0;
        if (x > (int32_t)LFO_N) x = L + 1u == LFO_N ? (int32_t)LFO_N - 1 : (int32_t)LFO_N;
        s->mod_to[L] = (uint8_t)x;
        break; }
    case 14: { int32_t a = s->mod_amt[L] + d * step_of(delta); s->mod_amt[L] = (int8_t)(a < -100 ? -100 : a > 100 ? 100 : a); break; }
    case 12: s->pol[L] = d > 0 ? 1u : 0u; break;         /* 055d: Bi / Uni */
    default: {
        int32_t sl = K2S(s, knob);
        if (sl < 0) break;
        uint32_t t = show_t(s);
        if (ds_idx((uint32_t)sl) >= 0 && ds_slot_par(s, t, (uint32_t)ds_idx((uint32_t)sl)) < 0) break;   /* 055k: leeres DS-Feld */
        int32_t a = AMT(s, L, t, (uint32_t)sl) + d * step_of(delta);
        AMT(s, L, t, (uint32_t)sl) = (int8_t)(a < -100 ? -100 : a > 100 ? 100 : a);
        remask(s);
    } }
    return 1;
}
static void page_msg(volatile ls_t *s, const char *a, uint32_t n1, const char *b, uint32_t n2) {
    char *m = (char *)s->msg; uint32_t n = 0;
    n = put_s(m, n, a); if (n1) n = put_u(m, n, n1);
    if (b) { n = put_s(m, n, b); if (n2) n = put_u(m, n, n2); }
    m[n] = 0; s->msg_until = MILLIS() + 1800u; s->chg = 1;
}
/* Einstellungen (Form, Rate, Clock, Restart, Mod To, Rate Mod) + Phase; Ziele/Tiefen bleiben (gehoeren zur Spur) */
static void paste_to(volatile ls_t *s, uint32_t mask) {
    for (uint32_t L = 0; L < LFO_N; L++) if (mask & (1u << L)) {
        s->form[L] = s->clip_form; s->rate[L] = s->clip_rate; s->mhz[L] = s->clip_mhz; s->sync[L] = s->clip_sync; s->restart[L] = s->clip_restart;
        s->mod_to[L] = s->clip_mto == L + 1u ? 0u : s->clip_mto; s->mod_amt[L] = s->clip_mamt;   /* nie auf sich selbst */
        s->pol[L] = s->clip_pol;
    }
    recalc(s); lfo_dirty();
    s->sync_src = s->clip_src;
    s->sync_mask = (uint8_t)(s->sync_mask | mask);         /* Phase im Schreiber-Kontext (advance) */
    if (!LFO->any) lfo_idle_advance();
}
void lfo_copy(void) {
    volatile ls_t *s = st();
    if (!s) return;
    uint32_t L = s->sel;
    s->clip_form = s->form[L]; s->clip_rate = s->rate[L]; s->clip_mhz = s->mhz[L]; s->clip_sync = s->sync[L]; s->clip_restart = s->restart[L];
    s->clip_mto = s->mod_to[L]; s->clip_mamt = s->mod_amt[L]; s->clip_pol = s->pol[L];
    s->clip_src = (uint8_t)L; s->clip_ok = 1;
    page_msg(s, "Copied LFO", L + 1u, " - Shift+Copy pastes", 0);
}
void lfo_paste(int all) {
    volatile ls_t *s = st();
    if (!s) return;
    if (!s->clip_ok) { page_msg(s, "Nothing copied", 0, 0, 0); return; }
    if (all) { paste_to(s, 0xFFu); page_msg(s, "LFO", s->clip_src + 1u, " pasted to all", 0); }
    else { paste_to(s, 1u << s->sel); page_msg(s, "LFO", s->clip_src + 1u, " pasted to LFO", s->sel + 1u); }
}
static void hold_check(volatile ls_t *s) {
    if (s->holding && !s->hold_done && MILLIS() - s->hold_t >= HOLD_MS) { s->hold_done = 1; lfo_paste(1); }
    if (s->holding) s->chg = 1;                           /* Reiter „Paste“ → „To all“ */
}
/* 055b: Reiter hinter FX. Menue-Knoten einmal anlegen (Hauptschleife/Tastenweg, nie Audio), nicht im Hauptmenue:
 * item == parent → MenuItem_ctor haengt ihn nirgends ein (Wurzel-Verhalten). */
#define MENU_OPEN    ((void (*)(uint32_t, uint32_t))0x00032D71u)   /* FUN_00032D70(ctl, Knoten): Menue an Knoten oeffnen */
#define MENU_CLOSE   ((void (*)(uint32_t))0x00032DBDu)             /* FUN_00032DBC(ctl): Menue zu, zurueck zur Ansicht */
static void lp_build(void *menu, void *parent);
static uint32_t node_of(volatile ls_t *s) {
    uint32_t n = s->node;
    if (RAM_OK(n) && R32(n) == ITEM_VT && R32(n + 4u) == n && R32(n + 0x10u) == (uint32_t)(uintptr_t)LFO_PAGE) return n;
    void *it = HEAP_ALLOC(0x5Cu);
    if (!it) return 0;
    MENU_ADD(it, it, LFO_PAGE, (uint32_t)(uintptr_t)lp_build | 1u, 0u);
    s->node = (uint32_t)(uintptr_t)it;
    return s->node;
}
uint32_t lfo_node(void) { volatile ls_t *s = lfo_state(); return s ? node_of(s) : 0u; }   /* auch fuer Tests */
/* ui → Menue-Steuerung ctl (ui+0x14, *ctl = App = *(ui+8), wie Ui_onButton → FUN_00032E04) und aktiver Bildschirm */
static uint32_t ctl_of(uint32_t *scr) {
    uint32_t ui = sv_ui ? sv_ui() : 0u;
    if (!RAM_OK(ui)) return 0;
    uint32_t app = R32(ui + 8u), ctl = R32(ui + 0x14u);
    if (!RAM_OK(app) || !RAM_OK(ctl) || R32(ctl) != app) return 0;
    *scr = R32(app + 0x2FCu);
    return ctl;
}
/* LFO der aktuellen Spur (wie Shift + Drehen); zeigt dessen Tiefen auf dieser Spur */
static void pick_current(volatile ls_t *s) {
    uint32_t m = SEL_MASK & 0xFFu, t = 8u;
    track_first(s);
    if (m) { if (s->first_t < 8u && (m & (1u << s->first_t))) t = s->first_t; else { t = 0; while (!(m & (1u << t))) t++; } }
    else t = sv_cur_track ? sv_cur_track() : 8u;
    if (t >= 8u) return;
    int multi = (m & (m - 1u)) != 0u, mode = LAST_LFO() ? 1 : (multi && um_multi_lfo) ? um_multi_lfo() : 0;
    int32_t src = mode == 1 ? (int32_t)s->sel : mode == 2 ? (int32_t)t : mode >= 3 && mode <= 10 ? mode - 3 : -1;
    uint32_t L = src < 0 ? t : (uint32_t)src;
    s->sel = (uint8_t)L; s->view_t = (uint8_t)(t == L ? 8u : t);
}
/* 055c: Menue „Master FX“ (Shift + View) – am Geraet: Bildschirm MENU_VT, Knoten +0x2C, Name „Master FX“, item == parent */
static int is_fx_node(uint32_t n) {
    if (!RAM_OK(n) || R32(n) != ITEM_VT) return 0;
    uint32_t a = R32(n + 0x10u);
    if (a < 0x1000u || a >= 0x20040000u) return 0;
    static const char want[] = "Master FX";
    const char *nm = (const char *)a;
    for (uint32_t i = 0; i < sizeof(want); i++) if (nm[i] != want[i]) return 0;
    return 1;
}
#define FX_NODE 0x20001E5Cu   /* Menueknoten „Master FX“ (statisch, MenuItem_ctor in FUN_00035c34 … am Geraet gelesen) */
static void menu_sync(uint32_t ctl) { lfo_page_sync(R32(R32(ctl) + 0x2FCu)); }   /* Seite/Reiter sofort umschalten */
/* LFO-Seite oeffnen; from = Reiter, von dem aus (Band gleitet von dort), 1 = ohne Gleiten */
static int tab_open(volatile ls_t *s, uint32_t from) {
    uint32_t scr = 0, ctl = ctl_of(&scr);
    if (!ctl) return 0;
    uint32_t n = node_of(s);
    if (!n) return 0;
    R32(n + 0x54u) = 0;                                   /* 055e: Listenauswahl des leeren Knotens (−1 → Haenger beim Zeichnen) */
    pick_current(s);
    tab_go(s, from, 1u);
    MENU_OPEN(ctl, n);
    menu_sync(ctl);
    return 1;
}
static void go_fx(volatile ls_t *s) {
    uint32_t scr = 0, ctl = ctl_of(&scr);
    if (!ctl) return;
    if (!is_fx_node(FX_NODE)) { MENU_CLOSE(ctl); menu_sync(ctl); return; }
    tab_go(s, 1u, 0u);
    MENU_OPEN(ctl, FX_NODE);
    menu_sync(ctl);
}
static void tab_close(void) {
    uint32_t scr = 0, ctl = ctl_of(&scr);
    if (ctl && RAM_OK(scr) && R32(scr) == MENU_VT) { MENU_CLOSE(ctl); menu_sync(ctl); }
}
/* aus lr_button_hook (lrec.c), vor der DS-Seite. 1 = verbraucht.
 * btn 0 = links oben, 3 = links unten, 5 = Copy, 7 = Back, 10 = Shift, 11 = View, 12 = Encoder-Taster;
 * ev 0 = gedrueckt, 1 = losgelassen, 2 = Wiederholung.  055d (Geraet 07.12.):
 *   Reiter-Band FX | LFO: links oben = Reiter davor, links unten = Reiter danach (nie Encoder-Enter der Firmware).
 *   LFO-Seite: Back oder Shift + View → Hauptansicht (LFO ist kein Untermenue von FX), Encoder-Taster gesperrt (Haenger).
 *   Master FX: Shift + View → zu. Ansicht: Shift + View oeffnet den zuletzt genutzten Reiter (LFO; FX = Firmware).
 *   LFO-Seite: Copy = Copy, Shift + Copy = Paste (lang = an alle). */
static int lfo_page_button_(uint32_t btn, uint32_t ev, uint32_t shift);
int lfo_page_button(uint32_t btn, uint32_t ev, uint32_t shift) {
    return lfo_page_button_(btn, ev, shift);
}
static int lfo_page_button_(uint32_t btn, uint32_t ev, uint32_t shift) {
    volatile ls_t *s = st();
    if (!s || btn >= 16u) return 0;
    uint32_t bit = 1u << btn;
    int open = lfo_page_open();
    if (btn == 5u && (open || s->holding)) {
        if (ev == 0u) {
            if (!shift) lfo_copy();
            else { s->holding = 1; s->hold_done = 0; s->hold_t = MILLIS(); s->chg = 1; }
        } else if (ev == 2u) hold_check(s);
        else if (ev == 1u && s->holding) { if (!s->hold_done) lfo_paste(0); s->holding = 0; s->chg = 1; }
        return 1;
    }
    if (s->key_own & bit) { if (ev == 1u) s->key_own = (uint16_t)(s->key_own & ~bit); return 1; }   /* Rest eines verbrauchten Drucks */
    if (ev != 0u) return (open && (btn == 12u || btn == 6u)) ? 1 : 0;   /* Encoder-Druck auf der Seite: auch Rest-Ereignisse */
    uint32_t scr = 0, ctl = ctl_of(&scr);
    int menu = ctl && RAM_OK(scr) && R32(scr) == MENU_VT;
    int fx = menu && is_fx_node(R32(scr + 0x2Cu));
    if (open) {
        if (btn == 0u && !shift) { s->key_own = (uint16_t)(s->key_own | bit); go_fx(s); return 1; }
        /* 055g: Encoder-Druck kommt als Taste 6 (am Geraet per Absturz-Faenger: Menue → Enter FUN_00044298 auf dem leeren
         * LFO-Knoten → BusFault). Nie an das Menue. */
        if ((btn == 3u && !shift) || btn == 12u || btn == 6u) { s->key_own = (uint16_t)(s->key_own | bit); return 1; }
        if (btn == 7u || btn == 11u) { s->key_own = (uint16_t)(s->key_own | bit); s->last_tab = 1u; tab_close(); return 1; }   /* 14.12. B18: View auch ohne Shift = zur Hauptansicht, kein View-Toggle im Hintergrund */
        return 0;
    }
    if (fx) {
        if (btn == 0u && !shift) { s->key_own = (uint16_t)(s->key_own | bit); return 1; }          /* erster Reiter */
        if (btn == 3u && !shift) { s->key_own = (uint16_t)(s->key_own | bit); tab_open(s, 0u); return 1; }
        if (btn == 11u) { s->key_own = (uint16_t)(s->key_own | bit); s->last_tab = 0u; tab_close(); return 1; }   /* 14.12. B18 (Nutzer): View im Master-FX = zurueck, ohne Toggle */
        return 0;
    }
    if (btn == 11u && shift && !menu && ctl && s->last_tab == 1u) {   /* Ansicht: zuletzt LFO → direkt dorthin */
        s->key_own = (uint16_t)(s->key_own | bit); tab_open(s, 1u); return 1;
    }
    return 0;
}

/* 055e: Encoder drehen auf der Seite (aus sv_enc_hook): nie an die Firmware – das Menue wuerde die Auswahl des leeren
 * Knotens auf −1 setzen (FUN_00036834) und beim Neuzeichnen haengen. Spaeter: Seiten blaettern. */
int lfo_page_enc(int delta) {
    volatile ls_t *s = st();
    if (!lfo_page_open()) return 0;
    if (s && delta) {                                     /* 055h/i: Seite der Ziele */
        int32_t x = (int32_t)pg_cur(s) + (delta > 0 ? 1 : -1), n = (int32_t)pg_n(s);
        x = x < 0 ? 0 : x >= n ? n - 1 : x;
        if (s->pg != (uint8_t)x) { s->pg = (uint8_t)x; s->chg = 1; }
    }
    uint32_t n = s ? s->node : 0u;
    if (RAM_OK(n) && R32(n) == ITEM_VT) R32(n + 0x54u) = 0;
    return 1;
}
int lfo_page_touch(uint32_t knob, int ev) {
    volatile ls_t *s;
    if (!lfo_page_open() || !(s = st())) return 0;
    if (knob < 15u) {
        uint32_t now = MILLIS();
        if (ev == 0) {
            s->foc = (uint8_t)(knob + 1u); s->chg = 1;
            s->del_v = 0; s->del_k = sv_shift && sv_shift() && del_slot(s, knob) >= 0 ? (uint8_t)(knob + 1u) : 0u;   /* F19: „Delete“ */
            if (s->del_k) s->rs_k = 0;                    /* hier kein Shift + Doppel-Tippen (= alle Ziele aus): zu leicht aus Versehen */
            else if (s->rs_k == knob + 1u && s->rs_done && now - s->rs_t <= TAP_GAP) {   /* 055h: zweites Tippen → Reset */
                s->rs_k = 0; s->rs_done = 0;
                reset_field(s, knob, sv_shift && sv_shift() ? 1u : 0u);
            } else { s->rs_k = (uint8_t)(knob + 1u); s->rs_t = now; s->rs_done = 0; }
        } else if (ev == 1 && s->del_k == knob + 1u) {
            s->del_k = 0; s->del_v = 0; s->rs_k = 0; s->chg = 1;
        } else if (ev == 1 && s->rs_k == knob + 1u && !s->rs_done) {
            if (now - s->rs_t <= TAP_MAX) { s->rs_done = 1; s->rs_t = now; }   /* kurzes Tippen: auf das zweite warten */
            else s->rs_k = 0;                                                   /* Halten (Feindrehen) ist kein Tippen */
        }
    }
    return 1;
}

/* 055h: Reset per Doppel-Tippen (vorher Halten, 055d – kollidierte mit Feindrehen, Nutzer 07.12.): Feld → Standard;
 * LFO-Knob → ganzer LFO; Shift → alle Ziele des LFO aus. */
static void targets_off(volatile ls_t *s, uint32_t L) {
    for (uint32_t t = 0; t < 8u; t++) for (uint32_t k = 0; k < TGT_N; k++) AMT(s, L, t, k) = 0;
}
static void reset_field(volatile ls_t *s, uint32_t k, uint32_t shift) {
    lfo_dirty();
    uint32_t L = s->sel;
    if (shift) { targets_off(s, L); remask(s); page_msg(s, "LFO", L + 1u, " targets off", 0); return; }
    char nm[12], val[16]; int32_t bar; int bi;
    int named = (int)lfo_field(s, k, nm, val, &bar, &bi);
    switch (k >= 12u && !MODK(s, k) ? 99u : k) {
    case 0:
        s->form[L] = 0; s->rate[L] = RATE_DEF; s->mhz[L] = 0; s->sync[L] = 0; s->restart[L] = 1; s->pol[L] = 0; s->mod_to[L] = 0; s->mod_amt[L] = 0;
        targets_off(s, L); remask(s); recalc(s);
        page_msg(s, "LFO", L + 1u, " reset", 0); return;
    case 1: s->form[L] = 0; break;
    case 2: if (s->sync[L]) s->sync[L] = SYNC_DEF + 1u; else { s->rate[L] = RATE_DEF; s->mhz[L] = 0; } break;
    case 3: s->sync[L] = 0; break;
    case 4: s->restart[L] = 1; break;
    case 12: s->pol[L] = 0; break;
    case 13: s->mod_to[L] = 0; break;
    case 14: s->mod_amt[L] = 0; break;
    default: {
        int32_t sl = K2S(s, k); if (sl < 0) return;
        AMT(s, L, show_t(s), (uint32_t)sl) = 0;
        remask(s);                                       /* DS-Feld bleibt (Off), weg nur per Delete (F19) */
    } }
    recalc(s);
    if (named) {
        char m[24]; uint32_t n = put_s(m, 0, nm); n = put_s(m, n, " reset"); m[n] = 0;
        page_msg(s, m, 0, 0, 0);
    }
}

/* Hauptschleife: Zustand anlegen, Tempo lesen, Seite fuehren */
uint32_t lfo_bpm_x10(void) __attribute__((weak));
void lfo_poll(void) {
    volatile ls_t *s = lfo_state();
    if (s && lfo_bpm_x10) { uint32_t b = lfo_bpm_x10(); if (b) s->bpm10 = b; }
    if (s) track_first(s);                                /* 055: First Track (Multi LFO) */
    if (s && s->holding) { if (!lfo_page_open()) s->holding = 0; else hold_check(s); }
    if (s) recalc(s);                                     /* Rate/Sync/Tempo → Phasenschritt */
#ifndef HOST_TEST
    uint32_t ui = sv_ui ? sv_ui() : 0u, scr = 0;
    if (RAM_OK(ui)) {
        uint32_t m = R32(ui + 8u);
        if (RAM_OK(m)) scr = R32(m + 0x2FCu);
    }
    lfo_page_sync(scr);
#endif
}
