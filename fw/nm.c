/* 048 (16.11.2026) – Norns Mode: die Play als MIDI-Grid mit Knobs fuer monome norns (midigrid-Mod, Geraetedatei
 * norns/polyend_play.lua). Gemeinsamer Kern fuer einen spaeteren Controller Mode (Ableton Session View): alles, was sich
 * zwischen den Modi unterscheidet, steht in der Tabelle nm_layout_t, nicht im Code.
 *
 * Bedienung: Hauptmenue → "Norns Mode". Solange diese Seite offen ist, ist der Modus an:
 *   - Sequencer wird beim Betreten angehalten, Pads/Knobs/Touch/Encoder/Tasten erreichen Engines und Sequencer nicht,
 *     eingehendes USB-MIDI (auch Clock) ebenfalls nicht → Engines bleiben stumm.
 *   - Menu (Taste 6) oder Zurueck (Taste 7) verlaesst die Seite → Modus aus, Firmware-LEDs kommen zurueck.
 *
 * Belegung Norns (Kanal 16, wie midigrid deluge.lua):
 *   Grid 16×8          Note = (7 − Reihe)·16 + Spalte (unten links 0), an = Velocity 127, los = Note Off
 *   Funktionsspalten   Spalten 16–19 (rechts): CC 64 + Reihe·4 + (Spalte − 16), 127 / 0
 *   Knobs 0–14         CC 1 + k, relativ 64 ± n (1…127)
 *   Knob beruehren     CC 21 + k, 127 / 0
 *   Encoder            CC 40, relativ 64 ± n
 *   Tasten 0–12        CC 48 + Taste, 127 / 0 (Encoder-Taster = 12 → CC 60; 6/7 = Menue, Shift 10 auch an die Firmware)
 * MIDI rein → LEDs:
 *   Note On/Off Kanal 16, Note wie oben: Velocity → Stufe 0…15 (Umkehrung von brightness_map in deluge.lua) → Farbe
 *   CC 64…95 (jeder Kanal, midigrid schickt Aux-LEDs auf Kanal 1): Funktions-Pad, Wert wie Velocity
 *   SysEx Identity Request F0 7E xx 06 01 F7 → Identity Reply (Hersteller 7D = nicht-kommerziell)
 * Beim Betreten sendet die Play CC 127 = 127 (Kanal 16): midigrid schickt sonst nur geaenderte LEDs.
 * Display-SysEx (Schritt 4, vom norns-Mod "play"): F0 7D 50 01 <Befehl> <Daten> F7, Text nur 0x20–0x7E
 *   10 Text            Kopfzeile links (Skript)          15 Text      Kopfzeile rechts (Seite)
 *   11 k Text          Platz k (0–14) Name               12 k b Text  Platz k Balken b (0–127) + Wert-Text
 *   13 k an            Platz k hervorheben               1E           alle Plaetze leeren
 *   1F v               Ansicht: 0 Gitter + Status, 1 Parameter (10–15 schalten selbst auf 1)
 * Touch hebt den Platz des Knobs selbst hervor. Tasten 7/8/9 unter dem Display = CC 55/56/57 (norns K1–K3),
 * die Fusszeile zeigt dort "K1 K2 K3" (Menue-vtable +0x2C, Wort 0xA980C → nm_footer_hook).
 *
 * Hooks (build.sh): UI-vtable 0xA0158 [0] Ui_onPad → nm_pad_hook; Tasten/Knobs/Touch/Encoder rufen nm_button/nm_knob/
 * nm_touch/nm_enc zuerst (lrec.c, slview.c); USB-MIDI-Eingang vtable-Wort 0x9AF44 (FUN_00008694) → nm_midi_hook;
 * cb_pixel (cb.c) ruft nm_pixel: im Modus landen Firmware-LEDs im Schatten statt auf den Pads.
 * LED-Index = Pad-Nummer (Reihe·20 + Spalte), 161 LEDs, SPI-Puffer *(obj+8) liegt im SDRAM (0x70000000).
 * RAM: nm_t 0x1FFFAFA0–0x1FFFAFDF (hinter dem FX-Zustand bis 0x1FFFAF93), LED-Zustand und Seite auf dem Heap (einmal, bleibt).
 */
#include <stdint.h>

#define NM_MAGIC   0x4E0A0480u
#define NX_MAGIC   0x4E0A0481u
#define NP_MAGIC   0x4E0A0482u
#define NSLOT      15u           /* Parameterplaetze = Knobs (3 Reihen × 5, zeilenweise wie auf dem Bedienfeld) */
#define NPADS      160u          /* 8 Reihen × 20 Spalten */
#define LED_PAD0   0u            /* 16.11. Geraet: LED-Index = Pad (Reihe·20 + Spalte), 161 LEDs (FUN_00006d68: i % 20) */
#define NM_HELLO_CC 127u        /* beim Betreten: CC 127 = 127 → Host zeichnet alle LEDs neu */

typedef struct {
    uint32_t magic;     /* 00 */
    uint32_t mode;      /* 04 0 aus, 1 Norns, 2 Controller (Tabelle, noch ohne Menue) */
    uint32_t x;         /* 08 Heap nx_t (LEDs) */
    uint32_t led_obj;   /* 0C Objekt von Leds_setPixel (aus cb_pixel) */
    uint32_t ui;        /* 10 UI-Zuhoerer (fuer Tasten an die Firmware) */
    uint32_t n_tx;      /* 14 gesendete USB-MIDI-Pakete */
    uint32_t n_rx;      /* 18 empfangene Nachrichten (im Modus) */
    uint32_t n_led;     /* 1C LED-Befehle */
    uint32_t n_id;      /* 20 Identity Requests */
    uint32_t last;      /* 24 letztes Ereignis: Art << 24 | a << 16 | b (Anzeige) */
    uint32_t drops;     /* 28 nicht gesendet (USB nicht bereit) */
    uint32_t page;      /* 2C Heap np_t (Seite) */
    uint32_t n_fw;      /* 30 Firmware-LED-Schreiber im Modus (in den Schatten) */
    uint32_t t_enter;   /* 34 */
    uint32_t n_enter;   /* 38 */
    uint32_t stopped;   /* 3C Sequencer beim Betreten angehalten */
} nm_t;
_Static_assert(sizeof(nm_t) <= 0x40u, "nm_t 0x1FFFAFA0..0x1FFFAFDF");

