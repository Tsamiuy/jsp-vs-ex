/* rd_draw.h -- pipelines, per-draw binding and the draw itself on RenderingDevice.
 * Included by rd_backend.cpp only. */
#pragma once

/* RenderingDevice wants a pixel shader to write exactly the bound targets. A program that declares more (the game draws
 * its four-output programs into one target) or fewer gets a new entry point around it. Returns how many targets it
 * really writes.
 *
 * HUD-only frames: every draw into the HUD's target also goes to a second picture that starts white and gets the draw's
 * alpha but no colour: with the same blending it ends as the share of the scene that is still seen (`twin`: the program
 * with that second output). */
static u32 fit_outputs(std::string& ps, u32 want, bool twin = false)
{
    u32 have = 0;
    char f[64];
    const bool st = ps.find("struct PSOutput {") != std::string::npos;
    if (!st)
        have = 1;
    else
        for (u32 t = 0; t < 4; t++) {
            snprintf(f, sizeof f, "float4 t%u : SV_TARGET%u;", t, t);
            if (ps.find(f) != std::string::npos) have = t + 1;
        }
    if (have == want && !twin) return have;
    const size_t at = ps.rfind(" main(PSInput input)");
    if (at == std::string::npos) return have;
    ps.replace(at, 5, " rsx_program");
    if (!st) {
        const size_t sem = ps.find(" : SV_TARGET", at);
        if (sem != std::string::npos) ps.erase(sem, 12);
    }
    const bool depth = ps.find("float depth : SV_Depth;") != std::string::npos;
    std::string d = "struct RDOutput {\n", b;
    for (u32 t = 0; t < want; t++) {
        snprintf(f, sizeof f, "    float4 t%u : SV_TARGET%u;\n", t, t);
        d += f;
        if (twin && t)
            snprintf(f, sizeof f, "    r.t%u = float4(0, 0, 0, r.t0.a);\n", t);
        else if (t >= have)
            snprintf(f, sizeof f, "    r.t%u = (float4)0;\n", t);
        else if (st)
            snprintf(f, sizeof f, "    r.t%u = o.t%u;\n", t, t);
        else
            snprintf(f, sizeof f, "    r.t%u = o;\n", t);
        b += f;
    }
    if (depth) {
        d += "    float depth : SV_Depth;\n";
        b += "    r.depth = o.depth;\n";
    }
    ps += d + "};\nRDOutput main(PSInput input) {\n    " + (st ? "PSOutput" : "float4") +
          " o = rsx_program(input);\n    RDOutput r;\n" + b + "    return r;\n}\n";
    return have;
}

/* The part of a pipeline that needs no RenderingDevice: HLSL to SPIR-V and what the draw code must know about the
 * programs. The game's programs go through it on a worker thread (rd_work.h). */
struct PipeSrc {
    PackedByteArray v, p;
    rsx_be_render_state rs;
    u32 count = 0, stride = 0, rt_count = 1, outs = 1, sets = 0, cubes = 0, cstage = 0, tag = 0;
    bool split = false, push = false;
    RID shader;
    u64 share = 0; /* its key in s_shared, 0 = not in there */
    std::shared_ptr<std::string> ps;
};

static bool pipe_compile(const char* vs, const char* ps_in, const rsx_be_render_state* rs,
                         const rsx_vertex_layout_plan* lay, u32 stride, u32 rt_count, PipeSrc& o)
{
    std::string fitted = ps_in;
    o.outs = fit_outputs(fitted, rt_count ? rt_count : 1);
    const char* ps = fitted.c_str();
    if (const char* dir = getenv("RSX_RD_SHADERS")) { /* test: every program's text as a file in this folder */
        static volatile LONG made; /* several workers come here */
        const int n = (int)InterlockedIncrement(&made);
        char f[300];
        snprintf(f, sizeof f, "%s/p%03d.hlsl", dir, n);
        o.tag = n;
        if (FILE* h = fopen(f, "wb")) {
            fprintf(h, "// clamp %d\n%s\n// ---- pixel ----\n%s", (int)rs->depth_clamp, vs, ps);
            fclose(h);
        }
    }
    o.ps = std::make_shared<std::string>(ps_in);
    if (!sc::to_spirv(vs, true, o.v) || !sc::to_spirv(ps, false, o.p)) return false;
    o.rs = *rs;
    o.count = lay->count;
    o.stride = stride;
    o.rt_count = rt_count ? rt_count : 1;
    o.sets = sc::used_sets(o.v) | sc::used_sets(o.p);
    o.cstage = (sc::used_sets(o.v) & 1) | (sc::used_sets(o.p) & 1) << 1;
    o.push = sc::uses_push(o.v) || sc::uses_push(o.p);
    o.split = !strstr(ps, "rsx_tex[16]"); /* a program with a cube unit declares its sixteen units one by one */
    for (u32 i = 0; o.split && i < 16; i++) {
        char t[40];
        snprintf(t, sizeof t, "TextureCube rsx_tex%u ", i);
        if (strstr(ps, t)) o.cubes |= 1u << i;
    }
    return true;
}

/* any thread */
static RID shader_make(const PackedByteArray& v, const PackedByteArray& p)
{
    Ref<RDShaderSPIRV> sp;
    sp.instantiate();
    sp->set_stage_bytecode(RD::SHADER_STAGE_VERTEX, v);
    sp->set_stage_bytecode(RD::SHADER_STAGE_FRAGMENT, p);
    return S.rd->shader_create_from_spirv(sp);
}

/* About a quarter of the game's programs differ from another one only in their render state. RenderingDevice wants the
 * state in the pipeline and not in the shader, so these share one shader. Any thread. */
struct Shared {
    PipeSrc src;
    u32 users;
};

static std::unordered_map<u64, Shared> s_shared;
static SRWLOCK s_share_lock = SRWLOCK_INIT;

/* never 0; a = the vertex program (its text, or for a twin its code), kind: how many targets, 0 for a twin */
static u64 share_key(const void* a, size_t n, const std::string& ps, u32 kind)
{
    u64 h = warm_hash(a, n);
    h = warm_hash(ps.data(), ps.size(), h);
    return warm_hash(&kind, 4, h) | 1;
}

static bool share_take(u64 key, PipeSrc& o)
{
    AcquireSRWLockExclusive(&s_share_lock);
    auto it = s_shared.find(key);
    const bool have = it != s_shared.end();
    if (have) {
        it->second.users++;
        o = it->second.src;
    }
    ReleaseSRWLockExclusive(&s_share_lock);
    return have;
}

