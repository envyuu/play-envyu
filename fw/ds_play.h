/* envyu DS – Anbindung an die Sampler-Stimme der Play (Rev A).
 *
 * Erkennung: Eine Stimme spielt Drum-Synth, wenn ihr Sample mit der DS-Signatur beginnt (8 leise Samples,
 * ≤ 41 LSB ≈ −58 dBFS). Die Platzhalter-WAVs („DS Kick.wav“ …, Werkzeug ds_kit) enthalten danach den Klang mit
 * Standardwerten: Ohne Engine spielt die Play sie als normales Sample, mit Engine rechnet der Synth live.
 * Kein Menü, keine Spur-Einstellung: Modellwahl über den Sample-Browser, pro Step über das Step-Sample.
 *
 * Firmware-Zugriffe nur über ds_fw_t (Zeigertabelle) → ohne feste Adressen, am Host testbar, später nachladbar.
 */
#ifndef DS_PLAY_H
#define DS_PLAY_H
#include <stdint.h>
#include "ds.h"

#define DS_SIG_LEN   8u
/* 24.11.: Preset hinter der Signatur. 2 Markenwerte, 20 Byte als 40 Halb-Bytes (−8…+7), 1 Prüfwert → alle |x| ≤ 41.
 * Byte 0–3: tone, decay, snap, drive (0…255), Byte 4–19: x[0…15]. Alte WAVs ohne Preset bleiben gültig (Modell-Standard). */
#define DS_PRESET_BYTES 20u
#define DS_HDR_LEN   (DS_SIG_LEN + 2u + 2u * DS_PRESET_BYTES + 1u)   /* 51 Samples ≈ 1,2 ms */
#define DS_NSLOTS    10u     /* 8 Spuren + Vorhören + Reserve */
#define DS_PLAY_MAGIC 0x53445945u      /* "EYDS" */

/* Stimmen-Offsets (relativ zur Sampler-Stimme st = Knoten + 0xD8), aus granular.c/gr_update übernommen ✅ */
#define ST_PLAYING   0x18   /* u8: Stimme läuft */
#define ST_DATA      0x1C   /* u32: Zeiger auf int16-Samples */
#define ST_CHANNELS  0x20   /* u32: 1 = mono */
#define ST_LEN       0x24   /* u32: Länge in Frames */
#define ST_RATE      0x3C   /* float: Lesegeschwindigkeit (Note + Microtune) */
#define ST_GAIN_TGT  0x50   /* s16: Pegeltabellen-Index Ziel */
#define ST_GAIN_CUR  0x52   /* s16: Pegeltabellen-Index aktuell */
#define ST_RESTART   0x54   /* u8: Sampler_start hat neu gestartet */
#define ST_LAST      0x56   /* s16: letztes Sample (Knackschutz) */
#define ST_MASK      0x64   /* u16: Bit-Depth-Maske */
#define NODE_FROM_ST 0xD8
#define NODE_SLOT(k) (4u + 16u * (k))   /* Step-Slots im Knoten; 8 Start, 9 End, 10 Attack, 11 Decay */

typedef struct {
    uint8_t *(*block_alloc)(uint32_t);
    void (*block_free)(uint8_t *);
    void (*transmit)(uint8_t *st, uint8_t *blk, uint32_t ch);
    const int16_t *gain_tab;            /* 10001 × s16, Index 0…10000 */
} ds_fw_t;

typedef struct {
    uint32_t st;                         /* Stimme (Adresse), 0 = frei */
    uint32_t last_use;                   /* Blockzähler, für Verdrängung */
    uint32_t pos;                        /* 24.11.: Frames seit dem Anschlag (Play-Hüllkurve, Sample End) */
    ds_par_t par;
    ds_voice_t v;
} ds_slot_t;

#define DS_NED 8u
typedef struct { int16_t si; uint16_t h; uint8_t dirty, tries; int8_t hd[DS_HDR_LEN]; uint8_t body; } ds_ed_t;   /* si < 0: frei; h: Prüfwert des Namens; body (16.12.): 1 Klang neu rendern, 2 danach Datei schreiben */