typedef struct {
    uint32_t magic;
    uint32_t dirty[5];              /* 160 Bit: LED neu schreiben */
    uint8_t  cur[NPADS][3];         /* Farbe vom Host */
    uint8_t  anim[NPADS];           /* 0 an, 1 blinken, 2 pulsieren (Controller Mode) */
    uint8_t  fw[NPADS][3];          /* Schatten der Firmware-LEDs */
    uint32_t anim_n;                /* Pads mit Animation */
    uint32_t t_anim;
    uint32_t restore;               /* nach dem Verlassen: Schatten (fw) zurueckschreiben, bis alle dirty-Bits weg sind */
    uint32_t n_defer;               /* Durchlaeufe, in denen die LED-DMA lief (Test/PEEK) */
    /* Schritt 4 (16.11.): Parameterseite, gefuellt per Display-SysEx vom norns-Mod "play" */
    uint32_t view;                  /* 0 Gitter + Status, 1 Parameter 3×5 */
    uint32_t n_disp;                /* Display-Befehle (Neuzeichnen) */
    uint32_t hl;                    /* Bit k: Platz k hervorgehoben (Touch hier oder Befehl 13) */
    char hdr[24], page[12];
    char name[NSLOT][12];
    char val[NSLOT][10];
    uint8_t bar[16];
} nx_t;

/* Tabelle: was Norns und Controller Mode unterscheidet */
typedef struct {
    uint8_t ch;          /* Kanal 0…15 */
    uint8_t knob_cc;     /* CC fuer Knob 0, weitere fortlaufend */
    uint8_t touch_cc;
    uint8_t enc_cc;
    uint8_t btn_cc;      /* CC fuer Taste 0 */
    uint8_t aux_cc;      /* CC fuer Funktionsspalten (32) */
    uint8_t led_kind;    /* 0 Helligkeit 0…15 in einer Farbe; 1 Farbindex + Kanal = Animation (Controller, folgt) */
    uint8_t ident;       /* Identity Reply: Modell */
    uint8_t rgb[3];      /* Grundfarbe fuer led_kind 0 */
} nm_layout_t;

static const nm_layout_t LAYOUT[3] = {
    { 15, 1, 21, 40, 48, 64, 0, 0, { 0, 0, 0 } },                 /* 0: unbenutzt (aus) */
    { 15, 1, 21, 40, 48, 64, 0, 1, { 255, 190, 110 } },           /* 1: Norns (warmes Weiss) */
    { 0, 1, 21, 40, 48, 64, 1, 2, { 255, 255, 255 } },            /* 2: Controller (Entwurf, Kanal 1) */
};

/* Velocity → Stufe: Umkehrung von deluge.brightness_map {0,15,23,…,119,126} */
uint32_t nm_level(uint32_t v) {
    if (v == 0u) return 0u;
    if (v <= 15u) return 1u;
    uint32_t z = 1u + (v - 15u + 4u) / 8u;
    return z > 15u ? 15u : z;
}
/* Stufe → Anteil 0…255: gleicher Faktor je Stufe (√2), damit auch Mitte/hell unterscheidbar bleiben (Nutzer 16.11.;
 * vorher 0,3,6,10,15,21,28,37,48,61,77,96,120,150,195,255 – oben zu kleine Spruenge) */
static const uint8_t GAMMA[16] = { 0, 2, 3, 4, 6, 8, 11, 16, 23, 32, 45, 64, 91, 128, 181, 255 };

#ifdef HOST_TEST
#error "nm.c: nur Emulator-Test (emu_norns.py)"
#endif

#define NM          ((volatile nm_t *)0x1FFFAFA0u)
#define MILLIS()    (*(volatile uint32_t *)0x20000D7Cu)
#define RAM_OK(p)   ((p) >= 0x1FFF0000u && (p) < 0x2003FF00u && ((p) & 3u) == 0u)
#define R32(a)      (*(volatile uint32_t *)(uintptr_t)(a))
#define HEAP_ALLOC(n) (((void *(*)(uint32_t))0x000030C1u)(n))
#define SET_PIXEL   ((void (*)(void *, uint32_t, uint32_t, uint32_t, uint32_t))0x00006CD5u)   /* Leds_setPixel */
#define ORIG_PAD    ((void (*)(uint32_t, uint32_t, uint32_t))0x0002A6B1u)                   /* Ui_onPad */
#define ORIG_BUTTON ((uint32_t (*)(uint32_t, uint32_t, uint32_t))0x0002A775u)
#define ORIG_MIDIIN ((void (*)(void *, void *))0x00008695u)                                /* FUN_00008694 */
#define MIDI_AVAIL  ((int (*)(void))0x0001247Du)
#define MIDI_READ   ((int (*)(int, uint8_t *))0x000124BDu)
#define USB_MALLOC  ((void *(*)(void))0x00011F21u)
#define USB_TX      ((void (*)(uint32_t, void *))0x00012B15u)
#define USB_TXCNT   ((uint32_t (*)(uint32_t))0x000129ADu)
#define USB_CONF    (*(volatile uint8_t *)0x20000D67u)
#define MTX_BUF     (*(volatile uint32_t *)0x20000A94u)   /* angefangenes MIDI-Sendepaket (Teensy) */
#define MTX_BUSY    (*(volatile uint8_t *)0x20000A91u)    /* sperrt usb_midi_flush_callback */
#define SYX_BUF     ((const volatile uint8_t *)0x20000A9Cu)
#define SYX_LEN     ((uint32_t)*(volatile uint8_t *)0x20000A9Au | (uint32_t)*(volatile uint8_t *)0x20000A9Bu << 8)
#define SEQ_PLAYING (*(volatile uint32_t *)0x1FFF9A04u)   /* granular.c GR_PLAYING (sl_transport) */

uint32_t sv_ui(void) __attribute__((weak));

