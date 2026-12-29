/* frame_replay.c -- a saved frame of the game fed to the toolkit's draw engine (rsx_draw_engine.c).
 * The 2D engines (NV3062 / NV308A / NV309E / NV3089) follow the toolkit's cellGcmSys.c (gcm_2d_method, nv3089_blit),
 * without the tiled-memory paths. They matter: fragment program constants are patched through NV308A. */
#include "frame_replay.h"
#include "rsx_commands.h"
#include "rsx_draw_engine.h"
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

rsx_dispatch* rsx_draw_engine_state(void);

u8* vm_base;
u32 ppu_vm_size = 0;
#define LOCAL_EA 0xC0000000u
static u16 s_ea[65536];
static u32 s_disp[8][4];
static int s_disp_set[8];
static u32* s_words;
static u32 s_n;
static rsx_state s_state;

static LONG CALLBACK on_fault(EXCEPTION_POINTERS* x) /* an untouched guest page reads as zero */
{
    if (x->ExceptionRecord->ExceptionCode != EXCEPTION_ACCESS_VIOLATION || !vm_base) return EXCEPTION_CONTINUE_SEARCH;
    u8* a = (u8*)x->ExceptionRecord->ExceptionInformation[1];
    if (a < vm_base || a >= vm_base + 0x100010000ull) return EXCEPTION_CONTINUE_SEARCH;
    return VirtualAlloc((void*)((uintptr_t)a & ~(uintptr_t)0xFFFF), 0x10000, MEM_COMMIT, PAGE_READWRITE)
               ? EXCEPTION_CONTINUE_EXECUTION
               : EXCEPTION_CONTINUE_SEARCH;
}

/* reserves the 4 GB guest space; 0 = ok */
static int fr_guest_init(void)
{
    if (vm_base) return 0;
    vm_base = (u8*)VirtualAlloc(NULL, 0x100010000ull, MEM_RESERVE, PAGE_NOACCESS);
    if (!vm_base) return -1;
    AddVectoredExceptionHandler(1, on_fault);
    memset(s_ea, 0xFF, sizeof s_ea);
    return 0;
}

static void wr32(u32 a, u32 v)
{
    v = __builtin_bswap32(v);
    memcpy(vm_base + a, &v, 4);
}

u32 cellGcmResolveIO(u32 off)
{
    const u16 p = s_ea[off >> 20];
    return (p != 0 && p != 0xFFFF) ? ((u32)p << 20) | (off & 0xFFFFFu) : 0;
}

u32 cellGcmResolveLocated(int local, u32 off)
{
    if (local) return LOCAL_EA + off;
    const u32 ea = cellGcmResolveIO(off);
    return ea ? ea : LOCAL_EA + off;
}

void cellGcm_replay_display_buffers_to_engine(void)
{
    for (u32 i = 0; i < 8; i++)
        if (s_disp_set[i])
            rsx_draw_engine_set_display_buffer(i, 0, s_disp[i][0], s_disp[i][1], s_disp[i][2], s_disp[i][3]);
}

static void* slurp(const char* dir, const char* name, size_t* n)
{
    char p[1024];
    snprintf(p, sizeof p, "%s/%s", dir, name);
    FILE* f = fopen(p, "rb");
    if (!f) return NULL;
    _fseeki64(f, 0, SEEK_END);
    *n = (size_t)_ftelli64(f);
    _fseeki64(f, 0, SEEK_SET);
    void* b = malloc(*n ? *n : 1);
    if (b && fread(b, 1, *n, f) != *n) {
        free(b);
        b = NULL;
    }
    fclose(f);
    return b;
}

static int part(const char* dir, const char* name, void* to, size_t need, char* err, u32 errn)
{
    size_t n = 0;
    void* b = slurp(dir, name, &n);
    if (!b || n < need) {
        snprintf(err, errn, "%s: %s (%zu bytes, %zu needed)", name, b ? "too small" : "missing", n, need);
        free(b);
        return -1;
    }
    memcpy(to, b, need);
    free(b);
    return 0;
}

