/* Host-Test für ext_load.c mit simuliertem Flash (FTFE-Verhalten wie am Gerät: programmieren nur auf leere Phrasen).
 *   cc -O1 -g -fsanitize=address,undefined -o ext_load_test ext_load_test.c ext_load.c && ./ext_load_test */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ext_load.h"

static int fails = 0, checks = 0;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("  FEHLER: " __VA_ARGS__); printf("\n"); } else { printf("  ok    " __VA_ARGS__); printf("\n"); } } while (0)

#define FSZ (EXT_LIMIT - EXT_BASE)
static uint8_t flash[FSZ];
static int n_erase, n_prog, double_prog, cut_after = -1;   /* cut_after: nach so vielen PROG "Strom weg" (Fehler) */
static int erase_fail;

typedef struct { const uint8_t *d; uint32_t n; } file_t;
static file_t files[4]; static int nfiles, cur;

static int t_open(void *c, uint32_t *size) { (void)c; if (cur >= nfiles) return 0; *size = files[cur].n; cur++; return 1; }
static int t_read(void *c, uint32_t off, uint8_t *b, uint32_t n) { (void)c; file_t *f = &files[cur - 1]; if (off + n > f->n) return -1; memcpy(b, f->d + off, n); return 0; }
static void t_close(void *c) { (void)c; }
static uint32_t t_erase(void *c, uint32_t a) {
    (void)c; if (erase_fail) return 0xA0;
    if ((a & 0xFFF) || a < EXT_BASE || a >= EXT_LIMIT) { printf("  !! ERASE ausserhalb %x\n", a); return 0xA0; }
    memset(flash + (a - EXT_BASE), 0xFF, 0x1000); n_erase++; return 0x80;
}
static uint32_t t_prog(void *c, uint32_t a, const uint8_t *b) {
    (void)c;
    if ((a & 7) || a < EXT_BASE || a + 8 > EXT_LIMIT) { printf("  !! PROG ausserhalb %x\n", a); return 0xA0; }
    if (cut_after >= 0 && n_prog >= cut_after) return 0xA0;
    uint8_t *f = flash + (a - EXT_BASE);
    for (int i = 0; i < 8; i++) if (f[i] != 0xFF) double_prog++;
    for (int i = 0; i < 8; i++) f[i] &= b[i];
    n_prog++; return 0x80;
}
static const volatile uint8_t *t_flash(void *c, uint32_t a) { (void)c; return flash + (a - EXT_BASE); }
static int n_reads; static int t_read_count(void *c, uint32_t off, uint8_t *b, uint32_t n) { n_reads++; return t_read(c, off, b, n); }
static const ext_io_t IO = { 0, t_open, t_read_count, t_close, t_erase, t_prog, t_flash, 0 };

/* Image + Anhang bauen */
static uint8_t img[40960];
static ext_expect_t make_img(uint32_t len, uint32_t seed) {
    srand(seed);
    for (uint32_t i = 16; i < len; i++) img[i] = (i % 97 == 0) ? 0xFF : (uint8_t)rand();
    for (uint32_t i = len - 64; i < len; i++) img[i] = 0xFF;   /* Polster wie vom Build (0xFF, Vielfaches von 32) */
    uint32_t cr = ~ext_crc32(0xFFFFFFFFu, img + 16, len - 16);
    uint32_t h[4] = { EXT_MAGIC, len, cr, 0xFFFFFFFFu }; memcpy(img, h, 16);
    ext_expect_t e = { EXT_MAGIC, len, cr, ~ext_crc32(0xFFFFFFFFu, img, len) };
    return e;
}
static uint8_t *make_ppf(const ext_expect_t *e, uint32_t *n) {
    const char *body = ":1000000000000320D10100000000000000000000FF\r\n:00000001FF\r\n:02000004600298\r\n:00000001FF\r\n";
    size_t bl = strlen(body), cap = bl + EXT_HDR_LINE + EXT_LINE * (e->len / 32) + 16;
    uint8_t *p = malloc(cap); memcpy(p, body, bl); size_t o = bl;
    o += (size_t)sprintf((char *)p + o, ";ENVYEXT 1 %08X %08X\r\n", e->len, e->crc_full);
    for (uint32_t k = 0; k < e->len / 32; k++) {
        p[o++] = ';'; for (int i = 0; i < 32; i++) o += (size_t)sprintf((char *)p + o, "%02X", img[k * 32 + i]);
        p[o++] = '\r'; p[o++] = '\n';
    }
    *n = (uint32_t)o; return p;
}
static void reset(void) { n_erase = n_prog = double_prog = 0; cur = 0; cut_after = -1; erase_fail = 0; }

