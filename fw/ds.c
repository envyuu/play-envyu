/* envyu DS – Drum-Synth-Engine, Kern. Siehe ds.h, README.md und NOTICE.md.
 *
 * STATUS v0.5 (Stand 17.11.2026): Grundstein. Host- und Emulator-getestet, NICHT auf dem Gerät gelaufen.
 * Wiedereinstieg: README.md „Wiedereinstieg“, Tests: ./run_tests.sh. Stand vor der CPU-Optimierung: orig_v1/.
 *
 * Kick, Kick 2, Snare, Snare 2, Hat: Algorithmen nach Plaits (plaits/dsp/drums, Copyright 2016 Émilie Gillet, MIT),
 * angepasst an 44,1 kHz, C statt C++, ohne Sustain-Modus, ohne Lookup-Tabellen (exp2/sin als Polynome).
 * Clap, Cowbell, Tom-Abbildung, Drive und Ende-Erkennung: eigen (envyu, MIT).
 *
 * Regeln für den Gerätecode: keine Bibliotheksaufrufe (build prüft), keine globalen Variablen
 * (.data/.bss verboten, Zustand nur in ds_voice_t), keine Schleifen ohne feste Grenze.
 *
 * Laufzeit (M4F): Jede Render-Funktion kopiert ihren Zustand in eine lokale Struktur und schreibt ihn am Ende zurück.
 * So hält der Compiler ihn in Registern; sonst erzwingt der Ausgabezeiger (float *) wegen möglichem Aliasing
 * Laden/Speichern je Sample.
 */
#include "ds.h"

#define FS DS_FS
#define ABS(x) __builtin_fabsf(x)
#define MIN(a, b) ((a) < (b) ? (a) : (b))
#define MAX(a, b) ((a) > (b) ? (a) : (b))
#define CLAMP(x, a, b) ((x) < (a) ? (a) : (x) > (b) ? (b) : (x))
#define ONE_POLE(o, i, c) (o) += (c) * ((i) - (o))
#define PI_F 3.14159265f
#define DS_MAXBLK 3445u                              /* 10 s */
#define RND(r) ((r) = (r) * 1664525u + 1013904223u, (float)((r) >> 8) * (1.0f / 16777216.0f))

/* ---------- Hilfen ---------- */

static inline int32_t ifloor(float x) { int32_t i = (int32_t)x; return (x < (float)i) ? i - 1 : i; }

/* 2^x, Fehler < 2e-7 relativ im Bereich ±126 (Minimax-Polynom 5. Grades) */
float ds_exp2(float x) {
    x = CLAMP(x, -126.0f, 126.0f);
    int32_t i = ifloor(x);
    float f = x - (float)i;
    float p = 1.0f + f * (0.69315159f + f * (0.24016435f + f * (0.05579382f + f * (0.00903105f + f * 0.00185881f))));
    union { float f; uint32_t u; } v;
    v.u = (uint32_t)(i + 127) << 23;
    return v.f * p;
}
float ds_semis(float s) { return ds_exp2(s * (1.0f / 12.0f)); }

/* sin(2π·x) für x in [0, 1) (Parabel + Korrektur, Fehler ~1e-3) */
static inline float sin01(float x) {
    if (x >= 0.5f) x -= 1.0f;
    float y = 8.0f * x - 16.0f * x * ABS(x);
    return 0.225f * (y * ABS(y) - y) + y;
}
float ds_sin2pi(float ph) { return sin01(ph - (float)ifloor(ph)); }

static inline float soft_limit(float x) { return x * (27.0f + x * x) / (27.0f + 9.0f * x * x); }
static inline float soft_clip(float x) { return x < -3.0f ? -1.0f : x > 3.0f ? 1.0f : soft_limit(x); }
/* 1/d ohne Division (d > 0, normal): Exponenten-Trick + Newton-Schritte. magic als Parameter, damit der Compiler die
   32-Bit-Konstante vor der Schleife in einem Register hält. 1 Schritt: Fehler < 1,5 %, 2 Schritte: < 3e-4. */
static inline float rcp_nr(float d, uint32_t magic) {
    union { float f; uint32_t u; } v;
    v.f = d; v.u = magic - v.u;
    return v.f * (2.0f - d * v.f);
}
#define RCP_MAGIC 0x7EF311C7u
/* soft_clip mit Näherung des Kehrwerts (nur für den Hochlastzweig; Verstärkungsfehler < 1,5 %, glatt) */
static inline float soft_clip_fast(float x, uint32_t magic) {
    float x2 = x * x;
    if (x2 >= 9.0f) return x < 0.0f ? -1.0f : 1.0f;
    return x * (27.0f + x2) * rcp_nr(27.0f + 9.0f * x2, magic);
}
static inline float diode(float x) { if (x >= 0.0f) return x; x *= 2.0f; return 0.7f * x / (1.0f + ABS(x)); }

static inline int32_t sat16(int32_t x) {
#if defined(__ARM_ARCH_7EM__)
    __asm__("ssat %0, #16, %1" : "=r"(x) : "r"(x));
    return x;
#else
    return x > 32767 ? 32767 : x < -32768 ? -32768 : x;
#endif
}

/* float → int32: auf dem M4F sättigt vcvt selbst (kein Vergleich nötig), auf dem Host vorher klemmen */
static inline int32_t f2i(float x) {
#if defined(__ARM_ARCH_7EM__)
    int32_t r;
    __asm__("vcvt.s32.f32 %1, %1\n\tvmov %0, %1" : "=r"(r), "+t"(x));
    return r;
#else
    return (int32_t)CLAMP(x, -40000.0f, 40000.0f);
#endif
}

/* tan(π f), drei Näherungen wie stmlib (DIRTY < 8 kHz, FAST 16 Hz…16 kHz, ACCURATE) */
static inline float tan_dirty(float f) { return f * (PI_F + 11.58394f * f * f); }
static inline float tan_fast(float f) { float f2 = f * f; return f * (PI_F + f2 * (10.10805f + f2 * 55.78739f)); }
static inline float tan_acc(float f) {
    float f2 = f * f;
    return f * (PI_F + f2 * (10.33537f + f2 * (40.82070f + f2 * (161.20531f + f2 * (86.46204f + f2 * 2799.88348f)))));
}
/* SVF (Zavalishin/stmlib). Gespeichert wird r+g statt r: spart eine Multiplikation je Sample. */
static inline void svf_g_q(ds_svf_t *s, float g, float q) { float r = 1.0f / q; s->g = g; s->r = r + g; s->h = 1.0f / (1.0f + r * g + g * g); }
/* dasselbe mit nur einer Division (für Koeffizienten je Sample): inv = 1/(q(q(1+g²)+g)), h = q²·inv, r = (q(1+g²)+g)·inv */
static inline void svf_g_q1(ds_svf_t *s, float g, float q) {
    float a = q * (1.0f + g * g) + g, inv = 1.0f / (q * a);
    s->g = g; s->h = q * q * inv; s->r = a * inv + g;
}
static inline void svf_step(ds_svf_t *s, float in, float *hp, float *bp, float *lp) {
    float h = (in - s->r * s->s1 - s->s2) * s->h;
    float b = s->g * h + s->s1;
    s->s1 = s->g * h + b;
    float l = s->g * b + s->s2;
    s->s2 = s->g * b + l;
    *hp = h; *bp = b; *lp = l;
}
static inline float svf_bp(ds_svf_t *s, float in) { float h, b, l; svf_step(s, in, &h, &b, &l); return b; }
static inline float svf_lp(ds_svf_t *s, float in) { float h, b, l; svf_step(s, in, &h, &b, &l); return l; }
static inline float svf_hp(ds_svf_t *s, float in) { float h, b, l; svf_step(s, in, &h, &b, &l); return h; }

/* ---------- Modelle: Namen, Grundton ---------- */

const char *ds_model_name(uint32_t m) {
    switch (m) {
    case DS_KICK: return "Kick"; case DS_KICK2: return "Kick 2"; case DS_SNARE: return "Snare"; case DS_SNARE2: return "Snare 2";
    case DS_HAT: return "Hat"; case DS_CLAP: return "Clap"; case DS_TOM: return "Tom"; case DS_COWBELL: return "Cowbell";
    case DS_FREE: return "Free";
    default: return "?";
    }
}
/* Frequenz bei Note 60 */
float ds_base_hz(uint32_t m) {
    switch (m) {
    case DS_KICK: return 48.0f; case DS_KICK2: return 52.0f; case DS_SNARE: return 185.0f; case DS_SNARE2: return 180.0f;
    case DS_HAT: return 160.0f; case DS_TOM: return 110.0f;
    default: return 1.0f;
    }
}

