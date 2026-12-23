/* live_link.h: the fight's stage, camera, fighters and motions, once per game frame, into a shared block that another program
 * (the Godot scene) reads. READ ONLY for the game: it writes nothing into game memory, waits for nothing, locks nothing.
 *
 * Use, in one source file of the runtime that already has vm_read32 (runtime/ppu/ppu_memory.h):
 *     #define LL_MAPPED(ea, n) mapped(ea, n)      // optional: is this piece of game memory there? (feat_fps_probe.cpp has one)
 *     #include "live_link.h"
 *     live_link_tick(jsp_session_on());           // at the entry of func_006507DC (fps_flipsync_enter), on the game's main thread
 * Off unless the environment has JSP_LIVE_LINK=<name>; the block is then Local\<name> (no file on disk).
 *
 * Reader in the same process: live_link_copy(&my_block) = 1 and a whole copy, 0 = nothing there yet (keep the last picture).
 * Reader in another program: open the block, read seq_end, copy, read seq_begin: equal = a whole copy, else look again.
 * frame goes up by one per call, also outside a fight (fight = 0 then).
 *
 * Version 2 (2026-12-22): live_link_copy_all(&my_full) also hands over the finished bones of every fighter (the game's own mixing of
 * motions, moving cloth and faces are in them). ll_block and live_link_copy are as before. JSP_LIVE_BONES=0 leaves the bones out,
 * 1 (default) sends this frame's set as it is at the call, 2 sends the frame before, complete. Why 2 exists: the game writes a set in two steps,
 * first the motions, later the loose cloth. JSP_LIVE_BONES_CHECK=1 says every 600 calls how many of the sets sent changed after the call
 * ([livelink] bones: ...). 0 changed = 1 is right; else use 2.
 *
 * Where the values come from: fighters = *(0x00952154) + 0x70, one pointer each until 0;
 * camera = *(0x00953584) + 0x18; stage = *(0x00957988) + 0x10. Every object is checked by its class word before it is read. */
#ifndef LIVE_LINK_H
#define LIVE_LINK_H
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <windows.h>
#ifndef LL_READ32
#define LL_READ32(ea) vm_read32(ea)
#endif
#ifndef LL_MAPPED
#define LL_MAPPED(ea, n) ((void)(n), 1)
#endif
#define LL_MAGIC 0x314B4C4Au   /* "JLK1" */
#define LL_UNITS 8

