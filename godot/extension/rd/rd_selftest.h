/* rd_selftest.h -- a made-up scene through the be_* functions, without the recording of rd_live.h; each check compares
 * one pixel or depth value with a known one. Included by rd_backend.cpp only, in the test build. No game data. */
#pragma once
static const char* T_VS =
    "cbuffer VPConst : register(b0) { float4 vp_c[4]; };\n"
    "struct I { float4 a0:ATTR0; float4 a1:ATTR1; };\n"
    "struct O { float4 pos:SV_Position; float4 col0:COLOR0; float4 t0:TEXCOORD0; };\n"
    "O main(I i) { O o; o.pos = i.a0 * float4(vp_c[0].x, 1, 1, 1); o.col0 = vp_c[1]; o.t0 = i.a1; return o; }\n";
#define T_PSH                                                                               \
    "struct I { float4 pos:SV_Position; float4 col0:COLOR0; float4 t0:TEXCOORD0; };\n"      \
    "Texture2D    rsx_tex[16] : register(t0);\nSamplerState rsx_samp[16] : register(s0);\n" \
    "cbuffer PSConstants : register(b1) { float4 k[1]; };\n"
static const char* T_PCOL = T_PSH "float4 main(I i) : SV_Target { return i.col0 * k[0]; }\n";
static const char* T_PTEX = T_PSH "float4 main(I i) : SV_Target { return rsx_tex[2].Sample(rsx_samp[2], i.t0.xy); "
                                  "}\n";
#define T_PSI                                                                                \
    "struct PSInput { float4 pos:SV_Position; float4 col0:COLOR0; float4 t0:TEXCOORD0; };\n" \
    "Texture2D    rsx_tex[16] : register(t0);\n"
static const char* T_P2 = T_PSI "struct PSOutput {\n"
                                "    float4 t0 : SV_TARGET0;\n"
                                "    float4 t1 : SV_TARGET1;\n"
                                "};\n"
                                "PSOutput main(PSInput input) {\n"
                                "    PSOutput o; o.t0 = float4(0,1,0,1); o.t1 = float4(1,0,0,1); return o;\n"
                                "}\n";
static const char* T_PMRT = T_PSI "struct PSOutput {\n"
                                  "    float4 t0 : SV_TARGET0;\n"
                                  "    float4 t1 : SV_TARGET1;\n"
                                  "};\n"
                                  "PSOutput main(PSInput input) {\n"
                                  "    PSOutput o; o.t0 = float4(1,0,0,1); o.t1 = float4(0,1,0,1); return o;\n"
                                  "}\n";
static const char* T_P1 = T_PSI "float4 main(PSInput input) : SV_TARGET {\n    return float4(0,0,1,1);\n}\n";
static int t_bad;
static Dictionary* t_resp;
#define t_res (*t_resp)

static void t_draw(u32 p, float x0, float y0, float x1, float y1, float z, const float* col)
{
    const float v[4][8] = { { x0, y0, z, 1, 0, 0, 0, 0 },
                            { x1, y0, z, 1, 1, 0, 0, 0 },
                            { x0, y1, z, 1, 0, 1, 0, 0 },
                            { x1, y1, z, 1, 1, 1, 0, 0 } };
    static const u32 ix[6] = { 0, 1, 2, 2, 1, 3 };
    const float k[4] = { 1, 1, 1, 1 };
    float c[16] = { 1 };
    memcpy(c + 4, col, 16);
    be_bind_pipeline(0, p);
    be_vs_const(0, c, sizeof c);
    be_ps_const(0, k, sizeof k);
    be_draw(0, RSX_TOPOLOGY_TRIANGLES, v, 4, 32, ix, 6);
}

static u32 t_px(u32 s, u32 x, u32 y)
{
    u8 p[4] = {};
    be_readback(0, s, x, y, 1, 1, p, 4);
    return (u32)p[0] << 24 | (u32)p[1] << 16 | (u32)p[2] << 8 | p[3];
}

static void t_check(const char* n, u32 got, u32 want, u32 tol = 0)
{
    bool ok = true;
    for (int s = 0; s < 32; s += 8) {
        const int d = (int)(got >> s & 255) - (int)(want >> s & 255);
        if ((d < 0 ? -d : d) > (int)tol) ok = false;
    }
    if (!ok) t_bad++;
    logf("test %-36s got %08X wanted %08X %s", n, got, want, ok ? "ok" : "WRONG");
    t_res[n] = ok;
}

static u32 t_pipe(const char* ps, const rsx_be_render_state& r, u32 n = 1)
{
    rsx_vertex_layout_plan lay;
    memset(&lay, 0, sizeof lay);
    lay.mask = 3;
    lay.count = 2;
    lay.stride = 32;
    lay.attrs[1] = 1;
    return be_pipeline_create(0, T_VS, ps, &r, &lay, 32, RSX_BE_FMT_R8G8B8A8, n);
}