typedef struct {
    uint32_t magic;
    uint32_t blocks;
    uint32_t n_render, n_trig, n_end;    /* Zähler für Tests/Diagnose */
    uint8_t  pg_on, pg_req, pg_foc, pg_r; /* 052: DS-Seite in View (wave.c): an, angefordert, Fokus (Knob+1) */
    int16_t  undo[8][DS_HDR_LEN];         /* 052: Mutate-Rückschritte (roher Preset-Kopf des WAVs), Ring */
    uint8_t  un, uh, save_req, save_busy;  /*      Anzahl, Kopf, Save as new angefordert, läuft */
    uint32_t msg_until;                    /*      Meldung im Seitenfuß bis (ms) */
    int16_t  pg_si; uint8_t pg_t, pg_r2;   /*      052: zuletzt gehaltenes DS-Sample (bleibt nach dem Loslassen), Spur */
    char     msg[28];
    ds_slot_t slot[DS_NSLOTS];
    float tmp[DS_BLOCK];
    /* 15.12.: DS-Sounds gehören zum Projekt (dssave.c). Nur hinten anhängen, Tests rechnen mit festen Offsets davor. */
    ds_ed_t  ed[DS_NED];                  /*      geänderte Sounds: Ausgangs-Kopf seit dem Laden des Projekts, noch zu schreiben */
    uint32_t ed_ms;                       /*      letzte Änderung (ms) */
    int16_t  und_si;                      /*      Sample, zu dem die Mutate-Rückschritte gehören */
    uint8_t  ed_rr;                       /*      Verdrängung, wenn alle Plätze belegt sind */
    uint8_t  hold;                        /*      Save new mit gehaltenem Step angefordert */
    uint8_t  own, upd;                    /*      Save-Liste: eigener Sound (Zeile „Update“), Rückfrage offen */
    char     cur[34];                     /*      Save-Liste: Name des aktuellen Sounds */
    uint32_t n_flush, n_err;              /*      Zähler (PEEK) */
    /* 16.12.: Klang im Sample nachführen (dssave.c rj_*): Arbeitspuffer (Heap, nur während ein Auftrag läuft), Platz, Schritt, Stand */
    uint32_t rj, rj_pos, rj_ms;
    int16_t  rj_si; uint8_t rj_st, rj_tries;
    uint32_t n_body;                      /*      fertige Aufträge (PEEK) */
    /* 16.12.: Leuchtpunkt „weicht vom gespeicherten Sound ab“: Kopf der Bibliotheks-/Pack-Datei des gezeigten Sounds */
    int16_t  ref_si; uint16_t ref_h; uint8_t ref_ok, mod; int8_t ref_hd[DS_HDR_LEN];
    uint32_t ref_ms;
    uint8_t  kit_req, kit_n, kit_left;    /* 16.12.: Menü „Delete Unused DS Kit“: läuft, gelöscht, noch benutzt */
    /* 20.12. (projsafe.c): Plätze, deren Datei beim Laden nicht ankam (im Projekt nicht löschen), Meldung 1 Laden / 2 Speichern, Abgleich läuft,
     * Pattern nicht lesbar; Zähler: nachkopiert, aus dem/in den Speicher nachgeholt (PEEK) */
    uint32_t pj_keep[8]; uint8_t pj_msg, pj_sync, pj_pat, un_r; uint32_t pj_copy, pj_mem;
} ds_play_t;

void ds_play_init(ds_play_t *P);
/* Liefert das Modell (0…DS_NMODELS-1), wenn die Daten mit der DS-Signatur beginnen, sonst -1. */
int  ds_sig_model(const int16_t *d, uint32_t len);
/* Schreibt die Signatur für Modell m in d[0..7]. */
void ds_sig_write(int16_t *d, uint32_t m);
/* Preset lesen: 1 = gültig (p->tone/decay/snap/drive/x gesetzt), 0 = keins (p unverändert). */
int  ds_sig_preset(const int16_t *d, uint32_t len, ds_par_t *p);
/* Schreibt Signatur (Modell p->model) + Preset in d[0..DS_HDR_LEN-1]. */
void ds_sig_write_preset(int16_t *d, const ds_par_t *p);
/* Ersatz für TrackVoice_update: 1 = Stimme von DS gerechnet, 0 = nicht zuständig (Original aufrufen). */
int  ds_voice_update(ds_play_t *P, const ds_fw_t *fw, uint8_t *st);
/* Slotwert → 0…1 (für Tests) */
float ds_slot_norm(const uint8_t *slot);
float ds_rate_to_note(float rate);

#endif
