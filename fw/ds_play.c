/* envyu DS – Anbindung an die Sampler-Stimme. Siehe ds_play.h. STATUS v0.5: Host + Emulator (fw/emu_ds.py 22/22), nicht am Gerät.
 * Ablauf je Audioblock (128 Frames) wie gr_update (granular.c): Block holen, rendern, Bit-Depth-Maske und
 * Pegeltabelle wie Sampler_render anwenden, Knackschutz beim Neustart, senden, freigeben.
 */
#include "ds_play.h"

#ifdef HOST_TEST
extern uint8_t *ds_host_base;                           /* 64-Bit-Host: u32-Felder der Stimme sind Versätze ab hier */
#define U2P(x) ((const void *)(ds_host_base + (x)))
#else
#define U2P(x) ((const void *)(uintptr_t)(x))
#endif
#define CLAMP(x, a, b) ((x) < (a) ? (a) : (x) > (b) ? (b) : (x))
#define MAXF(a, b) ((a) > (b) ? (a) : (b))

/* Signatur: 6 feste Werte, dann Modell und Prüfwert. Alle |x| ≤ 41 (≈ −58 dBFS, unhörbar als Sample-Anfang). */
static const int16_t k_sig[6] = { 17, -19, 23, -29, 31, -37 };

int ds_sig_model(const int16_t *d, uint32_t len) {
    if (!d || len < DS_SIG_LEN) return -1;
    for (uint32_t i = 0; i < 6u; i++) if (d[i] != k_sig[i]) return -1;
    int32_t m = d[6] - 1;
    if (m < 0 || m >= (int32_t)DS_NMODELS || d[7] != -(41 - m)) return -1;
    return (int)m;
}
void ds_sig_write(int16_t *d, uint32_t m) {
    for (uint32_t i = 0; i < 6u; i++) d[i] = k_sig[i];
    d[6] = (int16_t)(m + 1u);
    d[7] = (int16_t)-(41 - (int32_t)m);
}

static const int16_t k_pmark[2] = { 13, -11 };
static inline uint32_t q255(float x) { x = CLAMP(x, 0.0f, 1.0f) * 255.0f + 0.5f; return (uint32_t)x; }

int ds_sig_preset(const int16_t *d, uint32_t len, ds_par_t *p) {
    if (!d || len < DS_HDR_LEN || d[DS_SIG_LEN] != k_pmark[0] || d[DS_SIG_LEN + 1u] != k_pmark[1]) return 0;
    uint8_t b[DS_PRESET_BYTES];
    uint32_t sum = 0;
    const int16_t *q = d + DS_SIG_LEN + 2u;
    for (uint32_t i = 0; i < DS_PRESET_BYTES; i++) {
        int32_t hi = q[2u * i] + 8, lo = q[2u * i + 1u] + 8;
        if (hi < 0 || hi > 15 || lo < 0 || lo > 15) return 0;
        b[i] = (uint8_t)(hi << 4 | lo);
        sum += b[i];
    }
    if (q[2u * DS_PRESET_BYTES] != (int16_t)((int32_t)(sum % 31u) - 15)) return 0;
    p->tone = (float)b[0] * (1.0f / 255.0f); p->decay = (float)b[1] * (1.0f / 255.0f);
    p->snap = (float)b[2] * (1.0f / 255.0f); p->drive = (float)b[3] * (1.0f / 255.0f);
    uint32_t any = 0; for (uint32_t i = 0; i < DS_NX; i++) any |= b[4u + i];
    if (any || p->model == DS_FREE)                       /* 052: alter Rezept-Kopf (x leer) → Modell-Standard behalten */
        for (uint32_t i = 0; i < DS_NX; i++) p->x[i] = b[4u + i];
    return 1;
}
void ds_sig_write_preset(int16_t *d, const ds_par_t *p) {
    ds_sig_write(d, p->model);
    uint8_t b[DS_PRESET_BYTES];
    b[0] = (uint8_t)q255(p->tone); b[1] = (uint8_t)q255(p->decay); b[2] = (uint8_t)q255(p->snap); b[3] = (uint8_t)q255(p->drive);
    for (uint32_t i = 0; i < DS_NX; i++) b[4u + i] = p->x[i];
    d[DS_SIG_LEN] = k_pmark[0]; d[DS_SIG_LEN + 1u] = k_pmark[1];
    int16_t *q = d + DS_SIG_LEN + 2u;
    uint32_t sum = 0;
    for (uint32_t i = 0; i < DS_PRESET_BYTES; i++) { q[2u * i] = (int16_t)((b[i] >> 4) - 8); q[2u * i + 1u] = (int16_t)((b[i] & 15) - 8); sum += b[i]; }
    q[2u * DS_PRESET_BYTES] = (int16_t)((int32_t)(sum % 31u) - 15);
}