static void nm_init(void) {
    volatile uint32_t *z = (volatile uint32_t *)NM;
    for (uint32_t i = 0; i < sizeof(nm_t) / 4u; i++) z[i] = 0;
    NM->magic = NM_MAGIC;
}
static volatile nm_t *nm(void) { if (NM->magic != NM_MAGIC) nm_init(); return NM; }
static const nm_layout_t *lay(void) { uint32_t m = NM->mode; return &LAYOUT[m < 3u ? m : 0u]; }
/* 055g: beim Start (sl_init): Heap-Zeiger aus dem letzten Lauf verwerfen (NM ueberlebt einen Software-Neustart) */
void nm_reset(void) { if (NM->magic == NM_MAGIC) { NM->x = 0; NM->page = 0; } }
int nm_active(void) { return NM->magic == NM_MAGIC && (NM->mode == 1u || NM->mode == 2u); }

static volatile nx_t *nx_get(void) {
    volatile nm_t *n = nm();
    volatile nx_t *x = (volatile nx_t *)n->x;
    if (x && RAM_OK((uint32_t)(uintptr_t)x) && x->magic == NX_MAGIC) return x;
    x = (volatile nx_t *)HEAP_ALLOC(sizeof(nx_t));
    if (!x) return 0;
    volatile uint32_t *z = (volatile uint32_t *)x;
    for (uint32_t i = 0; i < sizeof(nx_t) / 4u; i++) z[i] = 0;
    x->magic = NX_MAGIC;
    n->x = (uint32_t)(uintptr_t)x;
    return x;
}

/* ------------------------------------------------------------------ USB-MIDI senden
 * Nachbau des Schreibteils von UsbMidiOut_send 0x5D34 (Teensy usb_midi_write_packed): 16 Pakete je 64-Byte-Puffer,
 * Puffer +0 Laenge, +2 Index, Daten ab +8. Volle Puffer sofort senden, Rest holt usb_midi_flush_callback (SOF). */
static void tx_packed(uint32_t w) {
    volatile nm_t *n = NM;
    MTX_BUSY = 1;
    uint32_t b = MTX_BUF;
    if (!b) {
        if (!USB_CONF || USB_TXCNT(4u) >= 6u || !(b = (uint32_t)(uintptr_t)USB_MALLOC())) { MTX_BUSY = 0; n->drops++; return; }
        MTX_BUF = b; *(volatile uint16_t *)(b + 2u) = 0;
    }
    uint32_t i = *(volatile uint16_t *)(b + 2u);
    R32(b + 8u + 4u * i) = w;
    if (i + 1u < 16u) *(volatile uint16_t *)(b + 2u) = (uint16_t)(i + 1u);
    else { *(volatile uint16_t *)b = 0x40u; USB_TX(4u, (void *)(uintptr_t)b); MTX_BUF = 0; }
    MTX_BUSY = 0;
    n->n_tx++;
}
static void tx3(uint32_t st, uint32_t d1, uint32_t d2) {
    tx_packed((st >> 4) | st << 8 | (d1 & 0x7Fu) << 16 | (d2 & 0x7Fu) << 24);
}
static void tx_cc(uint32_t cc, uint32_t v) { tx3(0xB0u | lay()->ch, cc, v); }

/* SysEx in USB-MIDI-Pakete: CIN 4 je 3 Byte, Ende CIN 5/6/7 */
static void tx_sysex(const uint8_t *s, uint32_t len) {
    uint32_t i = 0;
    while (len - i > 3u) { tx_packed(0x4u | (uint32_t)s[i] << 8 | (uint32_t)s[i + 1] << 16 | (uint32_t)s[i + 2] << 24); i += 3u; }
    uint32_t r = len - i, w = 0x4u + r;
    for (uint32_t k = 0; k < r; k++) w |= (uint32_t)s[i + k] << (8u + 8u * k);
    tx_packed(w);
}

static void note_event(uint32_t kind, uint32_t a, uint32_t b) { NM->last = kind << 24 | (a & 0xFFu) << 16 | (b & 0xFFFFu); }

/* ------------------------------------------------------------------ Eingaben → MIDI */
static uint32_t rel(int d) { int v = 64 + d; return (uint32_t)(v < 1 ? 1 : v > 127 ? 127 : v); }

int nm_pad(uint32_t ui, uint32_t pad, uint32_t ev) {
    if (!nm_active()) return 0;
    NM->ui = ui;
    if (pad >= NPADS || ev > 1u) return 1;          /* gehalten (2): nichts */
    const nm_layout_t *l = lay();
    uint32_t row = pad / 20u, col = pad % 20u, on = ev == 0u;
    if (col < 16u) {
        uint32_t note = (7u - row) * 16u + col;
        tx3((on ? 0x90u : 0x80u) | l->ch, note, on ? 127u : 0u);
    } else tx_cc(l->aux_cc + row * 4u + (col - 16u), on ? 127u : 0u);
    note_event(1u, pad, on);
    return 1;
}

/* Tasten: 1 = verbraucht. 6 (Menu) verlaesst die Seite (wie Zurueck), Shift geht auch an die Firmware.
 * 16.11.: 7/8/9 (unter dem Display) = norns K1–K3, 7 also nicht mehr "Zurueck". */
int nm_button(uint32_t ui, uint32_t btn, uint32_t ev) {
    if (!nm_active()) return 0;
    NM->ui = ui;
    if (btn == 6u) {
        if (ev == 0u) { ORIG_BUTTON(ui, 7u, 0u); ORIG_BUTTON(ui, 7u, 1u); }
        return 1;
    }
    if (ev <= 1u && btn < 16u) { tx_cc(lay()->btn_cc + btn, ev == 0u ? 127u : 0u); note_event(2u, btn, ev == 0u); }
    return btn == 10u ? 0 : 1;
}

int nm_knob(uint32_t ui, uint32_t knob, int delta) {
    if (!nm_active()) return 0;
    NM->ui = ui;
    if (knob < 16u && delta) { tx_cc(lay()->knob_cc + knob, rel(delta)); note_event(3u, knob, (uint32_t)delta); }
    return 1;
}

