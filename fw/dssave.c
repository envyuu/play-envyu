/* 052 – DS „Save as new“ (ext-Bereich). Auf der DS-Seite: Shift + Taste links oben → Kategorie-Liste (wave.c), Encoder-Druck →
 * save_req = 1 + Kategorie; hier (Hauptschleife, loop_ext) wird das Preset der Seite als neues WAV gerendert, in den Sample-Pool
 * geladen und dem gehaltenen Step bzw. der Spur zugewiesen. Import und Zuweisung wie usbrec.c (Live Recordings): FUN_0001DCF4 =
 * „Load Wav“, Editor vt+0x1C = Sample-Regler.
 * 13.12. (Nutzer): Grund-Pack „0_envyu DS“ bleibt sauber. Eigene Sounds als eigenes Pack, nach Typ sortiert, damit es sich wie jedes
 * Pack per „Load Pack“ in Projekte laden lässt: Sample Packs/envyu DS User/My <Kategorie>/<Name>.wav, Pool-Ordner „My <Kategorie>“
 * (Load Pack legt je Unterordner einen Pool-Ordner gleichen Namens an; Grund-Pack heißt „DS <Kategorie>“ → keine Kollision).
 * Name aus eigener Wortliste („Dusty Ember“; die Liste des Firmware-Generators enthält Schimpfwörter). Kein f_rename in der
 * Firmware → Name und Ordner stehen vor dem Schreiben fest; belegt → neu würfeln. */
/* 15.12. (Nutzer): DS-Sounds gehoeren zum Song.
 *  - Autosave: jede Aenderung auf der DS-Seite merkt sich zuerst den Ausgangs-Kopf (ds_ed_touch) und wird nach 1,5 s Ruhe in
 *    workspace/samples/NNN <Name>.wav geschrieben (nur die 102 Byte Kopf). Die Firmware vergleicht beim Projekt-Speichern nur Name
 *    und Groesse (FUN_000078C4) → ds_same_hook vergleicht bei DS-Sounds zusaetzlich den Kopf, sonst bliebe das Projekt alt.
 *  - Save new ohne gehaltenen Step: der Pool-Platz WIRD der neue Sound (Name, Ordner, Workspace-Datei), der alte kommt mit seinem
 *    Ausgangs-Kopf auf einen freien Platz. So wechseln alle Steps in allen Patterns, ohne dass eine Pattern-Datei angefasst wird.
 *    Mit gehaltenem Step: neuer Platz fuer die gehaltenen Steps, der alte Sound bekommt seinen Ausgangs-Kopf zurueck.
 *  - 16.12. (Nutzer): Nach einer Aenderung rendert rj_poll den Klang neu in dasselbe Sample (Waveform passt wieder, ebenso das Abspielen
 *    mit verschobenem Sample Start). 0,3 s nach der letzten Raste, hoechstens ~1 ms je Hauptschleife; weiterdrehen bricht ab. Die
 *    Sample-LAENGE bleibt dabei gleich (kuerzer → Stille, laenger → am Ende ausgeblendet): Start/End/Attack/Decay sind Prozent der
 *    Laenge und stecken in jedem Step, sie behalten so ihre Zeitpunkte. Volle Laenge bekommt der Sound in der Bibliotheks-Datei.
 *  - Update: eigene Sounds ("My …") ueberschreiben ihre Bibliotheks-Datei. Andere Projekte haben eigene Kopien. */
#include <stdint.h>
#include "ds_play.h"
#include "ds_edit.h"
#define DS_NCAT 5u

#define F_OPEN    ((int (*)(void *, const char *, uint8_t))0x0000FB39u)
#define F_READ    ((int (*)(void *, void *, uint32_t, uint32_t *))0x0000FEB5u)
#define F_STAT    ((int (*)(const char *, void *))0x00010959u)
#define F_UNLINK  ((int (*)(const char *))0x0001099Du)
#define F_WRITE   ((int (*)(void *, const void *, uint32_t, uint32_t *))0x00010089u)
#define F_CLOSE   ((int (*)(void *))0x000104F5u)
#define F_LSEEK   ((int (*)(void *, uint64_t))0x00010571u)      /* FSIZE_t 64 Bit: ofs in r2:r3 */
#define F_MKDIR   ((int (*)(const char *))0x00010A79u)
#define MALLOC(n) (((void *(*)(uint32_t))0x00056F5Du)(n))
#define FREE(p)   (((void (*)(void *))0x00056F6Du)(p))
#define MILLIS()  (*(volatile uint32_t *)0x20000D7Cu)
#define FA_WRITE  0x02u
#define FA_READ   0x01u
#define FA_CREATE_NEW 0x04u
#define FA_CREATE_ALWAYS 0x08u
#define FIL_SIZE  0x250u
#define PS        0x1FFF6EC8u                                   /* App + 0x2A20 (Projekt-Ablage) */
#define AENG      0x1FFF69E8u                                   /* App + 0x2540 (Audio-Engine) */
#define ENGINE    0x200025C4u                                   /* Sequencer/Engine, vtable 0xA99B4 */
#define TOAST(t)  do { if (*(const volatile uint32_t *)0x1FFF6CF8u == 0x1FFF42CCu) ((void (*)(uint32_t, const char *))0x0002A395u)(0x1FFF6CF8u, (t)); } while (0)
#define MAXFR     441000u                                       /* höchstens 10 s */

static const char PACK[] = "Sample Packs/envyu DS User";
static const char *const CAT[DS_NCAT] = { "Kick", "Snare", "HiHat", "Perc", "Free" };
const char *ds_cat_name(uint32_t c) { return CAT[c < DS_NCAT ? c : DS_NCAT - 1u]; }
/* Wortliste: kurz, klanglich, unverfänglich (je 64 → 4096 Namen) */
static const char *const ADJ[64] = {
    "Dusty", "Hollow", "Bright", "Dark", "Warm", "Cold", "Tight", "Loose", "Heavy", "Light", "Soft", "Hard", "Deep", "Thin", "Fat", "Dry",
    "Wet", "Rusty", "Shiny", "Muddy", "Crisp", "Smoky", "Fuzzy", "Glassy", "Wooden", "Metal", "Velvet", "Paper", "Stone", "Copper", "Silver", "Golden",
    "Little", "Giant", "Quick", "Lazy", "Wild", "Calm", "Noisy", "Quiet", "Broken", "Bent", "Round", "Sharp", "Blunt", "Twisted", "Lucky", "Sleepy",
    "Electric", "Cosmic", "Lunar", "Solar", "Urban", "Rural", "Ghost", "Neon", "Retro", "Sticky", "Hazy", "Frozen", "Burnt", "Salty", "Sour", "Sweet" };
static const char *const NOUN[64] = {
    "Ember", "Thump", "Boom", "Snap", "Click", "Crack", "Spark", "Pulse", "Drop", "Knock", "Tap", "Hit", "Clap", "Ring", "Bell", "Chime",
    "Stone", "Drum", "Box", "Can", "Pipe", "Plate", "Wave", "Storm", "Rain", "Thunder", "Engine", "Motor", "Machine", "Robot", "Comet", "Planet",
    "Moon", "Star", "Cloud", "River", "Forest", "Desert", "Ocean", "Island", "Tiger", "Fox", "Wolf", "Bear", "Crow", "Owl", "Moth", "Bee",
    "Heart", "Fist", "Step", "Jump", "Dance", "Groove", "Bounce", "Shuffle", "Breaker", "Cutter", "Hammer", "Anvil", "Coin", "Key", "Lamp", "Kettle" };
ds_play_t *ds_fw_state(void);
void wv_ds_refresh(int32_t si);                                  /* wave.c */
int wv_ds_current(const int16_t **data, uint32_t *frames);      /* wave.c: Sample der DS-Seite */
void wv_ds_body(uint32_t d);                                    /* wave.c: Klang neu gerendert */
void wv_redraw(void);
void pj_reset(ds_play_t *q);                                    /* projsafe.c */
uint32_t cm_micros(void);                                       /* cpu.c */

