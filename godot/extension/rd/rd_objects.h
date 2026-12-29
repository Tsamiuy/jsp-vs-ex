/* rd_objects.h -- textures, colour targets, depth targets, views and clears on RenderingDevice.
 * Included by rd_backend.cpp only. */
#pragma once

enum Kind { FREE = 0, TEXTURE, COLOR, DEPTH, VIEW };

/* w, h are the texture's own size; k: how many of its pixels, across and down, make one of the
 * game's (target_scale in rd_live.h) */
struct DepthVer {
    u32 w, h;
    RID rid;
    u32 k = 1;
};

/* whatever the engine has a number for. VIEW: a colour target seen through another channel order (`surface`: which
 * target). DEPTH keeps one texture per size it was bound at (`ver`). */
struct Obj {
    Kind kind = FREE;
    rsx_be_format fmt = RSX_BE_FMT_NONE;
    u32 w = 0, h = 0, k = 1, mips = 1, faces = 1;
    bool cube = false;
    RID rid;
    u32 surface = 0, remap = 0, rsx_fmt = 0;
    std::vector<std::vector<u8>> face_data; /* a texture's bytes until its first use, see sync_texture */
    std::vector<u32> mip_off;
    u32 let_go = 0; /* bytes given back after the upload */
    bool dirty = false;
    bool hud = false; /* this display buffer holds a HUD-only picture */
    std::vector<DepthVer> ver;
    u32 cur = 0; /* the one of `ver` with the live contents */
};

/* a program pair with its render state. RenderingDevice wants more than that in a pipeline (the framebuffer format, the
 * stencil reference ...), so each one has `variants`. */
struct Pipe {
    bool used = false;
    bool split = false; /* the program declares its texture units one by one */
    u32 cubes = 0; /* units that are cube maps */
    RID shader;
    rsx_be_render_state rs;
    u32 stride = 0, rt_count = 1;
    u32 tag = 0; /* number of its text file, RSX_RD_SHADERS */
    int64_t vfmt = -1;
    /* outs: targets the pixel program writes; sets: descriptor sets it uses; cstage: which stages read constants */
    u32 inputs = 0, outs = 1, sets = 0, cstage = 0;
    bool push = false;
    std::map<std::string, RID> variants;
    std::set<std::string> making; /* variants a worker thread is making */
    int busy = 0; /* jobs that still point at this Pipe */
    RID twin; /* the same program for HUD-only frames, see fit_outputs */
    u64 share = 0, twin_share = 0; /* where the two shaders lie in s_shared (rd_draw.h), 0 = this Pipe's own */
    int twin_state = 0; /* 0 not asked for, 1 being made, 2 done (or failed: twin not valid) */
    std::shared_ptr<std::string> ps; /* the pixel text and the vertex code: the twin is made from them */
    PackedByteArray v;
    u64 note = 0; /* its key in rd_warm.h */
};

/* everything of the be_* layer; only the thread that owns the device touches it */
struct State {
    /* HUD-only frames (rd_post.h): the HUD's target while such a frame draws into it, and the picture beside it that
     * holds how much of the scene is still seen */
    u32 hud_s = 0;
    RID hud_t;
    u32 hud_w = 0, hud_h = 0;
    /* the whole frame before the first HUD-only one: the HUD's target (0 = not such a frame), how many of its draws are
     * not ready for HUD-only frames, and how many draws were checked */
    u32 hud_warm = 0, warm_miss = 0, warm_n = 0;
    int64_t n_zblit = 0; /* depth copies between sizes */
    u64 zblit_px = 0;
    int pick_x = -1, pick_y = 0; /* rd_draw.h, pick_draw */
    u8 pick_last[16] = {};
    RID pick_tex[2];
    /* the driver copies depth textures (Vulkan); Godot's D3D12 driver refuses CAN_COPY_TO on them: drawn instead */
    bool zcopy = true;
    RD::DataFormat zfmt = RD::DATA_FORMAT_D32_SFLOAT_S8_UINT;
    float vp[4] = {};
    bool trace = getenv("RSX_RD_TRACE") != nullptr; /* one log line per draw */
    RD* rd = nullptr;
    std::deque<Obj> obj;
    /* deque: they stay where they are when more are made (a depth copy inside a draw makes a pipeline) */
    std::deque<Pipe> pipe;
    bool d3d12 = false;
    RID dummy, dummy_cube, dummy_samp;
    RID last_samp[16]; /* the sampler each unit had last: fills units a draw does not use */
    std::map<std::string, std::string> samp_alias; /* used samplers of a draw -> the set in samp_sets that has them */
    std::map<std::string, RID> samp;
    std::map<std::string, RID> fbs;

