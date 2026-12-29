/* rd_live.h -- the running game on Godot's MAIN RenderingDevice. Included by rd_backend.cpp only; the test build
 * replays a saved frame through it too, on one thread (Live::same_thread).
 *
 * The RSX walker runs on the port's frame clock thread; Godot's main RenderingDevice belongs to Godot's main (render)
 * thread. So the backend the engine sees only records: every call becomes a small closure with a copy of its data in a
 * batch. A batch is published at each present; Godot's main thread runs the published batches in _process, before Godot
 * draws its own window in the same frame, so the picture is a texture of the same device and nothing is copied between
 * devices or through the CPU.
 *
 * Handles: the engine gets its own numbers (V) at once; vmap turns them into the real ones on the main thread.
 * Reading back waits for the main thread (up to one Godot frame); it is counted, the game does not need it in normal
 * play. The game may be at most LIVE_AHEAD presents ahead of Godot. */
#pragma once
#include "rd_live_api.h"
#include "../glue/frame_times.h"
#include <new>
#include <utility>
extern "C" void rsx_draw_engine_cache_stats(u32 out[4]);
extern "C" void rsx_draw_engine_left_out(u32 out[2]);

int g_godot_rd = 0;

enum { LIVE_AHEAD = 2, CHUNK = 1 << 20 };

/* one recorded call: this, then its closure, then the data that goes with it; `size` leads to the next one */
struct CmdHdr {
    void (*run)(void*);
    u32 size, pad;
};

struct Chunk {
    u8* p;
    u32 cap, used;
};

/* a batch's constants, vertices and indices, each uploaded once before the batch's draws */
struct Arena {
    PackedByteArray a;
    u32 used = 0, cap = 0;
    u8* p = nullptr;
};

enum { A_CONST, A_VERT, A_INDEX, A_KEEPV, A_KEEPI, A_N };

/* A_KEEPV and A_KEEPI: meshes the game drew in an earlier frame too. They are appended once to a long-lived buffer
 * (from `base` on) and only named afterwards. When one is full a new buffer (gen + 1) starts empty. */
enum { KEEP_V = 64 << 20, KEEP_I = 16 << 20 };

/* what the game recorded between two presents (or less, when it was a lot) */
struct Batch {
    std::vector<Chunk> c;
    size_t bytes = 0;
    bool present = false;
    u32 no = 0; /* with present: the picture's number */
    Arena ar[A_N];
    u32 base[2] = {}, gen[2] = {};
};

/* one mesh, by a key over its contents: gen is the current one = it lies in the long-lived buffer at `off`; seq is the
 * current one = it lies in this batch's own buffer at `aoff`; frame: when it was last drawn */
struct Kept {
    u32 frame = 0, gen = 0, off = 0, aoff = 0;
    u64 seq = 0;
};

struct Keep {
    std::unordered_map<u64, Kept> m;
    u32 gen = 1, used = 0;
    bool full = false;
};

/* adds the data, gives its byte offset (a multiple of 16) */
static u32 put(Arena& a, const void* d, size_t n)
{
    const u32 at = (a.used + 15) & ~15u, end = at + (u32)n;
    if (end > a.cap) {
        a.cap = end > 2u << 20 ? end * 2 : 4u << 20;
        a.a.resize(a.cap);
        a.p = a.a.ptrw();
    }
    memcpy(a.p + at, d, n);
    a.used = end;
    return at;
}

struct Live {
    SRWLOCK lock = SRWLOCK_INIT; /* for pub, spare, spare_ar, frames, closed and the two seq_ numbers */
    CONDITION_VARIABLE ran = CONDITION_VARIABLE_INIT;
    SRWLOCK rec = SRWLOCK_INIT; /* recording: the frame clock thread, in case another thread ever calls the engine */
    std::deque<Batch> pub;
    std::vector<Chunk> spare;
    Batch cur;
    u32 frames = 0; /* presents that wait in pub */
    bool closed = false; /* Godot is going: nobody waits any more */
    u64 seq_pub = 0, seq_ran = 0; /* batches published, batches run */
    /* recording side */
    std::vector<u8> vkind{ 0 }; /* the kind of each number the engine has (V_...), and the free ones */
    std::vector<u32> vfree;
    std::map<u64, u32> views;
    u32 npipe = 0;
    std::vector<Arena> spare_ar[A_N];
    std::vector<u8> cp; /* the pixel constants bound last */
    u32 vs0 = ~0u, ps0 = ~0u; /* where the constants bound last lie in this batch */
    Keep keep[2]; /* vertices, indices */
    u64 seq = 1; /* the batch being recorded */
    u32 ver = 0; /* lv_vs_const2: version and tail of the vertex constants bound last */
    float tail[8] = {};
    volatile LONG n_kept = 0, n_again = 0, n_new = 0;
    u64 new_bytes = 0;
    bool same_thread = false; /* the frame replay records and draws on one thread */
    /* main thread */
    RID buf[A_N];
    u32 bufcap[A_N] = {}, bufgen[2] = {};
    std::vector<u32> vmap, pmap; /* the engine's numbers -> S.obj, S.pipe */
    RID shown;
    u32 shown_w = 0, shown_h = 0;
    bool hud = false, fresh = false;
    bool other = false; /* the last drain brought a picture that was not up already */
    u32 n_done = 0, shown_n = 0; /* finished HUD-only pictures and changes of the overlay: now, and when shown last */
    std::set<u32> gone; /* pipelines the engine let go before they were made */
    /* counters for rsx_godot_stats: the recording side writes some of them, the main thread the others */
    volatile LONG n_present = 0, n_readback = 0, n_wait = 0;
    unsigned flip = 0; /* the number of the game's flip whose picture is shown */
    double run_ms = 0, run_max = 0, read_ms = 0, wait_ms = 0;
    u32 n_run = 0;
    u64 bytes = 0;
    double last_present = 0, gap_max = 0;
    u32 gaps50 = 0, gaps100 = 0;
    volatile LONG n_comp = 0;
    double comp_ms = 0, comp_max = 0;
};

static Live* s_live; /* made in fill_live: a RID cannot be constructed while the DLL loads */
#define L (*s_live)

static double now_ms()
{
    static LARGE_INTEGER f;
    LARGE_INTEGER t;
    if (!f.QuadPart) QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&t);
    return (double)t.QuadPart * 1000.0 / (double)f.QuadPart;
}

extern "C" int ps3_savedata_busy(void); /* cellSaveData.c */
extern "C" unsigned cellGcm_flip_request_count(void);

/* ---- recording ---- */
static u8* space(size_t n)
{
    if (L.cur.c.empty() || L.cur.c.back().cap - L.cur.c.back().used < n) {
        Chunk c{ nullptr, 0, 0 };
        if (n <= CHUNK) {
            AcquireSRWLockExclusive(&L.lock);
            if (!L.spare.empty()) {
                c = L.spare.back();
                L.spare.pop_back();
            }
            ReleaseSRWLockExclusive(&L.lock);
        }
        if (!c.p) {
            c.cap = n > CHUNK ? (u32)n : (u32)CHUNK;
            /* the PC is out of memory: wait up to 30 s for Windows to enlarge its page file, or for others to give some
             * back */
            for (int t = 0; !(c.p = (u8*)_aligned_malloc(c.cap, 16)) && t < 300; t++) {
                if (!t) {
                    fprintf(stderr, "[rd] no memory for %u KB, waiting\n", c.cap >> 10);
                    fflush(stderr);
                }
                Sleep(100);
            }
            if (!c.p) { /* give up, but not in the middle of a save */
                fprintf(stderr, "[rd] still no memory after 30 s, the game ends\n");
                fflush(stderr);
                for (int t = 0; ps3_savedata_busy() && t < 200; t++) Sleep(50);
                if (!getenv("PAD_FILE"))
                    MessageBoxW(
                        nullptr,
                        L"The PC ran out of memory and the game cannot go on. Close other programs and start it "
                        "again.",
                        L"J-Stars Victory VS+", MB_OK | MB_ICONERROR); /* not in a scripted run */
                TerminateProcess(GetCurrentProcess(), 8);
            }
        }
        c.used = 0;
        L.cur.c.push_back(c);
    }
    Chunk& c = L.cur.c.back();
    u8* p = c.p + c.used;
    c.used += (u32)n;
    L.cur.bytes += n;
    return p;
}

