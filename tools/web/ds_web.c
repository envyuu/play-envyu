/* The drum synth of the mod (fw/ds.c, ds_edit.c, ds_play.c) for the demo on the website, compiled to WebAssembly.
   Same code as on the device. Build: tools/web/build.sh → docs/ds.wasm. */
#include "../../fw/ds.h"
#include "../../fw/ds_edit.h"
#include "../../fw/ds_play.h"
#define EX(n) __attribute__((export_name(#n)))
#define MAXFR (44100u * 3u)
static ds_par_t P;
static int16_t out[MAXFR];
static int16_t hdr[DS_HDR_LEN];
static float tmp[DS_BLOCK];
static char txt[16];
EX(model) void w_model(uint32_t m) { ds_defaults(m, &P); P.model = (uint8_t)m; P.note = 60.0f; }
EX(get_model) uint32_t w_get_model(void) { return P.model; }
EX(count) uint32_t w_count(void) { return ds_edit_count(P.model); }
EX(name) const char *w_name(uint32_t k) { return ds_edit_name(P.model, k); }
EX(slot) int32_t w_slot(uint32_t s) { return ds_edit_slot_param(P.model, s); }
EX(get) uint32_t w_get(uint32_t k) { return ds_edit_get(&P, k); }
EX(set) void w_set(uint32_t k, uint32_t v) { ds_edit_set(&P, k, v); }
EX(text) const char *w_text(uint32_t k) { ds_edit_text(&P, k, txt, sizeof txt); return txt; }
EX(mutate) void w_mutate(uint32_t seed) { ds_edit_mutate(&P, seed, 40u); }
EX(par) ds_par_t *w_par(void) { return &P; }
EX(par_size) uint32_t w_par_size(void) { return sizeof P; }
EX(hdr) int16_t *w_hdr(void) { return hdr; }                    /* first 51 samples of a DS file */
EX(load) int32_t w_load(void) {
    int m = ds_sig_model(hdr, 100000u);
    if (m < 0) return -1;
    w_model((uint32_t)m); ds_sig_preset(hdr, 100000u, &P); P.model = (uint8_t)m; P.note = 60.0f;
    return m;
}
EX(render) uint32_t w_render(uint32_t seed) { return ds_render_wav(&P, seed, out, MAXFR, tmp); }
EX(out) int16_t *w_out(void) { return out; }
void *memset(void *d, int c, unsigned long n) { volatile unsigned char *p = d; while (n--) *p++ = (unsigned char)c; return d; }
void *memcpy(void *d, const void *s, unsigned long n) { volatile unsigned char *p = d; const unsigned char *q = s; while (n--) *p++ = *q++; return d; }