    struct SetEntry {
        RID r;
        u32 used = 0;
        u64 id[20] = {};
        u32 vm = 0;
    };

    std::map<std::string, SetEntry> tex_sets, samp_sets, con_sets; /* swept when unused */

    struct Pooled {
        RID r;
        u32 since;
    };

    std::map<u64, std::vector<Pooled>> pool; /* colour textures of released snapshots and targets, by format and size */
    std::map<std::pair<u64, u32>, RID> vcache; /* views by texture and crossbar; they live as long as their texture */
    u32 frame = 0;
    /* to be freed after the frame, in this order: index arrays go before the buffers they are made of */
    std::vector<RID> sets, arrays, garbage, dead_tex;
    std::map<int64_t, std::vector<WarmAtt>> ff_att; /* what each framebuffer format is made of, for rd_warm.h */
    std::unordered_map<u64, RID> ia_keep; /* index arrays in the long-lived index buffer, by first index and count */

    /* what the open draw list has bound: a call into Godot is saved when the next draw has the same */
    struct {
        RID pl, set[3], vb, ia;
        u32 voff = 0, nv = 0;
        int64_t vfmt = -1;
        u32 sc[4] = {};
        bool has_sc = false;
    } now;

    PackedByteArray push_a;
    TypedArray<RID> vb_a;
    PackedInt64Array vo_a; /* reused, so that a draw allocates nothing for them */
    int64_t list = 0;
    bool open = false;
    std::string list_key;
    u32 rt[4] = {}, nrt = 0, depth = 0, pipeline = 0, sc[4] = {}, sref = 0;
    float bounds[2] = { 0, 1 }, bias[2] = {};
    bool have_sc = false;
    std::vector<u8> vs, ps; /* constants of the next be_draw (self test, depth conversions) */
    u32 tex[16] = {}, tmask = 0, vtex[4] = {}, vmask = 0;
    rsx_be_sampler_desc sd[16] = {}, vsd[4] = {};
    u32 presented = 0;
    u32 n_draw = 0, n_skip = 0, n_lists = 0, n_pipes = 0, n_variants = 0, n_tex = 0, n_targets = 0, n_fail = 0,
        n_snap = 0, n_pending = 0;
    bool pipe_wait = false; /* the bound program is still being made: its draws are left out */
    double var_ms = 0, var_max = 0, mk_ms = 0, mk_max = 0;
    std::set<std::string> warned;
};

/* made at the first drain (or in RsxRD::init): Godot's types cannot be constructed while the DLL loads */
static State* s_state;
#define S (*s_state)

static void warn_once(const char* what)
{
    S.n_skip++;
    if (S.warned.insert(what).second) logf("skipped: %s", what);
}

struct FmtInfo {
    RD::DataFormat f;
    u32 bpp, block;
};

