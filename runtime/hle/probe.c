// (profiling) Guest function probes: LARECOMP_PROBE_FN=<addr>[,<addr>...] (up to 8, main's lifted functions): each is
// hooked at its entry pad (codehooks_entry) and counts its calls; its first 3 calls and then one in 20000 log x0-x3 and
// the C++ class names (Itanium RTTI: vtable[-1] -> type_info -> name) of the object x0 points to, of the objects its
// first 0x200 bytes point to, and of the first element of the arrays they point to - what a function of the game's
// nameless code works on. Calls per second every 10 s. A development tool: nothing is hooked without the variable.
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../hle.h"
#include "../rt.h"

extern GuestFn codehooks_entry(uint64_t addr, GuestFn to);
extern uint64_t plat_now_ns(void);

enum { NPROBE = 8 };
static uint64_t p_addr[NPROBE];
static GuestFn p_body[NPROBE];
static _Atomic uint64_t p_calls[NPROBE];
static int p_n;

static bool in_main(uint64_t a, uint64_t off, uint64_t size) {
    const Module *m = &g_modules[0];
    return a >= m->base + off && a < m->base + off + size;
}
static bool guest_ptr(uint64_t a) { return a >= GUEST_LO && a < GUEST_HI - 16 && !(a & 7); }
// the class name of the object at a (NULL: not a polymorphic object of main)
static const char *rtti_name(uint64_t a) {
    const Module *m = &g_modules[0];
    if (!guest_ptr(a)) return NULL;
    uint64_t vt = *(const uint64_t *)(uintptr_t)a;
    if (!in_main(vt, m->ro_off, m->size - m->ro_off) || (vt & 7)) return NULL;
    uint64_t ti = *(const uint64_t *)(uintptr_t)(vt - 8);
    if (!in_main(ti, m->ro_off, m->size - m->ro_off) || (ti & 7)) return NULL;
    uint64_t nm = *(const uint64_t *)(uintptr_t)(ti + 8);
    if (!in_main(nm, m->ro_off, m->size - m->ro_off)) return NULL;
    const char *s = (const char *)(uintptr_t)nm;
    for (int i = 0; i < 200; i++) {
        if (!s[i]) return i >= 2 ? s : NULL;
        if (s[i] < 0x20 || s[i] > 0x7e) return NULL;
    }
    return NULL;
}

static void p_log(int i, Cpu *c, uint64_t n) {
    LOG("[probe] %llx call %llu: x0 %llx x1 %llx x2 %llx x3 %llx\n", (unsigned long long)p_addr[i], (unsigned long long)n,
        (unsigned long long)c->x[0], (unsigned long long)c->x[1], (unsigned long long)c->x[2], (unsigned long long)c->x[3]);
    for (int r = 0; r < 4; r++) {
        const char *s = rtti_name(c->x[r]);
        if (s) LOG("[probe]   x%d -> %s\n", r, s);
    }
    uint64_t o = c->x[0];
    if (!guest_ptr(o)) return;
    // strings the object points to (names, paths), directly or through one pointer
    for (uint64_t off = 0; off < 0x200; off += 8) {
        uint64_t p = *(const uint64_t *)(uintptr_t)(o + off);
        for (int lvl = 0; lvl < 2; lvl++) {
            if (p < GUEST_LO || p >= GUEST_HI - 64) break;
            const char *s = (const char *)(uintptr_t)p;
            int k = 0;
            while (k < 60 && s[k] >= 0x20 && s[k] <= 0x7e) k++;
            if (k >= 4 && (!s[k] || k == 60)) { LOG("[probe]   x0+%#llx%s \"%.60s\"\n", (unsigned long long)off, lvl ? "->" : "", s); break; }
            if (p & 7) break;
            p = *(const uint64_t *)(uintptr_t)p;
        }
    }
    for (uint64_t off = 0; off < 0x200; off += 8) {
        uint64_t p = *(const uint64_t *)(uintptr_t)(o + off);
        const char *s = rtti_name(p);
        if (s) LOG("[probe]   x0+%#llx -> %s\n", (unsigned long long)off, s);
        if (guest_ptr(p)) {
            uint64_t q = *(const uint64_t *)(uintptr_t)p;
            const char *t = rtti_name(q);
            if (t) LOG("[probe]   x0+%#llx[0] -> %s\n", (unsigned long long)off, t);
        }
    }
}