void ds_play_init(ds_play_t *P) {
    uint8_t *b = (uint8_t *)P;
    for (uint32_t i = 0; i < sizeof(*P); i++) b[i] = 0;
    P->magic = DS_PLAY_MAGIC;
    P->pg_si = -1; P->pg_t = 0xFFu; P->und_si = -1; P->ref_si = -1;
    for (uint32_t i = 0; i < DS_NED; i++) P->ed[i].si = -1;                      /* 052: DS-Seite: noch kein gehaltenes DS-Sample */
    for (uint32_t i = 0; i < DS_NSLOTS; i++) ds_init(&P->slot[i].v, 0x9E3779B9u * (i + 1u));
}

/* Slot-Wert wie slot_eval (granular.c / FUN_00014658), normiert auf den Bereich des Slots (lo/hi stehen im Slot) */
float ds_slot_norm(const uint8_t *s) {
    const int16_t *src = (const int16_t *)(const void *)s;
    uint8_t mask = s[0xC], mode = s[0xD];
    int32_t v = 0;
    if (mode == 2) {
        if (mask & 4u) { v = src[2]; if (mask & 8u) v += src[3]; }
        else for (uint32_t i = 0; i < 4u; i++) if (mask & (1u << i)) v += src[i];
    } else if (mode == 0) {
        for (uint32_t i = 0; i < 4u; i++) if (mask & (1u << i)) v += src[i];
    } else if (mode == 1) {
        v = 0x8000;
        for (uint32_t i = 0; i < 4u; i++) if (mask & (1u << i)) { int32_t t = v * src[i]; if (t < 0) t += 0x7FFF; v = t >> 15; }
    }
    int32_t lo = src[4], hi = src[5];
    if (hi <= lo) return 0.0f;
    v = CLAMP(v, lo, hi);
    return (float)(v - lo) / (float)(hi - lo);
}

/* log2: Exponent + ln(m) = 2·atanh((m−1)/(m+1)) für m in [1, 2) (|t| ≤ 1/3, Fehler < 3e-7) */
static float log2f_(float x) {
    union { float f; uint32_t u; } v = { x };
    if (!(x > 0.0f)) return -126.0f;
    int32_t e = (int32_t)((v.u >> 23) & 0xFFu) - 127;
    v.u = (v.u & 0x7FFFFFu) | 0x3F800000u;
    float t = (v.f - 1.0f) / (v.f + 1.0f), t2 = t * t;
    float ln = 2.0f * t * (1.0f + t2 * (0.33333333f + t2 * (0.2f + t2 * (0.14285714f + t2 * 0.11111111f))));
    return (float)e + ln * 1.44269504f;
}
float ds_rate_to_note(float rate) { return 60.0f + 12.0f * log2f_(rate); }

/* Klang aus dem WAV: Modell-Standard → Preset im Kopf. Tonhöhe aus der Rate (Note + Microtune).
 * 24.11.: Die Play-Knobs steuern den Synth NICHT mehr (alte Abbildung Start = Tone … entfernt, Entscheidung Nutzer 20.11.).
 * Sie behalten ihre Play-Bedeutung und wirken in ds_voice_update wie beim Sample (Hüllkurve, Schnitt, Start). */