static FmtInfo fmt_info(rsx_be_format f)
{
    switch (f) {
    case RSX_BE_FMT_R8: return { RD::DATA_FORMAT_R8_UNORM, 1, 0 };
    case RSX_BE_FMT_R8G8: return { RD::DATA_FORMAT_R8G8_UNORM, 2, 0 };
    case RSX_BE_FMT_BC1: return { RD::DATA_FORMAT_BC1_RGBA_UNORM_BLOCK, 0, 8 };
    case RSX_BE_FMT_BC2: return { RD::DATA_FORMAT_BC2_UNORM_BLOCK, 0, 16 };
    case RSX_BE_FMT_BC3: return { RD::DATA_FORMAT_BC3_UNORM_BLOCK, 0, 16 };
    case RSX_BE_FMT_BC4: return { RD::DATA_FORMAT_BC4_UNORM_BLOCK, 0, 8 };
    case RSX_BE_FMT_BC7: return { RD::DATA_FORMAT_BC7_UNORM_BLOCK, 0, 16 };
    case RSX_BE_FMT_R16: return { RD::DATA_FORMAT_R16_UNORM, 2, 0 };
    case RSX_BE_FMT_R16G16: return { RD::DATA_FORMAT_R16G16_UNORM, 4, 0 };
    case RSX_BE_FMT_R16G16F: return { RD::DATA_FORMAT_R16G16_SFLOAT, 4, 0 };
    case RSX_BE_FMT_R16G16B16A16F: return { RD::DATA_FORMAT_R16G16B16A16_SFLOAT, 8, 0 };
    case RSX_BE_FMT_R32F: return { RD::DATA_FORMAT_R32_SFLOAT, 4, 0 };
    case RSX_BE_FMT_R32G32B32A32F: return { RD::DATA_FORMAT_R32G32B32A32_SFLOAT, 16, 0 };
    default: return { RD::DATA_FORMAT_R8G8B8A8_UNORM, 4, 0 };
    }
}

static u32 row_bytes_of(const FmtInfo& i, u32 w) { return i.block ? (w + 3) / 4 * i.block : w * i.bpp; }

static u32 rows_of(const FmtInfo& i, u32 h) { return i.block ? (h + 3) / 4 : h; }

static u32 alloc_obj()
{
    if (S.obj.empty()) S.obj.resize(1);
    for (u32 i = 1; i < S.obj.size(); i++)
        if (S.obj[i].kind == FREE) return i;
    S.obj.emplace_back();
    return (u32)S.obj.size() - 1;
}

static Obj* get(u32 h, Kind k) { return h && h < S.obj.size() && S.obj[h].kind == k ? &S.obj[h] : nullptr; }

static void end_list()
{
    if (S.open) {
        S.rd->draw_list_end();
        S.open = false;
    }
}

/* after a frame; free_rid on Godot's main device waits by itself until the GPU is done with it */
static void drop_used()
{
    /* After anything is freed Godot draws a second time, even with its render loop off: a few small things wait up to
     * 32 frames and go together. */
    if (S.frame % 32 == 0 || S.sets.size() > 64 || S.arrays.size() > 4096 || S.garbage.size() > 16 ||
        S.dead_tex.size() > 32) {
        for (RID r : S.sets)
            if (S.rd->uniform_set_is_valid(r)) S.rd->free_rid(r);
        for (RID r : S.arrays) S.rd->free_rid(r);
        for (RID r : S.garbage) S.rd->free_rid(r);
        for (RID r : S.dead_tex) S.rd->free_rid(r);
        S.sets.clear();
        S.arrays.clear();
        S.garbage.clear();
        S.dead_tex.clear();
    }
    /* D3D12 has 2048 sampler descriptors in all, about 100 sets of 16 to 20: from 48 sets on, the ones not used for 4
     * frames go at once. The 256 frames of the sweep below would let a busy fight fill the heap. */
    if (S.samp_sets.size() > 48)
        for (auto it = S.samp_sets.begin(); it != S.samp_sets.end();) {
            if (S.frame - it->second.used < 4) {
                ++it;
                continue;
            }
            if (S.rd->uniform_set_is_valid(it->second.r)) S.rd->free_rid(it->second.r);
            it = S.samp_sets.erase(it);
            S.samp_alias.clear();
        }
    if (++S.frame % 64) return;
    S.samp_alias.clear();
    for (auto* m : { &S.tex_sets, &S.samp_sets, &S.con_sets })
        for (auto it = m->begin(); it != m->end();) {
            const bool ok = S.rd->uniform_set_is_valid(it->second.r);
            if (ok && S.frame - it->second.used < 256) {
                ++it;
                continue;
            }
            if (ok) S.rd->free_rid(it->second.r);
            it = m->erase(it);
        }
    for (auto& k : S.pool)
        for (size_t i = 0; i < k.second.size();)
            if (S.frame - k.second[i].since > 256) {
                S.rd->free_rid(k.second[i].r);
                k.second[i] = k.second.back();
                k.second.pop_back();
            } else
                i++;
    for (auto it = S.vcache.begin(); it != S.vcache.end();)
        if (S.rd->texture_is_valid(it->second))
            ++it;
        else
            it = S.vcache.erase(it);
    for (auto it = S.fbs.begin(); it != S.fbs.end();)
        if (S.rd->framebuffer_is_valid(it->second))
            ++it;
        else
            it = S.fbs.erase(it);
}