static Dictionary run_self_test()
{
    t_bad = 0;
    t_resp = new Dictionary;
    const float red[4] = { 1, 0, 0, 1 }, grn[4] = { 0, 1, 0, 1 }, blu[4] = { 0, 0, 1, 1 }, half[4] = { 1, 1, 1, 0.5f };
    const u32 RED = 0xFF0000FF, GRN = 0x00FF00FF, BLU = 0x0000FFFF;
    rsx_be_render_state r;
    memset(&r, 0, sizeof r);
    r.color_mask = 0x01010101;
    r.depth_func = 0x201;
    const u32 A = color_create(RSX_BE_FMT_R8G8B8A8, 64, 64, 0, 0, 1),
              B = color_create(RSX_BE_FMT_R8G8B8A8, 64, 64, 0, 0, 1), Z = be_depth_create(0, 128, 128);

    be_scissor(0, 0, 0, 64, 64);
    be_clear_color(0, A, blu);
    t_check("clear colour", t_px(A, 5, 5), BLU);
    be_bind_targets(0, &A, 1, 0);
    const u32 pc = t_pipe(T_PCOL, r);
    t_draw(pc, -1, 0, 0, 1, 0.5f, red);
    t_check("quad at the top left (y is up)", t_px(A, 5, 5), RED);
    t_check("bottom left untouched", t_px(A, 5, 60), BLU);
    t_check("top right untouched", t_px(A, 60, 5), BLU);
    be_clear_color_rect(0, A, grn, 32, 32, 8, 8);
    t_check("rect clear, inside", t_px(A, 35, 35), GRN);
    t_check("rect clear, outside", t_px(A, 45, 45), BLU);

    rsx_be_render_state q = r;
    q.depth_test = q.depth_write = 1;
    const u32 pz = t_pipe(T_PCOL, q);
    be_bind_targets(0, &A, 1, Z);
    be_clear_depth(0, Z, 3, 1.0f, 0);
    t_draw(pz, -1, -1, 1, 1, 0.3f, red);
    t_draw(pz, -1, -1, 1, 1, 0.6f, grn);
    t_check("depth test, bigger depth target", t_px(A, 20, 20), RED);
    be_clear_depth_rect(0, Z, 1, 1.0f, 0, 0, 0, 16, 16);
    t_draw(pz, -1, -1, 1, 1, 0.6f, grn);
    t_check("depth rect clear, inside", t_px(A, 8, 8), GRN);
    t_check("depth rect clear, outside", t_px(A, 40, 40), RED);

    q = r;
    q.stencil_enable = 1;
    q.s_func = 0x207;
    q.s_func_mask = q.s_write_mask = 0xFF;
    q.s_fail = q.s_zfail = 0x1E00;
    q.s_zpass = 0x1E01;
    const u32 ps1 = t_pipe(T_PCOL, q);
    q.s_func = 0x202;
    q.s_zpass = 0x1E00;
    const u32 ps2 = t_pipe(T_PCOL, q);
    be_clear_depth(0, Z, 3, 1.0f, 0);
    be_clear_color(0, A, blu);
    be_sref(0, 5);
    t_draw(ps1, -1, 0, 0, 1, 0.5f, blu);
    t_draw(ps2, -1, -1, 1, 1, 0.5f, red);
    t_check("stencil, marked part drawn", t_px(A, 5, 5), RED);
    t_check("stencil, the rest kept", t_px(A, 60, 60), BLU);

    q = r;
    q.blend_enable = 1;
    q.sf_rgb = 0x302;
    q.df_rgb = 0x303;
    q.sf_a = 1;
    q.df_a = 0;
    q.eq_rgb = q.eq_a = 0x8006;
    const u32 pb = t_pipe(T_PCOL, q);
    be_bind_targets(0, &A, 1, 0);
    be_clear_color(0, A, blu);
    t_draw(pb, -1, -1, 1, 1, 0, half);
    t_check("alpha blend", t_px(A, 9, 9), 0x8080FF80, 1);
    q = r;
    q.color_mask = 0x01000001;
    const u32 pk = t_pipe(T_PCOL, q);
    const float white[4] = { 1, 1, 1, 1 };
    be_clear_color(0, A, red);
    t_draw(pk, -1, -1, 1, 1, 0, white);
    t_check("colour mask (blue and alpha only)", t_px(A, 9, 9), 0xFF00FFFF);
    q = r;
    q.cull_enable = 1;
    q.cull_face = 0x405;
    q.front_face = 0x901;
    const u32 pcull = t_pipe(T_PCOL, q);
    be_clear_color(0, A, blu);
    t_draw(pcull, -1, -1, 1, 1, 0, red);
    t_check("back-face cull keeps the front", t_px(A, 9, 9), RED);
    be_clear_color(0, A, blu);
    t_draw(pcull, 1, -1, -1, 1, 0, red);
    t_check("back-face cull drops the back", t_px(A, 9, 9), BLU);
    be_scissor(0, 10, 10, 5, 5);
    t_draw(pc, -1, -1, 1, 1, 0, red);
    be_scissor(0, 0, 0, 64, 64);
    t_check("scissor, inside", t_px(A, 12, 12), RED);
    t_check("scissor, outside", t_px(A, 20, 12), BLU);

    const u8 td[16] = { 255, 0, 0, 255, 0, 255, 0, 255, 0, 0, 255, 255, 255, 255, 255, 255 };
    u32 tx[16] = {};
    rsx_be_sampler_desc sd[16];
    memset(sd, 0, sizeof sd);
    sd[2].wrap_s = sd[2].wrap_t = 3;
    tx[2] = be_texture_create(0, RSX_BE_FMT_R8G8B8A8, 2, 2, 1, 1, 0xAAE4, 0x85);
    be_texture_upload(0, tx[2], 0, 0, 2, 2, td, 8, 2);
    const u32 pt = t_pipe(T_PTEX, r);
    be_bind_textures(0, tx, sd, 4);
    t_draw(pt, -1, 1, 1, -1, 0, red);
    t_check("texture, first texel", t_px(A, 5, 5), RED);
    t_check("texture, second texel", t_px(A, 60, 5), GRN);
    t_check("texture, second row", t_px(A, 5, 60), BLU);

    u8 sel[4];
    const u32 cross = 0xAA27;
    rsx_texture_component_remap(cross, 0x85, sel);
    const u8 src[6] = { 255, 0, 0, 255, 0, 255 };
    tx[2] = be_surface_view(0, A, cross, 0x85);
    be_bind_textures(0, tx, sd, 4);
    be_bind_targets(0, &B, 1, 0);
    t_draw(pt, -1, 1, 1, -1, 0, red);
    t_check("target sampled through a swizzle", t_px(B, 5, 5),
            (u32)src[sel[1]] << 24 | (u32)src[sel[2]] << 16 | (u32)src[sel[3]] << 8 | src[sel[0]]);
    tx[2] = be_color_snapshot(0, A);
    be_bind_textures(0, tx, sd, 4);
    t_draw(pt, -1, 1, 1, -1, 0, red);
    t_check("copy of a target sampled", t_px(B, 60, 5), GRN);
    be_clear_depth(0, Z, 3, 0.25f, 0);
    tx[2] = depth_convert(Z, 64, 64, 2);
    be_bind_textures(0, tx, sd, 4);
    t_draw(pt, -1, 1, 1, -1, 0, red);
    t_check("depth sampled as a texture", t_px(B, 5, 5) >> 24, 0x40, 1);

    be_clear_depth(0, Z, 3, 0.5f, 0);
    const u32 dc = be_depth_as_color(0, Z, 64, 64, 0x85);
    t_check("depth read as A8R8G8B8", t_px(dc, 5, 5), 0x00000080);
    float df = 0;
    be_depth_readback(0, Z, 100, 100, 1, 1, &df, 4);
    t_check("depth read back", (u32)(df * 256), 128);
    q = r;
    q.color_mask_mrt = 0xF0;
    const u32 pm = t_pipe(T_PMRT, q, 2), two[2] = { A, B };
    be_bind_targets(0, two, 2, 0);
    t_draw(pm, -1, -1, 1, 1, 0, red);
    t_check("two targets, first", t_px(A, 30, 30), RED);
    t_check("two targets, second", t_px(B, 30, 30), GRN);
    const u32 p21 = t_pipe(T_P2, r, 1), p12 = t_pipe(T_P1, q, 2);
    be_clear_color(0, B, red);
    be_bind_targets(0, two, 2, 0);
    t_draw(p12, -1, -1, 1, 1, 0, red);
    t_check("one output, two targets, first", t_px(A, 30, 30), BLU);
    t_check("one output, two targets, second kept", t_px(B, 30, 30), RED);
    be_bind_targets(0, &A, 1, 0);
    t_draw(p21, -1, -1, 1, 1, 0, red);
    t_check("two outputs, one target", t_px(A, 30, 30), GRN);
    const u8 wr[8] = { 1, 2, 3, 4, 5, 6, 7, 8 };
    be_color_write(0, A, 7, 9, 2, 1, wr, 8);
    t_check("write into a target", t_px(A, 8, 9), 0x05060708);
    t_check("write, next to it", t_px(A, 9, 9), GRN);
    flush();
    t_res["wrong"] = t_bad;
    t_res["failures"] = S.n_fail;
    t_res["skipped"] = S.n_skip;
    return t_res;
}
