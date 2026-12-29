/* rd_depth.h -- a depth target read as colour (the game's soft particles and shadows do) and read back to the CPU.
 * Included by rd_backend.cpp only. A full-target draw converts the depth; what it binds may stay bound, because the
 * engine binds its own state before every draw. The viewport is set to 0 (= the whole target): the engine's last one
 * would cut the conversion off. */
#pragma once
/* What a depth target gives when it is sampled: its own finer grid for a shadow map (the comparison in the program
 * reads texel centres of whatever size it finds), one value per pixel of the game for everything else, because the game
 * reads the bytes of a depth through a filter that must not mix two texels. The same as the D3D12 backend without
 * ZCOPY_FULL=1. */
static bool is_shadow_map(u32 w, u32 h);
#define D_IN                                           \
    "cbuffer DC : register(b1) {\n"                    \
    "    float4 dc;\n"                                 \
    "};\n"                                             \
    "#define AT (floor(input.pos.xy) * dc.x + dc.y)\n" \
    "struct PSInput { float4 pos:SV_Position; };\n"    \
    "Texture2D    rsx_tex[16] : register(t0);\n"       \
    "SamplerState rsx_samp[16] : register(s0);\n"
static const char* D_VS =
    "struct O { float4 pos:SV_Position; };\nO main(float4 a0:ATTR0) { O o; o.pos = a0; return o; }\n";
static const char* D_PS[3] = {
    /* A8R8G8B8 of a Z24S8 zeta: R = bits 15..8, G = 7..0, B = 0, A = 23..16 (rsx_draw_engine.h, depth_as_color) */
    D_IN "float4 main(PSInput input) : SV_TARGET {\n"
         "    float d = rsx_tex[0].Load(int3(AT, 0)).r; uint v = (uint)round(saturate(d) * 16777215.0);\n"
         "    return float4((v >> 8) & 255u, v & 255u, 0, (v >> 16) & 255u) / 255.0;\n}\n",
    /* DEPTH16 of a Z16 zeta */
    D_IN "float4 main(PSInput input) : SV_TARGET {\n"
         "    float d = rsx_tex[0].Load(int3(AT, 0)).r; return float4(round(saturate(d) * 65535.0) / 65535.0, 0, 0, "
         "1);\n"
         "}\n",
    /* the float itself, for a readback */
    D_IN "float4 main(PSInput input) : SV_TARGET {\n    return float4(rsx_tex[0].Load(int3(AT, 0)).r, 0, 0, 1);\n}\n"
};

/* two triangles over the whole target */
static const float D_QUAD[4][4] = { { -1, -1, 0, 1 }, { 1, -1, 0, 1 }, { -1, 1, 0, 1 }, { 1, 1, 0, 1 } };
static const u32 D_IX[6] = { 0, 1, 2, 2, 1, 3 };

/* how: which of D_PS. Returns a new colour target that the caller releases. */
static u32 depth_convert(u32 depth, u32 w, u32 h, int how)
{
    static u32 pipe[3];
    static const rsx_be_format fmt[3] = { RSX_BE_FMT_R8G8B8A8, RSX_BE_FMT_R16, RSX_BE_FMT_R32F };
    Obj* z = get(depth, DEPTH);
    if (!z) return 0;
    if (w > z->w) w = z->w;
    if (h > z->h) h = z->h;
    if (!w || !h) return 0;
    {
        const DepthVer v = z->ver[z->cur];
        if (w * v.k > v.w || h * v.k > v.h) depth_sized(*z, z->w * v.k, z->h * v.k, v.k);
    }
    const u32 zk = z->ver[z->cur].k, ok = zk > 1 && is_shadow_map(z->w, z->h) ? zk : 1;
    if (!pipe[how]) {
        rsx_vertex_layout_plan L;
        memset(&L, 0, sizeof L);
        L.mask = 1;
        L.count = 1;
        L.stride = 16;
        rsx_be_render_state r;
        memset(&r, 0, sizeof r);
        r.color_mask = 0x01010101;
        r.depth_func = 0x207;
        pipe[how] = be_pipeline_create(0, D_VS, D_PS[how], &r, &L, 16, fmt[how], 1);
        if (!pipe[how]) return 0;
    }
    w *= ok;
    h *= ok;
    const u32 c = new_color(fmt[how], w, h, ok);
    if (!c) return 0;
    const float k[4] = { (float)(zk / ok), (float)(zk / ok / 2), 0, 0 };
    const u32 rt0 = S.rt[0], nrt = S.nrt, dep = S.depth;
    u32 tx[16] = { depth };
    rsx_be_sampler_desc sd[16];
    memset(sd, 0, sizeof sd);
    be_bind_targets(0, &c, 1, 0);
    be_bind_pipeline(0, pipe[how]);
    be_vs_const(0, k, 16);
    be_ps_const(0, k, 16);
    be_bind_textures(0, tx, sd, 1);
    be_bind_vtextures(0, tx, sd, 0);
    be_scissor(0, 0, 0, w / ok, h / ok);
    be_viewport(0, 0, 0, 0, 0);
    be_draw(0, RSX_TOPOLOGY_TRIANGLES, D_QUAD, 4, 16, D_IX, 6);
    end_list();
    S.n_draw--;
    S.n_snap++;
    S.rt[0] = rt0;
    S.nrt = nrt;
    S.depth = dep;
    return c;
}

