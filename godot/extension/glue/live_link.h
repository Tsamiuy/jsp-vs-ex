/* live_link.h: the fight's stage, camera, fighters and motions, once per game frame, into a shared block that another
 * program (the Godot scene) reads. READ ONLY for the game: it writes nothing into game memory, waits for nothing, locks
 * nothing.
 *
 * Use, in one source file of the runtime that already has vm_read32 (runtime/ppu/ppu_memory.h):
 *
 *     #define LL_MAPPED(ea, n) mapped(ea, n)
 *     #include "live_link.h"
 *     live_link_tick(jsp_session_on());
 *
 * LL_MAPPED is optional: is this piece of game memory there? LL_READ32 too: another way to read one word.
 * The patch does this in feat_fps_probe.cpp. The tick belongs at the entry of func_006507DC (fps_flipsync_enter), on
 * the game's main thread. All addresses are the US disc's.
 * Off unless the environment has JSP_LIVE_LINK=<name>; the block is then Local\<name> (no file on disk).
 *
 * Reader in the same process: live_link_copy_all(&my_full) = 1 and a whole copy, 0 = nothing there yet or it was being
 * written (keep the last picture). Reader in another program: open the block, read seq_end, copy, read seq_begin: equal
 * = a whole copy, else look again. frame goes up by one per call, also outside a fight (fight = 0 then).
 *
 * The copy also holds the finished bones of every fighter (the game's own mixing of motions, moving cloth and faces are
 * in them), the running effects and the stage's breakable pieces.
 * JSP_LIVE_BONES=0 leaves the bones out, 1 (default) sends this frame's set as it is at the call, 2 sends the frame
 * before, complete. Why 2 exists: the game writes a set in two steps, first the motions, later the loose cloth.
 * JSP_LIVE_BONES_CHECK=1 (a test) logs how often a set changed after it was sent.
 *
 * Where the values come from: fighters = *(0x00952154) + 0x70, one pointer each until 0;
 * camera = *(0x00953584) + 0x18; stage = *(0x0095158C) + 0xC (ll_battle). Every object is checked by its class word
 * before it is read. */
#ifndef LIVE_LINK_H
#define LIVE_LINK_H
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <windows.h>
#ifndef LL_READ32
#    define LL_READ32(ea) vm_read32(ea)
#endif
/* A port with more than one set of colours for a character names the wanted one here: 0 = the usual, 1.. = another */
#ifndef LL_COLOUR_SET
#    ifdef __GNUC__
#        ifdef __cplusplus
extern "C"
#        endif
    int jsp_colour_set(int chr) __attribute__((weak));
#        define LL_COLOUR_SET(chr) (jsp_colour_set ? jsp_colour_set(chr) : 0)
#    else
#        define LL_COLOUR_SET(chr) 0
#    endif
#endif
#ifndef LL_MAPPED
#    define LL_MAPPED(ea, n) ((void)(n), 1)
#endif
#define LL_MAGIC 0x314B4C4Au /* "JLK1" */
#define LL_UNITS 8
#define LL_SCREENS 24

typedef struct { /* 96 bytes, everything little-endian */
    int32_t unit; /* 0 Player 1, 1 the opponent, 2 and 3 their partners in 2 vs 2, 4 and 5 the Supports of 0 and 1 */
    int32_t team;
    int32_t chr; /* character number */
    int32_t motion; /* number of the motion in the character's pack, -1 none */
    int32_t motions; /* motions in that pack (tells a Support's skill pack) */
    float time, step, length; /* in game units, 30 = one second of the .glb */
    uint32_t ended;
    uint32_t on; /* 1 = on the field and drawn */
    float pos[3], rot[3]; /* the game's own axes: Godot place (-x, y, z), rotation.y = -rot[1] */
    float health;
    uint32_t object; /* the health object's address: changes when a fighter is replaced */
    uint32_t bones; /* finished bones in ll_full.bone for this unit, 0 = none */
    uint32_t model, set; /* the model's address and which of its two bone sets is of this frame */
    uint32_t look; /* how the fighter is drawn: bit 8 = the camera is too close or he blinks after a knockdown, a flat
                      see-through grey shape instead of the model; 0x10 = the same for the second view of a split
                      screen; bits 16 to 23 = its set of colours, 0 = the usual
                      (LL_COLOUR_SET); bits 24 to 27 = another set of materials (ll_other_set), 4 = stone;
                      bits 28 to 31 = which picture the materials with several of them show (ll_picture) */
    uint32_t form; /* 0 = the usual form, 1.. = a second form (Vegeta 1 = Super Saiyan); parts.json "forms" is a mask of
                      1 << form */
    uint32_t slot; /* which of the fighter's models is in use: 1 = the second form's own model (Goku), when there is
                      one; 100 = the model of the Ultimate Attack scene (Ichigo's last form) */
} ll_unit;

#define LL_COLOURS 6

typedef struct { /* 48 bytes: other numbers for some of a fighter's materials (the colour files "ce_NN") */
    int32_t
        target; /* the materials whose OpFrameEventIndex is this number ("event" in fighter.json); -1 = all of them */
    uint32_t has; /* 1 = tint counts, 2 = power and gloss, 4 = rim */
    float tint[3]; /* times the colour of the picture (m_tint) */
    float power, gloss; /* m_gloss_power, m_gloss */
    float rim[4]; /* m_rim */
    uint32_t pad;
} ll_colour;

typedef struct { /* 1024 bytes */
    uint32_t magic, size;
    volatile uint32_t seq_begin; /* set first */
    uint32_t frame;
    int32_t fight; /* 1 = the values below are of a running fight; 0 = nothing below counts */
    int32_t stage;
    int32_t units;
    float fov_h; /* horizontal lens angle in degrees */
    float eye[4];
    float view[16]; /* four rows as in game memory */
    ll_unit u[LL_UNITS];
    uint32_t cam_class; /* class word of the camera in use */
    float zoom_blur, zoom_from,
        zoom_over; /* the picture smeared away from its middle at heavy moments: strength 0..1 (0 = off); starts at this
                      distance from the middle, full after this much more (1 = half the picture's height) */
    float glow[6][4]; /* edge glow of u[0..5] now: red, green, blue, power, in place of m_rim on all the fighter's
                         materials; power 0 = none */
    int32_t load_stage; /* the loading screen before a fight is up: the coming stage; -1 = there is none up */
    uint32_t load_asked; /* 1 = the game has loaded everything and would end that screen now */
    uint32_t load_chr[2]; /* the characters it loads, one byte each, 255 = nobody: bytes 0..3 of [0] the four fighters'
                             places, 0 and 1 of [1] the Supports */
    uint32_t load_colour; /* the sets of colours of the four in load_chr[0], one byte each, 0 = the usual */
    uint32_t fade; /* 0xRRGGBBAA: a colour the game lays over the 3D picture, under the bars and text (white flashes and
                      cuts to black in an Ultimate Attack), AA = how much of it, 255 = nothing else is seen */
    volatile uint32_t seq_end; /* set last */
    uint32_t small_stage; /* 1 = the coming or running fight is on the smaller stage of 2 Players (mapNN_2p) */
} ll_block;

#define LL_BONES 256 /* the largest fighter has 240 */
#define LL_FX 64
#define LL_PIECES 512 /* stage 11 has 101 */
#define LL_STREAKS 32

typedef struct { /* 96 bytes: one running effect of the game */
    uint32_t id; /* running number, never used twice in a fight */
    uint32_t began; /* bit n = the layers with number n have started */
    uint32_t flags, owner; /* flag 2 = it is running out, no new pictures; 0x100 = it hangs on a blast or shot of its
                              own (class 0x00891C28); 0x200 = not made by the fighter the first view follows (view list
                              + 0x20 = its number): the game leaves out its parts with an order mark; 0x400 = the same
                              for the second view of a split screen (its number at + 0x2C); 0x800 = put down
                              once, follows no moving place (the file's own scale does not count then); upper half =
                              which of its lights go first, the higher number wins; owner = 1 +
                              place in ll_block.u of the fighter it belongs to (its bones), 0 = none */
    char name[32]; /* the effect file's name, up to _PS3 */
    float tint[3], size;
    float pos[3], roll; /* the game's own axes */
    float dir[3], time; /* the way of the blow; its clock, 30 = one second, its speed is in it */
} ll_fx;

#define LL_PROPS 3

typedef struct { /* 112 bytes: a model beside the fighters that only a scene or an Ultimate Attack brings (Madara's
                    meteor) */
    uint32_t model, bones; /* its bones in ll_full.prop_bone, 0 = not read */
    float time, length; /* its running motion, in game units */
    float place[12]; /* where it stands: rows x y z of its turning, then its place, as a bone */
    char motion[48]; /* file name of that motion, its number says whose it is: anim_006_... */
} ll_prop;

/* The rocks and craters a hard hit throws up: the stage's own small models (mapNN_knock_*) with a motion each. */
#define LL_ROCKS 4

typedef struct {
    char name[20]; /* the model's file */
    float gone; /* 0 = solid, 1 = faded out: in the last part of their life the game lets them fade */
    float frame; /* of its motion, 60 a second */
    uint32_t kind; /* its place in the stage's own list of these models */
    float place[12]; /* x, y, z axis and place in the world */
} ll_rock;

/* The breaking parts of the stage (walls, roofs, trees) while they fly: as the rocks, but kind = the entry in the
 * stage's table mapNN_param_sct.eop, which has the model and its motion; name = the name of that entry. A house falls
 * apart in up to 16 of them. */
#define LL_BREAKS 24

/* Which cell of its picture the game has drawn by chance for an effect's part that shows one picture at a time (the
 * word of the big letters at a hit): id = that effect's, layer and part as numbered in its file, cell counted row by
 * row */
#define LL_PICKS 32

/* The parts of a stage that move by themselves (the train and the windmill of stage 04, the clouds of 03) */
#define LL_CLOCKS 6

typedef struct {
    uint32_t id;
    uint8_t layer, part, cell, columns;
} ll_pick;

#define LL_VIEWS 2 /* the game keeps up to four, a split screen uses two */