static void put32(uint8_t *h, uint32_t v) { h[0] = (uint8_t)v; h[1] = (uint8_t)(v >> 8); h[2] = (uint8_t)(v >> 16); h[3] = (uint8_t)(v >> 24); }
static void wav_hdr(uint8_t *h, uint32_t frames) {
    static const uint8_t k[44] = { 'R','I','F','F',0,0,0,0,'W','A','V','E','f','m','t',' ',16,0,0,0,1,0,1,0,0x44,0xAC,0,0,0x88,0x58,1,0,2,0,16,0,'d','a','t','a',0,0,0,0 };
    for (uint32_t i = 0; i < 44u; i++) h[i] = k[i];
    put32(h + 4, 36u + frames * 2u); put32(h + 40, frames * 2u);
}
static uint32_t scpy(char *d, uint32_t k, const char *s) { while (*s) d[k++] = *s++; d[k] = 0; return k; }

#define SDR_OK(p) ((p) >= 0x70000000u && (p) < 0x72000000u)
#define RAM_OK(p) ((p) >= 0x1FFF0000u && (p) < 0x20040000u)
static uint32_t pool_list(void) { uint32_t l = *(volatile uint32_t *)(PS + 0x418u); return RAM_OK(l) ? l : 0u; }
static volatile uint32_t *pool_ent(int32_t si) {                /* {begin, end, cap, Frames, Rate, Name[33]} oder 0 (leer) */
    uint32_t l = pool_list();
    if (!l || si < 0 || si >= 255) return 0;
    volatile uint32_t *e = ((volatile uint32_t *(*)(uint32_t, uint32_t))0x0001AE01u)(l, (uint32_t)si);
    return e[0] != e[1] && (RAM_OK(e[0]) || SDR_OK(e[0])) ? e : 0;
}
static int16_t *pool_data(int32_t si, uint32_t *fr) {
    volatile uint32_t *e = pool_ent(si);
    if (!e) return 0;
    uint32_t d = *(volatile uint32_t *)e[0];
    if (!SDR_OK(d) || (d & 1u) || e[3] < DS_HDR_LEN) return 0;
    if (fr) *fr = e[3];
    return (int16_t *)d;
}
static uint32_t pool_meta(void) {                               /* u32 Ordner je Sample [256], u32 Anzahl, Namen 17·n ab +0x404 */
    uint32_t l = pool_list(), m = l ? *(volatile uint32_t *)(l + 8u) : 0u;
    return (RAM_OK(m) || SDR_OK(m)) && !(m & 3u) ? m : 0u;
}
static volatile const char *pool_fold_name(int32_t si) {        /* 15.12.: Ordner-Index ist u32 (0x1DAA2 str [r3, idx, lsl #2]), nicht u8 */
    uint32_t m = pool_meta();
    if (!m || si < 0 || si >= 255) return 0;
    uint32_t fo = *(volatile uint32_t *)(m + 4u * (uint32_t)si), n = *(volatile uint32_t *)(m + 0x400u);
    return fo < n && n <= 20u ? (volatile const char *)(m + 0x404u + 17u * fo) : 0;
}
static int pool_free_slot(void) {
    uint32_t list = *(volatile uint32_t *)(PS + 0x418u);
    if (list < 0x1FFF0000u || list >= 0x20030000u) return -1;
    for (uint32_t i = 0; i < 255u; i++) {
        const volatile uint32_t *e = ((const volatile uint32_t *(*)(uint32_t, uint32_t))0x0001AE01u)(list, i);
        if (e[0] == e[1]) return (int)i;
    }
    return -1;
}
static uint32_t pool_folder(const char *POOL_FOLDER) {          /* wie usbrec.c: Ordner suchen, sonst anlegen */
    uint32_t list = *(volatile uint32_t *)(PS + 0x418u);
    if (list < 0x1FFF0000u || list >= 0x20030000u) return 0;
    uint32_t m = *(volatile uint32_t *)(list + 8u);
    if (!((m >= 0x1FFF0000u && m < 0x20030000u) || (m >= 0x70000000u && m < 0x72000000u)) || (m & 3u)) return 0;
    volatile uint32_t *cnt = (volatile uint32_t *)(m + 0x400u);
    uint32_t n = *cnt;
    if (n > 20u) return 0;
    for (uint32_t i = 0; i < n; i++) {
        volatile const char *nm = (volatile const char *)(m + 0x404u + 17u * i);
        uint32_t k = 0; while (k < 16u && POOL_FOLDER[k] && nm[k] == POOL_FOLDER[k]) k++;
        if (!POOL_FOLDER[k] && nm[k] == 0) return i;
    }
    if (n >= 20u) return 0;
    volatile char *nm = (volatile char *)(m + 0x404u + 17u * n);
    uint32_t k = 0; for (; POOL_FOLDER[k] && k < 16u; k++) nm[k] = POOL_FOLDER[k];
    for (; k < 17u; k++) nm[k] = 0;
    *cnt = n + 1u;
    return n;
}
static int do_import_n(const char *dir, const char *const *names, int cnt, uint32_t folder) {
    if (*(volatile uint32_t *)ENGINE != 0x000A99B4u) return -1;
    ((void (*)(uint32_t))0x0003741Du)(AENG);                    /* Vorschau aus */
    uint32_t vt = *(volatile uint32_t *)ENGINE;
    int playing = ((int (*)(uint32_t))(*(volatile uint32_t *)(vt + 0x28u)))(ENGINE);
    if (!playing) ((void (*)(uint32_t, uint32_t))0x00037425u)(AENG, 0u);
    int r = ((int (*)(uint32_t, const char *, const char *const *, int, uint32_t))0x0001DCF5u)(PS, dir, names, cnt, folder);
    ((void (*)(uint32_t, uint32_t))0x00037425u)(AENG, 1u);
    return r;
}
static int do_import(const char *dir, const char *name, const char *pfold) {
    const char *names[1]; names[0] = name;
    return do_import_n(dir, names, 1, pool_folder(pfold));
}
static int assign(int slot) {                                    /* wie der Sample-Regler: gehaltene Steps, sonst Spur */
    uint32_t ed = *(volatile uint32_t *)0x1FFF6994u, tab = *(volatile uint32_t *)0x1FFF6998u;
    if (ed < 0x1FFF0000u || ed >= 0x20030000u || (ed & 3u) || *(volatile uint32_t *)ed != 0x000A5A54u || tab != 0x1FFF7918u) return 0;
    void (*chg)(uint32_t, int, int) = (void (*)(uint32_t, int, int))(*(volatile uint32_t *)(0x000A5A54u + 0x1Cu));
    chg(ed, 9, -32767);
    if (slot) chg(ed, 9, slot);
    return 1;
}

/* „Adjektiv Nomen“ in d (max. Bytes), bestimmt durch seed (keine .bss) */
void ds_name_gen(char *d, uint32_t max, uint32_t seed) {
    uint32_t x = seed * 2654435761u ^ 0x9E3779B9u;     /* 14.12. B7: nur aus seed (Folge vor/zurueck); Zufall bringt der Aufrufer */
    x ^= x >> 15; x *= 2246822519u; x ^= x >> 13;
    const char *a = ADJ[x & 63u], *b = NOUN[(x >> 8) & 63u];
    uint32_t k = 0;
    while (*a && k + 1u < max) d[k++] = *a++;
    if (k + 1u < max) d[k++] = ' ';
    while (*b && k + 1u < max) d[k++] = *b++;
    d[k] = 0;
}
/* Vorschlag für die Kategorie: Pool-Ordner des Ausgangs-Sounds („DS Kick“, „My Snare“, „Kick“ …), sonst nach Modell */
uint32_t ds_cat_default(int32_t si, uint32_t model) {
    volatile const char *nm = pool_fold_name(si);
    if (nm) {
        uint32_t L = 0; while (L < 16u && nm[L]) L++;
        for (uint32_t c = 0; c < DS_NCAT; c++) {               /* Name endet auf die Kategorie */
            const char *cn = CAT[c]; uint32_t l = 0; while (cn[l]) l++;
            if (L < l || (L > l && nm[L - l - 1u] != ' ')) continue;
            uint32_t i = 0; while (i < l && nm[L - l + i] == cn[i]) i++;
            if (i == l) return c;
        }
    }
    switch (model) {
    case DS_KICK: case DS_KICK2: return 0u;
    case DS_SNARE: case DS_SNARE2: case DS_CLAP: return 1u;
    case DS_HAT: return 2u;
    case DS_TOM: case DS_COWBELL: return 3u;
    default: return 4u;
    }
}

