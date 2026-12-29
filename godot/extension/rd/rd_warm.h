/* rd_warm.h -- programs known from earlier starts are made again right at the start, before the game asks for them.
 * Included by rd_backend.cpp only. Needs RSX_RD_CACHE=<folder>; RSX_RD_WARM=0 switches it off.
 * <folder>/programs_v1.bin holds one record per program (its two texts and its state), one per pipeline made from it
 * (the formats it draws to and the rest of its key) and one per recipe (what the texts were made from, used only by
 * make_list.py). It is written on the player's own PC while playing. A record is appended with one write, so two games
 * can share the file; a damaged end is cut off at the next start.
 *
 * A PC where the game never ran has no such file. For it there is a list that can be shipped, RSX_RD_LIST=<text file>:
 * it holds no program, only what each one is made from, in numbers (rsx_program_recipe, render state, vertex layout,
 * target formats), and the programs' hashes with the place in the game's own files where they lie. find_programs.py
 * copies them from there to <folder>/ucode_v1.bin. With both files the texts are made here and the rest goes the same
 * way. When 50 or more of them are new here, the game waits until everything is there or somebody skips it. */
#pragma once

/* These three are written to the file as they are: another size makes it another version (warm_load compares them).
 * make_list.py knows them too. */

/* one attachment of a framebuffer */
struct WarmAtt {
    u32 fmt, samples;
    u64 usage;
};

/* one pipeline of a program: what VarKey (rd_draw.h) holds, with the framebuffer format spelled out */
struct WarmVar {
    u32 topo, sref;
    float b[2], bias[2];
    u32 n, na; /* colour attachments, all attachments */
    WarmAtt a[5];
};

/* one program: rtc = how many targets it draws to; the two texts follow it in the file */
struct WarmProg {
    u64 key;
    rsx_be_render_state rs;
    rsx_vertex_layout_plan lay;
    u32 stride, rtc, vs_len, ps_len;
};

struct Noted;

/* programs with the same two texts, made together: they share their shader (rd_draw.h) */
struct WarmGroup {
    std::vector<Noted*> all;
    volatile LONG taken = 0; /* a worker has it */
};

struct Noted {
    WarmProg p;
    std::string vs, ps;
    std::vector<WarmVar> var;
    bool fresh = false; /* from the shipped list, not in the file yet */
    std::shared_ptr<WarmGroup> group;
    int state = 0; /* 1 made, 2 failed */
    u32 pipe = 0;
    std::vector<u32> wait; /* the engine's numbers of it, when the game asked before it was ready */
};

struct Warm {
    /* filled before the game draws; its keys never change after that, so the game's thread may look without a lock */
    std::unordered_map<u64, std::unique_ptr<Noted>> known;
    /* the records in the file: a program by its key (always odd, see warm_key), pipelines and recipes by an even hash;
     * main thread */
    std::unordered_set<u64> seen;
    HANDLE f = INVALID_HANDLE_VALUE;
    u32 total = 0, left = 0, vars = 0, hits = 0, fresh = 0;
    double t0 = 0, took = 0;
    bool begun = false;
    volatile LONG hold = 0; /* the game waits for `go` */
    HANDLE go = nullptr;
    u32 listed = 0, made = 0, no_ucode = 0; /* the shipped list: programs in it, new ones, ones that cannot be made */
    double list_ms = 0;
};

static Warm* s_warm;

/* the kinds of record ("DRP1", "DRV1", "DRR1" in the file). WARM_MOST: with more programs than this the file is begun
 * anew at the next start; no program is added once it holds twice as many records of all kinds */
enum : u32 { WARM_PROG = 0x31505244u, WARM_VAR = 0x31565244u, WARM_REC = 0x31525244u, WARM_MOST = 6000 };

static u64 warm_hash(const void* d, size_t n, u64 h = 14695981039346656037ull)
{
    const u8* p = (const u8*)d;
    for (size_t i = 0; i < n; i++) h = (h ^ p[i]) * 1099511628211ull;
    return h;
}

static u64 warm_key(const std::string& vs, const std::string& ps, const rsx_be_render_state* rs,
                    const rsx_vertex_layout_plan* lay, u32 stride, u32 rtc)
{
    u64 h = warm_hash(vs.data(), vs.size());
    h = warm_hash(ps.data(), ps.size(), h);
    h = rsx_draw_engine_hash_render_state(rs, h);
    h = warm_hash(&lay->mask, 4, h);
    h = warm_hash(&lay->count, 1, h);
    h = warm_hash(&stride, 4, h);
    return warm_hash(&rtc, 4, h) | 1;
}

static void warm_append(u32 kind, const std::string& body)
{
    if (!s_warm || s_warm->f == INVALID_HANDLE_VALUE) return;
    std::string r;
    const u32 head[2] = { kind, (u32)body.size() };
    const u64 h = warm_hash(body.data(), body.size());
    r.append((const char*)head, 8);
    r.append((const char*)&h, 8);
    r += body;
    DWORD w = 0;
    if (!WriteFile(s_warm->f, r.data(), (DWORD)r.size(), &w, nullptr) || w != r.size()) {
        logf("programs: the list cannot be written");
        CloseHandle(s_warm->f);
        s_warm->f = INVALID_HANDLE_VALUE;
    }
}

