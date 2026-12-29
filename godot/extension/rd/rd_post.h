/* rd_post.h -- what the port itself adds to the game's picture. Included by rd_live.h, after show().
 *
 * 1. After the scene copy, before the HUD (lv_scene_done): edge smoothing (FXAA, SMAA 1x High) and sharpening, with
 * the shaders of the D3D12 backend (aa_pass in rsx_d3d12_backend.c).
 * 2. On the finished picture, in the D3D12 backend's order: the overlay (jsp_overlay.h: the port's own menus and help
 * bars), copied rectangles, tinted rectangles, two small pictures (the FPS counter is one), the text panel (on-screen
 * keyboard and the port's questions). Recorded by post_record() at each present.
 * 3. HUD-only frames: the picture of a fight without its 3D scene.
 * The third_party_smaa folder is the toolkit's. */
#pragma once
#include <initializer_list>
#include "third_party_smaa/AreaTex.h"
#include "third_party_smaa/SearchTex.h"
static const unsigned char s_smaa_text[] = {
#include "third_party_smaa/SMAA_hlsl.inc"
};
static const char* FS_VS =
    "struct O { float4 p : SV_Position; float2 uv : TEXCOORD0; };\n"
    "O main(uint i : SV_VertexID) { O o; o.uv = float2((i << 1) & 2, i & 2); o.p = float4(o.uv * float2(2, -2) + "
    "float2(-1, 1), 0, 1); return o; }\n";
/* "cbuffer<tab>": constants_to_buffer (hlsl_spirv.h) looks for "cbuffer<space>" */
#define FS_PUSH "[[vk::push_constant]] cbuffer\tFsPush { float4 k0; float4 k1; };\n"

/* a full-screen program; bad: it could not be made, do not try again */
struct FsPass {
    RID shader;
    u32 sets = 0;
    bool push = false, bad = false;
    std::map<int64_t, RID> pipe;
};

struct Post {
    FsPass fxaa[2], smaa[3], sharp, over, tint, hud;
    RID point, linear, tmp, edges, weights, area, search;
    u32 w = 0, h = 0, sw = 0, sh = 0;
    int fmt = -1;
    RID canvas;
    u32 cw = 0, ch = 0;
    RID scrap;
    u32 scw = 0, sch = 0;

    struct {
        RID t;
        u32 w = 0, h = 0;
        u64 key = 0;
    } stamp[3];

    u32 n_aa = 0, n_over = 0;
};

static Post* s_post;
#define PO (*s_post)
static u64 post_frame = ~0ull;

static bool fs_make(FsPass& p, const char* vs, const char* ps)
{
    if (p.shader.is_valid()) return true;
    if (p.bad) return false;
    p.bad = true;
    PackedByteArray v, f;
    if (!sc::to_spirv(vs, true, v) || !sc::to_spirv(ps, false, f)) return false;
    Ref<RDShaderSPIRV> sp;
    sp.instantiate();
    sp->set_stage_bytecode(RD::SHADER_STAGE_VERTEX, v);
    sp->set_stage_bytecode(RD::SHADER_STAGE_FRAGMENT, f);
    p.shader = S.rd->shader_create_from_spirv(sp);
    p.sets = sc::used_sets(v) | sc::used_sets(f);
    p.push = sc::uses_push(v) || sc::uses_push(f);
    if (!p.shader.is_valid()) {
        S.n_fail++;
        return false;
    }
    p.bad = false;
    return true;
}

struct FsRect {
    u32 x, y, w, h;
};

/* one triangle over the whole target. tex: t0, t1 ...; k: the 8 floats of FS_PUSH; only: draw inside this rectangle;
 * blend: lay it over the target, its colour is already multiplied by its alpha; buf: a storage buffer at t8; clear:
 * empty the target first */
