/* envyu DS – Bearbeiten eines DS-Presets. Siehe ds_edit.h. Keine Bibliotheksaufrufe (Gerätecode), keine globalen Variablen. */
#include "ds_edit.h"
#include "ds_play.h"

#define CLAMPU(x, a, b) ((x) < (a) ? (a) : (x) > (b) ? (b) : (x))
#define MIN255(x) ((x) > 255u ? 255u : (x))

/* Free: Seite → x[]. Mod ist bipolar (links Rauschen, rechts Sinus, Mitte aus) und belegt MODE + MODAMT. */
enum { FK_PITCH, FK_WAVE, FK_DECAY, FK_SWEEP, FK_SWTIME, FK_MOD, FK_MODRATE, FK_RING, FK_RATIO, FK_NCOLOR, FK_FILTER,
       FK_CUTOFF, FK_RESO, FK_NDECAY, FK_MIX, FK_N };
static const char *const k_free_names[FK_N] = { "Pitch", "Wave", "Decay", "Sweep", "Sweep T", "Mod", "Mod Rate", "Ring",
                                                "Ratio", "Metal", "Filter", "Cutoff", "Reso", "N Decay", "Mix" };   /* 052: ≤ 8 Zeichen (64-px-Felder) */
static const uint8_t k_free_x[FK_N] = { DS_F_PITCH, DS_F_WAVE, DS_F_DECAY, DS_F_PENV, DS_F_PDEC, DS_F_MODAMT, DS_F_MODRATE,
                                        DS_F_RING, DS_F_RATIO, DS_F_NCOLOR, DS_F_FMODE, DS_F_CUTOFF, DS_F_RESO, DS_F_NDECAY, DS_F_MIX };

/* Rezept-Modelle (052, Nutzer 24.11.): 5–7 Felder je Modell. Quelle: T/D/S = tone/decay/snap (float), sonst x[DS_R_*]. */
enum { RS_SGN = 64, RS_T = 100, RS_D, RS_S };   /* 16.12.: RS_SGN | x-Index = vorzeichenbehaftet gespeichert (0 = Mitte 128).
 * Neue Felder immer HINTEN anhaengen: LFO-Ziele (engines.cfg) und Gewohnheit haengen an der Nummer. */
typedef struct { const char *name; uint8_t src; uint8_t fmt; } rf_t;     /* fmt: 0 %, 1 Halbtöne, 2 Bursts, 3 Ratio, 4 ±% */
#define RF_END { 0, 0, 0 }
static const rf_t k_kick[]    = { {"Pitch", DS_R_PITCH, 1}, {"Tone", RS_T, 0}, {"Decay", RS_D, 0}, {"Click", DS_R_A, 0}, {"Punch", DS_R_B, 0}, {"Accent", DS_R_ACCENT, 0}, {"Sweep", DS_R_D, 0}, RF_END };
static const rf_t k_kick2[]   = { {"Pitch", DS_R_PITCH, 1}, {"Tone", RS_T, 0}, {"Decay", RS_D, 0}, {"Dirt", DS_R_A, 0}, {"FM Amt", DS_R_B, 0}, {"FM Decay", DS_R_C, 0}, {"Accent", DS_R_ACCENT, 0}, RF_END };
static const rf_t k_snare[]   = { {"Pitch", DS_R_PITCH, 1}, {"Tone", RS_T, 0}, {"Decay", RS_D, 0}, {"Snappy", RS_S, 0}, {"Accent", DS_R_ACCENT, 0}, {"N Decay", RS_SGN | DS_R_D, 4}, RF_END };
static const rf_t k_snare2[]  = { {"Pitch", DS_R_PITCH, 1}, {"FM", RS_T, 0}, {"Decay", RS_D, 0}, {"Snappy", RS_S, 0}, {"Accent", DS_R_ACCENT, 0}, {"N Decay", RS_SGN | DS_R_D, 4}, RF_END };
static const rf_t k_hat[]     = { {"Pitch", DS_R_PITCH, 1}, {"Tone", RS_T, 0}, {"Decay", RS_D, 0}, {"Noise", RS_S, 0}, {"Accent", DS_R_ACCENT, 0}, {"Metal", RS_SGN | DS_R_D, 4}, RF_END };
static const rf_t k_clap[]    = { {"Tone", RS_T, 0}, {"Decay", RS_D, 0}, {"Spread", RS_S, 0}, {"Bursts", DS_R_A, 2}, {"Accent", DS_R_ACCENT, 0}, {"Pitch", DS_R_PITCH, 1}, {"Tail", RS_SGN | DS_R_D, 4}, RF_END };
static const rf_t k_tom[]     = { {"Pitch", DS_R_PITCH, 1}, {"Tone", RS_T, 0}, {"Decay", RS_D, 0}, {"Click", DS_R_A, 0}, {"Sweep", RS_S, 0}, {"Accent", DS_R_ACCENT, 0}, {"Noise", DS_R_D, 0}, RF_END };
static const rf_t k_cowbell[] = { {"Pitch", DS_R_PITCH, 1}, {"Tone", RS_T, 0}, {"Decay", RS_D, 0}, {"Ratio", DS_R_A, 3}, {"Accent", DS_R_ACCENT, 0}, {"Attack", RS_SGN | DS_R_D, 4}, RF_END };
static const rf_t *recipe(uint32_t m) {
    switch (m) {
    case DS_KICK: return k_kick; case DS_KICK2: return k_kick2; case DS_SNARE: return k_snare; case DS_SNARE2: return k_snare2;
    case DS_HAT: return k_hat; case DS_CLAP: return k_clap; case DS_TOM: return k_tom; case DS_COWBELL: return k_cowbell;
    default: return 0;
    }
}