/* ---------- eigener Sound, Nummern ---------- */
/* Pool-Platz zu den Daten der DS-Seite; -1 = keiner */
int32_t ds_si_of(const int16_t *d) {
    ds_play_t *q = ds_fw_state();
    if (!d) return -1;
    if (q && q->pg_si >= 0 && pool_data(q->pg_si, 0) == d) return q->pg_si;
    for (int32_t i = 0; i < 255; i++) if (pool_data(i, 0) == d) return i;
    return -1;
}
static uint32_t ent_name(int32_t si, char *o, uint32_t max) {
    volatile uint32_t *e = pool_ent(si); uint32_t k = 0;
    if (e) { volatile const char *n = (volatile const char *)&e[5]; for (; n[k] && k < 32u && k + 1u < max; k++) o[k] = n[k]; }
    o[k] = 0;
    return k;
}
uint32_t ds_own(int32_t si, char *cur, uint32_t max) {
    uint32_t k = ent_name(si, cur, max);
    volatile const char *f = pool_fold_name(si);
    return k && f && f[0] == 'M' && f[1] == 'y' && f[2] == ' ';
}
static uint32_t put_num(char *d, uint32_t k, uint32_t v, uint32_t dig) {   /* dig: feste Stellen (führende Nullen), 0 = so viele wie nötig */
    char t[4]; uint32_t n = 0;
    do { t[n++] = (char)('0' + v % 10u); v /= 10u; } while (n < 3u && (v || n < dig));
    while (n) d[k++] = t[--n];
    d[k] = 0; return k;
}
/* „Ghost Heart“ → „Ghost Heart 2“, „Ghost Heart 2“ → „… 3“ (in place, höchstens 23 Zeichen); 0 = keine Nummer mehr frei (99) */
static int name_inc(char *d) {
    uint32_t L = 0; while (d[L]) L++;
    uint32_t e = L, v = 0, p = 1;
    while (e && L - e < 2u && d[e - 1u] >= '0' && d[e - 1u] <= '9') { v += (uint32_t)(d[e - 1u] - '0') * p; p *= 10u; e--; }
    if (e == L || e < 2u || d[e - 1u] != ' ') { e = L; v = 1; } else e--;
    if (v >= 99u) return 0;
    if (e > 20u) e = 20u;
    while (e && d[e - 1u] == ' ') e--;
    d[e++] = ' ';
    put_num(d, e, v + 1u, 0);
    return 1;
}
static uint32_t lib_dir(char *dir, uint32_t cat) {
    uint32_t k = scpy(dir, 0, PACK); k = scpy(dir, k, "/My "); return scpy(dir, k, CAT[cat < DS_NCAT ? cat : DS_NCAT - 1u]);
}
/* nächste freie Nummer in der Bibliothek */
void ds_name_next(char *d, const char *cur, uint32_t cat) {
    char p[96];
    uint32_t k = 0; for (; cur[k] && k < 23u; k++) d[k] = cur[k];
    d[k] = 0;
    while (name_inc(d)) {
        k = lib_dir(p, cat); p[k++] = '/'; k = scpy(p, k, d); scpy(p, k, ".wav");
        if (F_STAT(p, 0) != 0) return;
    }
}

/* ---------- Dateien ---------- */
static void *fil_new(void) {
    uint32_t *f = (uint32_t *)MALLOC(FIL_SIZE);
    if (f) for (uint32_t i = 0; i < FIL_SIZE / 4u; i++) f[i] = 0;
    return f;
}
/* Klang als WAV in die offene Datei f rendern; 0 = ok */
static int render_wav(void *f, const ds_par_t *p) {
    uint8_t h[44]; uint32_t bw = 0, fr = 0;
    wav_hdr(h, 0u);
    int err = F_WRITE(f, h, 44u, &bw) != 0 || bw != 44u;
    ds_wav_t *w = (ds_wav_t *)MALLOC(sizeof(ds_wav_t));
    int16_t *buf = (int16_t *)MALLOC(2u * DS_HDR_LEN + 2u * DS_BLOCK);
    float *tmp = (float *)MALLOC(4u * DS_BLOCK);
    if (!w || !buf || !tmp) err = 1;
    if (!err) {
        ds_wav_begin(w, p, MILLIS() | 1u);
        uint32_t k;
        while (fr < MAXFR && (k = ds_wav_next(w, buf, tmp)) != 0u) {
            if (F_WRITE(f, buf, 2u * k, &bw) != 0 || bw != 2u * k) { err = 1; break; }
            fr += k;
        }
    }
    if (tmp) FREE(tmp);
    if (buf) FREE(buf);
    if (w) FREE(w);
    if (!err) { wav_hdr(h, fr); err = F_LSEEK(f, 0u) != 0 || F_WRITE(f, h, 44u, &bw) != 0 || bw != 44u; }
    return err;
}
static int lib_dirs(char *dir, uint32_t cat) { F_MKDIR("Sample Packs"); F_MKDIR(PACK); lib_dir(dir, cat); return F_MKDIR(dir); }   /* vorhanden: Fehler egal */
/* neue Bibliotheks-Datei; name kann sich ändern (belegt → nächste Nummer bzw. neu würfeln). path = voller Pfad. 0 = ok */
static int lib_new(const ds_par_t *p, uint32_t cat, char *name, char *dir, char *path) {
    lib_dirs(dir, cat);
    void *f = fil_new();
    if (!f) return -10;
    int ok = 0;
    for (uint32_t n = 0; n < 99u && !ok; n++) {
        if (n) {
            uint32_t L = 0; while (name[L]) L++;
            int num = L > 2u && name[L - 1u] >= '0' && name[L - 1u] <= '9';
            if (!num || !name_inc(name)) ds_name_gen(name, 24u, n * 977u ^ MILLIS());
        }
        uint32_t k = scpy(path, 0, dir); path[k++] = '/';
        k = scpy(path, k, name); scpy(path, k, ".wav");
        for (uint32_t i = 0; i < FIL_SIZE / 4u; i++) ((uint32_t *)f)[i] = 0;
        if (F_OPEN(f, path, FA_WRITE | FA_CREATE_NEW) == 0) ok = 1;
    }
    if (!ok) { FREE(f); return -11; }
    int err = render_wav(f, p);
    if (F_CLOSE(f) != 0) err = 1;
    FREE(f);
    if (err) { F_UNLINK(path); return -12; }
    return 0;
}
/* Sound überschreiben: erst vollständig neben die alte Datei rendern, dann ersetzen (kein f_rename in der Firmware) */
typedef int (*fs_copy_t)(uint32_t, const char *, const char *, const uint32_t *);
static int fs_copy(const char *from, const char *to) {          /* Datei kopieren wie die Firmware (FS vt+0x2C), ohne Fortschritt */
    uint32_t fs = *(volatile uint32_t *)(PS + 0x1Cu);
    if (!RAM_OK(fs)) return 0;
    volatile uint32_t none[4]; none[0] = 0; none[1] = 0; none[2] = 0; none[3] = 0;   /* kein { 0 }: waere memset */
    return ((fs_copy_t)(*(volatile uint32_t *)(*(volatile uint32_t *)fs + 0x2Cu)))(fs, from, to, (const uint32_t *)(uintptr_t)none) != 0;
}