int nm_touch(uint32_t ui, uint32_t knob, int ev) {
    if (!nm_active()) return 0;
    NM->ui = ui;
    if (knob < 16u && (ev == 0 || ev == 1)) {
        tx_cc(lay()->touch_cc + knob, ev == 0 ? 127u : 0u); note_event(4u, knob, ev == 0);
        volatile nx_t *x = (volatile nx_t *)NM->x;
        if (knob < NSLOT && x && x->magic == NX_MAGIC) {
            if (ev == 0) x->hl |= 1u << knob; else x->hl &= ~(1u << knob);
            x->n_disp++;
        }
    }
    return 1;
}

int nm_enc(uint32_t ui, int delta) {
    if (!nm_active()) return 0;
    if (RAM_OK(ui)) NM->ui = ui;
    if (delta) { tx_cc(lay()->enc_cc, rel(delta)); note_event(5u, 0u, (uint32_t)delta); }
    return 1;
}

/* UI-vtable 0xA0158 [0] (Original Ui_onPad 0x2A6B0) */
__attribute__((used, section(".text.entry_nmpad")))
void nm_pad_hook(uint32_t ui, uint32_t pad, uint32_t ev) {
    if (nm_pad(ui, pad, ev)) return;
    ORIG_PAD(ui, pad, ev);
}

/* ------------------------------------------------------------------ MIDI → LEDs */
static void set_dirty(volatile nx_t *x, uint32_t p) { x->dirty[p >> 5] |= 1u << (p & 31u); }

void nm_led(uint32_t pad, uint32_t r, uint32_t g, uint32_t b, uint32_t anim) {
    volatile nx_t *x = nx_get();
    if (!x || pad >= NPADS) return;
    uint32_t old = x->anim[pad];
    if (x->cur[pad][0] == r && x->cur[pad][1] == g && x->cur[pad][2] == b && old == anim) return;
    x->cur[pad][0] = (uint8_t)r; x->cur[pad][1] = (uint8_t)g; x->cur[pad][2] = (uint8_t)b; x->anim[pad] = (uint8_t)anim;
    if (old && !anim) x->anim_n--;
    if (!old && anim) x->anim_n++;
    set_dirty(x, pad);
}
static void led_level(uint32_t pad, uint32_t vel) {
    const nm_layout_t *l = lay();
    uint32_t g = GAMMA[nm_level(vel)];
    nm_led(pad, (l->rgb[0] * g + 127u) / 255u, (l->rgb[1] * g + 127u) / 255u, (l->rgb[2] * g + 127u) / 255u, 0u);
    NM->n_led++;
}

static const uint8_t IDENT[] = { 0xF0, 0x7E, 0x7F, 0x06, 0x02, 0x7D, 0x50, 0x00, 0x01, 0x00, 0x00, 0x03, 0x00, 0x00, 0xF7 };

static void copy_txt(volatile char *d, uint32_t max, const volatile uint8_t *s, uint32_t len) {
    uint32_t k = 0;
    for (uint32_t i = 0; i < len && k + 1u < max; i++) if (s[i] >= 0x20u && s[i] < 0x7Fu) d[k++] = (char)s[i];
    d[k] = 0;
}
static void clear_slots(volatile nx_t *x) {
    for (uint32_t k = 0; k < NSLOT; k++) { x->name[k][0] = 0; x->val[k][0] = 0; x->bar[k] = 0; }
    x->hl = 0;
}
/* Display-Befehl (ohne F0 7D 50 01 und F7): d[0] Befehl, d[1…] Daten */
void nm_display(const volatile uint8_t *d, uint32_t len) {
    volatile nx_t *x = nx_get();
    if (!x || len < 1u) return;
    uint32_t c = d[0], k = len > 1u ? d[1] : 0xFFu;
    if (c == 0x10u) { copy_txt(x->hdr, sizeof x->hdr, d + 1, len - 1u); x->view = 1; }
    else if (c == 0x15u) { copy_txt(x->page, sizeof x->page, d + 1, len - 1u); x->view = 1; }
    else if (c == 0x11u && k < NSLOT) { copy_txt(x->name[k], sizeof x->name[k], d + 2, len - 2u); x->view = 1; }
    else if (c == 0x12u && k < NSLOT && len >= 3u) { x->bar[k] = (uint8_t)(d[2] & 0x7Fu); copy_txt(x->val[k], sizeof x->val[k], d + 3, len - 3u); x->view = 1; }
    else if (c == 0x13u && k < NSLOT && len >= 3u) { if (d[2]) x->hl |= 1u << k; else x->hl &= ~(1u << k); }
    else if (c == 0x1Eu) clear_slots(x);
    else if (c == 0x1Fu && len >= 2u) x->view = d[1] ? 1u : 0u;
    else return;
    x->n_disp++;
}

static void on_sysex(void) {
    uint32_t n = SYX_LEN;
    const volatile uint8_t *s = SYX_BUF;
    if (n >= 6u && n <= 0x122u && s[0] == 0xF0u && s[1] == 0x7Du && s[2] == 0x50u && s[3] == 0x01u && s[n - 1u] == 0xF7u) {
        nm_display(s + 4, n - 5u);
        return;
    }
    if (n >= 6u && n <= 0x122u && s[0] == 0xF0u && s[1] == 0x7Eu && s[3] == 0x06u && s[4] == 0x01u && s[5] == 0xF7u) {
        uint8_t r[sizeof IDENT];
        for (uint32_t i = 0; i < sizeof IDENT; i++) r[i] = IDENT[i];
        r[8] = lay()->ident;
        tx_sysex(r, sizeof IDENT);
        NM->n_id++;
        note_event(7u, 0u, 0u);
    }
}

/* eine Nachricht von usb_midi_read: m[0] Typ (0x80…0xF0), m[1] Kanal 1…16, m[2] d1, m[3] d2 */
void nm_midi_msg(const uint8_t *m) {
    const nm_layout_t *l = lay();
    uint32_t t = m[0], ch = (uint32_t)m[1] - 1u, d1 = m[2], d2 = m[3];
    NM->n_rx++;
    if ((t == 0x90u || t == 0x80u) && ch == l->ch && d1 < 128u) {
        uint32_t row = 7u - d1 / 16u, col = d1 % 16u;
        led_level(row * 20u + col, t == 0x90u ? d2 : 0u);
        note_event(6u, d1, t == 0x90u ? d2 : 0u);
    } else if (t == 0xB0u && d1 >= l->aux_cc && d1 < l->aux_cc + 32u) {
        uint32_t k = d1 - l->aux_cc;
        led_level((k / 4u) * 20u + 16u + k % 4u, d2);
        note_event(6u, d1 | 0x80u, d2);
    } else if (t == 0xF0u) on_sysex();
}

