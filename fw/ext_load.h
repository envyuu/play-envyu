/* 052 – Erweiterungs-Code („ext“) über der Bootloader-Grenze: prüfen und aus der eigenen .ppf nachladen.
 *
 * Warum: Der Rev-A-Bootloader nimmt keine Images mit Adressen ab 0xC3000 an (Gerät 24.11.2026, „update failed“),
 * ignoriert aber alles hinter dem letzten Ende-Satz der .ppf. Die Firmware selbst kann den Flash ab 0xC3000 löschen und
 * beschreiben (Patch 051). Also: ext-Code als Anhang in derselben .ppf, beim Start einmalig nach 0xC3000 schreiben.
 *
 * Anhang (hinter dem letzten ":00000001FF\r\n"), nur ASCII, vom Bootloader ignoriert:
 *   ";ENVYEXT 1 LLLLLLLL CCCCCCCC\r\n"        30 Byte: Länge, CRC32 des ganzen Images (Hex, Großbuchstaben)
 *   ";" + 64 Hexziffern + "\r\n"               67 Byte je 32 Byte Image, L ist ein Vielfaches von 32
 * Image (ab 0xC3000): Kopf 16 Byte { Magie 'ENVX', Länge L, CRC32 von Byte 16…L-1, Reserve }, dann Code/Daten.
 *
 * Gültig ist der Flash, wenn Kopf und CRC zum Hauptbild passen (ext_expect_t, vom Build eingetragen). Schreiben: erst alle
 * Sektoren löschen, dann ab Byte 16 programmieren, den Kopf ZULETZT → ein Abbruch (Strom weg) hinterlässt keinen gültigen
 * Kopf, beim nächsten Start wird neu geschrieben. Nie eine nicht gelöschte Phrase programmieren (sonst Hänger, 051).
 *
 * Portabel (Host-Test ext_load_test.c): Dateizugriff und Flash-Befehle über ext_io_t.
 */
#ifndef EXT_LOAD_H
#define EXT_LOAD_H
#include <stdint.h>

#define EXT_BASE      0x000C3000u
#define EXT_LIMIT     0x00100000u
#define EXT_MAGIC     0x58564E45u      /* "ENVX" */
#define EXT_HDR_LINE  30u
#define EXT_LINE      67u

typedef struct { uint32_t magic, len, crc_rest, crc_full; } ext_expect_t;   /* im Hauptbild, vom Build eingetragen */
typedef struct { uint32_t magic, len, crc_rest, rsv; } ext_hdr_t;            /* am Anfang des Images */

typedef struct {
    void *ctx;
    /* Kandidaten (.ppf-Dateien) nacheinander öffnen: 1 = geöffnet (*size = Dateigröße), 0 = keine weitere */
    int (*open_next)(void *ctx, uint32_t *size);
    int (*read_at)(void *ctx, uint32_t off, uint8_t *buf, uint32_t n);   /* 0 = ok */
    void (*close)(void *ctx);
    uint32_t (*erase)(void *ctx, uint32_t addr);                           /* FSTAT, 0x80 = ok */
    uint32_t (*prog)(void *ctx, uint32_t addr, const uint8_t *b8);         /* FSTAT, 0x80 = ok */
    const volatile uint8_t *(*flash)(void *ctx, uint32_t addr);            /* Lesezeiger (Gerät: addr selbst) */
    void (*progress)(void *ctx, uint32_t phase, uint32_t n);               /* optional (0): EXT_P_* */
} ext_io_t;
enum { EXT_P_FILE = 1, EXT_P_CHECKED, EXT_P_ERASED, EXT_P_PROGRAMMED, EXT_P_DONE, EXT_P_SECTOR, EXT_P_PROG_N, EXT_P_READ1, EXT_P_PROG1 };   /* 14.12.: READ1/PROG1 = erstes Lesen/Schreiben nach dem Löschen (Hänger-Ort) */
#define EXT_CHUNK_LINES 16u                                                /* Zeilen je Lesezugriff (≈ 1 KB) */

enum { EXT_OK_PRESENT = 1, EXT_OK_WRITTEN = 2, EXT_ERR_NOFILE = -1, EXT_ERR_FLASH = -2, EXT_ERR_EXPECT = -3 };

uint32_t ext_crc32(uint32_t crc, const uint8_t *p, uint32_t n);   /* Start 0xFFFFFFFF, Ende ~crc wie zlib */
/* 1, wenn der Flash ab EXT_BASE genau das erwartete Image trägt. _mem: direkt aus dem Speicher (Gerät, sn_guard) */
int ext_flash_ok_mem(const ext_expect_t *e);
int ext_flash_ok(const ext_io_t *io, const ext_expect_t *e);
/* Prüfen und nötigenfalls schreiben. Rückgabe EXT_OK_* oder EXT_ERR_*. */
int ext_load(const ext_io_t *io, const ext_expect_t *e);

#endif