uint32_t ds_edit_count(uint32_t m) {
    if (m == DS_FREE) return FK_N;
    const rf_t *r = recipe(m);
    uint32_t n = 0; while (r && r[n].name) n++;
    return n;
}
const char *ds_edit_name(uint32_t m, uint32_t k) {
    if (k >= ds_edit_count(m)) return "";
    if (m == DS_FREE) return k_free_names[k];
    return recipe(m)[k].name;
}
uint32_t ds_edit_kind(uint32_t m, uint32_t k) {
    if (m != DS_FREE) return DS_PK_LIN;
    return k == FK_MOD ? DS_PK_BIPOLAR : k == FK_FILTER ? DS_PK_CHOICE : DS_PK_LIN;
}
/* Feld auf der Seite (Knob-Nummer, zeilenweise wie das Bedienfeld): Free 0…14; Rezepte ab der mittleren Reihe lückenlos
 * (5–9, dann 10–11; Nutzer 24.11.: keine leere erste Spalte). Obere Reihe (Master Volume, Note, Sample …) bleibt frei. */
int32_t ds_edit_slot_param(uint32_t m, uint32_t slot) {
    if (m == DS_FREE) return slot < FK_N ? (int32_t)slot : -1;
    static const uint8_t k_slots[7] = { 5, 6, 7, 8, 9, 10, 11 };
    uint32_t n = ds_edit_count(m);
    for (uint32_t i = 0; i < n && i < 7u; i++) if (k_slots[i] == slot) return (int32_t)i;
    return -1;
}

static inline uint32_t f2u8(float x) { x = x < 0.0f ? 0.0f : x > 1.0f ? 1.0f : x; return (uint32_t)(x * 255.0f + 0.5f); }
static inline float *recipe_field(ds_par_t *p, uint32_t src) { return src == RS_T ? &p->tone : src == RS_D ? &p->decay : &p->snap; }

uint32_t ds_edit_get(const ds_par_t *p, uint32_t k) {
    uint32_t m = p->model;
    if (k >= ds_edit_count(m)) return 0;
    if (m != DS_FREE) {
        uint32_t src = recipe(m)[k].src;
        return src >= RS_T ? f2u8(*recipe_field((ds_par_t *)p, src)) : src & RS_SGN ? p->x[src & 15u] ^ 0x80u : p->x[src];
    }
    if (k == FK_MOD) {
        uint32_t a = p->x[DS_F_MODAMT] >> 1;               /* 0…127 */
        return a == 0u ? 128u : p->x[DS_F_MODE] >= 128u ? 128u - a : 128u + a;
    }
    return p->x[k_free_x[k]];
}
void ds_edit_set(ds_par_t *p, uint32_t k, uint32_t v) {
    uint32_t m = p->model;
    if (k >= ds_edit_count(m)) return;
    v = MIN255(v);
    if (m != DS_FREE) {
        uint32_t src = recipe(m)[k].src;
        if (src >= RS_T) *recipe_field(p, src) = (float)v * (1.0f / 255.0f); else if (src & RS_SGN) p->x[src & 15u] = (uint8_t)(v ^ 0x80u); else p->x[src] = (uint8_t)v;
        return;
    }
    if (k == FK_MOD) {
        if (v == 128u) { p->x[DS_F_MODAMT] = 0; return; }
        if (v < 128u) { p->x[DS_F_MODE] = 255; p->x[DS_F_MODAMT] = (uint8_t)MIN255((128u - v) * 2u); }
        else { p->x[DS_F_MODE] = 0; p->x[DS_F_MODAMT] = (uint8_t)MIN255((v - 128u) * 2u); }
        return;
    }
    if (k == FK_FILTER) v = v < 85u ? 42u : v < 170u ? 128u : 213u;   /* auf die Mitte der Wahl rasten */
    p->x[k_free_x[k]] = (uint8_t)v;
}