/* vtable-Wort 0x9AF44 (Original FUN_00008694: eine Nachricht lesen → MidiIn_parseStatus). Im Modus: alles lesen,
 * selbst auswerten, der Firmware nichts geben (kein Clock, keine Noten an die Engines). */
__attribute__((used, section(".text.entry_nmmidi")))
void nm_midi_hook(void *self, void *msg) {
    if (!nm_active()) { ORIG_MIDIIN(self, msg); return; }
    uint8_t m[4];
    for (uint32_t k = 0; k < 256u && MIDI_AVAIL() > 0; k++)
        if (MIDI_READ(0, m)) nm_midi_msg(m);
}

/* ------------------------------------------------------------------ LEDs ausgeben */
/* aktuelle Farbe eines Pads aus dem LED-Puffer zuruecklesen (Leds_setPixel 0x6CD4: Typ 2 roh, sonst SPI-Bitmuster:
 * je Kanal 16 Byte, Byte j = Bit 8 − j, 7 = 1, 0x3F = 0; G bei +0, R bei +0x10, B bei +0x20, 0x30 je LED) */
static void read_pixel(uint32_t obj, uint32_t i, uint8_t *rgb) {
    if (*(volatile uint8_t *)obj == 2u) {
        for (uint32_t c = 0; c < 3u; c++) rgb[c] = *(volatile uint8_t *)(obj + 0x19u + 4u * i + c);
        return;
    }
    uint32_t buf = R32(obj + 8u);
    static const uint8_t OFS[3] = { 0x10, 0x00, 0x20 };
    for (uint32_t c = 0; c < 3u; c++) {
        uint32_t v = 0;
        if ((buf >= 0x1FFF0000u && buf < 0x20040000u) || (buf >= 0x70000000u && buf < 0x71000000u))   /* Puffer im SDRAM (0x70000000) */
            for (uint32_t j = 0; j < 9u; j++) v |= (uint32_t)(*(volatile uint8_t *)(buf + i * 0x30u + OFS[c] + j) == 7u) << (8u - j);
        rgb[c] = (uint8_t)(v > 255u ? 255u : v);
    }
}

static uint32_t anim_scale(uint32_t a, uint32_t now) {
    if (a == 1u) return (now / 250u) & 1u ? 0u : 255u;                    /* blinken 2 Hz */
    uint32_t p = now % 1000u; return p < 500u ? 40u + p * 215u / 500u : 40u + (1000u - p) * 215u / 500u;   /* pulsieren 1 Hz */
}

/* 16.11. Geraet: Leds_setPixel waehrend einer laufenden LED-DMA (Objekt-Byte 0 = 2, FUN_0000718c) legt den Wert nur in
 * den Zwischenspeicher +0x18 + 4·i; diese Werte gingen am Geraet verloren (jeder ~3. Befehl). Deshalb nur schreiben, wenn
 * keine Uebertragung laeuft; sonst bleiben die dirty-Bits stehen und der naechste Durchlauf der Hauptschleife schreibt. */
#define LED_BUSY(obj) (*(volatile uint8_t *)(uintptr_t)(obj) == 2u)
void nm_flush(void) {
    volatile nm_t *n = NM;
    volatile nx_t *x = (volatile nx_t *)n->x;
    uint32_t obj = n->led_obj;
    if (n->magic != NM_MAGIC || !x || x->magic != NX_MAGIC || !(obj >= 0x1FFF0000u && obj < 0x20040000u)) return;
    int act = nm_active();
    if (!act && !x->restore) return;
    uint32_t now = MILLIS();
    if (act && x->anim_n && now - x->t_anim >= 20u) {          /* Animation: betroffene Pads neu markieren */
        x->t_anim = now;
        for (uint32_t p = 0; p < NPADS; p++) if (x->anim[p]) set_dirty(x, p);
    }
    for (uint32_t w = 0; w < 5u; w++) {
        while (x->dirty[w]) {
            if (LED_BUSY(obj)) { x->n_defer++; return; }
            uint32_t bits = x->dirty[w], k = 0;
            while (!((bits >> k) & 1u)) k++;
            uint32_t p = w * 32u + k, r, g, b;
            if (act) {
                uint32_t a = x->anim[p], s = a ? anim_scale(a, now) : 255u;
                r = x->cur[p][0] * s / 255u; g = x->cur[p][1] * s / 255u; b = x->cur[p][2] * s / 255u;
            } else { r = x->fw[p][0]; g = x->fw[p][1]; b = x->fw[p][2]; }
            SET_PIXEL((void *)(uintptr_t)obj, LED_PAD0 + p, r, g, b);
            x->dirty[w] &= ~(1u << k);
        }
    }
    if (!act) x->restore = 0;
}

/* cb_pixel (cb.c): 1 = verbraucht. Merkt das LED-Objekt; im Modus gehen Firmware-Pad-LEDs in den Schatten. */
int nm_pixel(void *obj, uint32_t i, uint32_t r, uint32_t g, uint32_t b) {
    volatile nm_t *n = nm();
    uint32_t o = (uint32_t)(uintptr_t)obj;
    if (!n->led_obj) n->led_obj = o;
    if (o != n->led_obj || i >= LED_PAD0 + NPADS) return 0;
    volatile nx_t *x = (volatile nx_t *)n->x;
    if (!x || x->magic != NX_MAGIC) return 0;
    uint32_t p = i - LED_PAD0;
    if (!nm_active()) { if (x->restore) x->dirty[p >> 5] &= ~(1u << (p & 31u)); return 0; }   /* Firmware schreibt nach dem Verlassen selbst: ihr Wert gilt */
    x->fw[p][0] = (uint8_t)r; x->fw[p][1] = (uint8_t)g; x->fw[p][2] = (uint8_t)b;
    n->n_fw++;
    return 1;
}