/* Startwerte je Modell: tone, decay, snap, drive (Vorschlag; gelten, solange der Knob auf dem Play-Standard steht) */
void ds_defaults(uint32_t m, ds_par_t *p) {
    float t = 0.5f, d = 0.5f, s = 0.4f;
    switch (m) {
    case DS_KICK:    t = 0.35f; d = 0.55f; s = 0.35f; break;
    case DS_KICK2:   t = 0.45f; d = 0.55f; s = 0.45f; break;
    case DS_SNARE:   t = 0.55f; d = 0.40f; s = 0.60f; break;
    case DS_SNARE2:  t = 0.40f; d = 0.45f; s = 0.55f; break;
    case DS_HAT:     t = 0.80f; d = 0.25f; s = 0.30f; break;
    case DS_CLAP:    t = 0.50f; d = 0.45f; s = 0.40f; break;
    case DS_TOM:     t = 0.40f; d = 0.50f; s = 0.40f; break;
    case DS_COWBELL: t = 0.50f; d = 0.35f; s = 0.00f; break;
    case DS_FREE:    t = 0.50f; d = 0.50f; s = 0.50f; break;   /* Makros neutral */
    default: m = DS_KICK; break;
    }
    p->model = (uint8_t)m; p->note = 60.0f; p->tone = t; p->decay = d; p->snap = s; p->drive = 0.0f; p->accent = 0.8f;
    /* Free-Standard: tiefer Sinus mit Pitch-Sweep und etwas Rauschklick ("Zap Kick"). Rezepte (052): Pitch 128, Accent 204
       (= bisheriges festes 0,8), Modellwerte so, dass der Klang dem bisherigen Makro-Stand entspricht. */
    static const uint8_t k_free[DS_NX] = { 50, 0, 180, 160, 140, 0, 0, 128, 0, 128, 0, 128, 190, 40, 60, 50 };
    for (uint32_t i = 0; i < DS_NX; i++) p->x[i] = m == DS_FREE ? k_free[i] : 0u;
    if (m != DS_FREE) {
        p->x[DS_R_PITCH] = 128u; p->x[DS_R_ACCENT] = 204u;
        switch (m) {
        case DS_KICK:    p->x[DS_R_A] = 255u; p->x[DS_R_B] = 102u; break;   /* snap 0,35 → afm 1,0 / sfm 0,4 */
        case DS_KICK2:   p->x[DS_R_A] = 86u; p->x[DS_R_B] = 230u; p->x[DS_R_C] = 0u; break;
        case DS_CLAP:    p->x[DS_R_A] = 128u; break;                         /* 4 Stöße */
        case DS_TOM:     p->x[DS_R_A] = 102u; break;                         /* snap 0,4 */
        case DS_COWBELL: p->x[DS_R_A] = 90u; break;                          /* 800/540 = 1,48 */
        default: break;
        }
    }
}
_Static_assert(DS_NX == sizeof(((ds_par_t *)0)->x), "DS_NX");

void ds_init(ds_voice_t *v, uint32_t seed) {
    uint8_t *b = (uint8_t *)v;
    for (uint32_t i = 0; i < sizeof(*v); i++) b[i] = 0;
    v->rnd = seed ? seed : 0x2545F491u;
    v->live = 1;
}

void ds_trigger(ds_voice_t *v, const ds_par_t *p) {
    uint32_t m = p->model < DS_NMODELS ? p->model : 0u;
    if (m != v->model) {                                /* Modellwechsel: Zustand leeren, Zufall behalten */
        uint32_t r = v->rnd;
        ds_init(v, r);
        v->model = (uint8_t)m;
    }
    v->trig = 1; v->quiet = 0; v->blocks = 0;
}

/* ---------- Kick / Tom (Plaits AnalogBassDrum) ---------- */

/* afm = Attack-FM (Pitch-Sprung im Anschlag), sfm = Self-FM (Punch: Frequenz steigt mit dem Pegel). Kick: beide aus Snap,
   Tom: schwächer. Zwei Phasen (Transiente je Sample, danach Koeffizienten alle 4 Samples): Optimierung 17.11. */
static void r_kick(ds_voice_t *v, float f0, float tone, float decay, float afm, float sfm, float sweep, float noise, float accent, float *out, uint32_t n) {
    typeof(v->u.k) k = v->u.k;
    /* 16.12.: Sweep = Tonhoehe faellt von bis zu 3 Oktaven ueber dem Grundton (τ 12…52 ms), 0 = aus (bitgleich) */
    const float sw_k = sweep > 0.0f ? f0 * (ds_exp2(sweep * 3.0f) - 1.0f) : 0.0f;
    const float sw_d = 1.0f - 1.0f / ((0.012f + 0.04f * sweep) * FS), sw_d2 = sw_d * sw_d, sw_d4 = sw_d2 * sw_d2;
    const int32_t kTrig = (int32_t)(1.0e-3f * FS), kFm = (int32_t)(6.0e-3f * FS);
    const float pulse_dec = 1.0f - 1.0f / (0.2e-3f * FS), pulse_flt = 1.0f / (0.1e-3f * FS);
    const float retrig_dec = 1.0f - 1.0f / (0.05f * FS);
    const float scale = 0.001f / f0;
    const float q = 1500.0f * ds_semis(decay * 80.0f);
    const float tone_f = MIN(4.0f * f0 * ds_semis(tone * 108.0f), 1.0f);
    const float leak = 0.08f * (tone + 0.25f);
    const float afm_k = 1.7f * afm * f0, sfm_k = 0.08f * sfm * f0;
    if (v->trig) {
        k.pulse_n = kTrig; k.fm_n = kFm;
        k.pulse_h = 3.0f + 7.0f * accent;
        k.lp_out = 0.0f;
        k.sw = 1.0f; k.nenv = 1.0f;
    }
    uint32_t i = 0;
    /* Phase 1: Transiente (Pulse 1 ms + Abklingen, FM 6 ms + Abklingen), je Sample wie im Original */
    while (i < n && (k.pulse_n || k.fm_n || ABS(k.pulse) > 1.0e-5f || ABS(k.pulse_lp) > 1.0e-5f || k.fm_lp > 1.0e-5f)) {
        float pulse;
        if (k.pulse_n) { --k.pulse_n; pulse = k.pulse_n ? k.pulse_h : k.pulse_h - 1.0f; k.pulse = pulse; }
        else { k.pulse *= pulse_dec; pulse = k.pulse; }
        ONE_POLE(k.pulse_lp, pulse, pulse_flt);
        pulse = diode((pulse - k.pulse_lp) + pulse * 0.044f);
        float fmp = 0.0f;
        if (k.fm_n) { --k.fm_n; fmp = 1.0f; k.retrig = k.fm_n ? 0.0f : -0.8f; }
        else k.retrig *= retrig_dec;
        ONE_POLE(k.fm_lp, fmp, pulse_flt);
        float punch = 0.7f + diode(10.0f * k.lp_out - 1.0f);
        float f = f0 + k.fm_lp * afm_k + punch * sfm_k;
        if (sw_k > 0.0f) { k.sw *= sw_d; f += k.sw * sw_k; }
        f = CLAMP(f, 0.0f, 0.4f);
        svf_g_q1(&k.res, tan_dirty(f), 1.0f + q * f);
        float hp, bp, lp;
        svf_step(&k.res, (pulse - k.retrig * 0.2f) * scale, &hp, &bp, &lp);
        k.lp_out = lp;
        ONE_POLE(k.tone_lp, pulse * leak + bp, tone_f);
        out[i++] = k.tone_lp;
    }
    /* Phase 2: eingeschwungen. Pulse und FM sind abgeklungen (< -100 dB), die Frequenz hängt nur noch langsam vom
       Pegel ab (Punch) → SVF-Koeffizienten (mit Division) nur alle 4 Samples, bei snap-FM = 0 gar nicht mehr. */
    if (i < n) {
        k.pulse = k.pulse_lp = k.fm_lp = 0.0f;
        const float rs = -0.2f * scale;
        if (k.sw * sw_k < 1.0e-3f * f0) k.sw = 0.0f;
        const int sw = k.sw * sw_k > 0.0f, mod = sfm_k != 0.0f || sw;
        if (!mod) svf_g_q1(&k.res, tan_dirty(CLAMP(f0, 0.0f, 0.4f)), 1.0f + q * CLAMP(f0, 0.0f, 0.4f));
        while (i < n) {
            uint32_t m = n - i < 4u ? n - i : 4u;
            if (mod) {
                float f = f0 + (0.7f + diode(10.0f * k.lp_out - 1.0f)) * sfm_k;
                if (sw) { k.sw *= sw_d4; f += k.sw * sw_k; }
                f = CLAMP(f, 0.0f, 0.4f);
                svf_g_q1(&k.res, tan_dirty(f), 1.0f + q * f);
            }
            for (uint32_t j = 0; j < m; j++) {
                k.retrig *= retrig_dec;
                float hp, bp, lp;
                svf_step(&k.res, k.retrig * rs, &hp, &bp, &lp);
                k.lp_out = lp;
                ONE_POLE(k.tone_lp, bp, tone_f);
                out[i++] = k.tone_lp;
            }
        }
    }
    if (sweep > 0.0f) { const float sg = 1.0f / (1.0f + sweep * (0.5f + 2.0f * sweep)); for (uint32_t j = 0; j < n; j++) out[j] *= sg; }   /* fallende Tonhoehe pumpt den Resonator auf → Pegel halten */
    if (noise > 0.0f && k.nenv > 1.0e-4f) {             /* 16.12.: Tom – Rauschanteil (Fell), eigene Huellkurve 20…110 ms, Farbe folgt Tone */
        uint32_t r = v->rnd;
        const float nd = 1.0f - 1.0f / ((0.02f + 0.09f * decay) * FS), nc = 0.08f + 0.4f * tone, ng = noise * noise * (0.3f + 0.7f * accent) * 0.55f;
        float e = k.nenv, lp = k.nlp;
        for (uint32_t j = 0; j < n; j++) { e *= nd; ONE_POLE(lp, 2.0f * RND(r) - 1.0f, nc); out[j] += lp * e * ng; }
        k.nenv = e; k.nlp = lp; v->rnd = r;
    }
    v->u.k = k;
}

