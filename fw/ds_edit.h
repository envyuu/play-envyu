/* envyu DS – Bearbeiten eines DS-Presets (Grundlage der View-Seite, 24.11.2026). Portabel, ohne Firmware-Zugriffe.
 *
 * Regel (Nutzer 24.11.): Auf die DS-Seite kommt NUR, was die Play nicht schon kann. Attack, Decay, Sample Start/End,
 * Volume, Pan, Filter, Overdrive, Bit Depth, Sends bleiben bei den normalen Play-Knobs. Darum fehlt hier „Drive“
 * (= Overdrive der Play); das Preset-Byte bleibt aus Verträglichkeit bestehen (Standard 0).
 *
 * Seite: bis zu 15 Parameter = die 15 Knobs der Play (3 Reihen à 5), Werte 0…255. Namen englisch (Geräte-UI).
 */
#ifndef DS_EDIT_H
#define DS_EDIT_H
#include <stdint.h>
#include "ds.h"

#define DS_EDIT_MAX 15u

/* Art eines Parameters: bestimmt Anzeige und Mutate */
enum { DS_PK_LIN = 0, DS_PK_BIPOLAR, DS_PK_CHOICE };

uint32_t    ds_edit_count(uint32_t model);                       /* Anzahl Parameter der Seite */
const char *ds_edit_name(uint32_t model, uint32_t k);            /* "Tone", "Pitch", … (≤ 8 Zeichen, DS-Seite) */
uint32_t    ds_edit_kind(uint32_t model, uint32_t k);            /* DS_PK_* */
int32_t     ds_edit_slot_param(uint32_t model, uint32_t slot);   /* Knob/Feld → Parameter oder -1 (052) */
uint32_t    ds_edit_get(const ds_par_t *p, uint32_t k);          /* 0…255 */
void        ds_edit_set(ds_par_t *p, uint32_t k, uint32_t v);    /* 0…255, geklemmt */
/* Anzeige des Werts (englisch, ≤ 11 Zeichen), z. B. "62 %", "Saw", "Noise 40", "LP" */
void        ds_edit_text(const ds_par_t *p, uint32_t k, char *out, uint32_t cap);
/* Alle Parameter leicht zufällig verschieben. amount 0…255 (≈ 40 = sanft), seed beliebig. Modell bleibt. */
void        ds_edit_mutate(ds_par_t *p, uint32_t seed, uint32_t amount);

/* Gestückelt (Gerät: Block für Block in die Datei schreiben, ohne großen Puffer). Erster Aufruf liefert den Kopf
 * (DS_HDR_LEN Samples), danach je DS_BLOCK Samples, 0 = fertig. out muss max(DS_HDR_LEN, DS_BLOCK) fassen. */
typedef struct { ds_voice_t v; ds_par_t p; uint32_t pos; uint8_t done; } ds_wav_t;
void        ds_wav_begin(ds_wav_t *w, const ds_par_t *p, uint32_t seed);
uint32_t    ds_wav_next(ds_wav_t *w, int16_t *out, float *tmp);
/* Rendert Kopf (Signatur + Preset) + Klang nach buf. Rückgabe Frames (≥ DS_HDR_LEN), höchstens max.
 * tmp: DS_BLOCK floats. Gemeinsam für ds_kit (Host) und das Speichern am Gerät. */
uint32_t    ds_render_wav(const ds_par_t *p, uint32_t seed, int16_t *buf, uint32_t max, float *tmp);

#endif
