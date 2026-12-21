/* Patch 011 – wie 010 + Diagnosebefehl DIAG fuer den FLASH-Hänger
 * Patch 010 – USB-Upload ueber CDC-Serial (/dev/ttyACM0), Polyend Play Rev A, Firmware 1.6.0
 *
 * Protokoll: Textzeilen mit '\n', Antworten beginnen mit "OK" oder "ERR".
 *   PING                         → OK USBUP 1
 *   LS <ordner>                  → je Eintrag "F <groesse> <name>" bzw. "D <name>", dann "OK <anzahl>"
 *   PUT <pfad> <groesse> <crc32> → "OK READY", danach genau <groesse> Rohbytes;
 *                                  Datei wird geschrieben, zurueckgelesen, CRC geprueft → "OK <crc>" (sonst "ERR …", Datei geloescht)
 *   CRC <pfad>                   → OK <groesse> <crc>
 *   DEL <pfad>                   → OK
 *   FLASH <name>                 → OK FLASHING, ~0,2 s spaeter Update wie im Menue (Board_rebootToBootloader)
 *   GET <pfad>                   → "OK GET", danach Bloecke [u32 Laenge LE][Daten], Block mit Laenge 0 = Ende,
 *                                  dann "OK <groesse> <crc>" (Patch 017; bei Fehler mittendrin Laenge 0xFFFFFFFF + "ERR …")
 *   CFG                          → OK <usb> <mt> <fader> <creative>   (Menue "USB Audio", Patch 017)
 *   CFG <usb|mt|fader|creative> <wert> → OK CFG (wie eine Auswahl im Menue, wird gespeichert)
 * Die Original-Firmware /Firmware/PolyendPlay_v1.6.0.ppf ist gegen PUT/DEL geschuetzt.
 *
 * Firmware-Funktionen: Teensy usb_rx 0x1296C (CDC-RX = EP 2), usb_tx 0x12B14 (CDC-TX = EP 3), usb_malloc 0x11F20,
 * usb_free 0x11F60, usb_tx_packet_count 0x129AC; FatFs f_open 0xFB38, f_read 0xFEB4, f_write 0x10088, f_close 0x104F4,
 * f_unlink 0x1099C, f_opendir 0x107DC, f_closedir 0x10890, f_readdir 0x108FC; Heap 0x56F5C/0x56F6C;
 * Bootloader-Objekt HAL+0xD5C = 0x1FFF449C, Methode 0x85D0 (schreibt /Firmware/_fwinfo, Neustart).
 * Hook: loop() 0xBD70 "bl Hal_update" → loop_hook (laeuft im Hauptschleifen-Kontext, wie die App selbst).
 * Mit -DHOST_TEST wird gegen Attrappen fuer einen PC-Testlauf uebersetzt.
 */
#include <stdint.h>
#include "ext_load.h"
#include "envyu_ram.h"

typedef struct pkt { uint16_t len, index; struct pkt *next; uint8_t buf[64]; } pkt_t;   /* Teensy usb_packet_t */

#ifdef HOST_TEST
extern pkt_t *host_usb_rx(uint32_t ep);
extern void host_usb_tx(uint32_t ep, pkt_t *p);
extern pkt_t *host_usb_malloc(void);
extern void host_usb_free(pkt_t *p);
extern uint32_t host_usb_txcount(uint32_t ep);
extern uint8_t host_usb_configured;
extern uint32_t host_millis;
extern void host_hal_update(void *h);
extern void *host_malloc(uint32_t n);
extern void host_free(void *p);
extern int host_f_open(void *fp, const char *path, uint8_t mode);
extern int host_f_read(void *fp, void *buf, uint32_t n, uint32_t *br);
extern int host_f_write(void *fp, const void *buf, uint32_t n, uint32_t *bw);
extern int host_f_close(void *fp);
extern int host_f_unlink(const char *path);
extern int host_f_opendir(void *dp, const char *path);
extern int host_f_closedir(void *dp);
extern int host_f_readdir(void *dp, void *fno);
extern void host_reboot(void *obj, const char *name);
extern uint8_t host_up_ram[];
#define USB_RX(ep)        host_usb_rx(ep)
#define USB_TX(ep, p)     host_usb_tx((ep), (p))
#define USB_MALLOC()      host_usb_malloc()
#define USB_FREE(p)       host_usb_free(p)
#define USB_TXCOUNT(ep)   host_usb_txcount(ep)
#define USB_CONFIGURED()  (host_usb_configured)
#define MILLIS()          (host_millis)
#define HAL_UPDATE(h)     host_hal_update(h)
#define MALLOC(n)         host_malloc(n)
#define FREE(p)           host_free(p)
#define F_OPEN            host_f_open
#define F_READ            host_f_read
#define F_WRITE           host_f_write
#define F_CLOSE           host_f_close
#define F_UNLINK          host_f_unlink
#define F_OPENDIR         host_f_opendir
#define F_CLOSEDIR        host_f_closedir
#define F_READDIR         host_f_readdir
#define F_MKDIR(p)        (0)
#define F_LSEEK(f, o)     ((void)(f), (void)(o), 1)   /* 09.12.: ext-Lader hat eigene Tests (ext_load_test.c) */
#define REBOOT(name)      host_reboot((void *)0, (name))
extern uint32_t host_boot_obj[3];
extern void host_fs_open(void *out, void *fs, const char *path, int mode, char buffered);
extern int host_fs_write(void *fs, const void *buf, uint32_t n, void *file);
extern void host_fs_close(void *fs, void *file);
extern void host_pinmode(uint32_t pin, uint32_t mode);
extern void host_digitalwrite(uint32_t pin, uint32_t val);
#define BOOT_OBJ          ((volatile uint32_t *)host_boot_obj)
#define FS_OPEN           host_fs_open
#define FS_WRITE          host_fs_write
#define FS_CLOSE          host_fs_close
#define PINMODE           host_pinmode
#define DIGITALWRITE      host_digitalwrite
#define UP_BASE           ((uintptr_t)host_up_ram)
#else
#define USB_RX(ep)        (((pkt_t *(*)(uint32_t))0x0001296Du)(ep))
#define USB_TX(ep, p)     (((void (*)(uint32_t, pkt_t *))0x00012B15u)((ep), (p)))
#define USB_MALLOC()      (((pkt_t *(*)(void))0x00011F21u)())
#define USB_FREE(p)       (((void (*)(pkt_t *))0x00011F61u)(p))
#define USB_TXCOUNT(ep)   (((uint32_t (*)(uint32_t))0x000129ADu)(ep))
#define USB_CONFIGURED()  (*(volatile uint8_t *)0x20000D67u)
#define MILLIS()          (*(volatile uint32_t *)0x20000D7Cu)
#define HAL_UPDATE(h)     (((void (*)(void *))0x0000371Du)(h))
#define MALLOC(n)         (((void *(*)(uint32_t))0x00056F5Du)(n))
#define FREE(p)           (((void (*)(void *))0x00056F6Du)(p))
#define F_OPEN            ((int (*)(void *, const char *, uint8_t))0x0000FB39u)
#define F_READ            ((int (*)(void *, void *, uint32_t, uint32_t *))0x0000FEB5u)
#define F_WRITE           ((int (*)(void *, const void *, uint32_t, uint32_t *))0x00010089u)
#define F_CLOSE           ((int (*)(void *))0x000104F5u)
#define F_UNLINK          ((int (*)(const char *))0x0001099Du)
#define F_OPENDIR         ((int (*)(void *, const char *))0x000107DDu)
#define F_CLOSEDIR        ((int (*)(void *))0x00010891u)
#define F_READDIR         ((int (*)(void *, void *))0x000108FDu)
#define F_LSEEK           ((int (*)(void *, uint64_t))0x00010571u)   /* 052: FSIZE_t 64 Bit (Ofs in r2:r3), wie usbrec.c */
#define F_MKDIR           ((int (*)(const char *))0x00010A79u)      /* 052: f_mkdir (Vault USB_Upload) */
#define REBOOT(name)      (((void (*)(void *, const char *))0x000085D1u)((void *)0x1FFF449Cu, (name)))
#define BOOT_OBJ          ((volatile uint32_t *)0x1FFF449Cu)   /* {vptr, fs*, pin (u8)} */
#define FS_OPEN           ((void (*)(void *, void *, const char *, int, char))0x000077E1u)   /* (out{file*,ok}, fs, pfad, schreiben, gepuffert) */
#define FS_WRITE          ((int (*)(void *, const void *, uint32_t, void *))0x00007EE5u)
#define FS_CLOSE          ((void (*)(void *, void *))0x00008115u)
#define PINMODE           ((void (*)(uint32_t, uint32_t))0x00013931u)
#define DIGITALWRITE      ((void (*)(uint32_t, uint32_t))0x000138C1u)
#define UP_BASE           0x1FFFB000u            /* SRAM_L, hinter dem FX-Zustand (bis 0x1FFFAF68) */
#endif