/* A depth target's values into one of another size, by drawing: Godot's D3D12 driver cannot copy into a depth texture,
 * and on any driver a copy cannot change the scale (k). The stencil part is not carried over. Called from inside a
 * draw, so what is bound is put back. */
static void depth_blit(const DepthVer& a, const DepthVer& b)
{
    static u32 pipe;
    static std::map<u64, u32> dummy;
    static const char* ps =
        D_IN "struct PSOutput {\n"
             "    float4 t0 : SV_TARGET0;\n"
             "    float depth : SV_Depth;\n"
             "};\n"
             "PSOutput main(PSInput input) {\n"
             "    uint w, h; rsx_tex[0].GetDimensions(w, h); float2 at = (floor(input.pos.xy) + 0.5) * dc.x; if (at.x "
             ">= w || at.y >= h) discard;\n"
             "    PSOutput o; o.t0 = 0; o.depth = rsx_tex[0].Load(int3(at, 0)).r; return o;\n}\n";
    if (!pipe) {
        rsx_vertex_layout_plan L;
        memset(&L, 0, sizeof L);
        L.mask = 1;
        L.count = 1;
        L.stride = 16;
        rsx_be_render_state r;
        memset(&r, 0, sizeof r);
        r.depth_test = 1;
        r.depth_write = 1;
        r.depth_func = 0x207;
        pipe = be_pipeline_create(0, D_VS, ps, &r, &L, 16, RSX_BE_FMT_R8, 1);
        if (!pipe) return;
    }
    u32& c = dummy[(u64)b.w << 32 | b.h];
    if (!get(c, COLOR)) c = new_color(RSX_BE_FMT_R8, b.w, b.h);
    if (!c) return;

    struct {
        u32 rt[4], nrt, depth, pipeline, tmask, vmask, tex0, sc[4];
        bool have_sc;
        rsx_be_sampler_desc sd0;
        float vp[4];
    } k;

    memcpy(k.rt, S.rt, sizeof k.rt);
    k.nrt = S.nrt;
    k.depth = S.depth;
    k.pipeline = S.pipeline;
    k.tmask = S.tmask;
    k.vmask = S.vmask;
    k.tex0 = S.tex[0];
    k.sd0 = S.sd[0];
    memcpy(k.sc, S.sc, sizeof k.sc);
    k.have_sc = S.have_sc;
    memcpy(k.vp, S.vp, sizeof k.vp);
    const std::vector<u8> vs = S.vs, psc = S.ps;
    const u32 ta = alloc_obj();
    S.obj[ta] = Obj();
    S.obj[ta].kind = DEPTH;
    S.obj[ta].w = a.w;
    S.obj[ta].h = a.h;
    S.obj[ta].ver.push_back(a);
    S.obj[ta].cur = 0;
    const u32 tb = alloc_obj();
    S.obj[tb] = Obj();
    S.obj[tb].kind = DEPTH;
    S.obj[tb].w = b.w;
    S.obj[tb].h = b.h;
    S.obj[tb].ver.push_back(b);
    S.obj[tb].ver[0].k = 1;
    S.obj[tb].cur = 0;
    const float z4[4] = { (float)a.k / (float)b.k, 0, 0, 0 };
    u32 tx[16] = { ta };
    rsx_be_sampler_desc sd[16];
    memset(sd, 0, sizeof sd);
    be_bind_targets(0, &c, 1, tb);
    be_bind_pipeline(0, pipe);
    be_vs_const(0, z4, 16);
    be_ps_const(0, z4, 16);
    be_bind_textures(0, tx, sd, 1);
    be_bind_vtextures(0, tx, sd, 0);
    be_scissor(0, 0, 0, b.w, b.h);
    be_viewport(0, 0, 0, 0, 0);
    be_draw(0, RSX_TOPOLOGY_TRIANGLES, D_QUAD, 4, 16, D_IX, 6);
    end_list();
    S.n_draw--;
    S.obj[ta] = Obj();
    S.obj[tb] = Obj();
    memcpy(S.rt, k.rt, sizeof k.rt);
    S.nrt = k.nrt;
    S.depth = k.depth;
    S.pipeline = k.pipeline;
    S.tmask = k.tmask;
    S.vmask = k.vmask;
    S.tex[0] = k.tex0;
    S.sd[0] = k.sd0;
    memcpy(S.sc, k.sc, sizeof k.sc);
    S.have_sc = k.have_sc;
    memcpy(S.vp, k.vp, sizeof k.vp);
    S.vs = vs;
    S.ps = psc;
}