/* when two threads made the same one, the second keeps its own */
static void share_put(u64 key, PipeSrc& o)
{
    AcquireSRWLockExclusive(&s_share_lock);
    if (!s_shared.count(key)) {
        o.share = key;
        Shared& s = s_shared[key];
        s.src = o;
        s.src.p = PackedByteArray();
        s.users = 1;
    }
    ReleaseSRWLockExclusive(&s_share_lock);
}

/* the thread that owns the device */
static void share_drop(u64 key, RID shader)
{
    bool last = true;
    if (key) {
        AcquireSRWLockExclusive(&s_share_lock);
        auto it = s_shared.find(key);
        last = it != s_shared.end() && !--it->second.users;
        if (last) s_shared.erase(it);
        ReleaseSRWLockExclusive(&s_share_lock);
    }
    if (last && shader.is_valid()) S.garbage.push_back(shader);
}

/* what differs between programs that share a shader */
static void pipe_state(PipeSrc& o, const rsx_be_render_state& rs, const rsx_vertex_layout_plan& lay, u32 stride)
{
    o.rs = rs;
    o.count = lay.count;
    o.stride = stride;
}

/* any thread: compiled and with its shader, or one that is there already; the two times in ms */
static bool pipe_source(const std::string& vs, const std::string& ps, const rsx_be_render_state& rs,
                        const rsx_vertex_layout_plan& lay, u32 stride, u32 rtc, PipeSrc& o, double& comp, double& mk)
{
    const u64 key = share_key(vs.data(), vs.size(), ps, rtc ? rtc : 1);
    comp = mk = 0;
    if (share_take(key, o)) {
        pipe_state(o, rs, lay, stride);
        return true;
    }
    const double t = now_ms();
    const bool ok = pipe_compile(vs.c_str(), ps.c_str(), &rs, &lay, stride, rtc, o);
    const double t1 = now_ms();
    comp = t1 - t;
    if (!ok) return false;
    o.shader = shader_make(o.v, o.p);
    mk = now_ms() - t1;
    if (!o.shader.is_valid()) return false;
    share_put(key, o);
    return true;
}

static u32 pipe_make(const PipeSrc& o)
{
    const double t0 = now_ms();
    RID sh = o.shader.is_valid() ? o.shader : shader_make(o.v, o.p);
    const double ms = now_ms() - t0;
    S.mk_ms += ms;
    if (ms > S.mk_max) S.mk_max = ms;
    if (!sh.is_valid()) {
        S.n_fail++;
        logf("shader_create_from_spirv failed");
        return 0;
    }
    Pipe P;
    P.used = true;
    P.tag = o.tag;
    P.shader = sh;
    P.share = o.share;
    P.rs = o.rs;
    P.stride = o.stride;
    P.rt_count = o.rt_count;
    P.inputs = o.count;
    P.outs = o.outs;
    P.sets = o.sets;
    P.split = o.split;
    P.cubes = o.cubes;
    P.cstage = o.cstage;
    P.push = o.push;
    P.ps = o.ps;
    P.v = o.v;
    if (o.count) {
        TypedArray<Ref<RDVertexAttribute>> at;
        for (u32 n = 0; n < o.count; n++) {
            Ref<RDVertexAttribute> a;
            a.instantiate();
            a->set_binding(0);
            a->set_location(n);
            a->set_offset(n * 16);
            a->set_stride(o.stride);
            a->set_format(RD::DATA_FORMAT_R32G32B32A32_SFLOAT);
            a->set_frequency(RD::VERTEX_FREQUENCY_VERTEX);
            at.push_back(a);
        }
        P.vfmt = S.rd->vertex_format_create(at);
    }
    S.pipe.push_back(P);
    S.n_pipes++;
    return (u32)S.pipe.size();
}

static u32 be_pipeline_create(void*, const char* vs, const char* ps, const rsx_be_render_state* rs,
                              const rsx_vertex_layout_plan* lay, u32 stride, rsx_be_format, u32 rt_count)
{
    PipeSrc o;
    if (!pipe_compile(vs, ps, rs, lay, stride, rt_count, o)) {
        S.n_fail++;
        return 0;
    }
    return pipe_make(o);
}

static void be_pipeline_release(void*, u32 h)
{
    if (h && h <= S.pipe.size() && S.pipe[h - 1].used && !S.pipe[h - 1].busy) {
        Pipe& P = S.pipe[h - 1];
        for (auto& v : P.variants) /* they go with their shader, but that may have other users */
            if (v.second.is_valid()) S.garbage.push_back(v.second);
        share_drop(P.share, P.shader);
        share_drop(P.twin_share, P.twin);
        P = Pipe();
    }
}

static RD::BlendFactor blend_factor(u32 v)
{
    switch (v & 0xFFFF) {
    case 0: return RD::BLEND_FACTOR_ZERO;
    case 0x300: return RD::BLEND_FACTOR_SRC_COLOR;
    case 0x301: return RD::BLEND_FACTOR_ONE_MINUS_SRC_COLOR;
    case 0x302: return RD::BLEND_FACTOR_SRC_ALPHA;
    case 0x303: return RD::BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    case 0x304: return RD::BLEND_FACTOR_DST_ALPHA;
    case 0x305: return RD::BLEND_FACTOR_ONE_MINUS_DST_ALPHA;
    case 0x306: return RD::BLEND_FACTOR_DST_COLOR;
    case 0x307: return RD::BLEND_FACTOR_ONE_MINUS_DST_COLOR;
    case 0x308: return RD::BLEND_FACTOR_SRC_ALPHA_SATURATE;
    default: return RD::BLEND_FACTOR_ONE;
    }
}

static RD::BlendOperation blend_op(u32 v)
{
    switch (v & 0xFFFF) {
    case 0x8007: return RD::BLEND_OP_MINIMUM;
    case 0x8008: return RD::BLEND_OP_MAXIMUM;
    case 0x800A: return RD::BLEND_OP_SUBTRACT;
    case 0x800B: return RD::BLEND_OP_REVERSE_SUBTRACT;
    default: return RD::BLEND_OP_ADD;
    }
}

static RD::StencilOperation st_op(u32 v)
{
    switch (v & 0xFFFF) {
    case 0: return RD::STENCIL_OP_ZERO;
    case 0x1E01: return RD::STENCIL_OP_REPLACE;
    case 0x1E02: return RD::STENCIL_OP_INCREMENT_AND_CLAMP;
    case 0x1E03: return RD::STENCIL_OP_DECREMENT_AND_CLAMP;
    case 0x150A: return RD::STENCIL_OP_INVERT;
    case 0x8507: return RD::STENCIL_OP_INCREMENT_AND_WRAP;
    case 0x8508: return RD::STENCIL_OP_DECREMENT_AND_WRAP;
    default: return RD::STENCIL_OP_KEEP;
    }
}

static RD::CompareOperator cmp(u32 v) { return (RD::CompareOperator)(v & 7u); }