typedef struct { /* 112 bytes: one picture of the fight on the screen */
    uint32_t cam_class; /* class word of its camera */
    uint32_t number; /* the game's number of this view: an effect made for one view only carries it */
    float fov_h; /* horizontal lens angle in degrees */
    float near_cut; /* nothing nearer to the camera is drawn: 0.5, less when something stands close */
    float box[4]; /* where it is on the screen: left, top, right, bottom, 0..1 */
    float eye[4];
    float view[16]; /* four rows as in game memory */
} ll_view;

typedef struct { /* one point light of the game, 80 bytes */
    float at[3], range; /* what lies further away gets nothing */
    float color[4]; /* times its strength, as the shaders get it; the fourth is 1 */
    float falloff[4];
    float from[3]; /* its place at the search, a step older than "at": nearness is measured from here */
    int32_t priority; /* higher goes first: 256 the lamp of stage 11, effects their own number */
    uint32_t number; /* the game's number of this light */
    int32_t on; /* 0 = it has ended, or stands ready for later */
    int32_t pad[2];
} ll_light;

typedef struct { /* the reach of one light in the game's search, 32 bytes */
    float at[3], range;
    int32_t own; /* light[own]: whose reach it is, -1 = of none */
    int32_t gives; /* light[gives]: the one an object in reach gets, that is the first of the same group, -1 = none */
    int32_t pad[2];
} ll_ball;

#define LL_LIGHTS 24
#define LL_BALLS 32

typedef struct { /* 169296 bytes: block 1024, bones 98304, effects 6160, pieces 2128, backdrop 1696, motions 384,
                    parts shown 160, scene models 37216, rocks 336, colours 1760, effect layers 512,
                    own lights 256, door screens 32, breaking parts 1936, picks 272, stage clocks 48,
                    views 240, their zoom blurs 32, the effects after the first 64 10256, lights 2960 */
    ll_block b;
    float bone[LL_UNITS][LL_BONES]
              [12]; /* game's bone order ($SKL block); three rows x y z of the turning, then the place, relative to the
                     * fighter's place and turn; x still the game's: Godot basis column c = (-m[3c], m[3c+1], m[3c+2]),
                     * first column times -1, origin (-m[9], m[10], m[11]) */
    int32_t fx_count, fx_pad[3];
    ll_fx fx[LL_FX];
    /* the stage's breakable pieces: hidden bit (piece i: word i / 32, bit i % 32) = the game does not draw it now. A
     * whole wall is hidden once it is broken, its remains (names ending in |af) are hidden until then. name = ll_name()
     * of the piece's name, for example J|body */
    int32_t piece_count;
    float second_sky; /* stage 07: how much of its second sky shows now, 0 to 1 (it comes and goes with the time) */
    int32_t piece_pad[2];
    uint32_t piece_hidden[LL_PIECES / 32];
    uint32_t piece_name[LL_PIECES];
    uint32_t no_stage; /* 1 = the game does not draw the stage now (Victory Burst, scenes of Ultimate Attacks) */
    uint32_t back; /* the colour behind everything then, 0xRRGGBBAA */
    float exposure; /* the brightness step of the whole picture now (a stage has its own number, the scenes without a
                       stage another) */
    float glow_from; /* how bright a spot must be to glow */
    /* the dark streaks the game lays over that colour: squares of side 1 in the x y plane, each with its rows x and y
     * and its place (the game's own axes), then its colour 0xRRGGBBAA */
    int32_t streak_count, streak_pad[3];

    struct {
        float x[4], y[4], at[4];
        uint32_t color;
    } streak[LL_STREAKS];

    char scene_motion[LL_UNITS][48]; /* the file name of the running motion when it has no number (u.motion = -1), as in
                                        Ultimate Attack scenes; "" = none */
    uint32_t nodes[LL_UNITS]; /* scene nodes of the model the unit is drawn with, 0 = not read (more than 128, or not on
                                 the field) */
    uint32_t shown[LL_UNITS]
                  [4]; /* one bit a node, in the order of the model file ($TRE): drawn now, as the game itself has it
                          (motion, face and form together). A part shows when all nodes above it do too */
    int32_t prop_count, prop_pad[3];
    ll_prop prop[LL_PROPS];
    float prop_bone[LL_PROPS][LL_BONES][12]; /* as bone */
    int32_t rock_count, rock_pad[3];
    ll_rock rock[LL_ROCKS];
    int32_t colour_count[6], colour_pad[2];
    ll_colour colour[6][LL_COLOURS]; /* what recolours u[0..5] now, in the order it is laid on (a later one wins) */
    uint32_t fx_layers[LL_FX]; /* fx[i]: bit n = its layer with number n runs now. An effect can be over while its
                                  record is still there, also with an endless layer */
    uint32_t fx_closing[LL_FX]; /* bit n = that layer is running out, no new pictures */
    float own_light[LL_UNITS][8]; /* the light u[i] carries, fixed to the bone FACE: red, green, blue times its
                                     strength, 1 = read, its angles to the side and up in radians, 0, 0 */
    uint8_t screen[LL_SCREENS]; /* stage 11: the picture on the screen behind each door, from 1; 0 = not read */
    uint8_t screen_pad[8];
    float fx_places[LL_FX][6]; /* fx[i]: its own place (a hand), then its second one (the shot that left it) */
    int32_t break_count, break_pad[3];
    ll_rock breaks[LL_BREAKS];
    int32_t pick_count, pick_pad[3];
    ll_pick pick[LL_PICKS];
    uint8_t fx_late[LL_FX][32]; /* fx[i], layer number n: how many steps of 1/30 s after the effect it started (loading,
                                   or its moment in the move); 254 = it has not started, 255 = later than that */
    float clocks[LL_CLOCKS][2]; /* the motions of the stage's moving parts: how long one round is, where it stands now,
                                   both in steps of 1/60 s; length 0 = no more */
    int32_t view_count, view_pad[3]; /* 2 = a split screen, 1 = one picture, 0 = not read or no fight */
    ll_view views[LL_VIEWS];
    float view_blur[LL_VIEWS][4]; /* views[i]: its own zoom blur now: strength (0 = none), from, over, 0 */
    int32_t more_count, more_pad[3]; /* the effects after the first LL_FX; the game has room for 128. Their numbers are
                                        those of fx, fx_layers, fx_closing, fx_places and fx_late */
    ll_fx more_fx[LL_FX];
    uint32_t more_layers[LL_FX], more_closing[LL_FX];
    float more_places[LL_FX][6];
    uint8_t more_late[LL_FX][32];
    int32_t light_count, ball_count, light_pad[2]; /* The point lights as the game hands them to an object: it goes
        through ball[] in this order. Each one that touches the box of the object adds light[gives] to a list when that
        is on, also a second time. The list goes by priority, then by nearness; with four in it the search ends */
    ll_light light[LL_LIGHTS];
    ll_ball ball[LL_BALLS];
} ll_full;

typedef char ll_size_unit[sizeof(ll_unit) == 96 ? 1 : -1];
typedef char ll_size_block[sizeof(ll_block) == 1024 ? 1 : -1];
typedef char
    ll_size_full[sizeof(ll_fx) == 96 &&
                         sizeof(ll_full) == 1024 + LL_UNITS * LL_BONES * 48 + 16 + LL_FX * 96 + 16 + LL_PIECES / 8 +
                                                LL_PIECES * 4 + 32 + LL_STREAKS * 52 + LL_UNITS * 48 + LL_UNITS * 20 +
                                                16 + LL_PROPS * (112 + LL_BONES * 48) + 16 + LL_ROCKS * 80 + 32 +
                                                6 * LL_COLOURS * 48 + LL_FX * 8 + LL_UNITS * 32 + LL_SCREENS + 8 +
                                                LL_FX * 24 + 16 + LL_BREAKS * 80 + 16 + LL_PICKS * 8 + LL_FX * 32 +
                                                LL_CLOCKS * 8 + 16 + LL_VIEWS * (112 + 16) + 16 +
                                                LL_FX * (96 + 8 + 24 + 32) + 16 + LL_LIGHTS * 80 + LL_BALLS * 32 &&
                         sizeof(ll_colour) == 48
                     ? 1
                     : -1];

/* "Is this piece of memory there?" costs a question to Windows for every 4 KB page and frame, and that was most of the
 * link's time. The pieces are the same ones for a whole fight, so a yes is kept for 30 to 61 calls (the end differs, so
 * they do not all come up in one frame). */
static uint32_t ll_now = 0;

static int ll_there(uint32_t a, uint32_t n)
{
    static struct {
        uint32_t a, n, until;
    } seen[1024];

    const uint32_t h = (a >> 2 ^ a >> 12 ^ n * 7u) & 1023u;
    if (seen[h].a == a && seen[h].n == n && (int32_t)(seen[h].until - ll_now) > 0) return 1;
    if (!LL_MAPPED(a, n)) return 0;
    seen[h].a = a;
    seen[h].n = n;
    seen[h].until = ll_now + 30u + (h & 31u);
    return 1;
}

static int ll_ok(uint32_t a, uint32_t n) { return a >= 0x10000000u && a < 0x30000000u && !(a & 3u) && ll_there(a, n); }

static uint32_t ll_ptr(uint32_t a, uint32_t n)
{
    const uint32_t p = LL_READ32(a);
    return ll_ok(p, n) ? p : 0;
}

static float ll_f(uint32_t a)
{
    const uint32_t v = LL_READ32(a);
    float f;
    memcpy(&f, &v, 4);
    return f;
}

/* The model a fighter is drawn with: motion object + 0x29C = its slot (+0x20C, 36 bytes each); 100 = the scene's own
 * model, which is only found at +0x31C */
static uint32_t ll_model(uint32_t m)
{
    uint32_t i = LL_READ32(m + 0x29C), p;
    if (i == 100 && (p = ll_ptr(m + 0x31C, 0x20)) && LL_READ32(p) == 0x008829B0u) return p;
    return ll_ptr(m + 0x20C + 36 * (i < 5 ? i : 0), 0x20);
}

/* The model's skeleton object (model + 0x10) has two sets of finished matrices (64 bytes a bone, four rows), used in
 * turn: +0xB8 and +0x108, the next array begins at +0xBC; +0x114 says which one is of this frame. */