/* ---------- Kick 2 (Plaits SyntheticBassDrum) ---------- */

static inline float distorted_sine(float ph, float pnoise, float dirt) {
    ph += pnoise * dirt;                                /* |pnoise·dirt| < 0,5 → ph in (-0,5, 1,5) */
    if (ph < 0.0f) ph += 1.0f; else if (ph >= 1.0f) ph -= 1.0f;
    float tri = (ph < 0.5f ? ph : 1.0f - ph) * 4.0f - 1.0f;
    float sine = 2.0f * tri / (1.0f + ABS(tri));
    float p2 = ph + 0.75f;
    float clean = sin01(p2 >= 1.0f ? p2 - 1.0f : p2);
    return sine + (1.0f - dirt) * (clean - sine);
}
static inline float transistor_vca(float s, float gain) { s = (s - 0.6f) * gain; return 3.0f * s / (2.0f + ABS(s)) + gain * 0.3f; }

#define K2_ATT 200       /* Samples (4,5 ms) mit voller Rate nach dem Anschlag: Halten (1 ms), FM-Halten (1,3 ms), Klick */

/* ein Sample mit voller Rate, wie das Original (Anschlag: Halten, Klick, Rauschen) */
static inline __attribute__((always_inline)) float k2_full(typeof(((ds_voice_t *)0)->u.k2) *kp, uint32_t *rp, float f0, float tone, float tone_f,
        float dirt, float fm_k, float fm_decay, float body_decay, float tr_decay) {
    typeof(*kp) k = *kp;
    uint32_t r = *rp;
    ONE_POLE(k.pnoise, RND(r) - 0.5f, 0.002f);
    if (k.fm_w) { --k.fm_w; k.phase = 0.25f; }
    else {
        k.fm *= fm_decay;
        k.phase += MIN(f0 * (1.0f + fm_k * k.fm_lp), 0.5f);
        if (k.phase >= 1.0f) k.phase -= 1.0f;
    }
    if (k.body_w) --k.body_w;
    else { k.body *= body_decay; k.tr *= tr_decay; }
    if (k.a_n > 0) --k.a_n;
    ONE_POLE(k.body_lp, k.body, 0.1f);
    ONE_POLE(k.tr_lp, k.tr, 0.1f);
    ONE_POLE(k.fm_lp, k.fm, 0.1f);
    float body = distorted_sine(k.phase, k.pnoise, dirt);
    /* Klick (SLOPE + Hochpass + Tiefpass 5 kHz) und Anschlagrauschen */
    float cin = k.body_w ? 0.0f : 1.0f, err = cin - k.c_lp;
    k.c_lp += (err > 0.0f ? 0.5f : 0.1f) * err;
    ONE_POLE(k.c_hp, k.c_lp, 0.04f);
    float click = svf_lp(&k.click, k.c_lp - k.c_hp);
    ONE_POLE(k.n_lp, RND(r), 0.05f);
    ONE_POLE(k.n_hp, k.n_lp, 0.005f);
    float tr = click + (k.n_lp - k.n_hp);
    float mix = -transistor_vca(body, k.body_lp) - tr * k.tr_lp * tone;
    ONE_POLE(k.tone_lp, mix, tone_f);
    *kp = k; *rp = r;
    return k.tone_lp;
}

static void r_kick2(ds_voice_t *v, float f0, float tone, float decay, float dirt, float fm_amt, float fm_dec, float accent, float *out, uint32_t n) {
    typeof(v->u.k2) k = v->u.k2;
    uint32_t r = v->rnd;
    decay *= decay; fm_dec *= fm_dec;
    dirt *= MAX(1.0f - 8.0f * f0, 0.0f);
    const float fm_decay = 1.0f - 1.0f / (0.008f * (1.0f + fm_dec * 4.0f) * FS);
    const float body_decay = 1.0f - 1.0f / (0.02f * FS) * ds_semis(-decay * 60.0f);
    const float tr_decay = 1.0f - 1.0f / (0.005f * FS);
    const float tone_f = MIN(4.0f * f0 * ds_semis(tone * 108.0f), 1.0f);
    const float fm_k = fm_amt * 3.5f;
    if (v->trig) {
        k.fm = 1.0f;
        k.body = k.tr = 0.3f + 0.7f * accent;
        k.body_w = (int32_t)(FS * 0.001f);
        k.fm_w = (int32_t)(FS * 0.0013f);
        k.a_n = K2_ATT;
        svf_g_q(&k.click, tan_fast(5000.0f / FS), 2.0f);
    }
    /* Halbe Rate nach dem Anschlag: je 2 Samples Phase, Verzerrer, VCA und Rauschen einmal, Ausgabe linear interpoliert.
       Umrechnung der Konstanten auf 2 Samples je Schritt:
         Abklingfaktoren d → d² (fm_decay2, body_decay2, tr_decay2)
         Einpol-Koeffizient c → 1−(1−c)²: 0,1 → 0,19 · 0,05 → 0,0975 · 0,005 → 0,009975 · 0,002 → 0,004 · tone_f → tone_f2
         Rauschen ×1/√2: halbe Anzahl Zufallswerte, Leistung des gefilterten Rauschens bleibt etwa gleich
       Folge: andere Rauschrealisierung als Plaits, Pegel/Tonhöhe gleich (Vergleich 17.11.: Bänder ≤ 1,3 dB).
       Phase klemmt bei 0,5 je Halbschritt → Grundton bis 11 kHz (nur bei Note > 120 relevant). */
    const float fm_decay2 = fm_decay * fm_decay, body_decay2 = body_decay * body_decay, tr_decay2 = tr_decay * tr_decay;
    const float tone_f2 = 2.0f * tone_f - tone_f * tone_f;
    uint32_t i = 0;
    while (i < n && k.a_n > 0) out[i++] = k2_full(&k, &r, f0, tone, tone_f, dirt, fm_k, fm_decay, body_decay, tr_decay);
    while (i + 1 < n) {
        const float y0 = k.tone_lp;
        ONE_POLE(k.pnoise, (RND(r) - 0.5f) * 0.70710678f, 0.004f);
        k.fm *= fm_decay2;
        k.phase += MIN(2.0f * f0 * (1.0f + fm_k * k.fm_lp), 0.5f);
        if (k.phase >= 1.0f) k.phase -= 1.0f;
        k.body *= body_decay2;
        ONE_POLE(k.body_lp, k.body, 0.19f);
        ONE_POLE(k.fm_lp, k.fm, 0.19f);
        float mix = -transistor_vca(distorted_sine(k.phase, k.pnoise, dirt), k.body_lp);
        if (k.tr_lp > 0.005f) {                         /* Anschlagrauschen, bis es unter ~ -66 dB liegt */
            k.tr *= tr_decay2;
            ONE_POLE(k.tr_lp, k.tr, 0.19f);
            ONE_POLE(k.n_lp, 0.5f + (RND(r) - 0.5f) * 0.70710678f, 0.0975f);
            ONE_POLE(k.n_hp, k.n_lp, 0.009975f);
            mix -= (k.n_lp - k.n_hp) * k.tr_lp * tone;
        }
        ONE_POLE(k.tone_lp, mix, tone_f2);
        out[i] = 0.5f * (y0 + k.tone_lp); out[i + 1] = k.tone_lp;
        i += 2;
    }
    if (i < n) out[i++] = k2_full(&k, &r, f0, tone, tone_f, dirt, fm_k, fm_decay, body_decay, tr_decay);
    v->u.k2 = k;
    v->rnd = r;
}

/* ---------- Snare (Plaits AnalogSnareDrum) ---------- */