/* a device of our own (tests) */
static void flush()
{
    end_list();
    S.rd->submit();
    S.rd->sync();
    drop_used();
}

/* Godot's main device: Godot submits */
static void flush_live()
{
    end_list();
    drop_used();
}

static Ref<RDTextureView> plain_view()
{
    Ref<RDTextureView> v;
    v.instantiate();
    return v;
}

static Ref<RDTextureView> view_of(u32 remap, u32 rsx_fmt)
{
    Ref<RDTextureView> v = plain_view();
    u8 sel[4];
    rsx_texture_component_remap(remap, rsx_fmt & 0x9Fu, sel);
    auto sw = [](u8 s) {
        return s < 4                ? (RD::TextureSwizzle)(RD::TEXTURE_SWIZZLE_R + s)
               : s == RSX_REMAP_ONE ? RD::TEXTURE_SWIZZLE_ONE
                                    : RD::TEXTURE_SWIZZLE_ZERO;
    };
    v->set_swizzle_a(sw(sel[0]));
    v->set_swizzle_r(sw(sel[1]));
    v->set_swizzle_g(sw(sel[2]));
    v->set_swizzle_b(sw(sel[3]));
    return v;
}

static RID make_tex(RD::DataFormat f, u32 w, u32 h, u32 mips, bool cube, uint64_t usage, const Ref<RDTextureView>& v,
                    const TypedArray<PackedByteArray>& data = TypedArray<PackedByteArray>())
{
    Ref<RDTextureFormat> t;
    t.instantiate();
    t->set_format(f);
    t->set_width(w);
    t->set_height(h);
    t->set_depth(1);
    t->set_mipmaps(mips);
    t->set_array_layers(cube ? 6 : 1);
    t->set_texture_type(cube ? RD::TEXTURE_TYPE_CUBE : RD::TEXTURE_TYPE_2D);
    t->set_usage_bits((BitField<RD::TextureUsageBits>)usage);
    RID r = S.rd->texture_create(t, v, data);
    if (!r.is_valid()) {
        S.n_fail++;
        logf("texture_create failed: format %d %ux%u mips %u", (int)f, w, h, mips);
    }
    return r;
}

/* ---- textures ---- */
static u32 be_texture_create(void*, rsx_be_format fmt, u32 w, u32 h, u32 mips, u32 faces, u32 remap, u32 rsx_fmt)
{
    const FmtInfo i = fmt_info(fmt);
    u32 maxm = 1;
    while ((w >> maxm) || (h >> maxm)) maxm++;
    if (!mips) mips = 1;
    if (mips > maxm) mips = maxm;
    RID r = make_tex(i.f, w, h, mips, faces == 6, RD::TEXTURE_USAGE_SAMPLING_BIT | RD::TEXTURE_USAGE_CAN_UPDATE_BIT,
                     view_of(remap, rsx_fmt));
    if (!r.is_valid()) return 0;
    const u32 hd = alloc_obj();
    Obj& o = S.obj[hd];
    o = Obj();
    o.kind = TEXTURE;
    o.fmt = fmt;
    o.w = w;
    o.h = h;
    o.mips = mips;
    o.faces = faces == 6 ? 6 : 1;
    o.cube = faces == 6;
    o.rid = r;
    u32 off = 0;
    for (u32 m = 0; m < mips; m++) {
        o.mip_off.push_back(off);
        off += row_bytes_of(i, w >> m ? w >> m : 1) * rows_of(i, h >> m ? h >> m : 1);
    }
    o.mip_off.push_back(off);
    o.face_data.assign(o.faces, std::vector<u8>(off, 0));
    o.dirty = true;
    S.n_tex++;
    return hd;
}