typedef struct {               /* 96 bytes, everything little-endian */
    int32_t  unit;             /* 0 Player 1, 4 its Support, 1 the other fighter, 5 its Support (2 and 3 their partners: not seen yet) */
    int32_t  team;
    int32_t  chr;              /* character number */
    int32_t  motion;           /* number of the motion in the character's pack, -1 none */
    int32_t  motions;          /* motions in that pack (tells a Support's skill pack) */
    float    time, step, length;   /* in game units, 30 = one second of the .glb */
    uint32_t ended;
    uint32_t on;               /* 1 = on the field and drawn */
    float    pos[3], rot[3];   /* the game's own axes: Godot place (-x, y, z), rotation.y = -rot[1] */
    float    health;
    uint32_t object;           /* the health object's address: changes when a fighter is replaced */
    uint32_t bones;            /* finished bones in ll_full.bone for this unit, 0 = none */
    uint32_t model, set;       /* the model's address and which of its two bone sets is of this frame */
    uint32_t look;             /* how the fighter is drawn: bit 8 = the camera is too close, a flat see-through grey shape instead of the model */
    uint32_t form;             /* 0 = the usual form, 1.. = a second form (Vegeta 1 = Super Saiyan); parts.json "forms" is a mask of 1 << form */
    uint32_t slot;             /* which of the fighter's models is in use: 1 = the second form's own model (Goku), when he has one */
} ll_unit;
typedef struct {               /* 1024 bytes */
    uint32_t magic, size;
    volatile uint32_t seq_begin;   /* set first */
    uint32_t frame;
    int32_t  fight;            /* 1 = the values below are of a running fight; 0 = nothing below counts */
    int32_t  stage;
    int32_t  units;
    float    fov_h;            /* horizontal lens angle in degrees */
    float    eye[4];
    float    view[16];         /* four rows as in game memory */
    ll_unit  u[LL_UNITS];
    uint32_t cam_class;        /* class word of the camera in use */
    float    zoom_blur, zoom_from, zoom_over;   /* the picture smeared away from its middle at heavy moments: strength 0..1 (0 = off); starts at this distance from the middle, full after this much more (1 = half the picture's height) */
    float    glow[6][4];       /* edge glow of u[0..5] now: red, green, blue, power, in place of m_rim on all the fighter's materials; power 0 = none */
    uint32_t spare[6];
    volatile uint32_t seq_end;     /* set last */
    uint32_t pad;
} ll_block;
#define LL_BONES 256           /* the largest fighter has 240 */
#define LL_FX 64
#define LL_PIECES 512         /* stage 11 has 101 */
typedef struct {               /* 96 bytes: one running effect of the game */
    uint32_t id;               /* running number, never used twice in a fight */
    uint32_t began;            /* bit n = the layers with number n have started */
    uint32_t flags, owner;     /* flag 2 = it is running out, no new pictures; 0x100 = it hangs on a blast or shot of its own (class 0x00891C28); owner = 1 + place in ll_block.u of the fighter it belongs to (its bones), 0 = none */
    char     name[32];         /* the effect file's name, up to _PS3 */
    float    tint[3], size;
    float    pos[3], roll;     /* the game's own axes */
    float    dir[3], time;     /* the way of the blow; its clock, 30 = one second, its speed is in it */
} ll_fx;
typedef struct {               /* 1024 + 98304 + 6160 + 2128 bytes */
    ll_block b;
    float bone[LL_UNITS][LL_BONES][12];   /* game's bone order ($SKL block); three rows x y z of the turning, then the place, relative to the fighter's place and turn;
                                           * x still the game's: Godot basis column c = (-m[3c], m[3c+1], m[3c+2]), first column times -1, origin (-m[9], m[10], m[11]) */
    int32_t fx_count, fx_pad[3];
    ll_fx   fx[LL_FX];
    /* the stage's breakable pieces: hidden bit (piece i: word i / 32, bit i % 32) = the game does not draw it now. A whole wall is hidden once
     * it is broken, its remains (names ending in |af) are hidden until then. name = ll_name() of the piece's name, for example J|body */
    int32_t  piece_count, piece_pad[3];
    uint32_t piece_hidden[LL_PIECES / 32];
    uint32_t piece_name[LL_PIECES];
} ll_full;
typedef char ll_size_unit[sizeof(ll_unit) == 96 ? 1 : -1];
typedef char ll_size_block[sizeof(ll_block) == 1024 ? 1 : -1];
typedef char ll_size_full[sizeof(ll_fx) == 96 && sizeof(ll_full) == 1024 + LL_UNITS * LL_BONES * 48 + 16 + LL_FX * 96 + 16 + LL_PIECES / 8 + LL_PIECES * 4 ? 1 : -1];

/* "Is this piece of memory there?" costs a question to Windows for every 4 KB page and frame, and that was most of the link's time. The pieces are
 * the same ones for a whole fight, so a yes is kept for 30 to 61 calls (the end differs, so they do not all come up in one frame). */
static uint32_t ll_now = 0;
static int ll_there(uint32_t a, uint32_t n)
{
    static struct { uint32_t a, n, until; } seen[1024]; const uint32_t h = (a >> 2 ^ a >> 12 ^ n * 7u) & 1023u;
    if (seen[h].a == a && seen[h].n == n && (int32_t)(seen[h].until - ll_now) > 0) return 1;
    if (!LL_MAPPED(a, n)) return 0;
    seen[h].a = a; seen[h].n = n; seen[h].until = ll_now + 30u + (h & 31u);
    return 1;
}
static int ll_ok(uint32_t a, uint32_t n) { return a >= 0x10000000u && a < 0x30000000u && !(a & 3u) && ll_there(a, n); }
static uint32_t ll_ptr(uint32_t a, uint32_t n) { const uint32_t p = LL_READ32(a); return ll_ok(p, n) ? p : 0; }
static float ll_f(uint32_t a) { const uint32_t v = LL_READ32(a); float f; memcpy(&f, &v, 4); return f; }

