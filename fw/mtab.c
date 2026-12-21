/* 0.3 (15.12.2026) F10 – Hauptmenü im Reiter-Stil wie Master FX | LFO (lfo.c 055d). Polyend Play Rev A, Firmware 1.6.0.
 *
 * Reiter: Menu (Wurzel 0x20001EBC: File, Samples, Scales, MIDI, Settings) · Engines (sl_build) · USB (um_build) ·
 * envyu (env_build: Color Mode, Keep Selection, Multi LFO, CPU Meter, Norns Mode, About).
 * Die drei hinteren Reiter sind eigene Knoten ohne Eintrag in einer Liste (MenuItem_ctor mit item == parent, wie die LFO-Seite).
 * Mit gültigem ext stehen sie nicht mehr in der Wurzel-Liste (um_menu_hook, usbmenu.c); ohne ext bleibt die alte Liste.
 * Bedienung: Taste links oben = Reiter davor, links unten = Reiter danach (nur auf der obersten Ebene eines Reiters);
 * Back auf Engines/USB/envyu = Menü zu (wie Back in der Wurzel). Darunter (Untermenüs) alles wie bisher.
 * Zeichnen: eigenes Widget (wie tapw.c/lfo.c), Band links wie band_draw (lfo.c), Firmware-Liste rückt um MT_W nach rechts.
 * RAM: Zeiger auf den Heap-Zustand bei 0x1FFFB86C (frei zwischen cb_t …B86B und tw_t 0x1FFFB870).
 */
#include <stdint.h>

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
#define HEAP_ALLOC(n)   F(0x000030C1u, void *(*)(uint32_t))(n)
#define MENU_ADD(it, par, nm, fn, adj) F(0x0003350Du, void *(*)(void *, void *, const char *, uint32_t, uint32_t))((it), (par), (nm), (fn), (adj))
#define MENU_OPEN(ctl, n) F(0x00032D71u, void (*)(uint32_t, uint32_t))((ctl), (n))
#define MENU_CLOSE(ctl) F(0x00032DBDu, void (*)(uint32_t))(ctl)
#define R32(a)          (*(volatile uint32_t *)(uintptr_t)(a))
#define MGR             0x1FFF42CCu
#define MGR_VT          0x0009AA1Cu
#define MENU_VT         0x000A97E0u
#define ITEM_VT         0x000A4928u
#define ROOT            0x20001EBCu
#define RAM_OK(p)       ((p) >= 0x1FFF0000u && (p) < 0x2003FF00u && ((p) & 3u) == 0u)
#define OPT_CENTER      0x600
#define MT_PTR          (*(volatile uint32_t *)0x1FFFB86Cu)
#define MT_MAGIC        0x4D544142u
#define MT_N            4u
#define MT_W            32u           /* Liste beginnt hier (wie Master FX, lfo.c TB_W) */
#define MT_CY           118
#define MT_X            13u
#define C_FOC           0xFFD400u

void sl_build(void *menu, void *parent);       /* slicer.c */
void um_build(void *menu, void *parent);       /* usbmenu.c */
void env_build(void *menu, void *parent);      /* usbmenu.c */
uint32_t sv_ui(void) __attribute__((weak));    /* slview.c */

typedef struct {
    uint32_t obj[16];           /* 00 Widget-Objekt */
    uint32_t vt[10];            /* 40 */
    uint32_t magic, slot, shown, cur;   /* 68 */
    uint32_t node[MT_N];        /* 78 0 = Wurzel, 1…3 eigene Knoten */
    uint32_t l_obj, l_slot, l_x, l_w;   /* 88 verschobenes Listen-Widget */
    uint32_t key_own;           /* 98 verbrauchte Tasten (Loslassen auch verbrauchen) */
} mt_t;
static const char *const MT_NAME[MT_N] = { "Menu", "Engines", "USB", "envyu" };
static const char NM_ENG[] = "Engines", NM_USB[] = "USB Audio", NM_ENV[] = "envyu Settings";

static uint32_t mgr_call(uint32_t off, uint32_t a) {
    const uint32_t *vt = (const uint32_t *)R32(MGR);
    return ((uint32_t (*)(uint32_t, uint32_t))vt[off / 4u])(MGR, a);
}
static volatile mt_t *mt(void) {
    uint32_t p = MT_PTR;
    return (RAM_OK(p) && R32(p + 0x68u) == MT_MAGIC) ? (volatile mt_t *)(uintptr_t)p : 0;
}
static uint32_t slen(const char *s) { uint32_t n = 0; while (s[n]) n++; return n; }