#if defined(HOST_TEST) && !defined(__arm__)
#define ARM_ASM(x)  __asm__ volatile ("" ::: "memory")   /* 09.12.: Host (x86/arm64) – nur Speicherbarriere, sonst baute up_test auf dem Mac nicht */
#else
#define ARM_ASM(x)  __asm__ volatile (x ::: "memory")
#endif
#define EP_RX       2u
#define EP_TX       3u
#define FA_READ     0x01u
#define FA_WRITE_NEW 0x0Au                       /* FA_WRITE | FA_CREATE_ALWAYS, wie die Firmware */
#define FIL_SIZE    0x250u                       /* wie die Firmware (0x2E2C) */
#define DIR_SIZE    0x50u                        /* wie die Firmware (0x2C10) */
#define FNO_SIZE    0x120u                       /* FILINFO: fsize 8, fdate, ftime, fattrib +0xC, altname, fname +0x1A[256] */
#define BUF_SIZE    2048u   /* 10.12.: war 4096. fx_t (Fixed + Granular-Seite, 4400 B) wird bei erster Benutzung aus dem
                                  groessten freien Heap-Block geschnitten (7672 → ~3440 B) → MALLOC(4096) scheiterte = ERR OPEN.
                                  2048 + FIL (592) passen danach noch. Nur die Konstante, Lader/up_t unveraendert. */
#define TIMEOUT_MS  3000u
#define FLASH_DELAY_MS 200u
#define MAXLINE     160u
#define MAXPATH     100u
#define MAGIC       0x55B10AD1u

enum { S_IDLE, S_RECV, S_VERIFY, S_CRC, S_LS, S_FLASH, S_GET };

typedef struct {
    uint32_t magic, state;
    uint32_t linelen, overflow;
    uint32_t size, done, crc_expect, crc, buflen, count, bufpos;
    uint32_t last_ms;
    void    *fil, *dir, *fno;
    uint8_t *buf;
    char     line[MAXLINE];
    char     path[MAXPATH];
} up_t;
#define UP ((up_t *)UP_BASE)
_Static_assert(sizeof(up_t) <= 0x1FFFB3F0u - 0x1FFFB000u, "up_t ragt in den Lader-Zustand (envyu_ram.h, 052) bzw. die Namenspuffer");

static const char ORIGINAL[] = "/Firmware/PolyendPlay_v1.6.0.ppf";

#ifndef NO_UM
int  um_get(uint32_t k);                   /* usbmenu.c (Patch 017) */
int  um_set(uint32_t k, int32_t v);
void um_poll(void);
void sl_poll(void);   /* Patch 021 */
#endif
void rec_poll(void) __attribute__((weak));   /* Patch 024 (usbrec.c) */
void pf_poll(void) __attribute__((weak));    /* 045 (pf.c) */
int  rec_request(int on) __attribute__((weak));
void rec_status(uint32_t *st, uint32_t *ds, uint32_t *drops, uint32_t *num, int32_t *err) __attribute__((weak));

/* ---------- kleine Helfer (keine libc) ---------- */
#ifndef HOST_TEST
/* Falls GCC trotz -fno-builtin einen memset-Aufruf erzeugt (Struktur-Initialisierung) */
void *memset(void *d, int c, unsigned n) { volatile uint8_t *p = (volatile uint8_t *)d; while (n--) *p++ = (uint8_t)c; return d; }
#endif
static uint32_t slen(const char *s) { uint32_t n = 0; while (s[n]) n++; return n; }
static int seq(const char *a, const char *b) { while (*a && *a == *b) { a++; b++; } return *a == *b; }
static int starts(const char *s, const char *p) { while (*p) if (*s++ != *p++) return 0; return 1; }
static int ends(const char *s, const char *e) {
    uint32_t a = slen(s), b = slen(e);
    return a >= b && seq(s + a - b, e);
}

typedef struct { char s[MAXLINE]; uint32_t n; } out_t;
static void o_str(out_t *o, const char *s) { while (*s && o->n < MAXLINE - 2u) o->s[o->n++] = *s++; }
static void o_dec(out_t *o, uint32_t v) {
    char t[11]; int k = 0;
    do { t[k++] = (char)('0' + v % 10u); v /= 10u; } while (v);
    while (k) { if (o->n < MAXLINE - 2u) o->s[o->n++] = t[--k]; else k--; }
}
static void o_hex(out_t *o, uint32_t v) {
    for (int k = 28; k >= 0; k -= 4) if (o->n < MAXLINE - 2u) o->s[o->n++] = "0123456789abcdef"[(v >> k) & 15u];
}

/* Zeile senden (in Paketen < 64 Byte, damit der Host nie auf ein kurzes Paket warten muss). Ohne Platz → verwerfen. */
static void send_line(out_t *o) {
    o->s[o->n++] = '\n';
    for (uint32_t off = 0; off < o->n; ) {
        if (USB_TXCOUNT(EP_TX) >= 6u) return;
        pkt_t *p = USB_MALLOC();
        if (!p) return;
        uint32_t k = o->n - off; if (k > 63u) k = 63u;
        for (uint32_t i = 0; i < k; i++) p->buf[i] = (uint8_t)o->s[off + i];
        p->len = (uint16_t)k; p->index = 0;
        USB_TX(EP_TX, p);
        off += k;
    }
}
static void reply(const char *a, const char *b) { out_t o; o.n = 0; o_str(&o, a); if (b) { o_str(&o, " "); o_str(&o, b); } send_line(&o); }

