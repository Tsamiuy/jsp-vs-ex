/* rd_live_api.h -- the running game drawn by Godot's RenderingDevice: what the port and the JspGame node call. */
#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
/* 1: this run draws with RenderingDevice (GODOT_RD=1), set by rsx_godot_register */
extern int g_godot_rd;
/* Godot's main thread, before the game starts; 0 = not wanted or not possible, the D3D12 backend draws */
int rsx_godot_register(void);
/* these three stand in for the D3D12 backend's; the port's frame clock thread calls them */
int rsx_godot_backend_init(uint32_t w, uint32_t h, const char* title);
void rsx_godot_backend_present(void);
int rsx_godot_backend_pump_messages(void);
#ifdef __cplusplus
}

namespace godot {
class RenderingDevice;
class RID;
class Dictionary;
} // namespace godot

/* All of these: Godot's main thread, unless it says something else. */

/* once per Godot frame: draws what the game has finished; true = `picture` is a new one */
bool rsx_godot_drain(godot::RenderingDevice* rd, godot::RID& picture, int& w, int& h);
/* before Godot goes: nothing is drawn after it */
void rsx_godot_close(void);
/* The first start on a PC with a shipped list (RSX_RD_LIST): the game waits until its shader programs are made or
 * somebody skips it. 1 while it waits; rsx_godot_drain must go on being called, or nothing gets made. */
int rsx_godot_preparing(int* done, int* total);
/* the game starts now, the rest is made while it runs */
void rsx_godot_prepare_skip(void);
/* the wait itself: the game's first thread, before anything else */
void rsx_godot_prepare_wait(void);
/* any time: draw fights only as their HUD, on a see-through picture */
void rsx_godot_hud_only(int on);
/* any time: a split screen counts as a fight too, both its halves are drawn elsewhere; 0 = whole pictures while it runs
 */
void rsx_godot_split_live(int on);
/* the picture of the last drain: 1 = HUD only, premultiplied alpha */
int rsx_godot_picture_is_hud(void);
/* the last drain: 0 = the game presented the picture again that was up already */
int rsx_godot_picture_is_other(void);
/* finished pictures a second since the last call (the game presents most of them twice) */
double rsx_godot_rate(void);
/* counters for tests; the time of the runs, the megabytes and the gaps start again at each call */
void rsx_godot_stats(godot::Dictionary& d);
#endif