static bool fs_draw(FsPass& p, RID target, std::initializer_list<RID> tex, const float* k = nullptr,
                    const FsRect* only = nullptr, bool blend = false, RID buf = RID(), bool clear = false)
{
    end_list();
    RID fb = framebuffer(&target, 1, RID());
    if (!fb.is_valid()) return false;
    RID& pl = p.pipe[S.rd->framebuffer_get_format(fb)];
    if (!pl.is_valid()) {
        Ref<RDPipelineRasterizationState> ra;
        ra.instantiate();
        Ref<RDPipelineMultisampleState> ms;
        ms.instantiate();
        Ref<RDPipelineDepthStencilState> ds;
        ds.instantiate();
        Ref<RDPipelineColorBlendState> bs;
        bs.instantiate();
        Ref<RDPipelineColorBlendStateAttachment> a;
        a.instantiate();
        if (blend) {
            a->set_enable_blend(true);
            a->set_src_color_blend_factor(RD::BLEND_FACTOR_ONE);
            a->set_dst_color_blend_factor(RD::BLEND_FACTOR_ONE_MINUS_SRC_ALPHA);
            a->set_src_alpha_blend_factor(RD::BLEND_FACTOR_ONE);
            a->set_dst_alpha_blend_factor(RD::BLEND_FACTOR_ONE_MINUS_SRC_ALPHA);
        }
        TypedArray<Ref<RDPipelineColorBlendStateAttachment>> as;
        as.push_back(a);
        bs->set_attachments(as);
        pl = S.rd->render_pipeline_create(p.shader, S.rd->framebuffer_get_format(fb), -1,
                                          RD::RENDER_PRIMITIVE_TRIANGLES, ra, ms, ds, bs);
        if (!pl.is_valid()) {
            S.n_fail++;
            return false;
        }
    }
    if (!PO.point.is_valid()) {
        Ref<RDSamplerState> s;
        s.instantiate();
        s->set_repeat_u(RD::SAMPLER_REPEAT_MODE_CLAMP_TO_EDGE);
        s->set_repeat_v(RD::SAMPLER_REPEAT_MODE_CLAMP_TO_EDGE);
        PO.point = S.rd->sampler_create(s);
        s->set_min_filter(RD::SAMPLER_FILTER_LINEAR);
        s->set_mag_filter(RD::SAMPLER_FILTER_LINEAR);
        PO.linear = S.rd->sampler_create(s);
    }
    RID set[3];
    for (int i = 1; i < 3; i++)
        if (p.sets >> i & 1) {
            TypedArray<Ref<RDUniform>> us;
            if (i == 1) {
                u32 b = sc::TEX_PS;
                for (RID t : tex) {
                    Ref<RDUniform> u = uni(RD::UNIFORM_TYPE_TEXTURE, b++);
                    u->add_id(t);
                    us.push_back(u);
                }
                if (buf.is_valid()) {
                    Ref<RDUniform> u = uni(RD::UNIFORM_TYPE_STORAGE_BUFFER, 8);
                    u->add_id(buf);
                    us.push_back(u);
                }
            } else
                for (int j = 0; j < 2; j++) {
                    Ref<RDUniform> u = uni(RD::UNIFORM_TYPE_SAMPLER, sc::SAMP_PS + j);
                    u->add_id(j ? PO.linear : PO.point);
                    us.push_back(u);
                }
            set[i] = S.rd->uniform_set_create(us, p.shader, i);
            if (!set[i].is_valid()) {
                S.n_fail++;
                return false;
            }
            S.sets.push_back(set[i]);
        }
    PackedColorArray cc;
    cc.push_back(Color(0, 0, 0, 0));
    const int64_t l = S.rd->draw_list_begin(fb, clear ? RD::DRAW_CLEAR_COLOR_0 : RD::DRAW_DEFAULT_ALL, cc);
    S.rd->draw_list_bind_render_pipeline(l, pl);
    for (int i = 1; i < 3; i++)
        if (set[i].is_valid()) S.rd->draw_list_bind_uniform_set(l, set[i], i);
    if (p.push) {
        float z[8] = {};
        if (k) memcpy(z, k, 32);
        S.rd->draw_list_set_push_constant(l, bytes(z, 32), 32);
    }
    if (only) S.rd->draw_list_enable_scissor(l, Rect2(only->x, only->y, only->w, only->h));
    S.rd->draw_list_draw(l, false, 1, 3);
    S.rd->draw_list_end();
    return true;
}

static void tcopy(RID a, RID b, u32 sx, u32 sy, u32 dx, u32 dy, u32 w, u32 h)
{
    end_list();
    if (S.rd->texture_copy(a, b, Vector3(sx, sy, 0), Vector3(dx, dy, 0), Vector3(w, h, 1), 0, 0, 0, 0) != OK)
        S.n_fail++;
}

static void drop_tex(RID& r)
{
    if (r.is_valid()) S.dead_tex.push_back(r);
    r = RID();
}

/* ---- edge smoothing and sharpening ---- */
static const char* FXAA_PS =
    "Texture2D t0 : register(t0); SamplerState lin : register(s1);\n"
    "static const float Q[12] = { 1, 1, 1, 1, 1.5, 2, 2, 2, 2, 4, 8, 8 };\n"
    "float L(float3 c) { return dot(c, float3(0.299, 0.587, 0.114)); }\n"
    "float3 S(float2 uv, float2 px) { return t0.SampleLevel(lin, clamp(uv, px * 0.5, 1 - px * 0.5), 0).rgb; }\n"
    "float LS(float2 uv, float2 px) { return L(S(uv, px)); }\n"
    "float4 main(float4 pos : SV_Position, float2 uv : TEXCOORD0) : SV_Target {\n"
    "  uint w, h; t0.GetDimensions(w, h); const float2 px = 1.0 / float2(w, h);\n"
    "  const float4 c = t0.SampleLevel(lin, uv, 0);\n"
    "  const float m = L(c.rgb), n = LS(uv + float2(0, -px.y), px), so = LS(uv + float2(0, px.y), px);\n"
    "  const float e = LS(uv + float2(px.x, 0), px), we = LS(uv + float2(-px.x, 0), px);\n"
    "  const float lo = min(m, min(min(n, so), min(e, we))), hi = max(m, max(max(n, so), max(e, we)));\n"
    "  const float range = hi - lo;\n"
    "  if (range < max(AA_MIN, hi * AA_THR)) return c;\n"
    "  const float nw = LS(uv - px, px), se = LS(uv + px, px);\n"
    "  const float ne = LS(uv + float2(px.x, -px.y), px), sw = LS(uv + float2(-px.x, px.y), px);\n"
    "  const bool horz = abs(nw + sw - 2 * we) + 2 * abs(n + so - 2 * m) + abs(ne + se - 2 * e)\n"
    "                 >= abs(nw + ne - 2 * n) + 2 * abs(we + e - 2 * m) + abs(sw + se - 2 * so);\n"
    "  const float l1 = horz ? n : we, l2 = horz ? so : e;\n"
    "  const float g1 = abs(l1 - m), g2 = abs(l2 - m);\n"
    "  float stepl = horz ? px.y : px.x; float avg;\n"
    "  if (g1 >= g2) { stepl = -stepl; avg = 0.5 * (l1 + m); } else avg = 0.5 * (l2 + m);\n"
    "  const float gs = 0.25 * max(g1, g2);\n"
    "  float2 cu = uv; if (horz) cu.y += 0.5 * stepl; else cu.x += 0.5 * stepl;\n"
    "  const float2 off = horz ? float2(px.x, 0) : float2(0, px.y);\n"
    "  float2 a = cu - off, b = cu + off; float ea = LS(a, px) - avg, eb = LS(b, px) - avg;\n"
    "  bool da = abs(ea) >= gs, db = abs(eb) >= gs;\n"
    "  for (int i = 1; i < 12 && !(da && db); i++) {\n"
    "    if (!da) { a -= off * Q[i]; ea = LS(a, px) - avg; da = abs(ea) >= gs; }\n"
    "    if (!db) { b += off * Q[i]; eb = LS(b, px) - avg; db = abs(eb) >= gs; }\n"
    "  }\n"
    "  const float d1 = horz ? uv.x - a.x : uv.y - a.y, d2 = horz ? b.x - uv.x : b.y - uv.y;\n"
    "  const bool near1 = d1 < d2; const float dn = min(d1, d2), span = d1 + d2;\n"
    "  const bool less = m < avg;\n"
    "  const bool good = ((near1 ? ea : eb) < 0) != less;\n"
    "  float o = good ? 0.5 - dn / span : 0;\n"
    "  const float blur = saturate(abs((2 * (n + so + e + we) + nw + ne + sw + se) / 12 - m) / range);\n"
    "  const float sub = smoothstep(0, 1, blur); o = max(o, sub * sub * AA_SUB);\n"
    "  float2 f = uv; if (horz) f.y += o * stepl; else f.x += o * stepl;\n"
    "  return float4(S(f, px), c.a);\n"
    "}\n";