/* the program with the second output; any thread */
static PipeSrc twin_make(const std::string& ps, const PackedByteArray& v)
{
    const u64 key = share_key(v.ptr(), (size_t)v.size(), ps, 0);
    PipeSrc o;
    if (share_take(key, o)) return o;
    std::string t = ps;
    PackedByteArray p;
    fit_outputs(t, 2, true);
    if (!sc::to_spirv(t.c_str(), false, p)) return o;
    o.shader = shader_make(v, p);
    if (o.shader.is_valid()) share_put(key, o);
    return o;
}

/* later: a worker makes it, and until then this is false */
static bool twin_ready(Pipe& P, bool later)
{
    if (P.twin_state == 2) return P.twin.is_valid();
    if (P.twin_state == 1) return false;
    const u32 a = P.rs.sf_rgb & 0xFFFF, b = P.rs.df_rgb & 0xFFFF, e = P.rs.eq_rgb & 0xFFFF;
    if (P.rs.blend_enable &&
        (a == 0x306 || a == 0x307 || b == 0x300 || b == 0x301 || e == 0x8007 || e == 0x8008 || e == 0x800A))
        logf("HUD-only: a draw with blending %x %x %x cannot be laid over another scene exactly", a, b, e);
    if (!later) {
        const PipeSrc o = twin_make(*P.ps, P.v);
        P.twin = o.shader;
        P.twin_share = o.share;
        P.twin_state = 2;
        if (!P.twin.is_valid()) S.n_fail++;
        return P.twin.is_valid();
    }
    P.twin_state = 1;
    P.busy++;
    Pipe* pp = &P;
    auto ps = P.ps;
    const PackedByteArray v = P.v;
    work_add(0, [=]() -> Fn {
        const PipeSrc o = twin_make(*ps, v);
        const RID r = o.shader;
        const u64 share = o.share;
        return [=] {
            pp->twin = r;
            pp->twin_share = share;
            pp->twin_state = 2;
            pp->busy--;
            if (!r.is_valid()) {
                S.n_fail++;
                logf("HUD-only: a program could not be made");
            }
        };
    });
    return false;
}

static void warn_masks()
{
    static bool once;
    if (!once) {
        once = true;
        logf("a blended draw that writes only some colour channels: not possible with Godot's D3D12 "
             "driver, all are written");
    }
}

/* what tells a program's pipelines apart: framebuffer format, topology, stencil reference, depth bounds and bias */
struct VarKey {
    int64_t ff;
    u32 topo, sref;
    float b[2], bias[2];
};

static RID variant_make(Pipe& P, const VarKey& k, u32 n, bool has_depth, bool later, bool hud);

/* n: colour targets. later: a worker may make it, and until then there is no RID. hud: the twin program. */
static RID variant(Pipe& P, RID fb, u32 n, bool has_depth, rsx_topology topo, bool later = false, bool hud = false)
{
    const rsx_be_render_state& r = P.rs;
    const bool st = has_depth && r.stencil_enable, db = has_depth && r.depth_bounds_test;
    VarKey k;
    memset(&k, 0, sizeof k);
    k.ff = S.rd->framebuffer_get_format(fb);
    k.topo = topo;
    k.sref = st ? S.sref & 0xFF : 0;
    if (db) memcpy(k.b, S.bounds, 8);
    if (has_depth) memcpy(k.bias, S.bias, 8);
    std::string key((char*)&k, sizeof k);
    auto it = P.variants.find(key);
    if (it != P.variants.end()) return it->second;
    if (later && P.making.count(key)) return RID();
    if (P.note && !hud)
        if (auto f = S.ff_att.find(k.ff); f != S.ff_att.end() && f->second.size() <= 5) {
            WarmVar w;
            memset(&w, 0, sizeof w);
            w.topo = k.topo;
            w.sref = k.sref;
            memcpy(w.b, k.b, 8);
            memcpy(w.bias, k.bias, 8);
            w.n = n;
            w.na = (u32)f->second.size();
            for (u32 i = 0; i < w.na; i++) w.a[i] = f->second[i];
            warm_note_var(P.note, w);
        }
    return variant_make(P, k, n, has_depth, later, hud);
}