/* CRC-32 (zlib), Halbbyte-Tabelle */
static const uint32_t CRC_T[16] = {
    0x00000000u, 0x1DB71064u, 0x3B6E20C8u, 0x26D930ACu, 0x76DC4190u, 0x6B6B51F4u, 0x4DB26158u, 0x5005713Cu,
    0xEDB88320u, 0xF00F9344u, 0xD6D6A3E8u, 0xCB61B38Cu, 0x9B64C2B0u, 0x86D3D2D4u, 0xA00AE278u, 0xBDBDF21Cu };
static uint32_t crc_upd(uint32_t c, const uint8_t *d, uint32_t n) {
    while (n--) { c ^= *d++; c = (c >> 4) ^ CRC_T[c & 15u]; c = (c >> 4) ^ CRC_T[c & 15u]; }
    return c;
}

/* ---------- Ressourcen ---------- */
static void release(void) {
    if (UP->fil) { F_CLOSE(UP->fil); FREE(UP->fil); UP->fil = 0; }
    if (UP->dir) { F_CLOSEDIR(UP->dir); FREE(UP->dir); UP->dir = 0; }
    if (UP->fno) { FREE(UP->fno); UP->fno = 0; }
    if (UP->buf) { FREE(UP->buf); UP->buf = 0; }
    UP->state = S_IDLE;
}
static void fail(const char *why) {
    int partial = (UP->state == S_RECV || UP->state == S_VERIFY);
    release();
    if (partial) F_UNLINK(UP->path);                 /* keine halbe/kaputte Datei liegen lassen */
    if (why) reply("ERR", why);
}
static int open_file(const char *path, uint8_t mode) {
    UP->fil = MALLOC(FIL_SIZE);
    UP->buf = (uint8_t *)MALLOC(BUF_SIZE);
    if (!UP->fil || !UP->buf) { release(); return -1; }
    for (uint32_t i = 0; i < FIL_SIZE; i++) ((uint8_t *)UP->fil)[i] = 0;
    if (F_OPEN(UP->fil, path, mode) != 0) { FREE(UP->fil); UP->fil = 0; release(); return -2; }
    return 0;
}

/* ---------- Befehle ---------- */
static int valid_path(const char *p) {
    uint32_t n = slen(p);
    if (n < 2u || n >= MAXPATH || p[0] != '/') return 0;
    for (uint32_t i = 0; i < n; i++) {
        char c = p[i];
        if ((uint8_t)c < 0x20u || c == '\\' || c == ':' || c == '*' || c == '?') return 0;
        if (c == '.' && p[i + 1] == '.') return 0;
    }
    return 1;
}
static int parse_u32(const char *s, uint32_t base, uint32_t *v) {
    uint32_t r = 0, k = 0;
    for (; *s; s++, k++) {
        uint32_t d;
        if (*s >= '0' && *s <= '9') d = (uint32_t)(*s - '0');
        else if (base == 16u && *s >= 'a' && *s <= 'f') d = (uint32_t)(*s - 'a' + 10);
        else if (base == 16u && *s >= 'A' && *s <= 'F') d = (uint32_t)(*s - 'A' + 10);
        else return 0;
        if (k >= (base == 16u ? 8u : 9u)) return 0;
        r = r * base + d;
    }
    *v = r; return k > 0;
}
static void copy_path(const char *p) { uint32_t i = 0; while (p[i] && i < MAXPATH - 1u) { UP->path[i] = p[i]; i++; } UP->path[i] = 0; }


/* ---------- Diagnose: Board_rebootToBootloader (0x85D0) Schritt fuer Schritt nachstellen ---------- */
static __attribute__((unused)) void wait_tx(uint32_t ms) {                        /* bis die Antworten draussen sind (USB laeuft im Interrupt) */
    uint32_t t = MILLIS();
    while (USB_TXCOUNT(EP_TX) != 0u && MILLIS() - t < ms) { }
}
/* ---------- 051: Flash-Werkzeug ERASE / PROG (oberer Programm-Flash 0xC3000…0xFFFFF) ----------
 * Zweck: Platzloesung ohne Bootloader. Die Firmware beschreibt den Bereich ueber der Bootloader-Grenze selbst.
 * Befunde am Geraet (24.11.): Flash-Befehle im HSRUN-Modus → ACCERR; mit kinetis_hsrun_disable (0x121C4) /
 * kinetis_hsrun_enable (0x121F0) wie Teensyduino-EEPROM geht ERASE (FSTAT 0x80).
 * SICHERHEIT: nur 0xC3000 … 0xFFFFF. Vektoren (0x0) und Flash-Konfiguration (0x400–0x40F) sind unerreichbar.
 * Ablauf: FCCOB-Register aus dem Flash heraus setzen (Controller ist dann frei), Starten + Warten im RAM (Stapel),
 * weil der laufende Code im selben Flash-Block liegt. Interrupts waehrend des Befehls aus.
 * RAM-Code (positionsunabhaengig, ohne Literale), Rueckgabe r0 = FSTAT, 0 = Zeitlimit (≈ 3 s, 052):
 *   movs r1,#0x40 / lsls r1,#8 / adds r1,#2 / lsls r1,#16 / movs r2,#0x80 / strb r2,[r1] / movs r3,#1 / lsls r3,#26
 *   1: ldrb r0,[r1] / lsls r2,r0,#24 / bmi 2f / subs r3,#1 / bne 1b / movs r0,#0 / 2: bx lr
 * 052 (Hänger am Gerät 24.11.: Interrupts blieben aus, USB kam nie hoch): vorher warten, bis der Controller frei ist
 * (CCIF, z. B. EEPROM-Vorgang der Firmware), mit Interrupts AN und Zeitlimit; die Warteschleife im RAM ist begrenzt. */
static const uint16_t k_ftfe_go[] = { 0x2140, 0x0209, 0x3102, 0x0409, 0x2280, 0x700A, 0x2301, 0x069B, 0x7808, 0x0602, 0xD402,
                                      0x3B01, 0xD1FA, 0x2000, 0x4770 };
#define FTFE_B(off) (*(volatile uint8_t *)(0x40020000u + (off)))
/* fccob[0..11] = FCCOB0…FCCOBB (Befehl, Adresse 23:16, 15:8, 7:0, Daten). Rückgabe FSTAT (0x80 = gut), 0x01 = Controller
   blieb belegt, 0x00 = Zeitlimit während des Befehls. */