static uint32_t ll_bones_read(uint32_t model, uint32_t set, float (*o)[12])
{
    uint32_t x, at, end, n, i, k;
    static const uint8_t from[12] = { 0, 4, 8, 16, 20, 24, 32, 36, 40, 48, 52, 56 };
    if (set > 1 || !(x = ll_ptr(model + 0x10, 0x118))) return 0;
    at = LL_READ32(x + (set ? 0x108 : 0xB8));
    end = LL_READ32(x + 0xBC);
    n = LL_READ32(x + 0xB8);
    if (end <= n || (end - n) % 64u) return 0;
    n = (end - n) / 64u;
    if (n < 2 || n > LL_BONES || !ll_ok(at, 64 * n)) return 0;
    for (i = 0; i < n; i++)
        for (k = 0; k < 12; k++) o[i][k] = ll_f(at + 64 * i + from[k]);
    return n;
}

/* After a knockdown the fighter blinks for about two seconds, eight steps as the see-through shape and eight as usual,
 * in every view:
 * part 21 (+0x40 = blinking, +0x44 = steps left) turns bit 8 of the word at +0x808 of the object he is drawn with;
 * bit 0x80 = as usual, whatever bit 8 says. */
static uint32_t ll_blink(uint32_t parts)
{
    uint32_t p, c, d, w;
    if (!(p = ll_ptr(parts + 0x54, 0x50)) || LL_READ32(p) != 0x00875818u || !LL_READ32(p + 0x40)) return 0;
    if (!(c = ll_ptr(p + 0x30, 0x1A8)) || !(d = ll_ptr(c + 0x1A4, 0x80C))) return 0;
    w = LL_READ32(d + 0x808);
    return w & 0x80u || !(w & 8u) ? 0 : 0x18u;
}

/* Too close to the camera: the motion object's word + 0x1A0 has a bit for each view of the scene, set and cleared by
 * func_00026038(object, view, on). The first view's number is at + 0x20 of the root object: 3 on most stages, 4 on
 * stage 10; the second view of a split screen has its number at + 0x2C. Returns 8 for the first, 0x10 for the
 * second view, both or 0 */
static uint32_t ll_too_close(uint32_t m)
{
    const uint32_t root = ll_ptr(0x00953584u, 0x4C), bits = LL_READ32(m + 0x1A0),
                   view = root ? LL_READ32(root + 0x20u) : 32u,
                   second = root && LL_READ32(root + 0x48u) == 2u ? LL_READ32(root + 0x2Cu) : 32u;
    return (view < 32u && (bits >> view & 1u) ? 8u : 0u) | (second < 32u && (bits >> second & 1u) ? 0x10u : 0u);
}

/* An attack can change all of a fighter's materials to another prepared set (stone, ice). The object he is drawn with
 * (as above) has four of them from +0x914 on, those he does not need are 0, and at +0x164 the one that counts now, 0 =
 * his usual materials. Returns 1 to 4, 0 = the usual ones; 4 = stone (Hancock's Circle). */
static uint32_t ll_other_set(uint32_t parts)
{
    uint32_t p, c, d, now, k;
    if (!(p = ll_ptr(parts + 0x54, 0x50)) || LL_READ32(p) != 0x00875818u) return 0;
    if (!(c = ll_ptr(p + 0x30, 0x1A8)) || !(d = ll_ptr(c + 0x1A4, 0x924)) || LL_READ32(d) != 0x008829B0u) return 0;
    if (!(now = LL_READ32(d + 0x164))) return 0;
    for (k = 0; k < 4; k++)
        if (LL_READ32(d + 0x914 + 4 * k) == now) return k + 1;
    return 0;
}

/* Eyes and faces with several pictures ("series" in fighter.json): the model keeps a list of them at + 0x8A0, an entry
 * is the next entry and the picture, there + 0x28 = the number shown now and + 0x2C = how many there are (12 at most).
 * Both eyes have had the same number in every saved moment, so the first entry speaks for all. */
static uint32_t ll_picture(uint32_t m)
{
    uint32_t p, c, n;
    if (!(p = ll_model(m)) || !ll_ok(p, 0x8B0) || LL_READ32(p) != 0x008829B0u) return 0;
    if (!(c = ll_ptr(p + 0x8A0, 8)) || !(c = ll_ptr(c + 4, 0x30)) || LL_READ32(c) != 0x00882B18u) return 0;
    n = LL_READ32(c + 0x28);
    return n < LL_READ32(c + 0x2C) && n < 16u ? n : 0;
}

static int ll_unit_read(uint32_t e, ll_unit* o, float (*bone)[12])
{
    uint32_t h, m, parts, place, act, i, model, player, track, head, pack, list, count, k;
    if (LL_READ32(e) != 0x00876538u) return 0;
    if (!(h = ll_ptr(e + 0x58, 0xC0)) || LL_READ32(h) != 0x00875198u) return 0;
    if (!(m = ll_ptr(h + 0x3C, 0x340)) || LL_READ32(m) != 0x00873128u) return 0;
    if (!(parts = ll_ptr(e + 0x14, 0x68)) || !(place = ll_ptr(parts, 0x120)) || !(act = ll_ptr(parts + 0xC, 0x40)))
        return 0;
    if (LL_READ32(place) != 0x008753B8u || LL_READ32(act) != 0x00874EB8u) return 0;
    o->unit = (int32_t)LL_READ32(h + 0x18);
    o->team = (int32_t)LL_READ32(h + 0x14);
    o->chr = (int32_t)LL_READ32(act + 0x28);
    o->health = ll_f(h + 0x90);
    o->object = h;
    o->look = ll_too_close(m) | ll_blink(parts) | ((uint32_t)LL_COLOUR_SET(o->chr) & 255u) << 16 |
              ll_other_set(parts) << 24 | ll_picture(m) << 28;
    o->form = LL_READ32(m + 0x298);
    o->slot = LL_READ32(m + 0x29C);
    o->on = LL_READ32(m + 4) != 0 && LL_READ32(m + 8) != 0;
    for (k = 0; k < 3; k++) {
        o->pos[k] = ll_f(place + 0x70 + 4 * k);
        o->rot[k] = ll_f(place + 0xA0 + 4 * k);
    }
    o->motion = -1;
    if ((model = ll_model(m)) && (player = ll_ptr(model + 0x1C, 0x1C)) && (track = ll_ptr(player + 0x18, 0x40)) &&
        (head = ll_ptr(track, 0x54)) && (pack = ll_ptr(m + 0x254, 8))) {
        list = LL_READ32(pack);
        count = LL_READ32(pack + 4);
        if (head >= list && (head - list) % 0x54u == 0 && (head - list) / 0x54u < count)
            o->motion = (int32_t)((head - list) / 0x54u);
        o->motions = (int32_t)count;
        {
            const uint32_t x = ll_ptr(model + 0x10, 0x118);
            o->model = model;
            o->set = x ? LL_READ32(x + 0x114) : 2;
        }
        /* also of an invisible fighter: what hangs on his body goes on with him */
        if (bone) o->bones = ll_bones_read(model, o->set, bone);
        o->time = ll_f(track + 4);
        o->step = ll_f(track + 0xC);
        o->length = ll_f(head + 0x1C);
        o->ended = LL_READ32(track + 0x38) & 1u;
    }
    return 1;
}

/* Colour files ("ce_NN"): "MDET", u32 number of groups, their offsets; a group = "FRED", u32 length in 1/60 s, .. (0x18
 * bytes), "CIED", u32 size 12, u32 1 = repeats, 0 = stays at its end, f32 speed, i32 target, then records: tag, u32
 * size, u32 frame, distances to the one before and after, floats at +0x14. "AJCR" = r, g, b times the picture; "SPCL" =
 * shine power, strength; "RMLT" = rim. Straight lines between the records of one tag; before its first record a tag
 * does not count. What runs now: motion object + 0x314 = array of players, + 0x318 = how many (low bits); a player
 * (class word 0x008841C0) has its group at + 0xC and its time at + 0x428. */
static int ll_records(uint32_t g, uint32_t tag, float t, int n, float* o)
{
    uint32_t i = 0x2Cu, a0 = 0;
    float v0[4];
    int k, got = 0;
    while (i < 0x200u && ll_ok(g + i, 0x24)) {
        const uint32_t w = LL_READ32(g + i), z = LL_READ32(g + i + 4);
        if ((w != 0x414A4352u && w != 0x5350434Cu && w != 0x524D4C54u) || z < 4u || z > 0x40u) break;
        if (w == tag && z == 4u * n) {
            const uint32_t a = LL_READ32(g + i + 8);
            float v[4];
            for (k = 0; k < n; k++) v[k] = ll_f(g + i + 0x14 + 4 * k);
            if ((float)a > t) {
                if (got && a > a0) {
                    const float q = (t - (float)a0) / (float)(a - a0);
                    for (k = 0; k < n; k++) o[k] = v0[k] + (v[k] - v0[k]) * q;
                }
                return got;
            }
            a0 = a;
            memcpy(v0, v, 4 * n);
            memcpy(o, v, 4 * n);
            got = 1;
        }
        i += 0x14u + z;
    }
    return got;
}

/* The light a fighter's model carries (func_0030983C sets it, func_00309160 turns it): +0x924 its bone, +0x930 red,
 * green, blue, a factor (1 so far), +0x940 strength, +0x944 and +0x948 its angles; bit 4 of +0x808 = on, else black.
 * Bit 8 = drawn in one flat colour for now (it can blink, 8 calls each way); the light's values stay as they are
 * meanwhile. */
static float ll_own[LL_UNITS][8];

static void ll_own_light(uint32_t model, float* o)
{
    uint32_t i, bits;
    memset(o, 0, sizeof ll_own[0]);
    if (!model || !ll_ok(model, 0x950) || LL_READ32(model) != 0x008829B0u) return;
    bits = LL_READ32(model + 0x808);
    if (bits & 4u && LL_READ32(model + 0x924) != 0x30u) return;
    for (i = 0; i < 3 && bits & 4u; i++) o[i] = ll_f(model + 0x930 + 4 * i) * ll_f(model + 0x93C) * ll_f(model + 0x940);
    o[3] = 1.0f;
    o[4] = ll_f(model + 0x944);
    o[5] = ll_f(model + 0x948);
}

static ll_colour ll_col[6][LL_COLOURS];
static int32_t ll_col_count[6];