static uint32_t mt_draw(void *self) {
    (void)self;
    volatile mt_t *m = mt();
    CO_BEGIN(); CMD_DLSTART();
    if (m) {
        uint32_t cur = m->cur < MT_N ? m->cur : 0u;
        for (uint32_t i = 0; i < MT_N; i++) {            /* Band wie lfo.c band_draw: Mitte aktiv, oben/unten Nachbarn */
            int32_t d = (int32_t)i - (int32_t)cur;
            if (d < -1 || d > 1) continue;
            uint32_t big = d == 0, font = big ? 27u : 26u, lh = big ? 15u : 12u, n = slen(MT_NAME[i]);
            /* Abstand nach Namenslaenge (Engines = 7 Zeichen): halbe Hoehe aktiv + halbe Hoehe Nachbar + 10 px */
            int32_t off = (int32_t)(15u * slen(MT_NAME[cur]) + 12u * n) / 2 + 10;
            int32_t y = MT_CY + d * off;
            DL_COLOR(big ? 0xFFFFFFu : 0x737373u);
            int32_t yt = y - (int32_t)(lh * (n - 1u)) / 2;
            for (uint32_t j = 0; j < n; j++) { char ch[2] = { MT_NAME[i][j], 0 }; CMD_TEXT(MT_X, yt + (int32_t)(j * lh), font, OPT_CENTER, ch); }
        }
        int32_t h = (int32_t)(15u * slen(MT_NAME[cur])) + 8, y0 = MT_CY - h / 2, y1 = MT_CY + h / 2;
        DL_COLOR(C_FOC); DL_LINEW(16u); DL_BEGIN(3u);
        const int32_t X0 = 3, X1 = 23, CL = 5;
        DL_V2F(X0, y0); DL_V2F(X0 + CL, y0); DL_V2F(X0, y0); DL_V2F(X0, y0 + CL);
        DL_V2F(X1, y0); DL_V2F(X1 - CL, y0); DL_V2F(X1, y0); DL_V2F(X1, y0 + CL);
        DL_V2F(X0, y1); DL_V2F(X0 + CL, y1); DL_V2F(X0, y1); DL_V2F(X0, y1 - CL);
        DL_V2F(X1, y1); DL_V2F(X1 - CL, y1); DL_V2F(X1, y1); DL_V2F(X1, y1 - CL);
        DL_END();
        /* Punkte: dahinter kommt mehr – nur, wenn der Nachbar Platz laesst (Engines reicht sonst bis an den Rand) */
        int up = cur >= 2u && (int32_t)(15u * slen(MT_NAME[cur]) + 24u * slen(MT_NAME[cur - 1u])) / 2 + 10 < MT_CY - 10;
        int dn = cur + 2u <= MT_N - 1u && (int32_t)(15u * slen(MT_NAME[cur]) + 24u * slen(MT_NAME[cur + 1u])) / 2 + 10 < 230 - MT_CY;
        if (up || dn) {
            DL_COLOR(0x737373u); ((void (*)(uint32_t))0x00000B05u)(16u * 2u); DL_BEGIN(2u);
            if (up) DL_V2F(MT_X, 4u);
            if (dn) DL_V2F(MT_X, 235u);
            DL_END();
        }
    }
    CO_END();
    return 0;
}
static uint32_t mt_nop(void *self) { (void)self; return 0; }

static volatile mt_t *mt_get(void) {
    volatile mt_t *m = mt();
    if (m) return m;
    m = (volatile mt_t *)HEAP_ALLOC(sizeof(mt_t));
    if (!m) return 0;
    for (uint32_t i = 0; i < sizeof(mt_t) / 4u; i++) ((volatile uint32_t *)m)[i] = 0;
    for (uint32_t i = 0; i < 10u; i++) m->vt[i] = (uint32_t)(uintptr_t)mt_nop | 1u;
    m->vt[0] = (uint32_t)(uintptr_t)mt_draw | 1u;
    m->vt[1] = 0x0000877Du; m->vt[2] = 0x00008751u;      /* wie tapw.c */
    m->obj[0] = (uint32_t)(uintptr_t)&m->vt[0];
    m->obj[13] = 13u;
    m->slot = 0xFFFFFFFFu; m->l_slot = 0xFFFFFFFFu;
    m->node[0] = ROOT;
    static const char *const NM[3] = { NM_ENG, NM_USB, NM_ENV };
    static void (*const BLD[3])(void *, void *) = { sl_build, um_build, env_build };
    for (uint32_t i = 0; i < 3u; i++) {
        void *it = HEAP_ALLOC(0x5Cu);
        if (!it) return 0;
        MENU_ADD(it, it, NM[i], (uint32_t)(uintptr_t)BLD[i] | 1u, 0u);
        m->node[i + 1u] = (uint32_t)(uintptr_t)it;
    }
    m->magic = MT_MAGIC;
    MT_PTR = (uint32_t)(uintptr_t)m;
    return m;
}
static uint32_t mt_slot(volatile mt_t *m) {
    uint32_t me = (uint32_t)(uintptr_t)&m->obj[0], arr = R32(MGR + 8u);
    if (!RAM_OK(arr)) return 0xFFFFFFFFu;
    if (m->slot < 50u && ((volatile uint32_t *)arr)[m->slot] == me) return m->slot;
    for (uint32_t k = 0; k < 50u; k++)
        if (((volatile uint32_t *)arr)[k] == 0u) { ((volatile uint32_t *)arr)[k] = me; m->slot = k; return k; }
    return 0xFFFFFFFFu;
}
/* Firmware-Liste nach rechts rücken / zurück (wie lfo.c fx_list) */
static void mt_list(volatile mt_t *m, uint32_t scr, int on) {
    uint32_t arr = R32(MGR + 8u);
    if (!RAM_OK(arr)) return;
    if (on) {
        uint32_t k = R32(scr + 0x3Cu);
        if (k >= 50u) return;
        uint32_t o = ((volatile uint32_t *)arr)[k];
        if (!RAM_OK(o)) return;
        if (m->l_obj == o && R32(o + 0x1Cu) == MT_W) return;
        uint32_t x = R32(o + 0x1Cu), w = R32(o + 0x24u);
        if (x >= MT_W || w < 100u || w > 400u) return;   /* unerwartet: nichts anfassen */
        m->l_obj = o; m->l_slot = k; m->l_x = x; m->l_w = w;
        R32(o + 0x1Cu) = MT_W; R32(o + 0x24u) = w - (MT_W - x);
        mgr_call(0x08u, k);
    } else if (m->l_obj) {
        uint32_t k = m->l_slot, o = m->l_obj;
        m->l_obj = 0;
        if (k < 50u && ((volatile uint32_t *)arr)[k] == o && R32(o + 0x1Cu) == MT_W) {
            R32(o + 0x1Cu) = m->l_x; R32(o + 0x24u) = m->l_w;
            mgr_call(0x08u, k);
        }
    }
}
static int tab_of(volatile mt_t *m, uint32_t node) {
    if (!node) return -1;
    for (uint32_t i = 0; i < MT_N; i++) if (m->node[i] == node) return (int)i;
    return -1;
}