/* NM = Anzahl gerechneter Moden (2 oder 5), als Konstante → Schleife über die Moden wird entrollt */
static inline __attribute__((always_inline)) void snare_loop(typeof(((ds_voice_t *)0)->u.s) *sp, uint32_t *rp, const float *gain, uint32_t NM,
        float pulse_dec, float leak, float nenv_dec, float snappy, float *out, uint32_t n) {
    /* Zustand einzeln in lokale Variablen (eine Kopie der ganzen Struktur würde memcpy aufrufen) */
    ds_svf_t f0 = sp->res[0], f1 = sp->res[1], f2 = sp->res[2], f3 = sp->res[3], f4 = sp->res[4], nf = sp->nf;
    int32_t pulse_n = sp->pulse_n;
    float pls = sp->pulse, pulse_h = sp->pulse_h, pulse_lp = sp->pulse_lp, nenv = sp->nenv;
    const float g0 = gain[0], g1 = gain[1], g2 = gain[2], g3 = gain[3], g4 = gain[4];
    uint32_t r = *rp;
    const float sn2 = snappy * 2.0f, shell_g = 1.0f - snappy;
    for (uint32_t i = 0; i < n; i++) {
        float pulse;
        if (pulse_n) { --pulse_n; pulse = pulse_n ? pulse_h : pulse_h - 1.0f; pls = pulse; }
        else { pls *= pulse_dec; pulse = pls; }
        ONE_POLE(pulse_lp, pulse, 0.75f);
        float ex0 = (pulse - pulse_lp) + 0.006f * pulse, ex = 0.026f * pulse, exl = ex * leak;
        float shell = g0 * (svf_bp(&f0, ex0) + ex0 * leak) + g1 * (svf_bp(&f1, ex) + exl);
        if (NM == 5u) shell += g2 * (svf_bp(&f2, ex) + exl) + g3 * (svf_bp(&f3, ex) + exl) + g4 * (svf_bp(&f4, ex) + exl);
        shell = soft_clip(shell);
        float noise = 2.0f * RND(r) - 1.0f;
        if (noise < 0.0f) noise = 0.0f;
        nenv *= nenv_dec;
        noise = svf_bp(&nf, noise * nenv * sn2);
        out[i] = noise + shell * shell_g;
    }
    sp->res[0] = f0; sp->res[1] = f1; sp->res[2] = f2; sp->res[3] = f3; sp->res[4] = f4; sp->nf = nf;
    sp->pulse_n = pulse_n; sp->pulse = pls; sp->pulse_lp = pulse_lp; sp->nenv = nenv;
    *rp = r;
}

/* Freilaufende Resonatoren (Eingang 0): der SVF ist dann eine lineare 2×2-Abbildung S' = M·S mit Ausgang b = e·S.
   Mit u = g·h, a = 1 - u·r:  e = (a, -u),  M = [[2a-1, -2u], [2ga, 1-2gu]].
   Für zwei Samples auf einmal: Zustand S' = M²·S, Ausgänge e·S und (e·M)·S – exakt wie zwei SVF-Schritte, aber ohne
   Division/Eingang und mit nur 8 Operationen je 2 Samples. Die Modenverstärkung steckt schon in e. */
typedef struct { float e1, e2, f1, f2, p11, p12, p21, p22, m11, m12, m21, m22; } modal_t;

static inline void modal_prep(modal_t *c, const ds_svf_t *f, float gm) {
    float g = f->g, u = g * f->h, a = 1.0f - u * f->r;
    float m11 = 2.0f * a - 1.0f, m12 = -2.0f * u, m21 = 2.0f * g * a, m22 = 1.0f - 2.0f * g * u;
    c->m11 = m11; c->m12 = m12; c->m21 = m21; c->m22 = m22;
    c->p11 = m11 * m11 + m12 * m21; c->p12 = m12 * (m11 + m22); c->p21 = m21 * (m11 + m22); c->p22 = m22 * m22 + m12 * m21;
    c->e1 = gm * a; c->e2 = -gm * u;
    c->f1 = c->e1 * m11 + c->e2 * m21; c->f2 = c->e1 * m12 + c->e2 * m22;
}

/* Summe von Modus A (und B) über m Samples nach o (first: schreiben statt addieren). Zustände in fa/fb. */
static inline __attribute__((always_inline)) void modal_body(float *o, uint32_t m, ds_svf_t *fa, const modal_t *ca, ds_svf_t *fb, const modal_t *cb, const int first) {
    float a1 = fa->s1, a2 = fa->s2, b1 = fb ? fb->s1 : 0.0f, b2 = fb ? fb->s2 : 0.0f;
    uint32_t i = 0;
    if (m & 1u) {                                       /* ungerade: erst ein einzelner Schritt */
        float y = ca->e1 * a1 + ca->e2 * a2;
        float t = ca->m11 * a1 + ca->m12 * a2; a2 = ca->m21 * a1 + ca->m22 * a2; a1 = t;
        if (fb) { y += cb->e1 * b1 + cb->e2 * b2; t = cb->m11 * b1 + cb->m12 * b2; b2 = cb->m21 * b1 + cb->m22 * b2; b1 = t; }
        o[0] = first ? y : o[0] + y; i = 1;
    }
    const modal_t A = *ca, B = fb ? *cb : *ca;
    if (fb) {
        for (; i < m; i += 2) {
            float y0 = A.e1 * a1 + A.e2 * a2 + B.e1 * b1 + B.e2 * b2;
            float y1 = A.f1 * a1 + A.f2 * a2 + B.f1 * b1 + B.f2 * b2;
            float t = A.p11 * a1 + A.p12 * a2; a2 = A.p21 * a1 + A.p22 * a2; a1 = t;
            t = B.p11 * b1 + B.p12 * b2; b2 = B.p21 * b1 + B.p22 * b2; b1 = t;
            if (first) { o[i] = y0; o[i + 1] = y1; } else { o[i] += y0; o[i + 1] += y1; }
        }
    } else {
        for (; i < m; i += 2) {
            float y0 = A.e1 * a1 + A.e2 * a2, y1 = A.f1 * a1 + A.f2 * a2;
            float t = A.p11 * a1 + A.p12 * a2; a2 = A.p21 * a1 + A.p22 * a2; a1 = t;
            if (first) { o[i] = y0; o[i + 1] = y1; } else { o[i] += y0; o[i + 1] += y1; }
        }
    }
    fa->s1 = a1; fa->s2 = a2;
    if (fb) { fb->s1 = b1; fb->s2 = b2; }
}

static inline __attribute__((always_inline)) void modal_set(float *o, uint32_t m, ds_svf_t *fa, const modal_t *ca, ds_svf_t *fb, const modal_t *cb) { modal_body(o, m, fa, ca, fb, cb, 1); }
static inline __attribute__((always_inline)) void modal_add(float *o, uint32_t m, ds_svf_t *fa, const modal_t *ca, ds_svf_t *fb, const modal_t *cb) { modal_body(o, m, fa, ca, fb, cb, 0); }

