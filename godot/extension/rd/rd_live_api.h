/* rd_live_api.h -- the running game drawn by Godot's RenderingDevice: what the port and the JspGame node call. */
#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
extern int g_godot_rd;                                       /* 1: this run draws with RenderingDevice (GODOT_RD=1), set by rsx_godot_register */
int  rsx_godot_register(void);                               /* before the game starts, Godot's main thread; 0 = not wanted or not possible */
int  rsx_godot_backend_init(uint32_t w, uint32_t h, const char* title);     /* these three: the port's frame clock thread */
void rsx_godot_backend_present(void);
int  rsx_godot_backend_pump_messages(void);
#ifdef __cplusplus
}
namespace godot { class RenderingDevice; class RID; class Dictionary; }
bool rsx_godot_drain(godot::RenderingDevice* rd, godot::RID& picture, int& w, int& h);    /* once per Godot frame, main thread; true = a new picture */
void rsx_godot_close(void);                                  /* main thread, before Godot goes: nothing is drawn after it */
void rsx_godot_hud_only(int on);                             /* main thread, any time: fights only as their HUD on a see-through picture */
int  rsx_godot_picture_is_hud(void);                         /* the picture of the last drain: 1 = HUD only, premultiplied alpha */
void rsx_godot_stats(godot::Dictionary& d);
#endif
