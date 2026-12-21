/* 0.3 (15.12.2026) F22 – Audio-Last dauerhaft in der Kopfzeile. Polyend Play Rev A, Firmware 1.6.0.
 *
 * Messung (Firmware, ✅ am Gerät gelesen 14.12.): audio_callback 0xBA18 misst jeden Audioblock (128 Frames = 2902 µs) mit
 * micros (0x139A8): 0x1FFF43BC letzte Dauer, 0x1FFF43C0 Summe, 0x1FFF43C4 Anzahl, 0x1FFF43CC Maximum (seit dem Start).
 * Hier: alle 500 ms Mittelwert = ΔSumme/ΔAnzahl, Spitze = Maximum des Fensters (danach 0x1FFF43CC auf 0).
 *
 * Anzeige (Nutzer 15.12., nach Gerätetest: Zahl + Spitze zu nervoes): nur ein Balken 48 px in der Mitte der Kopfzeile, gleitender
 * Mittelwert (~4 s), leer bis 40 %, voll bei 100 %; neu gezeichnet hoechstens 1×/s und nur bei anderer Pixelzahl.
 * Fuellung dunkelgrau, ab 70 % Bernstein, ab 85 % rot (Balken der Kopfzeile ist weiss).
 * Ort: Kopfzeilen-Balken der Firmware (Text-Widget-Klasse 0x9B510, Flags 0x6000, y −6, Breite 316). Unser Widget läge im Stapel
 * UNTER dem Balken (gezeichnet wird von Platz 49 nach 0) – darum bekommt der Balken eine eigene vtable (Flash, hier): vt[0] zeichnet
 * den Balken wie das Original, dann die Anzeige; die Kopfzeilen-Texte (Plätze darunter) liegen weiter obenauf. Mitte der Kopfzeile ist frei
 * (hdr.c). Zustand cm_t bei 0x1FFFAFE0 (frei zwischen nm_t …AFDF und usbup 0x1FFFB000), Einstellung on/saved/seen (usbmenu.c).
 *
 * 15.12.: Zeitmessung der Hauptschleife (Ruckeln-Diagnose, per PEEK lesbar): sv_x_t.pf_* (Heap).
 */
#include <stdint.h>
#include "slview.h"
#include "cpu.h"

#define F(a, T) ((T)(a))
#define CO_BEGIN()      F(0x00000809u, void (*)(void))()
#define CO_END()        F(0x00000829u, void (*)(void))()
#define CMD_DLSTART()   F(0x00000DD5u, void (*)(void))()
#define CMD_TEXT(x, y, f, o, s) F(0x00000C71u, void (*)(uint32_t, int32_t, uint32_t, int32_t, const char *))((x), (y), (f), (o), (s))
#define DL_COLOR(c)     F(0x00000971u, void (*)(uint32_t))(c)
#define DL_V2F(x, y)    F(0x00000991u, void (*)(uint32_t, uint32_t))((x), (y))
#define DL_BEGIN(p)     F(0x00000B9Du, void (*)(uint32_t))(p)
#define DL_END()        F(0x00000BBDu, void (*)(void))()
#define DL_LINEW(w)     F(0x00000B25u, void (*)(uint32_t))(w)
#define MICROS()        ((uint32_t)F(0x000139A9u, uint64_t (*)(void))())
#define MILLIS()        (*(const volatile uint32_t *)0x20000D7Cu)
#define MGR             0x1FFF42CCu
#define RAM_OK(p)       ((p) >= 0x1FFF0000u && (p) < 0x2003FF00u && ((p) & 3u) == 0u)
#define OPT_CENTERY     0x400
#define OPT_RIGHTX      0x800
#define A_SUM           (*(const volatile uint32_t *)0x1FFF43C0u)
#define A_CNT           (*(const volatile uint32_t *)0x1FFF43C4u)
#define A_MAX           (*(volatile int32_t *)0x1FFF43CCu)
#define BLOCK_US        2902u                   /* 128 / 44100 Hz */
#define TXT_VT          0x0009B510u             /* Text-/Balken-Widget der Firmware */
#define ORIG_DRAW       0x0000B449u
#define CM_BW           48u                     /* Balkenbreite (px), Mitte der Kopfzeile */
#define CM_LO           40u                     /* Balken leer bis 40 % (Grundlast), voll bei 100 % */

