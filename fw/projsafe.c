/* 20.12.: Projekt laden/speichern darf nichts verlieren, wenn der Heap knapp ist.
 * Die Firmware kopiert Samples und Pattern mit FS vt+0x2C (0x7BF4): zwei Dateien zugleich offen, je 0x250 Byte Heap. Reicht der Heap nicht,
 * wird still NICHT kopiert (Ergebnis ignoriert). Nach dem Laden fehlen die Dateien dann im Workspace (die Samples klingen, sie sind im
 * Speicher), und das naechste Speichern loescht sie im Projekt (FUN_0001D264 entfernt, was der Workspace nicht hat); die Pattern werden
 * vor dem Kopieren immer geloescht. Nachgestellt: emu_projsafe.py (Fall am Geraet 20.12., Projekt „Writer-flowers“).
 *  - pj_load_sync (bl 0x1D264 bei 0x1E116): danach pruefen, Fehlendes nachholen; was nicht gelingt, ist vor dem Loeschen geschuetzt (keep).
 *  - pj_save_sync (bl 0x1D264 bei 0x1DFD0): davor fehlende Workspace-Dateien aus dem Speicher schreiben, danach Samples und Pattern pruefen.
 *  - pj_exists (FS vt+4): waehrend des Abgleichs gelten geschuetzte Dateien als vorhanden.
 *  - pj_pat_read (bl 0x1CBD8 bei 0x1E3E0, "Delete Unused …"): nicht lesbares Pattern merken → nichts loeschen.
 * Dazu ext_ram (slview.c): grosse Oberflaechen-Daten liegen im SDRAM, damit der Heap frei bleibt. */
#include <stdint.h>
#include "projsafe.h"
#include "ds_play.h"

#define PS        0x1FFF6EC8u
#define R32(a)    (*(volatile uint32_t *)(uintptr_t)(a))
#define F_OPEN    ((int (*)(void *, const char *, uint8_t))0x0000FB39u)
#define F_READ    ((int (*)(void *, void *, uint32_t, uint32_t *))0x0000FEB5u)
#define F_WRITE   ((int (*)(void *, const void *, uint32_t, uint32_t *))0x00010089u)
#define F_CLOSE   ((int (*)(void *))0x000104F5u)
#define F_STAT    ((int (*)(const char *, void *))0x00010959u)
#define F_UNLINK  ((int (*)(const char *))0x0001099Du)
#define F_MKDIR   ((int (*)(const char *))0x00010A79u)
#define F_OPENDIR ((int (*)(void *, const char *))0x000107DDu)
#define F_READDIR ((int (*)(void *, void *))0x000108FDu)
#define F_CLOSEDIR ((int (*)(void *))0x00010891u)
#define SYNC      ((void (*)(uint32_t, const char *, const char *, uint32_t))0x0001D265u)
#define NONE      0xFFFFFFFFu
#define RAM_OK(p) ((p) >= 0x1FFF0000u && (p) < 0x20040000u)
ds_play_t *ds_fw_state(void);

/* ---------- Hilfen ---------- */
static ds_play_t *st(void) { ds_play_t *q = ds_fw_state(); return q && q->magic == DS_PLAY_MAGIC ? q : 0; }
static uint32_t add(char *d, uint32_t k, const char *s) { while (*s && k < 158u) d[k++] = *s++; d[k] = 0; return k; }
static void path3(char *d, const char *a, const char *b, const char *c) { uint32_t k = add(d, 0, a); k = add(d, k, b); if (c) { k = add(d, k, "/"); add(d, k, c); } }
/* Dateiname → Platz: kind 0 = "NNN …" (Sample), 1 = "N.pattern"; −1 = keine solche Datei */
static int num(const char *s, int kind) {
    uint32_t v = 0, i = 0;
    while (s[i] >= '0' && s[i] <= '9' && i < 3u) v = v * 10u + (uint32_t)(s[i++] - '0');
    if (kind == 0) return i == 3u && s[3] == ' ' && v < 255u ? (int)v : -1;
    if (!i || v >= 128u || s[i] != '.') return -1;
    const char *p = ".pattern"; s += i;
    while (*p && *s == *p) { p++; s++; }
    return *p || *s ? -1 : (int)v;
}
static int bit(const volatile uint32_t *b, int i) { return (int)(b[(uint32_t)i >> 5] >> ((uint32_t)i & 31u) & 1u); }
static void set(volatile uint32_t *b, int i) { b[(uint32_t)i >> 5] |= 1u << ((uint32_t)i & 31u); }