static void r_snare(ds_voice_t *v, float f0, float tone, float decay, float snappy, float nlen, float accent, float *out, uint32_t n) {
    typeof(v->u.s) *s = &v->u.s;
    static const float modes[5] = { 1.00f, 2.00f, 3.18f, 4.16f, 5.62f };
    const float decay_xt = decay * (1.0f + decay * (decay - 1.0f));
    const int32_t kTrig = (int32_t)(1.0e-3f * FS);
    const float pulse_dec = 1.0f - 1.0f / (0.1e-3f * FS);
    const float q = 2000.0f * ds_semis(decay_xt * 84.0f);
    const float nenv_dec = 1.0f - 0.0017f * 48000.0f / FS * ds_semis(-MIN(decay * (50.0f + snappy * 10.0f) + nlen * 24.0f, 66.0f));   /* 16.12.: nlen ±1 = Rauschen ×¼…×4 so lang */
    const float leak = snappy * (2.0f - snappy) * 0.1f;
    snappy = CLAMP(snappy * 1.1f - 0.05f, 0.0f, 1.0f);
    if (v->trig) { s->pulse_n = kTrig; s->pulse_h = 3.0f + 7.0f * accent; s->nenv = 2.0f; }
    float gain[5];
    for (uint32_t i = 0; i < 5u; i++) {
        float f = MIN(f0 * modes[i], 0.499f);
        svf_g_q(&s->res[i], tan_fast(f), 1.0f + f * (i == 0 ? q : q * 0.25f));
    }
    if (tone < 0.666667f) {
        tone *= 1.5f;
        gain[0] = 1.5f + (1.0f - tone) * (1.0f - tone) * 4.5f;
        gain[1] = 2.0f * tone + 0.15f;
        gain[2] = gain[3] = gain[4] = 0.0f;
    } else {
        tone = (tone - 0.666667f) * 3.0f;
        gain[0] = 1.5f - tone * 0.5f;
        gain[1] = 2.15f - tone * 0.7f;
        for (uint32_t i = 2; i < 5u; i++) { gain[i] = tone; tone *= tone; }
    }
    float fn = CLAMP(f0 * 16.0f, 0.0f, 0.499f);
    svf_g_q(&s->nf, tan_fast(fn), 1.0f + fn * 1.5f);
    const uint32_t nm = gain[2] > 0.0f ? 5u : 2u;
    /* Stille Moden 2–4 nicht rechnen (spart ~40 %). Ihr Zustand klingt dann nicht aus, sondern friert ein: beim
       Zurückschalten wäre ein Sprung möglich → beim Umschalten auf 2 Moden die Zustände 2–4 löschen. */
    if (nm == 2u) for (uint32_t i = 2; i < 5u; i++) s->res[i].s1 = s->res[i].s2 = 0.0f;
    /* Phase 1: Anregungspuls (1 ms + 45 Samples Abklingen bis < 1e-4) mit vollem SVF je Sample, wie das Original */
    uint32_t n1 = 0;
    if (s->pulse_n || ABS(s->pulse) > 1.0e-4f || ABS(s->pulse_lp) > 1.0e-4f) { n1 = (uint32_t)s->pulse_n + 45u; if (n1 > n) n1 = n; }
    if (n1) {
        if (nm == 5u) snare_loop(s, &v->rnd, gain, 5u, pulse_dec, leak, nenv_dec, snappy, out, n1);
        else snare_loop(s, &v->rnd, gain, 2u, pulse_dec, leak, nenv_dec, snappy, out, n1);
    }
    if (n1 >= n) return;
    /* Phase 2: Pulse ist weg → Resonatoren laufen frei (exakte lineare Abbildung, je 2 Samples), dann Sättigung + Rauschen */
    s->pulse = s->pulse_lp = 0.0f;
    float *o = out + n1;
    const uint32_t m = n - n1;
    /* Moden, deren Beitrag unter ~ -100 dBFS liegt (Betrag des Zustands × Verstärkung < 1e-5), nicht mehr rechnen */
    modal_t c[5];
    uint32_t act[5], na = 0;
    for (uint32_t i = 0; i < nm; i++) {
        if (gain[i] * (ABS(s->res[i].s1) + ABS(s->res[i].s2)) < 1.0e-5f) { s->res[i].s1 = s->res[i].s2 = 0.0f; continue; }
        modal_prep(&c[i], &s->res[i], gain[i]);
        act[na++] = i;
    }
    if (na == 0) for (uint32_t i = 0; i < m; i++) o[i] = 0.0f;
    for (uint32_t k = 0; k < na; k += 2) {
        uint32_t ia = act[k], ib = k + 1 < na ? act[k + 1] : ia;
        ds_svf_t *fb = k + 1 < na ? &s->res[ib] : 0;
        if (k == 0) modal_set(o, m, &s->res[ia], &c[ia], fb, &c[ib]);
        else modal_add(o, m, &s->res[ia], &c[ia], fb, &c[ib]);
    }
    ds_svf_t nf = s->nf;
    float nenv = s->nenv;
    uint32_t r = v->rnd;
    const float sn2 = snappy * 2.0f, shell_g = 1.0f - snappy;
    uint32_t magic = RCP_MAGIC;
    __asm__("" : "+r"(magic));                          /* Konstante im Register halten */
    for (uint32_t i = 0; i < m; i++) {
        float shell = soft_clip_fast(o[i], magic);
        r = r * 1664525u + 1013904223u;                 /* wie 2·RND−1, negative Hälfte auf 0 (ohne Float-Vergleich) */
        int32_t qn = (int32_t)(r + 0x80000000u) >> 8;
        qn &= ~(qn >> 31);
        nenv *= nenv_dec;
        float noise = svf_bp(&nf, (float)qn * (1.0f / 8388608.0f) * nenv * sn2);
        o[i] = noise + shell * shell_g;
    }
    s->nf = nf; s->nenv = nenv; v->rnd = r;
}

/* ---------- Snare 2 (Plaits SyntheticSnareDrum) ---------- */

static inline float dsine2(float ph) { float t = (ph < 0.5f ? ph : 1.0f - ph) * 4.0f - 1.3f; return 2.0f * t / (1.0f + ABS(t)); }

/* Rauschzweig von Snare 2 (ein Sample, volle Rate): Hüllen, Tiefpass-SVF, Hochpass, VCA */
static inline __attribute__((always_inline)) float s2_noise(typeof(((ds_voice_t *)0)->u.s2) *sp, uint32_t *rp, float fm_dec, float snare_dec,
        float hp_g, float hp_gi, float snare_lvl) {
    if (sp->hold) --sp->hold; else sp->snare *= snare_dec;
    sp->fm *= fm_dec;
    float sn = svf_lp(&sp->lp, RND(*rp));
    float hl = (hp_g * sn + sp->hp_s) * hp_gi;          /* OnePole HP */
    sp->hp_s = hp_g * (sn - hl) + hl;
    return (sn - hl + 0.1f) * (sp->snare + sp->fm) * snare_lvl;
}

static void r_snare2(ds_voice_t *v, float f0, float fm_amt, float decay, float snappy, float nlen, float accent, float *out, uint32_t n) {
    typeof(v->u.s2) s = v->u.s2;
    uint32_t r = v->rnd;
    const float decay_xt = decay * (1.0f + decay * (decay - 1.0f));
    fm_amt *= fm_amt;
    const float drum_dec = 1.0f - 1.0f / (0.015f * FS) * ds_semis(-decay_xt * 72.0f - fm_amt * 12.0f + snappy * 7.0f);
    const float snare_dec = 1.0f - 1.0f / (0.01f * FS) * ds_semis(-MIN(decay * 60.0f + snappy * 7.0f + nlen * 24.0f, 72.0f));
    const float fm_dec = 1.0f - 1.0f / (0.007f * FS);
    snappy = CLAMP(snappy * 1.1f - 0.05f, 0.0f, 1.0f);
    const float drum_lvl = __builtin_sqrtf(1.0f - snappy), snare_lvl = __builtin_sqrtf(snappy);
    const float hp_g = tan_fast(MIN(10.0f * f0, 0.497f)), hp_gi = 1.0f / (1.0f + hp_g);
    svf_g_q(&s.lp, tan_fast(MIN(35.0f * f0, 0.497f)), 0.5f + 2.0f * snappy);
    const float dl_g = tan_fast(MIN(3.0f * f0, 0.497f)), dl_gi = 1.0f / (1.0f + dl_g);
    const float dh_g = tan_fast(MIN(6.0f * f0, 0.497f)), dh_gi = 1.0f / (1.0f + dh_g);     /* dasselbe bei halber Rate */
    if (v->trig) {
        s.snare = s.drum = 0.3f + 0.7f * accent;
        s.fm = 1.0f; s.ph0 = s.ph1 = 0.0f;
        s.hold = (int32_t)((0.04f + decay * 0.03f) * FS);
    }
    float rn_amt = CLAMP((0.125f - f0) * 8.0f, 0.0f, 1.0f);
    rn_amt = rn_amt * rn_amt * fm_amt;
    const float rn_k = rn_amt * 0.025f, fm_k = fm_amt * 4.0f * f0;
    const int reset = rn_amt > 0.1f;
    const float fm_dec2 = fm_dec * fm_dec;
    uint32_t i = 0;
    /* Trommel (Oszillatoren, Verzerrer, Tiefpass 3·f0) mit halber Rate und linear interpoliert (dlp_y = letzter Wert);
       Rauschen mit voller Rate, weil sein Band bis über 11 kHz reicht. Tiefpass bei halber Rate: Grenze 6·f0 statt 3·f0
       (gleiche Frequenz in Hz). FM-Hülle: s.fm wird in s2_noise je Sample verringert, hier mit fm_dec² vorausgerechnet. */
    while (i + 1 < n) {
        s.drum *= drum_dec; if (s.drum > 0.03f) s.drum *= drum_dec;      /* Plaits: unter 0,03 nur halb so schnell */
        float f = 2.0f * (f0 + fm_k * (s.fm * fm_dec2));
        s.ph0 += f; s.ph1 += f * 1.47f;
        if (reset) {
            float rn = ((s.ph0 > 0.5f ? -1.0f : 1.0f) + (s.ph1 > 0.5f ? -1.0f : 1.0f)) * rn_k;
            if (s.ph0 >= 1.0f + rn) s.ph0 = 1.0f - s.ph0;
            if (s.ph1 >= 1.0f + rn) s.ph1 = 1.0f - s.ph1;
            if (s.ph0 < 0.0f) s.ph0 = 0.0f;
            if (s.ph1 < 0.0f) s.ph1 = 0.0f;
        } else {
            if (s.ph0 >= 1.0f) s.ph0 -= 1.0f;
            if (s.ph1 >= 1.0f) s.ph1 -= 1.0f;
        }
        float drum = (-0.1f + dsine2(s.ph0) * 0.60f + dsine2(s.ph1) * 0.25f) * s.drum * drum_lvl;
        float lp = (dh_g * drum + s.dlp_s) * dh_gi;
        s.dlp_s = dh_g * (drum - lp) + lp;
        float d0 = 0.5f * (s.dlp_y + lp);
        s.dlp_y = lp;
        out[i] = s2_noise(&s, &r, fm_dec, snare_dec, hp_g, hp_gi, snare_lvl) + d0;
        out[i + 1] = s2_noise(&s, &r, fm_dec, snare_dec, hp_g, hp_gi, snare_lvl) + lp;
        i += 2;
    }
    if (i < n) {                                        /* ungerades Restsample: volle Rate */
        s.drum *= drum_dec;
        if (s.hold) --s.hold; else s.snare *= snare_dec;
        s.fm *= fm_dec;
        float f = f0 + fm_k * s.fm;
        s.ph0 += f; s.ph1 += f * 1.47f;
        if (reset) {
            float rn = ((s.ph0 > 0.5f ? -1.0f : 1.0f) + (s.ph1 > 0.5f ? -1.0f : 1.0f)) * rn_k;
            if (s.ph0 >= 1.0f + rn) s.ph0 = 1.0f - s.ph0;
            if (s.ph1 >= 1.0f + rn) s.ph1 = 1.0f - s.ph1;
            if (s.ph0 < 0.0f) s.ph0 = 0.0f;
            if (s.ph1 < 0.0f) s.ph1 = 0.0f;
        } else {
            if (s.ph0 >= 1.0f) s.ph0 -= 1.0f;
            if (s.ph1 >= 1.0f) s.ph1 -= 1.0f;
        }
        float drum = (-0.1f + dsine2(s.ph0) * 0.60f + dsine2(s.ph1) * 0.25f) * s.drum * drum_lvl;
        float lp = (dl_g * drum + s.dlp_s) * dl_gi;     /* OnePole LP */
        s.dlp_s = dl_g * (drum - lp) + lp;
        s.dlp_y = lp;
        float sn = svf_lp(&s.lp, RND(r));
        float hl = (hp_g * sn + s.hp_s) * hp_gi;
        s.hp_s = hp_g * (sn - hl) + hl;
        sn = (sn - hl + 0.1f) * (s.snare + s.fm) * snare_lvl;
        out[i++] = sn + lp;
    }
    v->u.s2 = s;
    v->rnd = r;
}