static void ll_colours(uint32_t m, int slot, float* glow)
{
    const uint32_t v = m ? LL_READ32(m + 0x314) : 0, many = m ? LL_READ32(m + 0x318) & 0xFFFFu : 0;
    uint32_t i;
    int n = 0;
    for (i = 0; v && i < many && i < 16u && n < LL_COLOURS && ll_ok(v + 4 * i, 4); i++) {
        const uint32_t p = LL_READ32(v + 4 * i),
                       g = p && ll_ok(p, 0x430) && LL_READ32(p) == 0x008841C0u ? LL_READ32(p + 0xC) : 0;
        float t, s[2];
        ll_colour* q = &ll_col[slot][n];
        if (!g || !ll_ok(g, 0x40) || LL_READ32(g) != 0x46524544u || LL_READ32(g + 0x18) != 0x43494544u) continue;
        t = ll_f(p + 0x428);
        memset(q, 0, sizeof *q);
        q->target = (int32_t)LL_READ32(g + 0x28);
        if (ll_records(g, 0x414A4352u, t, 3, q->tint)) q->has |= 1u;
        if (ll_records(g, 0x5350434Cu, t, 2, s)) {
            q->has |= 2u;
            q->power = s[0];
            q->gloss = s[1];
        }
        if (ll_records(g, 0x524D4C54u, t, 4, q->rim)) q->has |= 4u;
        if (q->target == -1 && (q->has & 4u)) memcpy(glow, q->rim, 16);
        if (q->has) n++;
    }
    ll_col_count[slot] = n;
}

/* The battle object holds what the coming or running fight was made with, in every mode; the story's battles write only
 * this one, not the lists the menus fill. Filled some seconds before the loading screen. +0xC = the stage; six fighters
 * of 0x94 bytes from +0x60, two teams by turns, Supports last: the first half word = the character, 0xFFFF = nobody. A
 * place that a battle from the menus leaves empty still holds an old character here (ll_absent). */
static uint32_t ll_battle(void) { return ll_ptr(0x0095158Cu, 0x60 + 0x94 * 6); }

static int32_t ll_stage(void)
{
    const uint32_t b = ll_battle();
    return b ? (int32_t)LL_READ32(b + 0xC) : -1;
}

/* The game's loader takes mapNN_2p instead of mapNN for a battle with + 0x18 = 1 (two players at one console), of the
 * kind (+4) 2, and of the kind 3 with bit 2 of + 0x2C (func_00428B0C). Known before the loading screen. */
static uint32_t ll_small_stage(void)
{
    const uint32_t b = ll_battle(), kind = b ? LL_READ32(b + 4) : 0;
    return b && (LL_READ32(b + 0x18) == 1u || kind == 2u || (kind == 3u && (LL_READ32(b + 0x2C) & 4u)));
}

/* as ll_ok, for the game's fixed places too */
static int ll_any(uint32_t a, uint32_t n) { return a >= 0x10000u && a < 0xF0000000u && !(a & 3u) && ll_there(a, n); }

static const uint8_t ll_from[6] = { 0, 2, 1, 3, 4, 5 }; /* the block has the first team's fighters first */

static uint32_t ll_coming(uint32_t battle, uint32_t i) { return LL_READ32(battle + 0x60 + 0x94 * ll_from[i]) >> 16; }

/* The places nobody has, bit i = place i of load_chr. The menus' own list says it: *(0x0095430C) + 0xC, 0x108 bytes per
 * kind of session (*(*(0x008CFBD4)) + 0xC), 0x2C per place: +4 = 2 nobody, +8 the character. It counts only when
 * everybody in it is in the battle object too. A story battle (battle object + 4 = 1) leaves the list of an older
 * fight there, whose people can be the same by chance: it has no say then. */
static uint32_t ll_absent(uint32_t battle)
{
    uint32_t at = LL_READ32(0x0095430Cu), o = LL_READ32(0x008CFBD4u), k, i, none = 0;
    if (LL_READ32(battle + 4) == 1u) return 0;
    if (!ll_any(o, 4) || !ll_any(o = LL_READ32(o), 0x10) || (k = LL_READ32(o + 0xC)) >= 8u ||
        !ll_any(at, 0xC + 0x108 * (k + 1)))
        return 0;
    for (i = 0; i < 6; i++) {
        const uint32_t e = at + 0xC + 0x108 * k + 0x2C * i;
        if (LL_READ32(e + 4) == 2u)
            none |= 1u << i;
        else if (LL_READ32(e + 8) != ll_coming(battle, i))
            return 0;
    }
    return none;
}

/* The loading screen: object at *(*(0x008D8D54)) + 0x94, class 0x00885450 or 0x008853C0; +0x10 = 1 while it is up,
 * +0x20 = 1 its end is asked for. What it loads: ll_battle. */
static void ll_loading(ll_block* b)
{
    uint32_t p = LL_READ32(0x008D8D54u), v, at, i, none;
    uint32_t chr[2] = { ~0u, ~0u };
    b->load_stage = -1;
    b->load_asked = 0;
    b->load_chr[0] = b->load_chr[1] = ~0u;
    b->load_colour = 0;
    if (!ll_any(p, 4) || !ll_any(p = LL_READ32(p), 0x98) || !ll_any(p = LL_READ32(p + 0x94), 0x28)) return;
    v = LL_READ32(p);
    if ((v != 0x00885450u && v != 0x008853C0u) || LL_READ32(p + 0x10) != 1u || !(at = ll_battle())) return;
    none = ll_absent(at);
    for (i = 0; i < 6; i++) {
        const uint32_t c = ll_coming(at, i);
        if (c >= 255u || none >> i & 1u) continue;
        chr[i >> 2] = (chr[i >> 2] & ~(255u << 8 * (i & 3u))) | c << 8 * (i & 3u);
        if (i < 4) b->load_colour |= ((uint32_t)LL_COLOUR_SET((int)c) & 255u) << 8 * i;
    }
    b->load_chr[0] = chr[0];
    b->load_chr[1] = chr[1];
    b->load_asked = LL_READ32(p + 0x20) == 1u;
    b->load_stage = ll_stage();
}

/* the screen fader under the bars: object at root + 0x50, class 0x00882D60: +4 = level 0..1, +0x38 = colour 0xRRGGBBAA
 */
static uint32_t ll_fade(uint32_t root)
{
    const uint32_t z = ll_ptr(root + 0x50, 0x3C);
    const float q = z && LL_READ32(z) == 0x00882D60u ? ll_f(z + 4) : 0.0f;
    uint32_t c;
    if (!(q > 0.0f && q <= 1.0f)) return 0;
    c = LL_READ32(z + 0x38);
    return (c & 0xFFFFFF00u) | (uint32_t)(q * (float)(c & 255u) + 0.5f);
}

/* the zoom blur of one view (each has its own, up to four): strength, from, over, 0; false = none now */
static int ll_zoom(uint32_t root, uint32_t view, float q[4])
{
    /* class 0x008845C0: +0x18 = 4 off, 5 going out, else on; +0xA0 strength */
    const uint32_t z = ll_ptr(root + 0x84 + 4 * view, 0xB0);
    q[0] = q[1] = q[2] = q[3] = 0.0f;
    if (!z || LL_READ32(z) != 0x008845C0u || LL_READ32(z + 0x18) == 4) return 0;
    /* +0xA8 = 0: put back to its first values at the end of a match (state still 5, strength 1), no blur */
    if (!(ll_f(z + 0xA0) > 0.001f && ll_f(z + 0xA0) <= 1.0f && ll_f(z + 0xA8) > 0.0f)) return 0;
    q[0] = ll_f(z + 0xA0);
    q[1] = ll_f(z + 0xA4);
    q[2] = ll_f(z + 0xA8);
    return 1;
}

/* fills the values of the fight; live_link_tick sets the magic, size, sequence and frame numbers, ll_loading the load_
 * ones */
static void ll_fill(ll_block* b, float (*bone)[LL_BONES][12]) /* bone may be 0 */
{
    uint32_t hub, root, cam = 0, k;
    int n = 0, moving = 0;
    b->fight = 0;
    b->units = 0;
    b->fade = 0;
    b->stage = -1;
    memset(b->glow, 0, sizeof b->glow);
    memset(ll_own, 0, sizeof ll_own); /* nothing stays of units that went away */
    hub = ll_ptr(0x00952154u, 0xD0);
    root = ll_ptr(0x00953584u, 0x90);
    if (!hub || !root || LL_READ32(hub) != 0x00876548u) return;
    cam = ll_ptr(root + 0x18, 0xD0);
    if (!cam) return;
    /* the slot holds the camera in use: class 0x00874DF8 follows the fighter, 0x00874CD0 takes over for the last hit of
     * a combo; others may exist, so any class of the game counts when its view is a real turning (rows of length 1) */
    k = LL_READ32(cam);
    if (k < 0x00800000u || k >= 0x00900000u) return;
    b->cam_class = k;
    for (k = 0; k < 3; k++) {
        const float x = ll_f(cam + 0x10 + 16 * k), y = ll_f(cam + 0x14 + 16 * k), z = ll_f(cam + 0x18 + 16 * k),
                    q = x * x + y * y + z * z;
        if (!(q > 0.98f && q < 1.02f)) return;
    }
    for (k = 0; k < 16 && n < LL_UNITS; k++) {
        const uint32_t w = LL_READ32(hub + 0x70 + 4 * k);
        if (!w) break;
        if (!ll_ok(w, 0x60)) return;
        memset(&b->u[n], 0, sizeof(ll_unit));
        if (ll_unit_read(w, &b->u[n], bone ? bone[n] : 0)) {
            moving += b->u[n].motion >= 0;
            ll_own_light(b->u[n].model, ll_own[n]);
            if (n < 6) {
                const uint32_t h = ll_ptr(w + 0x58, 0xC0), m = h ? ll_ptr(h + 0x3C, 0x340) : 0;
                ll_colours(m, n, b->glow[n]);
            }
            n++;
        }
    }
    for (k = 0; k < 16; k++) b->view[k] = ll_f(cam + 0x10 + 4 * k);
    for (k = 0; k < 4; k++) b->eye[k] = ll_f(cam + 0x90 + 4 * k);
    {
        float q[4];
        b->zoom_blur = 0;
        if (ll_zoom(root, 0, q)) {
            b->zoom_blur = q[0];
            b->zoom_from = q[1];
            b->zoom_over = q[2];
        }
    }
    b->fade = ll_fade(root);
    b->fov_h = ll_f(cam + 0xC8);
    b->stage = ll_stage();
    b->units = n;
    b->fight = n >= 2 && moving >= 2; /* at the end of a fight the motions go first, the objects about 1.6 s later */
}