/* aus tt_menu_draw (Menü zeichnet) und loop_ext: Band zeigen, solange ein Reiter oben steht */
void mt_sync(uint32_t scr) {
    if (R32(MGR) != MGR_VT || R32(MGR + 4u) != 1u) return;
    volatile mt_t *m = mt();
    uint32_t node = (RAM_OK(scr) && R32(scr) == MENU_VT) ? R32(scr + 0x2Cu) : 0u;
    int tab = (m && node) ? tab_of(m, node) : -1;
    if (node == ROOT && !m) { m = mt_get(); tab = 0; }
    if (!m) return;
    if (tab < 0) {
        mt_list(m, scr, 0);
        if (m->shown) {
            if (m->slot < 50u) { mgr_call(0x28u, m->slot); mgr_call(0x08u, m->slot); }
            m->shown = 0;
            mgr_call(0x0Cu, 0);
        }
        return;
    }
    uint32_t k = mt_slot(m);
    if (k >= 50u) return;
    mt_list(m, scr, 1);
    int changed = 0;
    if ((uint32_t)tab != m->cur) { m->cur = (uint32_t)tab; changed = 1; }
    if (!m->shown) { mgr_call(0x24u, k); m->shown = 1; changed = 1; }
    if (changed) { mgr_call(0x08u, k); mgr_call(0x0Cu, 0); }
}

static uint32_t ctl_of(uint32_t *scr) {
    uint32_t ui = sv_ui ? sv_ui() : 0u;
    if (!RAM_OK(ui)) return 0;
    uint32_t app = R32(ui + 8u), ctl = R32(ui + 0x14u);
    if (!RAM_OK(app) || !RAM_OK(ctl) || R32(ctl) != app) return 0;
    *scr = R32(app + 0x2FCu);
    return ctl;
}

/* aus lr_button_hook (nach der LFO-Seite). btn 0 = links oben, 3 = links unten, 7 = Back. 1 = verbraucht. */
int mt_button(uint32_t btn, uint32_t ev, uint32_t shift) {
    volatile mt_t *m = mt();
    if (!m || btn >= 16u) return 0;
    uint32_t bit = 1u << btn;
    if (m->key_own & bit) { if (ev == 1u) m->key_own &= ~bit; return 1; }
    if (ev != 0u || shift) return 0;
    uint32_t scr = 0, ctl = ctl_of(&scr);
    if (!ctl || !RAM_OK(scr) || R32(scr) != MENU_VT) return 0;
    int tab = tab_of(m, R32(scr + 0x2Cu));
    if (tab < 0) return 0;
    int to = -1;
    if (btn == 0u) to = tab - 1;
    else if (btn == 3u) to = tab + 1;
    else if (btn == 7u && tab > 0) { m->key_own |= bit; MENU_CLOSE(ctl); mt_sync(R32(R32(ctl) + 0x2FCu)); return 1; }
    else return 0;
    m->key_own |= bit;
    if (to < 0 || to >= (int)MT_N) return 1;              /* am Ende stehen bleiben */
    uint32_t n = m->node[to];
    if (to > 0 && (!RAM_OK(n) || R32(n) != ITEM_VT)) return 1;
    MENU_OPEN(ctl, n);
    mt_sync(R32(R32(ctl) + 0x2FCu));
    return 1;
}
/* loop_ext: Menü verlassen → Band weg (tt_menu_draw läuft dann nicht mehr) */
void mt_poll(void) {
    volatile mt_t *m = mt();
    if (!m || !m->shown) return;
    uint32_t scr = 0;
    (void)ctl_of(&scr);
    mt_sync(scr);
}