static u32 be_depth_as_color(void*, u32 depth, u32 w, u32 h, u32 rsx_fmt)
{
    const u32 f = rsx_fmt & 0x9F;
    return f == 0x85 ? depth_convert(depth, w, h, 0) : f == 0x92 ? depth_convert(depth, w, h, 1) : 0;
}

static int be_depth_readback(void*, u32 depth, u32 x, u32 y, u32 w, u32 h, float* out, u32 pitch)
{
    const u32 c = depth_convert(depth, x + w, y + h, 2);
    if (!c) return -1;
    be_readback(0, c, x, y, w, h, out, pitch);
    release(c);
    return 0;
}

/* Test: prints a coarse 16 x 9 map of the values in a depth texture or target, after draw number <n>, counted from
 * the start: RSX_RD_TRACE=1 with RSX_RD_PROBE=<n>. */
static void probe_depth(const char* name, u32 h, u32 w, u32 hh)
{
    if (h >= S.obj.size()) return;
    Obj keep = S.obj[h];
    const u32 t = alloc_obj();
    S.obj[t] = Obj();
    S.obj[t].kind = DEPTH;
    S.obj[t].w = w;
    S.obj[t].h = hh;
    DepthVer v;
    v.rid = keep.kind == DEPTH ? keep.ver[keep.cur].rid : keep.rid;
    v.w = w;
    v.h = hh;
    S.obj[t].ver.push_back(v);
    S.obj[t].cur = 0;
    std::vector<float> f((size_t)w * hh);
    const int r = be_depth_readback(0, t, 0, 0, w, hh, f.data(), w * 4);
    float lo = 9, hi = -9;
    size_t ones = 0;
    for (float x : f) {
        if (x < lo) lo = x;
        if (x > hi) hi = x;
        if (x == 1.0f) ones++;
    }
    logf("P %s handle %u (%d) %ux%u rc %d: %.6f .. %.6f, %.1f %% at 1.0", name, h, (int)keep.kind, w, hh, r, lo, hi,
         100.0 * ones / f.size());
    for (u32 y = 0; y < 9; y++) {
        std::string l;
        char b[16];
        for (u32 x = 0; x < 16; x++) {
            snprintf(b, sizeof b, " %.4f", f[(size_t)(y * hh / 9 + hh / 18) * w + x * w / 16 + w / 32]);
            l += b;
        }
        logf("P %s", l.c_str());
    }
    S.obj[t] = Obj();
}
