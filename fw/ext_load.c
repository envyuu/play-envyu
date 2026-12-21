/* 052 – ext-Code prüfen und aus der eigenen .ppf nachladen. Siehe ext_load.h. Keine Bibliotheksaufrufe, keine globalen Variablen. */
#include "ext_load.h"

static void prog_note(const ext_io_t *io, uint32_t ph, uint32_t n) { if (io->progress) io->progress(io->ctx, ph, n); }

uint32_t ext_crc32(uint32_t crc, const uint8_t *p, uint32_t n) {
    while (n--) {
        crc ^= *p++;
        for (uint32_t k = 0; k < 8u; k++) crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
    return crc;
}

static uint32_t rd32(const volatile uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }

static int expect_sane(const ext_expect_t *e) {
    return e->magic == EXT_MAGIC && e->len >= 32u && !(e->len & 31u) && e->len <= EXT_LIMIT - EXT_BASE;
}

static int flash_ok_at(const volatile uint8_t *f, const ext_expect_t *e) {
    if (!expect_sane(e)) return 0;
    if (rd32(f) != EXT_MAGIC || rd32(f + 4) != e->len || rd32(f + 8) != e->crc_rest) return 0;
    uint32_t c = 0xFFFFFFFFu;
    for (uint32_t i = 16; i < e->len; i++) { uint8_t b = f[i]; c = ext_crc32(c, &b, 1u); }
    return ~c == e->crc_rest;
}
int ext_flash_ok(const ext_io_t *io, const ext_expect_t *e) { return flash_ok_at(io->flash(io->ctx, EXT_BASE), e); }
#ifndef HOST_TEST
int ext_flash_ok_mem(const ext_expect_t *e) { return flash_ok_at((const volatile uint8_t *)EXT_BASE, e); }
#endif

static int hexv(uint8_t c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; }
static void hex8(uint8_t *o, uint32_t v) { for (int i = 7; i >= 0; i--) { uint32_t d = v & 15u; o[i] = (uint8_t)(d < 10u ? '0' + d : 'A' + d - 10u); v >>= 4; } }

/* eine Datenzeile (67 Byte) → 32 Byte; 0 = ok */
static int decode_line(const uint8_t *l, uint8_t *out) {
    if (l[0] != ';' || l[65] != '\r' || l[66] != '\n') return -1;
    for (uint32_t i = 0; i < 32u; i++) {
        int h = hexv(l[1 + 2 * i]), lo = hexv(l[2 + 2 * i]);
        if (h < 0 || lo < 0) return -1;
        out[i] = (uint8_t)(h << 4 | lo);
    }
    return 0;
}

/* Kandidat prüfen (Kopfzeile + alle Zeilen + CRC + Image-Kopf). 0 = passt */
static int check_file(const ext_io_t *io, const ext_expect_t *e, uint32_t size, uint32_t *start) {
    const uint32_t lines = e->len / 32u, t = EXT_HDR_LINE + EXT_LINE * lines;
    if (size < t) return -1;
    uint32_t off = size - t;
    uint8_t want[EXT_HDR_LINE], got[EXT_HDR_LINE];
    { const char *k = ";ENVYEXT 1 "; for (uint32_t i = 0; i < 11u; i++) want[i] = (uint8_t)k[i]; }   /* ohne memset */
    hex8(want + 11, e->len); want[19] = ' '; hex8(want + 20, e->crc_full); want[28] = '\r'; want[29] = '\n';
    if (io->read_at(io->ctx, off, got, EXT_HDR_LINE)) return -1;
    for (uint32_t i = 0; i < EXT_HDR_LINE; i++) if (got[i] != want[i]) return -1;
    uint32_t c = 0xFFFFFFFFu, cr = 0xFFFFFFFFu;
    uint8_t blk[EXT_LINE * EXT_CHUNK_LINES], b[32];
    for (uint32_t k0 = 0; k0 < lines; k0 += EXT_CHUNK_LINES) {
        const uint32_t nl = lines - k0 < EXT_CHUNK_LINES ? lines - k0 : EXT_CHUNK_LINES;
        if (io->read_at(io->ctx, off + EXT_HDR_LINE + k0 * EXT_LINE, blk, nl * EXT_LINE)) return -1;
        for (uint32_t j = 0; j < nl; j++) {
            const uint32_t k = k0 + j;
            if (decode_line(blk + j * EXT_LINE, b)) return -1;
            c = ext_crc32(c, b, 32u);
            if (k == 0u) {
                if (rd32(b) != EXT_MAGIC || rd32(b + 4) != e->len || rd32(b + 8) != e->crc_rest) return -1;
                cr = ext_crc32(cr, b + 16, 16u);
            } else cr = ext_crc32(cr, b, 32u);
        }
    }
    if (~c != e->crc_full || ~cr != e->crc_rest) return -1;
    *start = off + EXT_HDR_LINE;
    return 0;
}

static int blank8(const uint8_t *b) { for (uint32_t i = 0; i < 8u; i++) if (b[i] != 0xFFu) return 0; return 1; }

static int write_image(const ext_io_t *io, const ext_expect_t *e, uint32_t start) {
    const uint32_t lines = e->len / 32u;
    for (uint32_t a = EXT_BASE; a < EXT_BASE + e->len; a += 0x1000u) {
        prog_note(io, EXT_P_SECTOR, a);
        if (io->erase(io->ctx, a) != 0x80u) return -1;
    }
    /* nach dem Löschen muss alles leer sein (sonst nie programmieren) */
    { const volatile uint8_t *f = io->flash(io->ctx, EXT_BASE); for (uint32_t i = 0; i < e->len; i++) if (f[i] != 0xFFu) return -1; }
    prog_note(io, EXT_P_ERASED, e->len / 0x1000u + ((e->len & 0xFFFu) != 0u));
    uint8_t blk[EXT_LINE * EXT_CHUNK_LINES], b[32], head[16];
    uint32_t np = 0;
    for (uint32_t k0 = 0; k0 < lines; k0 += EXT_CHUNK_LINES) {
        const uint32_t nl = lines - k0 < EXT_CHUNK_LINES ? lines - k0 : EXT_CHUNK_LINES;
        if (io->read_at(io->ctx, start + k0 * EXT_LINE, blk, nl * EXT_LINE)) return -1;
        if (k0 == 0u) prog_note(io, EXT_P_READ1, nl);
        for (uint32_t j = 0; j < nl; j++) {
            const uint32_t k = k0 + j;
            if (decode_line(blk + j * EXT_LINE, b)) return -1;
            for (uint32_t p = 0; p < 4u; p++) {
                const uint32_t a = EXT_BASE + k * 32u + p * 8u;
                if (k == 0u && p < 2u) { for (uint32_t i = 0; i < 8u; i++) head[p * 8u + i] = b[p * 8u + i]; continue; }   /* Kopf zuletzt */
                if (blank8(b + p * 8u)) continue;
                if (io->prog(io->ctx, a, b + p * 8u) != 0x80u) return -1;
                if (++np == 1u) prog_note(io, EXT_P_PROG1, a);
                if (!(np & 1023u)) prog_note(io, EXT_P_PROG_N, np);
            }
        }
    }
    prog_note(io, EXT_P_PROGRAMMED, np);
    if (io->prog(io->ctx, EXT_BASE + 8u, head + 8) != 0x80u) return -1;    /* Länge/CRC … */
    if (io->prog(io->ctx, EXT_BASE, head) != 0x80u) return -1;             /* … und die Magie ganz zuletzt */
    return 0;
}

int ext_load(const ext_io_t *io, const ext_expect_t *e) {
    if (!expect_sane(e)) return EXT_ERR_EXPECT;
    if (ext_flash_ok(io, e)) return EXT_OK_PRESENT;
    uint32_t size, start;
    while (io->open_next(io->ctx, &size)) {
        prog_note(io, EXT_P_FILE, size);
        int ok = check_file(io, e, size, &start) == 0;
        if (ok) {
            prog_note(io, EXT_P_CHECKED, start);
            int w = write_image(io, e, start);
            io->close(io->ctx);
            if (w == 0 && ext_flash_ok(io, e)) { prog_note(io, EXT_P_DONE, 0); return EXT_OK_WRITTEN; }
            return EXT_ERR_FLASH;
        }
        io->close(io->ctx);
    }
    return EXT_ERR_NOFILE;
}