static void publish(bool present)
{
    if (L.cur.c.empty() && !present) return;
    L.cur.present = present;
    L.cur.no = (u32)L.n_present + 1; /* the number lv_present gives this picture */
    AcquireSRWLockExclusive(&L.lock);
    L.bytes += L.cur.bytes;
    L.pub.push_back(std::move(L.cur));
    L.seq_pub++;
    if (present) L.frames++;
    ReleaseSRWLockExclusive(&L.lock);
    L.cur = Batch();
    L.vs0 = L.ps0 = ~0u;
    L.seq++;
    for (int k = 0; k < 2; k++) {
        L.cur.base[k] = L.keep[k].used;
        L.cur.gen[k] = L.keep[k].gen;
    }
    AcquireSRWLockExclusive(&L.lock);
    for (int i = 0; i < A_N; i++)
        if (!L.spare_ar[i].empty()) {
            L.cur.ar[i] = std::move(L.spare_ar[i].back());
            L.spare_ar[i].pop_back();
        }
    ReleaseSRWLockExclusive(&L.lock);
}

/* f(extra): f is a closure without references, extra a 16-aligned copy of `data` */
template <class F> static void post(F f, const void* data = nullptr, size_t n = 0)
{
    const size_t fo = (sizeof(CmdHdr) + 15) & ~(size_t)15, xo = (fo + sizeof(F) + 15) & ~(size_t)15,
                 all = (xo + n + 15) & ~(size_t)15;
    u8* p = space(all);
    CmdHdr* h = (CmdHdr*)p;
    h->size = (u32)all;
    new (p + fo) F(std::move(f));
    if (n) memcpy(p + xo, data, n);
    h->run = [](void* q) {
        F* g = (F*)((u8*)q + ((sizeof(CmdHdr) + 15) & ~(size_t)15));
        (*g)((const void*)((u8*)g + ((sizeof(F) + 15) & ~(size_t)15)));
        g->~F();
    };
}

/* loading screens record a lot without a present; never call it between a draw's binds */
static void publish_big()
{
    if (L.cur.bytes + L.cur.ar[A_CONST].used + L.cur.ar[A_VERT].used > (32u << 20)) publish(false);
}

/* until the main thread has run `want` batches; false when Godot is closing */
static bool wait_ran(u64 want)
{
    AcquireSRWLockExclusive(&L.lock);
    while (!L.closed && L.seq_ran < want) SleepConditionVariableSRW(&L.ran, &L.lock, 200, 0);
    const bool ok = !L.closed;
    ReleaseSRWLockExclusive(&L.lock);
    return ok;
}

enum { V_FREE, V_TEX, V_COLOR, V_VIEW, V_DEPTH };

static u32 vnew(u8 k)
{
    u32 v;
    if (!L.vfree.empty()) {
        v = L.vfree.back();
        L.vfree.pop_back();
        L.vkind[v] = k;
    } else {
        v = (u32)L.vkind.size();
        L.vkind.push_back(k);
    }
    return v;
}

static bool visa(u32 v, u8 k) { return v && v < L.vkind.size() && L.vkind[v] == k; }

/* main thread */
static u32 real(u32 v) { return v < L.vmap.size() ? L.vmap[v] : 0; }

static void setreal(u32 v, u32 r)
{
    if (v >= L.vmap.size()) L.vmap.resize(v + 256, 0);
    L.vmap[v] = r;
}

static void setpipe(u32 v, u32 h)
{
    if (v >= L.pmap.size()) L.pmap.resize(v + 64, 0);
    L.pmap[v] = h;
}

/* the lock around everything that is recorded, held until the block ends */
struct Rec {
    Rec() { AcquireSRWLockExclusive(&L.rec); }

    ~Rec() { ReleaseSRWLockExclusive(&L.rec); }
};

/* ---- the scale of a render target: three settings of the D3D12 backend ----
 * RES_SCALE (whole numbers here): everything but targets under 32 pixels.
 * SHADOW_SCALE (default 2, or auto): the shadow maps, known by their size: a power of two wide and 1024 rows or more.
 * FX_FULL (1 or auto): the effect layers, known by their address and at most half the screen: twice RES_SCALE. */
static u32 env_int(const char* n, u32 def, u32 lo, u32 hi)
{
    const char* e = getenv(n);
    u32 v = e && *e ? (u32)atoi(e) : def;
    return v < lo ? lo : v > hi ? hi : v;
}

static u32 res_scale()
{
    static u32 k = env_int("RES_SCALE", 1, 1, 4);
    return k;
}

static u32 shadow_scale()
{
    static const char* e = getenv("SHADOW_SCALE");
    static u32 k = e && !strcmp(e, "auto") ? res_scale() >= 3   ? 4
                                             : res_scale() == 2 ? 3
                                                                : 2
                                           : env_int("SHADOW_SCALE", 2, 1, 4);
    return k;
}

static bool fx_full()
{
    static const char* e = getenv("FX_FULL");
    static bool on = e && (!strcmp(e, "auto") ? res_scale() >= 2 : *e && *e != '0');
    return on;
}

static bool is_shadow_map(u32 w, u32 h) { return h >= 1024 && !(w & (w - 1)); }

static u32 s_hint; /* the guest address of the colour target made next */

static void lv_target_hint(void*, u32 offset) { s_hint = offset & 0x0FFFFFFFu; }

static u32 target_scale(u32 w, u32 h, u32 off)
{
    if (is_shadow_map(w, h)) return shadow_scale();
    if (fx_full() && w <= 640 && h <= 360)
        for (u32 a : { 0x0D430000u, 0x0D520000u, 0x0D340000u, 0x0D610000u, 0x0D240000u })
            if (a == off) return 2 * res_scale();
    return w < 32 || h < 32 ? 1 : res_scale();
}

/* The game softens a shadow edge with several lookups at fixed offsets. On a finer map these offsets are divided by
 * SHADOW_SCALE in the program's text, as the D3D12 backend does (its setting SHADOW_TAP_SCALE is not read here). */
static std::string tap_scale(const char* ps)
{
    std::string s = ps;
    if (shadow_scale() < 2 || s.find("_rsx_shadow") == std::string::npos) return s;
    char m[32];
    const int ml = snprintf(m, sizeof m, " * %.6f", 1.0 / shadow_scale());
    static const char a[] = ".wwww) * ((fp_constants[";
    u32 n = 0;
    for (size_t p = 0; (p = s.find(a, p)) != std::string::npos; p += sizeof a - 1) {
        const size_t e = s.find("]).", p);
        if (e == std::string::npos || e - p > 34) continue;
        if (s.compare(e + 3, 5, "xyxx)") && s.compare(e + 3, 5, "xxxy)")) continue;
        s.insert(e + 7, m, (size_t)ml);
        n++;
    }
    static u32 said;
    if (said++ < 6) logf("shadow program: %u lookup offsets scaled by 1/%u", n, shadow_scale());
    return s;
}

static int lv_init(void*, u32, u32) { return 0; }

static void lv_shutdown(void*) {}

static void lv_submit(void*, u32) {} /* the data of every call was copied when it was made: nothing to wait for */

static u32 lv_texture_create(void*, rsx_be_format fmt, u32 w, u32 h, u32 mips, u32 faces, u32 remap, u32 rf)
{
    Rec r;
    const u32 v = vnew(V_TEX);
    post([=](const void*) { setreal(v, be_texture_create(0, fmt, w, h, mips, faces, remap, rf)); });
    return v;
}

static void lv_texture_upload(void*, u32 t, u32 face, u32 mip, u32 w, u32 h, const void* src, u32 rb, u32 rows)
{
    if (!src) return;
    Rec r;
    post([=](const void* x) { be_texture_upload(0, real(t), face, mip, w, h, x, rb, rows); }, src, (size_t)rb * rows);
    if (L.vs0 == ~0u) publish_big();
}