static void be_texture_upload(void*, u32 texture, u32 face, u32 mip, u32, u32, const void* src, u32 row_bytes, u32 rows)
{
    Obj* o = get(texture, TEXTURE);
    if (!o || !src || face >= o->faces || mip >= o->mips) return;
    if (o->face_data.empty()) {
        S.n_fail++;
        logf("texture upload after the first draw left out: %ux%u level %u", o->w, o->h, mip);
        return;
    }
    const u32 tight = row_bytes_of(fmt_info(o->fmt), o->w >> mip ? o->w >> mip : 1);
    const u32 n = tight < row_bytes ? tight : row_bytes, cap = (o->mip_off[mip + 1] - o->mip_off[mip]) / tight;
    for (u32 y = 0; y < rows && y < cap; y++)
        memcpy(o->face_data[face].data() + o->mip_off[mip] + y * tight, (const u8*)src + (size_t)y * row_bytes, n);
    o->dirty = true;
}

/* RenderingDevice replaces a layer with all its levels at once, so an upload waits until the first use */
static void sync_texture(u32 h)
{
    Obj* o = get(h, TEXTURE);
    if (!o || !o->dirty) return;
    end_list();
    for (u32 f = 0; f < o->faces; f++) {
        PackedByteArray a;
        a.resize((int64_t)o->face_data[f].size());
        memcpy(a.ptrw(), o->face_data[f].data(), o->face_data[f].size());
        if (S.rd->texture_update(o->rid, f, a) != OK) {
            S.n_fail++;
            logf("texture_update failed: fmt %d %ux%u mips %u", (int)o->fmt, o->w, o->h, o->mips);
        }
        o->let_go += (u32)o->face_data[f].size();
    }
    o->dirty = false;
    /* The bytes are on the card now. The engine makes a new texture for changed contents (texture_upload_ordered is 0
     * here), so nothing writes into this one again. */
    std::vector<std::vector<u8>>().swap(o->face_data);
}

static u64 pool_key(rsx_be_format f, u32 w, u32 h) { return (u64)f << 40 | (u64)w << 20 | h; }

static void release(u32 h)
{
    if (!h || h >= S.obj.size() || S.obj[h].kind == FREE) return;
    const Kind k = S.obj[h].kind;
    if (k == COLOR || k == DEPTH) {
        end_list();
        for (u32 i = 1; i < S.obj.size(); i++)
            if (S.obj[i].kind == VIEW && S.obj[i].surface == h) S.obj[i] = Obj();
    }
    if (k == COLOR)
        S.pool[pool_key(S.obj[h].fmt, S.obj[h].w, S.obj[h].h)].push_back(
            { S.obj[h].rid, S.frame }); /* snapshots come every frame: the same textures keep their sets */
    else if (k != VIEW && S.obj[h].rid.is_valid())
        S.dead_tex.push_back(S.obj[h].rid);
    for (auto& v : S.obj[h].ver)
        if (v.rid.is_valid()) S.dead_tex.push_back(v.rid);
    S.obj[h] = Obj();
}

static void be_release(void*, u32 h) { release(h); }

/* ---- colour targets ---- */
static const uint64_t COPY_USE =
    RD::TEXTURE_USAGE_SAMPLING_BIT | RD::TEXTURE_USAGE_CAN_COPY_FROM_BIT | RD::TEXTURE_USAGE_CAN_COPY_TO_BIT;
static const uint64_t COLOR_USE = COPY_USE | RD::TEXTURE_USAGE_COLOR_ATTACHMENT_BIT | RD::TEXTURE_USAGE_CAN_UPDATE_BIT;
static const uint64_t DEPTH_USE = COPY_USE | RD::TEXTURE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;