/* ---------- Workspace ---------- */
static void ws_path(char *p, int32_t si, const char *name) {
    uint32_t k = scpy(p, 0, "workspace/samples/"); k = put_num(p, k, (uint32_t)si, 3u); p[k++] = ' ';
    k = scpy(p, k, name); scpy(p, k, ".wav");
}
/* Sample des Pool-Platzes als neue Datei (gleiche Länge wie im Speicher, sonst verschöben sich nach dem Laden Start/End der Steps). 1 = ok */
static int ws_write(int32_t si, const char *path) {
    uint32_t fr, bw; const int16_t *d = pool_data(si, &fr);
    void *f = d ? fil_new() : 0; uint8_t *b = f ? (uint8_t *)MALLOC(2048u) : 0;
    int ok = 0;
    if (b && F_OPEN(f, path, FA_WRITE | FA_CREATE_ALWAYS) == 0) {
        wav_hdr(b, fr); ok = F_WRITE(f, b, 44u, &bw) == 0 && bw == 44u;
        for (uint32_t p = 0; ok && p < fr;) {
            uint32_t k = fr - p < 1024u ? fr - p : 1024u;
            for (uint32_t i = 0; i < k; i++) ((int16_t *)(void *)b)[i] = d[p + i];
            ok = F_WRITE(f, b, 2u * k, &bw) == 0 && bw == 2u * k; p += k;
        }
        if (F_CLOSE(f) != 0) ok = 0;
    }
    if (b) FREE(b);
    if (f) FREE(f);
    return ok;
}
/* Kopf (51 Werte) in eine vorhandene DS-Datei schreiben. 0 = ok. Vorher prüfen: 44-Byte-WAV-Kopf und DS-Signatur */
static int file_hdr(const char *path, const int16_t *hd) {
    void *f = fil_new();
    uint8_t *b = f ? (uint8_t *)MALLOC(44u + 2u * DS_HDR_LEN) : 0;
    int r = -1; uint32_t n = 0;
    if (b && F_OPEN(f, path, FA_READ | FA_WRITE) == 0) {
        if (F_READ(f, b, 44u + 2u * DS_HDR_LEN, &n) == 0 && n == 44u + 2u * DS_HDR_LEN && b[36] == 'd' && b[37] == 'a' && b[38] == 't' && b[39] == 'a'
            && ds_sig_model((const int16_t *)(const void *)(b + 44), 100000u) >= 0) {
            const int16_t *o = (const int16_t *)(const void *)(b + 44); uint32_t diff = 0;
            for (uint32_t i = 0; i < DS_HDR_LEN; i++) if (o[i] != hd[i]) diff = 1;
            r = !diff ? 0 : F_LSEEK(f, 44u) == 0 && F_WRITE(f, hd, 2u * DS_HDR_LEN, &n) == 0 && n == 2u * DS_HDR_LEN ? 0 : -2;
        }
        if (F_CLOSE(f) != 0) r = -3;
    }
    if (b) FREE(b);
    if (f) FREE(f);
    return r;
}

/* Kopf vergleichbar machen (alte Dateien ohne Preset: Modell-Standard). 0 = kein DS-Sound */
static int norm_hdr(const int16_t *d, uint32_t fr, int8_t *o) {
    int m = ds_sig_model(d, fr);
    if (m < 0) return 0;
    ds_par_t p; int16_t hd[DS_HDR_LEN];
    ds_defaults((uint32_t)m, &p); ds_sig_preset(d, fr, &p); p.model = (uint8_t)m;
    ds_sig_write_preset(hd, &p);
    for (uint32_t i = 0; i < DS_HDR_LEN; i++) o[i] = (int8_t)hd[i];
    return 1;
}

/* ---------- Änderungen merken (Autosave, Ausgangsstand) ---------- */
static uint16_t name_hash(int32_t si) {
    char n[34]; uint32_t h = 5381u, k = ent_name(si, n, sizeof n);
    for (uint32_t i = 0; i < k; i++) h = h * 33u + (uint8_t)n[i];
    return (uint16_t)(h ^ (h >> 16));
}
static ds_ed_t *ed_find(ds_play_t *q, int32_t si) {
    for (uint32_t i = 0; i < DS_NED; i++) if (si >= 0 && q->ed[i].si == si) {
        if (q->ed[i].h == name_hash(si)) return &q->ed[i];
        q->ed[i].si = -1;                                       /* Platz gehört inzwischen einem anderen Sample */
    }
    return 0;
}
static int ed_write(ds_play_t *q, ds_ed_t *e) {
    uint32_t fr; const int16_t *d = e->h == name_hash(e->si) ? pool_data(e->si, &fr) : 0;
    if (!d || ds_sig_model(d, fr) < 0) { e->si = -1; return 0; }
    int16_t hd[DS_HDR_LEN]; char n[34], p[64];
    for (uint32_t i = 0; i < DS_HDR_LEN; i++) hd[i] = d[i];
    ent_name(e->si, n, sizeof n); ws_path(p, e->si, n);
    e->dirty = 0;
    if (file_hdr(p, hd) == 0) { q->n_flush++; e->tries = 0; return 0; }
    q->n_err++;
    if (++e->tries < 3u) e->dirty = 1;                          /* dreimal versuchen, dann erst wieder bei der nächsten Änderung */
    q->ed_ms = MILLIS();
    return -1;
}
static void ed_flush(ds_play_t *q) { for (uint32_t i = 0; i < DS_NED; i++) if (q->ed[i].si >= 0 && q->ed[i].dirty) ed_write(q, &q->ed[i]); }
/* ---------- Klang im Sample nachführen (16.12.) ---------- */
#define RJ_BUF   2048u
#define RJ_FADE  220u                                           /* 5 ms: Ende des Samples, wenn der Klang länger wäre */
#define RJ_BLK   8u                                             /* höchstens je Hauptschleife */
#define RJ_US    1000u
typedef struct {
    uint32_t fil[FIL_SIZE / 4u];
    union { uint8_t b[RJ_BUF]; struct { ds_voice_t v; ds_par_t p; float tmp[DS_BLOCK]; int16_t out[DS_BLOCK]; } r; } u;
} rj_t;
static void rj_drop(ds_play_t *q) { if (q->rj) FREE((void *)(uintptr_t)q->rj); q->rj = 0; q->rj_st = 0; q->rj_pos = 0; }
static void rj_render(ds_play_t *q, rj_t *j, ds_ed_t *e, int16_t *d, uint32_t fr, int sync) {
    uint32_t t0 = cm_micros();
    if (!q->rj_pos) {
        int m = ds_sig_model(d, fr);
        ds_defaults((uint32_t)m, &j->u.r.p); ds_sig_preset(d, fr, &j->u.r.p); j->u.r.p.model = (uint8_t)m; j->u.r.p.note = 60.0f;
        ds_init(&j->u.r.v, MILLIS() | 1u); j->u.r.v.model = 0xFFu; ds_trigger(&j->u.r.v, &j->u.r.p);
        q->rj_pos = DS_HDR_LEN; q->rj_tries = 0;                /* rj_tries hier: 1 = ausgeklungen, Rest Stille */
    }
    for (uint32_t n = 0; q->rj_pos < fr && (sync || (n < RJ_BLK && cm_micros() - t0 < RJ_US)); n++) {
        uint32_t p = q->rj_pos, k;
        if (q->rj_tries) {
            k = fr - p < 2048u ? fr - p : 2048u;
            for (uint32_t i = 0; i < k; i++) ((volatile int16_t *)d)[p + i] = 0;
        } else {
            k = fr - p < DS_BLOCK ? fr - p : DS_BLOCK;
            if (!ds_render(&j->u.r.v, &j->u.r.p, j->u.r.tmp, j->u.r.out, DS_BLOCK)) q->rj_tries = 1;
            for (uint32_t i = 0; i < k; i++) {
                int32_t x = j->u.r.out[i], left = (int32_t)(fr - (p + i));
                if (left < (int32_t)RJ_FADE) x = x * left / (int32_t)RJ_FADE;
                d[p + i] = (int16_t)x;
            }
        }
        q->rj_pos = p + k;
    }
    if (q->rj_pos >= fr) { e->body = 2u; q->n_body++; rj_drop(q); wv_ds_body((uint32_t)(uintptr_t)d); }
}
/* ein Stück (2 KB) in die Workspace-Datei; Datei je Stück öffnen/schließen: dazwischen darf die Firmware sie kopieren oder löschen */
static void rj_write(ds_play_t *q, rj_t *j, ds_ed_t *e, const int16_t *d, uint32_t fr) {
    char n[34], p[64]; uint32_t bw = 0, len = 2u * (fr - DS_HDR_LEN), pos = q->rj_pos;
    ent_name(e->si, n, sizeof n); ws_path(p, e->si, n);
    for (uint32_t i = 0; i < FIL_SIZE / 4u; i++) j->fil[i] = 0;
    int ok = 0;
    if (F_OPEN(j->fil, p, FA_READ | FA_WRITE) == 0) {
        uint8_t *b = j->u.b;
        ok = F_READ(j->fil, b, 44u, &bw) == 0 && bw == 44u && b[36] == 'd' && b[37] == 'a' && b[38] == 't' && b[39] == 'a'
             && ((uint32_t)b[40] | (uint32_t)b[41] << 8 | (uint32_t)b[42] << 16 | (uint32_t)b[43] << 24) == 2u * fr;   /* sonst ist es nicht diese Datei */
        if (ok) {
            uint32_t k = len - pos < RJ_BUF ? len - pos : RJ_BUF;
            const uint8_t *src = (const uint8_t *)(d + DS_HDR_LEN) + pos;
            for (uint32_t i = 0; i < k; i++) b[i] = src[i];
            ok = F_LSEEK(j->fil, 44u + 2u * DS_HDR_LEN + pos) == 0 && F_WRITE(j->fil, b, k, &bw) == 0 && bw == k;
            pos += k;
        }
        if (F_CLOSE(j->fil) != 0) ok = 0;
    }
    q->rj_ms = MILLIS();
    if (!ok) { q->n_err++; e->body = 0; rj_drop(q); return; }   /* nur die Waveform nach dem Laden wäre alt: nicht wiederholen */
    q->rj_pos = pos;
    if (pos >= len) { e->body = 0; rj_drop(q); }
}
/* sync = 1: diesen Auftrag (e) ganz fertig machen */
static void rj_step(ds_play_t *q, ds_ed_t *e, int sync) {
    uint32_t fr; int16_t *d = e->h == name_hash(e->si) ? pool_data(e->si, &fr) : 0;
    if (!d || ds_sig_model(d, fr) < 0) { e->body = 0; rj_drop(q); return; }
    if (q->rj_st && (q->rj_si != e->si || q->rj_st != ((e->body & 1u) ? 1u : 2u))) rj_drop(q);
    if (!q->rj_st) {
        q->rj = (uint32_t)(uintptr_t)MALLOC(sizeof(rj_t));
        if (!q->rj) { q->n_err++; if (sync) e->body = 0; else q->rj_ms = MILLIS() + 1000u; return; }   /* Speicher voll: später */
        q->rj_si = e->si; q->rj_st = (e->body & 1u) ? 1u : 2u; q->rj_pos = 0;
    }
    rj_t *j = (rj_t *)(uintptr_t)q->rj;
    if (q->rj_st == 1u) rj_render(q, j, e, d, fr, sync); else rj_write(q, j, e, d, fr);
}
static void rj_poll(ds_play_t *q) {
    uint32_t idle = MILLIS() - q->ed_ms;
    if (idle < 300u) return;
    for (uint32_t i = 0; i < DS_NED; i++) {
        ds_ed_t *e = &q->ed[i];
        if (e->si < 0 || !e->body) continue;
        if (!(e->body & 1u) && (e->dirty || idle < 1500u)) continue;
        if ((!(e->body & 1u) || !q->rj) && (int32_t)(MILLIS() - q->rj_ms) < 20) return;
        rj_step(q, e, 0);
        return;
    }
}
static void rj_sync(ds_play_t *q, ds_ed_t *e) { for (uint32_t n = 0; e->si >= 0 && e->body && n < 4000u; n++) rj_step(q, e, 1); }