static RID variant_make(Pipe& P, const VarKey& k, u32 n, bool has_depth, bool later, bool hud)
{
    const rsx_be_render_state& r = P.rs;
    const u32 topo = k.topo;
    const std::string key((const char*)&k, sizeof k);
    const bool st = has_depth && r.stencil_enable, db = has_depth && r.depth_bounds_test,
               dt = has_depth && r.depth_test;
    Ref<RDPipelineRasterizationState> ra;
    ra.instantiate();
    ra->set_enable_depth_clamp(r.depth_clamp != 0);
    ra->set_cull_mode(!r.cull_enable                                   ? RD::POLYGON_CULL_DISABLED
                      : (r.cull_face == 0x404 || r.cull_face == 0x408) ? RD::POLYGON_CULL_FRONT
                                                                       : RD::POLYGON_CULL_BACK);
    ra->set_front_face(r.front_face == 0x901 ? RD::POLYGON_FRONT_FACE_COUNTER_CLOCKWISE
                                             : RD::POLYGON_FRONT_FACE_CLOCKWISE);
    if (k.bias[0] != 0 || k.bias[1] != 0) {
        ra->set_depth_bias_enabled(true);
        ra->set_depth_bias_slope_factor(k.bias[0]);
        ra->set_depth_bias_constant_factor(k.bias[1]);
    }
    Ref<RDPipelineMultisampleState> ms;
    ms.instantiate();
    Ref<RDPipelineDepthStencilState> ds;
    ds.instantiate();
    ds->set_enable_depth_test(dt);
    ds->set_enable_depth_write(dt && r.depth_write);
    ds->set_depth_compare_operator(cmp(r.depth_func));
    if (db) {
        ds->set_enable_depth_range(true);
        ds->set_depth_range_min(k.b[0]);
        ds->set_depth_range_max(k.b[1]);
    }
    if (st) {
        const bool two = r.stencil_two_sided;
        ds->set_enable_stencil(true);
        ds->set_front_op_compare(cmp(r.s_func));
        ds->set_front_op_fail(st_op(r.s_fail));
        ds->set_front_op_depth_fail(st_op(r.s_zfail));
        ds->set_front_op_pass(st_op(r.s_zpass));
        ds->set_back_op_compare(cmp(two ? r.bs_func : r.s_func));
        ds->set_back_op_fail(st_op(two ? r.bs_fail : r.s_fail));
        ds->set_back_op_depth_fail(st_op(two ? r.bs_zfail : r.s_zfail));
        ds->set_back_op_pass(st_op(two ? r.bs_zpass : r.s_zpass));
        ds->set_front_op_compare_mask(r.s_func_mask & 0xFF);
        ds->set_back_op_compare_mask(r.s_func_mask & 0xFF);
        ds->set_front_op_write_mask(r.s_write_mask & 0xFF);
        ds->set_back_op_write_mask(r.s_write_mask & 0xFF);
        ds->set_front_op_reference(k.sref);
        ds->set_back_op_reference(k.sref);
    }
    Color blend_c(1, 1, 1, 1);
    Ref<RDPipelineColorBlendState> bs;
    bs.instantiate();
    TypedArray<Ref<RDPipelineColorBlendStateAttachment>> as;
    const RID prog = hud ? P.twin : P.shader;
    for (u32 j = 0; j < n; j++) {
        const u32 i = hud ? 0 : j; /* the second picture blends as the first */
        Ref<RDPipelineColorBlendStateAttachment> a;
        a.instantiate();
        const u32 m = r.color_mask, mm = r.color_mask_mrt >> (4 * i);
        a->set_enable_blend(i ? ((r.blend_mrt >> i) & 1u) != 0 : r.blend_enable != 0);
        a->set_src_color_blend_factor(blend_factor(r.sf_rgb));
        a->set_dst_color_blend_factor(blend_factor(r.df_rgb));
        a->set_color_blend_op(blend_op(r.eq_rgb));
        a->set_src_alpha_blend_factor(blend_factor(r.sf_a));
        a->set_dst_alpha_blend_factor(blend_factor(r.df_a));
        a->set_alpha_blend_op(blend_op(r.eq_a));
        a->set_write_r(i ? (mm & 2u) != 0 : (m & 0x00FF0000u) != 0);
        a->set_write_g(i ? (mm & 4u) != 0 : (m & 0x0000FF00u) != 0);
        a->set_write_b(i ? (mm & 8u) != 0 : (m & 0x000000FFu) != 0);
        a->set_write_a(i ? (mm & 1u) != 0 : (m & 0xFF000000u) != 0);
        if (i >= P.outs) {
            a->set_write_r(false);
            a->set_write_g(false);
            a->set_write_b(false);
            a->set_write_a(false);
        }
        if (S.d3d12) {
            /* Godot 4.7.2's D3D12 driver writes every channel whatever the write mask says, so the mask is made with
             * blending: colour and alpha apart, or single colour channels through the blend constant. */
            const bool wr = a->get_write_r(), wg = a->get_write_g(), wb = a->get_write_b(), wa = a->get_write_a();
            if (!(wr && wg && wb && wa)) {
                if (!a->get_enable_blend()) {
                    a->set_enable_blend(true);
                    a->set_color_blend_op(RD::BLEND_OP_ADD);
                    a->set_alpha_blend_op(RD::BLEND_OP_ADD);
                    a->set_src_color_blend_factor(RD::BLEND_FACTOR_ONE);
                    a->set_dst_color_blend_factor(RD::BLEND_FACTOR_ZERO);
                    a->set_src_alpha_blend_factor(RD::BLEND_FACTOR_ONE);
                    a->set_dst_alpha_blend_factor(RD::BLEND_FACTOR_ZERO);
                    if ((wr || wg || wb) && !(wr && wg && wb)) {
                        a->set_src_color_blend_factor(RD::BLEND_FACTOR_CONSTANT_COLOR);
                        a->set_dst_color_blend_factor(RD::BLEND_FACTOR_ONE_MINUS_CONSTANT_COLOR);
                        blend_c = Color(wr, wg, wb, 1);
                    }
                } else if ((wr || wg || wb) && !(wr && wg && wb))
                    warn_masks();
                if (!wr && !wg && !wb) {
                    a->set_color_blend_op(RD::BLEND_OP_ADD);
                    a->set_src_color_blend_factor(RD::BLEND_FACTOR_ZERO);
                    a->set_dst_color_blend_factor(RD::BLEND_FACTOR_ONE);
                }
                if (!wa) {
                    a->set_alpha_blend_op(RD::BLEND_OP_ADD);
                    a->set_src_alpha_blend_factor(RD::BLEND_FACTOR_ZERO);
                    a->set_dst_alpha_blend_factor(RD::BLEND_FACTOR_ONE);
                }
            }
        }
        as.push_back(a);
    }
    bs->set_attachments(as);
    bs->set_blend_constant(blend_c);
    static const RD::RenderPrimitive prim[6] = { RD::RENDER_PRIMITIVE_TRIANGLES, RD::RENDER_PRIMITIVE_POINTS,
                                                 RD::RENDER_PRIMITIVE_LINES,     RD::RENDER_PRIMITIVE_LINESTRIPS,
                                                 RD::RENDER_PRIMITIVE_TRIANGLES, RD::RENDER_PRIMITIVE_TRIANGLE_STRIPS };
    if (later) {
        P.making.insert(key);
        P.busy++;
        Pipe* pp = &P;
        RD* rd = S.rd;
        const RID sh = prog;
        const int64_t ff = k.ff, vf = P.vfmt;
        const RD::RenderPrimitive pt = prim[topo];
        work_add(0, [=]() -> Fn {
            const double t = now_ms();
            const RID r = rd->render_pipeline_create(sh, ff, vf, pt, ra, ms, ds, bs);
            const double took = now_ms() - t;
            return [=] {
                pp->making.erase(key);
                pp->busy--;
                pp->variants[key] = r;
                S.n_variants++;
                S.var_ms += took;
                if (took > S.var_max) S.var_max = took;
                if (!r.is_valid()) {
                    S.n_fail++;
                    logf("render_pipeline_create failed (worker)");
                }
            };
        });
        return RID();
    }
    const double t0 = now_ms();
    RID p = S.rd->render_pipeline_create(prog, k.ff, P.vfmt, prim[topo], ra, ms, ds, bs);
    {
        const double took = now_ms() - t0;
        S.var_ms += took;
        if (took > S.var_max) S.var_max = took;
    }
    if (!p.is_valid()) {
        S.n_fail++;
        logf("render_pipeline_create failed (topology %d, %u targets, depth %d)", (int)topo, n, has_depth);
    }
    S.n_variants++;
    return P.variants[key] = p;
}

/* ---- per-draw state ---- */
static void be_bind_targets(void*, const u32* s, u32 n, u32 d)
{
    S.nrt = n > 4 ? 4 : n;
    for (u32 i = 0; i < S.nrt; i++) S.rt[i] = s[i];
    S.depth = d;
}

static void be_bind_pipeline(void*, u32 p) { S.pipeline = p; }

static void be_vs_const(void*, const void* d, u32 n) { S.vs.assign((const u8*)d, (const u8*)d + n); }