static uint32_t ftfe_run(const uint8_t *fccob, uint32_t n) {
#ifndef HOST_TEST
    uint32_t ram[sizeof k_ftfe_go / 4u + 1u];
    uint16_t *r = (uint16_t *)ram;
    for (uint32_t i = 0; i < sizeof k_ftfe_go / 2u; i++) r[i] = k_ftfe_go[i];
    { uint32_t t = MILLIS(); while (!(FTFE_B(0) & 0x80u)) { if (MILLIS() - t > 2000u) return 0x01u; } }   /* frei? (Interrupts an; 24.11.: 2 s) */
    int hs = ((int (*)(void))0x000121C5u)();            /* HSRUN aus */
    ARM_ASM("dsb\n isb\n cpsid i");
    uint32_t st = 0x01u;
    if (FTFE_B(0) & 0x80u) {                              /* noch frei (nichts dazwischengekommen) */
        FTFE_B(0) = 0x70u;                                /* RDCOLERR/ACCERR/FPVIOL loeschen */
        for (uint32_t i = 0; i < n; i++) FTFE_B((i & ~3u) + 7u - (i & 3u)) = fccob[i];
        st = ((uint32_t (*)(void))((uintptr_t)ram | 1u))();
        *(volatile uint32_t *)0x4001F004u |= 0x00F80000u; /* FMC: Cache und Puffer verwerfen */
        *(volatile uint32_t *)0x4001F008u |= 0x00F80000u;
    }
    ARM_ASM("dsb\n isb\n cpsie i");
    if (hs) ((int (*)(void))0x000121F1u)();               /* HSRUN wieder an */
    return st;
#else
    (void)fccob; (void)n; return 0x80u;
#endif
}
static int hi_ok(uint32_t a, uint32_t align) { return !(a & (align - 1u)) && a >= 0xC3000u && a <= 0xFFFFFu - (align - 1u); }
static void reply_hex2(const char *w, uint32_t a, uint32_t st) {
    out_t o; o.n = 0; o_str(&o, "OK "); o_str(&o, w); o_str(&o, " "); o_hex(&o, a); o_str(&o, " "); o_hex(&o, st); send_line(&o);
}
static void erase_cmd(uint32_t a) {
    if (!hi_ok(a, 0x1000u)) { reply("ERR", "RANGE"); return; }
    uint8_t c[4] = { 0x09u, (uint8_t)(a >> 16), (uint8_t)(a >> 8), (uint8_t)a };   /* Erase Flash Sector */
    reply_hex2("ERASE", a, ftfe_run(c, 4u));
}
/* Nie eine nicht geloeschte Phrase programmieren: am Geraet 24.11. → FSTAT 0x81 (MGSTAT0), danach haengte das Lesen
   dieser Adresse (Busfehler). Deshalb vorher pruefen, dass die Phrase leer ist (Lesen einer LEEREN Phrase ist sicher). */
static void prog_cmd(uint32_t a, uint32_t w0, uint32_t w1) {
    if (!hi_ok(a, 8u)) { reply("ERR", "RANGE"); return; }
#ifndef HOST_TEST
    if (*(volatile uint32_t *)a != 0xFFFFFFFFu || *(volatile uint32_t *)(a + 4u) != 0xFFFFFFFFu) { reply("ERR", "NOTBLANK"); return; }
#endif
    uint8_t c[12] = { 0x07u, (uint8_t)(a >> 16), (uint8_t)(a >> 8), (uint8_t)a,        /* Program Phrase */
                      /* Geraet 24.11.: FCCOB4…7 = Wort 0 hoechstes Byte zuerst (sonst liest man 44332211 als 11223344) */
                      (uint8_t)(w0 >> 24), (uint8_t)(w0 >> 16), (uint8_t)(w0 >> 8), (uint8_t)w0,
                      (uint8_t)(w1 >> 24), (uint8_t)(w1 >> 16), (uint8_t)(w1 >> 8), (uint8_t)w1 };
    reply_hex2("PROG", a, ftfe_run(c, 12u));
}


/* ---------- 052: ext-Lader (siehe ext_load.h, guard.c) ----------
 * Läuft nur im Original-Modus (Sicherheitsnetz: ext ungültig) bei gutem Hauptbild, aus loop_boot, 1,5 s nach dem Start.
 * Sucht in /Firmware die .ppf mit passendem Anhang, schreibt den Flash ab 0xC3000 und startet die Play danach neu
 * (dann prüft sn_guard erneut und alle Funktionen initialisieren normal). */
extern const volatile ext_expect_t EXT_EXPECT;                    /* guard.c (Kopf) */
int sn_mod_ok(void);                                              /* guard.c */
typedef struct { void *dir, *fno, *fil; uint32_t open; char path[MAXPATH]; } ext_ctx_t;
static int ends_ppf(const char *n) {
    uint32_t l = slen(n);
    if (l < 5u) return 0;
    const char *e = n + l - 4u;
    return e[0] == '.' && (e[1] | 32) == 'p' && (e[2] | 32) == 'p' && (e[3] | 32) == 'f';
}
static int x_open_next(void *c, uint32_t *size) {
    ext_ctx_t *x = (ext_ctx_t *)c;
    if (x->open) { F_CLOSE(x->fil); x->open = 0; }
    for (;;) {
        uint8_t *f = (uint8_t *)x->fno;
        if (F_READDIR(x->dir, f) != 0 || f[0x1A] == 0) return 0;
        if ((f[0x0C] & 0x10u) || !ends_ppf((const char *)(f + 0x1A))) continue;
        const char *pre = "/Firmware/", *nm = (const char *)(f + 0x1A);
        uint32_t i = 0; while (*pre && i < MAXPATH - 1u) x->path[i++] = *pre++;
        while (*nm && i < MAXPATH - 1u) x->path[i++] = *nm++;
        x->path[i] = 0;
        for (uint32_t k = 0; k < FIL_SIZE; k++) ((uint8_t *)x->fil)[k] = 0;
        if (F_OPEN(x->fil, x->path, FA_READ) != 0) continue;
        x->open = 1;
        *size = (uint32_t)f[0] | (uint32_t)f[1] << 8 | (uint32_t)f[2] << 16 | (uint32_t)f[3] << 24;
        return 1;
    }
}
static int x_read_at(void *c, uint32_t off, uint8_t *b, uint32_t n) {
    ext_ctx_t *x = (ext_ctx_t *)c; uint32_t br = 0;
    if (F_LSEEK(x->fil, (uint64_t)off) != 0) return -1;
    return (F_READ(x->fil, b, n, &br) != 0 || br != n) ? -1 : 0;
}
static void x_close(void *c) { ext_ctx_t *x = (ext_ctx_t *)c; if (x->open) { F_CLOSE(x->fil); x->open = 0; } }
static uint32_t x_erase(void *c, uint32_t a) {
    (void)c; if ((a & 0xFFFu) || a < 0xC3000u || a > 0xFF000u) return 0xA0u;
    uint8_t f[4] = { 0x09u, (uint8_t)(a >> 16), (uint8_t)(a >> 8), (uint8_t)a }; return ftfe_run(f, 4u);
}
static uint32_t x_prog(void *c, uint32_t a, const uint8_t *b) {
    (void)c; if ((a & 7u) || a < 0xC3000u || a > 0xFFFF8u) return 0xA0u;
    uint8_t f[12] = { 0x07u, (uint8_t)(a >> 16), (uint8_t)(a >> 8), (uint8_t)a, b[3], b[2], b[1], b[0], b[7], b[6], b[5], b[4] };
    return ftfe_run(f, 12u);                              /* FCCOB4…7 = höchstes Byte zuerst (Gerät 24.11.) */
}
static const volatile uint8_t *x_flash(void *c, uint32_t a) { (void)c; return (const volatile uint8_t *)(uintptr_t)a; }
/* Fortschritt: USB (falls verbunden) + Protokoll auf der SD-Karte /envyu_ext.log (24.11.: Hänger nur im Automatik-Lauf,
 * Ort unbekannt → nach Reset per USB lesen). Das Protokoll steht im Heap-Puffer und wird nach jedem Schritt neu geschrieben. */