static ds_ed_t *ed_new(ds_play_t *q, int32_t si) {              /* Eintrag mit dem jetzigen Kopf als Ausgangsstand */
    uint32_t fr = 0; const int16_t *d = pool_data(si, &fr);
    int8_t hd[DS_HDR_LEN];
    if (!d || !norm_hdr(d, fr, hd)) return 0;
    ds_ed_t *e = 0;
    for (uint32_t i = 0; i < DS_NED && !e; i++) if (q->ed[i].si < 0) e = &q->ed[i];
    if (!e) {                                                   /* alle belegt: ältesten gehen lassen (sein Ausgangsstand ist dann der jetzige) */
        e = &q->ed[q->ed_rr]; q->ed_rr = (uint8_t)((q->ed_rr + 1u) % DS_NED);
        if (e->dirty) ed_write(q, e);
        rj_sync(q, e);
    }
    for (uint32_t i = 0; i < DS_HDR_LEN; i++) e->hd[i] = hd[i];
    e->si = (int16_t)si; e->h = name_hash(si); e->dirty = 0; e->tries = 0; e->body = 0;
    return e;
}
/* vor jeder Änderung des Kopfes im SDRAM (wave.c: Drehen, Mutate, Undo) */
void ds_ed_touch(const int16_t *d) {
    ds_play_t *q = ds_fw_state();
    int32_t si = ds_si_of(d);
    if (!q || q->magic != DS_PLAY_MAGIC || si < 0) return;
    ds_ed_t *e = ed_find(q, si);
    if (!e && !(e = ed_new(q, si))) return;
    if (q->rj_st && q->rj_si == si) rj_drop(q);                 /* läuft schon: abbrechen, nach der Pause neu */
    e->body = 1u;
    e->dirty = 1; e->tries = 0; q->ed_ms = MILLIS();
    *(volatile uint8_t *)(PS + 0x1ECu) = 1;                     /* Projekt geändert (wie Load Wav) */
}
void ds_ed_reset(void) {
    ds_play_t *q = ds_fw_state();
    if (!q || q->magic != DS_PLAY_MAGIC) return;
    rj_drop(q);
    for (uint32_t i = 0; i < DS_NED; i++) { q->ed[i].si = -1; q->ed[i].dirty = 0; q->ed[i].body = 0; }
    q->ref_si = -1; q->mod = 0;
    q->un = 0; q->und_si = -1; q->pg_si = -1;
    pj_reset(q);
}
/* vtable Dateisystem 0x9AE48 +0x30 (FUN_000078C4, Projekt speichern: „gleiche Datei?“ = Name + Größe): bei DS-Sounds zählt auch der Kopf.
 * Vorher alle offenen Änderungen in den Workspace schreiben. */
__attribute__((used, section(".text.entry_slsave")))
uint32_t ds_same_hook(uint32_t fs, const char *a, const char *b) {
    ds_play_t *q = ds_fw_state();
    if (q && q->magic == DS_PLAY_MAGIC) { ed_flush(q); for (uint32_t i = 0; i < DS_NED; i++) rj_sync(q, &q->ed[i]); }
    uint32_t r = ((uint32_t (*)(uint32_t, const char *, const char *))0x000078C5u)(fs, a, b);
    if (!(r & 0xFFu)) return 0;
    const char *n = a;
    for (const char *c = a; *c; c++) if (*c == '/') n = c + 1;
    if (n[0] < '0' || n[0] > '2' || n[1] < '0' || n[1] > '9' || n[2] < '0' || n[2] > '9' || n[3] != ' ') return 1;
    uint32_t fr; const int16_t *d = pool_data((n[0] - '0') * 100 + (n[1] - '0') * 10 + (n[2] - '0'), &fr);
    if (!d || ds_sig_model(d, fr) < 0) return 1;
    const uint32_t N = 44u + 2u * DS_HDR_LEN;
    void *f = fil_new(); uint8_t *bu = f ? (uint8_t *)MALLOC(2u * N) : 0;
    uint32_t same = 0;                                          /* im Zweifel kopieren */
    if (bu) {
        uint32_t n1 = 0, n2 = 0;
        if (F_OPEN(f, a, FA_READ) == 0) { F_READ(f, bu, N, &n1); F_CLOSE(f); }
        for (uint32_t i = 0; i < FIL_SIZE / 4u; i++) ((uint32_t *)f)[i] = 0;
        if (F_OPEN(f, b, FA_READ) == 0) { F_READ(f, bu + N, N, &n2); F_CLOSE(f); }
        if (n1 == N && n2 == N) { same = 1; for (uint32_t i = 0; i < N; i++) if (bu[i] != bu[N + i]) same = 0; }
    }
    if (bu) FREE(bu);
    if (f) FREE(f);
    return same;
}