/* The model's skeleton object (model + 0x10) has two sets of finished matrices (64 bytes a bone, four rows), used in turn: +0xB8 and
 * +0x108, the next array begins at +0xBC; +0x114 says which one is of this frame. */
static uint32_t ll_bones_read(uint32_t model, uint32_t set, float (*o)[12])
{
    uint32_t x, at, end, n, i, k; static const uint8_t from[12] = { 0, 4, 8, 16, 20, 24, 32, 36, 40, 48, 52, 56 };
    if (set > 1 || !(x = ll_ptr(model + 0x10, 0x118))) return 0;
    at = LL_READ32(x + (set ? 0x108 : 0xB8)); end = LL_READ32(x + 0xBC); n = LL_READ32(x + 0xB8);
    if (end <= n || (end - n) % 64u) return 0;
    n = (end - n) / 64u;
    if (n < 2 || n > LL_BONES || !ll_ok(at, 64 * n)) return 0;
    for (i = 0; i < n; i++) for (k = 0; k < 12; k++) o[i][k] = ll_f(at + 64 * i + from[k]);
    return n;
}
static int ll_unit_read(uint32_t e, ll_unit* o, float (*bone)[12])
{
    uint32_t h, m, parts, place, act, i, model, player, track, head, pack, list, count, k;
    if (LL_READ32(e) != 0x00876538u) return 0;
    if (!(h = ll_ptr(e + 0x58, 0xC0)) || LL_READ32(h) != 0x00875198u) return 0;
    if (!(m = ll_ptr(h + 0x3C, 0x340)) || LL_READ32(m) != 0x00873128u) return 0;
    if (!(parts = ll_ptr(e + 0x14, 0x68)) || !(place = ll_ptr(parts, 0x120)) || !(act = ll_ptr(parts + 0xC, 0x40))) return 0;
    if (LL_READ32(place) != 0x008753B8u || LL_READ32(act) != 0x00874EB8u) return 0;
    o->unit = (int32_t)LL_READ32(h + 0x18); o->team = (int32_t)LL_READ32(h + 0x14); o->chr = (int32_t)LL_READ32(act + 0x28);
    o->health = ll_f(h + 0x90); o->object = h;
    o->look = LL_READ32(m + 0x1A0);
    o->form = LL_READ32(m + 0x298); o->slot = LL_READ32(m + 0x29C);
    o->on = LL_READ32(m + 4) != 0 && LL_READ32(m + 8) != 0;
    for (k = 0; k < 3; k++) { o->pos[k] = ll_f(place + 0x70 + 4 * k); o->rot[k] = ll_f(place + 0xA0 + 4 * k); }
    o->motion = -1;
    i = LL_READ32(m + 0x29C); if (i >= 5) i = 0;
    if ((model = ll_ptr(m + 0x20C + 36 * i, 0x20)) && (player = ll_ptr(model + 0x1C, 0x1C)) && (track = ll_ptr(player + 0x18, 0x40))
        && (head = ll_ptr(track, 0x54)) && (pack = ll_ptr(m + 0x254, 8))) {
        list = LL_READ32(pack); count = LL_READ32(pack + 4);
        if (head >= list && (head - list) % 0x54u == 0 && (head - list) / 0x54u < count) o->motion = (int32_t)((head - list) / 0x54u);
        o->motions = (int32_t)count;
        { const uint32_t x = ll_ptr(model + 0x10, 0x118); o->model = model; o->set = x ? LL_READ32(x + 0x114) : 2; }
        if (bone && o->on) o->bones = ll_bones_read(model, o->set, bone);
        o->time = ll_f(track + 4); o->step = ll_f(track + 0xC); o->length = ll_f(head + 0x1C); o->ended = LL_READ32(track + 0x38) & 1u;
    }
    return 1;
}
/* the running glow: motion object + 0x40 = its file ("MDET", "FRED" + length in 1/60 s, records "RMLT": +8 frame, +0x14 four floats), 0 = none. The file
 * repeats and the values run in a straight line between the records. The game's own clock of it is not known: it starts here when the file appears. */