static void be_ps_const(void*, const void* d, u32 n) { S.ps.assign((const u8*)d, (const u8*)d + n); }

static void be_bind_textures(void*, const u32* t, const rsx_be_sampler_desc* s, u32 m)
{
    S.tmask = m;
    for (u32 i = 0; i < 16; i++)
        if (m >> i & 1) {
            S.tex[i] = t[i];
            S.sd[i] = s[i];
        }
}

static void be_bind_vtextures(void*, const u32* t, const rsx_be_sampler_desc* s, u32 m)
{
    S.vmask = m;
    for (u32 i = 0; i < 4; i++)
        if (m >> i & 1) {
            S.vtex[i] = t[i];
            S.vsd[i] = s[i];
        }
}

static void be_viewport(void*, float x, float y, float w, float h)
{
    S.vp[0] = x;
    S.vp[1] = y;
    S.vp[2] = w;
    S.vp[3] = h;
}

static void be_scissor(void*, u32 x, u32 y, u32 w, u32 h)
{
    S.sc[0] = x;
    S.sc[1] = y;
    S.sc[2] = w;
    S.sc[3] = h;
    S.have_sc = true;
}

static void be_sref(void*, u32 r) { S.sref = r; }

static float bound(float v, float open) { return v != v ? open : v < 0 ? 0 : v > 1 ? 1 : v; }

static void be_bounds(void*, float a, float b)
{
    S.bounds[0] = bound(a, 0);
    S.bounds[1] = bound(b, 1);
}

static void be_bias(void*, float slope, float units, u32 bits)
{
    S.bias[0] = slope;
    S.bias[1] = bits == 16 ? units * 256.0f : units; /* our D32F steps like D24 near 1.0; a Z16 step is 256 of those */
}

static RID sampler(const rsx_be_sampler_desc& d)
{
    const std::string key((const char*)&d, sizeof d);
    auto it = S.samp.find(key);
    if (it != S.samp.end()) return it->second;
    auto wrap = [&](u32 w) {
        switch (w & 0xF) {
        case 1: return RD::SAMPLER_REPEAT_MODE_REPEAT;
        case 2: return RD::SAMPLER_REPEAT_MODE_MIRRORED_REPEAT;
        case 4: return d.border == 3 ? RD::SAMPLER_REPEAT_MODE_CLAMP_TO_EDGE : RD::SAMPLER_REPEAT_MODE_CLAMP_TO_BORDER;
        default: return RD::SAMPLER_REPEAT_MODE_CLAMP_TO_EDGE;
        }
    };
    auto filt = [](u8 l) { return l ? RD::SAMPLER_FILTER_LINEAR : RD::SAMPLER_FILTER_NEAREST; };
    Ref<RDSamplerState> s;
    s.instantiate();
    s->set_min_filter(filt(d.min_linear));
    s->set_mag_filter(filt(d.mag_linear));
    s->set_mip_filter(filt(d.mip_linear));
    s->set_repeat_u(wrap(d.wrap_s));
    s->set_repeat_v(wrap(d.wrap_t));
    s->set_repeat_w(wrap(d.wrap_r));
    const float mx = d.mip_present ? d.max_lod : d.min_lod;
    s->set_min_lod(d.min_lod);
    s->set_max_lod(mx < d.min_lod ? d.min_lod : mx);
    static const bool plain = getenv("RSX_RD_NOBIAS") != nullptr; /* test: no bias and no anisotropy */
    if (!plain) {
        s->set_lod_bias(d.lod_bias);
        if (d.max_aniso > 1) {
            s->set_use_anisotropy(true);
            s->set_anisotropy_max(d.max_aniso);
        }
    }
    s->set_border_color(d.border == 1   ? RD::SAMPLER_BORDER_COLOR_FLOAT_OPAQUE_BLACK
                        : d.border == 2 ? RD::SAMPLER_BORDER_COLOR_FLOAT_OPAQUE_WHITE
                                        : RD::SAMPLER_BORDER_COLOR_FLOAT_TRANSPARENT_BLACK);
    return S.samp[key] = S.rd->sampler_create(s);
}

static RID sample_rid(u32 h, bool cube)
{
    if (h && h < S.obj.size()) {
        const Obj& o = S.obj[h];
        if ((o.kind == TEXTURE || o.kind == COLOR || o.kind == VIEW) && o.cube == cube) return o.rid;
        if (o.kind == DEPTH && !cube) return o.ver[o.cur].rid; /* only rd_depth.h binds one */
    }
    return RID();
}

static Ref<RDUniform> uni(RD::UniformType t, u32 b)
{
    Ref<RDUniform> u;
    u.instantiate();
    u->set_uniform_type(t);
    u->set_binding((int32_t)b);
    return u;
}

static PackedByteArray bytes(const void* d, size_t n, size_t pad = 0)
{
    PackedByteArray a;
    a.resize((int64_t)(n > pad ? n : pad));
    memset(a.ptrw(), 0, (size_t)a.size());
    memcpy(a.ptrw(), d, n);
    return a;
}

static void probe_depth(const char*, u32, u32, u32);

/* where a draw's data lies: in the batch's buffers or the long-lived mesh buffers (rd_live.h), or in buffers of its own
 * (be_draw) */
struct DrawSrc {
    RID cb, vb, ib;
    bool later = false; /* what is not made yet may be made on a worker, the draw is left out */
    bool keep_i = false; /* the indices are in the long-lived buffer */
    /* first constant row of each program, byte of the first vertex, first index */
    u32 vs0 = 0, ps0 = 0, voff = 0, i0 = 0;
};

/* Test, in the running game: which draws change one pixel of the picture. RSX_RD_PICK=<file>. Write "x y" (in 1280 x
 * 720 pixels) into that file while the game runs: it is read and removed at a present, and the next frame gives a log
 * line for each draw that changed the pixel, with its state and textures. A negative x logs every draw up to the third
 * present from then on (as RSX_RD_TRACE does all the time). See pick_tick in rd_live.h. */