/* ---------- Save new / Update ---------- */
/* leeres std::function<void(float)> für FUN_0001D9EC: {Daten, Daten, Verwalter, Aufruf} */
static uint32_t fn_mgr(void *d, void *s, int op) { (void)d; (void)s; (void)op; return 0; }
static void fn_inv(void *d, void *p) { (void)d; (void)p; }
/* Datei path auf Pool-Platz slot laden (Firmware schreibt auch die Workspace-Datei „NNN <name>“) */
static int import_at(int slot, const char *path, const char *name, uint32_t folder) {
    if (*(volatile uint32_t *)ENGINE != 0x000A99B4u) return -1;
    uint32_t cb[4]; cb[0] = 0; cb[1] = 0; cb[2] = (uint32_t)(uintptr_t)fn_mgr; cb[3] = (uint32_t)(uintptr_t)fn_inv;
    ((void (*)(uint32_t))0x0003741Du)(AENG);                    /* Vorschau aus */
    uint32_t vt = *(volatile uint32_t *)ENGINE;
    int playing = ((int (*)(uint32_t))(*(volatile uint32_t *)(vt + 0x28u)))(ENGINE);
    if (!playing) ((void (*)(uint32_t, uint32_t))0x00037425u)(AENG, 0u);
    int r = ((int (*)(uint32_t, int, const char *, const char *, uint32_t, uint32_t *))0x0001D9EDu)(PS, slot, path, name, folder, cb);
    ((void (*)(uint32_t, uint32_t))0x00037425u)(AENG, 1u);
    return r;
}
static void pool_store(void) { *(volatile uint8_t *)(PS + 0x1ECu) = 1; ((void (*)(uint32_t))0x0001DC95u)(PS); }   /* settings + samplesMetadata */
/* Ausgangs-Kopf eines Sounds (seit dem Laden des Projekts), sonst der jetzige */
static void base_hdr(ds_play_t *q, int32_t si, const int16_t *d, int16_t *hd) {
    ds_ed_t *e = ed_find(q, si);
    for (uint32_t i = 0; i < DS_HDR_LEN; i++) hd[i] = e ? (int16_t)e->hd[i] : d[i];
}

/* Rückgabe Pool-Platz des neuen Sounds (≥ 0) oder < 0; name: Wunschname → tatsächlicher Name; pf: Pool-Ordner */
static int save_new(ds_play_t *q, int32_t si, const ds_par_t *p, uint32_t cat, char *name, char *pf) {
    char dir[64], path[96], file[40], wsp[64], old[40]; int16_t hd[DS_HDR_LEN];
    { uint32_t kp = scpy(pf, 0, "My "); scpy(pf, kp, CAT[cat]); }
    const int16_t *d = pool_data(si, 0);
    int slot = pool_free_slot();
    if (slot < 0) return -13;
    if (!d) return -1;
    { ds_ed_t *e0 = ed_find(q, si); if (e0) rj_sync(q, e0); }   /* Klang im Sample fertig, kein Auftrag offen */
    base_hdr(q, si, d, hd);
    uint32_t changed = 0; for (uint32_t i = 0; i < DS_HDR_LEN; i++) if (hd[i] != d[i]) changed = 1;
    int r = lib_new(p, cat, name, dir, path);
    if (r < 0) return r;
    { uint32_t k = scpy(file, 0, name); scpy(file, k, ".wav"); }
    ent_name(si, old, sizeof old); ws_path(wsp, si, old);
    if (q->hold || file_hdr(wsp, hd) != 0) {                    /* gehaltene Steps (oder Workspace-Datei fehlt): neuer Sound auf neuen Platz */
        if (do_import(dir, file, pf) != 0) return -14;
        assign(slot);
    } else {                                                    /* der Platz wird der neue Sound, der alte zieht um */
        uint32_t m = pool_meta(), of = m ? *(volatile uint32_t *)(m + 4u * (uint32_t)si) : 0u;
        { uint32_t k = 0; while (old[k]) k++; scpy(old, k, ".wav"); }
        if (import_at(slot, wsp, old, of) != 0) {               /* nichts verloren: Workspace zurück auf den jetzigen Stand */
            int16_t now[DS_HDR_LEN]; const int16_t *d2 = pool_data(si, 0);
            if (d2) { for (uint32_t i = 0; i < DS_HDR_LEN; i++) now[i] = d2[i]; file_hdr(wsp, now); }
            return -14;
        }
        char np[64]; ws_path(np, si, name);
        if (!ws_write(si, np)) { F_UNLINK(np); return -14; }
        volatile uint32_t *e = pool_ent(si);
        if (e) { volatile char *n = (volatile char *)&e[5]; uint32_t k = 0; for (; name[k] && k < 32u; k++) n[k] = name[k]; n[k] = 0; }
        if (m) *(volatile uint32_t *)(m + 4u * (uint32_t)si) = pool_folder(pf);
        F_UNLINK(wsp);
        for (uint32_t i = 0; i < DS_NED; i++) if (q->ed[i].si == si) q->ed[i].si = -1;
        pool_store();
        { ds_ed_t *e1 = changed ? ed_new(q, slot) : 0; if (e1) { e1->body = 1u; q->ed_ms = MILLIS(); } }   /* alter Sound: Kopf ist alt, Klang noch neu */
        return (int)si;
    }
    {   /* gehalten: alter Sound zurück auf den Ausgangsstand (Zeiger neu: der Import kann verschoben haben) */
        uint32_t fr; int16_t *o = pool_data(si, &fr);
        if (o && ds_sig_model(o, fr) >= 0) for (uint32_t i = 0; i < DS_HDR_LEN; i++) o[i] = hd[i];
        file_hdr(wsp, hd);
        ds_ed_t *e2 = ed_find(q, si);
        if (e2) { e2->dirty = 0; e2->body = changed ? 1u : 0u; q->ed_ms = MILLIS(); }
    }
    return slot;
}
static int save_update(ds_play_t *q, int32_t si, const ds_par_t *p, char *name) {
    char dir[64], path[96], tmp[96], pf[20];
    if (!ds_own(si, name, 34u)) return -1;
    volatile const char *f = pool_fold_name(si);
    uint32_t k = 0; for (; f[k] && k < 16u; k++) pf[k] = f[k];
    pf[k] = 0;
    F_MKDIR("Sample Packs"); F_MKDIR(PACK);
    k = scpy(dir, 0, PACK); dir[k++] = '/'; scpy(dir, k, pf); F_MKDIR(dir);
    k = scpy(path, 0, dir); path[k++] = '/'; k = scpy(path, k, name); scpy(path, k, ".wav");
    scpy(tmp, 0, "workspace/ds_update.tmp");                   /* erst fertig rendern, dann ersetzen: ein Fehler laesst die alte Datei heil */
    void *fi = fil_new();
    if (!fi) return -10;
    int err = F_OPEN(fi, tmp, FA_WRITE | FA_CREATE_ALWAYS) != 0;
    if (!err) { err = render_wav(fi, p); if (F_CLOSE(fi) != 0) err = 1; }
    FREE(fi);
    if (!err) err = !fs_copy(tmp, path);
    F_UNLINK(tmp);
    if (err) return -12;
    ds_ed_t *e = ed_find(q, si);                                /* Ausgangsstand ist jetzt der gespeicherte */
    if (e) {
        const int16_t *d = pool_data(si, 0);
        if (e->dirty) ed_write(q, e);
        if (d) for (uint32_t i = 0; i < DS_HDR_LEN; i++) e->hd[i] = (int8_t)d[i];
    }
    return (int)si;
}