static void lv_release(void*, u32 v)
{
    Rec r;
    if (!v || v >= L.vkind.size() || L.vkind[v] == V_FREE) return;
    if (L.vkind[v] == V_VIEW) return; /* a view goes with its surface */
    if (L.vkind[v] == V_COLOR)
        for (auto it = L.views.lower_bound((u64)v << 32); it != L.views.end() && (it->first >> 32) == v;) {
            const u32 w = it->second;
            post([=](const void*) { setreal(w, 0); });
            L.vkind[w] = V_FREE;
            L.vfree.push_back(w);
            it = L.views.erase(it);
        }
    post([=](const void*) {
        be_release(0, real(v));
        setreal(v, 0);
    });
    L.vkind[v] = V_FREE;
    L.vfree.push_back(v);
}

static u32 lv_color_create(void*, rsx_be_format fmt, u32 w, u32 h, const void* seed, u32 sr)
{
    Rec r;
    const u32 v = vnew(V_COLOR);
    const bool have = seed != nullptr;
    const u32 k = target_scale(w, h, s_hint);
    s_hint = 0;
    post([=](const void* x) { setreal(v, color_create(fmt, w, h, have ? x : nullptr, sr, k)); }, seed,
         have ? (size_t)sr * h : 0);
    return v;
}

static void lv_color_write(void*, u32 s, u32 x, u32 y, u32 w, u32 h, const void* rows, u32 rb)
{
    if (!rows) return;
    Rec r;
    post([=](const void* d) { be_color_write(0, real(s), x, y, w, h, d, rb); }, rows, (size_t)rb * h);
}

static u32 lv_surface_view(void*, u32 s, u32 remap, u32 rf)
{
    Rec r;
    if (!visa(s, V_COLOR)) return 0;
    const u64 k = (u64)s << 32 | (u64)(remap & 0xFFFFu) << 8 | (rf & 0xFFu);
    auto it = L.views.find(k);
    if (it != L.views.end()) return it->second;
    const u32 v = vnew(V_VIEW);
    L.views[k] = v;
    post([=](const void*) { setreal(v, be_surface_view(0, real(s), remap, rf)); });
    return v;
}

static u32 lv_color_snapshot(void*, u32 s)
{
    Rec r;
    if (!visa(s, V_COLOR)) return 0;
    const u32 v = vnew(V_COLOR);
    post([=](const void*) { setreal(v, be_color_snapshot(0, real(s))); });
    return v;
}

static u32 lv_depth_create(void*, u32 w, u32 h)
{
    Rec r;
    const u32 v = vnew(V_DEPTH);
    post([=](const void*) { setreal(v, be_depth_create(0, w, h)); });
    return v;
}

static u32 lv_depth_snapshot(void*, u32 z, u32 w, u32 h)
{
    if (!w || !h) return 0;
    Rec r;
    if (!visa(z, V_DEPTH)) return 0;
    const u32 v = vnew(V_COLOR);
    post([=](const void*) { setreal(v, depth_convert(real(z), w, h, 2)); });
    return v; /* always a new one */
}

static u32 lv_depth_as_color(void*, u32 z, u32 w, u32 h, u32 rf)
{
    const u32 f = rf & 0x9F;
    if ((f != 0x85 && f != 0x92) || !w || !h) return 0;
    Rec r;
    if (!visa(z, V_DEPTH)) return 0;
    const u32 v = vnew(V_COLOR);
    post([=](const void*) { setreal(v, be_depth_as_color(0, real(z), w, h, rf)); });
    return v;
}

/* The shipped list (RSX_RD_LIST): lines "P <words>" for a program and "V <words>" for each pipeline made from it, words
 * as index:value in hex, only those that are not 0. Before the game starts, on Godot's main thread. Every start goes
 * through the whole list (about 0.3 ms for a program): a text can change with a setting or a newer build, and what is
 * known already costs nothing more. */
struct ListProg {
    rsx_program_recipe r;
    rsx_be_render_state rs;
    rsx_vertex_layout_plan lay;
    u32 stride, rtc;
};

static bool list_words(const char* s, void* out, size_t bytes)
{
    memset(out, 0, bytes);
    for (char* e; *s && *s != '\n' && *s != '\r';) {
        while (*s == ' ') s++;
        if (!isxdigit((unsigned char)*s)) break;
        const unsigned long i = strtoul(s, &e, 16);
        if (*e != ':' || (i + 1) * 4ull > bytes) return false;
        const u32 v = (u32)strtoul(e + 1, &e, 16);
        memcpy((u8*)out + i * 4, &v, 4);
        s = e;
    }
    return true;
}

static void list_load()
{
    const char* lf = getenv("RSX_RD_LIST");
    if (!s_warm || !lf || !*lf || !work_on()) return;
    Warm& W = *s_warm;
    const double t0 = now_ms();
    const std::string dir = getenv("RSX_RD_CACHE"), text = read_all(lf), uc = read_all(dir + "/ucode_v1.bin");
    if (text.empty() || uc.empty()) {
        logf("programs: no %s, nothing is prepared from the shipped list", text.empty() ? "list" : "ucode_v1.bin");
        return;
    }
    char want[80];
    snprintf(want, sizeof want, "v1 %u %u", (u32)sizeof(ListProg), (u32)sizeof(WarmVar));
    if (text.compare(0, strlen(want), want) || (text[strlen(want)] != '\n' && text[strlen(want)] != '\r')) {
        logf("programs: the shipped list is for another version of the extension, it is not used");
        return;
    }
    std::unordered_map<u64, std::pair<const u8*, u32>> code;
    for (size_t at = 0; at + 12 <= uc.size();) {
        u64 h;
        u32 n;
        memcpy(&h, &uc[at], 8);
        memcpy(&n, &uc[at + 8], 4);
        if (n > uc.size() - at - 12) break;
        code[h] = { (const u8*)uc.data() + at + 12, n };
        at += 12 + n;
    }
    Noted* cur = nullptr;
    bool bad = false;
    for (size_t at = 0; at < text.size();) {
        const char* s = text.c_str() + at;
        const size_t e = text.find('\n', at);
        at = e == std::string::npos ? text.size() : e + 1;
        if (s[0] == 'P' && s[1] == ' ') {
            cur = nullptr;
            ListProg p;
            if (!list_words(s + 2, &p, sizeof p)) {
                bad = true;
                continue;
            }
            W.listed++;
            auto v = code.find(p.r.vp), f = code.find(p.r.fp);
            const char *vs, *ps;
            if (!p.r.fixed && (v == code.end() || f == code.end() || v->second.second < p.r.vp_bytes ||
                               f->second.second < p.r.fp_bytes)) {
                W.no_ucode++;
                continue;
            }
            if (!rsx_draw_engine_recipe_texts(&p.r, p.r.fixed ? nullptr : v->second.first,
                                              p.r.fixed ? nullptr : f->second.first, &vs, &ps)) {
                W.no_ucode++;
                continue;
            }
            const std::string a = vs, b = tap_scale(ps);
            const u64 key = warm_key(a, b, &p.rs, &p.lay, p.stride, p.rtc);
            auto& n = W.known[key];
            if (!n) {
                n = std::make_unique<Noted>();
                n->fresh = true;
                memset(&n->p, 0, sizeof n->p);
                n->p.key = key;
                n->p.rs = p.rs;
                n->p.lay = p.lay;
                n->p.stride = p.stride;
                n->p.rtc = p.rtc;
                n->p.vs_len = (u32)a.size();
                n->p.ps_len = (u32)b.size();
                n->vs = a;
                n->ps = b;
                W.made++;
            }
            cur = n.get();
        } else if (s[0] == 'V' && s[1] == ' ' && cur) {
            WarmVar v;
            if (!list_words(s + 2, &v, sizeof v) || v.na > 5 || v.n > v.na || v.topo >= 6) {
                bad = true;
                continue;
            }
            bool have = false;
            for (const WarmVar& o : cur->var) have |= !memcmp(&o, &v, sizeof v);
            if (!have) cur->var.push_back(v);
        }
    }
    W.list_ms = now_ms() - t0;
    if (bad) logf("programs: a line of the shipped list cannot be read");
    logf("programs: %u in the shipped list, %u not known here yet, %u without their bytes or text; texts made in "
         "%.0f ms",
         W.listed, W.made, W.no_ucode, W.list_ms);
    if (W.made >= 50) { /* fewer are ready before anybody sees a menu: no wait for those */
        W.go = CreateEventA(nullptr, TRUE, FALSE, nullptr);
        W.hold = W.go != nullptr;
        if (W.hold) work_all(true);
    }
}