static const char* SHARP_PS =
    "Texture2D t0 : register(t0);\n"
    "float4 main(float4 pos : SV_Position, float2 uv : TEXCOORD0) : SV_Target {\n"
    "  uint w, h; t0.GetDimensions(w, h); const int2 p = int2(pos.xy), hi = int2(w, h) - 1;\n"
    "  const float4 c4 = t0.Load(int3(p, 0)); const float3 c = c4.rgb;\n"
    "  const float3 n = t0.Load(int3(clamp(p + int2(0, -1), 0, hi), 0)).rgb;\n"
    "  const float3 s = t0.Load(int3(clamp(p + int2(0, 1), 0, hi), 0)).rgb;\n"
    "  const float3 e = t0.Load(int3(clamp(p + int2(1, 0), 0, hi), 0)).rgb;\n"
    "  const float3 we = t0.Load(int3(clamp(p + int2(-1, 0), 0, hi), 0)).rgb;\n"
    "  const float3 mn = min(c, min(min(n, s), min(e, we))), mx = max(c, max(max(n, s), max(e, we)));\n"
    "  const float3 amp = sqrt(saturate(min(mn, 1.0 - mx) / max(mx, 1e-4)));\n"
    "  const float3 wt = amp * (-1.0 / lerp(8.0, 5.0, SHARP_AMT));\n"
    "  const float3 r = ((n + s + e + we) * wt + c) / (1.0 + 4.0 * wt);\n"
    "  return float4(saturate(r), c4.a);\n"
    "}\n";
#define SMAA_UV \
    "float2 uv = float2((i << 1) & 2, i & 2); o.p = float4(uv * float2(2, -2) + float2(-1, 1), 0, 1); o.uv = uv;"
static bool smaa_make(u32 w, u32 h);

static bool smaa_make_once(u32 w, u32 h)
{
    static int bad;
    if (PO.smaa[2].shader.is_valid()) return true;
    if (bad) return false;
    if (!smaa_make(w, h)) {
        bad = 1;
        return false;
    }
    return true;
}

static bool smaa_make(u32 w, u32 h)
{
    /* All three passes use the current target size in the first four push constants. */
    static const char head[] = FS_PUSH
        "#define SMAA_CUSTOM_SL 1\n"
        "#define SMAA_PRESET_HIGH 1\n"
        "#define SMAA_RT_METRICS k0\n"
        "SamplerState PointSampler : register(s0); SamplerState LinearSampler : register(s1);\n"
        "#define SMAATexture2D(tex) Texture2D tex\n#define SMAATexturePass2D(tex) tex\n"
        "#define SMAASampleLevelZero(tex, coord) tex.SampleLevel(LinearSampler, coord, 0)\n"
        "#define SMAASampleLevelZeroPoint(tex, coord) tex.SampleLevel(PointSampler, coord, 0)\n"
        "#define SMAASampleLevelZeroOffset(tex, coord, offset) tex.SampleLevel(LinearSampler, coord, 0, offset)\n"
        "#define SMAASample(tex, coord) tex.Sample(LinearSampler, coord)\n"
        "#define SMAASamplePoint(tex, coord) tex.Sample(PointSampler, coord)\n"
        "#define SMAASampleOffset(tex, coord, offset) tex.Sample(LinearSampler, coord, offset)\n"
        "#define SMAA_FLATTEN [flatten]\n#define SMAA_BRANCH [branch]\n";
    static const char* const vs[3] = {
        "struct O { float4 p : SV_Position; float2 uv : TEXCOORD0; float4 a : TEXCOORD1; float4 b : TEXCOORD2; "
        "float4 c : TEXCOORD3; };\n"
        "O main(uint i : SV_VertexID) { O o; " SMAA_UV
        " float4 f[3]; SMAAEdgeDetectionVS(uv, f); o.a = f[0]; o.b = f[1]; o.c = f[2]; return o; }\n",
        "struct O { float4 p : SV_Position; float2 uv : TEXCOORD0; float4 a : TEXCOORD1; float4 b : TEXCOORD2; "
        "float4 c : TEXCOORD3; float2 px : TEXCOORD4; };\n"
        "O main(uint i : SV_VertexID) { O o; " SMAA_UV
        " float4 f[3]; float2 px; SMAABlendingWeightCalculationVS(uv, px, f); o.a = f[0]; o.b = f[1]; o.c = f[2]; "
        "o.px = px; return o; }\n",
        "struct O { float4 p : SV_Position; float2 uv : TEXCOORD0; float4 a : TEXCOORD1; };\n"
        "O main(uint i : SV_VertexID) { O o; " SMAA_UV
        " float4 f; SMAANeighborhoodBlendingVS(uv, f); o.a = f; return o; }\n"
    };
    static const char* const ps[3] = {
        "Texture2D t0 : register(t0);\n"
        "float4 main(float4 p : SV_Position, float2 uv : TEXCOORD0, float4 a : TEXCOORD1, float4 b : TEXCOORD2, "
        "float4 c : TEXCOORD3) : SV_Target {\n"
        "  float4 f[3] = { a, b, c }; return float4(SMAAColorEdgeDetectionPS(uv, f, t0), 0, 0); }\n",
        "Texture2D t0 : register(t0); Texture2D t1 : register(t1); Texture2D t2 : register(t2);\n"
        "float4 main(float4 p : SV_Position, float2 uv : TEXCOORD0, float4 a : TEXCOORD1, float4 b : TEXCOORD2, "
        "float4 c : TEXCOORD3, float2 px : TEXCOORD4) : SV_Target {\n"
        "  float4 f[3] = { a, b, c }; return SMAABlendingWeightCalculationPS(uv, px, f, t0, t1, t2, float4(0, 0, "
        "0, 0)); }\n",
        "Texture2D t0 : register(t0); Texture2D t1 : register(t1);\n"
        "float4 main(float4 p : SV_Position, float2 uv : TEXCOORD0, float4 a : TEXCOORD1) : SV_Target {\n"
        "  return SMAANeighborhoodBlendingPS(uv, a, t0, t1); }\n"
    };
    const double t = now_ms();
    const std::string mid((const char*)s_smaa_text, strnlen((const char*)s_smaa_text, sizeof s_smaa_text));
    for (int i = 0; i < 3; i++)
        if (!fs_make(PO.smaa[i], (head + mid + vs[i]).c_str(), (head + mid + ps[i]).c_str())) {
            logf("SMAA program %d failed: off", i);
            return false;
        }
    if (!PO.area.is_valid()) {
        TypedArray<PackedByteArray> a, s;
        a.push_back(bytes(areaTexBytes, (size_t)AREATEX_PITCH * AREATEX_HEIGHT));
        s.push_back(bytes(searchTexBytes, (size_t)SEARCHTEX_PITCH * SEARCHTEX_HEIGHT));
        PO.area = make_tex(RD::DATA_FORMAT_R8G8_UNORM, AREATEX_WIDTH, AREATEX_HEIGHT, 1, false,
                           RD::TEXTURE_USAGE_SAMPLING_BIT, plain_view(), a);
        PO.search = make_tex(RD::DATA_FORMAT_R8_UNORM, SEARCHTEX_WIDTH, SEARCHTEX_HEIGHT, 1, false,
                             RD::TEXTURE_USAGE_SAMPLING_BIT, plain_view(), s);
    }
    logf("SMAA ready, %ux%u, %.0f ms", w, h, now_ms() - t);
    return true;
}

