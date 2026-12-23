/* rd_backend.cpp -- the toolkit's rsx_draw_backend on Godot's RenderingDevice, and the RsxRD class that drives it.
 * Model: the toolkit's own Vulkan backend (rsx_vulkan_backend.c). Immediate use: a draw list stays open while the targets stay
 * the same; per-draw buffers and uniform sets are freed after the next submit + sync.
 * RenderingDevice differences: stencil reference, depth bias and depth bounds are pipeline state; swizzles are texture views;
 * all attachments of a framebuffer have one size (a bigger depth target gets a copy at the colour target's size). */
#include <gdextension_interface.h>
#include <godot_cpp/classes/image.hpp>
#include <godot_cpp/classes/rd_pipeline_color_blend_state.hpp>
#include <godot_cpp/classes/rd_pipeline_color_blend_state_attachment.hpp>
#include <godot_cpp/classes/rd_pipeline_depth_stencil_state.hpp>
#include <godot_cpp/classes/rd_pipeline_multisample_state.hpp>
#include <godot_cpp/classes/rd_pipeline_rasterization_state.hpp>
#include <godot_cpp/classes/rd_pipeline_specialization_constant.hpp>
#include <godot_cpp/classes/rd_sampler_state.hpp>
#include <godot_cpp/classes/rd_shader_spirv.hpp>
#include <godot_cpp/classes/rd_texture_format.hpp>
#include <godot_cpp/classes/rd_texture_view.hpp>
#include <godot_cpp/classes/rd_uniform.hpp>
#include <godot_cpp/classes/rd_vertex_attribute.hpp>
#include <godot_cpp/classes/ref_counted.hpp>
#include <godot_cpp/classes/rendering_device.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/godot.hpp>
#include <godot_cpp/variant/dictionary.hpp>

#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <cctype>
#include <deque>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include "rsx_draw_engine.h"
#include "rsx_texture_layout.h"
extern "C" void cellGcm_replay_display_buffers_to_engine(void);
#ifndef RSX_RD_LIVE
#include "frame_replay.h"
#endif

using namespace godot;
typedef RenderingDevice RD;
#include "hlsl_spirv.h"
#include "rd_work.h"
#include "rd_objects.h"
#include "rd_draw.h"
#include "rd_depth.h"

static int  be_init(void*, u32, u32) { return S.rd ? 0 : -1; }
static void be_shutdown(void*) { flush(); }
static void be_submit(void*, u32) { flush(); }
static rsx_draw_backend s_be;
static void fill_backend()
{
    rsx_draw_backend& b = s_be; memset(&b, 0, sizeof b);
    b.init = be_init; b.shutdown = be_shutdown; b.submit_and_wait = be_submit;
    b.texture_create = be_texture_create; b.texture_upload = be_texture_upload; b.texture_release = be_release;
    b.color_target_create = be_color_create; b.color_target_release = be_release; b.color_target_write = be_color_write;
    b.surface_view = be_surface_view; b.color_snapshot = be_color_snapshot;
    b.depth_target_create = be_depth_create; b.depth_target_release = be_depth_release; b.depth_snapshot = be_depth_snapshot;
    b.depth_as_color = be_depth_as_color; b.depth_readback = be_depth_readback;
    b.pipeline_create = be_pipeline_create; b.pipeline_release = be_pipeline_release;
    b.bind_targets = be_bind_targets; b.bind_pipeline = be_bind_pipeline; b.bind_vs_constants = be_vs_const; b.bind_ps_constants = be_ps_const;
    b.bind_textures = be_bind_textures; b.bind_vertex_textures = be_bind_vtextures;
    b.set_viewport = be_viewport; b.set_scissor = be_scissor; b.set_stencil_ref = be_sref; b.set_depth_bounds = be_bounds; b.set_depth_bias = be_bias;
    b.draw = be_draw; b.clear_color = be_clear_color; b.clear_depth_stencil = be_clear_depth;
    b.clear_color_rect = be_clear_color_rect; b.clear_depth_stencil_rect = be_clear_depth_rect;
    b.present = be_present; b.readback = be_readback;
}
static void state_open()     /* after S.rd is set */
{
    S.d3d12 = RenderingServer::get_singleton()->get_current_rendering_driver_name() == String("d3d12");
    /* Godot 4.7.2's D3D12 driver refuses CAN_COPY_TO on depth textures ("CreateResource failed", 0x80070057) */
    S.zcopy = !S.d3d12; if (!S.zcopy) logf("depth targets are copied by drawing (Godot's D3D12 driver has no depth copies)");
    TypedArray<PackedByteArray> one, six; const u8 m[4] = { 255, 0, 255, 255 };
    one.push_back(bytes(m, 4)); for (int i = 0; i < 6; i++) six.push_back(bytes(m, 4));
    S.dummy = make_tex(RD::DATA_FORMAT_R8G8B8A8_UNORM, 1, 1, 1, false, RD::TEXTURE_USAGE_SAMPLING_BIT, plain_view(), one);
    S.dummy_cube = make_tex(RD::DATA_FORMAT_R8G8B8A8_UNORM, 1, 1, 1, true, RD::TEXTURE_USAGE_SAMPLING_BIT, plain_view(), six);
    Ref<RDSamplerState> s; s.instantiate(); S.dummy_samp = S.rd->sampler_create(s);
}
#include "rd_live.h"
#ifndef RSX_RD_LIVE
#include "rd_selftest.h"