/* the game may start */
static void list_go(const char* why)
{
    if (!s_warm || !InterlockedExchange(&s_warm->hold, 0)) return;
    logf("programs: %s after %.0f ms, %u of %u made", why, now_ms() - s_warm->t0, s_warm->total - s_warm->left,
         s_warm->total);
    work_all(false);
    SetEvent(s_warm->go);
}

int rsx_godot_preparing(int* done, int* total)
{
    const bool on = s_warm && s_warm->hold;
    *total = on ? (int)s_warm->known.size() : 0;
    *done = on && s_warm->total ? (int)(s_warm->total - s_warm->left) : 0;
    return on;
}

void rsx_godot_prepare_skip(void) { list_go("skipped"); }

void rsx_godot_prepare_wait(void)
{
    if (s_warm && s_warm->hold) WaitForSingleObject(s_warm->go, INFINITE);
}

/* The known programs (rd_warm.h) are made on the workers from the first drain on, after whatever the game asks for
 * itself (warm_begin, warm_job). warm_vars makes the pipelines of one of them, once its program is there. */
static void warm_vars(Noted& n)
{
    Pipe& P = S.pipe[n.pipe - 1];
    for (const WarmVar& w : n.var) {
        TypedArray<Ref<RDAttachmentFormat>> at;
        std::vector<WarmAtt> as(w.a, w.a + w.na);
        for (const WarmAtt& x : as) {
            Ref<RDAttachmentFormat> a;
            a.instantiate();
            a->set_format((RD::DataFormat)x.fmt);
            a->set_samples((RD::TextureSamples)x.samples);
            a->set_usage_flags(x.usage);
            at.push_back(a);
        }
        VarKey k;
        memset(&k, 0, sizeof k);
        k.ff = S.rd->framebuffer_format_create(at);
        if (k.ff < 0) continue;
        S.ff_att[k.ff] = as;
        k.topo = w.topo;
        k.sref = w.sref;
        memcpy(k.b, w.b, 8);
        memcpy(k.bias, w.bias, 8);
        const std::string key((const char*)&k, sizeof k);
        if (P.variants.count(key) || P.making.count(key)) continue;
        s_warm->vars++;
        variant_make(P, k, w.n, w.na > w.n, true, false);
    }
}

/* one of a group whose shader is there now, on Godot's main thread */
static void warm_done(Noted* n, bool ok, PipeSrc o)
{
    pipe_state(o, n->p.rs, n->p.lay, n->p.stride);
    n->state = ok && (n->pipe = pipe_make(o)) ? 1 : 2;
    s_warm->left--;
    if (n->state == 1) {
        S.pipe[n->pipe - 1].note = n->p.key;
        if (n->fresh) warm_note_prog(n->p.key, n->vs, n->ps, n->p.rs, n->p.lay, n->p.stride, n->p.rtc);
        for (const WarmVar& w : n->var) warm_note_var(n->p.key, w);
        warm_vars(*n);
    } else {
        S.n_fail++;
        logf("programs: one of the list could not be made");
    }
    for (u32 v : n->wait) setpipe(v, n->pipe);
    n->wait.clear();
    n->vs = std::string();
    n->ps = std::string();
}

/* behind: its place in the queue. When the game asks for one of the group's programs a second job for it is put further
 * to the front; whichever starts first makes it. */
static void warm_job(std::shared_ptr<WarmGroup> g, size_t behind)
{
    const Noted* n = g->all[0];
    work_add(behind + n->vs.size() + n->ps.size(), [=]() -> Fn {
        if (InterlockedExchange(&g->taken, 1)) return Fn();
        auto o = std::make_shared<PipeSrc>();
        double ms, mk;
        const bool ok = pipe_source(n->vs, n->ps, n->p.rs, n->p.lay, n->p.stride, n->p.rtc, *o, ms, mk);
        return [=] {
            L.n_comp++;
            L.comp_ms += ms;
            if (ms > L.comp_max) L.comp_max = ms;
            S.mk_ms += mk;
            if (mk > S.mk_max) S.mk_max = mk;
            const u64 key = ok ? share_key(n->vs.data(), n->vs.size(), n->ps, n->p.rtc ? n->p.rtc : 1) : 0;
            for (size_t i = 1; i < g->all.size(); i++) {
                PipeSrc q;
                const bool have = ok && share_take(key, q);
                warm_done(g->all[i], have, q);
            }
            warm_done(g->all[0], ok, *o);
        };
    });
}

static void warm_begin()
{
    if (!s_warm || s_warm->begun) return;
    Warm& W = *s_warm;
    W.begun = true;
    W.t0 = now_ms();
    if (!work_on() || L.same_thread) return;
    W.total = W.left = (u32)W.known.size();
    std::unordered_map<u64, std::shared_ptr<WarmGroup>> groups;
    for (auto& e : W.known) {
        Noted* n = e.second.get();
        auto& g = groups[share_key(n->vs.data(), n->vs.size(), n->ps, n->p.rtc ? n->p.rtc : 1)];
        if (!g) g = std::make_shared<WarmGroup>();
        g->all.push_back(n);
        n->group = g;
    }
    logf("programs: %u known, with %u different shaders", W.total, (u32)groups.size());
    for (auto& e : groups) warm_job(e.second, (size_t)1 << 30);
}

/* once a drain, until every known program is there */
static void warm_look()
{
    if (!s_warm || !s_warm->total || s_warm->took || s_warm->left) return;
    AcquireSRWLockShared(&s_work->lock);
    const bool idle = !s_work->busy && s_work->jobs.empty() && s_work->done.empty();
    ReleaseSRWLockShared(&s_work->lock);
    if (idle) {
        s_warm->took = now_ms() - s_warm->t0;
        logf("programs: %u with %u pipelines ready after %.0f ms", s_warm->total, s_warm->vars, s_warm->took);
        list_go("all ready");
    }
}

static u32 lv_pipeline_create(void*, const char* vs, const char* ps, const rsx_be_render_state* rs,
                              const rsx_vertex_layout_plan* lay, u32 stride, rsx_be_format, u32 rtc)
{
    if (work_on() && !L.same_thread) {
        u32 v;
        {
            Rec r;
            v = ++L.npipe;
        }

        struct Src {
            std::string vs, ps;
            rsx_be_render_state rs;
            rsx_vertex_layout_plan lay;
        };

        auto in = std::make_shared<Src>(Src{ vs, tap_scale(ps), *rs, *lay });
        const u64 key = s_warm ? warm_key(in->vs, in->ps, rs, lay, stride, rtc) : 0;
        if (key) {
            Rec r;
            const rsx_program_recipe q = *rsx_draw_engine_last_recipe();
            post([=](const void*) { warm_note_recipe(key, q); });
        }
        if (key)
            if (auto it = s_warm->known.find(key); it != s_warm->known.end()) {
                Noted* n = it->second.get();
                Rec r;
                post([=](const void*) {
                    s_warm->hits++;
                    if (n->state)
                        setpipe(v, n->pipe);
                    else {
                        if (n->wait.empty() && !n->group->taken) warm_job(n->group, 0);
                        n->wait.push_back(v);
                    }
                });
                return v;
            }
        work_add(in->vs.size() + in->ps.size(), [=]() -> Fn {
            auto o = std::make_shared<PipeSrc>();
            double ms, mk;
            const bool ok = pipe_source(in->vs, in->ps, in->rs, in->lay, stride, rtc, *o, ms, mk);
            return [=] {
                L.n_comp++;
                L.comp_ms += ms;
                if (ms > L.comp_max) L.comp_max = ms;
                S.mk_ms += mk;
                if (mk > S.mk_max) S.mk_max = mk;
                if (!ok) {
                    S.n_fail++;
                    logf("pipeline %u could not be made", v);
                    return;
                }
                if (L.gone.erase(v)) {
                    share_drop(o->share, o->shader);
                    return;
                }
                setpipe(v, pipe_make(*o));
                if (key && L.pmap[v]) {
                    S.pipe[L.pmap[v] - 1].note = key;
                    warm_note_prog(key, in->vs, in->ps, in->rs, in->lay, stride, rtc);
                }
            };
        });
        return v;
    }
    PipeSrc o;
    const double t = now_ms();
    const bool ok = pipe_compile(vs, tap_scale(ps).c_str(), rs, lay, stride, rtc, o);
    const double ms = now_ms() - t;
    L.n_comp++;
    L.comp_ms += ms;
    if (ms > L.comp_max) L.comp_max = ms;
    if (!ok) return 0;
    Rec r;
    const u32 v = ++L.npipe;
    post([=](const void*) { setpipe(v, pipe_make(o)); });
    return v;
}