static u32 new_color(rsx_be_format fmt, u32 w, u32 h, u32 k = 1)
{
    std::vector<State::Pooled>& pl = S.pool[pool_key(fmt, w, h)];
    RID r;
    if (!pl.empty()) {
        r = pl.back().r;
        pl.pop_back();
    } else
        r = make_tex(fmt_info(fmt).f, w, h, 1, false, COLOR_USE, plain_view());
    if (!r.is_valid()) return 0;
    const u32 hd = alloc_obj();
    Obj& o = S.obj[hd];
    o = Obj();
    o.kind = COLOR;
    o.fmt = fmt;
    o.w = w;
    o.h = h;
    o.k = k;
    o.rid = r;
    return hd;
}

static void be_color_write(void*, u32 surface, u32 x, u32 y, u32 w, u32 h, const void* rows, u32 row_bytes)
{
    Obj* o = get(surface, COLOR);
    if (!o || !rows) return;
    const FmtInfo i = fmt_info(o->fmt);
    std::vector<u8> big;
    if (const u32 k = o->k; k > 1) { /* every pixel k x k times */
        if (row_bytes < w * i.bpp) return;
        big.resize((size_t)w * h * k * k * i.bpp);
        const size_t rb = (size_t)w * k * i.bpp;
        for (u32 r = 0; r < h; r++) {
            u8* q = big.data() + r * k * rb;
            const u8* p = (const u8*)rows + (size_t)r * row_bytes;
            for (u32 c = 0; c < w; c++)
                for (u32 j = 0; j < k; j++) memcpy(q + (size_t)(c * k + j) * i.bpp, p + (size_t)c * i.bpp, i.bpp);
            for (u32 j = 1; j < k; j++) memcpy(q + j * rb, q, rb);
        }
        rows = big.data();
        row_bytes = (u32)rb;
        x *= k;
        y *= k;
        w *= k;
        h *= k;
    }
    if (x >= o->w || y >= o->h) return;
    if (w > o->w - x) w = o->w - x;
    if (h > o->h - y) h = o->h - y;
    if (!w || !h || row_bytes < w * i.bpp) return;
    PackedByteArray a;
    a.resize((int64_t)w * h * i.bpp);
    for (u32 r = 0; r < h; r++)
        memcpy(a.ptrw() + (size_t)r * w * i.bpp, (const u8*)rows + (size_t)r * row_bytes, w * i.bpp);
    TypedArray<PackedByteArray> d;
    d.push_back(a);
    end_list();
    RID t = make_tex(i.f, w, h, 1, false, COPY_USE | RD::TEXTURE_USAGE_CAN_UPDATE_BIT, plain_view(), d);
    if (!t.is_valid()) return;
    if (S.rd->texture_copy(t, o->rid, Vector3(), Vector3(x, y, 0), Vector3(w, h, 1), 0, 0, 0, 0) != OK) S.n_fail++;
    S.dead_tex.push_back(t);
}

static u32 color_create(rsx_be_format fmt, u32 w, u32 h, const void* seed, u32 seed_row, u32 k)
{
    const u32 hd = new_color(fmt, w * k, h * k, k);
    if (!hd) return 0;
    end_list();
    S.rd->texture_clear(S.obj[hd].rid, Color(0, 0, 0, 0), 0, 1, 0, 1);
    S.n_targets++;
    if (seed) be_color_write(nullptr, hd, 0, 0, w, h, seed, seed_row);
    logf("colour target %u: fmt %d %ux%u x%u%s", hd, (int)fmt, w, h, k, seed ? " seeded" : "");
    return hd;
}

