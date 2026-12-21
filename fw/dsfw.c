/* envyu DS – Firmware-Seite (052, ext-Bereich): Zeigertabelle, Speicher, Einstieg aus gr_update.
 * Läuft nur, wenn der ext-Bereich gültig ist (sonst Sicherheitsnetz → Original-Firmware, gr_update wird nie erreicht).
 * Zustand ds_play_t (~2,3 KB) auf dem Heap, angelegt beim Start aus gr_clear (sl_init). Zeiger in SRAM_L 0x1FFF9A3C (frei
 * zwischen SN_FLAG 0x1FFF9A38 und rs_t 0x1FFF9A40). Nach dem Einschalten nicht definiert → immer neu anlegen (Lehre aus 043). */
#include <stdint.h>
#include "ds_play.h"

#define DSP        (*(ds_play_t **)0x1FFF9A3Cu)
#define DS_ALLOC(n) (((void *(*)(uint32_t))0x00056F5Du)(n))
#define GAIN_TAB   (*(const int16_t *volatile *)0x20001C28u)
#define BLOCK_ALLOC  ((uint8_t *(*)(uint32_t))0x00017195u)
#define BLOCK_FREE   ((void (*)(uint8_t *))0x00017245u)
#define TRANSMIT     ((void (*)(uint8_t *, uint8_t *, uint32_t))0x00017295u)

void ds_fw_init(void) {
    ds_play_t *p = (ds_play_t *)DS_ALLOC(sizeof(ds_play_t));
    if (p) ds_play_init(p);
    DSP = p;
}

/* 1 = Stimme von DS gerechnet; 0 = weiter im Original-/Slicer-/Granular-Pfad */
int ds_fw_update(uint8_t *st) {
    ds_play_t *p = DSP;
    if (!p) return 0;
    ds_fw_t fw = { BLOCK_ALLOC, BLOCK_FREE, TRANSMIT, GAIN_TAB };
    return ds_voice_update(p, &fw, st);
}

ds_play_t *ds_fw_state(void) { return DSP; }
