/* envyu DS – Drum-Synth-Engine (v0.5, Grundstein 17.11.2026; nicht auf dem Gerät gelaufen, siehe README.md)
 *
 * Portabler Kern ohne libm/libgcc: läuft auf dem Host (Tests, WAV-Render) und auf dem K66 (Cortex-M4F,
 * -mfloat-abi=softfp -mfpu=fpv4-sp-d16, Schnittstelle nur Ganzzahlen/Zeiger → linkbar mit dem Rest des Patches).
 * Algorithmen Kick/Kick 2/Snare/Snare 2/Hat nach Plaits (Émilie Gillet, MIT), Clap/Cowbell eigen. Siehe NOTICE.md.
 *
 * Ablauf je Stimme: ds_init einmal, ds_trigger bei Note-on, ds_render je 128er-Block (Parameter dürfen sich je Block ändern).
 */
#ifndef DS_H
#define DS_H
#include <stdint.h>

#define DS_FS     44100.0f
#define DS_BLOCK  128u

enum {
    DS_KICK = 0,   /* analoge Bassdrum (808-artig, Resonator + Pulse) */
    DS_KICK2,      /* synthetische Bassdrum (909-artig, verzerrter Sinus + Klick) */
    DS_SNARE,      /* analoge Snare (5 Moden + gefiltertes Rauschen) */
    DS_SNARE2,     /* synthetische Snare (2 Oszillatoren + Rauschband) */
    DS_HAT,        /* 808-Hat (6 Rechtecke, Swing-VCA); Decay klein = closed, groß = open */
    DS_CLAP,       /* Klatschen: 4 Rauschstöße + Fahne */
    DS_TOM,        /* Tom/Conga: Kick-Resonator höher, weniger Pulse */
    DS_COWBELL,    /* 808-Cowbell: 2 Rechtecke 540/800 Hz, Bandpass */
    DS_FREE,       /* frei programmierbar (Microtonic-Art): Oszillator + Rauschen, Parameter in x[] (24.11.2026) */
    DS_NMODELS
};

/* Parameter, alle normiert 0…1 außer note (MIDI-Note, Bruchteile = Microtune) */
typedef struct {
    uint8_t model;
    float note;      /* 60 = Grundton des Modells */
    float tone;      /* Klangfarbe (hell/dunkel) */
    float decay;     /* Länge */
    float snap;      /* Charakter: Kick = Punch/FM, Snare = Snappy, Hat = Rauschen, Clap = Streuung, Tom = Pitch-Sweep */
    float drive;     /* Sättigung, für alle Modelle gleich */
    float accent;    /* Anschlag (Stärke + Farbe), aus Velocity */
    uint8_t x[16];   /* Free: Preset-Parameter 0…255 (DS_F_*). Rezepte (052): DS_R_* (Pitch, Accent, modellabhängig) */
} ds_par_t;

/* Rezept-Parameter (Index in x[], 24.11.): Pitch 128 = Grundton (±12 Halbtöne), Accent (Anschlag, statt fest 0,8),
 * A/B/C je Modell: Kick A Click (Attack-FM) B Punch (Self-FM); Kick 2 A Dirt B FM-Menge C FM-Abklingen; Clap A Bursts (2…6);
 * Tom A Click; Cowbell A Ratio (1,2…2,0). Sind alle x 0 (alter Kopf), gelten die Modell-Standards. */
enum { DS_R_PITCH = 0, DS_R_ACCENT, DS_R_A, DS_R_B, DS_R_C,
       DS_R_D };   /* 16.12.: Zusatzwert je Modell, 0 = Klang wie vor 0.3 (alte Dateien haben hier 0). Kick Sweep, Tom Noise: 0…255 = Menge;
                    * Snare/Snare 2 Noise-Laenge, Hat Metal, Clap Tail, Cowbell Attack: vorzeichenbehaftet (int8, 0 = neutral) */

/* Free-Parameter (Index in x[]). tone/decay/snap wirken bei Free als Makros (0,5 = neutral):
 * tone verschiebt den Rauschfilter (±3 Oktaven), decay streckt beide Hüllkurven (×¼…×4), snap skaliert die Pitch-Hüllkurve (×0…×2). */