static void pick_draw(const Pipe& P)
{
    Obj* o = get(S.rt[0], COLOR);
    if (!o || o->w / o->k != 1280 || o->h / o->k != 720 || fmt_info(o->fmt).bpp > 8) return;
    end_list();
    const int hdr = fmt_info(o->fmt).bpp == 8;
    RID& t = S.pick_tex[hdr];
    if (!t.is_valid())
        t = make_tex(fmt_info(o->fmt).f, 1, 1, 1, false,
                     RD::TEXTURE_USAGE_CAN_COPY_TO_BIT | RD::TEXTURE_USAGE_CAN_COPY_FROM_BIT |
                         RD::TEXTURE_USAGE_SAMPLING_BIT,
                     plain_view());
    S.rd->texture_copy(o->rid, t, Vector3(S.pick_x * o->k, S.pick_y * o->k, 0), Vector3(), Vector3(1, 1, 1), 0, 0, 0,
                       0);
    PackedByteArray a = S.rd->texture_get_data(t, 0);
    if (a.size() < 4 || !memcmp(a.ptr(), S.pick_last, a.size() < 16 ? a.size() : 16)) return;
    memcpy(S.pick_last, a.ptr(), a.size() < 16 ? a.size() : 16);
    const rsx_be_render_state& r = P.rs;
    std::string x;
    char b[120];
    for (u32 u = 0; u < 16; u++)
        if (S.tmask >> u & 1) {
            const Obj& q = S.obj[S.tex[u]];
            snprintf(b, sizeof b, " t%u=%u:k%d %ux%u f%d m%u remap%x", u, S.tex[u], (int)q.kind, q.w, q.h, (int)q.fmt,
                     q.mips, q.remap);
            x += b;
        }
    std::string rs;
    for (size_t i = 0; i < sizeof r; i += 4) {
        snprintf(b, sizeof b, " %x", ((const u32*)&r)[i / 4]);
        rs += b;
    }
    logf("PICK draw %u rt%u f%d -> %d %d %d %d (%02x%02x %02x%02x) pipe %u text %u rs%s |%s", S.n_draw, S.rt[0],
         (int)o->fmt, a[0], a[1], a[2], a[3], a[1], a[0], a[3], a[2], S.pipeline, P.tag, rs.c_str(), x.c_str());
}