int fr_load(const char* dir, char* err, u32 errn)
{
    if (fr_guest_init()) {
        snprintf(err, errn, "guest space");
        return -1;
    }
    size_t n = 0, ni = 0;
    if (part(dir, "state0.bin", &s_state, sizeof s_state, err, errn) ||
        part(dir, "ea_table.bin", s_ea, sizeof s_ea, err, errn) ||
        part(dir, "disp.bin", s_disp, sizeof s_disp, err, errn) ||
        part(dir, "disp_set.bin", s_disp_set, sizeof s_disp_set, err, errn))
        return -1;
    free(s_words);
    s_words = (u32*)slurp(dir, "words.bin", &n);
    s_n = (u32)(n / 4);
    if (!s_words || !s_n) {
        snprintf(err, errn, "words.bin missing");
        return -1;
    }
    u32* idx = (u32*)slurp(dir, "mem.idx", &ni);
    char p[1024];
    snprintf(p, sizeof p, "%s/mem.bin", dir);
    FILE* f = fopen(p, "rb");
    if (!idx || !f) {
        snprintf(err, errn, "mem.bin / mem.idx missing");
        free(idx);
        if (f) fclose(f);
        return -1;
    }
    int rc = 0;
    for (size_t i = 0; i < ni / 4 && !rc; i++) {
        if (!VirtualAlloc(vm_base + idx[i], 0x10000, MEM_COMMIT, PAGE_READWRITE) ||
            fread(vm_base + idx[i], 1, 0x10000, f) != 0x10000) {
            snprintf(err, errn, "memory block %zu", i);
            rc = -1;
        }
    }
    fclose(f);
    free(idx);
    return rc;
}

static void m(u32 method, u32 v) { rsx_draw_engine_state()->regs[method >> 2] = v; }

static u32 fb(float f)
{
    u32 v;
    memcpy(&v, &f, 4);
    return v;
}