enum {
    DS_F_PITCH = 0,  /* Grundton 20 Hz … 5,1 kHz (bei Note 60), exponentiell */
    DS_F_WAVE,       /* Wellenform stufenlos: Sinus → Dreieck → Sägezahn → Rechteck (bandbegrenzt) */
    DS_F_DECAY,      /* Hüllkurve Oszillator 3 ms … 2,2 s */
    DS_F_PENV,       /* Pitch-Hüllkurve: Tiefe 0 … +60 Halbtöne (quadratisch) */
    DS_F_PDEC,       /* Pitch-Hüllkurve: Abklingzeit 1 ms … 0,5 s */
    DS_F_MODE,       /* Pitch-Mod-Quelle: < 128 Sinus-LFO, ≥ 128 Rauschen (Sample & Hold) */
    DS_F_MODAMT,     /* Pitch-Mod-Tiefe 0 … ±48 Halbtöne (quadratisch) */
    DS_F_MODRATE,    /* Pitch-Mod-Rate 0,5 Hz … 2 kHz (oben FM-artig) */
    DS_F_RING,       /* Ringmodulation 0 … 100 % */
    DS_F_RATIO,      /* Ringmod-Verhältnis 0,5 … 8 (exponentiell) */
    DS_F_NCOLOR,     /* Rauschen: weiß → metallisch (6 Rechtecke, folgen dem Grundton) */
    DS_F_FMODE,      /* Rauschfilter: < 85 Tiefpass, < 170 Bandpass, sonst Hochpass */
    DS_F_CUTOFF,     /* Rauschfilter 40 Hz … 20 kHz */
    DS_F_RESO,       /* Güte 0,5 … 15 */
    DS_F_NDECAY,     /* Hüllkurve Rauschen 2 ms … 1,5 s */
    DS_F_MIX,        /* 0 = nur Oszillator, 255 = nur Rauschen */
    DS_NX
};

typedef struct { float g, r, h, s1, s2; } ds_svf_t;

typedef struct {
    uint8_t model, live, trig, quiet;
    uint32_t rnd;
    uint32_t blocks;
    float peak;                 /* Spitze des letzten Blocks (für Ende-Erkennung) */
    union {
        struct {                /* Kick / Tom */
            int32_t pulse_n, fm_n;
            float pulse, pulse_h, pulse_lp, fm_lp, retrig, lp_out, tone_lp, sw, nenv, nlp;
            ds_svf_t res;
        } k;
        struct {                /* Kick 2 */
            float phase, pnoise, fm, fm_lp, body, body_lp, tr, tr_lp, tone_lp;
            int32_t body_w, fm_w, a_n;      /* a_n: restliche Samples mit voller Rate nach dem Anschlag (K2_ATT) */
            float c_lp, c_hp, n_lp, n_hp;
            ds_svf_t click;
        } k2;
        struct {                /* Snare */
            int32_t pulse_n;
            float pulse, pulse_h, pulse_lp, nenv;
            ds_svf_t res[5], nf;
        } s;
        struct {                /* Snare 2 */
            float ph0, ph1, drum, snare, fm, hp_s, dlp_s, dlp_y;   /* dlp_y: letzter Trommelwert (Interpolation, halbe Rate) */
            int32_t hold;
            ds_svf_t lp;
        } s2;
        struct {                /* Hat */
            uint32_t ph[6];
            float env, nclk, nsmp;
            ds_svf_t col, hp;
        } h;
        struct {                /* Clap */
            float env, tail;
            int32_t t;
            ds_svf_t bp, hp;
        } c;
        struct {                /* Free */
            float ph, rph, lph, penv, aenv, nenv, modv, inc;
            uint32_t mph[6];
            ds_svf_t nf;
        } f;
        struct {                /* Cowbell */
            uint32_t ph0, ph1;
            float env1, env2;
            ds_svf_t bp;
        } cb;
    } u;
} ds_voice_t;

void ds_init(ds_voice_t *v, uint32_t seed);
void ds_trigger(ds_voice_t *v, const ds_par_t *p);
/* Rendert n (<= 128) Samples als int16 nach out. tmp: n floats Arbeitsspeicher. Rückgabe 0 = Stimme ausgeklungen. */
int  ds_render(ds_voice_t *v, const ds_par_t *p, float *tmp, int16_t *out, uint32_t n);

void ds_defaults(uint32_t m, ds_par_t *p);

/* Hilfen (auch für Tests) */
float ds_exp2(float x);
float ds_semis(float s);
float ds_sin2pi(float phase);
const char *ds_model_name(uint32_t m);
float ds_base_hz(uint32_t m);

#endif