/* mode: 1 FXAA, 2 stronger FXAA, 3 SMAA, +16 sharpen */
static void scene_done(u32 s, int mode)
{
    Obj* o = get(s, COLOR);
    if (!o) return;
    if (!s_post) s_post = new Post;
    if (PO.w != o->w || PO.h != o->h || PO.fmt != (int)o->fmt) {
        drop_tex(PO.tmp);
        drop_tex(PO.edges);
        drop_tex(PO.weights);
        PO.w = o->w;
        PO.h = o->h;
        PO.fmt = o->fmt;
        PO.tmp = make_tex(fmt_info(o->fmt).f, o->w, o->h, 1, false,
                          RD::TEXTURE_USAGE_SAMPLING_BIT | RD::TEXTURE_USAGE_CAN_COPY_TO_BIT, plain_view());
    }
    /* the smoothing can be changed while the game runs, so these are made when SMAA is first asked for */
    if ((mode & 15) == 3 && !PO.edges.is_valid()) {
        const uint64_t use = RD::TEXTURE_USAGE_SAMPLING_BIT | RD::TEXTURE_USAGE_COLOR_ATTACHMENT_BIT;
        PO.edges = make_tex(RD::DATA_FORMAT_R8G8B8A8_UNORM, o->w, o->h, 1, false, use, plain_view());
        PO.weights = make_tex(RD::DATA_FORMAT_R8G8B8A8_UNORM, o->w, o->h, 1, false, use, plain_view());
    }
    static int pct = [] {
        const char* e = getenv("SHARPEN");
        int p = e && *e ? atoi(e) : 50;
        return p < 1 ? 1 : p > 100 ? 100 : p;
    }();
    const int m = mode & 15;
    bool did = false;
    if (m) tcopy(o->rid, PO.tmp, 0, 0, 0, 0, o->w, o->h);
    if (m == 3 && PO.edges.is_valid() && smaa_make_once(o->w, o->h)) {
        const float k[8] = { 1.0f / o->w, 1.0f / o->h, (float)o->w, (float)o->h };
        did = fs_draw(PO.smaa[0], PO.edges, { PO.tmp }, k, nullptr, false, RID(), true) &&
              fs_draw(PO.smaa[1], PO.weights, { PO.edges, PO.area, PO.search }, k, nullptr, false, RID(), true) &&
              fs_draw(PO.smaa[2], o->rid, { PO.tmp, PO.weights }, k);
    } else if (m == 1 || m == 2) {
        const std::string h = m == 2 ? "#define AA_THR 0.063\n#define AA_MIN 0.0156\n#define AA_SUB 1.0\n"
                                     : "#define AA_THR 0.125\n#define AA_MIN 0.0312\n#define AA_SUB 0.75\n";
        did = fs_make(PO.fxaa[m - 1], FS_VS, (h + FXAA_PS).c_str()) && fs_draw(PO.fxaa[m - 1], o->rid, { PO.tmp });
    }
    if (mode & 16) {
        char h[48];
        snprintf(h, sizeof h, "#define SHARP_AMT %.3f\n", pct / 100.0);
        if (fs_make(PO.sharp, FS_VS, (std::string(h) + SHARP_PS).c_str())) {
            if (did || !m) tcopy(o->rid, PO.tmp, 0, 0, 0, 0, o->w, o->h);
            did |= fs_draw(PO.sharp, o->rid, { PO.tmp });
        }
    }
    if (did && !PO.n_aa++)
        logf("after the scene copy: smoothing mode %d, sharpening %s (%d)", m, mode & 16 ? "on" : "off", pct);
}