/* ---------- Leuchtpunkt: weicht der gezeigte Sound von seiner gespeicherten Datei ab? ---------- */
static int ref_load(ds_play_t *q, int32_t si) {                 /* Kopf aus der eigenen Bibliothek bzw. dem Grund-Pack */
    char n[34], p[112]; uint32_t k = ent_name(si, n, sizeof n), rd = 0; int ok = 0;
    volatile const char *fo = pool_fold_name(si);
    if (!k || !fo) return 0;
    k = scpy(p, 0, fo[0] == 'M' && fo[1] == 'y' && fo[2] == ' ' ? PACK : "Sample Packs/0_envyu DS"); p[k++] = '/';
    for (uint32_t i = 0; fo[i] && i < 16u; i++) p[k++] = fo[i];
    p[k++] = '/'; k = scpy(p, k, n); scpy(p, k, ".wav");
    void *f = fil_new(); uint8_t *b = f ? (uint8_t *)MALLOC(44u + 2u * DS_HDR_LEN) : 0;
    if (b && F_OPEN(f, p, FA_READ) == 0) {
        ok = F_READ(f, b, 44u + 2u * DS_HDR_LEN, &rd) == 0 && rd == 44u + 2u * DS_HDR_LEN && b[36] == 'd' && b[37] == 'a'
             && norm_hdr((const int16_t *)(const void *)(b + 44), 100000u, q->ref_hd);
        F_CLOSE(f);
    }
    if (b) FREE(b);
    if (f) FREE(f);
    return ok;
}
static void ref_poll(ds_play_t *q) {
    if (MILLIS() - q->ref_ms < 100u) return;
    q->ref_ms = MILLIS();
    const int16_t *d; uint32_t fr; int8_t hd[DS_HDR_LEN];
    if (!wv_ds_current(&d, &fr)) { q->ref_si = -1; return; }    /* beim nächsten Öffnen neu lesen */
    int32_t si = ds_si_of(d);
    if (si < 0 || !norm_hdr(d, fr, hd)) return;
    if (q->ref_si != si || q->ref_h != name_hash(si)) { q->ref_ok = (uint8_t)ref_load(q, si); q->ref_si = (int16_t)si; q->ref_h = name_hash(si); }
    const int8_t *o = q->ref_hd;
    if (!q->ref_ok) { ds_ed_t *e = ed_find(q, si); o = e ? e->hd : hd; }   /* Datei nicht (mehr) da: seit dem Laden des Projekts */
    uint32_t mod = 0; for (uint32_t i = 0; i < DS_HDR_LEN; i++) if (o[i] != hd[i]) mod = 1;
    if (mod != q->mod) { q->mod = (uint8_t)mod; wv_redraw(); }
}

void ds_save_poll(void) {
    ds_play_t *q = ds_fw_state();
    if (!q || q->magic != DS_PLAY_MAGIC) return;
    if (q->pj_msg) {                                            /* 20.12.: projsafe.c / ds_unused_hook, nach dem Fortschrittsbalken */
        uint32_t m_ = q->pj_msg; q->pj_msg = 0;
        TOAST(m_ == 1u ? "Some files not loaded" : m_ == 2u ? "Project not fully saved" : "Read error: none deleted");
    }
    if (!q->save_req) { if (MILLIS() - q->ed_ms >= 1500u) ed_flush(q); rj_poll(q); ref_poll(q); return; }
    uint32_t cat = q->save_req - 1u, upd = cat == DS_NCAT; if (cat >= DS_NCAT) cat = DS_NCAT - 1u;
    q->save_req = 0; q->save_busy = 1;
    const int16_t *d; uint32_t fr;
    char name[40], pf[20]; int r = -1;
    { uint32_t i = 0; for (; q->msg[i] && i < 23u; i++) name[i] = q->msg[i]; name[i] = 0; if (!i) ds_name_gen(name, 24u, 1u); }   /* Name aus der Liste */
    pf[0] = 0;
    if (wv_ds_current(&d, &fr)) {
        int m = ds_sig_model(d, fr); int32_t si = ds_si_of(d);
        if (m >= 0 && si >= 0) {
            ds_par_t p; ds_defaults((uint32_t)m, &p); ds_sig_preset(d, fr, &p);
            p.note = 60.0f;
            r = upd ? save_update(q, si, &p, name) : save_new(q, si, &p, cat, name, pf);
        }
    }
    q->hold = 0;
    q->ref_si = -1; q->ref_ms = 0;
    if (r >= 0) wv_ds_refresh(r);
    uint32_t k;
    if (r >= 0) {                                             /* „My Kick: Dusty Ember“ / „Updated Dusty Ember“ */
        if (upd) k = scpy(q->msg, 0, "Updated ");
        else { k = scpy(q->msg, 0, pf); q->msg[k++] = ':'; q->msg[k++] = ' '; }
        for (uint32_t i = 0; name[i] && k < 27u; i++) q->msg[k++] = name[i];
        q->msg[k] = 0;
    } else {
        k = scpy(q->msg, 0, r == -13 ? "Pool full (255)" : r == -14 ? "Import failed" : r == -11 ? "Name taken" : "Save failed");
    }
    q->msg_until = MILLIS() + 3000u;
    q->save_busy = 0;
}

/* ---------- Menue "Samples" (16.12., Nutzer): eigene DS-Sounds laden, mitgelieferte DS-Sounds aus dem Projekt nehmen ----------
 * SamplesMenu_build 0x33C3C: der letzte Eintrag ("Delete Unused Samples", bl 0x33A04 bei 0x33CDC) laeuft ueber ds_samples_menu, das davor
 * "Load My DS Sounds" und dahinter "Delete Unused DS Kit" einfuegt. Letzteres ruft die echte Aktion von "Delete Unused Samples"
 * (0x32F58: Pattern sichern, Fortschritt, alle Patterns durchsuchen); nur das Loeschen selbst (bl 0x1E53C bei 0x32F80) ist unseres
 * (ds_unused_hook): benutzte Sounds bleiben immer, leere DS-Ordner verschwinden. */
#include "slicer.h"
#define ITEM_ADD(it, par, nm, fn, f) ((void *(*)(void *, void *, const char *, uint32_t *, uint32_t))0x00033A05u)((it), (par), (nm), (fn), (f))
#ifndef SL
#define SL ((volatile sl_t *)0x1FFF9800u)               /* wie slicer.c */
#endif
int32_t sv_sample(uint32_t t);
static int kit_folder(volatile const char *n) {                 /* "DS Kick" … "DS Free" = Grund-Pack */
    if (!n || n[0] != 'D' || n[1] != 'S' || n[2] != ' ') return 0;
    for (uint32_t c = 0; c < DS_NCAT; c++) { const char *k = CAT[c]; uint32_t i = 0; while (k[i] && n[3u + i] == k[i]) i++; if (!k[i] && !n[3u + i]) return 1; }
    return 0;
}
/* 16.12. Geraet: aeltere Kit-Version auf der Karte hat Ordner "Kick" … "Free" → nicht am Ordner erkennen, sondern am Sound: DS-Kopf, Name
 * "DS …" (eigene Sounds heissen nie so, ds_name) und nicht in "My …". */
static int kit_smp(int32_t i) {
    uint32_t fr = 0; const int16_t *d = pool_data(i, &fr); volatile uint32_t *e = pool_ent(i);
    if (!d || !e || ds_sig_model(d, fr) < 0) return 0;
    volatile const char *n = (volatile const char *)&e[5], *f = pool_fold_name(i);
    if (n[0] != 'D' || n[1] != 'S' || n[2] != ' ') return 0;
    return !(f && f[0] == 'M' && f[1] == 'y' && f[2] == ' ');
}
__attribute__((used, section(".text.entry_slsave")))
void ds_unused_hook(uint32_t ps, uint32_t keep) {
    ds_play_t *q = ds_fw_state();
    uint32_t only = q && q->magic == DS_PLAY_MAGIC && q->kit_req;
    volatile uint32_t bits[8];
    if (q) q->pj_pat = 0;
    ((void (*)(uint32_t, uint32_t))0x0002A5F1u)(ps, 5u);        /* Fortschritt: Phase wie das Original */
    ((void (*)(uint32_t, uint32_t *))0x0001E31Du)(ps, (uint32_t *)(uintptr_t)bits);   /* 1 = in keinem Pattern benutzt */
    if (q && q->pj_pat) {                                       /* 20.12.: ein Pattern war nicht lesbar – seine Samples saehen unbenutzt aus */
        for (uint32_t i = 0; i < 8u; i++) bits[i] = 0;
        q->pj_msg = 3;
    }
    if (keep < 255u) bits[keep >> 5] &= ~(1u << (keep & 31u));
    for (uint32_t t = 0; t < 8u; t++) {                         /* Slicer/Granular/Fixed spielen das Sample der Spur, es steht nicht in jedem Step */
        int32_t s = SL->magic == SL_MAGIC && SL->mode[t] ? sv_sample(t) : -1;
        if (s >= 0 && s < 255) bits[(uint32_t)s >> 5] &= ~(1u << ((uint32_t)s & 31u));
    }
    uint32_t n = 0, left = 0, fm = 0, m0 = pool_meta();         /* fm: Ordner, aus denen etwas geloescht wurde */
    for (int32_t i = 254; i >= 0; i--) {
        if (!pool_ent(i)) continue;
        if (only && !kit_smp(i)) continue;
        if (!(bits[(uint32_t)i >> 5] & (1u << ((uint32_t)i & 31u)))) { left++; continue; }
        { uint32_t f = m0 ? *(volatile uint32_t *)(m0 + 4u * (uint32_t)i) : 99u; if (f < 20u) fm |= 1u << f; }
        ((void (*)(uint32_t, uint32_t))0x0001DB71u)(ps, (uint32_t)i);   /* Workspace-Datei und Speicher */
        n++;
    }
    if (only) {
        uint32_t m = pool_meta(), cnt = m ? *(volatile uint32_t *)(m + 0x400u) : 0u;
        for (uint32_t f = cnt <= 20u ? cnt : 0u; f-- > 0u;) {
            if (!(fm & (1u << f)) && !kit_folder((volatile const char *)(m + 0x404u + 17u * f))) continue;
            uint32_t used = 0;
            for (int32_t i = 0; i < 255; i++) if (pool_ent(i) && *(volatile uint32_t *)(m + 4u * (uint32_t)i) == f) used = 1;
            if (used) continue;
            for (uint32_t i = 0; i < 255u; i++) { volatile uint32_t *x = (volatile uint32_t *)(m + 4u * i); if (*x > f) (*x)--; }
            ((void (*)(uint32_t, uint32_t))0x0001B1B9u)(pool_list(), f);
        }
        q->kit_n = (uint8_t)n; q->kit_left = (uint8_t)left;
    }
    pool_store();
}
/* Pool-Ansicht beim naechsten Zeigen neu aufbauen (init 0x43240 mit Modus 0 → 0x43070 + Ordnerliste). Nicht 0x43070 direkt rufen: gibt die
 * Liste frei, auf die eine noch offene Ansicht zeigt. */
