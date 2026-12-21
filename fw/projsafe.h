/* projsafe.c (20.12.) */
#ifndef PROJSAFE_H
#define PROJSAFE_H
#include <stdint.h>
/* fester Platz im SDRAM (32 KB am Ende des Sample-Speichers) oder 0 → dann Heap. Nicht fuer Dateipuffer (DMA) und nicht fuer Audio. */
void *ext_ram(uint32_t off, uint32_t n);
#define XR_FX 0x0000u   /* fx_t   (fixed.c)  */
#define XR_SV 0x2000u   /* sv_x_t (slview.c) */
#endif