/* the fighter a piece of memory belongs to: the entity object closest below it (its parts follow within 0x13000 bytes).
 * A shot lies in a store that follows another fighter's entity; it has the number of the one who fired it at + 4, and
 * each entity its own number at + 4 */
static uint32_t ll_owner(const ll_full* f, uint32_t at, int shot)
{
    const uint32_t hub = ll_ptr(0x00952154u, 0xD0);
    uint32_t k, best = 0x13000u, who = 0;
    int i;
    if (!hub) return 0;
    if (shot && ll_ok(at, 8) && LL_READ32(at + 4) < 16u) {
        const uint32_t n = LL_READ32(at + 4), w = LL_READ32(hub + 0x70 + 4 * n);
        if (w && ll_ok(w, 0x60) && LL_READ32(w + 4) == n) {
            const uint32_t h = LL_READ32(w + 0x58);
            for (i = 0; i < f->b.units; i++)
                if (f->b.u[i].object == h) return (uint32_t)i + 1u;
        }
    }
    for (k = 0; k < 16; k++) {
        const uint32_t w = LL_READ32(hub + 0x70 + 4 * k);
        uint32_t h;
        if (!w || !ll_ok(w, 0x60)) break;
        if (at < w || at - w >= best) continue;
        best = at - w;
        who = 0;
        h = LL_READ32(w + 0x58);
        for (i = 0; i < f->b.units; i++)
            if (f->b.u[i].object == h) who = (uint32_t)i + 1u;
    }
    return who;
}

/* The running parts of one layer: first at + 0x1C of its slot, next at + 4. + 0x14 of a part = its place among the 0x48
 * bytes a part from slot + 0x30, whose word 16 is the picture's key: + 0x35 = how many more cells to choose from by
 * chance.
 * + 0x180 the first picture, + 0x188 how many; a picture's + 0xB0 has columns + 0xB0, column + 0xC0 and row + 0xC4 */
static void ll_picks(ll_full* f, uint32_t id, uint32_t layer, uint32_t slot)
{
    uint32_t p = LL_READ32(slot + 0x1C), i;
    for (i = 0; i < 64 && f->pick_count < LL_PICKS && ll_ok(p, 0x1C0); i++, p = LL_READ32(p + 4)) {
        const uint32_t at = LL_READ32(p + 0x14), part = (at - slot - 0x30) / 0x48;
        uint32_t key, pic, cell;
        if (LL_READ32(p + 0x188) != 1u || at < slot + 0x30 || part > 63 || !ll_ok(at, 0x48)) continue;
        if (!(key = ll_ptr(at + 0x40, 0x38)) || !(LL_READ32(key + 0x34) >> 16 & 0xFFu)) continue;
        if (!(pic = ll_ptr(p + 0x180, 0xB4)) || !(pic = ll_ptr(pic + 0xB0, 0xC8))) continue;
        cell = LL_READ32(pic + 0xC4) * LL_READ32(pic + 0xB0) + LL_READ32(pic + 0xC0);
        if (cell > 255) continue;
        f->pick[f->pick_count].id = id;
        f->pick[f->pick_count].layer = (uint8_t)layer;
        f->pick[f->pick_count].part = (uint8_t)part;
        f->pick[f->pick_count].cell = (uint8_t)cell;
        f->pick[f->pick_count++].columns = (uint8_t)(LL_READ32(pic + 0xB0) < 255u ? LL_READ32(pic + 0xB0) : 255u);
    }
}

/* running effects: *(*(0x0095B1E0)) = 128 records of 0x310 bytes, in use when +4 (the effect file) is not 0 */
static void ll_effects(ll_full* f)
{
    const uint32_t hub = ll_ptr(0x0095B1E0u, 4), at = hub ? ll_ptr(hub, 128 * 0x310) : 0,
                   views = ll_ptr(0x00953584u, 0x4C), two = views && LL_READ32(views + 0x48) == 2u;
    static uint32_t most_layers = 0; /* the limit is said once, and again only when it is passed by more */
    uint32_t i, k, n = 0, info;
    f->fx_count = f->pick_count = f->more_count = 0;
    if (!at) return;
    for (i = 0; i < 128; i++) {
        const uint32_t e = at + 0x310 * i;
        uint32_t slot, open = 0, first;
        const uint32_t m =
            n < LL_FX ? n : n - LL_FX; /* the first LL_FX have their old places, the rest is at the end */
        ll_fx* o = n < LL_FX ? &f->fx[m] : &f->more_fx[m];
        uint32_t *layers = n < LL_FX ? &f->fx_layers[m] : &f->more_layers[m],
                 *closing = n < LL_FX ? &f->fx_closing[m] : &f->more_closing[m];
        float* places = n < LL_FX ? f->fx_places[m] : f->more_places[m];
        uint8_t* begins = n < LL_FX ? f->fx_late[m] : f->more_late[m];
        if (!LL_READ32(e + 4) || LL_READ32(e) != 0x00884488u || !(info = ll_ptr(e + 0xB8, 0x58))) continue;
        o->id = LL_READ32(e + 0xB0);
        o->began = LL_READ32(e + 0x1C);
        o->flags = (LL_READ32(e + 0x14) & 0xFFu) | (LL_READ32(e + 0xE8) == 0x00891C28u ? 0x100u : 0u) |
                   (views && LL_READ32(e + 0x88) != LL_READ32(views + 0x20) ? 0x200u : 0u) |
                   (two && LL_READ32(e + 0x88) != LL_READ32(views + 0x2C) ? 0x400u : 0u) |
                   (LL_READ32(e + 0x5C) ? 0u : 0x800u);
        first = LL_READ32(e + 0xE4);
        o->flags |= (first < 0xFFFFu ? first : 0xFFFFu) << 16;
        /* the running layers: a list from +0x98, next at +4, state at +0x10 (1 runs, 5 running out), the layer in the
         * effect file at +0x2C (its number: third byte of the word at +8). Layers of one number can run twice */
        *layers = *closing = 0;
        memset(begins, 254, sizeof f->fx_late[0]);
        for (k = 0, slot = LL_READ32(e + 0x98); slot && k < 32 && ll_ok(slot, 0x30); k++, slot = LL_READ32(slot + 4)) {
            const uint32_t l = ll_ptr(slot + 0x2C, 0xC), bit = l ? 1u << (LL_READ32(l + 8) >> 8 & 31u) : 0u;
            if (LL_READ32(slot + 0x10) != 5u) open |= bit;
            *layers |= bit;
            if (l) {
                /* + 0x14 of the slot = the layer's own clock, one step (effect + 0x94) ahead of the effect's when both
                 * began together; of two with one number the first that began counts */
                const uint32_t number = LL_READ32(l + 8) >> 8 & 31u;
                const float own = ll_f(slot + 0x14), late = ll_f(e + 0x90) + ll_f(e + 0x94) - own + 0.5f;
                const uint8_t v = !(own > 0.0f) ? 254u : late < 1.0f ? 0u : late < 254.0f ? (uint8_t)late : 255u;
                if (begins[number] == 254u || (v != 254u && v < begins[number])) begins[number] = v;
            }
            if (l) ll_picks(f, o->id, LL_READ32(l + 8) >> 8 & 31u, slot);
        }
        if (slot && k == 32) {
            while (slot && k < 256 && ll_ok(slot, 0x30)) k++, slot = LL_READ32(slot + 4);
            if (k > most_layers)
                fprintf(stderr, "[livelink] an effect runs %u layers, 32 are passed on\n", most_layers = k);
        }
        *closing = *layers & ~open;
        o->owner = ll_owner(f, LL_READ32(e + 0xEC), LL_READ32(e + 0xE8) == 0x00891C28u);
        for (k = 0; k < 32; k++) o->name[k] = (char)(LL_READ32(info + 0x38 + (k & ~3u)) >> (24 - 8 * (k & 3u)));
        for (k = 0; k < 3; k++) {
            o->tint[k] = ll_f(e + 0x70 + 4 * k);
            o->pos[k] = ll_f(e + (LL_READ32(e + 0x5C) ? 0x50 : 0x30) + 4 * k);
            o->dir[k] = ll_f(e + 0x60 + 4 * k);
            places[k] = ll_f(e + 0x30 + 4 * k);
            /* all three are 0 when the effect has no second place */
            places[3 + k] =
                ll_f(e + (LL_READ32(e + 0x40) | LL_READ32(e + 0x44) | LL_READ32(e + 0x48) ? 0x40 : 0x30) + 4 * k);
        }
        o->size = ll_f(e + 0x84);
        o->roll = ll_f(e + 0x80);
        o->time = ll_f(e + 0x90);
        n++;
    }
    f->fx_count = (int32_t)(n < LL_FX ? n : LL_FX);
    f->more_count = (int32_t)n - f->fx_count;
}

/* the game's own name number: h = 1, then h = (h + letter) * 0x89 */
static uint32_t ll_name(uint32_t text)
{
    uint32_t h = 1, i;
    if (!ll_ok(text & ~3u, 64)) return 0;
    for (i = 0; i < 60; i++) {
        const uint32_t a = text + i, c = LL_READ32(a & ~3u) >> (24 - 8 * (a & 3u)) & 255u;
        if (!c) return h;
        h = (h + c) * 0x89u;
    }
    return 0;
}

/* Breakable pieces: a node of a stage model (0x50 bytes: +0x0C bit 0x80 = not drawn, +0x1C = its piece data). The nodes
 * are looked up once per fight and again (at most once in 60 calls) when one is no longer the same; every other call
 * reads two words per piece, and only while the node lists they lie in are still memory. */
static uint32_t ll_pieces_from = 0; /* the stage object they belong to; 0 = the next fight looks them up again */