static u32 be_surface_view(void*, u32 surface, u32 remap, u32 rsx_fmt)
{
    if (!get(surface, COLOR)) return 0;
    for (u32 i = 1; i < S.obj.size(); i++)
        if (S.obj[i].kind == VIEW && S.obj[i].surface == surface && S.obj[i].remap == remap &&
            S.obj[i].rsx_fmt == rsx_fmt)
            return i;
    RID& r = S.vcache[{ (u64)S.obj[surface].rid.get_id(), (remap & 0xFFFFu) | (rsx_fmt & 0xFFu) << 16 }];
    if (!r.is_valid() || !S.rd->texture_is_valid(r))
        r = S.rd->texture_create_shared(view_of(remap, rsx_fmt), S.obj[surface].rid);
    if (!r.is_valid()) {
        S.n_fail++;
        return 0;
    }
    const u32 hd = alloc_obj();
    const rsx_be_format f = S.obj[surface].fmt;
    const u32 w = S.obj[surface].w, h = S.obj[surface].h, k = S.obj[surface].k;
    Obj& o = S.obj[hd];
    o = Obj();
    o.kind = VIEW;
    o.fmt = f;
    o.w = w;
    o.h = h;
    o.k = k;
    o.rid = r;
    o.surface = surface;
    o.remap = remap;
    o.rsx_fmt = rsx_fmt;
    return hd;
}

static u32 be_color_snapshot(void*, u32 surface)
{
    if (!get(surface, COLOR)) return 0;
    const u32 hd = new_color(S.obj[surface].fmt, S.obj[surface].w, S.obj[surface].h, S.obj[surface].k);
    if (!hd) return 0;
    end_list();
    const Obj& t = S.obj[surface];
    if (S.rd->texture_copy(t.rid, S.obj[hd].rid, Vector3(), Vector3(), Vector3(t.w, t.h, 1), 0, 0, 0, 0) != OK)
        S.n_fail++;
    S.n_snap++;
    return hd;
}

/* ---- framebuffers and clears ---- */
static RID framebuffer(const RID* c, u32 n, RID d)
{
    std::string key;
    for (u32 i = 0; i < n; i++) {
        u64 v = c[i].get_id();
        key.append((char*)&v, 8);
    }
    u64 v = d.is_valid() ? d.get_id() : 0;
    key.append((char*)&v, 8);
    auto it = S.fbs.find(key);
    if (it != S.fbs.end() && S.rd->framebuffer_is_valid(it->second)) return it->second;
    TypedArray<RID> a;
    for (u32 i = 0; i < n; i++) a.push_back(c[i]);
    if (d.is_valid()) a.push_back(d);
    RID r = S.rd->framebuffer_create(a);
    if (!r.is_valid()) S.n_fail++;
    if (r.is_valid() && s_warm) { /* so that rd_warm.h can ask for the same format at the next start */
        auto& f = S.ff_att[S.rd->framebuffer_get_format(r)];
        if (f.empty())
            for (int64_t i = 0; i < a.size(); i++) {
                Ref<RDTextureFormat> t = S.rd->texture_get_format(a[i]);
                f.push_back({ (u32)t->get_format(), (u32)t->get_samples(), (u64)(int64_t)t->get_usage_bits() });
            }
    }
    return S.fbs[key] = r;
}

static void be_clear_color(void*, u32 surface, const float c[4])
{
    Obj* o = get(surface, COLOR);
    if (!o) return;
    end_list();
    if (S.rd->texture_clear(o->rid, Color(c[0], c[1], c[2], c[3]), 0, 1, 0, 1) != OK) S.n_fail++;
}

static void be_clear_color_rect(void*, u32 surface, const float c[4], u32 x, u32 y, u32 w, u32 h)
{
    Obj* o = get(surface, COLOR);
    if (!o) return;
    end_list();
    RID fb = framebuffer(&o->rid, 1, RID());
    if (!fb.is_valid()) return;
    PackedColorArray cc;
    cc.push_back(Color(c[0], c[1], c[2], c[3]));
    S.rd->draw_list_begin(fb, RD::DRAW_CLEAR_COLOR_0, cc, 1.0f, 0, Rect2(x * o->k, y * o->k, w * o->k, h * o->k));
    S.rd->draw_list_end();
}

/* ---- depth targets: one copy per size it is bound at, `cur` holds the live contents ---- */
static void clear_depth(RID d, uint64_t flags, float z, u32 st, Rect2 region)
{
    end_list();
    RID fb = framebuffer(nullptr, 0, d);
    if (!fb.is_valid()) return;
    S.rd->draw_list_begin(fb, (BitField<RD::DrawFlags>)flags, PackedColorArray(), z, st, region);
    S.rd->draw_list_end();
}