void fr_seed(void)
{
    const rsx_state* s = &s_state;
    m(0x194, s->dma_color[0]);
    m(0x18C, s->dma_color[1]);
    m(0x1B4, s->dma_color[2]);
    m(0x1B8, s->dma_color[3]);
    m(0x198, 0xFEED0000u); /* zeta: not kept by rsx_state; local memory is the only place J-Stars is known to use */
    m(0x200, s->surface_clip_x | s->surface_clip_w << 16);
    m(0x204, s->surface_clip_y | s->surface_clip_h << 16);
    m(0x208, s->surface_format);
    m(0x20C, s->surface_color_pitch[0]);
    m(0x21C, s->surface_color_pitch[1]);
    m(0x280, s->surface_color_pitch[2]);
    m(0x284, s->surface_color_pitch[3]);
    m(0x210, s->surface_color_offset[0]);
    m(0x218, s->surface_color_offset[1]);
    m(0x288, s->surface_color_offset[2]);
    m(0x28C, s->surface_color_offset[3]);
    m(0x214, s->surface_zeta_offset);
    m(0x22C, s->surface_zeta_pitch);
    m(0x220, s->color_target);
    m(0x304, (u32)s->alpha_test_enable);
    m(0x308, s->alpha_func);
    m(0x30C, s->alpha_ref);
    m(0x310, (u32)s->blend_enable);
    m(0x314, s->blend_sfactor);
    m(0x318, s->blend_dfactor);
    m(0x31C, s->blend_color);
    m(0x320, s->blend_equation);
    m(0x324, s->color_mask);
    m(0x328, (u32)s->stencil_test_enable);
    m(0x32C, s->stencil_write_mask);
    m(0x330, s->stencil_func);
    m(0x334, s->stencil_ref);
    m(0x338, s->stencil_mask);
    m(0x33C, s->stencil_op_fail);
    m(0x340, s->stencil_op_zfail);
    m(0x344, s->stencil_op_zpass);
    m(0x348, (u32)s->two_sided_stencil);
    m(0x34C, s->back_stencil_write_mask);
    m(0x350, s->back_stencil_func);
    m(0x354, s->back_stencil_ref);
    m(0x358, s->back_stencil_mask);
    m(0x35C, s->back_stencil_op_fail);
    m(0x360, s->back_stencil_op_zfail);
    m(0x364, s->back_stencil_op_zpass);
    m(0x8C0, s->scissor_x | s->scissor_w << 16);
    m(0x8C4, s->scissor_y | s->scissor_h << 16);
    m(0xA00, s->viewport_x | s->viewport_w << 16);
    m(0xA04, s->viewport_y | s->viewport_h << 16);
    for (u32 i = 0; i < 4; i++) {
        m(0xA20 + i * 4, fb(s->viewport_offset[i]));
        m(0xA30 + i * 4, fb(s->viewport_scale[i]));
    }
    m(0xA68, (u32)s->poly_offset_fill);
    m(0xA78, fb(s->poly_offset_scale));
    m(0xA7C, fb(s->poly_offset_bias));
    m(0xA6C, s->depth_func);
    m(0xA70, (u32)s->depth_mask);
    m(0xA74, (u32)s->depth_test_enable);
    m(0x183C, (u32)s->cull_face_enable);
    m(0x1830, s->cull_face);
    m(0x1834, s->front_face);
    m(0x1D8C, s->zstencil_clear_value);
    m(0x1D90, s->color_clear_value);
    m(0x8E4, s->shader_program);
    m(0x1D60, s->shader_control);
    m(0x1FF0, s->vertex_attrib_input_mask);
    m(0x1FF4, s->vertex_attrib_output_mask);
    m(0x1FF8, s->transform_branch_bits);
    m(0x1E9C, s->transform_program_load);
    m(0x1EA0, s->transform_program_start);
    m(0x1EFC, s->transform_constant_load);
    m(0x1FC0, s->frequency_divider_op);
    m(0x1FEC, s->shader_packer);
    m(0x181C, s->index_array_offset);
    m(0x1820, s->index_array_dma);
    m(0x1DAC, s->restart_index_enable);
    m(0x1DB0, s->restart_index);
    for (u32 u = 0; u < 16; u++) {
        const rsx_texture_state* t = &s->textures[u];
        const u32 b = 0x1A00 + u * 0x20;
        m(b, t->offset);
        m(b + 4, t->format);
        m(b + 8, t->address);
        m(b + 12, t->control0);
        m(b + 16, t->control1);
        m(b + 20, t->filter);
        m(b + 24, t->image_rect);
        m(b + 28, t->border_color);
        m(0x1840 + u * 4, t->control3);
        m(0x1680 + u * 4, s->vertex_attribs[u].offset);
        m(0x1740 + u * 4, s->vertex_attribs[u].format);
        for (u32 k = 0; k < 4; k++) m(0x1C00 + u * 16 + k * 4, fb(s->vertex_data4f[u][k]));
    }
    for (u32 u = 0; u < 4; u++) {
        const rsx_texture_state* t = &s->vertex_textures[u];
        const u32 b = 0x900 + u * 0x20;
        m(b, t->offset);
        m(b + 4, t->format);
        m(b + 8, t->address);
        m(b + 12, t->control0);
        m(b + 16, t->control3);
        m(b + 20, t->filter);
        m(b + 24, t->image_rect);
        m(b + 28, t->border_color);
    }
    rsx_dispatch_seed_transform_program(rsx_draw_engine_state(), (const u32*)s->vp_ucode, RSX_DSP_VP_WORDS);
    rsx_dispatch_seed_transform_constants(rsx_draw_engine_state(), (const u32*)s->vertex_constants,
                                          RSX_MAX_VERTEX_CONSTANTS * 4);
}

/* ---- 2D engines ---- */
static struct {
    u32 dst_dma, color_fmt, pitch, dst_offset, point;
} g2;

static struct {
    u32 src_dma, fmt, clip_pt, clip_sz, out_pt, out_sz, ds, dt, in_fmt, in_off, in_uv;
} b9;