static void warm_note_prog(u64 key, const std::string& vs, const std::string& ps, const rsx_be_render_state& rs,
                           const rsx_vertex_layout_plan& lay, u32 stride, u32 rtc)
{
    if (!s_warm || s_warm->seen.size() >= WARM_MOST * 2u || !s_warm->seen.insert(key).second) return;
    WarmProg p;
    memset(&p, 0, sizeof p);
    p.key = key;
    p.rs = rs;
    p.lay = lay;
    p.stride = stride;
    p.rtc = rtc;
    p.vs_len = (u32)vs.size();
    p.ps_len = (u32)ps.size();
    s_warm->fresh++;
    warm_append(WARM_PROG, std::string((const char*)&p, sizeof p) + vs + ps);
}

static void warm_note_var(u64 key, const WarmVar& v)
{
    if (!s_warm || !s_warm->seen.count(key) || !s_warm->seen.insert(warm_hash(&v, sizeof v, key) & ~1ull).second)
        return;
    warm_append(WARM_VAR, std::string((const char*)&key, 8) + std::string((const char*)&v, sizeof v));
}

/* what the texts were made from: only for the tool that writes the shipped list */
static void warm_note_recipe(u64 key, const rsx_program_recipe& r)
{
    if (!s_warm || !s_warm->seen.insert(warm_hash(&r, sizeof r, key) & ~1ull).second) return;
    warm_append(WARM_REC, std::string((const char*)&key, 8) + std::string((const char*)&r, sizeof r));
}

/* a whole file; empty when there is none */
static std::string read_all(const std::string& path)
{
    std::string a;
    const std::wstring wide = sc::file_path(path.c_str());
    FILE* f = wide.empty() ? nullptr : _wfopen(wide.c_str(), L"rb");
    if (!f) return a;
    fseek(f, 0, SEEK_END);
    const long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (n > 0) {
        a.resize((size_t)n);
        a.resize(fread(&a[0], 1, (size_t)n, f));
    }
    fclose(f);
    return a;
}

/* reads the list and opens it for adding; before the engine draws */
static void warm_load()
{
    const char *dir = getenv("RSX_RD_CACHE"), *e = getenv("RSX_RD_WARM");
    if (s_warm || !dir || !*dir || (e && *e == '0')) return;
    s_warm = new Warm;
    Warm& W = *s_warm;
    const std::wstring folder = sc::file_path(dir);
    if (folder.empty()) return;
    CreateDirectoryW(folder.c_str(), nullptr);
    const std::string path = std::string(dir) + "/programs_v1.bin";
    const std::wstring wide = sc::file_path(path.c_str());
    if (wide.empty()) return;
    std::string all = read_all(path);
    const u32 sizes[4] = { 2 | (u32)sizeof(rsx_program_recipe) << 8, (u32)sizeof(WarmProg), (u32)sizeof(WarmVar),
                           (u32)sizeof(rsx_be_render_state) };
    size_t at = 16;
    bool good = all.size() >= 16 && !memcmp(all.data(), sizes, 16);
    if (good)
        while (at + 16 <= all.size()) {
            u32 head[2];
            u64 h;
            memcpy(head, &all[at], 8);
            memcpy(&h, &all[at + 8], 8);
            if (head[1] > all.size() - at - 16) break;
            const char* b = all.data() + at + 16;
            if (warm_hash(b, head[1]) != h) break;
            if (head[0] == WARM_PROG && head[1] >= sizeof(WarmProg)) {
                auto n = std::make_unique<Noted>();
                memcpy(&n->p, b, sizeof(WarmProg));
                if ((u64)n->p.vs_len + n->p.ps_len + sizeof(WarmProg) != head[1]) break;
                n->vs.assign(b + sizeof(WarmProg), n->p.vs_len);
                n->ps.assign(b + sizeof(WarmProg) + n->p.vs_len, n->p.ps_len);
                const u64 k = n->p.key;
                if (W.seen.insert(k).second) W.known[k] = std::move(n);
            } else if (head[0] == WARM_VAR && head[1] == 8 + sizeof(WarmVar)) {
                u64 k;
                WarmVar v;
                memcpy(&k, b, 8);
                memcpy(&v, b + 8, sizeof v);
                auto it = W.known.find(k);
                if (it != W.known.end() && v.na <= 5 && v.n <= v.na && v.topo < 6 &&
                    W.seen.insert(warm_hash(&v, sizeof v, k) & ~1ull).second)
                    it->second->var.push_back(v);
            } else if (head[0] == WARM_REC && head[1] == 8 + sizeof(rsx_program_recipe)) {
                u64 k;
                memcpy(&k, b, 8);
                W.seen.insert(warm_hash(b + 8, sizeof(rsx_program_recipe), k) & ~1ull);
            } else
                break;
            at += 16 + head[1];
        }
    if (W.known.size() > WARM_MOST) {
        good = false;
        W.known.clear();
        W.seen.clear();
        logf("programs: the list is full, a new one is begun");
    }
    const bool cut = good && at < all.size();
    if (cut) logf("programs: the end of the list is damaged, cut off at %zu of %zu bytes", at, all.size());
    if (!good || cut)
        if (FILE* f = _wfopen(wide.c_str(), L"wb")) {
            if (good)
                fwrite(all.data(), 1, at, f);
            else
                fwrite(sizes, 1, 16, f);
            fclose(f);
        }
    W.f = CreateFileW(wide.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0,
                      nullptr);
    if (W.f == INVALID_HANDLE_VALUE) logf("cannot open the program list (Windows error %lu)", GetLastError());
}