/* ---------- Hat (Plaits HiHat<SquareNoise, SwingVCA, true, false>) ---------- */

static void r_hat(ds_voice_t *v, float f0, float tone, float decay, float noisiness, float metal, float accent, float *out, uint32_t n) {
    typeof(v->u.h) h = v->u.h;
    uint32_t r = v->rnd;
    const float env_dec = 1.0f - 0.003f * 48000.0f / FS * ds_semis(-decay * 84.0f);
    if (v->trig) h.env = (1.5f + 0.5f * (1.0f - decay)) * (0.3f + 0.7f * accent);
    const float k2 = 2.0f * f0 * 4294967296.0f;
    /* 16.12.: Metal = Abstand der Obertoene (±1 → ×0,35…×2,8), 0 = Verhaeltnisse des Originals */
    float r1 = 1.304f, r2 = 1.466f, r3 = 1.787f, r4 = 1.932f, r5 = 2.536f;
    if (metal != 0.0f) { const float w = ds_exp2(metal * 1.5f); r1 = 1.0f + 0.304f * w; r2 = 1.0f + 0.466f * w; r3 = 1.0f + 0.787f * w; r4 = 1.0f + 0.932f * w; r5 = 1.0f + 1.536f * w; }
    const uint32_t i0 = (uint32_t)MIN(k2, 0.499f * 4294967296.0f), i1 = (uint32_t)MIN(k2 * r1, 0.499f * 4294967296.0f),
                   i2 = (uint32_t)MIN(k2 * r2, 0.499f * 4294967296.0f), i3 = (uint32_t)MIN(k2 * r3, 0.499f * 4294967296.0f),
                   i4 = (uint32_t)MIN(k2 * r4, 0.499f * 4294967296.0f), i5 = (uint32_t)MIN(k2 * r5, 0.499f * 4294967296.0f);
    uint32_t p0 = h.ph[0], p1 = h.ph[1], p2 = h.ph[2], p3 = h.ph[3], p4 = h.ph[4], p5 = h.ph[5];
    float cutoff = MIN(150.0f / FS * ds_semis(tone * 72.0f), 16000.0f / FS);
    svf_g_q(&h.col, tan_acc(cutoff), 3.0f + 3.0f * tone);
    noisiness *= noisiness;
    const float nf = CLAMP(f0 * (16.0f + 16.0f * (1.0f - noisiness)), 0.0f, 0.5f);
    svf_g_q(&h.hp, tan_acc(cutoff), 0.5f);
    for (uint32_t i = 0; i < n; i++) {
        p0 += i0; p1 += i1; p2 += i2; p3 += i3; p4 += i4; p5 += i5;
        uint32_t c = (p0 >> 31) + (p1 >> 31) + (p2 >> 31) + (p3 >> 31) + (p4 >> 31) + (p5 >> 31);
        float x = svf_bp(&h.col, 0.33f * (float)c - 1.0f);
        h.nclk += nf;
        if (h.nclk >= 1.0f) { h.nclk -= 1.0f; h.nsmp = RND(r) - 0.5f; }
        x += noisiness * (h.nsmp - x);
        h.env *= env_dec;
        float s = x * (x > 0.0f ? 4.0f : 0.1f);         /* Swing-VCA */
        s = s / (1.0f + ABS(s));
        out[i] = svf_hp(&h.hp, (s + 0.1f) * h.env);
    }
    h.ph[0] = p0; h.ph[1] = p1; h.ph[2] = p2; h.ph[3] = p3; h.ph[4] = p4; h.ph[5] = p5;
    v->u.h = h;
    v->rnd = r;
}

/* ---------- Clap (eigen): 4 Rauschstöße im Abstand d, dann Fahne ---------- */

static void r_clap(ds_voice_t *v, float pitch, float tone, float decay, float spread, int32_t nb, float tail, float accent, float *out, uint32_t n) {
    typeof(v->u.c) c = v->u.c;
    uint32_t r = v->rnd;
    const int32_t d = (int32_t)((0.006f + 0.012f * spread) * FS);
    const float burst_dec = 1.0f - 1.0f / (0.0028f * FS);
    const float tail_dec = 1.0f - 1.0f / ((0.04f * ds_semis(decay * 36.0f)) * FS);   /* 40 ms … 320 ms */
    float fc = MIN(700.0f / FS * ds_semis(tone * 24.0f) * pitch, 0.3f);                                  /* 700 Hz … 2,8 kHz */
    svf_g_q(&c.bp, tan_fast(fc), 2.2f);
    svf_g_q(&c.hp, tan_fast(380.0f / FS), 0.6f);
    const float amp = (0.4f + 0.6f * accent) * 2.5f;
    if (v->trig) { c.t = 0; c.env = 1.0f; c.tail = 0.0f; }
    for (uint32_t i = 0; i < n; i++) {
        if (c.t <= (nb - 1) * d) {                      /* 052: nb Stöße (2…6), der letzte startet die Fahne */
            if (c.t > 0 && c.t < (nb - 1) * d && c.t % d == 0) c.env = 1.0f;
            if (c.t == (nb - 1) * d) { c.env = 1.0f; c.tail = 0.55f * (1.0f + (tail > 0.0f ? 0.6f : 1.0f) * tail); }
            c.t++;
        }
        c.env *= burst_dec;
        c.tail *= tail_dec;
        float x = svf_hp(&c.hp, svf_bp(&c.bp, 2.0f * RND(r) - 1.0f));
        out[i] = x * (c.env + c.tail) * amp;
    }
    v->u.c = c;
    v->rnd = r;
}

/* ---------- Cowbell (eigen, 808-artig) ---------- */

static void r_cowbell(ds_voice_t *v, float pitch, float tone, float decay, float ratio, float attack, float accent, float *out, uint32_t n) {
    typeof(v->u.cb) c = v->u.cb;
    const uint32_t i0 = (uint32_t)MIN(540.0f / FS * pitch * 4294967296.0f, 0.45f * 4294967296.0f);
    const uint32_t i1 = (uint32_t)MIN(540.0f * ratio / FS * pitch * 4294967296.0f, 0.45f * 4294967296.0f);   /* 052: Ratio */
    float fc = MIN(1200.0f / FS * pitch * ds_semis(tone * 24.0f), 0.45f);
    svf_g_q(&c.bp, tan_fast(fc), 2.5f);
    const float d1 = 1.0f - 1.0f / (0.012f * FS);
    const float d2 = 1.0f - 1.0f / ((0.05f * ds_semis(decay * 48.0f)) * FS);           /* 50 ms … 800 ms */
    if (v->trig) { c.env1 = (0.3f + 0.7f * accent) * (1.0f + (attack > 0.0f ? 0.5f : 1.0f) * attack); c.env2 = 0.35f * (0.3f + 0.7f * accent); }
    for (uint32_t i = 0; i < n; i++) {
        c.ph0 += i0; c.ph1 += i1;
        float x = (float)((int32_t)(c.ph0 >> 31) + (int32_t)(c.ph1 >> 31)) - 1.0f;   /* zwei Rechtecke ±0,5 */
        c.env1 *= d1; c.env2 *= d2;
        out[i] = svf_bp(&c.bp, x) * (c.env1 + c.env2) * 1.6f;
    }
    v->u.cb = c;
}

