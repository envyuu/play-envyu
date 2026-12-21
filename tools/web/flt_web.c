/* The filter types of the mod (fw/filter.c) for the demo on the website, compiled to WebAssembly.
   Types 1-5 are the code of the device. Type 0 (Classic) is Polyend's own filter and is not included: a plain 12 dB SVF stands in.
   Build: tools/web/build.sh → docs/flt.wasm. */
#define HOST_TEST
#include "../../fw/filter.c"
#define EX(n) __attribute__((export_name(#n)))
volatile uint32_t *fx_ft_slot(int make) { (void)make; return 0; }
void *host_heap_alloc(uint32_t n) { (void)n; return 0; }
static int16_t buf[256];
static fst_t S;
static uint32_t last = 99u, pmode;
static float g0_, r0_;
EX(buf) int16_t *w_buf(void) { return buf; }
/* mode 0 off, 1 left side (low-pass), 2 right side (high-pass); g = tan(pi fc/fs), res 0…1 */
EX(proc) void w_proc(uint32_t type, uint32_t mode, float g, float res, int n) {
    if (type != last) { S = (fst_t){ 0 }; last = type; g0_ = g; r0_ = res; pmode = mode; }
    switch (type) {
    case 0u: {
        float r = 1.0f / (0.7f + 4.3f * res), h1 = 1.0f / (1.0f + r * g + g * g);
        for (int i = 0; i < n; i++) {
            float x = (float)buf[i] * (1.0f / 32768.0f), h = (x - (r + g) * S.a1 - S.a2) * h1, bp = g * h + S.a1; S.a1 = g * h + bp;
            float l = g * bp + S.a2; S.a2 = g * bp + l;
            buf[i] = s16(mode == 1u ? l : mode == 2u ? h : x);
        } break; }
    case 1u: run(1u, &S, buf, buf, n, mode, pmode, g0_, g, r0_, res); break;
    case 2u: run(2u, &S, buf, buf, n, mode, pmode, g0_, g, r0_, res); break;
    case 4u: run(4u, &S, buf, buf, n, mode, pmode, g0_, g, r0_, res); break;
    case 5u: run(5u, &S, buf, buf, n, mode, pmode, g0_, g, r0_, res); break;
    default: run(3u, &S, buf, buf, n, mode, pmode, g0_, g, r0_, res);
    }
    g0_ = g; r0_ = res; pmode = mode;
}
void *memset(void *d, int c, unsigned long n) { volatile unsigned char *p = d; while (n--) *p++ = (unsigned char)c; return d; }
void *memcpy(void *d, const void *s, unsigned long n) { volatile unsigned char *p = d; const unsigned char *q = s; while (n--) *p++ = *q++; return d; }