/* ---- HUD-only frames ----
 * The HUD's target starts empty, and a second picture beside it holds how much of the scene is still seen (fit_outputs
 * in rd_draw.h). HUD_PS puts the two together. */
static const char* HUD_PS =
    "Texture2D t0 : register(t0);\nTexture2D t1 : register(t1);\n"
    "float4 main(float4 pos : SV_Position, float2 uv : TEXCOORD0) : SV_Target {\n"
    "  const int3 p = int3(int2(pos.xy), 0); return float4(t0.Load(p).rgb, 1.0 - dot(t1.Load(p).rgb, 1.0 / 3.0));\n"
    "}\n";

static bool hud_pictures(Obj* o)
{
    if (!S.hud_t.is_valid() || S.hud_w != o->w || S.hud_h != o->h) {
        drop_tex(S.hud_t);
        S.hud_w = o->w;
        S.hud_h = o->h;
        S.hud_t = make_tex(fmt_info(o->fmt).f, o->w, o->h, 1, false,
                           RD::TEXTURE_USAGE_SAMPLING_BIT | RD::TEXTURE_USAGE_COLOR_ATTACHMENT_BIT |
                               RD::TEXTURE_USAGE_CAN_COPY_TO_BIT,
                           plain_view());
        logf("HUD-only picture %ux%u", o->w, o->h);
    }
    return S.hud_t.is_valid();
}

/* One whole frame is drawn as usual, and everything its HUD draws need for HUD-only frames is asked for. When all of it
 * is there at the end of such a frame, the engine may start. */
static void hud_warm(u32 s)
{
    Obj* o = get(s, COLOR);
    S.warm_miss = S.warm_n = 0;
    S.hud_warm = o && hud_pictures(o) ? s : 0;
}

static void hud_warm_end()
{
    /* test: start at once; elements are missing until their programs are made */
    static const bool now = getenv("RSX_RD_HUD_NOW") != nullptr;
    if (S.hud_warm && ((!S.warm_miss && S.warm_n) || now)) {
        logf("HUD-only: ready, %u draws checked", S.warm_n);
        rsx_draw_engine_hud_ready();
    }
    S.hud_warm = 0;
}

static void hud_begin(u32 s)
{
    if (S.trace) logf("T hud begins on %u", s);
    Obj* o = get(s, COLOR);
    if (!o || !hud_pictures(o)) return;
    end_list();
    S.rd->texture_clear(o->rid, Color(0, 0, 0, 1), 0, 1, 0, 1);
    S.rd->texture_clear(S.hud_t, Color(1, 1, 1, 1), 0, 1, 0, 1);
    S.hud_s = s;
}

/* into the display buffer, premultiplied: colour, then how much it covers */
static void hud_end(u32 display, bool on)
{
    if (S.trace) logf("T hud ends into %u (%d)", display, (int)on);
    Obj *o = get(S.hud_s, COLOR), *d = get(display, COLOR);
    S.hud_s = 0;
    if (!d) return;
    d->hud = false;
    if (!on || !o) return;
    if (d->w != o->w || d->h != o->h) return warn_once("HUD-only: the display buffer has another size");
    if (!s_post) s_post = new Post;
    d->hud = fs_make(PO.hud, FS_VS, HUD_PS) && fs_draw(PO.hud, d->rid, { o->rid, S.hud_t });
    L.n_done++;
}

/* the backend's scene_done, called by the engine. mode: the RSX_DRAW_... bits (rsx_draw_engine.h), and in the low five
 * bits the smoothing and sharpening for scene_done() above */
static void lv_scene_done(void*, u32 s, int mode)
{
    if (mode & RSX_DRAW_FRAME_END && mode & RSX_DRAW_HUD_WARM) {
        Rec r;
        post([](const void*) { hud_warm_end(); });
        return;
    }
    if (mode & RSX_DRAW_FRAME_END) {
        Rec r;
        post([=](const void*) { hud_end(real(s), (mode & RSX_DRAW_HUD_ONLY) != 0); });
        return;
    }
    if (mode & RSX_DRAW_HUD_ONLY) {
        post_frame = (u64)L.n_present;
        Rec r;
        post([=](const void*) { hud_begin(real(s)); });
        return;
    }
    const bool warm = (mode & RSX_DRAW_HUD_WARM) != 0;
    mode &= 31;
    if (warm) {
        Rec r;
        post([=](const void*) { hud_warm(real(s)); });
    }
    if (post_frame == (u64)L.n_present || !mode) return; /* once a frame, as the D3D12 backend */
    post_frame = (u64)L.n_present;
    Rec r;
    post([=](const void*) { scene_done(real(s), mode); });
}

/* ---- the overlay ----
 * The port draws it on the CPU; the changed rows go into a buffer that one draw reads, with linear filtering as the
 * D3D12 backend has. */
static const char* OVER_PS = FS_PUSH
    "StructuredBuffer<uint> px : register(t8);\n"
    "float4 at(int2 p, int2 s) { p = clamp(p, 0, s - 1); uint v = px[p.y * s.x + p.x]; return float4(v & 255u, (v "
    ">> 8) & 255u, (v >> 16) & 255u, v >> 24) / 255.0; }\n"
    "float4 main(float4 pos : SV_Position, float2 uv : TEXCOORD0) : SV_Target {\n"
    "  const int2 s = int2(k0.xy); const float2 q = uv * k0.xy - 0.5; const int2 i = int2(floor(q)); const float2 "
    "f = q - floor(q);\n"
    "  return lerp(lerp(at(i, s), at(i + int2(1, 0), s), f.x), lerp(at(i + int2(0, 1), s), at(i + int2(1, 1), s), "
    "f.x), f.y);\n"
    "}\n";