static void lv_pipeline_release(void*, u32 v)
{
    Rec r;
    if (v)
        post([=](const void*) {
            if (v >= L.pmap.size() || !L.pmap[v]) {
                L.gone.insert(v);
                return;
            }
            be_pipeline_release(0, L.pmap[v]);
            L.pmap[v] = 0;
        });
}

static void lv_bind_targets(void*, const u32* s, u32 n, u32 d)
{
    Rec r;
    if (n > 4) n = 4;
    u32 a[4] = {};
    memcpy(a, s, n * 4);
    post([=](const void*) {
        u32 b[4];
        for (u32 i = 0; i < 4; i++) b[i] = real(a[i]);
        be_bind_targets(0, b, n, real(d));
    });
}

static void lv_bind_pipeline(void*, u32 p)
{
    Rec r;
    post([=](const void*) {
        const u32 h = p < L.pmap.size() ? L.pmap[p] : 0;
        be_bind_pipeline(0, h);
        S.pipe_wait = p && !h;
    });
}

/* pixel constants: put into the batch once and used again while they stay the same */
static void con(std::vector<u8>& last, u32& at, const void* d, u32 n)
{
    if (at != ~0u && last.size() == n && !memcmp(last.data(), d, n)) return;
    last.assign((const u8*)d, (const u8*)d + n);
    at = put(L.cur.ar[A_CONST], d, n) / 16;
}

static void lv_ps_const(void*, const void* d, u32 n)
{
    Rec r;
    con(L.cp, L.ps0, d, n);
}

/* only the units in use are recorded, most HUD draws have one or none */
struct TexUnit {
    u32 t;
    rsx_be_sampler_desc s;
};

static void lv_textures(const u32* t, const rsx_be_sampler_desc* s, u32 m, u32 n,
                        void (*fn)(void*, const u32*, const rsx_be_sampler_desc*, u32))
{
    Rec r;
    TexUnit b[16];
    memset(b, 0, sizeof b);
    m &= (1u << n) - 1;
    u32 k = 0;
    for (u32 i = 0; i < n; i++)
        if (m >> i & 1) {
            b[k].t = t[i];
            b[k++].s = s[i];
        }
    post(
        [=](const void* x) {
            const TexUnit* c = (const TexUnit*)x;
            u32 h[16];
            rsx_be_sampler_desc d[16];
            for (u32 i = 0; i < n; i++)
                if (m >> i & 1) {
                    h[i] = real(c->t);
                    d[i] = c++->s;
                }
            fn(0, h, d, m);
        },
        b, k * sizeof b[0]);
}

static void lv_bind_textures(void*, const u32* t, const rsx_be_sampler_desc* s, u32 m)
{
    lv_textures(t, s, m, 16, be_bind_textures);
}

static void lv_bind_vtextures(void*, const u32* t, const rsx_be_sampler_desc* s, u32 m)
{
    lv_textures(t, s, m, 4, be_bind_vtextures);
}

static void lv_viewport(void*, float x, float y, float w, float h)
{
    Rec r;
    post([=](const void*) { be_viewport(0, x, y, w, h); });
}

static void lv_scissor(void*, u32 x, u32 y, u32 w, u32 h)
{
    Rec r;
    post([=](const void*) { be_scissor(0, x, y, w, h); });
}

static void lv_sref(void*, u32 v)
{
    Rec r;
    post([=](const void*) { be_sref(0, v); });
}

static void lv_bounds(void*, float a, float b)
{
    Rec r;
    post([=](const void*) { be_bounds(0, a, b); });
}

static void lv_bias(void*, float a, float b, u32 c)
{
    Rec r;
    post([=](const void*) { be_bias(0, a, b, c); });
}

static void lv_draw(void*, rsx_topology topo, const void* verts, u32 nv, u32 stride, const u32* idx, u32 ni)
{
    Rec r;
    const bool hv = verts && nv, hi = idx && ni;
    const u32 vs0 = L.vs0, ps0 = L.ps0;
    const u32 vo = hv ? put(L.cur.ar[A_VERT], verts, (size_t)nv * stride) : 0,
              io = hi ? put(L.cur.ar[A_INDEX], idx, (size_t)ni * 4) / 4 : 0;
    post([=](const void*) {
        DrawSrc q;
        q.later = work_on() && !L.same_thread;
        q.cb = L.buf[A_CONST];
        if (hv) q.vb = L.buf[A_VERT];
        if (hi) q.ib = L.buf[A_INDEX];
        q.vs0 = vs0;
        q.ps0 = ps0;
        q.voff = vo;
        q.i0 = io;
        draw_from(topo, nv, stride, ni, q);
    });
    publish_big();
}

/* the constants straight from the register file: compared with the copy this batch already holds, else copied once */
static void lv_vs_const2(void*, const void* d, u32 n, u32 ver, const void* tail, u32 tn)
{
    Rec r;
    Arena& a = L.cur.ar[A_CONST];
    if (L.vs0 != ~0u && !memcmp(L.tail, tail, tn) && (ver == L.ver || !memcmp(a.p + (size_t)L.vs0 * 16, d, n))) {
        L.ver = ver;
        return;
    }
    const u32 at = put(a, d, n);
    put(a, tail, tn);
    L.vs0 = at / 16;
    L.ver = ver;
    memcpy(L.tail, tail, tn);
}

static int lv_mesh_find(void*, int w, u64 key)
{
    Rec r;
    auto it = L.keep[w].m.find(key);
    return it != L.keep[w].m.end() && (it->second.gen == L.keep[w].gen || it->second.seq == L.seq);
}

/* where the data of `key` lies: kept (true) or in this batch's own buffer. A mesh is kept from the second frame it is
 * seen in. */
static bool place(int w, u64 key, const void* d, size_t n, u32& off)
{
    Arena& own = L.cur.ar[w ? A_INDEX : A_VERT];
    if (!key) {
        off = put(own, d, n);
        L.n_new++;
        L.new_bytes += n;
        return false;
    }
    Keep& K = L.keep[w];
    Kept& e = K.m[key];
    const u32 now = (u32)L.n_present + 1;
    const bool before = e.frame && e.frame != now;
    e.frame = now;
    if (e.gen == K.gen) {
        off = e.off;
        L.n_kept++;
        return true;
    }
    if (e.seq == L.seq) {
        off = e.aoff;
        L.n_again++;
        return false;
    }
    L.n_new++;
    L.new_bytes += n;
    if (before) {
        const u32 cap = w ? (u32)KEEP_I : (u32)KEEP_V;
        Arena& a = L.cur.ar[w ? A_KEEPI : A_KEEPV];
        const u32 at = L.cur.base[w] + ((a.used + 15) & ~15u);
        if (at + n <= cap) {
            put(a, d, n);
            K.used = (at + (u32)n + 15) & ~15u;
            e.gen = K.gen;
            off = e.off = at;
            return true;
        }
        K.full = true;
    }
    off = e.aoff = put(own, d, n);
    e.seq = L.seq;
    return false;
}