/* ---------- Free (eigen, Microtonic-Art): Oszillator + Rauschen, 16 Parameter in p->x ----------
 * Oszillator: Wellenform Sinus → Dreieck → Sägezahn → Rechteck (Überblendung benachbarter Formen, Sägezahn/Rechteck mit
 * PolyBLEP), Tonhöhe = Grundton · 2^((Pitch-Hüllkurve + Mod)/12), Mod = Sinus-LFO oder Rauschen (S&H, bis 2 kHz → FM-artig),
 * Ringmod mit zweitem Sinus. Rauschen: weiß ↔ metallisch (6 Rechtecke wie die Hat), SVF LP/BP/HP. Zwei Hüllkurven, Mix. */

/* PolyBLEP; rdt = 1/dt (im Steuertakt berechnet, keine Division je Sample) */
static inline float blep(float t, float dt, float rdt) {
    if (t < dt) { t *= rdt; return t + t - t * t - 1.0f; }
    if (t > 1.0f - dt) { t = (t - 1.0f) * rdt; return t * t + t + t + 1.0f; }
    return 0.0f;
}
static inline float tri01(float ph) { return ph < 0.25f ? 4.0f * ph : ph < 0.75f ? 2.0f - 4.0f * ph : 4.0f * ph - 4.0f; }
static inline float saw01(float ph, float dt, float rdt) { float t = ph + 0.5f; if (t >= 1.0f) t -= 1.0f; return 2.0f * t - 1.0f - blep(t, dt, rdt); }
/* Abklingzeit = Zeit bis −60 dB (τ = T/6,9) */
static inline float dec_coef(float sec) { float n = sec * (FS / 6.9f); return n > 1.0f ? 1.0f - 1.0f / n : 0.0f; }
#define XN(i) ((float)p->x[i] * (1.0f / 255.0f))

/* Oszillator-Durchlauf, spezialisiert über Konstanten (Z Wellenzone, PURE = nur Form a, RING) → ohne Verzweigung je Sample.
 * Schreibt o·aenv·go nach out. Tonhöhe: inc je Steuertakt-Abschnitt (K Samples) linear von inc nach incs[c]. */
typedef struct { float ph, rph, aenv, inc; } free_osc_t;
static inline __attribute__((always_inline)) void free_osc(free_osc_t *S, float *out, uint32_t n, uint32_t K, const float *incs,
        const float *rdts, float ad, float go, float ring, float ratio, float w, const uint32_t Z, const int PURE, const int RING) {
    float ph = S->ph, rph = S->rph, aenv = S->aenv, inc = S->inc;
    const float rk = 1.0f / (float)K;
    for (uint32_t i0c = 0, c = 0; i0c < n; i0c += K, c++) {
        const uint32_t kn = MIN(K, n - i0c);
        const float dinc = (incs[c] - inc) * rk, rdt = rdts[c];
        float *o = out + i0c;
        for (uint32_t j = 0; j < kn; j++) {
            inc += dinc;
            aenv *= ad;
            float x;
            if (Z == 0u) x = PURE ? sin01(ph) : sin01(ph) + w * (tri01(ph) - sin01(ph));
            else if (Z == 1u) x = PURE ? tri01(ph) : tri01(ph) + w * (saw01(ph, inc, rdt) - tri01(ph));
            else {                                   /* Sägezahn und Rechteck teilen sich den BLEP bei ph + 0,5 */
                float t2 = ph + 0.5f; if (t2 >= 1.0f) t2 -= 1.0f;
                const float b2 = blep(t2, inc, rdt), sa = 2.0f * t2 - 1.0f - b2;
                x = PURE ? sa : sa + w * ((ph < 0.5f ? 1.0f : -1.0f) + blep(ph, inc, rdt) - b2 - sa);
            }
            if (RING) {
                rph += inc * ratio;
                if (rph >= 1.0f) rph -= (float)(int32_t)rph;
                x *= 1.0f - ring + ring * sin01(rph);
            }
            ph += inc;
            if (ph >= 1.0f) ph -= 1.0f;
            o[j] = x * aenv * go;
        }
        inc = incs[c];
    }
    S->ph = ph; S->rph = rph; S->aenv = aenv; S->inc = inc;
}

/* Rausch-Durchlauf (addiert nach out), spezialisiert über METAL und Filtermodus FM. */
static inline __attribute__((always_inline)) void free_noise(typeof(((ds_voice_t *)0)->u.f) *F, uint32_t *rp, float *out, uint32_t n,
        float nd, float gn, float ncol, const uint32_t *mi, const int METAL, const uint32_t FM) {
    uint32_t r = *rp;
    float nenv = F->nenv;
    ds_svf_t nf = F->nf;
    uint32_t m0 = F->mph[0], m1 = F->mph[1], m2 = F->mph[2], m3 = F->mph[3], m4 = F->mph[4], m5 = F->mph[5];
    const uint32_t i0 = mi[0], i1 = mi[1], i2 = mi[2], i3 = mi[3], i4 = mi[4], i5 = mi[5];
    for (uint32_t i = 0; i < n; i++) {
        float z = 2.0f * RND(r) - 1.0f;
        if (METAL) {
            m0 += i0; m1 += i1; m2 += i2; m3 += i3; m4 += i4; m5 += i5;
            uint32_t c = (m0 >> 31) + (m1 >> 31) + (m2 >> 31) + (m3 >> 31) + (m4 >> 31) + (m5 >> 31);
            z += ncol * (0.33f * (float)c - 1.0f - z);
        }
        nenv *= nd;
        float y = FM == 0u ? svf_lp(&nf, z) : FM == 1u ? svf_bp(&nf, z) : svf_hp(&nf, z);
        out[i] += y * nenv * gn;
    }
    F->nenv = nenv; F->nf = nf;
    F->mph[0] = m0; F->mph[1] = m1; F->mph[2] = m2; F->mph[3] = m3; F->mph[4] = m4; F->mph[5] = m5;
    *rp = r;
}

static void r_free(ds_voice_t *v, const ds_par_t *p, float pitch, float tone, float decay, float snap, float accent, float *out, uint32_t n) {
    typeof(v->u.f) *F = &v->u.f;
    uint32_t r = v->rnd;
    const float f0 = CLAMP(20.0f * ds_exp2(XN(DS_F_PITCH) * 8.0f) * pitch / FS, 1.0e-5f, 0.45f);
    float wv = XN(DS_F_WAVE) * 3.0f;
    uint32_t wz = wv >= 2.0f ? 2u : wv >= 1.0f ? 1u : 0u;
    wv -= (float)wz;
    const float dm = ds_exp2((decay - 0.5f) * 4.0f);
    const float ad = dec_coef(0.003f * ds_exp2(XN(DS_F_DECAY) * 9.5f) * dm);
    const float nd = dec_coef(0.002f * ds_exp2(XN(DS_F_NDECAY) * 9.5f) * dm);
    const float pd = dec_coef(0.001f * ds_exp2(XN(DS_F_PDEC) * 9.0f));
    const float pamt = XN(DS_F_PENV) * XN(DS_F_PENV) * 60.0f * (2.0f * snap) * (1.0f / 12.0f);
    const float mamt = XN(DS_F_MODAMT) * XN(DS_F_MODAMT) * 48.0f * (1.0f / 12.0f);
    const float minc = 0.5f * ds_exp2(XN(DS_F_MODRATE) * 12.0f) / FS;
    const int mnoise = p->x[DS_F_MODE] >= 128u;
    const float ring = XN(DS_F_RING), ratio = 0.5f * ds_exp2(XN(DS_F_RATIO) * 4.0f);
    const float ncol = XN(DS_F_NCOLOR), mix = XN(DS_F_MIX);
    const uint32_t fm = p->x[DS_F_FMODE] < 85u ? 0u : p->x[DS_F_FMODE] < 170u ? 1u : 2u;
    const float hz = CLAMP(40.0f * ds_exp2(XN(DS_F_CUTOFF) * 9.0f + (tone - 0.5f) * 6.0f), 20.0f, 16000.0f);
    svf_g_q(&F->nf, tan_fast(hz / FS), 0.5f + XN(DS_F_RESO) * XN(DS_F_RESO) * 14.5f);
    const float go = 1.0f - mix, gn = mix;
    if (v->trig) {
        float a = 0.3f + 0.7f * accent;
        F->ph = 0.0f; F->rph = 0.0f; F->penv = 1.0f; F->aenv = a; F->nenv = a;
        F->inc = MIN(f0 * ds_exp2(pamt), 0.45f);
    }
    /* Steuertakt: Tonhöhe alle K Samples exakt (exp2), dazwischen linear. K = 2 nur bei schnellem Sinus-LFO (FM-artig);
       Rausch-Mod (S&H) ändert sich höchstens alle 22 Samples → K = 8. */
    const uint32_t K = (mamt > 0.0f && !mnoise && minc > 200.0f / FS) ? 2u : 8u;
    float incs[DS_BLOCK / 2], rdts[DS_BLOCK / 2];
    {
        float pdk = pd;
        for (uint32_t k = 1; k < K; k++) pdk *= pd;
        float penv = F->penv, lph = F->lph, modv = F->modv;
        uint32_t c = 0;
        for (uint32_t i0c = 0; i0c < n; i0c += K, c++) {
            penv *= pdk;
            float semis = penv * pamt;
            if (mamt > 0.0f) {
                lph += minc * (float)K;
                if (lph >= 1.0f) { lph -= (float)(int32_t)lph; if (mnoise) modv = 2.0f * RND(r) - 1.0f; }
                semis += (mnoise ? modv : sin01(lph)) * mamt;
            }
            incs[c] = MIN(f0 * ds_exp2(semis), 0.45f);
            rdts[c] = 1.0f / MAX(incs[c], 1.0e-5f);
        }
        F->penv = penv; F->lph = lph; F->modv = modv;
    }
    if (go > 0.0f) {
        free_osc_t S = { F->ph, F->rph, F->aenv, F->inc };
        const int pure = wv <= 0.0f, rg = ring > 0.0f;
        /* Spezialisiert nur: reiner Sinus ohne Ring (häufigster Fall: Kicks, Toms) und je Zone allgemein */
#define FO(Z, P, R) free_osc(&S, out, n, K, incs, rdts, ad, go, ring, ratio, wv, Z, P, R)
        if (wz == 0u && pure && !rg) FO(0u, 1, 0);
        else if (wz == 0u) FO(0u, 0, 1);
        else if (wz == 1u) FO(1u, 0, 1);
        else FO(2u, 0, 1);
#undef FO
        F->ph = S.ph; F->rph = S.rph; F->aenv = S.aenv; F->inc = S.inc;
    } else {
        for (uint32_t i = 0; i < n; i++) out[i] = 0.0f;
        /* Oszillator läuft unhörbar weiter (Hüllkurve/Phase), damit ein späteres Mix-Ändern stetig bleibt: nur grob nachführen */
        float ak = 1.0f; for (uint32_t i = 0; i < n; i++) ak *= ad;
        F->aenv *= ak; F->inc = incs[(n - 1u) / K];
    }
    if (gn > 0.0f) {
        const float mk = 2.0f * f0 * 4294967296.0f, mlim = 0.499f * 4294967296.0f;   /* Hat-Verhältnisse, 2 × Grundton */
        const uint32_t mi[6] = { (uint32_t)MIN(mk, mlim), (uint32_t)MIN(mk * 1.304f, mlim), (uint32_t)MIN(mk * 1.466f, mlim),
                                 (uint32_t)MIN(mk * 1.787f, mlim), (uint32_t)MIN(mk * 1.932f, mlim), (uint32_t)MIN(mk * 2.536f, mlim) };
#define FN(M, X) free_noise(F, &r, out, n, nd, gn, ncol, mi, M, X)
        if (ncol > 0.0f) { if (fm == 0u) FN(1, 0u); else if (fm == 1u) FN(1, 1u); else FN(1, 2u); }
        else             { if (fm == 0u) FN(0, 0u); else if (fm == 1u) FN(0, 1u); else FN(0, 2u); }
#undef FN
    } else {
        float nk = 1.0f; for (uint32_t i = 0; i < n; i++) nk *= nd;
        F->nenv *= nk;
    }
    v->rnd = r;
}