/* ------------------------------------------------------------------ Modus an / aus */
void nm_enter(uint32_t mode) {
    volatile nm_t *n = nm();
    if (n->mode == mode) return;
    volatile nx_t *x = nx_get();
    if (!x) return;
    uint32_t obj = n->led_obj;
    for (uint32_t p = 0; p < NPADS; p++) {
        uint8_t c[3] = { 0, 0, 0 };
        if (obj >= 0x1FFF0000u && obj < 0x20040000u) read_pixel(obj, LED_PAD0 + p, c);
        x->fw[p][0] = c[0]; x->fw[p][1] = c[1]; x->fw[p][2] = c[2];
        x->cur[p][0] = x->cur[p][1] = x->cur[p][2] = 0; x->anim[p] = 0;
    }
    x->anim_n = 0; x->restore = 0; x->view = 0; x->hdr[0] = 0; x->page[0] = 0; clear_slots(x); x->n_disp++;
    for (uint32_t w = 0; w < 5u; w++) x->dirty[w] = 0xFFFFFFFFu;
    n->stopped = 0;
    uint32_t ui = n->ui;
    if (!RAM_OK(ui) && sv_ui) ui = sv_ui();
    if (SEQ_PLAYING == 1u && RAM_OK(ui)) {                 /* Play-Taste (8) wie von Hand: Sequencer anhalten 🔶 */
        ORIG_BUTTON(ui, 8u, 0u); ORIG_BUTTON(ui, 8u, 1u);
        n->stopped = 1;
    }
    n->mode = mode; n->t_enter = MILLIS(); n->n_enter++;
    tx_cc(NM_HELLO_CC, 127u);                              /* Host soll alles neu zeichnen (polyend_play.lua) */
    nm_flush();
}

void nm_leave(void) {
    volatile nm_t *n = nm();
    if (!nm_active()) return;
    n->mode = 0;
    volatile nx_t *x = (volatile nx_t *)n->x;
    uint32_t obj = n->led_obj;
    if (x && x->magic == NX_MAGIC && obj >= 0x1FFF0000u && obj < 0x20040000u) {
        for (uint32_t w = 0; w < 5u; w++) x->dirty[w] = 0xFFFFFFFFu;   /* Schatten zurueck, nur ausserhalb der LED-DMA (nm_flush) */
        x->restore = 1;
        nm_flush();
    }
}

/* ------------------------------------------------------------------ Menueseite "Norns Mode" (Technik wie lfo.c) */
#define MGR          0x1FFF42CCu
#define MGR_VT       0x0009AA1Cu
#define MENU_VT      0x000A97E0u
#define ITEM_VT      0x000A4928u
#define MENU_ADD     ((void *(*)(void *, void *, const char *, uint32_t, uint32_t))0x0003350Du)
#define CO_BEGIN()   ((void (*)(void))0x00000809u)()
#define CO_END()     ((void (*)(void))0x00000829u)()
#define CMD_DLSTART() ((void (*)(void))0x00000DD5u)()
#define CMD_TEXT(x, y, f, o, s) ((void (*)(uint32_t, int32_t, uint32_t, int32_t, const char *))0x00000C71u)((x), (y), (f), (o), (s))
#define DL_COLOR(c)  ((void (*)(uint32_t))0x00000971u)(c)
#define DL_V2F(x, y) ((void (*)(uint32_t, uint32_t))0x00000991u)((x), (y))
#define DL_BEGIN(p)  ((void (*)(uint32_t))0x00000B9Du)(p)
#define DL_END()     ((void (*)(void))0x00000BBDu)()
#define DL_POINTSZ(w) ((void (*)(uint32_t))0x00000B05u)(w)
#define DL_LINEW(w)  ((void (*)(uint32_t))0x00000B25u)(w)
#define P_POINTS 2u
#define P_LINES 3u
#define OPT_CENTER  0x600
#define FONT_NAME   26u           /* ROM-Font klein (wie boot.c) */
#define FONT_VAL    27u           /* ROM-Font klein-mittel (16.11. Geraet: 28 zu breit fuer 64 px) */
#define DL_SCXY(x, y) ((void (*)(uint32_t, uint32_t))0x00000B45u)((x), (y))
#define DL_SCSZ(w, h) ((void (*)(uint32_t, uint32_t))0x00000B71u)((w), (h))
#define OPT_CENTERX 0x200
#define OPT_CENTERY 0x400
#define OPT_RIGHTX  0x800
#define NP_FRAME_MS 40u

typedef struct {
    uint32_t obj[16];           /* 00 Widget-Objekt (+0 vptr) */
    uint32_t vt[10];            /* 40 */
    uint32_t magic;             /* 68 */
    uint32_t slot;              /* 6C */
    uint32_t shown;             /* 70 */
    uint32_t list;              /* 74 */
    uint32_t t_draw;            /* 78 */
    uint32_t key;               /* 7C Inhalt beim letzten Zeichnen */
    uint32_t frames;            /* 80 */
} np_t;
static const char NM_PAGE[] = "Norns Mode";

static uint32_t mgr_call(uint32_t off, uint32_t a) {
    const uint32_t *vt = (const uint32_t *)R32(MGR);
    return ((uint32_t (*)(uint32_t, uint32_t))vt[off / 4u])(MGR, a);
}
static void np_build(void *menu, void *parent) { (void)menu; (void)parent; }

void nm_menu_add(void *parent) {
    void *it = HEAP_ALLOC(0x5Cu);
    if (it) MENU_ADD(it, parent, NM_PAGE, (uint32_t)(uintptr_t)np_build | 1u, 0u);
}

static int is_nm_node(uint32_t n) {
    if (!RAM_OK(n) || R32(n) != ITEM_VT || *(volatile uint8_t *)(n + 8u) != 0u) return 0;
    const char *s = (const char *)R32(n + 0x10u);
    if (s == NM_PAGE) return 1;
    uint32_t a = (uint32_t)(uintptr_t)s;
    if (a < 0x1000u || a >= 0x20040000u) return 0;
    for (uint32_t i = 0; i < sizeof NM_PAGE; i++) if (s[i] != NM_PAGE[i]) return 0;
    return 1;
}