static void lv_draw_mesh(void*, rsx_topology topo, u64 vk, const void* verts, u32 nv, u32 stride, u64 ik,
                         const u32* idx, u32 ni)
{
    Rec r;
    const bool hv = nv && stride, hi = idx && ni;
    const u32 vs0 = L.vs0, ps0 = L.ps0;
    u32 vo = 0, io = 0;
    bool kv = false, ki = false;
    if (hv) kv = place(0, vk, verts, (size_t)nv * stride, vo);
    if (hi) {
        ki = place(1, ik, idx, (size_t)ni * 4, io);
        io /= 4;
    }
    post([=](const void*) {
        DrawSrc q;
        q.later = work_on() && !L.same_thread;
        q.cb = L.buf[A_CONST];
        if (hv) q.vb = L.buf[kv ? A_KEEPV : A_VERT];
        if (hi) q.ib = L.buf[ki ? A_KEEPI : A_INDEX];
        q.keep_i = ki;
        q.vs0 = vs0;
        q.ps0 = ps0;
        q.voff = vo;
        q.i0 = io;
        draw_from(topo, nv, stride, ni, q);
    });
    if (L.keep[0].full || L.keep[1].full) {
        publish(false);
        for (int k = 0; k < 2; k++)
            if (L.keep[k].full) {
                Keep& K = L.keep[k];
                K.m.clear();
                K.used = 0;
                K.gen++;
                K.full = false;
                L.cur.base[k] = 0;
                L.cur.gen[k] = K.gen;
                logf("kept %s are full: a new buffer", k ? "indices" : "vertices");
            }
    } else
        publish_big();
}

/* at every 256th present: forgets the meshes that were not drawn for 300 presents and are not in the long-lived buffer.
 * Those in it are forgotten all at once when it is full (lv_draw_mesh). */
static void keep_sweep()
{
    const u32 now = (u32)L.n_present;
    if (now % 256) return;
    for (Keep& K : L.keep)
        for (auto it = K.m.begin(); it != K.m.end();)
            if (it->second.gen != K.gen && now - it->second.frame > 300)
                it = K.m.erase(it);
            else
                ++it;
}

struct F4 {
    float v[4];
};

static void lv_clear_color(void*, u32 s, const float c[4])
{
    Rec r;
    F4 f;
    memcpy(&f, c, 16);
    post([=](const void*) { be_clear_color(0, real(s), f.v); });
}

static void lv_clear_color_rect(void*, u32 s, const float c[4], u32 x, u32 y, u32 w, u32 h)
{
    Rec r;
    F4 f;
    memcpy(&f, c, 16);
    post([=](const void*) { be_clear_color_rect(0, real(s), f.v, x, y, w, h); });
}

static void lv_clear_depth(void*, u32 d, u32 fl, float z, u8 st)
{
    Rec r;
    post([=](const void*) { be_clear_depth(0, real(d), fl, z, st); });
}

static void lv_clear_depth_rect(void*, u32 d, u32 fl, float z, u8 st, u32 x, u32 y, u32 w, u32 h)
{
    Rec r;
    post([=](const void*) { be_clear_depth_rect(0, real(d), fl, z, st, x, y, w, h); });
}

/* the presented surface is copied at once: the game may draw into it again before Godot shows the frame */
static void show(u32 s)
{
    Obj* o = get(s, COLOR);
    if (!o) return;
    if (o->fmt != RSX_BE_FMT_R8G8B8A8) {
        static bool once;
        if (!once) {
            once = true;
            logf("presented surface has format %d: not shown", (int)o->fmt);
        }
        return;
    }
    end_list();
    if (!L.shown.is_valid() || L.shown_w != o->w || L.shown_h != o->h) {
        if (L.shown.is_valid()) S.dead_tex.push_back(L.shown);
        L.shown = make_tex(RD::DATA_FORMAT_R8G8B8A8_UNORM, o->w, o->h, 1, false,
                           RD::TEXTURE_USAGE_SAMPLING_BIT | RD::TEXTURE_USAGE_CAN_COPY_TO_BIT |
                               RD::TEXTURE_USAGE_CAN_COPY_FROM_BIT | RD::TEXTURE_USAGE_COLOR_ATTACHMENT_BIT,
                           plain_view());
        L.shown_w = o->w;
        L.shown_h = o->h;
        logf("picture for Godot's window: %ux%u", o->w, o->h);
    }
    L.hud = o->hud;
    if (S.rd->texture_copy(o->rid, L.shown, Vector3(), Vector3(), Vector3(o->w, o->h, 1), 0, 0, 0, 0) != OK) S.n_fail++;
    /* The same buffer is presented again and nothing was added to it: the picture that is up already. Only a HUD-only
     * picture says when it is finished, so any other counts as another one. */
    if (!o->hud || s != S.presented || L.n_done != L.shown_n) L.other = true;
    L.shown_n = L.n_done;
    S.presented = s;
    L.fresh = true;
}

#include "rd_post.h"

/* RSX_RD_PICK, see pick_draw in rd_draw.h; looks for the file at every 30th present */
static void pick_tick()
{
    static const char* f = getenv("RSX_RD_PICK");
    if (!f || !s_state) return;
    static int tr;
    if (tr && !--tr) {
        S.trace = false;
        logf("TRACE end");
    }
    if (S.pick_x >= 0) {
        S.pick_x = -1;
        logf("PICK end");
        return;
    }
    static u32 n;
    if (++n % 30) return;
    FILE* h = fopen(f, "r");
    if (!h) return;
    int x, y;
    const int ok = fscanf(h, "%d %d", &x, &y) == 2;
    fclose(h);
    remove(f);
    if (ok && x < 0) {
        tr = 3;
        S.trace = true;
        logf("TRACE");
        return;
    }
    if (ok) {
        S.pick_x = x;
        S.pick_y = y;
        memset(S.pick_last, 0, 16);
        logf("PICK %d %d", x, y);
    }
}

/* The game presents most pictures twice, so its finished pictures (flips) are counted, each timed by the first present
 * that shows it. */
static SRWLOCK s_flip_lock = SRWLOCK_INIT;
static unsigned s_flip_n;
static double s_flip_t;

static void flip_note(void)
{
    const unsigned n = cellGcm_flip_request_count();
    if (n == s_flip_n) return;
    AcquireSRWLockExclusive(&s_flip_lock);
    s_flip_n = n;
    s_flip_t = now_ms();
    ReleaseSRWLockExclusive(&s_flip_lock);
}

double rsx_godot_rate(void)
{
    static unsigned n0;
    static double t0;
    AcquireSRWLockShared(&s_flip_lock);
    const unsigned n = s_flip_n;
    const double t = s_flip_t;
    ReleaseSRWLockShared(&s_flip_lock);
    const double r = t0 && t > t0 ? (n - n0) * 1000.0 / (t - t0) : 0;
    n0 = n;
    t0 = t;
    return r;
}

static void lv_present(void*, u32 s)
{
    {
        Rec r;
        const unsigned flip = cellGcm_flip_request_count();
        post([=](const void*) {
            show(real(s));
            L.flip = flip;
            pick_tick();
        });
        post_record();
        publish(true);
        keep_sweep();
    }
    InterlockedIncrement(&L.n_present);
    flip_note();
    {
        const double n = now_ms(), g = L.last_present ? n - L.last_present : 0;
        L.last_present = n;
        if (g > L.gap_max) L.gap_max = g;
        if (g > 50) L.gaps50++;
        if (g > 100) L.gaps100++;
    }
    if (L.same_thread) return;
    const double t = now_ms();
    bool waited = false;
    AcquireSRWLockExclusive(&L.lock);
    while (!L.closed && L.frames > LIVE_AHEAD) {
        waited = true;
        SleepConditionVariableSRW(&L.ran, &L.lock, 200, 0);
    }
    const double w = waited ? now_ms() - t : 0.0;
    if (waited) {
        L.n_wait++;
        L.wait_ms += w;
    }
    ReleaseSRWLockExclusive(&L.lock);
    ft_row(FT_GAME, (uint32_t)L.n_present, 0.0, w);
}