static void ll_pieces(ll_full* f)
{
    static uint32_t node[LL_PIECES], data[LL_PIECES], name[LL_PIECES], wait = 0;
    static uint32_t list[256], size[256]; /* the node lists with pieces */
    static int n = 0, lists = 0;
    uint32_t hid[LL_PIECES / 32], g = 0, p = LL_READ32(0x0095C820u), k, i;
    int j, ok, tries;
    f->piece_count = 0;
    if (ll_ok(p, 0x1D8) && (p = ll_ptr(p + 0x1D4, 0x14)) && (p = ll_ptr(p + 0x10, 0x18))) g = ll_ptr(p + 0x14, 0x84);
    if (!g) return;
    if (ll_pieces_from != g) wait = 0;
    if (wait) wait--;
    for (tries = 0; tries < 2; tries++) {
        memset(hid, 0, sizeof hid);
        ok = ll_pieces_from == g;
        for (j = 0; j < lists && ok; j++) ok = ll_ok(list[j], size[j]);
        for (j = 0; j < n && ok; j++) {
            ok = LL_READ32(node[j] + 0x1C) == data[j];
            hid[j >> 5] |= (LL_READ32(node[j] + 0x0C) >> 7 & 1u) << (j & 31);
        }
        if (ok && (n || wait)) break;
        if (wait) return;
        wait = 60;
        ll_pieces_from = g;
        n = lists = 0;
        for (k = 0; k < 2; k++) {
            uint32_t m = ll_ptr(g + 0x70 + 0x10 * k, 0xA64), left = 4000;
            for (m = m ? LL_READ32(m + 0xA60) : 0; ll_ok(m, 0xD8) && left--; m = LL_READ32(m + 0x3C)) {
                const uint32_t at = LL_READ32(m + 0x28), all = LL_READ32(m + 0x2C), some = LL_READ32(m + 0xD4);
                if (LL_READ32(m) != 0x008835B8u || !some || some > 2000u || all > 4000u || !ll_ok(at, 0x50 * all) ||
                    lists == 256)
                    continue;
                j = n;
                for (i = 0; i < all && n < LL_PIECES; i++) {
                    const uint32_t x = LL_READ32(at + 0x50 * i + 0x1C);
                    uint32_t r;
                    if (!ll_ok(x, 0x54) || LL_READ32(x) != m || LL_READ32(x + 0x50) != ~0u ||
                        !(r = ll_ptr(x + 0x28, 8)) || LL_READ32(r) - 1u > 2u)
                        continue;
                    node[n] = at + 0x50 * i;
                    data[n] = x;
                    name[n++] = ll_name(LL_READ32(r + 4));
                }
                if (n > j) {
                    list[lists] = at;
                    size[lists++] = 0x50 * all;
                }
            }
        }
    }
    if (tries == 2) return;
    memcpy(f->piece_hidden, hid, sizeof hid);
    memcpy(f->piece_name, name, 4 * (size_t)n);
    f->piece_count = n;
}

/* Stage 11: behind each of its 24 doors stands a screen, seen once the door is broken. The game deals 38 pictures out
 * by chance in every match and keeps them in a list of records, 0x14 bytes each, whose first word is the picture's
 * number from 0. Every other stage has no such list. */
static void ll_screens(ll_full* f)
{
    uint32_t p = LL_READ32(0x0095C820u), i;
    memset(f->screen, 0, sizeof f->screen);
    if (!ll_ok(p, 0x1D8) || !(p = ll_ptr(p + 0x1D4, 0x2C)) || !(p = ll_ptr(p + 0x28, 0x38)) ||
        !(p = ll_ptr(p + 0x34, 0x18 + 0x14 * LL_SCREENS)) || LL_READ32(p) != 0x008737C0u)
        return;
    for (i = 0; i < LL_SCREENS; i++) {
        const uint32_t n = LL_READ32(p + 0x18 + 0x14 * i);
        if (n < 38u) f->screen[i] = (uint8_t)(n + 1u);
    }
}

/* the header of the running motion (class 0x00887300): +8 = where its file name starts */
static void ll_scene_motions(ll_full* f)
{
    int32_t n;
    uint32_t k;
    memset(f->scene_motion, 0, sizeof f->scene_motion);
    for (n = 0; n < f->b.units && n < LL_UNITS; n++) {
        const uint32_t h = f->b.u[n].motion < 0 && ll_ok(f->b.u[n].object, 0xC0) ? f->b.u[n].object : 0,
                       m = h ? ll_ptr(h + 0x3C, 0x340) : 0;
        uint32_t model, player, track, head, name;
        if (!m) continue;
        if (!(model = ll_model(m)) || !(player = ll_ptr(model + 0x1C, 0x1C)) ||
            !(track = ll_ptr(player + 0x18, 0x40)) || !(head = ll_ptr(track, 0x54)))
            continue;
        if (LL_READ32(head) != 0x00887300u || !(name = ll_ptr(head + 8, 48))) continue;
        for (k = 0; k < 44; k += 4) {
            const uint32_t w = LL_READ32(name + k);
            f->scene_motion[n][k] = (char)(w >> 24);
            f->scene_motion[n][k + 1] = (char)(w >> 16);
            f->scene_motion[n][k + 2] = (char)(w >> 8);
            f->scene_motion[n][k + 3] = (char)w;
        }
    }
}

/* model + 0xBB0 = its scene: +0x24 first node, +0x2C how many, 0x50 bytes each; node + 0x0C: 0x200 shown now, 0x40 and
 * 0x80 switched on and off by the form */
static void ll_shown(ll_full* f)
{
    int32_t n;
    uint32_t i;
    memset(f->nodes, 0, sizeof f->nodes);
    memset(f->shown, 0, sizeof f->shown);
    for (n = 0; n < f->b.units && n < LL_UNITS; n++) {
        const uint32_t s = f->b.u[n].on && ll_ok(f->b.u[n].model, 0xBB4) ? ll_ptr(f->b.u[n].model + 0xBB0, 0x30) : 0;
        uint32_t at, count;
        if (!s || !(count = LL_READ32(s + 0x2C)) || count > 128 || !(at = ll_ptr(s + 0x24, 0x50 * count))) continue;
        for (i = 0; i < count; i++) {
            const uint32_t v = LL_READ32(at + 0x50 * i + 0xC);
            if (!(v & 0x80u) && (v & 0x240u)) f->shown[n][i >> 5] |= 1u << (i & 31u);
        }
        f->nodes[n] = count;
    }
}

/* The game's table of all live models: entries of 0x240 bytes, a model's address in each, its place at - 0x20. No fixed
 * pointer leads to it and it moves with the build and the kind of match, so the entry that holds a fighter's own model
 * is looked for, 64 KB a frame, and kept: the others lie around it. */
static int ll_model_entry(const ll_block* b, uint32_t e, int found)
{
    uint32_t m, i;
    if (!ll_ok(e - 0x20, 0x24) || (m = LL_READ32(e)) < 0x10000u) return 0;
    for (i = 0; (int)i < b->units; i++)
        if (b->u[i].model == m) {
            if (found) return 1; /* a hit can throw him further than that in one picture */
            const float x = ll_f(e - 0x20) - b->u[i].pos[0], z = ll_f(e - 0x18) - b->u[i].pos[2];
            return x * x + z * z < 1.0f;
        }
    return 0;
}

static uint32_t ll_model_table(const ll_block* b)
{
    static uint32_t at = 0, look = 0;
    static const uint32_t known[2] = { 0x1A19ED60u, 0x1A2DCCC0u };
    uint32_t i, k;
    if (at)
        for (i = 0; i < 25; i++)
            if (ll_model_entry(b, at + 0x240u * 12u - 0x240u * i, 1)) return at;
    for (k = 0; k < 2; k++)
        for (i = 0; i < 12; i++)
            if (ll_model_entry(b, known[k] - 0x240u * i, 0)) return at = known[k];
    for (i = 0; i < 0x10000u; i += 0x1000u, look = (look + 0x1000u) & 0x007FFFFFu) {
        const uint32_t p = 0x1A000000u + look;
        if (ll_ok(p, 0x1000))
            for (k = 0x20; k < 0x1000u; k += 16)
                if (ll_model_entry(b, p + k, 0)) return at = p + k;
    }
    return at = 0;
}

/* The object of the stage that runs now: *(*0x0095B504 + 0x11C0). 0 = none yet */
static uint32_t ll_stage_object(void)
{
    const uint32_t server = ll_ptr(0x0095B504u, 0x11C4);
    return server ? ll_ptr(server + 0x11C0u, 0x4994) : 0;
}

/* The stage's models that a hit sets off: *(stage + at), at = 0x4990 the rocks (class 0x883910), 0x4984 the breaking
 * parts of the stage (class 0x883E00). Its word + 8 is the list of those that run now: + 4 the first node, + 0xC how
 * many; a node = before, next, slot (0 at both ends). A slot (class 0x883958, 0x883E48) has its name at + 0x14,
 * settings + 0x58, plays + 0x64, kind + 0x74, shown + 0x7C, matrix + 0x80, frame + 0xDC. The kind is the place in the
 * stage's own table of these models, and only two stages have a wall's light first among the rocks: rocks have "knock"
 * in their name. Where the slots lie depends on how many the stage has. */
static int ll_set_off(uint32_t at, uint32_t kind, uint32_t slot, const char* word, ll_rock* out, int most)
{
    uint32_t m = ll_stage_object(), i, j, a, node;
    int n = 0;
    if (!m || !(m = ll_ptr(m + at, 0x10)) || LL_READ32(m) != kind || !(m = ll_ptr(m + 8u, 0x10))) return 0;
    for (i = 0, node = LL_READ32(m + 4u); i < 64 && n < most && ll_ok(node, 12); i++, node = LL_READ32(node + 4u)) {
        ll_rock* r = &out[n];
        a = LL_READ32(node + 8u);
        if (!ll_ok(a, 0x110) || LL_READ32(a) != slot) return n;
        /* the pillars of light that stage 07 sets off with its second sky run without the word at + 0x64 */
        if (!LL_READ32(a + 0x7C)) continue;
        if (!LL_READ32(a + 0x64) && LL_READ32(a + 0x14) != 0x6C696768u /* "ligh" */) continue;
        for (j = 0; j < 5; j++) {
            const uint32_t w = LL_READ32(a + 0x14 + 4 * j);
            r->name[4 * j] = (char)(w >> 24);
            r->name[4 * j + 1] = (char)(w >> 16);
            r->name[4 * j + 2] = (char)(w >> 8);
            r->name[4 * j + 3] = (char)w;
        }
        r->name[19] = 0;
        if (word && !strstr(r->name, word) && strcmp(r->name, "lightwall")) continue;
        for (j = 0; j < 12; j++) r->place[j] = ll_f(a + 0x80 + 16 * (j / 3) + 4 * (j % 3));
        /* + 0xC8 = how solid it is, only kept up when its settings say that it fades: + 0x24 bit 2, and not bit 0 =
         * stays for good. + 0x64 is not for the parts: the effect that starts with them (+ 0x60) stands there, and
         * their own files hold the same place already */
        r->gone = 0.0f;
        if ((j = ll_ptr(a + 0x58u, 0x70))) {
            if ((LL_READ32(j + 0x24u) & 5u) == 4u) {
                const float solid = ll_f(a + 0xC8u);
                if (solid >= 0.0f && solid < 1.0f) r->gone = 1.0f - solid;
            }
        }
        r->kind = LL_READ32(a + 0x74);
        r->frame = ll_f(a + 0xDC);
        n++;
    }
    return n;
}