static void canvas_rows(u32 w, u32 h, u32 y0, u32 y1, const void* rows)
{
    L.n_done++;
    if (!s_post) s_post = new Post;
    if (PO.cw != w || PO.ch != h) {
        if (PO.canvas.is_valid()) S.garbage.push_back(PO.canvas);
        PO.canvas = S.rd->storage_buffer_create(w * h * 4, bytes("", 0, (size_t)w * h * 4));
        PO.cw = w;
        PO.ch = h;
        logf("overlay canvas %ux%u", w, h);
    }
    end_list();
    if (S.rd->buffer_update(PO.canvas, y0 * w * 4, (y1 - y0) * w * 4, bytes(rows, (size_t)(y1 - y0) * w * 4)) != OK)
        S.n_fail++;
}

static void overlay_draw()
{
    if (!s_post || !PO.canvas.is_valid() || !L.shown.is_valid() || !fs_make(PO.over, FS_VS, OVER_PS)) return;
    const float k[8] = { (float)PO.cw, (float)PO.ch };
    if (fs_draw(PO.over, L.shown, {}, k, nullptr, true, PO.canvas) && !PO.n_over++) logf("overlay on the picture");
}

/* ---- rectangles and small pictures; positions in the game's 1280 x 720 pixels ---- */
/* n copies (from x, y, to x, y, width, height) and t tints (x, y, width, height and a colour) */
struct Rects {
    int n, t;
    short c[8][6], r[8][4];
    float rgb[8][3];
};

static bool scrap(u32 w, u32 h)
{
    if (PO.scrap.is_valid() && PO.scw >= w && PO.sch >= h) return true;
    drop_tex(PO.scrap);
    PO.scw = w > PO.scw ? w : PO.scw;
    PO.sch = h > PO.sch ? h : PO.sch;
    PO.scrap = make_tex(RD::DATA_FORMAT_R8G8B8A8_UNORM, PO.scw, PO.sch, 1, false,
                        RD::TEXTURE_USAGE_SAMPLING_BIT | RD::TEXTURE_USAGE_CAN_COPY_TO_BIT |
                            RD::TEXTURE_USAGE_CAN_COPY_FROM_BIT,
                        plain_view());
    return PO.scrap.is_valid();
}

static const char* TINT_PS = FS_PUSH
    "Texture2D t0 : register(t0);\n"
    "float4 main(float4 pos : SV_Position, float2 uv : TEXCOORD0) : SV_Target {\n"
    "  float4 c = t0.Load(int3(int2(pos.xy) - int2(k0.xy), 0)); float y = saturate((min(c.r, c.g) - c.b - 0.2) * "
    "4.0);\n"
    "  return float4(lerp(c.rgb, c.rgb * k1.rgb, y), c.a);\n}\n";

static void rects_draw(const Rects& q)
{
    if (!L.shown.is_valid()) return;
    if (!s_post) s_post = new Post;
    const float sx = L.shown_w / 1280.0f, sy = L.shown_h / 720.0f;

    struct {
        u32 x, y, w, h, dx, dy;
    } p[8];

    u32 tw = 0, th = 0;
    int n = 0;
    for (int i = 0; i < q.n; i++) { /* the source pieces side by side first, then all of them back */
        p[i] = { (u32)(q.c[i][0] * sx),        (u32)(q.c[i][1] * sy), (u32)(q.c[i][4] * sx + 0.5f),
                 (u32)(q.c[i][5] * sy + 0.5f), (u32)(q.c[i][2] * sx), (u32)(q.c[i][3] * sy) };
        if (!p[i].w || !p[i].h || p[i].x + p[i].w > L.shown_w || p[i].y + p[i].h > L.shown_h ||
            p[i].dx + p[i].w > L.shown_w || p[i].dy + p[i].h > L.shown_h)
            break;
        tw += p[i].w;
        if (p[i].h > th) th = p[i].h;
        n++;
    }
    if (n && scrap(tw, th)) {
        for (int i = 0, x = 0; i < n; x += p[i++].w) tcopy(L.shown, PO.scrap, p[i].x, p[i].y, x, 0, p[i].w, p[i].h);
        for (int i = 0, x = 0; i < n; x += p[i++].w) tcopy(PO.scrap, L.shown, x, 0, p[i].dx, p[i].dy, p[i].w, p[i].h);
    }
    for (int i = 0; i < q.t; i++) {
        FsRect r = { (u32)(q.r[i][0] * sx), (u32)(q.r[i][1] * sy), (u32)(q.r[i][2] * sx + 0.5f),
                     (u32)(q.r[i][3] * sy + 0.5f) };
        if (r.x >= L.shown_w || r.y >= L.shown_h) continue;
        if (r.w > L.shown_w - r.x) r.w = L.shown_w - r.x;
        if (r.h > L.shown_h - r.y) r.h = L.shown_h - r.y;
        if (!r.w || !r.h || !scrap(r.w, r.h) || !fs_make(PO.tint, FS_VS, TINT_PS)) continue;
        tcopy(L.shown, PO.scrap, r.x, r.y, 0, 0, r.w, r.h);
        const float k[8] = { (float)r.x, (float)r.y, 0, 0, q.rgb[i][0], q.rgb[i][1], q.rgb[i][2], 0 };
        fs_draw(PO.tint, L.shown, { PO.scrap }, k, &r);
    }
}

/* a small picture of w x h pixels, shown at x, y with the size sw x sh */
struct StampAt {
    short x, y, w, h, sw, sh;
};