static bool drain();

/* runs f on the main thread and waits for it */
template <class F> static bool lv_sync(F f)
{
    u64 want;
    {
        Rec r;
        post([=](const void*) { f(); });
        publish(false);
        AcquireSRWLockShared(&L.lock);
        want = L.seq_pub;
        ReleaseSRWLockShared(&L.lock);
    }
    if (L.same_thread) {
        while (drain()) {}
        return true;
    }
    const double t = now_ms();
    const bool ok = wait_ran(want);
    L.read_ms += now_ms() - t;
    InterlockedIncrement(&L.n_readback);
    return ok;
}

static void lv_readback(void*, u32 s, u32 x, u32 y, u32 w, u32 h, void* out, u32 pitch)
{
    lv_sync([=] { be_readback(0, real(s), x, y, w, h, out, pitch); });
}

static int lv_depth_readback(void*, u32 z, u32 x, u32 y, u32 w, u32 h, float* out, u32 pitch)
{
    static int rc;
    rc = -1;
    return lv_sync([=] { rc = be_depth_readback(0, real(z), x, y, w, h, out, pitch); }) ? rc : -1;
}

/* ---- the port's three calls and the engine's registration ---- */
static void fill_live()
{
    if (!s_live) s_live = new Live;
    if (!s_work) s_work = new Work;
    warm_load();
    list_load();
    rsx_draw_backend& b = s_be;
    memset(&b, 0, sizeof b);
    b.init = lv_init;
    b.shutdown = lv_shutdown;
    b.submit_and_wait = lv_submit;
    b.texture_create = lv_texture_create;
    b.texture_upload = lv_texture_upload;
    b.texture_release = lv_release;
    b.scene_done = lv_scene_done;
    b.target_hint = lv_target_hint;
    b.color_target_create = lv_color_create;
    b.color_target_release = lv_release;
    b.color_target_write = lv_color_write;
    b.surface_view = lv_surface_view;
    b.color_snapshot = lv_color_snapshot;
    b.depth_target_create = lv_depth_create;
    b.depth_target_release = lv_release;
    b.depth_snapshot = lv_depth_snapshot;
    b.depth_as_color = lv_depth_as_color;
    b.depth_readback = lv_depth_readback;
    b.pipeline_create = lv_pipeline_create;
    b.pipeline_release = lv_pipeline_release;
    b.bind_targets = lv_bind_targets;
    b.bind_pipeline = lv_bind_pipeline;
    b.bind_ps_constants = lv_ps_const;
    b.bind_textures = lv_bind_textures;
    b.bind_vertex_textures = lv_bind_vtextures;
    b.set_viewport = lv_viewport;
    b.set_scissor = lv_scissor;
    b.set_stencil_ref = lv_sref;
    b.set_depth_bounds = lv_bounds;
    b.set_depth_bias = lv_bias;
    b.draw = lv_draw;
    b.draw_mesh = lv_draw_mesh;
    b.mesh_find = lv_mesh_find;
    b.bind_vs_constants2 = lv_vs_const2;
    b.clear_color = lv_clear_color;
    b.clear_depth_stencil = lv_clear_depth;
    b.clear_color_rect = lv_clear_color_rect;
    b.clear_depth_stencil_rect = lv_clear_depth_rect;
    b.present = lv_present;
    b.readback = lv_readback;
}

extern "C" int rsx_godot_register(void)
{
    const char* e = getenv("GODOT_RD");
    if (!e || *e != '1') return 0;
    const char* d = getenv("GODOT_RD_SHADERC");
    if (!d || !sc::load(d)) {
        logf("GODOT_RD: no shader compiler, the D3D12 backend draws");
        return 0;
    }
    fill_live();
    post_hooks();
    rsx_draw_engine_set_backend(&s_be);
    rsx_draw_engine_set_default(1); /* before the walker or a guest thread asks rsx_draw_engine_enabled() */
    g_godot_rd = rsx_draw_engine_enabled();
    logf("GODOT_RD: the game is drawn by Godot's main RenderingDevice (engine %s)", g_godot_rd ? "on" : "OFF");
    if (!g_godot_rd) list_go("the engine is off");
    return g_godot_rd;
}

extern "C" int rsx_godot_backend_init(u32 w, u32 h, const char*)
{
#ifdef RSX_RD_LIVE
    jsp_overlay_set_output((int)w, (int)h);
#endif
    return rsx_draw_engine_init(w, h);
}

extern "C" void rsx_godot_backend_present(void) { rsx_draw_engine_present(); }

extern "C" int rsx_godot_backend_pump_messages(void) { return 0; }

/* ---- Godot's main thread ---- */
static void upload(Batch& b)
{
    for (int i = 0; i < A_N; i++) {
        Arena& a = b.ar[i];
        if (!a.used) continue;
        const u32 n = (a.used + 15) & ~15u;
        if (i >= A_KEEPV) {
            const int k = i - A_KEEPV;
            const u32 cap = k ? (u32)KEEP_I : (u32)KEEP_V;
            if (L.bufgen[k] != b.gen[k]) {
                if (k) {
                    for (auto& x : S.ia_keep) S.arrays.push_back(x.second);
                    S.ia_keep.clear();
                }
                if (L.buf[i].is_valid()) S.garbage.push_back(L.buf[i]);
                L.bufgen[k] = b.gen[k];
                L.buf[i] = k ? S.rd->index_buffer_create(cap / 4, RD::INDEX_BUFFER_FORMAT_UINT32)
                             : S.rd->vertex_buffer_create(cap);
            }
            const u32 m = n > a.cap ? a.used : n;
            if (S.rd->buffer_update(L.buf[i], b.base[k], b.base[k] + m > cap ? cap - b.base[k] : m, a.a) != OK) {
                S.n_fail++;
                logf("buffer_update failed: kept %d, %u bytes at %u", k, m, b.base[k]);
            }
            continue;
        }
        if (n > L.bufcap[i]) {
            if (L.buf[i].is_valid()) S.garbage.push_back(L.buf[i]);
            const u32 c = L.bufcap[i] = n > 4u << 20 ? n + n / 2 & ~15u : 8u << 20;
            L.buf[i] = i == A_CONST  ? S.rd->storage_buffer_create(c)
                       : i == A_VERT ? S.rd->vertex_buffer_create(c)
                                     : S.rd->index_buffer_create(c / 4, RD::INDEX_BUFFER_FORMAT_UINT32);
        }
        if (S.rd->buffer_update(L.buf[i], 0, n > a.cap ? a.used : n, a.a) != OK) {
            S.n_fail++;
            logf("buffer_update failed: %d, %u bytes", i, n);
        }
    }
}

/* runs the batches up to the presents that are waiting now; false = there was nothing */
static bool drain()
{
    const double t = now_ms();
    bool any = false;
    u32 last = 0; /* the newest picture drawn in this pass */
    AcquireSRWLockShared(&L.lock);
    int todo = (int)L.frames;
    ReleaseSRWLockShared(&L.lock);
    for (;;) {
        Batch b;
        AcquireSRWLockExclusive(&L.lock);
        const bool have = !L.pub.empty();
        if (have) {
            b = std::move(L.pub.front());
            L.pub.pop_front();
        }
        ReleaseSRWLockExclusive(&L.lock);
        if (!have) break;
        any = true;
        end_list();
        upload(b);
        if (b.present) last = b.no;
        for (Chunk& c : b.c)
            for (u32 o = 0; o < c.used;) {
                CmdHdr* q = (CmdHdr*)(c.p + o);
                o += q->size;
                q->run(q);
            }
        end_list();
        AcquireSRWLockExclusive(&L.lock);
        for (Chunk& c : b.c)
            if (c.cap == CHUNK && L.spare.size() < 64)
                L.spare.push_back(c);
            else
                _aligned_free(c.p);
        for (int i = 0; i < A_N; i++)
            if (b.ar[i].cap && L.spare_ar[i].size() < 4) {
                b.ar[i].used = 0;
                L.spare_ar[i].push_back(std::move(b.ar[i]));
            }
        L.seq_ran++;
        if (b.present) L.frames--;
        ReleaseSRWLockExclusive(&L.lock);
        WakeAllConditionVariable(&L.ran);
        /* todo is 0 when no picture was finished at the start: stop after the first one then */
        if (b.present && todo-- <= 1) break;
    }
    if (any) {
        if (L.same_thread)
            flush();
        else
            flush_live();
        const double ms = now_ms() - t;
        L.run_ms += ms;
        L.n_run++;
        if (ms > L.run_max) L.run_max = ms;
        static double part; /* a picture's work can come in several passes */
        part += ms;
        if (last) {
            ft_row(FT_GODOT, last, part, 0.0);
            part = 0.0;
        }
    }
    return any;
}