static void draw_from(rsx_topology topo, u32 nv, u32 stride, u32 ni, const DrawSrc& q)
{
    if (q.later && S.pipe_wait) {
        S.n_pending++;
        if (S.hud_warm && S.rt[0] == S.hud_warm) S.warm_miss++;
        return;
    }
    if (!S.pipeline || S.pipeline > S.pipe.size() || !nv) return warn_once("no pipeline");
    if (topo < RSX_TOPOLOGY_POINTS || topo > RSX_TOPOLOGY_TRIANGLE_STRIP) return warn_once("topology");
    Pipe& P = S.pipe[S.pipeline - 1];
    if (!P.used) return warn_once("released pipeline");
    if (P.inputs && (!q.vb.is_valid() || stride != P.stride))
        return warn_once("vertex stride differs from the pipeline's");
    if (!S.nrt || S.nrt != P.rt_count) return warn_once("target count differs from the pipeline's");
    RID c[4];
    Obj* t0 = get(S.rt[0], COLOR);
    if (!t0) return warn_once("no colour target");
    /* from here in the game's pixels; the texture has K x K for each */
    const u32 K = t0->k, w = t0->w / K, h = t0->h / K;
    for (u32 i = 0; i < S.nrt; i++) {
        Obj* t = get(S.rt[i], COLOR);
        if (!t || t->w != t0->w || t->h != t0->h) return warn_once("colour targets of different sizes");
        c[i] = t->rid;
    }
    u32 x0 = 0, y0 = 0, x1 = w, y1 = h;
    if (S.have_sc) {
        x0 = S.sc[0] < w ? S.sc[0] : w;
        y0 = S.sc[1] < h ? S.sc[1] : h;
        const u64 ex = (u64)S.sc[0] + S.sc[2], ey = (u64)S.sc[1] + S.sc[3];
        x1 = ex < w ? (u32)ex : w;
        y1 = ey < h ? (u32)ey : h;
    }

    /* RenderingDevice draws to the whole target and has no viewport call. The engine passes the surface clip size,
     * which is smaller than the target when a surface is reused (a 1024x1024 shadow map in a 2048x1024 one), so the
     * viewport goes into the vertex program's own position transform (rd_vp, constants_to_buffer) and the scissor. */
    struct {
        u32 vs, ps;
        float ik;
        u32 pad;
        float vp[4];
    } push = { q.vs0, q.ps0, 1.0f / (float)K, 0, { 1, 1, 0, 0 } };

    if (S.vp[2] > 0 && S.vp[3] > 0 && (S.vp[0] != 0 || S.vp[1] != 0 || S.vp[2] != (float)w || S.vp[3] != (float)h)) {
        push.vp[0] = S.vp[2] / w;
        push.vp[1] = S.vp[3] / h;
        push.vp[2] = (2 * S.vp[0] + S.vp[2]) / w - 1;
        push.vp[3] = 1 - (2 * S.vp[1] + S.vp[3]) / h;
        const float r = S.vp[0] + S.vp[2], b = S.vp[1] + S.vp[3];
        if (S.vp[0] > x0) x0 = (u32)S.vp[0];
        if (S.vp[1] > y0) y0 = (u32)S.vp[1];
        if (r < x1) x1 = (u32)r;
        if (b < y1) y1 = (u32)b;
    }
    if (x1 <= x0 || y1 <= y0) return;
    for (u32 u = 0; u < 16; u++)
        if (S.tmask >> u & 1) sync_texture(S.tex[u]);
    for (u32 u = 0; u < 4; u++)
        if (S.vmask >> u & 1) sync_texture(S.vtex[u]);

    RID d;
    if (Obj* z = get(S.depth, DEPTH)) {
        /* the game leaves its depth bound in full-screen passes that neither test nor write it: no copy at this pass's
         * size for those */
        const DepthVer& v = z->ver[z->cur];
        const rsx_be_render_state& r = P.rs;
        static const bool keep = getenv("RSX_RD_DEPTH_KEEP") != nullptr;
        if ((v.w == t0->w && v.h == t0->h && v.k == K) || r.depth_test || r.stencil_enable || r.depth_bounds_test ||
            keep)
            d = depth_sized(*z, t0->w, t0->h, K);
    }
    const bool hud = S.hud_s && S.nrt == 1 && S.rt[0] == S.hud_s;
    if (hud) {
        c[1] = S.hud_t;
        if (!twin_ready(P, q.later)) {
            S.n_pending++;
            return;
        }
    }
    if (S.hud_warm && S.nrt == 1 && S.rt[0] == S.hud_warm) {
        /* a whole frame before HUD-only starts: make this draw's second program and pipeline now */
        S.warm_n++;
        if (!twin_ready(P, q.later))
            S.warm_miss += P.twin_state != 2;
        else {
            const RID c2[4] = { c[0], S.hud_t }, f2 = framebuffer(c2, 2, d);
            if (f2.is_valid() && !variant(P, f2, 2, d.is_valid(), topo, q.later, true).is_valid() && !P.making.empty())
                S.warm_miss++;
        }
    }
    const u32 nc = hud ? 2 : S.nrt;
    RID fb = framebuffer(c, nc, d);
    if (!fb.is_valid()) return warn_once("framebuffer_create failed");
    RID pl = variant(P, fb, nc, d.is_valid(), topo, q.later, hud);
    if (!pl.is_valid() && !P.making.empty()) {
        S.n_pending++;
        return;
    }
    if (!pl.is_valid()) return warn_once("pipeline variant failed");

    RID set[3];
    if (P.sets & 1) {
        const u64 k[2] = { (u64)q.cb.get_id(), P.cstage };
        State::SetEntry& c = S.con_sets[std::string((const char*)k, sizeof k)];
        c.used = S.frame;
        if (!c.r.is_valid() || !S.rd->uniform_set_is_valid(c.r)) {
            TypedArray<Ref<RDUniform>> us;
            Ref<RDUniform> u = uni(RD::UNIFORM_TYPE_STORAGE_BUFFER, 0);
            u->add_id(q.cb);
            us.push_back(u);
            c.r = S.rd->uniform_set_create(us, P.shader, 0);
            if (!c.r.is_valid()) return warn_once("uniform_set_create failed");
        }
        set[0] = c.r;
    }
    if (P.sets & 6) {
        RID t[20], sm[20];
        const u32 sig = (u32)P.split | P.cubes << 1 | (P.sets & 6) << 17 | (S.vmask & 15) << 20;
        for (u32 u = 0; u < 16; u++) {
            const bool cube = P.cubes >> u & 1;
            t[u] = (S.tmask >> u & 1) ? sample_rid(S.tex[u], cube) : RID();
            if (t[u].is_valid()) {
                rsx_be_sampler_desc d;
                memcpy(&d, &S.sd[u], sizeof d);
                if (d.mip_present && d.max_lod + 1 >= (float)S.obj[S.tex[u]].mips) d.max_lod = 16;
                sm[u] = sampler(d);
            } else
                sm[u] = S.dummy_samp;
            if (!t[u].is_valid()) t[u] = cube ? S.dummy_cube : S.dummy;
        }
        for (u32 u = 0; u < 4; u++)
            if (S.vmask >> u & 1) {
                t[16 + u] = sample_rid(S.vtex[u], false);
                if (!t[16 + u].is_valid()) t[16 + u] = S.dummy;
                sm[16 + u] = sampler(S.vsd[u]);
            }
        /* samplers: any set will do whose samplers agree on the units this draw reads; the others are filled with what
         * the unit had last */
        std::string samp_key;
        if (P.sets & 4) {
            u64 want[21] = {};
            for (u32 u = 0; u < 20; u++)
                if (u < 16 ? (S.tmask >> u & 1) : (S.vmask >> (u - 16) & 1)) want[u] = (u64)sm[u].get_id();
            want[20] = S.vmask & 15;
            const std::string ak((const char*)want, sizeof want);
            auto al = S.samp_alias.find(ak);
            if (al != S.samp_alias.end())
                samp_key = al->second;
            else {
                for (auto& s : S.samp_sets) {
                    if (s.second.vm != want[20] || !s.second.r.is_valid() || !S.rd->uniform_set_is_valid(s.second.r))
                        continue;
                    bool ok = true;
                    for (u32 u = 0; ok && u < 20; u++) ok = !want[u] || want[u] == s.second.id[u];
                    if (ok) {
                        samp_key = s.first;
                        break;
                    }
                }
                if (samp_key.empty()) {
                    for (u32 u = 0; u < 16; u++) {
                        if (want[u])
                            S.last_samp[u] = sm[u];
                        else if (S.last_samp[u].is_valid())
                            sm[u] = S.last_samp[u];
                    }
                    u64 id[21] = {};
                    for (u32 u = 0; u < 20; u++) id[u] = (u64)sm[u].get_id();
                    id[20] = want[20];
                    samp_key.assign((const char*)id, sizeof id);
                    State::SetEntry& n = S.samp_sets[samp_key];
                    memcpy(n.id, id, sizeof n.id);
                    n.vm = (u32)want[20];
                }
                S.samp_alias[ak] = samp_key;
            }
        }
        for (int k = 1; k < 3; k++)
            if (P.sets >> k & 1) {
                const RID* r = k == 1 ? t : sm;
                u64 id[21];
                for (u32 u = 0; u < 20; u++) id[u] = (u64)r[u].get_id();
                id[20] = sig; /* key of the texture set: how they are declared is part of it; samplers: samp_key */
                State::SetEntry& ce =
                    k == 1 ? S.tex_sets[std::string((const char*)id, sizeof id)] : S.samp_sets[samp_key];
                ce.used = S.frame;
                RID& c = ce.r;
                if (!c.is_valid() || !S.rd->uniform_set_is_valid(c)) {
                    TypedArray<Ref<RDUniform>> us;
                    const RD::UniformType ty = k == 1 ? RD::UNIFORM_TYPE_TEXTURE : RD::UNIFORM_TYPE_SAMPLER;
                    const u32 base = k == 1 ? sc::TEX_PS : sc::SAMP_PS;
                    if (P.split && k == 1)
                        for (u32 u = 0; u < 16; u++) {
                            Ref<RDUniform> one = uni(ty, base + u);
                            one->add_id(r[u]);
                            us.push_back(one);
                        }
                    else {
                        Ref<RDUniform> all = uni(ty, base);
                        for (u32 u = 0; u < 16; u++) all->add_id(r[u]);
                        us.push_back(all);
                    }
                    for (u32 u = 0; u < 4; u++)
                        if (S.vmask >> u & 1) {
                            Ref<RDUniform> one = uni(ty, k == 1 ? sc::TEX_VS + 16 + u : sc::SAMP_VS + u);
                            one->add_id(r[16 + u]);
                            us.push_back(one);
                        }
                    c = S.rd->uniform_set_create(us, P.shader, k);
                    if (!c.is_valid()) return warn_once("uniform_set_create failed (textures)");
                }
                set[k] = c;
            }
    }
    RID ia;
    if (q.ib.is_valid() && ni) {
        const u64 ik = (u64)q.i0 << 32 | ni;
        auto it = q.keep_i ? S.ia_keep.find(ik) : S.ia_keep.end();
        if (it != S.ia_keep.end())
            ia = it->second;
        else {
            ia = S.rd->index_array_create(q.ib, q.i0, ni);
            if (!ia.is_valid()) return warn_once("index_array_create failed");
            if (q.keep_i)
                S.ia_keep[ik] = ia;
            else
                S.arrays.push_back(ia);
        }
    }
    const u64 id = fb.get_id();
    std::string key((const char*)&id, 8);
    if (!S.open || key != S.list_key) {
        end_list();
        S.list = S.rd->draw_list_begin(fb);
        if (S.list < 0) return warn_once("draw_list_begin failed");
        S.open = true;
        S.list_key = key;
        S.n_lists++;
        S.now = {};
    }
    auto& N = S.now;
    if (N.pl != pl) {
        S.rd->draw_list_bind_render_pipeline(S.list, pl);
        N.pl = pl;
    }
    for (int k = 0; k < 3; k++)
        if (set[k].is_valid() && N.set[k] != set[k]) {
            S.rd->draw_list_bind_uniform_set(S.list, set[k], k);
            N.set[k] = set[k];
        }
    if (P.push) {
        if (S.push_a.size() != sizeof push) S.push_a.resize(sizeof push);
        memcpy(S.push_a.ptrw(), &push, sizeof push);
        S.rd->draw_list_set_push_constant(S.list, S.push_a, sizeof push);
    }
    if (P.inputs && (N.vb != q.vb || N.voff != q.voff || N.nv != nv || N.vfmt != P.vfmt)) {
        if (S.vb_a.is_empty()) {
            S.vb_a.resize(1);
            S.vo_a.resize(1);
        }
        if (N.vb != q.vb) S.vb_a[0] = q.vb;
        S.vo_a.ptrw()[0] = q.voff;
        S.rd->draw_list_bind_vertex_buffers_format(S.list, P.vfmt, nv, S.vb_a, S.vo_a);
        N.vb = q.vb;
        N.voff = q.voff;
        N.nv = nv;
        N.vfmt = P.vfmt;
    }
    if (ia.is_valid() && N.ia != ia) {
        S.rd->draw_list_bind_index_array(S.list, ia);
        N.ia = ia;
    }
    const u32 sr[4] = { x0 * K, y0 * K, (x1 - x0) * K, (y1 - y0) * K };
    if (!N.has_sc || memcmp(N.sc, sr, 16)) {
        S.rd->draw_list_enable_scissor(S.list, Rect2(sr[0], sr[1], sr[2], sr[3]));
        memcpy(N.sc, sr, 16);
        N.has_sc = true;
    }
    S.rd->draw_list_draw(S.list, ia.is_valid(), 1, P.inputs ? 0 : nv);
    S.n_draw++;
    if (S.pick_x >= 0) pick_draw(P);
    if (S.trace) {
        std::string t;
        char b[96];
        for (u32 u = 0; u < 16; u++)
            if (S.tmask >> u & 1) {
                const Obj* o = S.tex[u] < S.obj.size() ? &S.obj[S.tex[u]] : nullptr;
                if (o) {
                    snprintf(b, sizeof b, " t%u=%u:%s%ux%u/f%d", u, S.tex[u],
                             o->kind == COLOR   ? "C"
                             : o->kind == VIEW  ? "V"
                             : o->kind == DEPTH ? "Z"
                                                : "",
                             o->w, o->h, (int)o->fmt);
                    t += b;
                }
            }
        const rsx_be_render_state& r = P.rs;
        snprintf(b, sizeof b, " vp %.4g,%.4g %.4g,%.4g", push.vp[0], push.vp[1], push.vp[2], push.vp[3]);
        t += b;
        logf("T %u rt%u %ux%u z%u dt%d dw%d f%u bl%d cm%08x cull%d:%x:%x clamp%d st%d ab%.3g,%.3g sc%u,%u,%u,%u n%u "
             "p%u%s",
             S.n_draw, S.rt[0], w, h, S.depth, (int)r.depth_test, (int)r.depth_write, r.depth_func & 7,
             (int)r.blend_enable, r.color_mask, (int)r.cull_enable, r.cull_face, r.front_face, (int)r.depth_clamp,
             (int)r.stencil_enable, S.bias[0], S.bias[1], x0, y0, x1, y1, ni ? ni : nv, S.pipeline, t.c_str());
        static const u32 at = getenv("RSX_RD_PROBE") ? (u32)atoi(getenv("RSX_RD_PROBE")) : 0;
        if (at && S.n_draw == at) {
            std::vector<u32> ts;
            for (u32 u = 0; u < 16; u++)
                if (S.tmask >> u & 1) ts.push_back(S.tex[u]);
            const u32 z = S.depth;
            for (u32 x : ts)
                if (x < S.obj.size() && S.obj[x].fmt == RSX_BE_FMT_R32F)
                    probe_depth("texture", x, S.obj[x].w, S.obj[x].h);
            if (Obj* o = get(z, DEPTH)) probe_depth("target", z, o->ver[o->cur].w, o->ver[o->cur].h);
        }
    }
}