typedef struct { uint32_t dir[64]; uint32_t inf[(0x1Au + 258u) / 4u]; } rd_t;   /* DIR + FILINFO (fsize @0, Name @0x1A) */
static int rd_open(rd_t *r, const char *dir) { for (uint32_t i = 0; i < 64u; i++) ((volatile uint32_t *)r->dir)[i] = 0; return F_OPENDIR(r->dir, dir) == 0; }
static const char *rd_next(rd_t *r) {
    if (F_READDIR(r->dir, r->inf) != 0) return 0;
    const char *n = (const char *)r->inf + 0x1Au;
    return *n ? n : 0;
}
/* Groesse je Platz (mark = 0); mark = 1: Plaetze, deren Datei in dir gleich gross ist, auf MATCH setzen. 1 = Ordner gelesen */
#define MATCH     0xFFFFFFFEu
static int __attribute__((noinline)) scan(const char *dir, int kind, uint32_t *sz, int mark) {
    rd_t r; const char *n;
    if (!mark) for (uint32_t i = 0; i < 256u; i++) ((volatile uint32_t *)sz)[i] = NONE;
    if (!rd_open(&r, dir)) return 0;
    while ((n = rd_next(&r)) != 0) {
        int i = num(n, kind);
        if (i < 0) continue;
        if (!mark) sz[i] = r.inf[0]; else if (sz[i] == r.inf[0]) sz[i] = MATCH;
    }
    F_CLOSEDIR(r.dir);
    return 1;
}
static uint32_t f_size(const char *p) { uint32_t inf[(0x1Au + 258u) / 4u]; return F_STAT(p, inf) == 0 ? inf[0] : NONE; }
/* Datei kopieren OHNE Heap: beide FIL auf dem Stack, Daten ueber den Kopierpuffer der Firmware (FS +0x20, 0x2800 Byte, internes RAM) */
static int __attribute__((noinline)) copy_raw(const char *a, const char *b, uint8_t *buf) {
    uint32_t f1[0x250u / 4u], f2[0x250u / 4u], n, w; int ok = 0;
    for (uint32_t i = 0; i < 0x250u / 4u; i++) { ((volatile uint32_t *)f1)[i] = 0; ((volatile uint32_t *)f2)[i] = 0; }
    if (F_OPEN(f1, a, 1u) != 0) return 0;
    if (F_OPEN(f2, b, 2u | 8u) == 0) {
        do { n = 0; w = 0; ok = F_READ(f1, buf, 0x2800u, &n) == 0 && (!n || (F_WRITE(f2, buf, n, &w) == 0 && w == n)); } while (ok && n == 0x2800u);
        if (F_CLOSE(f2) != 0) ok = 0;
    }
    F_CLOSE(f1);
    return ok;
}
static int copy(const char *a, const char *b) {
    uint32_t fs = R32(PS + 0x1Cu), buf = RAM_OK(fs) ? R32(fs + 0x20u) : 0u;
    if (!RAM_OK(buf)) return 0;
    uint32_t n = f_size(a);
    return n != NONE && copy_raw(a, b, (uint8_t *)(uintptr_t)buf) && f_size(b) == n;
}
/* leeres std::function<void(float)> */
static uint32_t fn_mgr(void *d, void *s, int op) { (void)d; (void)s; (void)op; return 0; }
static void fn_inv(void *d, void *p) { (void)d; (void)p; }
static void fn_empty(uint32_t *cb) { cb[0] = 0; cb[1] = 0; cb[2] = (uint32_t)(uintptr_t)fn_mgr; cb[3] = (uint32_t)(uintptr_t)fn_inv; }
static volatile uint32_t *pool(int i) {                         /* Eintrag oder 0 (leer) */
    uint32_t l = R32(PS + 0x418u);
    if (!RAM_OK(l) || i < 0 || i >= 255) return 0;
    volatile uint32_t *e = ((volatile uint32_t *(*)(uint32_t, uint32_t))0x0001AE01u)(l, (uint32_t)i);
    return e[0] != e[1] ? e : 0;
}

