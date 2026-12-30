/* Four Supports: the extra ones' intros before the match.
 *
 * The intros are one scene (class 0x00877E78, func_000EFB10): a list of six entries (0x24 bytes: +0 side, +4 battle unit, ...) in an
 * order the game works out, one demo after the other. func_000EF818 picks the next entry (scene +0x40, null = none left) when a demo
 * is over. After the game's last one the extra Supports' entries follow. They stand for units 4 and 5, like the game's own
 * Supports; while one of them plays, the questions "which entity is unit 4 / 5" (func_00059720) and "which character is it"
 * (func_000D5054) are answered with the extra Support, so the scene, the camera and the skip button work as for the others.
 *
 * US disc addresses. Offline only: without extra Supports in the match (jsp_sup4_entity) nothing is changed. */
#include "jsp_region.h"
#if JSP_US_CODE   // addresses and functions of the US disc; its callers reach it through weak symbols
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "ppu_recomp.h"
#include "jsp_pane_copy.h"
int jsp_sup4_entity(int side);              /* feat_four_supports.cpp: the extra Support's entity number, -1 = none */
uint32_t jsp_sup4_character(int side);      /* its character object */
bool jsp_sup4_plate_files(ppu_context* ctx, int side, uint32_t files[3]);   /* its layout file and the picture file's two halves */
void jsp_sup4_delete(ppu_context* ctx, uint32_t object);
extern "C" __attribute__((weak)) int jsp_session_on(void);
int jsp_sup4_character_number(int side);
uint32_t jsp_sup4_skill(int side);

namespace {
using namespace jsp_pane;
constexpr uint32_t kScene = 0x00877E78u, kSetup = 0x60u, kSetupRecord = 0x94u;
uint32_t g_entry[2] = { 0, 0 }, g_scene = 0;
int g_now = -1, g_done = 0;                 /* the side whose extra Support is on, how many are through */
uint32_t g_keep_skill = 0, g_keep = 0, g_record = 0;          /* the match set-up's word (character) of unit 4 / 5, changed while the extra one is on */
thread_local uint32_t t_scene = 0, t_unit = 0;

/* The name plate of the intros (class 0x0087A060, HUD parts 0x1A .. 0x1F = battle units 0 .. 5; the unit at +0x3C). Its first layout
 * (series sign and name) comes from the character's own files, made by func_00128FD0: screen +0x1C, layout +0x24, pictures +0x2C.
 * The extra Support gets these three from its own files; they are exchanged with the plate's while its intro is on. */
constexpr uint32_t kPlate = 0x0087A060u, kPlateAt[3] = { 0x1C, 0x24, 0x2C };
struct Plate { uint32_t made[3] = { 0, 0, 0 }; } g_plate[2];
uint32_t g_plate_on = 0; int g_plate_side = -1;
void plate_exchange(uint32_t plate, int s)
{
    for (int k = 0; k < 3; k++) { const uint32_t w = vm_read32(plate + kPlateAt[k]); vm_write32(plate + kPlateAt[k], g_plate[s].made[k]); g_plate[s].made[k] = w; }
}
void plate_back()
{
    if (g_plate_on && vm_read32(g_plate_on) == kPlate) plate_exchange(g_plate_on, g_plate_side);
    else if (g_plate_on) g_plate[g_plate_side] = Plate{};          /* the display is gone, and with it what was in it */
    g_plate_on = 0; g_plate_side = -1;
}
void plate_swap(ppu_context* ctx, uint32_t scene, int s)
{
    const uint32_t hud = vm_read32(scene + 0x58), parts = ok(hud) ? vm_read32(hud + 0x18) : 0u, plate = ok(parts) ? vm_read32(parts + 0x30 + 4 * (0x1A + 4 + (uint32_t)s)) : 0u;
    if (!ok(plate) || vm_read32(plate) != kPlate || vm_read32(plate + 0x3C) != (uint32_t)(4 + s) || !ok(vm_read32(plate + 0x1C))) return;
    Plate& p = g_plate[s];
    if (!p.made[0]) {
        uint32_t f[3]; if (!jsp_sup4_plate_files(ctx, s, f)) return;
        const uint32_t layout = gcall(ctx, func_00717C2C, 0x2C), pictures = gcall(ctx, func_00717C2C, 0x34), screen = gcall(ctx, func_00717C2C, 0x34);
        if (!ok(layout) || !ok(pictures) || !ok(screen)) return;
        gcall(ctx, func_00333C08, layout, f[0] + vm_read32(f[0] + 0x40), vm_read32(kToc - 0x44DCu));
        gcall(ctx, func_0051B718, pictures);
        const uint32_t mem = gcall(ctx, func_0051B4F8, 0);
        gcall(ctx, func_0051CF8C, pictures, f[1] + vm_read32(f[1] + 0x40), 0, f[2] + vm_read32(f[2] + 0x40), mem);
        gcall(ctx, func_0032CCE0, gcall(ctx, func_0032CD50, 0));
        gcall(ctx, func_0032B7C8, screen, layout, pictures);
        gcall(ctx, func_0032CCE0, gcall(ctx, func_003251A8, 0));
        gcall(ctx, func_0032B9B8, screen);                         /* the plate's virtual +0x0C (func_00128F60) does this for its own screens */
        p.made[0] = screen; p.made[1] = layout; p.made[2] = pictures;
    }
    plate_exchange(plate, s); g_plate_on = plate; g_plate_side = s;
}
void plates_free(ppu_context* ctx)
{
    plate_back();
    for (Plate& p : g_plate) { for (int k = 0; k < 3; k++) if (ok(p.made[k])) jsp_sup4_delete(ctx, p.made[k]); p = Plate{}; }
}
void put_back() { plate_back(); if (g_record) { vm_write32(g_record, g_keep); vm_write32(g_record + 4, g_keep_skill); g_record = 0; } g_now = -1; }
}