static void ll_glow(uint32_t m, int slot, float* o)
{
    static struct { uint32_t f; ULONGLONG from; } was[6]; const uint32_t f = LL_READ32(m + 0x40); uint32_t i, len = 0, a0 = 0; float t, v0[4]; int k, n = 0;
    if (!f || !ll_ok(f, 0x100) || LL_READ32(f) != 0x4D444554u) { was[slot].f = 0; return; }
    if (was[slot].f != f) { was[slot].f = f; was[slot].from = GetTickCount64(); }
    t = (float)((GetTickCount64() - was[slot].from) % 60000u) * 0.06f;
    for (i = 4; i < 0x400u; i += 4) {
        uint32_t w; if (!(i & 0xFFu) && !ll_ok(f + i, 0x140)) return;
        w = LL_READ32(f + i);
        if (w == 0x4D444554u) return;
        if (w == 0x46524544u) { len = LL_READ32(f + i + 4); if (!len || len > 6000u) return; while (t >= (float)len) t -= (float)len; }
        if (w != 0x524D4C54u || !len) continue;
        { const uint32_t a = LL_READ32(f + i + 8); float v[4]; for (k = 0; k < 4; k++) v[k] = ll_f(f + i + 0x14 + 4 * k);
          if ((float)a > t && n) { const float q = (t - (float)a0) / (float)(a - a0); for (k = 0; k < 4; k++) o[k] = v0[k] + (v[k] - v0[k]) * q; return; }
          a0 = a; memcpy(v0, v, sizeof v0); memcpy(o, v, sizeof v); n++; }
        i += 0x20;
    }
}
/* fills everything but the two sequence numbers and the frame number */
static void ll_fill(ll_block* b, float (*bone)[LL_BONES][12])   /* bone may be 0 */
{
    uint32_t hub, root, cam = 0, st, k; int n = 0, moving = 0;
    b->fight = 0; b->units = 0; b->stage = -1; memset(b->glow, 0, sizeof b->glow);
    hub = ll_ptr(0x00952154u, 0xD0); root = ll_ptr(0x00953584u, 0x90); st = ll_ptr(0x00957988u, 0x14);
    if (!hub || !root || !st || LL_READ32(hub) != 0x00876548u) return;
    cam = ll_ptr(root + 0x18, 0xD0);
    if (!cam) return;
    /* the slot holds the camera in use: class 0x00874DF8 follows the fighter, 0x00874CD0 takes over for the last hit of a combo;
     * others may exist, so any class of the game counts when its view is a real turning (rows of length 1) */
    k = LL_READ32(cam); if (k < 0x00800000u || k >= 0x00900000u) return;
    b->cam_class = k;
    for (k = 0; k < 3; k++) { const float x = ll_f(cam + 0x10 + 16 * k), y = ll_f(cam + 0x14 + 16 * k), z = ll_f(cam + 0x18 + 16 * k), q = x * x + y * y + z * z; if (!(q > 0.98f && q < 1.02f)) return; }
    for (k = 0; k < 16 && n < LL_UNITS; k++) {
        const uint32_t w = LL_READ32(hub + 0x70 + 4 * k);
        if (!w) break;
        if (!ll_ok(w, 0x60)) return;
        memset(&b->u[n], 0, sizeof(ll_unit));
        if (ll_unit_read(w, &b->u[n], bone ? bone[n] : 0)) { moving += b->u[n].motion >= 0; if (n < 6) { const uint32_t h = ll_ptr(w + 0x58, 0xC0), m = h ? ll_ptr(h + 0x3C, 0x340) : 0; if (m) ll_glow(m, n, b->glow[n]); } n++; }
    }
    for (k = 0; k < 16; k++) b->view[k] = ll_f(cam + 0x10 + 4 * k);
    for (k = 0; k < 4; k++) b->eye[k] = ll_f(cam + 0x90 + 4 * k);
    { const uint32_t z = ll_ptr(root + 0x84, 0xB0);   /* class 0x008845C0: +0x18 = 4 off, 5 going out, else on; +0xA0 strength */
      b->zoom_blur = 0;
      if (z && LL_READ32(z) == 0x008845C0u && LL_READ32(z + 0x18) != 4) { const float q = ll_f(z + 0xA0); if (q > 0.001f && q <= 1.0f && ll_f(z + 0xA8) > 0.0f) {   /* +0xA8 = 0: put back to its first values at the end of a match (state still 5, strength 1), no blur */ b->zoom_blur = q; b->zoom_from = ll_f(z + 0xA4); b->zoom_over = ll_f(z + 0xA8); } } }
    b->fov_h = ll_f(cam + 0xC8); b->stage = (int32_t)LL_READ32(st + 0x10); b->units = n;
    b->fight = n >= 2 && moving >= 2;   /* at the end of a fight the motions go first, the objects about 1.6 s later */
}
/* the fighter a piece of memory belongs to: the entity object closest below it (its parts follow within 0x13000 bytes) */
static uint32_t ll_owner(const ll_full* f, uint32_t at)
{
    const uint32_t hub = ll_ptr(0x00952154u, 0xD0); uint32_t k, best = 0x13000u, who = 0; int i;
    if (!hub) return 0;
    for (k = 0; k < 16; k++) {
        const uint32_t w = LL_READ32(hub + 0x70 + 4 * k); uint32_t h;
        if (!w || !ll_ok(w, 0x60)) break;
        if (at < w || at - w >= best) continue;
        best = at - w; who = 0; h = LL_READ32(w + 0x58);
        for (i = 0; i < f->b.units; i++) if (f->b.u[i].object == h) who = (uint32_t)i + 1u;
    }
    return who;
}
/* running effects: *(*(0x0095B1E0)) = 128 records of 0x310 bytes, in use when +4 (the effect file) is not 0 */
static void ll_effects(ll_full* f)
{
    const uint32_t hub = ll_ptr(0x0095B1E0u, 4), at = hub ? ll_ptr(hub, 128 * 0x310) : 0; uint32_t i, k, n = 0, info;
    f->fx_count = 0;
    if (!at) return;
    for (i = 0; i < 128 && n < LL_FX; i++) {
        const uint32_t e = at + 0x310 * i; ll_fx* o = &f->fx[n];
        if (!LL_READ32(e + 4) || LL_READ32(e) != 0x00884488u || !(info = ll_ptr(e + 0xB8, 0x58))) continue;
        o->id = LL_READ32(e + 0xB0); o->began = LL_READ32(e + 0x1C); o->flags = (LL_READ32(e + 0x14) & 0xFFu) | (LL_READ32(e + 0xE8) == 0x00891C28u ? 0x100u : 0u); o->owner = ll_owner(f, LL_READ32(e + 0xEC));
        for (k = 0; k < 32; k++) o->name[k] = (char)(LL_READ32(info + 0x38 + (k & ~3u)) >> (24 - 8 * (k & 3u)));
        for (k = 0; k < 3; k++) { o->tint[k] = ll_f(e + 0x70 + 4 * k); o->pos[k] = ll_f(e + (LL_READ32(e + 0x5C) ? 0x50 : 0x30) + 4 * k); o->dir[k] = ll_f(e + 0x60 + 4 * k); }
        o->size = ll_f(e + 0x84); o->roll = ll_f(e + 0x80); o->time = ll_f(e + 0x90); n++;
    }
    f->fx_count = (int32_t)n;
}
/* the game's own name number: h = 1, then h = (h + letter) * 0x89 */
static uint32_t ll_name(uint32_t text)
{
    uint32_t h = 1, i;
    if (!ll_ok(text & ~3u, 64)) return 0;
    for (i = 0; i < 60; i++) { const uint32_t a = text + i, c = LL_READ32(a & ~3u) >> (24 - 8 * (a & 3u)) & 255u; if (!c) return h; h = (h + c) * 0x89u; }
    return 0;
}
/* Breakable pieces: a node of a stage model (0x50 bytes: +0x0C bit 0x80 = not drawn, +0x1C = its piece data). The nodes are looked up once per
 * stage and again (at most once in 60 calls) when one is no longer the same; every other call reads two words per piece. */