/* ---------- Ausgabe ----------
 * Je Block: Parameter klemmen, Modell rendern (float), Pegel/Drive anwenden, nach int16 sättigen, Spitze für die
 * Ende-Erkennung merken. Rückgabe 0 = Stimme ausgeklungen (Aufrufer setzt dann st+0x18 = 0). */

/* Pegel je Modell (am Host gemessen: Spitze bei Standardwerten ≈ −3,5 dBFS) */
static inline float model_gain(uint32_t m) {
    switch (m) {
    case DS_KICK: return 1.18f; case DS_KICK2: return 0.79f; case DS_SNARE: return 0.66f; case DS_SNARE2: return 0.75f;
    case DS_HAT: return 1.30f; case DS_CLAP: return 0.65f; case DS_TOM: return 1.88f; case DS_COWBELL: return 0.31f;
    case DS_FREE: return 1.0f;
    default: return 1.0f;
    }
}

int ds_render(ds_voice_t *v, const ds_par_t *p, float *tmp, int16_t *out, uint32_t n) {
    if (n > DS_BLOCK) n = DS_BLOCK;
    uint32_t m = v->model;
    float tone = CLAMP(p->tone, 0.0f, 1.0f), decay = CLAMP(p->decay, 0.0f, 1.0f), snap = CLAMP(p->snap, 0.0f, 1.0f);
    float acc = CLAMP(p->accent, 0.0f, 1.0f), drive = CLAMP(p->drive, 0.0f, 1.0f);
    if (m != DS_CLAP && m != DS_FREE) decay *= 0.9f;                   /* oberstes Zehntel von Plaits ist ein Drone → gekappt */
    /* 052: Rezepte – Pitch (±12 Halbtöne) und Accent aus x[], Modellwerte A/B/C */
    const float xa = (float)p->x[DS_R_A] * (1.0f / 255.0f), xb = (float)p->x[DS_R_B] * (1.0f / 255.0f), xc = (float)p->x[DS_R_C] * (1.0f / 255.0f);
    const float xd = (float)p->x[DS_R_D] * (1.0f / 255.0f), xs = MAX((float)(int8_t)p->x[DS_R_D] * (1.0f / 127.0f), -1.0f);   /* 16.12. */
    float semi = 0.0f;
    if (m != DS_FREE) { semi = ((float)p->x[DS_R_PITCH] - 128.0f) * (12.0f / 128.0f); acc = (float)p->x[DS_R_ACCENT] * (1.0f / 255.0f); }
    float pitch = ds_semis(CLAMP(p->note + semi, 0.0f, 127.0f) - 60.0f);
    float f0 = CLAMP(ds_base_hz(m) * pitch / FS, 1.0e-4f, 0.45f);
    switch (m) {
    default:
    case DS_KICK: r_kick(v, f0, tone, decay, xa, xb, xd, 0.0f, acc, tmp, n); break;
    case DS_TOM:  r_kick(v, f0, tone, decay, xa, 0.25f * snap, 0.0f, xd, acc, tmp, n); break;
    case DS_KICK2: r_kick2(v, f0, tone, decay, xa, xb, xc, acc, tmp, n); break;
    case DS_SNARE: r_snare(v, f0, tone, decay, snap, xs, acc, tmp, n); break;
    case DS_SNARE2: r_snare2(v, f0, tone, decay, snap, xs, acc, tmp, n); break;
    case DS_HAT: r_hat(v, f0, tone, decay, snap, xs, acc, tmp, n); break;
    case DS_CLAP: r_clap(v, ds_semis(semi), tone, decay, snap, 2 + (int32_t)(xa * 4.0f + 0.5f), xs, acc, tmp, n); break;
    case DS_COWBELL: r_cowbell(v, pitch, tone, decay, 1.2f + 0.8f * xa, xs, acc, tmp, n); break;
    case DS_FREE: r_free(v, p, pitch, tone, decay, snap, acc, tmp, n); break;
    }
    v->trig = 0;
    /* Pegel, Drive (weiche Sättigung, Lautheit grob ausgeglichen), Sicherung nach ~10 s (über 64 Blöcke ausblenden) */
    float pre = (1.0f + 5.0f * drive * drive) * model_gain(m);
    float post = 32000.0f / (1.0f + 1.2f * drive);
    if (v->blocks >= DS_MAXBLK) post *= (float)(DS_MAXBLK + 64u - MIN(v->blocks, DS_MAXBLK + 64u)) * (1.0f / 64.0f);
    /* Spitze als ODER der Beträge: ≤ 2× der echten Spitze, aber "alle < 8" (Ende-Erkennung) bleibt exakt gleich */
    uint32_t pk = 0;
    const float *t = tmp, *te = tmp + n;
    int16_t *o = out;
    if (drive > 0.0f) {
        const float k1 = pre * 1.5f, k2 = post * (1.0f + 0.5f * drive) * (1.0f / 1.5f);
        uint32_t magic = RCP_MAGIC;
        __asm__("" : "+r"(magic));
        while (t < te) {
            int32_t y = sat16(f2i(soft_clip_fast(*t++ * k1, magic) * k2));
            *o++ = (int16_t)y;
            pk |= (uint32_t)((y ^ (y >> 31)) - (y >> 31));
        }
    } else {
        const float k = pre * post;
        while (t < te) {
            int32_t y = sat16(f2i(*t++ * k));
            *o++ = (int16_t)y;
            pk |= (uint32_t)((y ^ (y >> 31)) - (y >> 31));
        }
    }
    v->peak = (float)pk;
    v->blocks++;
    /* Ende: nach 20 Blöcken (≈ 58 ms) 8 Blöcke in Folge unter −72 dBFS (8 LSB), oder Sicherung abgelaufen */
    if (v->blocks >= DS_MAXBLK + 64u) return 0;
    if (v->blocks > 20u && pk < 8) { if (v->quiet < 255u) v->quiet++; } else v->quiet = 0;
    return v->quiet < 8u;
}