/* Dateien, die nach dem Abgleich in to fehlen oder eine andere Groesse haben: Bits in bad; −1 = from nicht lesbar */
static int __attribute__((noinline)) diff(const char *from, const char *to, int kind, const volatile uint32_t *only, uint32_t *bad) {
    uint32_t a[256]; int n = 0;
    for (uint32_t i = 0; i < 8u; i++) ((volatile uint32_t *)bad)[i] = 0;
    if (!scan(from, kind, a, 0)) return F_STAT(from, 0) == 0 ? -1 : 0;   /* kein Ordner: nichts zu tun */
    if (!scan(to, kind, a, 1)) F_MKDIR(to);
    for (int i = 0; i < 255; i++) if (a[i] != NONE && a[i] != MATCH && (!only || bit(only, i))) { set(bad, i); n++; }
    return n;
}
/* Fehlendes nachkopieren; liefert die Zahl der Dateien, bei denen es nicht ging (Bits bleiben in bad) */
static int __attribute__((noinline)) fix(const char *from, const char *to, int kind, const volatile uint32_t *only, uint32_t *bad) {
    int left = diff(from, to, kind, only, bad);
    if (left <= 0) return left;
    ds_play_t *q = st(); rd_t r; const char *n; char p1[160], p2[160];
    if (!rd_open(&r, from)) return left;
    while ((n = rd_next(&r)) != 0) {
        int i = num(n, kind);
        if (i < 0 || !bit(bad, i)) continue;
        path3(p1, from, "", n); path3(p2, to, "", n);
        if (copy(p1, p2)) { bad[(uint32_t)i >> 5] &= ~(1u << ((uint32_t)i & 31u)); left--; if (q) q->pj_copy++; }
    }
    F_CLOSEDIR(r.dir);
    return left;
}
/* Samples, die beim Laden nicht in den Speicher kamen, noch einmal laden; was nicht geht: schuetzen */
static int __attribute__((noinline)) reload(const char *from, ds_play_t *q) {
    rd_t r; const char *n; char p[160]; int bad = 0; uint32_t cb[4];
    if (!rd_open(&r, from)) return F_STAT(from, 0) == 0;
    while ((n = rd_next(&r)) != 0) {
        int i = num(n, 0);
        if (i < 0 || pool(i)) continue;
        path3(p, from, "", n); fn_empty(cb);
        int e = ((int (*)(uint32_t, int, const char *, const char *, uint32_t *))0x0001B445u)(R32(PS + 0x418u), i, p, n + 4, cb);
        if (e || !pool(i)) { bad++; if (q) set(q->pj_keep, i); } else if (q) q->pj_mem++;
    }
    F_CLOSEDIR(r.dir);
    return bad;
}
__attribute__((used, section(".text.entry_slsave")))
void pj_load_sync(uint32_t ps, const char *from, const char *to, uint32_t cmp) {
    SYNC(ps, from, to, cmp);
    ds_play_t *q = st(); char a[160], b[160]; uint32_t bad[8];
    path3(a, from, "/samples", 0); path3(b, to, "/samples", 0);
    int n = fix(a, b, 0, 0, bad);
    if (n > 0 && q) for (uint32_t i = 0; i < 8u; i++) q->pj_keep[i] |= bad[i];
    n |= reload(a, q);
    path3(a, from, "/patterns", 0); path3(b, to, "/patterns", 0);
    n |= fix(a, b, 1, (const volatile uint32_t *)(uintptr_t)(ps + 0x428u), bad);
    if (n && q) q->pj_msg = 1;
}