typedef struct { char *buf; uint32_t n, t0; } xlog_t;
static void xlog_flush(xlog_t *L) {
    if (!L->buf) return;
    void *f = MALLOC(FIL_SIZE);
    if (!f) return;
    for (uint32_t k = 0; k < FIL_SIZE; k++) ((uint8_t *)f)[k] = 0;
    if (F_OPEN(f, "/envyu_ext.log", FA_WRITE_NEW) == 0) { uint32_t bw = 0; F_WRITE(f, L->buf, L->n, &bw); F_CLOSE(f); }
    FREE(f);
}
static void xlog(xlog_t *L, const char *a, uint32_t v) {
    if (!L->buf) return;
    out_t o; o.n = 0; o_dec(&o, MILLIS() - L->t0); o_str(&o, " "); o_str(&o, a); o_str(&o, " "); o_hex(&o, v);
    if (L->n + o.n + 2u > 1900u) return;
    for (uint32_t i = 0; i < o.n; i++) L->buf[L->n++] = o.s[i];
    L->buf[L->n++] = '\n';
    xlog_flush(L);
    if (USB_CONFIGURED()) { out_t u; u.n = 0; o_str(&u, "EXTP "); o_str(&u, a); o_str(&u, " "); o_hex(&u, v); send_line(&u); }
}
typedef struct { ext_ctx_t c; xlog_t *L; } ext_ctx2_t;
static void x_progress(void *c, uint32_t ph, uint32_t n) {
    static const char *const k_ph[10] = { "?", "file", "checked", "erased", "programmed", "done", "sector", "prog", "read1", "prog1" };
    xlog(((ext_ctx2_t *)c)->L, k_ph[ph < 10u ? ph : 0u], n);
}
/* EXT_AUTO 1: Lader läuft 1,5 s nach dem Start von selbst. 0 (Diagnose, 24.11.): nur auf USB-Befehl EXTLOAD. */
#ifndef EXT_AUTO
#define EXT_AUTO 1
#endif
void ext_poll(void) {
    if (ENV->state >= 2u && ENV->state != 10u) return;          /* 10 = per USB angefordert */
#if EXT_AUTO
    if (ENV->state == 0u) { ENV->ms = MILLIS(); ENV->state = 1u; return; }
    if (ENV->state == 1u && MILLIS() - ENV->ms < 20000u) return;  /* 24.11.: 8 s (bei 1,5 s Hänger); 14.12.: 20 s, fd8d2d48 hing 3× nach dem Löschen (Verdacht: Projektladen) */
#else
    if (ENV->state != 10u) return;
#endif
    ENV->state = 2u;
    uint32_t t = MILLIS();
    ext_ctx2_t *x2 = (ext_ctx2_t *)MALLOC(sizeof(ext_ctx2_t));
    ext_ctx_t *x = x2 ? &x2->c : 0;
    xlog_t L; L.buf = (char *)MALLOC(1904u); L.n = 0; L.t0 = t;
    if (x2) x2->L = &L;
    xlog(&L, "start", t);
    void *dir = MALLOC(DIR_SIZE), *fno = MALLOC(FNO_SIZE), *fil = MALLOC(FIL_SIZE);
    int r = EXT_ERR_NOFILE;
    if (x && dir && fno && fil) {
        x->dir = dir; x->fno = fno; x->fil = fil; x->open = 0;
        for (uint32_t k = 0; k < DIR_SIZE; k++) ((uint8_t *)dir)[k] = 0;
        const ext_io_t io = { x, x_open_next, x_read_at, x_close, x_erase, x_prog, x_flash, x_progress };
        int od = F_OPENDIR(dir, "/Firmware");
        xlog(&L, "opendir", (uint32_t)od);
        if (od == 0) { r = ext_load(&io, (const ext_expect_t *)&EXT_EXPECT); x_close(x); F_CLOSEDIR(dir); }
    }
    xlog(&L, "result", (uint32_t)r);
    if (fil) { FREE(fil); }
    if (fno) { FREE(fno); }
    if (dir) { FREE(dir); }
    if (x2) { FREE(x2); }
    if (L.buf) { FREE(L.buf); }
    ENV->res = (uint32_t)r; ENV->ms = MILLIS() - t; ENV->state = 3u;
#if EXT_AUTO
    /* 24.11.: Automatiklauf scheiterte einmal mit Flash-Fehler (Controller beim Start belegt?), von Hand ging es sofort.
       Bei Flash-Fehler nach 3 s erneut versuchen, höchstens 3 Läufe (jeder Lauf löscht zuerst → gefahrlos). */
    if (r == EXT_ERR_FLASH && ENV->main_bad < 2u) { ENV->main_bad++; ENV->state = 1u; ENV->ms = MILLIS() - 5000u; }
#endif
    if (USB_CONFIGURED()) {
        out_t o; o.n = 0; o_str(&o, "OK EXTLOAD ");
        if (r < 0) { o_str(&o, "-"); o_dec(&o, (uint32_t)-r); } else o_dec(&o, (uint32_t)r);
        o_str(&o, " "); o_dec(&o, ENV->ms); send_line(&o);
    }
    if (r == EXT_OK_WRITTEN) {                            /* Neustart: sn_guard prüft erneut, alles startet normal */
        uint32_t w = MILLIS(); while (MILLIS() - w < 300u) { }   /* Antwort noch hinausgehen lassen */
        ARM_ASM("dsb");
        *(volatile uint32_t *)0xE000ED0Cu = 0x05FA0004u;  /* SCB AIRCR: SYSRESETREQ */
        for (;;) { }
    }
}