static void ll_rocks(ll_full* f)
{
    /* the value VARIABLEVALUE00 of the stage's own model: *(*(*(model + 0x38) + 4) + 0xC), the first of four */
    uint32_t p = LL_READ32(0x0095C820u);
    f->second_sky = 0.0f;
    if (ll_ok(p, 0x1D8) && (p = ll_ptr(p + 0x1D4, 0x14)) && (p = ll_ptr(p + 0x10, 0x18)) &&
        (p = ll_ptr(p + 0x14, 0x84)) && (p = ll_ptr(p + 0x70, 0x3C)) && LL_READ32(p) == 0x883470u &&
        (p = ll_ptr(p + 0x38, 8)) && (p = ll_ptr(p + 4, 0x10)) && (p = ll_ptr(p + 0xC, 0x10))) {
        const float share = ll_f(p);
        if (share > 0.0f && share <= 1.0f) f->second_sky = share;
    }
    f->rock_count = ll_set_off(0x4990u, 0x883910u, 0x883958u, "knock", f->rock, LL_ROCKS);
    f->break_count = ll_set_off(0x4984u, 0x883E00u, 0x883E48u, NULL, f->breaks, LL_BREAKS);
}

/* The stage's files as models: *(*(*(*0x0095C820 + 0x1D4) + 0x10) + 0x14), from + 0x70 on, 0 = the stage has none
 * there. One is the model itself (class 0x883470) or holds it at + 0x6B0 (class 0x883BF0). Model + 0x1C = what plays
 * its motion (class 0x8872F0), + 0x14 of that the running one: the motion (+ 0x1C how long one round is), then the step
 * it is at */
static void ll_clocks(ll_full* f)
{
    uint32_t p = LL_READ32(0x0095C820u), i, m, a;
    int n = 0;
    memset(f->clocks, 0, sizeof f->clocks);
    if (!ll_ok(p, 0x1D8) || !(p = ll_ptr(p + 0x1D4, 0x14)) || !(p = ll_ptr(p + 0x10, 0x18)) ||
        !(p = ll_ptr(p + 0x14, 0x84)))
        return;
    for (i = 0x70; i <= 0x80u && n < LL_CLOCKS; i += 4) {
        if (!(m = ll_ptr(p + i, 0x20))) continue;
        if (LL_READ32(m) == 0x883BF0u && (!ll_ok(m, 0x6B4) || !(m = ll_ptr(m + 0x6B0u, 0x20)))) continue;
        if (!(m = ll_ptr(m + 0x1C, 0x18)) || LL_READ32(m) != 0x8872F0u || !(m = ll_ptr(m + 0x14, 8)) ||
            !(a = ll_ptr(m, 0x20)))
            continue;
        f->clocks[n][0] = ll_f(a + 0x1C);
        f->clocks[n][1] = ll_f(m + 4);
        if (f->clocks[n][0] >= 1.0f && f->clocks[n][0] < 1e6f && f->clocks[n][1] >= 0.0f) n++;
    }
    if (n < LL_CLOCKS) f->clocks[n][0] = f->clocks[n][1] = 0.0f;
}

/* A model of the same class as the fighters that is none of theirs is a thing they brought: Kusuo's rocks, a
 * helicopter, a missile (the second model of the fighter's files, moved by motions of its own) */
static int ll_is_prop(const ll_block* b, uint32_t m)
{
    const uint32_t kind = LL_READ32(m);
    int i;
    if (kind == 0x008842B0u) return 1; /* a model of a scene */
    if (kind != 0x008829B0u) return 0;
    for (i = 0; i < b->units; i++)
        if (b->u[i].model == m) return 0;
    return 1;
}

static void ll_props(ll_full* f)
{
    const uint32_t t = ll_model_table(&f->b);
    uint32_t i, k, j;
    f->prop_count = 0;
    if (!t) return;
    for (i = 0; i < 41 && f->prop_count < LL_PROPS; i++) {
        const uint32_t e = t + 0x240u * 20u - 0x240u * i, m = ll_ok(e, 4) ? LL_READ32(e) : 0;
        ll_prop* o = &f->prop[f->prop_count];
        uint32_t x, player, track, head, text;
        static const uint8_t from[12] = { 0, 4, 8, 16, 20, 24, 32, 36, 40, 48, 52, 56 };
        if (m < 0x10000u || m == ~0u || !ll_ok(m, 0x48) || !ll_is_prop(&f->b, m)) continue;
        /* + 0x44 = number of the last picture it was drawn in, 0x0095ADD8 = the picture now: equal while it
         * is out; a model whose scene is over stays in the table and falls behind */
        if (LL_READ32(0x0095ADD8u) != LL_READ32(m + 0x44)) continue;
        memset(o, 0, sizeof *o);
        o->model = m;
        if (!(player = ll_ptr(m + 0x1C, 0x1C)) || !(track = ll_ptr(player + 0x18, 0x40)) ||
            !(head = ll_ptr(track, 0x54)) || !(text = ll_ptr(head + 8, 48)))
            continue;
        o->time = ll_f(track + 4);
        o->length = ll_f(head + 0x1C);
        for (k = 0; k < 47; k++) {
            const uint32_t a = text + k;
            if (!(o->motion[k] = (char)(LL_READ32(a & ~3u) >> (24 - 8 * (a & 3u))))) break;
        }
        if (!(x = ll_ptr(m + 0x10, 0x118))) continue;
        for (j = 0; j < 12; j++) o->place[j] = ll_f(x + 0x30 + from[j]);
        o->bones = ll_bones_read(m, LL_READ32(x + 0x114), f->prop_bone[f->prop_count]);
        f->prop_count++;
    }
}

/* What the scenes without a stage look like. The object that draws the stage (class 0x00884080, kept at *(0x0095AE24),
 * func_0034F254): +4 = 0x3f in a fight, 0 in a scene without a stage; stage 07 has 0x180 more, always. (The scene's own
 * +0x40 bit 0 is no sign: it changes with every picture and can stop at either value, and Arale's Ultimate takes it
 * away while the stage is in sight.)
 * The streaks: object at root + 0x70, +4 = drawn (0..1), records of 0x60 bytes from +0x50
 * (four rows, then the colour), +0xC40 = how many */
static void ll_backdrop(ll_full* f)
{
    const uint32_t root = ll_ptr(0x00953584u, 0x90), o = root ? ll_ptr(root + 0x70, 0xC44) : 0;
    const uint32_t drawer = ll_ptr(0x0095AE24u, 8);
    uint32_t n, i, k;
    f->streak_count = 0;
    f->no_stage = 0;
    f->back = 0;
    if (drawer && LL_READ32(drawer) == 0x00884080u) f->no_stage = !(LL_READ32(drawer + 4) & 0x3Fu);
    if (root && ll_ok(root + 0xD0, 4)) f->back = LL_READ32(root + 0xD0);
    f->exposure = ll_f(0x0096931Cu);
    f->glow_from = ll_f(0x00969318u);
    if (!o || LL_READ32(o) != 0x00882D30u || !(ll_f(o + 4) > 0.0f) || (n = LL_READ32(o + 0xC40)) > LL_STREAKS) return;
    for (i = 0; i < n; i++) {
        const uint32_t r = o + 0x50 + 0x60 * i;
        for (k = 0; k < 4; k++) {
            f->streak[i].x[k] = ll_f(r + 4 * k);
            f->streak[i].y[k] = ll_f(r + 0x10 + 4 * k);
            f->streak[i].at[k] = ll_f(r + 0x30 + 4 * k);
        }
        f->streak[i].color = LL_READ32(r + 0x40);
    }
    f->streak_count = (int32_t)n;
}

static ll_full* volatile ll_shared = 0;

static int ll_same(const ll_unit* a, const ll_block* b)
{
    int i;
    for (i = 0; i < b->units; i++)
        if (b->u[i].object == a->object && b->u[i].model == a->model) return 1;
    return 0;
}

/* JSP_LIVE_BONES=2: the frame before, whose sets are complete by now; now = the frame that has just been read */
static void ll_fill_late(ll_full* f)
{
    static ll_block prev, now;
    const uint32_t size = f->b.size, magic = f->b.magic, begin = f->b.seq_begin, end = f->b.seq_end;
    int i;
    memset(&now, 0, sizeof now);
    ll_fill(&now, 0);
    f->b = prev;
    f->b.size = size;
    f->b.magic = magic;
    f->b.seq_begin = begin;
    f->b.seq_end = end;
    if (!now.fight) {
        f->b.fight = 0;
        f->b.units = 0;
    }
    for (i = 0; i < f->b.units; i++) {
        ll_unit* u = &f->b.u[i];
        u->bones = ll_same(u, &now) ? ll_bones_read(u->model, u->set, f->bone[i]) : 0;
    }
    prev = now;
}