/* one draw with buffers of its own: the self test and the depth conversions */
static void be_draw(void*, rsx_topology topo, const void* verts, u32 nv, u32 stride, const u32* idx, u32 ni)
{
    DrawSrc q;
    if (!nv) return;
    std::vector<u8> c = S.vs;
    c.resize((c.size() + 15) & ~(size_t)15);
    q.ps0 = (u32)(c.size() / 16);
    c.insert(c.end(), S.ps.begin(), S.ps.end());
    c.resize(((c.size() + 15) & ~(size_t)15) + 16);
    q.cb = S.rd->storage_buffer_create((u32)c.size(), bytes(c.data(), c.size()));
    S.garbage.push_back(q.cb);
    if (verts) {
        q.vb = S.rd->vertex_buffer_create(nv * stride, bytes(verts, (size_t)nv * stride));
        S.garbage.push_back(q.vb);
    }
    if (idx && ni) {
        q.ib = S.rd->index_buffer_create(ni, RD::INDEX_BUFFER_FORMAT_UINT32, bytes(idx, (size_t)ni * 4));
        S.garbage.push_back(q.ib);
    }
    draw_from(topo, nv, stride, ni, q);
}

static void be_readback(void*, u32 surface, u32 x, u32 y, u32 w, u32 h, void* out, u32 pitch)
{
    Obj* o = get(surface, COLOR);
    if (!o || x >= o->w / o->k) return;
    const u32 k = o->k;
    end_list();
    PackedByteArray a = S.rd->texture_get_data(o->rid, 0);
    const u32 bpp = fmt_info(o->fmt).bpp;
    if ((u64)a.size() < (u64)o->w * o->h * bpp) {
        S.n_fail++;
        logf("texture_get_data: %lld bytes", (long long)a.size());
        return;
    }
    if (w > o->w / k - x) w = o->w / k - x;
    for (u32 r = 0; r < h && y + r < o->h / k; r++) {
        const u8* p = a.ptr() + ((size_t)((y + r) * k + k / 2) * o->w + (size_t)x * k + k / 2) * bpp;
        u8* t = (u8*)out + (size_t)r * pitch;
        if (k == 1)
            memcpy(t, p, (size_t)w * bpp);
        else
            for (u32 c = 0; c < w; c++) memcpy(t + (size_t)c * bpp, p + (size_t)c * k * bpp, bpp);
    }
}