static void handle_line(char *l) {
    char *arg[4]; int na = 0;
    arg[0] = arg[1] = arg[2] = arg[3] = 0;
    for (char *s = l; *s && na < 4; ) {                 /* in Woerter zerlegen; 025: "..." fuer Pfade mit Leerzeichen */
        while (*s == ' ') *s++ = 0;
        if (!*s) break;
        if (*s == '"') {
            *s++ = 0;
            arg[na++] = s;
            while (*s && *s != '"') s++;
            if (*s) *s++ = 0;
            continue;
        }
        arg[na++] = s;
        while (*s && *s != ' ') s++;
    }
    if (na == 0) return;
    if (UP->state != S_IDLE) { reply("ERR", "BUSY"); return; }

    /* 052: Befehle, die Funktions-Code (ext) brauchen, im Original-Modus sperren */
    if (!sn_mod_ok() && (seq(arg[0], "MT") || seq(arg[0], "MTROUTE") || seq(arg[0], "CFG") || seq(arg[0], "REC"))) { reply("ERR", "NOEXT"); return; }
    if (seq(arg[0], "PING")) { reply("OK", "USBUP 3"); return; }   /* 052: 3 = mit ext-Lader und DS */

    if (seq(arg[0], "PUT") && na == 4) {
        uint32_t size, crc;
        if (!valid_path(arg[1]) || !parse_u32(arg[2], 10u, &size) || !parse_u32(arg[3], 16u, &crc)) { reply("ERR", "ARGS"); return; }
        if (seq(arg[1], ORIGINAL) || ends(arg[1], "/_fwinfo")) { reply("ERR", "PROTECTED"); return; }
        if (open_file(arg[1], FA_WRITE_NEW) != 0) { reply("ERR", "OPEN"); return; }
        copy_path(arg[1]);
        UP->size = size; UP->done = 0; UP->crc_expect = crc; UP->crc = 0xFFFFFFFFu; UP->buflen = 0;
        UP->last_ms = MILLIS(); UP->state = S_RECV;
        reply("OK", "READY");
        if (size == 0u) { UP->done = 0; }                 /* leere Datei: sofort pruefen (in poll) */
        return;
    }
    if (seq(arg[0], "CRC") && na == 2) {
        if (!valid_path(arg[1])) { reply("ERR", "ARGS"); return; }
        if (open_file(arg[1], FA_READ) != 0) { reply("ERR", "OPEN"); return; }
        copy_path(arg[1]);
        UP->done = 0; UP->crc = 0xFFFFFFFFu; UP->state = S_CRC;
        return;
    }
    if (seq(arg[0], "DEL") && na == 2) {
        if (!valid_path(arg[1])) { reply("ERR", "ARGS"); return; }
        if (seq(arg[1], ORIGINAL) || ends(arg[1], "/_fwinfo")) { reply("ERR", "PROTECTED"); return; }
        reply(F_UNLINK(arg[1]) == 0 ? "OK" : "ERR", 0);
        return;
    }
    if (seq(arg[0], "GET") && na == 2) {                 /* 017: Datei herunterladen */
        if (!valid_path(arg[1])) { reply("ERR", "ARGS"); return; }
        if (open_file(arg[1], FA_READ) != 0) { reply("ERR", "OPEN"); return; }
        copy_path(arg[1]);
        UP->done = 0; UP->crc = 0xFFFFFFFFu; UP->buflen = 0; UP->bufpos = 0; UP->count = 0;
        UP->last_ms = MILLIS(); UP->state = S_GET;
        reply("OK", "GET");
        return;
    }
    if (seq(arg[0], "LS") && na == 2) {
        if (!valid_path(arg[1]) && !seq(arg[1], "/")) { reply("ERR", "ARGS"); return; }
        UP->dir = MALLOC(DIR_SIZE); UP->fno = MALLOC(FNO_SIZE);
        if (!UP->dir || !UP->fno) { release(); reply("ERR", "MEM"); return; }
        for (uint32_t i = 0; i < DIR_SIZE; i++) ((uint8_t *)UP->dir)[i] = 0;
        if (F_OPENDIR(UP->dir, arg[1]) != 0) { FREE(UP->dir); UP->dir = 0; release(); reply("ERR", "OPEN"); return; }
        UP->count = 0; UP->state = S_LS;
        return;
    }
    if (seq(arg[0], "FLASH") && na == 2) {
        const char *n = arg[1];
        int bad = !starts(n, "PolyendPlay") || !ends(n, ".ppf") || slen(n) > 60u;
        for (const char *s = n; *s; s++) if (*s == '/' || (uint8_t)*s < 0x20u) bad = 1;
        if (bad) { reply("ERR", "NAME"); return; }
        { out_t o; o.n = 0; o_str(&o, "/Firmware/"); o_str(&o, n); o.s[o.n] = 0; copy_path(o.s); }
        if (open_file(UP->path, FA_READ) != 0) { reply("ERR", "MISSING"); return; }
        release();
        { uint32_t i = 0; while (n[i]) { UP->line[i] = n[i]; i++; } UP->line[i] = 0; }   /* Name aufheben */
        UP->last_ms = MILLIS(); UP->state = S_FLASH;
        reply("OK", "FLASHING");
        return;
    }
    if (seq(arg[0], "PEEK") && na == 2) {                /* PEEK <hex>: 4 Woerter aus RAM oder (045) Programm-Flash lesen */
        uint32_t a;
        /* 045: auch Programm-Flash 0x00000–0xFFFFF (MK66FX1M0: 1 MB, nur lesen; Ziel: Bootloader/Grenze 0xC0000 untersuchen).
         * Andere Bereiche nicht: ungueltige Adressen loesen einen Busfehler aus. */
        int ok = parse_u32(arg[1], 16u, &a) && !(a & 3u) && ((a >= 0x1FFF0000u && a <= 0x2002FFF0u) || a <= 0x000FFFF0u);
        if (!ok) { reply("ERR", "ARGS"); return; }
#ifndef HOST_TEST
        out_t o; o.n = 0; o_str(&o, "OK");
        for (int k = 0; k < 4; k++) { o_str(&o, " "); o_hex(&o, *(volatile uint32_t *)(a + 4u * (uint32_t)k)); }
        send_line(&o);
#else
        reply("OK", "PEEK");
#endif
        return;
    }
    /* 015: Multitrack-Konfiguration (mt_cfg_t bei 0x1FFFD480, siehe multitrack.c). Wirkt ab dem naechsten Audioblock.
     *   MT <preset 0|1|255> <flags 0|1>          preset 0 = A, 1 = B, 255 = eigene Tabelle; flags Bit 0 = Spur-Lautstaerke
     *   MTROUTE <10|11> <je Kanal 2 Hexziffern>  eigene Tabelle, z. B. MTROUTE 10 0001020304050607080A */
    if (seq(arg[0], "MT") && na == 3) {
        uint32_t p, f;
        if (!parse_u32(arg[1], 10u, &p) || !parse_u32(arg[2], 10u, &f) || (p > 1u && p != 255u) || f > 1u) { reply("ERR", "ARGS"); return; }
#ifndef NO_UM
        if (p <= 1u && um_set(1u, (int32_t)p) && um_set(2u, (int32_t)f)) { reply("OK", "MT"); return; }   /* 017: ueber das Menue */
#endif
#ifndef HOST_TEST
        if (*(volatile uint32_t *)0x1FFFD480u != 0x4D544346u) { reply("ERR", "NOMT"); return; }
        *(volatile uint8_t *)0x1FFFD484u = (uint8_t)p;
        *(volatile uint8_t *)0x1FFFD485u = (uint8_t)f;
#endif
        reply("OK", "MT");
        return;
    }
    if (seq(arg[0], "MTROUTE") && na == 3) {
        uint32_t n;
        if (!parse_u32(arg[1], 10u, &n) || (n != 10u && n != 11u) || slen(arg[2]) != 2u * n) { reply("ERR", "ARGS"); return; }
        uint8_t r[11];
        for (uint32_t c = 0; c < n; c++) {
            char h[3]; h[0] = arg[2][2u * c]; h[1] = arg[2][2u * c + 1u]; h[2] = 0;
            uint32_t v;
            if (!parse_u32(h, 16u, &v)) { reply("ERR", "ARGS"); return; }
            r[c] = (uint8_t)v;
        }
#ifndef HOST_TEST
        if (*(volatile uint32_t *)0x1FFFD480u != 0x4D544346u) { reply("ERR", "NOMT"); return; }
        volatile uint8_t *d = (volatile uint8_t *)(n == 10u ? 0x1FFFD488u : 0x1FFFD492u);
        for (uint32_t c = 0; c < n; c++) d[c] = r[c];
#else
        (void)r;
#endif
        reply("OK", "MTROUTE");
        return;
    }
#ifndef NO_UM
    if (seq(arg[0], "CFG") && (na == 1 || na == 3)) {
        static const char *const K[4] = { "usb", "mt", "fader", "creative" };
        if (na == 3) {
            uint32_t v; int k = -1;
            for (int i = 0; i < 4; i++) if (seq(arg[1], K[i])) k = i;
            if (k < 0 || !parse_u32(arg[2], 10u, &v) || !um_set((uint32_t)k, (int32_t)v)) { reply("ERR", "ARGS"); return; }
            reply("OK", "CFG");
            return;
        }
        out_t o; o.n = 0; o_str(&o, "OK");
        for (uint32_t i = 0; i < 4u; i++) { int v = um_get(i); o_str(&o, " "); if (v < 0) o_str(&o, "-"); else o_dec(&o, (uint32_t)v); }
        send_line(&o);
        return;
    }
#endif
    if (seq(arg[0], "REC") && na <= 2) {                  /* 024: REC [1|0] – Aufnahme USB-Eingang; Antwort OK st ds drops num err */
        if (!rec_request || !rec_status) { reply("ERR", "UNKNOWN"); return; }
        if (na == 2) {
            uint32_t v;
            if (!parse_u32(arg[1], 10u, &v) || v > 1u) { reply("ERR", "ARGS"); return; }
            if (!rec_request((int)v)) { reply("ERR", "STATE"); return; }
        }
        uint32_t st, ds, dr, num; int32_t err;
        rec_status(&st, &ds, &dr, &num, &err);
        out_t o; o.n = 0; o_str(&o, "OK");
        o_str(&o, " "); o_dec(&o, st); o_str(&o, " "); o_dec(&o, ds); o_str(&o, " "); o_dec(&o, dr);
        o_str(&o, " "); o_dec(&o, num); o_str(&o, " "); if (err < 0) { o_str(&o, "-"); o_dec(&o, (uint32_t)-err); } else o_dec(&o, (uint32_t)err);
        send_line(&o);
        return;
    }
    if (seq(arg[0], "MKDIR") && na == 2) {              /* 052: Ordner anlegen (z. B. /Sample Packs/envyu DS); vorhanden = ok */
        if (!valid_path(arg[1])) { reply("ERR", "ARGS"); return; }
        int r = F_MKDIR(arg[1]);
        if (r == 0 || r == 8) reply("OK", "MKDIR"); else reply("ERR", "MKDIR");   /* 8 = FR_EXIST */
        return;
    }
    if (seq(arg[0], "EXTLOAD")) {                        /* 052: Lader anstoßen (nur im Original-Modus, läuft aus der Schleife) */
        if (sn_mod_ok()) { reply("ERR", "NORMAL"); return; }
        ENV->state = 10u; reply("OK", "EXTLOAD STARTED"); return;
    }
    if (seq(arg[0], "EXT")) {                            /* 052: Zustand des ext-Laders: Zustand Ergebnis ms Länge CRC */
        /* OK EXT <normal 1/Original 0> <Lader-Zustand> <Ergebnis> <ms> <Länge> <CRC Rest> */
        out_t o; o.n = 0; o_str(&o, "OK EXT "); o_dec(&o, (uint32_t)sn_mod_ok()); o_str(&o, " "); o_dec(&o, ENV->state); o_str(&o, " ");
        if ((int32_t)ENV->res < 0) { o_str(&o, "-"); o_dec(&o, (uint32_t)-(int32_t)ENV->res); } else o_dec(&o, ENV->res);
        o_str(&o, " "); o_dec(&o, ENV->ms); o_str(&o, " "); o_hex(&o, EXT_EXPECT.len); o_str(&o, " "); o_hex(&o, EXT_EXPECT.crc_rest);
        send_line(&o);
        return;
    }
    if (seq(arg[0], "PROG") && na == 4) {               /* 051: PROG <hex Adresse, 8-ausgerichtet> <hex Wort0> <hex Wort1> */
        uint32_t a, w0, w1;
        if (!parse_u32(arg[1], 16u, &a) || !parse_u32(arg[2], 16u, &w0) || !parse_u32(arg[3], 16u, &w1)) { reply("ERR", "ARGS"); return; }
        prog_cmd(a, w0, w1);
        return;
    }
    if (seq(arg[0], "ERASE") && na == 2) {              /* 051: ERASE <hex Sektoradresse>, nur 0xC3000…0xFF000 */
        uint32_t a;
        if (!parse_u32(arg[1], 16u, &a)) { reply("ERR", "ARGS"); return; }
        erase_cmd(a);
        return;
    }
    reply("ERR", "UNKNOWN");
}