static char *put_u(char *b, uint32_t v) {
    char t[10]; uint32_t k = 0;
    do { t[k++] = (char)('0' + v % 10u); v /= 10u; } while (v && k < 10u);
    while (k) *b++ = t[--k];
    return b;
}
static char *put_s(char *b, const char *s) { while (*s) *b++ = *s++; return b; }
static char *put_d(char *b, int32_t v) { if (v < 0) { *b++ = '-'; v = -v; } else *b++ = '+'; return put_u(b, (uint32_t)v); }

static void last_text(char *b, uint32_t last) {
    uint32_t k = last >> 24, a = (last >> 16) & 0xFFu, v = last & 0xFFFFu;
    int32_t d = (int32_t)(int16_t)v;
    switch (k) {
    case 1: b = put_s(b, a % 20u < 16u ? "Pad " : "Side "); b = put_u(b, a / 20u + 1u); *b++ = '/'; b = put_u(b, a % 20u + 1u); b = put_s(b, v ? " on" : " off"); break;
    case 2: b = put_s(b, "Button "); b = put_u(b, a); b = put_s(b, v ? " on" : " off"); break;
    case 3: b = put_s(b, "Knob "); b = put_u(b, a + 1u); *b++ = ' '; b = put_d(b, d); break;
    case 4: b = put_s(b, "Touch "); b = put_u(b, a + 1u); b = put_s(b, v ? " on" : " off"); break;
    case 5: b = put_s(b, "Encoder "); b = put_d(b, d); break;
    case 6: b = put_s(b, a & 0x80u ? "LED cc " : "LED note "); b = put_u(b, a & 0x7Fu); b = put_s(b, " = "); b = put_u(b, v); break;
    case 7: b = put_s(b, "Identity sent"); break;
    default: b = put_s(b, "Waiting for norns"); break;
    }
    *b = 0;
}

/* Parameterseite: 3 Reihen × 5 wie die Knobs; je Platz Name (klein, grau), Wert (weiss), Balken. Hervorgehoben
 * (Touch): Name weiss, Balken gelb wie der Play-Marker. Unten Kopfzeile des Mods: Skript links, Seite rechts. */
#define PY0  34u
#define PH   56u
#define PW   64u
static void draw_params(volatile nx_t *x) {
    for (uint32_t k = 0; k < NSLOT; k++) {
        uint32_t x0 = (k % 5u) * PW, y0 = PY0 + (k / 5u) * PH, cx = x0 + PW / 2u, on = (x->hl >> k) & 1u;
        if (!x->name[k][0] && !x->val[k][0]) continue;
        DL_SCXY(x0 + 1u, y0); DL_SCSZ(PW - 2u, PH);               /* 16.11. Geraet: Texte liefen ins Nachbarfeld */
        DL_COLOR(on ? 0xFFFFFFu : 0x8C8C8Cu);
        CMD_TEXT(cx, (int32_t)(y0 + 8u), FONT_NAME, OPT_CENTER, (const char *)x->name[k]);
        DL_COLOR(0xFFFFFFu);
        CMD_TEXT(cx, (int32_t)(y0 + 26u), FONT_VAL, OPT_CENTER, (const char *)x->val[k]);
        uint32_t b0 = x0 + 8u, b1 = x0 + PW - 8u, bf = b0 + (b1 - b0) * x->bar[k] / 127u, by = y0 + 44u;
        DL_LINEW(16u * 2u);
        DL_COLOR(0x2A2A2Au); DL_BEGIN(P_LINES); DL_V2F(b0, by); DL_V2F(b1, by); DL_END();
        if (bf > b0) { DL_COLOR(on ? 0xFFD400u : 0x3D5A85u); DL_BEGIN(P_LINES); DL_V2F(b0, by); DL_V2F(bf, by); DL_END(); }
    }
    DL_SCXY(0u, 0u); DL_SCSZ(2048u, 2048u);
    DL_COLOR(0x8C8C8Cu);
    CMD_TEXT(8u, 208, FONT_NAME, OPT_CENTERY, (const char *)x->hdr);
    CMD_TEXT(312u, 208, FONT_NAME, OPT_CENTERY | OPT_RIGHTX, (const char *)x->page);
}

/* Gitter wie auf den Pads (16×8 + Funktionsspalten), darunter Status */
#define GX0 22u
#define GY0 44u
#define CELL 14u
static uint32_t np_draw(void *self) {
    (void)self;
    volatile nm_t *n = NM;
    volatile np_t *p = (volatile np_t *)n->page;
    volatile nx_t *x = (volatile nx_t *)n->x;
    if (n->magic != NM_MAGIC || !p) return 0;
    uint32_t f0 = ((const uint16_t *)0x0009A924u)[4];
    p->frames++;
    CO_BEGIN(); CMD_DLSTART();
    if (x && x->magic == NX_MAGIC && x->view) { draw_params(x); CO_END(); return 0; }
    DL_POINTSZ(16u * 5u); DL_BEGIN(P_POINTS);
    for (uint32_t pad = 0; pad < NPADS; pad++) {
        uint32_t row = pad / 20u, col = pad % 20u;
        uint32_t cx = GX0 + col * CELL + (col >= 16u ? 8u : 0u), cy = GY0 + row * CELL;
        uint32_t r = 0, g = 0, b = 0;
        if (x && x->magic == NX_MAGIC) { r = x->cur[pad][0]; g = x->cur[pad][1]; b = x->cur[pad][2]; }
        if (r < 0x22u && g < 0x22u && b < 0x22u) { r = g = b = col >= 16u ? 0x2Au : 0x22u; }   /* aus: dezent sichtbar */
        DL_COLOR(r << 16 | g << 8 | b);
        DL_V2F(cx, cy);
    }
    DL_END();
    char t[40];
    last_text(t, n->last);
    DL_COLOR(0xFFFFFFu);
    CMD_TEXT(GX0 - 6u, 176, f0, OPT_CENTERY, t);
    char s[40], *e = s;
    e = put_s(e, "In "); e = put_u(e, n->n_rx); e = put_s(e, "  Out "); e = put_u(e, n->n_tx); *e = 0;
    DL_COLOR(0x8C8C8Cu);
    CMD_TEXT(300u, 176, f0, OPT_CENTERY | OPT_RIGHTX, s);
    CMD_TEXT(GX0 - 6u, 206, f0, OPT_CENTERY, n->mode == 2u ? "MIDI ch 1" : "Grid on MIDI ch 16");
    CMD_TEXT(300u, 206, f0, OPT_CENTERY | OPT_RIGHTX, "Menu: exit");
    CO_END();
    return 0;
}
static uint32_t np_nop(void *self) { (void)self; return 0; }