static struct {
    u32 fmt, offset;
    int active;
    u32 subch;
} sw;

static u32 morton(u32 x, u32 y, u32 lw, u32 lh)
{
    const u32 n = lw < lh ? lw : lh;
    u32 o = 0;
    for (u32 i = 0; i < n; i++) o |= ((x >> i & 1u) << (2 * i)) | ((y >> i & 1u) << (2 * i + 1));
    return o | (lw > lh ? (x >> n) << (2 * n) : lh > lw ? (y >> n) << (2 * n) : 0);
}

static void blit(fr_stats* st)
{
    const u32 ow = b9.out_sz & 0xFFFF, oh = b9.out_sz >> 16, ox = b9.out_pt & 0xFFFF, oy = b9.out_pt >> 16;
    const u32 ip = b9.in_fmt & 0xFFFF, dp = g2.pitch >> 16, f = b9.fmt & 0xFF;
    if (!ow || !oh || !ip) return;
    const int sl = b9.src_dma != 0xFEED0001u, dl = g2.dst_dma != 0xFEED0001u;
    const u64 u0 = (u64)(b9.in_uv & 0xFFFF) << 16, v0 = (u64)(b9.in_uv >> 16) << 16;
    const u32 src = cellGcmResolveLocated(sl, b9.in_off);
    const u32 sx0 = (u32)(u0 >> 20), sy0 = (u32)(v0 >> 20), sx1 = (u32)((u0 + (u64)(ow - 1) * b9.ds) >> 20),
              sy1 = (u32)((v0 + (u64)(oh - 1) * b9.dt) >> 20);
    const u32 sbpp = f == 7   ? 2u
                     : f == 8 ? 1u
                              : 4u,
              dbpp = g2.color_fmt == 4   ? 2u
                     : g2.color_fmt == 1 ? 1u
                                         : 4u,
              bpp = sbpp == dbpp ? sbpp : 4u;
    st->blits++;
    if (bpp == 4 && sx1 >= sx0 && sy1 >= sy0)
        rsx_draw_engine_guest_read(sl ? RSX_LOCATION_LOCAL : RSX_LOCATION_MAIN, b9.in_off + sy0 * ip + sx0 * 4, ip,
                                   sx1 - sx0 + 1, sy1 - sy0 + 1);
    const u32 lw = sw.fmt >> 16 & 0xFF, lh = sw.fmt >> 24 & 0xFF;
    if (f == 3 && sw.active && sw.offset && lw < 14 && lh < 14 && (1u << lw) == ow && (1u << lh) == oh) {
        const u32 dst = cellGcmResolveLocated(1, sw.offset);
        for (u32 y = 0; y < oh; y++)
            for (u32 x = 0; x < ow; x++)
                memcpy(vm_base + dst + morton(x, y, lw, lh) * 4,
                       vm_base + src + (u32)((v0 + (u64)y * b9.dt) >> 20) * ip + (u32)((u0 + (u64)x * b9.ds) >> 20) * 4,
                       4);
        return;
    }
    if ((f != 3 && f != 7 && f != 8 && f != 0xD) || !dp) {
        st->blits_skipped++;
        return;
    }
    const u32 dst = cellGcmResolveLocated(dl, g2.dst_offset);
    const u32 cx0 = b9.clip_pt & 0xFFFF, cy0 = b9.clip_pt >> 16;
    const u32 cx1 = (b9.clip_sz & 0xFFFF) ? cx0 + (b9.clip_sz & 0xFFFF) : ~0u,
              cy1 = (b9.clip_sz >> 16) ? cy0 + (b9.clip_sz >> 16) : ~0u;
    for (u32 y = 0; y < oh; y++) {
        const u32 dy = oy + y;
        if (dy < cy0 || dy >= cy1) continue;
        const u8* s = vm_base + src + (u64)(u32)((v0 + (u64)y * b9.dt) >> 20) * ip;
        u8* d = vm_base + dst + (u64)dy * dp;
        for (u32 x = 0; x < ow; x++) {
            const u32 dx = ox + x;
            if (dx < cx0 || dx >= cx1) continue;
            memmove(d + dx * bpp, s + (u32)((u0 + (u64)x * b9.ds) >> 20) * bpp, bpp);
        }
    }
    if (bpp == 4) {
        const u32 x0 = ox > cx0 ? ox : cx0, y0 = oy > cy0 ? oy : cy0, x1 = ox + ow < cx1 ? ox + ow : cx1,
                  y1 = oy + oh < cy1 ? oy + oh : cy1;
        if (x1 > x0 && y1 > y0)
            rsx_draw_engine_guest_wrote(dl ? RSX_LOCATION_LOCAL : RSX_LOCATION_MAIN, g2.dst_offset + y0 * dp + x0 * 4,
                                        dp, x1 - x0, y1 - y0);
    }
}