/* the extra Support that is on, -1 = none (feat_ffa_look.cpp: the colour of the name plate) */
int jsp_sup4_intro_side() { return g_now; }

/* func_000EF818(scene): the demo is over, the next one */
extern "C" void jsp_sup4_next_enter(ppu_context* ctx) { t_scene = (uint32_t)ctx->gpr[3]; }
extern "C" void jsp_sup4_next_leave(ppu_context* ctx)
{
    while (g_trampoline_fn) { auto f = g_trampoline_fn; g_trampoline_fn = nullptr; f(ctx); }
    const uint32_t sc = t_scene; t_scene = 0;
    if (jsp_session_on && jsp_session_on()) return;
    if (!ok(sc) || vm_read32(sc) != kScene) return;
    static const bool lg = std::getenv("FOUR_SUP_CSLOG") != nullptr;
    if (sc != g_scene) { g_scene = sc; g_done = 0; put_back(); 
        if (lg) for (uint32_t i = 0; i < 6; i++) { const uint32_t e = vm_read32(sc + 0x6C) + i * 0x24u; std::printf("[sup4int] order %d, entry %u: side %u unit %u, %08X %08X %08X %08X\n", (int)vm_read32(vm_read32(sc + 0x6C) + 0xD8 + 4 * i), i, vm_read32(e), vm_read32(e + 4), vm_read32(e + 8), vm_read32(e + 0xC), vm_read32(e + 0x10), vm_read32(e + 0x18)); } }
    put_back();
    if (lg) { const uint32_t e = vm_read32(sc + 0x40); std::printf("[sup4int] next: index %u unit %d, state %u, skip %u\n", vm_read32(sc + 0x44), ok(e) ? (int)vm_read32(e + 4) : -1, vm_read32(sc + 0x3C), vm_read32(sc + 0x48)); std::fflush(stdout); }
    if (vm_read32(sc + 0x40) != 0) return;
    while (g_done < 2 && jsp_sup4_entity(g_done) < 0) g_done++;
    if (g_done >= 2) return;
    const int s = g_done++;
    if (!g_entry[s]) g_entry[s] = gcall(ctx, func_00717C2C, 0x24);
    if (!ok(g_entry[s])) return;
    const uint32_t list = vm_read32(sc + 0x6C); uint32_t like = 0;
    for (uint32_t i = 0; ok(list) && i < 6; i++) if (vm_read32(list + i * 0x24u + 4) == (uint32_t)(4 + s)) like = list + i * 0x24u;
    if (!like) { g_entry[s] = 0; return; }
    std::memcpy(vm_base + g_entry[s], vm_base + like, 0x24);
    vm_write32(sc + 0x40, g_entry[s]);
    plate_swap(ctx, sc, s);
    g_now = s;
    const uint32_t setup = gcall(ctx, func_00030A14, 0);
    if (ok(setup)) { g_record = setup + kSetup + kSetupRecord * (uint32_t)(4 + s); g_keep = vm_read32(g_record); g_keep_skill = vm_read32(g_record + 4); vm_write32(g_record + 4, jsp_sup4_skill(s)); vm_write32(g_record, ((uint32_t)jsp_sup4_character_number(s) << 16) | (g_keep & 0xFFFFu)); }
    std::printf("[sup4int] the extra Support of side %d comes on (entity %d)\n", s, jsp_sup4_entity(s)); std::fflush(stdout);
}
/* func_00059720(units, unit, 0): the entity number of a battle unit */
extern "C" void jsp_sup4_ask_enter(ppu_context* ctx) { t_unit = (uint32_t)ctx->gpr[4]; }
extern "C" void jsp_sup4_ask_leave(ppu_context* ctx) { if (g_now >= 0 && t_unit == (uint32_t)(4 + g_now) && jsp_sup4_entity(g_now) >= 0) ctx->gpr[3] = (uint64_t)(int64_t)jsp_sup4_entity(g_now); }
/* func_000D5054(character manager, unit): the character of a battle unit */
namespace { thread_local uint32_t t_unit2 = 0; }
extern "C" void jsp_sup4_who_enter(ppu_context* ctx) { t_unit2 = (uint32_t)ctx->gpr[4]; }
extern "C" void jsp_sup4_who_leave(ppu_context* ctx) { if (g_now >= 0 && t_unit2 == (uint32_t)(4 + g_now) && jsp_sup4_character(g_now)) ctx->gpr[3] = jsp_sup4_character(g_now); }
/* the match is taken down */
void jsp_sup4_intro_end(ppu_context* ctx) { plates_free(ctx); g_record = 0; g_now = -1; g_scene = 0; g_done = 0; }
#endif   // JSP_US_CODE