bool rsx_godot_drain(RenderingDevice* rd, RID& picture, int& w, int& h)
{
    if (!s_state) {
        s_state = new State;
        S.rd = rd;
        state_open();
        logf("device: %s", rd->get_device_name().utf8().get_data());
    }
    warm_begin();
    L.fresh = L.other = false;
    work_take();
    warm_look();
    drain();
    picture = L.shown;
    w = (int)L.shown_w;
    h = (int)L.shown_h;
    return L.fresh;
}

void rsx_godot_close(void)
{
    rsx_godot_prepare_skip();
    AcquireSRWLockExclusive(&L.lock);
    L.closed = true;
    ReleaseSRWLockExclusive(&L.lock);
    WakeAllConditionVariable(&L.ran);
    work_close();
    if (s_state && S.rd) {
        end_list();
        flush_live();
        if (L.shown.is_valid()) S.rd->free_rid(L.shown);
        L.shown = RID();
    }
}

void rsx_godot_hud_only(int on) { rsx_draw_engine_hud_only(on); }

void rsx_godot_split_live(int on) { s_split_live = on; }

int rsx_godot_picture_is_hud(void) { return s_live && L.hud; }

int rsx_godot_picture_is_other(void) { return !s_live || L.other; }

void rsx_godot_stats(Dictionary& d)
{
    d["flip"] = (int64_t)L.flip;
    d["presents"] = (int64_t)L.n_present;
    d["readbacks"] = (int64_t)L.n_readback;
    d["readback_ms"] = L.read_ms;
    d["waits"] = (int64_t)L.n_wait;
    d["wait_ms"] = L.wait_ms;
    d["runs"] = (int64_t)L.n_run;
    d["run_ms_avg"] = L.n_run ? L.run_ms / L.n_run : 0.0;
    d["run_ms_max"] = L.run_max;
    d["mb"] = (double)L.bytes / 1048576.0;
    L.run_ms = L.run_max = 0;
    L.n_run = 0;
    L.bytes = 0;
    {
        u32 c[4];
        rsx_draw_engine_cache_stats(c);
        d["index_hits"] = (int64_t)c[0];
        d["index_misses"] = (int64_t)c[1];
        d["program_hits"] = (int64_t)c[2];
        d["program_misses"] = (int64_t)c[3];
        rsx_draw_engine_left_out(c);
        d["dropped"] = (int64_t)c[0];
        d["no_texture"] = (int64_t)c[1];
    }
    d["mesh_kept"] = (int64_t)L.n_kept;
    d["mesh_again"] = (int64_t)L.n_again;
    d["mesh_new"] = (int64_t)L.n_new;
    d["mesh_new_mb"] = (double)L.new_bytes / 1048576.0;
    d["kept_v_mb"] = L.keep[0].used / 1048576.0;
    d["kept_i_mb"] = L.keep[1].used / 1048576.0;
    d["compiled"] = (int64_t)L.n_comp;
    d["compile_ms"] = L.comp_ms;
    d["compile_max"] = L.comp_max;
    d["gap_max"] = L.gap_max;
    d["gaps_50ms"] = (int64_t)L.gaps50;
    d["gaps_100ms"] = (int64_t)L.gaps100;
    L.gap_max = 0;
    L.gaps50 = L.gaps100 = 0;
    {
        u32 c[4];
        rsx_draw_engine_hud_stats(c);
        d["hud_frames"] = (int64_t)c[0];
        d["hud_left_out"] = (int64_t)c[1];
        d["hud_lost"] = (int64_t)c[2];
        d["hud_on"] = (int64_t)c[3];
    }
    if (!s_state) return;
    d["shader_ms"] = S.mk_ms;
    d["shader_max"] = S.mk_max;
    d["variant_ms"] = S.var_ms;
    d["variant_max"] = S.var_max;
    d["waiting_draws"] = S.n_pending;
    if (s_work) d["queue_most"] = (int64_t)s_work->most;
    d["draws"] = S.n_draw;
    d["skipped"] = S.n_skip;
    d["draw_lists"] = S.n_lists;
    d["pipelines"] = S.n_pipes;
    d["variants"] = S.n_variants;
    d["textures"] = S.n_tex;
    d["targets"] = S.n_targets;
    d["snapshots"] = S.n_snap;
    d["depth_copies"] = S.n_zblit;
    d["depth_copy_mpx"] = (double)S.zblit_px / 1e6;
    d["failures"] = S.n_fail;
    {
        size_t np = 0;
        for (auto& e : S.pool) np += e.second.size();
        d["pool"] = (int64_t)np;
    }
    /* what can grow in a long match */
    d["vram_tex_mb"] = (double)S.rd->get_memory_usage(RD::MEMORY_TEXTURES) / 1048576.0;
    d["vram_buf_mb"] = (double)S.rd->get_memory_usage(RD::MEMORY_BUFFERS) / 1048576.0;
    d["vram_mb"] = (double)S.rd->get_memory_usage(RD::MEMORY_TOTAL) / 1048576.0;
    d["objects"] = (int64_t)S.obj.size();
    d["views"] = (int64_t)S.vcache.size();
    d["index_arrays"] = (int64_t)S.ia_keep.size();
    d["constant_sets"] = (int64_t)S.con_sets.size();
    d["spare_mb"] = [] {
        size_t n = 0;
        AcquireSRWLockShared(&L.lock);
        for (auto& c : L.spare) n += c.cap;
        ReleaseSRWLockShared(&L.lock);
        return (double)n / 1048576.0;
    }();
    {
        /* memory on the CPU side: programs' text and code, textures waiting for upload, what textures gave back,
         * recording buffers */
        size_t keep = 0, held = 0, gone = 0, ar = 0;
        for (auto& p : S.pipe)
            if (p.used) keep += (size_t)p.v.size() + (p.ps ? p.ps->size() : 0);
        for (auto& o : S.obj) {
            gone += o.let_go;
            for (auto& f : o.face_data) held += f.capacity();
        }
        AcquireSRWLockShared(&L.lock);
        for (auto& k : L.spare_ar)
            for (auto& a : k) ar += a.cap;
        ReleaseSRWLockShared(&L.lock);
        d["pipe_cpu_mb"] = keep / 1048576.0;
        d["tex_wait_mb"] = held / 1048576.0;
        d["tex_freed_mb"] = gone / 1048576.0;
        d["arena_mb"] = ar / 1048576.0;
        d["samplers"] = (int64_t)S.samp.size();
    }
    if (s_warm) {
        d["warm_known"] = (int64_t)s_warm->total;
        d["warm_left"] = (int64_t)s_warm->left;
        d["warm_ms"] = s_warm->took;
        d["warm_hits"] = (int64_t)s_warm->hits;
        d["warm_new"] = (int64_t)s_warm->fresh;
        d["list_made"] = (int64_t)s_warm->made;
    }
    d["texture_sets"] = (int64_t)S.tex_sets.size();
    d["sampler_sets"] = (int64_t)S.samp_sets.size();
    d["framebuffers"] = (int64_t)S.fbs.size();
}