static void p_enter(int i, Cpu *c) {
    uint64_t n = atomic_fetch_add_explicit(&p_calls[i], 1, memory_order_relaxed);
    if (n < 3 || n % 20000 == 0) p_log(i, c, n);
    static _Atomic uint64_t last_ns;
    uint64_t now = plat_now_ns(), l = atomic_load_explicit(&last_ns, memory_order_relaxed);
    if (!l) atomic_compare_exchange_strong(&last_ns, &l, now);
    else if (now - l > 10000000000ull && atomic_compare_exchange_strong(&last_ns, &l, now)) {
        static uint64_t prev[NPROBE];
        double s = (now - l) / 1e9;
        for (int k = 0; k < p_n; k++) {
            uint64_t v = atomic_load(&p_calls[k]);
            LOG("[probe] %llx: %.0f calls/s\n", (unsigned long long)p_addr[k], (v - prev[k]) / s);
            prev[k] = v;
        }
    }
    p_body[i](c);
}
#define P(k) static void p_##k(Cpu *c) { p_enter(k, c); }
P(0) P(1) P(2) P(3) P(4) P(5) P(6) P(7)
static const GuestFn p_fns[NPROBE] = {p_0, p_1, p_2, p_3, p_4, p_5, p_6, p_7};

// LARECOMP_PROBE_STRFN=<addr>,<reg>: every distinct string the function gets in x<reg> (a string hash's input: the
// game's file paths) -> build/probe_strings.txt, as they come
static uint64_t ps_addr; static int ps_reg; static GuestFn ps_body;
static pthread_mutex_t ps_lock = PTHREAD_MUTEX_INITIALIZER;
static uint64_t *ps_set; static size_t ps_cap = 1 << 20, ps_n;
static FILE *ps_f;
static void ps_hook(Cpu *c) {
    uint64_t a = c->x[ps_reg];
    if (a >= GUEST_LO && a < GUEST_HI - 512) {
        const char *s = (const char *)(uintptr_t)a;
        uint64_t h = 1469598103934665603ull;
        int k = 0;
        while (k < 400 && s[k]) { h = (h ^ (uint8_t)s[k]) * 1099511628211ull; k++; }
        if (k && k < 400) {
            pthread_mutex_lock(&ps_lock);
            size_t i = h & (ps_cap - 1);
            while (ps_set[i] && ps_set[i] != h) i = (i + 1) & (ps_cap - 1);
            if (!ps_set[i] && ps_n < ps_cap / 2) {
                ps_set[i] = h, ps_n++;
                if (ps_f) { fprintf(ps_f, "%.*s\n", k, s); fflush(ps_f); }
            }
            pthread_mutex_unlock(&ps_lock);
        }
    }
    ps_body(c);
}
void probe_install(void) {
    {
        static int sdone;
        const char *e = getenv("LARECOMP_PROBE_STRFN");
        if (e && !sdone++ && sscanf(e, "%llx,%d", (unsigned long long *)&ps_addr, &ps_reg) == 2 && ps_reg >= 0 && ps_reg < 8) {
            ps_set = calloc(ps_cap, sizeof *ps_set);
            ps_f = fopen("build/probe_strings.txt", "w");
            ps_body = codehooks_entry(ps_addr, ps_hook);
            LOG("[probe] strings of %llx x%d: %s\n", (unsigned long long)ps_addr, ps_reg, ps_body ? "hooked" : "not hooked");
        }
    }
    static int done;
    const char *e = getenv("LARECOMP_PROBE_FN");
    if (!e || done++) return;
    for (const char *q = e; *q && p_n < NPROBE;) {
        uint64_t a = strtoull(q, (char **)&q, 16);
        while (*q == ',' || *q == ' ') q++;
        if (!a) break;
        p_addr[p_n] = a;
        p_body[p_n] = codehooks_entry(a, p_fns[p_n]);
        LOG("[probe] %llx: %s\n", (unsigned long long)a, p_body[p_n] ? "hooked" : "not hooked");
        if (p_body[p_n]) p_n++;
    }
}