namespace godot {
class RsxRD : public RefCounted {
    GDCLASS(RsxRD, RefCounted)
protected:
    static void _bind_methods()
    {
        ClassDB::bind_method(D_METHOD("init", "shaderc_dll"), &RsxRD::init);
        ClassDB::bind_method(D_METHOD("self_test"), &RsxRD::self_test);
        ClassDB::bind_method(D_METHOD("load_frame", "dir", "width", "height"), &RsxRD::load_frame);
        ClassDB::bind_method(D_METHOD("run_frame", "max_draws"), &RsxRD::run_frame);
        ClassDB::bind_method(D_METHOD("image", "surface"), &RsxRD::image);
        ClassDB::bind_method(D_METHOD("surfaces"), &RsxRD::surfaces);
        ClassDB::bind_method(D_METHOD("presented"), &RsxRD::presented);
        ClassDB::bind_method(D_METHOD("stats"), &RsxRD::stats);
        ClassDB::bind_method(D_METHOD("shown"), &RsxRD::shown);
    }
public:
    bool init(const String& dll)
    {
        if (!s_state) s_state = new State;
        if (S.rd) return true;
        if (!sc::load(dll.utf8().get_data())) return false;
        S.rd = RenderingServer::get_singleton()->create_local_rendering_device();
        if (!S.rd) { logf("no local RenderingDevice (needs the Vulkan renderer)"); return false; }
        logf("device: %s", S.rd->get_device_name().utf8().get_data());
        state_open();
        fill_backend();
        return S.dummy.is_valid() && S.dummy_cube.is_valid();
    }
    Dictionary self_test() { return run_self_test(); }
    int64_t presented() const { return S.presented; }
    PackedInt32Array surfaces() const { PackedInt32Array a; for (u32 i = 1; i < S.obj.size(); i++) if (S.obj[i].kind == COLOR) a.push_back((int)i); return a; }
    Ref<Image> image(int64_t h)
    {
        Obj* o = ::get((u32)h, COLOR); if (!o) return Ref<Image>();
        Image::Format f;
        switch (o->fmt) {
        case RSX_BE_FMT_R8G8B8A8: f = Image::FORMAT_RGBA8; break;      case RSX_BE_FMT_R16G16B16A16F: f = Image::FORMAT_RGBAH; break;
        case RSX_BE_FMT_R32G32B32A32F: f = Image::FORMAT_RGBAF; break; case RSX_BE_FMT_R32F: f = Image::FORMAT_RF; break;
        case RSX_BE_FMT_R16G16F: f = Image::FORMAT_RGH; break;         case RSX_BE_FMT_R8G8: f = Image::FORMAT_RG8; break;
        default: return Ref<Image>();
        }
        end_list(); return Image::create_from_data(o->w, o->h, false, f, S.rd->texture_get_data(o->rid, 0));
    }
    /* the picture Godot would show */
    Ref<Image> shown() { end_list(); return Image::create_from_data(L.shown_w, L.shown_h, false, Image::FORMAT_RGBA8, S.rd->texture_get_data(L.shown, 0)); }
    Dictionary stats() const
    {
        Dictionary d; d["draws"] = S.n_draw; d["skipped"] = S.n_skip; d["draw_lists"] = S.n_lists; d["pipelines"] = S.n_pipes; d["variants"] = S.n_variants;
        d["textures"] = S.n_tex; d["targets"] = S.n_targets; d["snapshots"] = S.n_snap; d["failures"] = S.n_fail; d["texture_sets"] = (int64_t)S.tex_sets.size(); d["sampler_sets"] = (int64_t)S.samp_sets.size(); d["samplers"] = (int64_t)S.samp.size(); return d;
    }
    bool load_frame(const String& dir, int w, int h)
    {
        char err[256] = "";
        if (fr_load(dir.utf8().get_data(), err, sizeof err)) { logf("load_frame: %s", err); return false; }
        fill_live(); post_hooks(); L.same_thread = true;           /* the same recording path as the live game */
        rsx_draw_engine_set_backend(&s_be);
        if (rsx_draw_engine_init((u32)w, (u32)h)) { logf("rsx_draw_engine_init failed"); return false; }
        cellGcm_replay_display_buffers_to_engine();
        return true;
    }
    Dictionary run_frame(int max_draws)
    {
        fr_stats st; LARGE_INTEGER f, a, b; QueryPerformanceFrequency(&f); QueryPerformanceCounter(&a);
        fr_seed(); fr_run(&st, (u32)max_draws);
        if (st.buffer != 0xFF) { rsx_draw_engine_frame_end(st.buffer); rsx_draw_engine_present_buffer(st.buffer); }
        publish(false); while (drain()) {} QueryPerformanceCounter(&b);
        Dictionary d; d["words"] = st.words; d["methods"] = st.methods; d["begins"] = st.draws; d["clears"] = st.clears; d["inline_words"] = st.inline_words;
        d["blits"] = st.blits; d["blits_skipped"] = st.blits_skipped; d["buffer"] = st.buffer; d["other_headers"] = st.other;
        d["guest_draws"] = rsx_draw_engine_guest_draws(); d["ms"] = (double)(b.QuadPart - a.QuadPart) * 1000.0 / (double)f.QuadPart;
        return d;
    }
};
}

static void rsx_init(ModuleInitializationLevel l) { if (l == MODULE_INITIALIZATION_LEVEL_SCENE) ClassDB::register_class<RsxRD>(); }
static void rsx_term(ModuleInitializationLevel) {}
extern "C" GDExtensionBool GDE_EXPORT rsx_rd_init(GDExtensionInterfaceGetProcAddress g, GDExtensionClassLibraryPtr lib, GDExtensionInitialization* i)
{
    GDExtensionBinding::InitObject o(g, lib, i); o.register_initializer(rsx_init); o.register_terminator(rsx_term);
    o.set_minimum_library_initialization_level(MODULE_INITIALIZATION_LEVEL_SCENE); return o.init();
}
#endif