static void method_2d(u32 sc, u32 me, u32 v, fr_stats* st)
{
    if (sc == 2 || sc == 3) {
        if (me == 0x184 || me == 0x188)
            g2.dst_dma = v;
        else if (me == 0x300)
            g2.color_fmt = v;
        else if (me == 0x304)
            g2.pitch = v;
        else if (me == 0x30C)
            g2.dst_offset = v;
    } else if (sc == 4 || sc == 5) {
        if (me == 0x300) {
            sw.fmt = v;
            sw.active = 1;
            sw.subch = sc;
        } else if (me == 0x304 && sw.active && sw.subch == sc)
            sw.offset = v;
        else if (me == 0x304)
            g2.point = v;
        else if (me >= 0x400) {
            wr32(cellGcmResolveLocated(g2.dst_dma != 0xFEED0001u, g2.dst_offset) + (g2.point >> 16) * (g2.pitch >> 16) +
                     ((g2.point & 0xFFFF) + ((me - 0x400) >> 2)) * 4,
                 v);
            st->inline_words++;
        }
    } else if (sc >= 6) {
        switch (me) {
        case 0x184: b9.src_dma = v; break;
        case 0x300: b9.fmt = v; break;
        case 0x308: b9.clip_pt = v; break;
        case 0x30C: b9.clip_sz = v; break;
        case 0x310: b9.out_pt = v; break;
        case 0x314: b9.out_sz = v; break;
        case 0x318: b9.ds = v; break;
        case 0x31C: b9.dt = v; break;
        case 0x404: b9.in_fmt = v; break;
        case 0x408: b9.in_off = v; break;
        case 0x40C:
            b9.in_uv = v;
            blit(st);
            break;
        }
    }
}

void fr_run(fr_stats* st, u32 max_draws)
{
    memset(st, 0, sizeof *st);
    st->words = s_n;
    st->buffer = 0xFFu;
    for (u32 i = 0; i < s_n;) {
        const u32 w = s_words[i++];
        if ((w & 0xFFFF0000u) == 0xFEAD0000u) {
            st->buffer = w & 7u;
            break;
        }
        const u32 type = w >> 29;
        if (type != 0 && type != 2) {
            st->other++;
            continue;
        }
        const u32 count = w >> 18 & 0x7FF, me = w & 0x1FFC, sc = w >> 13 & 7;
        for (u32 k = 0; k < count && i < s_n; k++) {
            const u32 v = s_words[i++], mm = type == 0 ? me + k * 4 : me, full = sc << 13 | mm;
            st->methods++;
            if (full == 0xEB00 || full == 0xEB04) continue;
            if (full == 0xE920 || full == 0xE924 || full == 0xE944) {
                st->buffer = v & 7u;
                continue;
            }
            if (sc <= 1) {
                if (mm < 0x100) continue; /* NV406E semaphores and references: nobody waits here */
                if (mm == 0x1808 && v) {
                    if (max_draws && st->draws >= max_draws) return;
                    st->draws++;
                }
                if (mm == 0x1D94) st->clears++;
                rsx_draw_engine_method(mm, v);
            } else
                method_2d(sc, mm, v, st);
        }
    }
}