static volatile np_t *np_get(void) {
    volatile nm_t *n = nm();
    volatile np_t *p = (volatile np_t *)n->page;
    if (p && p->magic == NP_MAGIC) return p;
    p = (volatile np_t *)HEAP_ALLOC(sizeof(np_t));
    if (!p) return 0;
    for (uint32_t i = 0; i < sizeof(np_t) / 4u; i++) ((volatile uint32_t *)p)[i] = 0;
    for (uint32_t i = 0; i < 10u; i++) p->vt[i] = (uint32_t)(uintptr_t)np_nop | 1u;
    p->vt[0] = (uint32_t)(uintptr_t)np_draw | 1u;
    p->vt[1] = 0x0000877Du; p->vt[2] = 0x00008751u;      /* wie tapw.c / lfo.c */
    p->obj[0] = (uint32_t)(uintptr_t)&p->vt[0];
    p->obj[13] = 13u;
    p->slot = 0xFFFFFFFFu; p->list = 0xFFFFFFFFu;
    p->magic = NP_MAGIC;
    n->page = (uint32_t)(uintptr_t)p;
    return p;
}

static uint32_t np_slot(volatile np_t *p) {
    uint32_t me = (uint32_t)(uintptr_t)&p->obj[0], arr = R32(MGR + 8u);
    if (!RAM_OK(arr)) return 0xFFFFFFFFu;
    if (p->slot < 50u && ((volatile uint32_t *)arr)[p->slot] == me) return p->slot;
    for (uint32_t k = 0; k < 50u; k++)
        if (((volatile uint32_t *)arr)[k] == 0u) { ((volatile uint32_t *)arr)[k] = me; p->slot = k; return k; }
    return 0xFFFFFFFFu;
}
static int slot_visible(uint32_t k) {
    uint32_t arr = R32(MGR + 8u);
    if (!RAM_OK(arr) || k >= 50u) return 0;
    uint32_t o = ((volatile uint32_t *)arr)[k];
    return RAM_OK(o) && (R32(o + 0xCu) & 1u);
}

static uint32_t content_key(void) {
    volatile nm_t *n = NM;
    volatile nx_t *x = (volatile nx_t *)n->x;
    uint32_t d = (x && x->magic == NX_MAGIC) ? x->n_disp * 7919u + x->view : 0u;
    return n->n_rx * 2654435761u ^ n->n_tx * 40503u ^ n->last ^ n->n_led * 97u ^ n->mode ^ d;
}

/* scr = offener Menue-Bildschirm oder 0: Seite zeigen/verbergen, Modus an/aus */
void nm_page_sync(uint32_t scr) {
    volatile nm_t *n = nm();
    int open = RAM_OK(scr) && R32(scr) == MENU_VT && is_nm_node(R32(scr + 0x2Cu));
    if (open && !nm_active()) nm_enter(1u);
    if (!open && nm_active()) nm_leave();
    if (R32(MGR) != MGR_VT) return;
    volatile np_t *p = n->page ? (volatile np_t *)n->page : 0;
    if (p && p->magic != NP_MAGIC) p = 0;
    if (!open) {
        if (p && p->shown) {
            if (p->slot < 50u) { mgr_call(0x28u, p->slot); mgr_call(0x08u, p->slot); }
            /* Menue noch offen (eine Ebene hoch): Liste auf ihrem alten Platz wieder zeigen */
            if (RAM_OK(scr) && R32(scr) == MENU_VT && p->list < 50u && R32(scr + 0x3Cu) == p->list) mgr_call(0x24u, p->list);
            p->shown = 0; p->list = 0xFFFFFFFFu;
            mgr_call(0x0Cu, 0);
        }
        return;
    }
    if (!p && !(p = np_get())) return;
    uint32_t k = np_slot(p);
    if (k >= 50u) return;
    uint32_t list = R32(scr + 0x3Cu), changed = 0;
    if (list < 50u && list != k && slot_visible(list)) { mgr_call(0x28u, list); p->list = list; changed = 1; }
    if (!p->shown) { mgr_call(0x24u, k); p->shown = 1; changed = 1; }
    uint32_t now = MILLIS(), key = content_key();
    if (changed || (key != p->key && now - p->t_draw >= NP_FRAME_MS)) {
        p->t_draw = now; p->key = key;
        mgr_call(0x08u, k);
        mgr_call(0x0Cu, 0);
    }
}

/* Hauptschleife (sl_poll): Seite suchen, LEDs ausgeben */
void nm_poll(void) {
    uint32_t ui = sv_ui ? sv_ui() : 0u, scr = 0;
    if (RAM_OK(ui)) {
        uint32_t m = R32(ui + 8u);
        if (RAM_OK(m)) scr = R32(m + 0x2FCu);
        if (NM->magic == NM_MAGIC && !RAM_OK(NM->ui)) NM->ui = ui;
    }
    nm_page_sync(scr);
    nm_flush();
}

/* Menue-Bildschirm vtable 0xA97E0 +0x2C (Wort 0xA980C, Original FUN_00043ddc: Taste 0 → "Back", sonst 0 →
 * Footer_buttonLabel): auf unserer Seite beschriften wir die drei Tasten unter dem Display als norns-Tasten. */
#define ORIG_FOOT ((const char *(*)(uint32_t, uint32_t))0x00043DDDu)
__attribute__((used, section(".text.entry_nmfoot")))
const char *nm_footer_hook(uint32_t scr, uint32_t idx) {
    if (idx < 3u && nm_active() && RAM_OK(scr) && is_nm_node(R32(scr + 0x2Cu))) return idx == 0u ? "K1" : idx == 1u ? "K2" : "K3";
    return ORIG_FOOT(scr, idx);
}
