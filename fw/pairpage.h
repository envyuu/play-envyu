/* 0.3 (11.12.): Paarseite – die Zwei-Parameter-Seite der Firmware (Step-Seite, Klasse 0xA0888) im neuen Stil.
 * Zustand im frueheren sv_t.frei_ (0x1FFFB954, 32 Byte; mainpage.c ist seit 10.12. aus dem Build – nie beide zugleich bauen).
 * wave.c (Hauptbild) haelt die Ebene je Knob und schaltet zwischen Waveform-Seite und Paarseite; pairpage.c (ext) zeichnet. */
#ifndef PAIRPAGE_H
#define PAIRPAGE_H
#include <stdint.h>

#define PP_MAGIC 0x50A1B0E1u
typedef struct {
    uint32_t magic;             /* 00 */
    uint16_t mem;               /* 04 Ebene je Knob: Bit k = unten (Nutzer 11.12.: Knob merkt sich oben/unten) */
    uint8_t  rz_amt;            /* 06 Randomize: Amount 0…100 */
    uint8_t  rz_midi;           /* 07 Randomize: 1 = MIDI-Typenliste */
    int8_t   last0, last1;      /* 08 Paar der Seite beim letzten Blick (Seite+0x104/+0x105) */
    uint8_t  sel;               /* 0A Block der Seite (Seite+200) beim letzten Blick */
    uint8_t  on;                /* 0B Paarseite zeichnet */
    int8_t   i0, i1;            /* 0C Paar fuer die Anzeige: i0 = obere Ebene des Knobs */
    uint8_t  foc;               /* 0E 0 = oben, 1 = unten */
    uint8_t  t;                 /* 0F Spur */
    uint32_t view;              /* 10 Seite */
    uint32_t drawn;             /* 14 letztes Bild (ms) */
    uint8_t  kind;              /* 18 0 = Step-Paar, 1 = Randomize, 2 = Funktions-Popup (rz_amt/rz_type = Balken %, 255 = keiner), 3 = Sample-Paar */
    uint8_t  rz_type;           /* 19 Randomize: Typindex */
    uint8_t  rz_max;            /* 1A Randomize: hoechster Typindex */
    uint8_t  dirty;             /* 1B neu zeichnen (Encoder: Filtertyp) */
    uint32_t sig;               /* 1C Pruefsumme LFO-Lauf */
} pp_t;
#define PP ((volatile pp_t *)0x1FFFB954u)
_Static_assert(sizeof(pp_t) == 32u, "pp_t passt in sv_t.frei_");
/* sv_t (slview.h) liegt bei 0x1FFFB940, frei_ bei +0x14 = 0x1FFFB954, 32 Byte; sv_reset laesst den Bereich stehen */

/* pairpage.c (ext); im Hauptbild schwach eingebunden */
int  pp_take(uint32_t view, int32_t i0, int32_t i1, uint32_t sel);   /* 1 = Paarseite zeichnet dieses Paar */
int  pp_take_wave(uint32_t view, int32_t i0, int32_t i1, uint32_t sel, uint32_t t);   /* 12.12.: Sample-Paar (kind 3) */
void pp_draw(void);
int  pp_poll(void);                                                    /* 1 = neu zeichnen (LFO-Punkt, Filtertyp) */
int  pp_enc(int delta);                                                /* 1 = Encoder genommen (Filterseite: Typ) */
#define PP_RZ_LIST_MIDI 0x00038E64u   /* Flash-Literale in FUN_00038d74 (gepatcht: NIS_LIST / AUD_LIST), Eintrag 100 Byte, +0 Name */
#define PP_RZ_LIST_AUD  0x00038E70u
#endif