/* JSP_LIVE_BONES_CHECK=1: is a set still the one that was sent the frame before? */
static void ll_check(const ll_full* f)
{
    static ll_full sent;
    static float o[LL_BONES][12];
    static unsigned calls = 0, sets = 0, changed = 0;
    static float most = 0.0f;
    int i, j;
    for (i = 0; i < sent.b.units && f->b.fight; i++) {
        const ll_unit* u = &sent.b.u[i];
        int k, bad = 0;
        if (!u->bones || !ll_same(u, &f->b) || ll_bones_read(u->model, u->set, o) != u->bones) continue;
        for (j = 0; j < (int)u->bones; j++)
            for (k = 9; k < 12; k++) {
                float d = o[j][k] - sent.bone[i][j][k];
                if (d < 0) d = -d;
                if (d > 0.001f) bad = 1;
                if (d > most) most = d;
            }
        sets++;
        changed += bad;
    }
    sent = *f;
    if (++calls % 600 == 0) {
        fprintf(stderr, "[livelink] bones: %u of %u sets changed after they were sent, by %.3f at most\n", changed,
                sets, most);
        sets = changed = 0;
        most = 0.0f;
    }
}

/* The pictures of the fight on the screen: *(0x00953584) + 0x18 holds up to four records of 12 bytes (camera, its box
 * on the screen, its number) and + 0x48 how many are in use. All of them count or none does */
static void ll_views(ll_full* f)
{
    const uint32_t root = ll_ptr(0x00953584u, 0x90), n = root ? LL_READ32(root + 0x48) : 0;
    uint32_t i, k;
    f->view_count = 0;
    if (n < 1 || n > LL_VIEWS) return;
    for (i = 0; i < n; i++) {
        ll_view* v = &f->views[i];
        const uint32_t at = root + 0x18 + 12 * i, cam = ll_ptr(at, 0xD0), box = ll_ptr(at + 4, 0x34);
        if (!cam || !box) return;
        v->cam_class = LL_READ32(cam);
        if (v->cam_class < 0x00800000u || v->cam_class >= 0x00900000u) return;
        for (k = 0; k < 3; k++) { /* the view is a real turning: rows of length 1 */
            const float x = ll_f(cam + 0x10 + 16 * k), y = ll_f(cam + 0x14 + 16 * k), z = ll_f(cam + 0x18 + 16 * k),
                        q = x * x + y * y + z * z;
            if (!(q > 0.98f && q < 1.02f)) return;
        }
        for (k = 0; k < 4; k++) v->box[k] = ll_f(box + 8 + 4 * k);
        if (!(v->box[0] >= 0.0f && v->box[1] >= 0.0f && v->box[2] > v->box[0] && v->box[3] > v->box[1] &&
              v->box[2] <= 1.0f && v->box[3] <= 1.0f))
            return;
        v->number = LL_READ32(at + 8);
        v->fov_h = ll_f(cam + 0xC8);
        v->near_cut = ll_f(box + 0x30);
        if (!(v->near_cut > 0.01f && v->near_cut < 5.0f)) v->near_cut = 0.0f;
        for (k = 0; k < 4; k++) v->eye[k] = ll_f(cam + 0x90 + 4 * k);
        for (k = 0; k < 16; k++) v->view[k] = ll_f(cam + 0x10 + 4 * k);
        ll_zoom(root, i, f->view_blur[i]);
    }
    f->view_count = (int32_t)n;
}

/* once per game frame; session_on = an online session runs: then the block says there is no fight */
/* The scene's search for lights: groups in groups, the lights' reaches are balls in them. Group: open +0x20 (not 0) and
 * +0x24 (0), members +0x34, from +0x3C 12 bytes each: kind (0 = a group, 1 = a ball), address, number of the light. */
static void ll_balls(ll_full* f, uint32_t group, int deep)
{
    const uint32_t n = LL_READ32(group + 0x34);
    int32_t i, k, first = -2;
    if (n > 64 || !ll_ok(group, 0x3C + 12 * n)) return;
    for (i = 0; i < (int32_t)n && f->ball_count < LL_BALLS; i++) {
        const uint32_t e = group + 0x3C + 12 * (uint32_t)i, kind = LL_READ32(e), p = LL_READ32(e + 4);
        if (kind == 0) {
            if (deep < 8 && ll_ok(p, 0x3C) && LL_READ32(p + 0x20) && !LL_READ32(p + 0x24)) ll_balls(f, p, deep + 1);
        } else if (kind == 1) {
            const uint32_t number = LL_READ32(e + 8);
            ll_ball* o = &f->ball[f->ball_count];
            for (k = f->light_count - 1; k >= 0 && f->light[k].number != number; k--) {}
            if (first == -2) first = k;
            if (!ll_ok(p, 0x14)) continue;
            memset(o, 0, sizeof *o);
            o->at[0] = ll_f(p);
            o->at[1] = ll_f(p + 4);
            o->at[2] = ll_f(p + 8);
            o->range = ll_f(p + 0x10);
            o->own = k;
            o->gives = first;
            f->ball_count++;
        }
    }
}

/* Scene +0xC = its lists of lights, one a kind (next +8, first light +0xC). Light: next +8, number +0xD4, record +0xDC,
 * priority +0xE8, place at the search +0x130. Record of a point light: on +0x1C, colour +0x40, place +0x60, fall-off
 * +0x80, reach +0x98, strength +0xA0. */
static void ll_lights(ll_full* f)
{
    uint32_t p = ll_ptr(0x0095ADDCu, 12), scene, list, o, r, i, left = 256;
    f->light_count = f->ball_count = 0;
    if (!p || !(p = ll_ptr(p + 8, 12)) || !(scene = ll_ptr(p + 8, 0x64))) return;
    for (list = ll_ptr(scene + 0xC, 0x10); list && left; list = ll_ptr(list + 8, 0x10), left--)
        for (o = ll_ptr(list + 0xC, 0x140); o && left; o = ll_ptr(o + 8, 0x140), left--) {
            ll_light* t = &f->light[f->light_count];
            if (f->light_count == LL_LIGHTS || !(r = ll_ptr(o + 0xDC, 0xA4)) || LL_READ32(r) != 0x00886EB0u) continue;
            memset(t, 0, sizeof *t);
            for (i = 0; i < 4; i++) t->falloff[i] = ll_f(r + 0x80 + 4 * i);
            for (i = 0; i < 3; i++) {
                t->at[i] = ll_f(r + 0x60 + 4 * i);
                t->from[i] = ll_f(o + 0x130 + 4 * i);
                t->color[i] = ll_f(r + 0x40 + 4 * i) * ll_f(r + 0x4C) * ll_f(r + 0xA0);
            }
            t->color[3] = 1.0f;
            t->range = ll_f(r + 0x98);
            t->priority = (int32_t)LL_READ32(o + 0xE8);
            t->number = LL_READ32(o + 0xD4);
            t->on = LL_READ32(r + 0x1C) != 0;
            f->light_count++;
        }
    if (f->light_count && (p = ll_ptr(scene + 0x60, 0x34)) && (p = ll_ptr(p + 0x30, 0x3C))) ll_balls(f, p, 0);
}

static void live_link_tick(int session_on)
{
    static int state = 0, bones = 1, check = 0;
    static ll_full* f = 0;
    static uint32_t seq = 0;
    ll_block* b = f ? &f->b : 0;
    if (state == 0) {
        const char* e = getenv("JSP_LIVE_LINK");
        char name[96];
        HANDLE h;
        state = -1;
        if (!e || !*e || strcmp(e, "0") == 0) return;
        snprintf(name, sizeof name, "Local\\%.80s", e);
        h = CreateFileMappingA(INVALID_HANDLE_VALUE, 0, PAGE_READWRITE, 0, sizeof(ll_full), name);
        if (h) f = (ll_full*)MapViewOfFile(h, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(ll_full));
        if (f) b = &f->b;
        {
            const char* o = getenv("JSP_LIVE_BONES");
            if (o && *o >= '0' && *o <= '2') bones = *o - '0';
            o = getenv("JSP_LIVE_BONES_CHECK");
            check = bones && o && *o == '1';
        }
        fprintf(stderr, "[livelink] %s, block %s\n", b ? "on" : "could not make the block", name);
        if (!b) return;
        memset(f, 0, sizeof *f);
        b->size = sizeof *f;
        b->magic = LL_MAGIC;
        state = 1;
        ll_shared = f;
    }
    if (state != 1) return;
    ll_now++;
    b->seq_begin = ++seq;
    MemoryBarrier();
    if (session_on) {
        b->fight = 0;
        b->units = 0;
    } else if (bones == 2)
        ll_fill_late(f);
    else
        ll_fill(b, bones ? f->bone : 0);
    if (session_on)
        b->load_stage = -1;
    else
        ll_loading(b);
    b->small_stage = session_on ? 0 : ll_small_stage();
    if (b->fight) {
        ll_effects(f);
        ll_pieces(f);
        ll_backdrop(f);
        ll_scene_motions(f);
        ll_shown(f);
        ll_props(f);
        ll_rocks(f);
        ll_clocks(f);
        ll_screens(f);
        ll_views(f);
        ll_lights(f);
        memcpy(f->colour_count, ll_col_count, sizeof ll_col_count);
        memcpy(f->colour, ll_col, sizeof ll_col);
        memcpy(f->own_light, ll_own, sizeof ll_own);
    } else {
        memset(f->colour_count, 0, sizeof f->colour_count);
        memset(f->own_light, 0, sizeof f->own_light);
        memset(f->screen, 0, sizeof f->screen);
        f->prop_count = f->rock_count = f->break_count = 0;
        ll_pieces_from = 0;
        f->fx_count = f->more_count = f->pick_count = f->piece_count = f->streak_count = 0;
        f->no_stage = 0;
        f->view_count = 0;
        f->light_count = f->ball_count = 0;
        f->exposure = f->glow_from = 0.0f;
    }
    b->frame = seq;
    MemoryBarrier();
    b->seq_end = seq;
    if (check) ll_check(f);
}

/* any thread of the same process: never waits, a few tries at most. n = bytes to copy */
static int ll_copy(void* out, size_t n)
{
    const ll_full* f = ll_shared;
    int t;
    if (!f) return 0;
    for (t = 0; t < 4; t++) {
        const uint32_t e = f->b.seq_end;
        MemoryBarrier();
        memcpy(out, (const void*)f, n);
        MemoryBarrier();
        if (e && f->b.seq_begin == e) return 1;
    }
    return 0;
}

static int live_link_copy_all(ll_full* out) { return ll_copy(out, sizeof *out); }
#endif