static void map_params(ds_par_t *p, uint32_t model, float rate, const int16_t *data, uint32_t len) {
    ds_defaults(model, p);
    ds_sig_preset(data, len, p);
    p->note = CLAMP(ds_rate_to_note(rate), 0.0f, 127.0f);
}

/* Play-Hüllkurve wie Sampler_render (im Emulator gemessen 24.11.): Der Pegelindex läuft LINEAR, Attack von 0 auf das Ziel
 * über die ersten A·L Frames, Decay vom Ziel auf 0 über die letzten D·L Frames; L = gespielte Länge = WAV-Länge · End.
 * Bei DS ist L die Länge des gerenderten Klangs im WAV (Zeit, unabhängig von der Note). Rückgabe 0…1. */
static float play_env(float pos, float lp, float at, float de) {
    float g = 1.0f;
    if (at > 0.0005f) { float a = pos / (at * lp); if (a < g) g = a; }
    if (de > 0.0005f) { float d = (lp - pos) / (de * lp); if (d < g) g = d; }
    return g < 0.0f ? 0.0f : g;
}

static ds_slot_t *find_slot(ds_play_t *P, uint32_t st, int create, int *fresh) {
    ds_slot_t *fr = 0, *old = 0;
    for (uint32_t i = 0; i < DS_NSLOTS; i++) {
        ds_slot_t *s = &P->slot[i];
        if (s->st == st) { *fresh = 0; return s; }
        if (!s->st && !fr) fr = s;
        if (!old || s->last_use < old->last_use) old = s;
    }
    if (!create) return 0;
    ds_slot_t *s = fr ? fr : old;                        /* frei, sonst am längsten ungenutzt */
    s->st = st;
    *fresh = 1;
    return s;
}

#ifndef HOST_TEST
void ds_lfo_par(uint32_t node, ds_par_t *p) __attribute__((weak));   /* 055i: lfo.c */
#endif
static inline int32_t ssat16(int32_t x) { return x > 32767 ? 32767 : x < -32768 ? -32768 : x; }