static int is_bar(const volatile int32_t *w) {   /* Kopfzeilen-Balken: +0x0C Flags, +0x1C x, +0x20 y, +0x24 Breite */
    uint32_t fl = (uint32_t)w[3];
    return (fl & 0x6000u) == 0x6000u && w[7] <= 4 && w[8] <= 0 && w[9] >= 300;
}

static uint32_t cm_draw(void *self);
/* vtable 0x9B510 (10 Einträge, aus firmware.bin) mit eigenem vt[0] */
static const uint32_t CM_VT[10] = { (uint32_t)(uintptr_t)cm_draw, 0x0000B979u, 0x0000B94Du, 0x0000B3E1u, 0x0000B429u, 0x0000B42Du, 0x0000B431u, 0x0000B435u, 0x0000B3DDu, 0x0000B439u };
static const uint32_t *cm_vt(void) { return CM_VT; }

static uint32_t cm_draw(void *self) {
    /* 15.12. (Emulator): jedes Widget beginnt seine eigene Liste (Cmd_dlStart) – Original + zweite Liste hiesse Balken weg.
     * Darum hier der Balken wie WText_draw 0xB448 (Flags 0x2000/0x4000: 6 px eingerückt, Radius 6, Farbe Stil+4), dann die Anzeige. */
    volatile cm_t *c = CM;
    const volatile int32_t *w = (const volatile int32_t *)self;
    uint32_t fl = (uint32_t)w[3], sty = (uint32_t)w[12];
    if (c->magic != CM_MAGIC || !c->on || !is_bar(w) || (fl & 0x8000u) || !RAM_OK(sty)) return F(ORIG_DRAW, uint32_t (*)(void *))(self);
    int32_t x = w[7], y = w[8], ww = w[9], hh = w[10];
    if (fl & 0x4000u) { x += 6; y += 6; ww -= 12; hh -= 12; }
    CO_BEGIN(); CMD_DLSTART();
    DL_COLOR(*(const volatile uint32_t *)(sty + 4u)); DL_LINEW((fl & 0x4000u) ? 0x60u : 0x10u); DL_BEGIN(9u);
    DL_V2F((uint32_t)x, (uint32_t)y); DL_V2F((uint32_t)(x + ww), (uint32_t)(y + hh)); DL_END();
    if (c->disp & 0xFFu) {                               /* 15.12. (Nutzer): nur ein ruhiger Balken, ohne „CPU“ und Zahl */
        uint32_t px = (c->disp & 0xFFu) - 1u, lv = (c->disp >> 8) & 3u;
        const uint32_t bx = 136u, bw = CM_BW, y0 = 7u, y1 = 11u;
        DL_LINEW(16u); DL_BEGIN(9u);
        DL_COLOR(0xD0D0D0u); DL_V2F(bx, y0); DL_V2F(bx + bw, y1);
        if (px) { DL_COLOR(lv == 2u ? 0xE00000u : lv == 1u ? 0xC08000u : 0x404040u); DL_V2F(bx, y0); DL_V2F(bx + px, y1); }
        DL_END();
    }
    CO_END();
    return 0;
}

static uint32_t mgr_call(uint32_t off, uint32_t a) {
    const uint32_t *vt = (const uint32_t *)(*(const uint32_t *)MGR);
    return ((uint32_t (*)(uint32_t, uint32_t))vt[off / 4u])(MGR, a);
}