static void stamp_draw(int k, const StampAt a, const u32* px)
{
    if (!L.shown.is_valid()) return;
    if (!s_post) s_post = new Post;
    const u32 W = (u32)a.sw * L.shown_h / 720, H = (u32)a.sh * L.shown_h / 720, dx = (u32)a.x * L.shown_w / 1280,
              dy = (u32)a.y * L.shown_h / 720;
    if (!W || !H || a.x < 0 || a.y < 0 || dx >= L.shown_w || dy >= L.shown_h) return;
    auto& t = PO.stamp[k];
    u64 key = 14695981039346656037ull ^ W ^ (u64)H << 32;
    for (int i = 0; i < a.w * a.h; i++) key = (key ^ px[i]) * 1099511628211ull;
    if (key != t.key || !t.t.is_valid()) {
        std::vector<u32> o((size_t)W * H);
        const u32 w = a.w, h = a.h;
        for (u32 j = 0; j < H; j++) { /* bilinear, as the D3D12 backend (stamp_draw_one) */
            const u64 fy0 = ((u64)j * 2 + 1) * h * 128 / H;
            const u32 fy = fy0 > 128 ? (u32)(fy0 - 128) : 0, ty = fy & 255;
            u32 y0 = fy >> 8;
            if (y0 >= h) y0 = h - 1;
            const u32 y1 = y0 + 1 < h ? y0 + 1 : h - 1;
            for (u32 i = 0; i < W; i++) {
                const u64 fx0 = ((u64)i * 2 + 1) * w * 128 / W;
                const u32 fx = fx0 > 128 ? (u32)(fx0 - 128) : 0, tx = fx & 255;
                u32 x0 = fx >> 8;
                if (x0 >= w) x0 = w - 1;
                const u32 x1 = x0 + 1 < w ? x0 + 1 : w - 1;
                const u32 p = px[y0 * w + x0], q = px[y0 * w + x1], r = px[y1 * w + x0], s = px[y1 * w + x1];
                u32 v = 0xFF000000u;
                for (int b = 0; b < 24; b += 8)
                    v |= (((((p >> b & 255) * (256 - tx) + (q >> b & 255) * tx) * (256 - ty) +
                            ((r >> b & 255) * (256 - tx) + (s >> b & 255) * tx) * ty) >>
                           16) &
                          255)
                         << b;
                o[(size_t)j * W + i] = v;
            }
        }
        if (t.w != W || t.h != H || !t.t.is_valid()) {
            drop_tex(t.t);
            t.w = W;
            t.h = H;
            t.t = make_tex(RD::DATA_FORMAT_R8G8B8A8_UNORM, W, H, 1, false,
                           RD::TEXTURE_USAGE_CAN_UPDATE_BIT | RD::TEXTURE_USAGE_CAN_COPY_FROM_BIT |
                               RD::TEXTURE_USAGE_SAMPLING_BIT,
                           plain_view());
        }
        end_list();
        if (!t.t.is_valid() || S.rd->texture_update(t.t, 0, bytes(o.data(), o.size() * 4)) != OK) {
            S.n_fail++;
            return;
        }
        t.key = key;
    }
    tcopy(t.t, L.shown, 0, 0, dx, dy, dx + W > L.shown_w ? L.shown_w - dx : W, dy + H > L.shown_h ? L.shown_h - dy : H);
}

#ifdef RSX_RD_LIVE
extern "C" {
extern int (*g_rsx_copy_rects)(short (*rects)[6], int max);
extern int (*g_rsx_tint_rects)(short (*rects)[4], float (*rgb)[3], int max);
extern const u32* (*g_rsx_stamp)(short*, short*, short*, short*, short*, short*);
extern const u32* (*g_rsx_stamp2)(short*, short*, short*, short*, short*, short*);
extern float (*g_rsx_ui_scale)(u32 rt_off, const float box[4], float* ax, float* ay);
extern int (*g_rsx_aa_mode)(u32 rt_off);
extern void (*g_tex_patch_hook)(u32 off, u32 w, u32 h, u32 fmt);
extern u32 g_tex_patch_mips;
void jsp_overlay_set_output(int w, int h);
/* jsp_overlay.h, added by godot-extension.patch: 0 no layer, 1 nothing new, 2 rows y0 to y1 are new, then pull_done */
int jsp_overlay_pull(int* w, int* h, int* y0, int* y1, const uint8_t** px);
void jsp_overlay_pull_done(void);
/* jsp_menu_label.h, added by the patch too */
int jsp_label_apply(const uint8_t* src, uint32_t w, uint32_t h, uint8_t* dst, uint32_t pitch);
unsigned jsp_label_generation(void);
}
extern "C" int jsp_hud_scene(u32 rt_off);
extern "C" int cellOskDialog_overlay_active(void);
extern "C" unsigned cellOskDialog_overlay_gen(void);
extern "C" void jsp_osk_panel_pixels(u8* rgba, u32 W, u32 H);

/* 1 = both halves of a split screen are drawn by somebody else (rsx_godot_split_live) */
static volatile int s_split_live;

static float hook_ui(u32 o, const float b[4], float* x, float* y)
{
    /* the 2 Players split screen has boxes of its own (ui_scale in jsp_game.cpp): whole frames while they are drawn,
     * unless both halves come from elsewhere */
    if (!s_split_live && ((b[0] <= -0.99f && b[2] >= -0.01f && b[2] <= 0.01f &&
                           ((b[1] >= 0.62f && b[3] >= 0.99f) || (b[1] <= -0.99f && b[3] > -0.4f && b[3] < -0.3f))) ||
                          (b[0] <= -0.99f && b[2] >= 0.99f && b[3] - b[1] < 0.1f && b[1] > 0.6f && b[3] < 0.7f)))
        if (jsp_hud_scene(o)) {
            static u32 n;
            if (n++ < 40) logf("HUD-only: a split screen box %.3f %.3f %.3f %.3f", b[0], b[1], b[2], b[3]);
            rsx_draw_engine_hud_hold(120);
        }
    return g_rsx_ui_scale ? g_rsx_ui_scale(o, b, x, y) : 1.0f;
}

static int hook_aa(u32 o)
{
    return (g_rsx_aa_mode ? g_rsx_aa_mode(o) : 0) | (jsp_hud_scene(o) ? RSX_DRAW_SCENE_COPY : 0);
}