int ds_voice_update(ds_play_t *P, const ds_fw_t *fw, uint8_t *st) {
    if (!P || P->magic != DS_PLAY_MAGIC || !fw || !fw->gain_tab) return 0;
    if (!st[ST_PLAYING] || *(uint32_t *)(void *)(st + ST_CHANNELS) != 1u) return 0;
    const int16_t *data = (const int16_t *)U2P(*(uint32_t *)(void *)(st + ST_DATA));
    const uint32_t len = *(uint32_t *)(void *)(st + ST_LEN);
    int model = ds_sig_model(data, len);
    int fresh = 0;
    if (model < 0) {                                     /* gewöhnliches Sample: Original */
        /* 24.11.: Wechselt ein Step derselben Spur von DS auf ein normales Sample, den DS-Slot freigeben. Sonst rechnete
           der nächste DS-Step mit altem Synth-Zustand weiter und der Knackschutz griffe nicht. Nur beim Anschlag prüfen. */
        if (st[ST_RESTART]) { ds_slot_t *o = find_slot(P, (uint32_t)(uintptr_t)st, 0, &fresh); if (o) o->st = 0; }
        return 0;
    }
    const uint8_t *node = st - NODE_FROM_ST;
    const float k_st = ds_slot_norm(node + NODE_SLOT(8)), k_en = ds_slot_norm(node + NODE_SLOT(9));
    const float k_at = ds_slot_norm(node + NODE_SLOT(10)), k_de = ds_slot_norm(node + NODE_SLOT(11));
    if (k_st > 0.0005f) {                                /* Sample Start > 0: das gerenderte WAV spielt als normales Sample */
        ds_slot_t *o = find_slot(P, (uint32_t)(uintptr_t)st, 0, &fresh);
        if (o) o->st = 0;
        return 0;
    }
    P->blocks++;
    ds_slot_t *s = find_slot(P, (uint32_t)(uintptr_t)st, 1, &fresh);
    if (fresh) { uint32_t r = s->v.rnd; ds_init(&s->v, r); s->v.model = 0xFF; }   /* frische Stimme startet aus der Stille; Modell setzt ds_trigger */
    s->last_use = P->blocks;
    uint8_t *blk = fw->block_alloc(1u);
    if (!blk) return 1;
    float rate;
    { union { uint32_t u; float f; } r = { *(uint32_t *)(void *)(st + ST_RATE) }; rate = r.f; }
    map_params(&s->par, (uint32_t)model, rate, data, len);
#ifndef HOST_TEST
    if (ds_lfo_par) ds_lfo_par((uint32_t)(uintptr_t)node, &s->par);   /* 055i: LFO verschiebt Parameter je Block (Preset bleibt) */
#endif
    uint32_t model_was = s->v.model;
    const int32_t tgt = *(int16_t *)(void *)(st + ST_GAIN_TGT);
    if (st[ST_RESTART]) {
        ds_trigger(&s->v, &s->par); P->n_trig++;
        s->pos = 0;
        /* Pegelindex beim Anschlag: Attack ≠ 0 → 0 (wie die Firmware), sonst sofort Ziel (kein weicher Anschlag) */
        *(int16_t *)(void *)(st + ST_GAIN_CUR) = (int16_t)(k_at > 0.0005f ? 0 : tgt);
    }
    /* Play-Hüllkurve und Sample End: Ziel des Pegelindex am Blockende */
    const float lp = MAXF((float)len * k_en, (float)DS_BLOCK);
    const int cut = k_en < 0.9995f || k_de > 0.0005f;    /* sonst klingt der Synth natürlich aus */
    const float pe = (float)(s->pos + DS_BLOCK);
    float env = play_env(pe, lp, k_at, k_de);
    if (cut && pe >= lp) env = 0.0f;                     /* Ende des gespielten Bereichs: im letzten Block ausblenden */
    const int32_t etgt = (int32_t)((float)tgt * env + 0.5f);
    int16_t *out = (int16_t *)(void *)(blk + 8);
    int alive = ds_render(&s->v, &s->par, P->tmp, out, DS_BLOCK);
    P->n_render++;
    /* Pegel wie Sampler_render: Bit-Depth-Maske, Tabellenindex rampt von +0x52 auf +0x50 */
    uint16_t mask = *(uint16_t *)(void *)(st + ST_MASK);
    int32_t gi = *(int16_t *)(void *)(st + ST_GAIN_CUR), d = etgt - gi;
    if (d < 0) d += 0x7F;
    d >>= 7;
    const int16_t *gt = fw->gain_tab;
    for (uint32_t i = 0; i < DS_BLOCK; i++) {
        int32_t x = (int16_t)((uint16_t)out[i] & mask);
        int32_t gidx = gi < 0 ? 0 : gi > 10000 ? 10000 : gi;
        out[i] = (int16_t)ssat16((gt[gidx] * x) >> 14);
        gi += d;
    }
    *(int16_t *)(void *)(st + ST_GAIN_CUR) = (int16_t)gi;
    s->pos += DS_BLOCK;
    if (cut && pe >= lp) alive = 0;
    /* Knackschutz wie im Original nur, wenn der Klang neu anfängt (frische Stimme, anderes Modell). Sonst laufen
       Filter und Phasen des Synths weiter: der Übergang ist schon stetig, das alte Sample würde doppelt addiert. */
    if (st[ST_RESTART] && (fresh || model_was != s->v.model)) {
        int32_t a = *(int16_t *)(void *)(st + ST_LAST);
        if (a) {
            int32_t q = a < 0 ? a + 0x1F : a; q >>= 5;
            for (uint32_t i = 0; i < 64u; i += 2u) {
                out[i] = (int16_t)ssat16(out[i] + a); out[i + 1] = (int16_t)ssat16(out[i + 1] + a);
                a = ssat16(a - q);
            }
        }
    }
    *(int16_t *)(void *)(st + ST_LAST) = out[DS_BLOCK - 1];
    st[ST_RESTART] = 0;
    if (!alive) { st[ST_PLAYING] = 0; s->st = 0; P->n_end++; }   /* ausgeklungen: Stimme frei wie am Sample-Ende */
    fw->transmit(st, blk, 0u);
    fw->block_free(blk);
    return 1;
}