int main(void) {
    uint32_t n1, n2;
    memset(flash, 0xFF, sizeof flash);
    ext_expect_t e = make_img(32768, 1);
    uint8_t *ppf = make_ppf(&e, &n1);
    printf("A) leerer Flash → schreiben\n");
    reset(); files[0] = (file_t){ ppf, n1 }; nfiles = 1;
    CHECK(ext_load(&IO, &e) == EXT_OK_WRITTEN, "geschrieben");
    CHECK(ext_flash_ok(&IO, &e) && !memcmp(flash, img, e.len), "Flash = Image");
    CHECK(double_prog == 0 && n_erase == 8, "nie doppelt programmiert, 8 Sektoren gelöscht (%d)", n_erase);
    CHECK(flash[e.len] == 0xFF && flash[FSZ - 1] == 0xFF, "dahinter unberührt");
    CHECK(n_reads < 200, "Datei in Blöcken gelesen (%d Lesezugriffe für 2 × 1024 Zeilen)", n_reads);
    printf("B) zweiter Start → nichts tun\n");
    reset(); nfiles = 1;
    CHECK(ext_load(&IO, &e) == EXT_OK_PRESENT && n_erase == 0 && n_prog == 0 && cur == 0, "vorhanden, keine Datei geöffnet, nichts gelöscht");
    printf("C) neuer Stand (Update) → überschreiben\n");
    ext_expect_t e2 = make_img(20480, 2); uint8_t *ppf2 = make_ppf(&e2, &n2);
    reset(); files[0] = (file_t){ ppf, n1 }; files[1] = (file_t){ ppf2, n2 }; nfiles = 2;
    CHECK(ext_load(&IO, &e2) == EXT_OK_WRITTEN && ext_flash_ok(&IO, &e2) && double_prog == 0, "alte .ppf übersprungen, neue geschrieben");
    CHECK(!ext_flash_ok(&IO, &e), "alter Stand gilt nicht mehr");
    printf("D) beschädigter Anhang → nichts löschen\n");
    uint8_t *bad = malloc(n2); memcpy(bad, ppf2, n2); bad[n2 - 200] = (bad[n2 - 200] == 'A') ? 'B' : 'A';
    ext_expect_t e3 = make_img(20480, 3); uint32_t n3; uint8_t *ppf3 = make_ppf(&e3, &n3);
    memcpy(bad, ppf3, n3 < n2 ? n3 : n2); bad = malloc(n3); memcpy(bad, ppf3, n3); bad[n3 - 300] ^= 1;
    reset(); files[0] = (file_t){ bad, n3 }; nfiles = 1;
    CHECK(ext_load(&IO, &e3) == EXT_ERR_NOFILE && n_erase == 0 && ext_flash_ok(&IO, &e2), "Fehler erkannt, Flash unverändert (alter Stand bleibt)");
    printf("E) Stromausfall mitten im Schreiben → beim nächsten Start neu\n");
    for (int cut = 0; cut <= 2500; cut += 173) {   /* e3: 20 KB ≈ 2550 Phrasen (ohne leere) */
        reset(); files[0] = (file_t){ ppf2, n2 }; nfiles = 1; ext_load(&IO, &e2);   /* vorher: alter Stand im Flash */
        reset(); files[0] = (file_t){ ppf3, n3 }; nfiles = 1; cut_after = cut;
        int r = ext_load(&IO, &e3);
        int bad_ok = ext_flash_ok(&IO, &e3);
        reset(); files[0] = (file_t){ ppf3, n3 }; nfiles = 1;
        int r2 = ext_load(&IO, &e3);
        if (!(r == EXT_ERR_FLASH && !bad_ok && r2 == EXT_OK_WRITTEN)) printf("    r=%d bad_ok=%d r2=%d dp=%d\n", r, bad_ok, r2, double_prog);
        CHECK(r == EXT_ERR_FLASH && !bad_ok && r2 == EXT_OK_WRITTEN && ext_flash_ok(&IO, &e3) && double_prog == 0,
              "Abbruch nach %d Phrasen: ungültig, danach sauber geschrieben", cut);
    }
    printf("F) Kopf zuletzt: Abbruch genau vor der Magie\n");
    {
        reset(); files[0] = (file_t){ ppf, n1 }; nfiles = 1;
        ext_load(&IO, &e);                                   /* zählt Phrasen */
        int total = n_prog;
        reset(); files[0] = (file_t){ ppf3, n3 }; nfiles = 1; ext_load(&IO, &e3); int total3 = n_prog;
        reset(); files[0] = (file_t){ ppf, n1 }; nfiles = 1; cut_after = total - 1;
        ext_load(&IO, &e);
        CHECK(flash[0] == 0xFF && !ext_flash_ok(&IO, &e), "ohne letzte Phrase: Magie leer → ungültig (%d/%d Phrasen)", total - 1, total);
        (void)total3;
    }
    printf("G) Löschfehler, keine Datei, falsche Erwartung\n");
    reset(); files[0] = (file_t){ ppf, n1 }; nfiles = 1; erase_fail = 1;
    CHECK(ext_load(&IO, &e) == EXT_ERR_FLASH, "Löschfehler → ERR_FLASH");
    reset(); nfiles = 0;
    CHECK(ext_load(&IO, &e) == EXT_ERR_NOFILE, "keine .ppf → ERR_NOFILE");
    ext_expect_t z = e; z.len = 33;
    CHECK(ext_load(&IO, &z) == EXT_ERR_EXPECT, "Länge kein Vielfaches von 32 → ERR_EXPECT");
    z = e; z.len = FSZ + 32; CHECK(ext_load(&IO, &z) == EXT_ERR_EXPECT, "zu groß → ERR_EXPECT");
    z = e; z.magic = 0; CHECK(ext_load(&IO, &z) == EXT_ERR_EXPECT, "keine Magie → ERR_EXPECT");
    printf("H) Datei zu kurz / Kopfzeile fremd\n");
    reset(); files[0] = (file_t){ ppf, 100 }; nfiles = 1;
    CHECK(ext_load(&IO, &e) == EXT_ERR_NOFILE || ext_flash_ok(&IO, &e), "kurze Datei → keine Übernahme");
    printf("%s: %d/%d\n", fails ? "NICHT BESTANDEN" : "ALLES OK", checks - fails, checks);
    return fails ? 1 : 0;
}