static void hook_tex(u32 o, u32 w, u32 h, u32 f, u32 m)
{
    if (g_tex_patch_hook && o) {
        g_tex_patch_mips = m ? m : 1;
        g_tex_patch_hook(o, w, h, f);
    }
}

/* must stay the same as hdtex_img in rsx_texpack.h */
struct HdImg {
    int kind;
    uint32_t w, h, levels;
    const uint8_t* data;
    size_t lofs[15];
    uint32_t lrow[15], lrows[15];
    uint8_t* owner;
};

extern "C" int jsp_hd_find(const uint8_t*, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, int, uint64_t*,
                           const HdImg**);

static int hook_hd(const u8* src, u32 bytes, u32 period, u32 w, u32 h, u32 fmt, int cls, u64* hash,
                   rsx_draw_hd_image* o)
{
    static const rsx_be_format f[10] = { RSX_BE_FMT_NONE, RSX_BE_FMT_R8G8B8A8, RSX_BE_FMT_R8G8B8A8, RSX_BE_FMT_R8,
                                         RSX_BE_FMT_R8G8, RSX_BE_FMT_BC1,      RSX_BE_FMT_BC2,      RSX_BE_FMT_BC3,
                                         RSX_BE_FMT_BC4,  RSX_BE_FMT_BC7 };
    const HdImg* m = nullptr;
    uint64_t k = *hash;
    const int st = jsp_hd_find(src, bytes, period, w, h, fmt, cls, &k, &m);
    *hash = k;
    if (st != 2) return st;
    if (!m || m->kind < 1 || m->kind > 9 || m->levels > 15) return 0;
    o->fmt = f[m->kind];
    o->bgra = m->kind == 2;
    o->w = m->w;
    o->h = m->h;
    o->levels = m->levels;
    for (u32 i = 0; i < m->levels; i++) {
        o->data[i] = m->data + m->lofs[i];
        o->row_bytes[i] = m->lrow[i];
        o->rows[i] = m->lrows[i];
    }
    static u32 n;
    static u64 all;
    for (u32 i = 0; i < m->levels; i++) all += (u64)m->lrow[i] * m->lrows[i];
    if (++n <= 3 || n % 100 == 0)
        logf("HD texture %u: %ux%u -> %ux%u, %u MB so far", n, w, h, m->w, m->h, (u32)(all >> 20));
    return 2;
}

static void osk_record();

/* between the picture and its publish; L.rec is held */
static void post_record()
{
    int w = 0, h = 0, y0 = 0, y1 = 0;
    const uint8_t* px = nullptr;
    const int on = jsp_overlay_pull(&w, &h, &y0, &y1, &px);
    if (on == 2) {
        const u32 W = w, H = h, a = y0, b = y1;
        post([=](const void* x) { canvas_rows(W, H, a, b, x); }, px + (size_t)a * W * 4, (size_t)(b - a) * W * 4);
        jsp_overlay_pull_done();
    }
    if (on) post([](const void*) { overlay_draw(); });
    Rects q;
    memset(&q, 0, sizeof q);
    q.n = g_rsx_copy_rects ? g_rsx_copy_rects(q.c, 8) : 0;
    q.t = g_rsx_tint_rects ? g_rsx_tint_rects(q.r, q.rgb, 8) : 0;
    if (q.n > 0 || q.t > 0) post([](const void* x) { rects_draw(*(const Rects*)x); }, &q, sizeof q);
    for (int k = 0; k < 2; k++) {
        auto fn = k ? g_rsx_stamp2 : g_rsx_stamp;
        if (!fn) continue;
        StampAt a = {};
        const u32* p = fn(&a.x, &a.y, &a.w, &a.h, &a.sw, &a.sh);
        if (p && a.w > 0 && a.h > 0 && a.sw > 0 && a.sh > 0)
            post([=](const void* x) { stamp_draw(k, a, (const u32*)x); }, p, (size_t)a.w * a.h * 4);
    }
    osk_record();
}

/* The text panel (on-screen keyboard, the port's Yes/No and two-way questions, OSK_DIALOG=2): 778 x 307 of 1280 x 720
 * at (251, 201), as the D3D12 backend draws it. */
static void osk_record()
{
    if (!cellOskDialog_overlay_active()) return;
    static std::vector<u8> px;
    static u32 w = 0, h = 0;
    static unsigned gen = ~0u;
    const u32 H = (L.shown_h ? L.shown_h : 720) * 307 / 720, W = H * 778 / 307;
    const unsigned g = cellOskDialog_overlay_gen();
    if (W != w || H != h || g != gen) {
        px.assign((size_t)W * H * 4, 0);
        jsp_osk_panel_pixels(px.data(), W, H);
        w = W;
        h = H;
        gen = g;
        logf("text panel %ux%u", W, H);
    }
    const StampAt a = { 251, 201, (short)W, (short)H, 778, 307 };
    post([=](const void* x) { stamp_draw(2, a, (const u32*)x); }, px.data(), px.size());
}

static void post_hooks()
{
    rsx_draw_engine_set_title_hooks(hook_ui, hook_aa, hook_tex);
    rsx_draw_engine_set_label_hooks(jsp_label_apply, jsp_label_generation);
    rsx_draw_engine_set_hd_hook(hook_hd);
}
#else
static void post_record() {}

/* the test build has no port behind it: the HUD's target in a saved fight frame, by its address */
static int hook_aa(u32 o) { return (o & 0x0FFFFFFFu) == 0x0BFABF40u ? RSX_DRAW_SCENE_COPY : 0; }

/* RSX_RD_HUD=1: replay a saved fight frame as a HUD-only one */
static void post_hooks()
{
    if (getenv("RSX_RD_HUD")) {
        rsx_draw_engine_set_title_hooks(nullptr, hook_aa, nullptr);
        rsx_draw_engine_hud_only(1);
    }
}
#endif