static void ll_pieces(ll_full* f)
{
    static uint32_t node[LL_PIECES], data[LL_PIECES], name[LL_PIECES], from = 0, wait = 0; static int n = 0;
    uint32_t hid[LL_PIECES / 32], g = 0, p = LL_READ32(0x0095C820u), k, i; int j, ok, tries;
    f->piece_count = 0;
    if (ll_ok(p, 0x1D8) && (p = ll_ptr(p + 0x1D4, 0x14)) && (p = ll_ptr(p + 0x10, 0x18))) g = ll_ptr(p + 0x14, 0x84);
    if (!g) return;
    if (wait) wait--;
    for (tries = 0; tries < 2; tries++) {
        memset(hid, 0, sizeof hid); ok = from == g;
        for (j = 0; j < n && ok; j++) { ok = LL_READ32(node[j] + 0x1C) == data[j]; hid[j >> 5] |= (LL_READ32(node[j] + 0x0C) >> 7 & 1u) << (j & 31); }
        if (ok && (n || wait)) break;
        if (wait) return;
        wait = 60; from = g; n = 0;
        for (k = 0; k < 2; k++) {
            uint32_t m = ll_ptr(g + 0x70 + 0x10 * k, 0xA64), left = 4000;
            for (m = m ? LL_READ32(m + 0xA60) : 0; ll_ok(m, 0xD8) && left--; m = LL_READ32(m + 0x3C)) {
                const uint32_t at = LL_READ32(m + 0x28), all = LL_READ32(m + 0x2C), some = LL_READ32(m + 0xD4);
                if (LL_READ32(m) != 0x008835B8u || !some || some > 2000u || all > 4000u || !ll_ok(at, 0x50 * all)) continue;
                for (i = 0; i < all && n < LL_PIECES; i++) {
                    const uint32_t x = LL_READ32(at + 0x50 * i + 0x1C); uint32_t r;
                    if (!ll_ok(x, 0x54) || LL_READ32(x) != m || LL_READ32(x + 0x50) != ~0u || !(r = ll_ptr(x + 0x28, 8)) || LL_READ32(r) - 1u > 2u) continue;
                    node[n] = at + 0x50 * i; data[n] = x; name[n++] = ll_name(LL_READ32(r + 4));
                }
            }
        }
    }
    if (tries == 2) return;
    memcpy(f->piece_hidden, hid, sizeof hid); memcpy(f->piece_name, name, 4 * (size_t)n); f->piece_count = n;
}
#ifndef LL_NO_BLOCK
#include <windows.h>
static ll_full* volatile ll_shared = 0;
static int ll_same(const ll_unit* a, const ll_block* b) { int i; for (i = 0; i < b->units; i++) if (b->u[i].object == a->object && b->u[i].model == a->model) return 1; return 0; }
/* JSP_LIVE_BONES=2: the frame before, whose sets are complete by now; now = the frame that has just been read */
static void ll_fill_late(ll_full* f)
{
    static ll_block prev, now; const uint32_t size = f->b.size, magic = f->b.magic, begin = f->b.seq_begin, end = f->b.seq_end; int i;
    memset(&now, 0, sizeof now); ll_fill(&now, 0);
    f->b = prev; f->b.size = size; f->b.magic = magic; f->b.seq_begin = begin; f->b.seq_end = end;
    if (!now.fight) { f->b.fight = 0; f->b.units = 0; }
    for (i = 0; i < f->b.units; i++) { ll_unit* u = &f->b.u[i]; u->bones = u->on && ll_same(u, &now) ? ll_bones_read(u->model, u->set, f->bone[i]) : 0; }
    prev = now;
}
/* JSP_LIVE_BONES_CHECK=1: is a set still the one that was sent the frame before? */
static void ll_check(const ll_full* f)
{
    static ll_full sent; static float o[LL_BONES][12]; static unsigned calls = 0, sets = 0, changed = 0; static float most = 0.0f; int i, j;
    for (i = 0; i < sent.b.units && f->b.fight; i++) {
        const ll_unit* u = &sent.b.u[i]; int k, bad = 0;
        if (!u->bones || !ll_same(u, &f->b) || ll_bones_read(u->model, u->set, o) != u->bones) continue;
        for (j = 0; j < (int)u->bones; j++) for (k = 9; k < 12; k++) { float d = o[j][k] - sent.bone[i][j][k]; if (d < 0) d = -d; if (d > 0.001f) bad = 1; if (d > most) most = d; }
        sets++; changed += bad;
    }
    sent = *f;
    if (++calls % 600 == 0) { fprintf(stderr, "[livelink] bones: %u of %u sets changed after they were sent, by %.3f at most\n", changed, sets, most); sets = changed = 0; most = 0.0f; }
}
static void live_link_tick(int session_on)
{
    static int state = 0, bones = 1, check = 0; static ll_full* f = 0; static uint32_t seq = 0; ll_block* b = f ? &f->b : 0;
    if (state == 0) {
        const char* e = getenv("JSP_LIVE_LINK"); char name[96]; HANDLE h;
        state = -1;
        if (!e || !*e || strcmp(e, "0") == 0) return;
        snprintf(name, sizeof name, "Local\\%.80s", e);
        h = CreateFileMappingA(INVALID_HANDLE_VALUE, 0, PAGE_READWRITE, 0, sizeof(ll_full), name);
        if (h) f = (ll_full*)MapViewOfFile(h, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(ll_full));
        if (f) b = &f->b;
        { const char* o = getenv("JSP_LIVE_BONES"); if (o && *o >= '0' && *o <= '2') bones = *o - '0'; o = getenv("JSP_LIVE_BONES_CHECK"); check = bones && o && *o == '1'; }
        fprintf(stderr, "[livelink] %s, block %s\n", b ? "on" : "could not make the block", name);
        if (!b) return;
        memset(f, 0, sizeof *f); b->size = sizeof *f; b->magic = LL_MAGIC; state = 1; ll_shared = f;
    }
    if (state != 1) return;
    ll_now++; b->seq_begin = ++seq; MemoryBarrier();
    if (session_on) { b->fight = 0; b->units = 0; } else if (bones == 2) ll_fill_late(f); else ll_fill(b, bones ? f->bone : 0);
    if (b->fight) { ll_effects(f); ll_pieces(f); } else f->fx_count = f->piece_count = 0;
    b->frame = seq;
    MemoryBarrier(); b->seq_end = seq;
    if (check) ll_check(f);
}
/* any thread of the same process: never waits, a few tries at most. n = bytes to copy */
static int ll_copy(void* out, size_t n)
{
    const ll_full* f = ll_shared; int t;
    if (!f) return 0;
    for (t = 0; t < 4; t++) {
        const uint32_t e = f->b.seq_end; MemoryBarrier();
        memcpy(out, (const void*)f, n); MemoryBarrier();
        if (e && f->b.seq_begin == e) return 1;
    }
    return 0;
}
static int live_link_copy(ll_block* out) { return ll_copy(out, sizeof *out); }
static int live_link_copy_all(ll_full* out) { return ll_copy(out, sizeof *out); }
#endif
#endif