/* ---------- Datenempfang ---------- */
static int flush_buf(void) {
    uint32_t bw = 0;
    if (UP->buflen == 0u) return 0;
    if (F_WRITE(UP->fil, UP->buf, UP->buflen, &bw) != 0 || bw != UP->buflen) return -1;
    UP->buflen = 0;
    return 0;
}
static void recv_complete(void) {
    if (flush_buf() != 0) { fail("WRITE"); return; }
    if (F_CLOSE(UP->fil) != 0) { FREE(UP->fil); UP->fil = 0; fail("CLOSE"); return; }
    if (F_OPEN(UP->fil, UP->path, FA_READ) != 0) { FREE(UP->fil); UP->fil = 0; fail("REOPEN"); return; }
    UP->crc = 0xFFFFFFFFu; UP->done = 0; UP->state = S_VERIFY;   /* zuruecklesen und pruefen */
}

static void feed(const uint8_t *d, uint32_t n) {
    while (n) {
        if (UP->state == S_RECV) {
            uint32_t k = UP->size - UP->done, room = BUF_SIZE - UP->buflen;
            if (k > n) k = n;
            if (k > room) k = room;
            for (uint32_t i = 0; i < k; i++) UP->buf[UP->buflen + i] = d[i];
            UP->buflen += k; UP->done += k; d += k; n -= k;
            if (UP->buflen == BUF_SIZE && flush_buf() != 0) { fail("WRITE"); return; }
            if (UP->done == UP->size) recv_complete();
            continue;
        }
        char c = (char)*d++; n--;
        if (c == '\r') continue;
        if (c == '\n') {
            UP->line[UP->linelen] = 0;
            if (UP->overflow) reply("ERR", "LINE"); else handle_line(UP->line);
            UP->linelen = 0; UP->overflow = 0;
            continue;
        }
        if (UP->linelen < MAXLINE - 1u) UP->line[UP->linelen++] = c; else UP->overflow = 1;
    }
}