static u32 add_depth_ver(Obj& o, u32 w, u32 h, u32 k = 1)
{
    RID r = make_tex(S.zfmt, w, h, 1, false,
                     S.zcopy ? DEPTH_USE : DEPTH_USE & ~(uint64_t)RD::TEXTURE_USAGE_CAN_COPY_TO_BIT, plain_view());
    o.ver.push_back({ w, h, r, k });
    if (r.is_valid()) clear_depth(r, RD::DRAW_CLEAR_DEPTH | RD::DRAW_CLEAR_STENCIL, 1.0f, 0, Rect2());
    return (u32)o.ver.size() - 1;
}

static u32 be_depth_create(void*, u32 w, u32 h)
{
    const u32 hd = alloc_obj();
    Obj& o = S.obj[hd];
    o = Obj();
    o.kind = DEPTH;
    o.w = w;
    o.h = h;
    add_depth_ver(o, w, h);
    logf("depth target %u: %ux%u", hd, w, h);
    if (o.ver[0].rid.is_valid()) return hd;
    o = Obj();
    return 0;
}

static void depth_blit(const DepthVer& a, const DepthVer& b);

/* the depth target's texture of this size, with the live contents copied into it when another one holds them */
static RID depth_sized(Obj& o, u32 w, u32 h, u32 k)
{
    if (o.ver[o.cur].w == w && o.ver[o.cur].h == h && o.ver[o.cur].k == k) return o.ver[o.cur].rid;
    S.n_zblit++;
    S.zblit_px += (u64)w * h;
    u32 i = 0;
    while (i < o.ver.size() && !(o.ver[i].w == w && o.ver[i].h == h && o.ver[i].k == k)) i++;
    if (i == o.ver.size()) i = add_depth_ver(o, w, h, k);
    const DepthVer a = o.ver[o.cur], b = o.ver[i];
    if (!b.rid.is_valid()) return RID();
    end_list();
    if (!S.zcopy || a.k != b.k)
        depth_blit(a, b);
    else if (S.rd->texture_copy(a.rid, b.rid, Vector3(), Vector3(), Vector3(a.w < w ? a.w : w, a.h < h ? a.h : h, 1), 0,
                                0, 0, 0) != OK)
        S.n_fail++;
    o.cur = i;
    return b.rid;
}

static void depth_clear_common(u32 depth, u32 flags, float z, u8 st, Rect2 region)
{
    Obj* o = get(depth, DEPTH);
    if (!o) return;
    uint64_t f = 0;
    if (flags & RSX_BE_CLEAR_DEPTH) f |= RD::DRAW_CLEAR_DEPTH;
    if (flags & RSX_BE_CLEAR_STENCIL) f |= RD::DRAW_CLEAR_STENCIL;
    if (!f) return;
    RID d;
    /* depth and stencil of the whole target at the game's own scale: nothing old is left, so the first texture becomes
     * the live one without a copy. Everything else (a part, only one of the two, a finer texture): at the live scale,
     * over the target's full size. */
    if (flags == 3u && region == Rect2() && o->ver[o->cur].k == 1) {
        o->cur = 0;
        d = o->ver[0].rid;
    } else {
        const DepthVer v = o->ver[o->cur];
        const u32 k = v.k;
        static const bool keep = getenv("RSX_RD_DEPTH_KEEP") != nullptr; /* test: always copy to the full size */
        /* a bigger one holds the same pixels at the same places */
        d = v.w >= o->w * k && v.h >= o->h * k && !keep ? v.rid : depth_sized(*o, o->w * k, o->h * k, k);
        region = Rect2(region.position * (real_t)k, region.size * (real_t)k);
    }
    clear_depth(d, f, z, st, region);
}

static void be_clear_depth(void*, u32 depth, u32 flags, float z, u8 st)
{
    depth_clear_common(depth, flags, z, st, Rect2());
}

static void be_clear_depth_rect(void*, u32 depth, u32 flags, float z, u8 st, u32 x, u32 y, u32 w, u32 h)
{
    depth_clear_common(depth, flags, z, st, Rect2(x, y, w, h));
}
