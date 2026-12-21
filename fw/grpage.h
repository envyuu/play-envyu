/* 0.3 – Granular-Seite im Haupt-UI (Nutzer 08.12.2026): eigene Seite in View auf Granular-Spuren, Stil wie die LFO-Seite. */
#ifndef GRPAGE_H
#define GRPAGE_H
#include <stdint.h>

typedef struct {
    uint8_t  tab;               /* 0 Cloud, 1 Sound */
    uint8_t  foc;               /* Knob + 1 (Fokus), 0 = keiner */
    uint8_t  t;                 /* Spur der Seite */
    uint8_t  on;                /* Seite in diesem Durchlauf angefordert */
    uint32_t seen;              /* letzte Anforderung (ms) */
    uint32_t drawn;             /* letztes Neuzeichnen (ms) */
    uint32_t sig;               /* Pruefsumme der angezeigten Werte */
    uint32_t kms[15];           /* letzte Raste je Knob (Beschleunigung) */
    uint32_t frames, polls;     /* Zaehler (Messung) */
    uint16_t key_own;           /* verbrauchte Tastendruecke (Loslassen auch schlucken) */
    uint16_t pad_;
    /* 09.12. (Nutzer): Koerner statt Kugeln/Lupe – jedes gestartete Grain wird gemerkt und als Pixelkorn gezeichnet */
    struct { uint32_t born; uint32_t lo; uint32_t span; int8_t dy; int8_t dir; uint8_t ms10, win; uint8_t seed, pad[3]; } gr[32];
    uint32_t gage[8];           /* Alter je Stimme beim letzten Blick (neues Grain = Alter kleiner) */
    uint8_t  gact, gnext, gseed, gpad;
    uint32_t glast;             /* letztes erkanntes Grain (ms): Nachleuchten animieren */
    uint32_t vv0, vvs;          /* 09.12. abends: sichtbarer Ausschnitt der Wolke (Frames) */
} gp_t;
#define GP_NP 32u

int      gp_view(uint32_t t);                       /* sv_poll: View auf Granular-Spur t → Seite; 1 = gezeigt */
int      gp_active(void);                           /* wave.c wv_draw: Seite zeichnen? */
void     gp_draw(void);                             /* innerhalb CO_BEGIN/CMD_DLSTART */
int      gp_knob(uint32_t knob, int delta);         /* 1 = Knob gehoert der Seite */
int      gp_touch(uint32_t knob, int ev);
int      gp_enc(int delta);
int      gp_button(uint32_t btn, uint32_t ev, uint32_t shift);   /* lrec.c: links oben/unten = CLOUD/SOUND */
volatile gp_t *gp_state(void);                      /* fixed.c (fx_t) */
#endif