/* ---------- GET: Puffer [u32 Laenge][Daten] paketweise senden, hoechstens GET_QUEUE Pakete in der Warteschlange
 * (der usb_malloc-Pool hat nur 30 Pakete fuer CDC, MIDI und Empfang). ---------- */
#define GET_QUEUE   8u
#define GET_CHUNK   (BUF_SIZE - 4u)
static void put_len(uint8_t *b, uint32_t v) { b[0] = (uint8_t)v; b[1] = (uint8_t)(v >> 8); b[2] = (uint8_t)(v >> 16); b[3] = (uint8_t)(v >> 24); }
static int get_drain(void) {                              /* 1 = Puffer leer */
    while (UP->bufpos < UP->buflen && USB_TXCOUNT(EP_TX) < GET_QUEUE) {
        pkt_t *p = USB_MALLOC();
        if (!p) break;
        uint32_t k = UP->buflen - UP->bufpos; if (k > 63u) k = 63u;   /* < 64: nie auf ein Nullpaket angewiesen */
        for (uint32_t i = 0; i < k; i++) p->buf[i] = UP->buf[UP->bufpos + i];
        p->len = (uint16_t)k; p->index = 0;
        USB_TX(EP_TX, p);
        UP->bufpos += k; UP->last_ms = MILLIS();
    }
    return UP->bufpos >= UP->buflen;
}
static void get_work(void) {
    if (!get_drain()) {
        if (MILLIS() - UP->last_ms > TIMEOUT_MS) release();    /* Host liest nicht mehr ab: still abbrechen */
        return;
    }
    if (UP->count) {                                       /* Endblock ist draussen → Abschlusszeile */
        out_t o; o.n = 0; o_str(&o, "OK "); o_dec(&o, UP->done); o_str(&o, " "); o_hex(&o, ~UP->crc);
        release(); send_line(&o);
        return;
    }
    uint32_t br = 0;
    if (F_READ(UP->fil, UP->buf + 4, GET_CHUNK, &br) != 0 || br > GET_CHUNK) {
        put_len(UP->buf, 0xFFFFFFFFu); UP->buflen = 4; UP->bufpos = 0;
        while (!get_drain()) { if (MILLIS() - UP->last_ms > TIMEOUT_MS) break; }
        release(); reply("ERR", "READ");
        return;
    }
    UP->crc = crc_upd(UP->crc, UP->buf + 4, br); UP->done += br;
    put_len(UP->buf, br); UP->buflen = 4u + br; UP->bufpos = 0;
    if (br == 0u) UP->count = 1;                           /* Laenge 0 = Ende */
    get_drain();
}

/* ---------- Hintergrundarbeit (Pruefen, CRC, LS, Flash, GET) ---------- */
static void work(void) {
    switch (UP->state) {
    case S_RECV:
        if (UP->done == UP->size) { recv_complete(); break; }
        if (MILLIS() - UP->last_ms > TIMEOUT_MS) fail("TIMEOUT");
        break;
    case S_VERIFY:
    case S_CRC:
        for (int k = 0; k < 4; k++) {                        /* bis 16 KB pro Durchlauf */
            uint32_t br = 0;
            if (F_READ(UP->fil, UP->buf, BUF_SIZE, &br) != 0) { fail("READ"); return; }
            UP->crc = crc_upd(UP->crc, UP->buf, br); UP->done += br;
            if (br < BUF_SIZE) {
                uint32_t crc = ~UP->crc, st = UP->state;
                out_t o; o.n = 0;
                if (st == S_VERIFY) {
                    if (UP->done != UP->size) { fail("SIZE"); return; }
                    if (crc != UP->crc_expect) { fail("CRC"); return; }
                    release();
                    o_str(&o, "OK "); o_hex(&o, crc);
                } else {
                    release();
                    o_str(&o, "OK "); o_dec(&o, UP->done); o_str(&o, " "); o_hex(&o, crc);
                }
                send_line(&o);
                return;
            }
        }
        break;
    case S_LS:
        while (USB_TXCOUNT(EP_TX) < 3u) {
            uint8_t *f = (uint8_t *)UP->fno;
            if (F_READDIR(UP->dir, f) != 0 || f[0x1A] == 0) {
                out_t o; o.n = 0; o_str(&o, "OK "); o_dec(&o, UP->count);
                release(); send_line(&o);
                return;
            }
            out_t o; o.n = 0;
            if (f[0x0C] & 0x10u) o_str(&o, "D ");
            else {
                uint32_t sz = (uint32_t)f[0] | (uint32_t)f[1] << 8 | (uint32_t)f[2] << 16 | (uint32_t)f[3] << 24;
                o_str(&o, "F "); o_dec(&o, sz); o_str(&o, " ");
            }
            o_str(&o, (const char *)(f + 0x1A));
            send_line(&o); UP->count++;
        }
        break;
    case S_GET:
        get_work();
        break;
    case S_FLASH:
        if (MILLIS() - UP->last_ms > FLASH_DELAY_MS) {
            UP->state = S_IDLE;
            REBOOT(UP->line);                                 /* kehrt nicht zurueck */
        }
        break;
    default:
        break;
    }
}

void up_poll(void) {   /* 052: aus loop_boot (guard.c) */
    if (UP->magic != MAGIC) {
        UP->state = S_IDLE; UP->linelen = 0; UP->overflow = 0;
        UP->fil = 0; UP->dir = 0; UP->fno = 0; UP->buf = 0;
        UP->magic = MAGIC;
    }
    if (!USB_CONFIGURED()) {                                  /* Kabel ab: aufraeumen, nichts senden */
        if (UP->state != S_IDLE && UP->state != S_FLASH) fail(0);
        UP->linelen = 0; UP->overflow = 0;
        return;
    }
    /* Nur annehmen, wenn wir nicht gerade pruefen/listen (sonst staut der Host per NAK). */
    for (int k = 0; k < 64 && (UP->state == S_IDLE || UP->state == S_RECV); k++) {
        pkt_t *p = USB_RX(EP_RX);
        if (!p) break;
        if (p->len > p->index && p->len <= 64u) feed(p->buf + p->index, (uint32_t)(p->len - p->index));
        USB_FREE(p);
        if (UP->state == S_RECV) UP->last_ms = MILLIS();
    }
    work();
}


#ifdef HOST_TEST
int host_up_state(void) { return (int)UP->state; }
int host_up_busy_resources(void) { return (UP->fil != 0) + (UP->dir != 0) + (UP->fno != 0) + (UP->buf != 0); }
#endif