/* ---------- Text ---------- */
typedef struct { char *o; uint32_t n, cap; } sb_t;
static void sb_c(sb_t *b, char c) { if (b->n + 1u < b->cap) b->o[b->n++] = c; b->o[b->n < b->cap ? b->n : b->cap - 1u] = 0; }
static void sb_s(sb_t *b, const char *s) { while (*s) sb_c(b, *s++); }
static void sb_u(sb_t *b, uint32_t v) { char t[10]; uint32_t i = 0; do { t[i++] = (char)('0' + v % 10u); v /= 10u; } while (v && i < 10u); while (i) sb_c(b, t[--i]); }
static void sb_hz(sb_t *b, float hz) {                     /* "85 Hz", "1.2 kHz", "16 kHz" */
    if (hz < 1000.0f) { sb_u(b, (uint32_t)(hz + 0.5f)); sb_s(b, " Hz"); return; }
    uint32_t d = (uint32_t)(hz / 100.0f + 0.5f);
    sb_u(b, d / 10u); if (d < 100u) { sb_c(b, '.'); sb_u(b, d % 10u); } sb_s(b, " kHz");
}
static void sb_ms(sb_t *b, float s) {                      /* "8 ms", "1.2 s" */
    if (s < 1.0f) { sb_u(b, (uint32_t)(s * 1000.0f + 0.5f)); sb_s(b, " ms"); return; }
    uint32_t d = (uint32_t)(s * 10.0f + 0.5f); sb_u(b, d / 10u); sb_c(b, '.'); sb_u(b, d % 10u); sb_s(b, " s");
}
static void sb_pc(sb_t *b, uint32_t v) { sb_u(b, (v * 100u + 127u) / 255u); sb_s(b, " %"); }

void ds_edit_text(const ds_par_t *p, uint32_t k, char *out, uint32_t cap) {
    if (!out || !cap) return;
    sb_t b = { out, 0, cap }; out[0] = 0;
    uint32_t m = p->model;
    if (k >= ds_edit_count(m)) return;
    uint32_t v = ds_edit_get(p, k);
    const float x = (float)v * (1.0f / 255.0f);
    if (m != DS_FREE) {
        uint32_t fmt = recipe(m)[k].fmt;
        if (fmt == 1u) { int32_t st = ((int32_t)v - 128) * 12 / 128; if (st > 0) sb_c(&b, '+'); if (st < 0) { sb_c(&b, '-'); st = -st; } sb_u(&b, (uint32_t)st); sb_s(&b, " st"); }
        else if (fmt == 2u) { sb_u(&b, 2u + (v * 4u + 127u) / 255u); sb_s(&b, "x"); }
        else if (fmt == 3u) { uint32_t r = 120u + (v * 80u + 127u) / 255u; sb_c(&b, 'x'); sb_u(&b, r / 100u); sb_c(&b, '.'); sb_u(&b, (r / 10u) % 10u); sb_u(&b, r % 10u); }
        else if (fmt == 4u) { int32_t st = ((int32_t)v - 128) * 100 / (v > 128u ? 127 : 128); if (st > 0) sb_c(&b, '+'); if (st < 0) { sb_c(&b, '-'); st = -st; } sb_u(&b, (uint32_t)st); sb_s(&b, " %"); }
        else sb_pc(&b, v);
        return;
    }
    switch (k) {
    case FK_PITCH: sb_hz(&b, 20.0f * ds_exp2(x * 8.0f)); break;
    case FK_WAVE: {
        static const char *const w[4] = { "Sine", "Tri", "Saw", "Square" };
        float z = x * 3.0f; uint32_t i = (uint32_t)z; float f = z - (float)i;
        if (i >= 3u) { sb_s(&b, w[3]); break; }
        if (f < 0.02f) { sb_s(&b, w[i]); break; }
        if (f > 0.98f) { sb_s(&b, w[i + 1u]); break; }
        sb_s(&b, w[i]); sb_c(&b, '>'); sb_s(&b, w[i + 1u]);   /* Überblendung, z. B. "Sine>Tri" */
        break;
    }
    case FK_DECAY: sb_ms(&b, 0.003f * ds_exp2(x * 9.5f)); break;
    case FK_SWEEP: sb_c(&b, '+'); sb_u(&b, (uint32_t)(x * x * 60.0f + 0.5f)); sb_s(&b, " st"); break;
    case FK_SWTIME: sb_ms(&b, 0.001f * ds_exp2(x * 9.0f)); break;
    case FK_MOD:
        if (v == 128u) { sb_s(&b, "Off"); break; }
        sb_s(&b, v < 128u ? "Noise " : "Sine "); sb_u(&b, ((v < 128u ? 128u - v : v - 128u) * 100u + 63u) / 127u); break;
    case FK_MODRATE: sb_hz(&b, 0.5f * ds_exp2(x * 12.0f)); break;
    case FK_RATIO: { uint32_t r = (uint32_t)(50.0f * ds_exp2(x * 4.0f) + 0.5f); sb_c(&b, 'x'); sb_u(&b, r / 100u); sb_c(&b, '.'); sb_u(&b, (r / 10u) % 10u); sb_u(&b, r % 10u); break; }
    case FK_NCOLOR: if (v == 0u) sb_s(&b, "White"); else if (v == 255u) sb_s(&b, "Metal"); else { sb_s(&b, "Metal "); sb_pc(&b, v); } break;
    case FK_FILTER: sb_s(&b, v < 85u ? "LP" : v < 170u ? "BP" : "HP"); break;
    case FK_CUTOFF: sb_hz(&b, 40.0f * ds_exp2(x * 9.0f)); break;
    case FK_NDECAY: sb_ms(&b, 0.002f * ds_exp2(x * 9.5f)); break;
    case FK_MIX: if (v == 0u) sb_s(&b, "Osc"); else if (v == 255u) sb_s(&b, "Noise"); else { sb_s(&b, "Noise "); sb_pc(&b, v); } break;
    default: sb_pc(&b, v); break;
    }
}