static void view_fresh(uint32_t v) {
    if (!RAM_OK(v)) return;
    *(volatile uint8_t *)(v + 0x50u) = 0; *(volatile uint8_t *)(v + 0x294u) = 1; *(volatile uint32_t *)(v + 0x288u) = 0;
}
/* Rueckrufe der Eintraege: r0 → {App-Menueobjekt, …} wie 0x32F9C */
static void mi_kit(uint32_t *fn) {
    uint32_t app = fn[0]; ds_play_t *q = ds_fw_state();
    if (!q || q->magic != DS_PLAY_MAGIC) return;
    uint32_t view = *(volatile uint32_t *)(*(volatile uint32_t *)app + 8u);   /* Sample-Pool-Ansicht, wie 0x32F6E */
    q->kit_req = 1;
    ((void (*)(uint32_t))0x00032F59u)(app);
    q->kit_req = 0;
    view_fresh(view);
    char b[40]; uint32_t k;
    if (!q->kit_n && !q->kit_left) k = scpy(b, 0, "No DS kit in this project");
    else {
        k = put_num(b, 0, q->kit_n, 0); k = scpy(b, k, " deleted");
        if (q->kit_left) { k = scpy(b, k, ", "); k = put_num(b, k, q->kit_left, 0); k = scpy(b, k, " in use"); }
    }
    (void)k; TOAST(b);
}
#define LM_MAX 64u
static int lm_have(const char *nm, const char *fold) {          /* Sound schon im Pool-Ordner? */
    for (int32_t i = 0; i < 255; i++) {
        volatile uint32_t *e = pool_ent(i); volatile const char *f = pool_fold_name(i);
        if (!e || !f) continue;
        uint32_t k = 0; while (fold[k] && f[k] == fold[k]) k++;
        if (fold[k] || f[k]) continue;
        volatile const char *n = (volatile const char *)&e[5];
        k = 0; while (k < 32u && nm[k] && n[k] == nm[k]) k++;
        if (!n[k] && nm[k] == '.') return 1;                    /* Datei "<Name>.wav" */
    }
    return 0;
}
static void mi_load(uint32_t *fn) {
    typedef struct { uint32_t dir[64]; uint8_t inf[0x1Au + 258u]; char nm[LM_MAX][40]; const char *p[LM_MAX]; } lm_t;
    uint32_t app = fn[0], ui = *(volatile uint32_t *)app, total = 0, seen = 0; int r = 0;
    lm_t *w = (lm_t *)MALLOC(sizeof(lm_t));
    if (!w) { TOAST("Not enough memory"); return; }
    ((void (*)(uint32_t, const char *))0x00043361u)(*(volatile uint32_t *)(ui + 8u), "Loading sounds");
    for (uint32_t c = 0; c < DS_NCAT && !r; c++) {
        char dir[64], pf[20]; uint32_t n = 0;
        lib_dir(dir, c); { uint32_t k = scpy(pf, 0, "My "); scpy(pf, k, CAT[c]); }
        for (uint32_t i = 0; i < 64u; i++) ((volatile uint32_t *)w->dir)[i] = 0;
        if (((int (*)(void *, const char *))0x000107DDu)(w->dir, dir) != 0) continue;
        for (uint32_t g = 0; g < 1000u && n < LM_MAX; g++) {
            if (((int (*)(void *, void *))0x000108FDu)(w->dir, w->inf) != 0) break;
            const char *s = (const char *)w->inf + 0x1A; uint32_t L = 0; while (s[L] && L < 255u) L++;
            if (!L) break;
            if (s[0] == '.' || L < 5u || L > 36u || s[L - 4u] != '.' || (s[L - 3u] | 32) != 'w' || (s[L - 2u] | 32) != 'a' || (s[L - 1u] | 32) != 'v') continue;
            seen++;
            if (lm_have(s, pf)) continue;
            uint32_t at = n++;                                  /* nach Namen einsortieren */
            scpy(w->nm[at], 0, s);
            for (; at; at--) { const char *a = w->p[at - 1u], *b = w->nm[n - 1u]; while (*a && *a == *b) { a++; b++; } if ((uint8_t)*a <= (uint8_t)*b) break; w->p[at] = w->p[at - 1u]; }
            w->p[at] = w->nm[n - 1u];
        }
        ((int (*)(void *))0x00010891u)(w->dir);
        if (!n) continue;
        uint32_t fo = pool_folder(pf), m = pool_meta(), k = 0;
        volatile const char *fnm = m ? (volatile const char *)(m + 0x404u + 17u * fo) : 0;
        while (fnm && pf[k] && fnm[k] == pf[k]) k++;
        if (!fnm || pf[k] || fnm[k]) { r = 20; break; }         /* 20 Ordner: kein Platz */
        r = do_import_n(dir, w->p, (int)n, fo);
        if (!r) total += n;
    }
    FREE(w);
    ((void (*)(uint32_t))0x0002A229u)(ui + 0x144u);             /* Fortschritt weg, Menue zu (wie 0x32F58) */
    view_fresh(*(volatile uint32_t *)(ui + 8u));
    ((void (*)(uint32_t))0x00032DBDu)(app);
    char b[40];
    if (r == 20) TOAST("Limit of 20 folders");
    else if (r == 1) TOAST("Not enough sample memory");
    else if (r == 2) TOAST("Limit of 255 samples");
    else if (r) TOAST("Load failed");
    else if (!seen) TOAST("No own DS sounds yet");
    else if (!total) TOAST("All sounds already loaded");
    else { uint32_t k = put_num(b, 0, total, 0); scpy(b, k, total == 1u ? " sound loaded" : " sounds loaded"); TOAST(b); }
}
__attribute__((used, section(".text.entry_slsave")))
void *ds_samples_menu(void *item, void *parent, const char *name, uint32_t *fn, uint32_t flag) {
    uint32_t f[4]; f[0] = fn[0]; f[1] = 0; f[2] = 0x000316BDu;   /* Verwalter von "Delete Unused Samples" (kopiert nur den Zeiger) */
    void *it = MALLOC(0x38u);
    f[3] = (uint32_t)(uintptr_t)mi_load | 1u;
    if (it) ITEM_ADD(it, parent, "Load My DS Sounds", f, 0u);
    void *r = ITEM_ADD(item, parent, name, fn, flag);
    it = MALLOC(0x38u);
    f[3] = (uint32_t)(uintptr_t)mi_kit | 1u;
    if (it) ITEM_ADD(it, parent, "Delete Unused DS Kit", f, 0u);
    return r;
}
