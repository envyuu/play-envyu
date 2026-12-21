/* 0.3 F22: Audio-Last in der Kopfzeile (cpu.c, ext) – Zustand und Einstellung „CPU Meter“ (usbmenu.c, Hauptbild) */
#pragma once
#include <stdint.h>
#define CM_MAGIC 0x43505530u
typedef struct {
    uint32_t magic;            /* 00 */
    int32_t  on, saved, seen;  /* 04 Einstellung (EnumItem schreibt int32), Stand der Datei, zuletzt gesehen */
    uint32_t a_sum, a_cnt;     /* 10 Summe/Anzahl der Audioblöcke beim letzten Fenster */
    uint32_t t_win;            /* 18 Fensterbeginn (ms), 0 = noch keins */
    uint32_t disp;             /* 1C Pixel + 1 | Stufe << 8 | Takt << 15 | Mittel×16 << 16 (0 = nichts) */
} cm_t;
_Static_assert(sizeof(cm_t) <= 0x20, "cm_t 0x1FFFAFE0..0x1FFFAFFF");
#ifdef HOST_TEST
extern uint8_t host_cm_ram[0x20];
#define CM ((volatile cm_t *)(void *)host_cm_ram)
#else
#define CM ((volatile cm_t *)0x1FFFAFE0u)
#endif
void cm_poll(void);
void cm_end(uint32_t t0);
uint32_t cm_micros(void);