/* Hauptschleife (loop_ext): messen, Balken mit eigener vtable versehen, bei neuer Zahl neu zeichnen */
void cm_poll(void) {
    volatile cm_t *c = CM;
    uint32_t us = MICROS();
    sv_x_t *x = sv_xget(0);
    if (x) {                                             /* Diagnose: Zeit seit dem Ende des letzten loop_ext (Firmware + Zeichnen) */
        uint32_t fw = us - x->pf_end;
        x->pf_cur = x->pf_end ? fw : 0u;
        if (x->pf_end && fw > x->pf_fw) x->pf_fw = fw;
        x->pf_n++;
    }
    if (c->magic != CM_MAGIC) return;
    if (*(const volatile uint32_t *)MGR != 0x0009AA1Cu || *(const volatile uint32_t *)(MGR + 4u) != 1u) return;
    uint32_t now = MILLIS();
    if (now - c->t_win >= 500u) {
        uint32_t s = A_SUM, n = A_CNT, ds = s - c->a_sum, dn = n - c->a_cnt;
        int32_t mx = A_MAX; A_MAX = 0;
        uint32_t avg = dn ? (ds * 10u / dn * 10u + BLOCK_US / 2u) / BLOCK_US : 0u;
        uint32_t pk = mx > 0 ? ((uint32_t)mx * 100u + BLOCK_US / 2u) / BLOCK_US : avg;
        if (pk > 255u) pk = 255u;
        if (avg > 255u) avg = 255u;
        uint32_t first = c->t_win == 0u;
        c->a_sum = s; c->a_cnt = n; c->t_win = now;
        /* 15.12. (Nutzer: zu nervoes): gleitender Mittelwert (×16, ~4 s), Balken 40…100 %, neu zeichnen hoechstens 1×/s */
        uint32_t e = c->disp >> 16;
        e = (first || !e) ? avg * 16u : (e * 7u + avg * 16u) / 8u;
        uint32_t ea = e / 16u, px = ea <= CM_LO ? 0u : ea >= 100u ? CM_BW : (ea - CM_LO) * CM_BW / (100u - CM_LO);
        uint32_t lv = ea >= 85u ? 2u : ea >= 70u ? 1u : 0u;
        uint32_t lo = first ? 0u : (px + 1u) | lv << 8;
        (void)pk;
        uint32_t tog = (c->disp >> 15) & 1u;             /* nur jedes 2. Fenster (1 s) darf sich die Anzeige aendern */
        if ((c->disp & 0x7FFFu) && tog) lo = c->disp & 0x7FFFu;
        uint32_t redraw = lo != (c->disp & 0x7FFFu);
        c->disp = lo | (tog ^ 1u) << 15 | e << 16;
        if (x) {
            uint32_t q = x->pf_wmax / 100u, dn = x->pf_dn, rq = x->pf_rq;
            x->pf_ring[x->pf_ri & 15u] = (q > 0xFFFFu ? 0xFFFFu : q) | (dn > 255u ? 255u : dn) << 16 | (rq > 255u ? 255u : rq) << 24;
            x->pf_ri++; x->pf_wmax = 0;
        }
        if (x) { x->pf_fws = x->pf_fw; x->pf_exs = x->pf_ex; x->pf_ns = x->pf_n; x->pf_fw = 0; x->pf_ex = 0; x->pf_n = 0;
                    x->pf_dns = x->pf_dn; x->pf_dmaxs = x->pf_dmax; x->pf_rqs = x->pf_rq; x->pf_dn = 0; x->pf_dmax = 0; x->pf_rq = 0; }
        if (redraw) {
            uint32_t arr = *(const volatile uint32_t *)(MGR + 8u);
            if (c->on && RAM_OK(arr)) for (uint32_t k = 0; k < 32u; k++) {
                uint32_t o = ((volatile uint32_t *)arr)[k];
                if (RAM_OK(o) && *(const volatile uint32_t *)o == (uint32_t)(uintptr_t)cm_vt() && ((const volatile uint32_t *)o)[3] & 1u) {
                    mgr_call(0x08u, k); mgr_call(0x0Cu, 0);
                    break;
                }
            }
        }
    }
    uint32_t arr = *(const volatile uint32_t *)(MGR + 8u);
    if (!RAM_OK(arr)) return;
    for (uint32_t k = 0; k < 32u; k++) {                 /* Seitenwechsel legt neue Balken an → jede Schleife nachsehen (billig) */
        uint32_t o = ((volatile uint32_t *)arr)[k];
        if (!RAM_OK(o)) continue;
        volatile uint32_t *w = (volatile uint32_t *)(uintptr_t)o;
        if (c->on && w[0] == TXT_VT && is_bar((const volatile int32_t *)w)) w[0] = (uint32_t)(uintptr_t)cm_vt();
        else if (!c->on && w[0] == (uint32_t)(uintptr_t)cm_vt()) { w[0] = TXT_VT; mgr_call(0x08u, k); mgr_call(0x0Cu, 0); }
    }
}

/* Ende von loop_ext: eigene Arbeit messen */
void cm_end(uint32_t t0) {
    sv_x_t *x = sv_xget(0);
    if (!x) return;
    uint32_t us = MICROS(), ex = us - t0;
    if (ex > x->pf_ex) x->pf_ex = ex;
    if (x->pf_cur) {                                     /* 15.12. (2): ganze Schleife = Firmware-Teil + eigener Teil */
        uint32_t tot = x->pf_cur + ex;
        if (tot > x->pf_wmax) x->pf_wmax = tot;
        if (tot > 30000u) x->pf_g30++;
        if (tot > 100000u) x->pf_g100++;
    }
    x->pf_end = us;
}
uint32_t cm_micros(void) { return MICROS(); }
