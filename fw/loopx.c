/* 052: Hauptschleifen-Arbeit der Funktionen (ext-Bereich). Aufruf nur aus loop_boot (guard.c), wenn ext gültig ist. */
void um_poll(void);
void sl_poll(void);
void rec_poll(void) __attribute__((weak));
void pf_poll(void) __attribute__((weak));
void ds_save_poll(void);
void lfo_poll(void) __attribute__((weak));   /* 055 */
#include <stdint.h>
#include "cpu.h"
void mt_poll(void);                          /* 0.3 F10 (mtab.c) */
/* 16.12. (Messung am Geraet: beim Drehen nur ~10 Bilder/s, Schleife dabei 5…10 ms, CPU halb frei): Die Firmware macht je Hauptschleife
 * EINEN Schritt des Widget-Managers (zeichnen → kopieren → Bild = 3 Schleifen je Widget). Jeder Knob-Schritt reiht mehrere Firmware-
 * Widgets ein → die Schlange wurde nie leer, unsere Seite kam nur ueber die 100-ms-Notbremse (RQ_MAX_MS) dran. Darum hier weitere
 * Schritte (echte WidgetMgr_update 0x3E78), solange es vorangeht und hoechstens 3 ms. Gleiche Stelle im Ablauf wie Hal_update:
 * nach wv_guard, vor App->update → kein Bild einer alten Seite. */
#define MGR        0x1FFF42CCu
#define MR32(o)    (*(const volatile uint32_t *)(MGR + (o)))
#define STEPS_US   3000u
void wv_steps(uint32_t t0) {
    if (MR32(0u) != 0x0009AA1Cu) return;
    for (uint32_t n = 0; n < 24u && cm_micros() - t0 < STEPS_US; n++) {
        uint32_t a = MR32(0x14u) & 0xFFFFu, b = MR32(0x24u);              /* Zustand + Commit offen, Leseindex */
        if (!(a & 0xFFu) && MR32(0x20u) == b) return;                     /* nichts zu tun */
        ((void (*)(uint32_t))0x00003E79u)(MGR);
        if ((MR32(0x14u) & 0xFFFFu) == a && MR32(0x24u) == b) return;     /* Koprozessor beschaeftigt: naechste Schleife */
    }
}
void loop_ext(void) {
    uint32_t t0 = cm_micros();                    /* 15.12.: Zeitmessung (cpu.c) */
    cm_poll();                                    /* 0.3 F22: Audio-Last in der Kopfzeile */
    wv_steps(t0);                                 /* 16.12.: Anzeige zuegig abarbeiten */
    um_poll();                                    /* 017: Menue "USB Audio" anwenden, Datei lesen/schreiben */
    sl_poll();                                    /* 021: Menue "Engines", Projekt-Engines (024) */
    if (rec_poll) rec_poll();                     /* 024: USB-Eingang → Samples/USB Rec */
    if (pf_poll) pf_poll();                       /* 045: Anschlag-Blinken in Perform (pf.c) */
    ds_save_poll();                               /* 052: DS Save as new (dssave.c) */
    if (lfo_poll) lfo_poll();                     /* 055: LFO-Zustand, Tempo, Seite */
    mt_poll();                                    /* 0.3 F10: Reiter-Band beim Verlassen des Menues weg */
    cm_end(t0);
}