/* ---------- Mutate ---------- */
static inline uint32_t lcg(uint32_t *r) { *r = *r * 1664525u + 1013904223u; return *r >> 8; }   /* 24 Bit */

void ds_edit_mutate(ds_par_t *p, uint32_t seed, uint32_t amount) {
    uint32_t r = seed ^ 0x9E3779B9u, n = ds_edit_count(p->model);
    amount = MIN255(amount);
    for (uint32_t k = 0; k < n; k++) {
        uint32_t kind = ds_edit_kind(p->model, k);
        int32_t v = (int32_t)ds_edit_get(p, k);
        if (kind == DS_PK_CHOICE) {                         /* Wahl nur selten wechseln (bei amount 40 ≈ 8 %) */
            if ((lcg(&r) & 255u) < amount / 2u) v = (int32_t)(lcg(&r) % 3u) * 85 + 42;
        } else {
            /* Dreiecksverteilung (Summe zweier Zufallszahlen): kleine Schritte häufig, große selten; ± amount/2 */
            int32_t d = (int32_t)(lcg(&r) & 255u) + (int32_t)(lcg(&r) & 255u) - 255;   /* −255…+255 */
            v += d * (int32_t)amount / 510;
            if (kind == DS_PK_BIPOLAR && ds_edit_get(p, k) == 128u && (lcg(&r) & 3u)) v = 128;   /* aus bleibt meist aus */
        }
        ds_edit_set(p, k, (uint32_t)CLAMPU(v, 0, 255));
    }
}

/* ---------- WAV ---------- */
void ds_wav_begin(ds_wav_t *w, const ds_par_t *p, uint32_t seed) {
    w->p = *p; w->pos = 0; w->done = 0;
    ds_init(&w->v, seed);
    ds_trigger(&w->v, &w->p);
}
uint32_t ds_wav_next(ds_wav_t *w, int16_t *out, float *tmp) {
    if (w->done) return 0;
    if (w->pos == 0) { ds_sig_write_preset(out, &w->p); w->pos = DS_HDR_LEN; return DS_HDR_LEN; }
    if (!ds_render(&w->v, &w->p, tmp, out, DS_BLOCK)) w->done = 1;   /* letzter Block (leise) wird noch geschrieben */
    w->pos += DS_BLOCK;
    return DS_BLOCK;
}
uint32_t ds_render_wav(const ds_par_t *p, uint32_t seed, int16_t *buf, uint32_t max, float *tmp) {
    ds_wav_t w;
    ds_wav_begin(&w, p, seed);
    uint32_t n = ds_wav_next(&w, buf, tmp);
    while (n + DS_BLOCK <= max) { uint32_t k = ds_wav_next(&w, buf + n, tmp); if (!k) break; n += k; }
    return n;
}