/* belegter Platz ohne Workspace-Datei: aus dem Speicher schreiben (Firmware-Schreiber: auch Stereo und andere Raten) */
static void __attribute__((noinline)) ws_repair(const char *ws, ds_play_t *q) {
    uint32_t sz[256], cb[4]; char p[160];
    int dir = scan(ws, 0, sz, 0);
    if (!dir) F_MKDIR(ws);
    for (int i = 0; i < 255; i++) {
        volatile uint32_t *e = sz[i] == NONE ? pool(i) : 0;
        if (!e) continue;
        char nr[5], nm[40]; uint32_t k = 0;
        nr[0] = (char)('0' + i / 100); nr[1] = (char)('0' + i / 10 % 10); nr[2] = (char)('0' + i % 10); nr[3] = ' '; nr[4] = 0;
        for (; k < 33u && ((volatile const char *)&e[5])[k]; k++) nm[k] = ((volatile const char *)&e[5])[k];
        nm[k] = 0;
        path3(p, ws, "", nr); k = 0; while (p[k]) k++;
        k = add(p, k, nm); add(p, k, ".wav"); fn_empty(cb);
        int bad = ((int (*)(uint32_t, int, const char *, uint32_t *))0x0001B98Du)(R32(PS + 0x418u), i, p, cb);
        if (bad) { F_UNLINK(p); if (q) set(q->pj_keep, i); } else if (q) q->pj_mem++;
    }
}
__attribute__((used, section(".text.entry_slsave")))
void pj_save_sync(uint32_t ps, const char *from, const char *to, uint32_t cmp) {
    ds_play_t *q = st(); char a[160], b[160]; uint32_t bad[8]; int n = 0;
    path3(a, from, "/samples", 0);
    ws_repair(a, q);
    if (q) q->pj_sync = 1;
    SYNC(ps, from, to, cmp);
    if (q) q->pj_sync = 0;
    path3(b, to, "/samples", 0);
    n |= fix(a, b, 0, 0, bad);
    path3(a, from, "/patterns", 0); path3(b, to, "/patterns", 0);
    n |= fix(a, b, 1, (const volatile uint32_t *)(uintptr_t)(ps + 0x428u), bad);
    if (q) { for (uint32_t i = 0; i < 8u; i++) if (q->pj_keep[i]) n |= 1; if (n) q->pj_msg = 2; }
}
/* FS vt+4 (0x77B0): gibt es die Datei? */
uint32_t pj_exists(uint32_t fs, const char *p) {
    uint32_t r = ((uint32_t (*)(uint32_t, const char *))0x000077B1u)(fs, p) & 0xFFu;
    ds_play_t *q = r ? 0 : st();
    if (!q || q->pj_sync != 1u) return r;
    const char *w = "workspace/samples/"; while (*w && *p == *w) { w++; p++; }
    int i = *w ? -1 : num(p, 0);
    return i >= 0 && bit(q->pj_keep, i) ? 1u : 0u;
}
/* Pattern fuer die Suche nach benutzten Samples lesen: zweimal versuchen; Datei da, aber nicht lesbar → merken */
uint32_t pj_pat_read(uint32_t ps, uint32_t pat, const char *path) {
    uint32_t (*rd)(uint32_t, uint32_t, const char *) = (uint32_t (*)(uint32_t, uint32_t, const char *))0x0001CBD9u;
    uint32_t r = rd(ps, pat, path);
    if (!r) r = rd(ps, pat, path);
    if (!r && F_STAT(path, 0) == 0) { ds_play_t *q = st(); if (q) q->pj_pat = 1; }
    return r;
}
void pj_reset(ds_play_t *q) { for (uint32_t i = 0; i < 8u; i++) q->pj_keep[i] = 0; q->pj_msg = 0; }
