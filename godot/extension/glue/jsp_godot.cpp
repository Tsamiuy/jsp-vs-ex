/* jsp_godot.cpp -- the JspGame node: starts, watches and stops the recompiled game inside Godot's process. */
#include <gdextension_interface.h>
#include <godot_cpp/classes/audio_frame.hpp>
#include <godot_cpp/classes/audio_stream.hpp>
#include <godot_cpp/classes/audio_stream_playback.hpp>
#include <godot_cpp/classes/audio_stream_playback_resampled.hpp>
#include <godot_cpp/classes/input.hpp>
#include <godot_cpp/classes/node.hpp>
#include <godot_cpp/classes/rd_texture_format.hpp>
#include <godot_cpp/classes/rd_texture_view.hpp>
#include <godot_cpp/classes/rendering_device.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/classes/texture2drd.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/core/defs.hpp>
#include <godot_cpp/godot.hpp>
#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/packed_byte_array.hpp>
#include <godot_cpp/variant/packed_string_array.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include "godot_input.h"
#include "rd_live_api.h"

int jsp_main(int argc, char** argv);            /* port/main.cpp, compiled with -Dmain=jsp_main */
extern "C" {
extern volatile LONG g_jsp_host_ended, g_jsp_host_exit_code;
extern uint8_t* vm_base;
HMODULE  jsp_host_module(void);
void     ps3_host_quit(const char* why);        /* cellSysutil.c: REQUEST_EXITGAME, as the console's Quit Game */
unsigned ppu_boot_frames_presented(void);
/* glue/godot_bridge.h, inside the D3D12 backend */
enum { GBR_SLOTS = 6 };
struct GodotBridgeInfo { HANDLE tex[GBR_SLOTS]; HANDLE fence; uint32_t w, h; LUID luid; };
int  godot_bridge_info(GodotBridgeInfo* out);
int  godot_bridge_take(uint32_t in_use, uint64_t* value);
void godot_bridge_stats(double out[4]);
extern volatile int  g_pad_cursor_hidden;       /* cellPad.c: the mouse pointer should not be seen now */
extern "C" int cellOskDialog_overlay_active(void); extern "C" int cellOskDialog_overlay_key(unsigned vk); extern "C" void cellOskDialog_overlay_char(unsigned ch);
extern volatile long g_pad_wheel;               /* cellPad.c: mouse wheel notches for the mouse menus */
int  godot_bridge_open(void* godot_device, void* out_tex[GBR_SLOTS]);
/* glue/godot_audio.h, inside cellAudio.c */
void godot_audio_pull(float* out, int n);
void godot_audio_stats(double out[5]);
int  godot_live_size(void);
int  godot_live_copy(void* out);                  /* glue/live_link.h, inside feat_fps_probe.cpp: 1 = a whole copy */
}

static std::vector<std::string> s_args;
static std::vector<char*>       s_argv;
static volatile LONG            s_started = 0;

static DWORD WINAPI game_main(LPVOID)
{
    const int rc = jsp_main((int)s_args.size(), s_argv.data());
    fflush(stdout); fflush(stderr);
    if (!InterlockedExchange(&g_jsp_host_ended, 1)) InterlockedExchange(&g_jsp_host_exit_code, rc);
    return (DWORD)rc;
}

namespace godot {

/* The game's sound as a Godot stream: Godot's audio thread asks for frames and gets them from the port's mixer at 48 kHz;
 * Godot turns that into the rate of the sound device (44100 on some PCs). */
class JspAudioPlayback : public AudioStreamPlaybackResampled {
    GDCLASS(JspAudioPlayback, AudioStreamPlaybackResampled)
    bool m_on = false;
protected:
    static void _bind_methods() {}
public:
    void    _start(double) override { m_on = true; begin_resample(); }
    void    _stop() override { m_on = false; }
    bool    _is_playing() const override { return m_on; }
    float   _get_stream_sampling_rate() const override { return 48000.0; }
    int32_t _mix_resampled(AudioFrame* buffer, int32_t frames) override
    {
        static_assert(sizeof(AudioFrame) == 8, "two floats");
        godot_audio_pull((float*)buffer, frames);
        return frames;
    }
};
class JspAudioStream : public AudioStream {
    GDCLASS(JspAudioStream, AudioStream)
protected:
    static void _bind_methods() {}
public:
    Ref<AudioStreamPlayback> _instantiate_playback() const override { Ref<JspAudioPlayback> p; p.instantiate(); return p; }
    double _get_length() const override { return 0.0; }
    bool   _is_monophonic() const override { return true; }
};

class JspGame : public Node {
    GDCLASS(JspGame, Node)

protected:
    static void _bind_methods()
    {
        ClassDB::bind_method(D_METHOD("start", "args", "env", "run_dir", "out_log", "err_log"), &JspGame::start);
        ClassDB::bind_method(D_METHOD("request_stop", "why"), &JspGame::request_stop);
        ClassDB::bind_method(D_METHOD("has_started"), &JspGame::has_started);
        ClassDB::bind_method(D_METHOD("has_ended"), &JspGame::has_ended);
        ClassDB::bind_method(D_METHOD("exit_code"), &JspGame::exit_code);
        ClassDB::bind_method(D_METHOD("frames"), &JspGame::frames);
        ClassDB::bind_method(D_METHOD("guest_u32", "address"), &JspGame::guest_u32);
        ClassDB::bind_method(D_METHOD("place_quiet", "hwnd", "x", "y"), &JspGame::place_quiet);
        ClassDB::bind_method(D_METHOD("input_begin"), &JspGame::input_begin);
        ClassDB::bind_method(D_METHOD("input_char", "unicode"), &JspGame::input_char);
        ClassDB::bind_method(D_METHOD("input_key", "keycode", "location", "pressed"), &JspGame::input_key);
        ClassDB::bind_method(D_METHOD("input_mouse", "button", "pressed"), &JspGame::input_mouse);
        ClassDB::bind_method(D_METHOD("input_focus", "focused"), &JspGame::input_focus);
        ClassDB::bind_method(D_METHOD("input_poll", "test_pads"), &JspGame::input_poll);
        ClassDB::bind_method(D_METHOD("place_play", "hwnd", "x", "y", "front"), &JspGame::place_play);
        ClassDB::bind_method(D_METHOD("cursor_hidden"), &JspGame::cursor_hidden);
        ClassDB::bind_method(D_METHOD("bridge_texture"), &JspGame::bridge_texture);
        ClassDB::bind_method(D_METHOD("bridge_new"), &JspGame::bridge_new);
        ClassDB::bind_method(D_METHOD("set_hud_only", "on"), &JspGame::set_hud_only);
        ClassDB::bind_method(D_METHOD("picture_is_hud"), &JspGame::picture_is_hud);
        ClassDB::bind_method(D_METHOD("bridge_stats"), &JspGame::bridge_stats);
        ClassDB::bind_method(D_METHOD("bridge_close"), &JspGame::bridge_close);
        ClassDB::bind_method(D_METHOD("audio_stream"), &JspGame::audio_stream);
        ClassDB::bind_method(D_METHOD("audio_stats"), &JspGame::audio_stats);
        ClassDB::bind_method(D_METHOD("live_block"), &JspGame::live_block);
    }

    int m_bridge = 0;                    /* 0 not yet, 1 open, -1 failed */
    /* Godot 4.7's D3D12 driver cannot make the second view a Texture2DRD needs of a texture that Godot did not allocate
     * ("!owner_info.allocation"), so the shared picture is copied once more, into this one, which Godot owns. */
    Ref<Texture2DRD> m_tex;
    RID      m_own;
    Vector3  m_size;
    double   m_us_sum = 0, m_us_max = 0; int64_t m_us_n = 0;
    RID      m_rid[GBR_SLOTS];
    uint32_t m_used[3] = {};             /* the last three slots copied from: Godot's GPU work (two frames at most) may still read them */
    bool     m_new = false;
    int      m_cur = -1;
    uint64_t m_value = 0, m_shown = 0;

public:
    /* args: as jsp.exe takes them, the EBOOT first. One start per process: the runtime's state is global. */
    bool start(const PackedStringArray& args, const Dictionary& env, const String& run_dir, const String& out_log, const String& err_log)
    {
        if (InterlockedExchange(&s_started, 1)) { UtilityFunctions::push_error("JspGame: the game was already started in this process"); return false; }

        /* The game's threads run until the process ends, so the DLL must never be unloaded under them. */
        HMODULE pin = nullptr;
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_PIN | GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS, (LPCWSTR)(void*)&game_main, &pin);

        const Array keys = env.keys();
        for (int i = 0; i < keys.size(); i++) _putenv_s(String(keys[i]).utf8().get_data(), String(env[keys[i]]).utf8().get_data());

        if (!run_dir.is_empty() && !SetCurrentDirectoryW((LPCWSTR)run_dir.replace("/", "\\").wide_string().get_data())) {
            UtilityFunctions::push_error("JspGame: no run folder ", run_dir); return false; }
        if (!out_log.is_empty()) freopen(out_log.utf8().get_data(), "w", stdout);
        if (!err_log.is_empty()) freopen(err_log.utf8().get_data(), "w", stderr);

        /* the video decoder is opened by name; loaded from beside this DLL first, the name then finds it */
        wchar_t dir[MAX_PATH]; DWORD n = GetModuleFileNameW(jsp_host_module(), dir, MAX_PATH);
        while (n && dir[n - 1] != L'\\') n--;
        for (const wchar_t* d : { L"avutil-61.dll", L"swresample-7.dll", L"avcodec-63.dll" }) {
            const std::wstring p = std::wstring(dir, n) + d;
            if (!LoadLibraryExW(p.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH)) fprintf(stderr, "[godot] %ls not loaded (error %lu)\n", d, (unsigned long)GetLastError());
        }

        s_args.clear(); s_args.emplace_back("jsp.dll");
        for (int i = 0; i < args.size(); i++) s_args.emplace_back(args[i].utf8().get_data());
        s_argv.clear(); for (auto& a : s_args) s_argv.push_back(a.data());
        s_argv.push_back(nullptr);

        fprintf(stderr, "[godot] JspGame: starting the game inside Godot, process %lu\n", (unsigned long)GetCurrentProcessId());
        /* 256 MB reserved: what every guest thread gets (sys_ppu_thread.c) */
        rsx_godot_register();        /* GODOT_RD=1: before any guest thread can ask which path draws */
        HANDLE h = CreateThread(nullptr, (SIZE_T)256 << 20, game_main, nullptr, STACK_SIZE_PARAM_IS_A_RESERVATION, nullptr);
        if (!h) { UtilityFunctions::push_error("JspGame: no game thread"); return false; }
        CloseHandle(h);
        return true;
    }
    void request_stop(const String& why) { static std::string w; w = why.utf8().get_data(); if (s_started && !g_jsp_host_ended) ps3_host_quit(w.c_str()); }
    bool has_started() const { return s_started != 0; }
    bool has_ended() const { return g_jsp_host_ended != 0; }
    int  exit_code() const { return (int)g_jsp_host_exit_code; }
    int  frames() const { return (int)ppu_boot_frames_presented(); }
    /* Test windows open without the focus and never stay over other windows. Godot's no_focus flag
     * (WS_EX_NOACTIVATE) keeps the focus away while the window is made, but such a window then stays on top and ignores
     * clicks (seen in testing). So the project opens with the flag and off the screen; here the flag
     * comes off and the window goes to its place behind all others. After that it is a normal window. */
    void place_quiet(int64_t hwnd, int x, int y)
    {
        HWND h = (HWND)(intptr_t)hwnd;
        ShowWindow(h, SW_HIDE);   /* hidden for the style change, so the taskbar gives the window its button */
        /* Off the screen (a test nobody looks at) the window keeps the flag and has no taskbar button: Windows hands the focus to
         * the next window when the one in use closes, and it reached our invisible window that way (run input4, 45 samples). */
        const LONG_PTR ex = GetWindowLongPtrW(h, GWL_EXSTYLE) & ~(LONG_PTR)(WS_EX_NOACTIVATE | WS_EX_TOPMOST | WS_EX_APPWINDOW);
        SetWindowLongPtrW(h, GWL_EXSTYLE, x <= -5000 ? ex | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW : ex);
        SetWindowPos(h, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        SetWindowPos(h, HWND_BOTTOM, x, y, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE | SWP_FRAMECHANGED);
        ShowWindow(h, SW_SHOWNOACTIVATE);
        SetWindowPos(h, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    }
    /* The window of a game somebody plays: a normal window, in front with the focus (front), or shown without it (checks). */
    void place_play(int64_t hwnd, int x, int y, bool front)
    {
        HWND h = (HWND)(intptr_t)hwnd;
        ShowWindow(h, SW_HIDE);
        SetWindowLongPtrW(h, GWL_EXSTYLE, GetWindowLongPtrW(h, GWL_EXSTYLE) & ~(LONG_PTR)(WS_EX_NOACTIVATE | WS_EX_TOPMOST | WS_EX_TOOLWINDOW));
        SetWindowPos(h, front ? HWND_NOTOPMOST : HWND_BOTTOM, x, y, 0, 0, SWP_NOSIZE | SWP_FRAMECHANGED | SWP_NOACTIVATE);
        ShowWindow(h, front ? SW_SHOW : SW_SHOWNOACTIVATE);
        if (front) SetForegroundWindow(h);
    }
    bool cursor_hidden() const { return g_pad_cursor_hidden != 0; }
    /* ---- keyboard, mouse buttons and controllers from Godot ---- */
    void input_begin() { InterlockedExchange(&g_godot_input, 1); }   /* before start() */
    void input_focus(bool on)
    {
        if (!on) for (volatile unsigned char& k : g_godot_key) k = 0;   /* a key held while switching away must not stay down */
        InterlockedExchange(&g_godot_focus, on);
    }
    /* Godot's key codes as Windows virtual-key codes: what the port's key bindings (PAD_KEY_*) are written in. */
    static int vk_of(Key k, KeyLocation loc)
    {
        const int c = (int)k;
        if ((c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || c == ' ') return c;
        if (c >= KEY_F1 && c <= KEY_F24) return VK_F1 + (c - KEY_F1);
        if (c >= KEY_KP_0 && c <= KEY_KP_9) return VK_NUMPAD0 + (c - KEY_KP_0);
        switch (c) {
        case KEY_UP: return VK_UP;          case KEY_DOWN: return VK_DOWN;      case KEY_LEFT: return VK_LEFT;    case KEY_RIGHT: return VK_RIGHT;
        case KEY_ENTER: case KEY_KP_ENTER: return VK_RETURN;                    case KEY_TAB: case KEY_BACKTAB: return VK_TAB;
        case KEY_ESCAPE: return VK_ESCAPE;  case KEY_BACKSPACE: return VK_BACK; case KEY_INSERT: return VK_INSERT; case KEY_DELETE: return VK_DELETE;
        case KEY_HOME: return VK_HOME;      case KEY_END: return VK_END;        case KEY_PAGEUP: return VK_PRIOR; case KEY_PAGEDOWN: return VK_NEXT;
        case KEY_SHIFT: return loc == KEY_LOCATION_RIGHT ? VK_RSHIFT : VK_LSHIFT;
        case KEY_CTRL:  return loc == KEY_LOCATION_RIGHT ? VK_RCONTROL : VK_LCONTROL;
        case KEY_ALT:   return loc == KEY_LOCATION_RIGHT ? VK_RMENU : VK_LMENU;
        case KEY_CAPSLOCK: return VK_CAPITAL; case KEY_KP_ADD: return VK_ADD;   case KEY_KP_SUBTRACT: return VK_SUBTRACT;
        case KEY_KP_MULTIPLY: return VK_MULTIPLY; case KEY_KP_DIVIDE: return VK_DIVIDE; case KEY_KP_PERIOD: return VK_DECIMAL;
        }
        /* punctuation and letters outside A-Z depend on the keyboard layout: ask Windows */
        if (c > 32 && c < 0x10000) { const SHORT v = VkKeyScanW((WCHAR)c); if (v != -1) return v & 255; }
        return 0;
    }
    /* plain values, not the event objects: the lookup of an event's class fails in this build of godot-cpp (error text per event) */
    void input_key(int keycode, int location, bool down)
    {
        const int vk = vk_of((Key)keycode, (KeyLocation)location);
        if (!vk) return;
        g_godot_key[vk] = down;
        if (down && cellOskDialog_overlay_active()) cellOskDialog_overlay_key((unsigned)vk);      /* the text panel is up: as d3d12_wndproc */
        if (vk == VK_LSHIFT || vk == VK_RSHIFT) g_godot_key[VK_SHIFT] = down;
        if (vk == VK_LCONTROL || vk == VK_RCONTROL) g_godot_key[VK_CONTROL] = down;
        if (vk == VK_LMENU || vk == VK_RMENU) g_godot_key[VK_MENU] = down;
    }
    void input_char(int c) { if (c > 0 && c < 0x10000 && cellOskDialog_overlay_active()) cellOskDialog_overlay_char((unsigned)c); }      /* a typed character, event.unicode */
    void input_mouse(int button, bool down)
    {
        switch (button) {
        case MOUSE_BUTTON_LEFT: g_godot_key[VK_LBUTTON] = down; break;
        case MOUSE_BUTTON_RIGHT: g_godot_key[VK_RBUTTON] = down; break;
        case MOUSE_BUTTON_MIDDLE: g_godot_key[VK_MBUTTON] = down; break;
        case MOUSE_BUTTON_XBUTTON1: g_godot_key[VK_XBUTTON1] = down; break;
        case MOUSE_BUTTON_XBUTTON2: g_godot_key[VK_XBUTTON2] = down; break;
        case MOUSE_BUTTON_WHEEL_UP: if (down) InterlockedIncrement((volatile LONG*)&g_pad_wheel); break;
        case MOUSE_BUTTON_WHEEL_DOWN: if (down) InterlockedDecrement((volatile LONG*)&g_pad_wheel); break;
        default: break;
        }
    }
    /* Controllers, once per Godot frame: Godot's button names are positions, as XInput's (A = bottom = Cross). */
    void input_poll(int test_pads)   /* test_pads: ports that exist without a controller, for scripted presses */
    {
        Input* in = Input::get_singleton();
        const TypedArray<int> pads = in->get_connected_joypads();
        for (int port = 0; port < GIN_PADS; port++) {
            if (port >= pads.size() && port >= test_pads) { godot_pad_set(port, nullptr); continue; }
            const int dev = port < pads.size() ? (int)pads[port] : port;
            static const struct { JoyButton b; WORD x; } map[] = {
                { JOY_BUTTON_A, XINPUT_GAMEPAD_A }, { JOY_BUTTON_B, XINPUT_GAMEPAD_B }, { JOY_BUTTON_X, XINPUT_GAMEPAD_X }, { JOY_BUTTON_Y, XINPUT_GAMEPAD_Y },
                { JOY_BUTTON_LEFT_SHOULDER, XINPUT_GAMEPAD_LEFT_SHOULDER }, { JOY_BUTTON_RIGHT_SHOULDER, XINPUT_GAMEPAD_RIGHT_SHOULDER },
                { JOY_BUTTON_LEFT_STICK, XINPUT_GAMEPAD_LEFT_THUMB }, { JOY_BUTTON_RIGHT_STICK, XINPUT_GAMEPAD_RIGHT_THUMB },
                { JOY_BUTTON_START, XINPUT_GAMEPAD_START }, { JOY_BUTTON_BACK, XINPUT_GAMEPAD_BACK },
                { JOY_BUTTON_DPAD_UP, XINPUT_GAMEPAD_DPAD_UP }, { JOY_BUTTON_DPAD_DOWN, XINPUT_GAMEPAD_DPAD_DOWN },
                { JOY_BUTTON_DPAD_LEFT, XINPUT_GAMEPAD_DPAD_LEFT }, { JOY_BUTTON_DPAD_RIGHT, XINPUT_GAMEPAD_DPAD_RIGHT } };
            XINPUT_GAMEPAD g = {};
            for (const auto& m : map) if (in->is_joy_button_pressed(dev, m.b)) g.wButtons |= m.x;
            auto axis = [&](JoyAxis a, float s) { return (SHORT)(CLAMP(in->get_joy_axis(dev, a) * s, -1.0f, 1.0f) * 32767.0f); };
            g.sThumbLX = axis(JOY_AXIS_LEFT_X, 1); g.sThumbLY = axis(JOY_AXIS_LEFT_Y, -1);   /* Godot: down is positive */
            g.sThumbRX = axis(JOY_AXIS_RIGHT_X, 1); g.sThumbRY = axis(JOY_AXIS_RIGHT_Y, -1);
            g.bLeftTrigger = (BYTE)(CLAMP(in->get_joy_axis(dev, JOY_AXIS_TRIGGER_LEFT), 0.0f, 1.0f) * 255.0f);
            g.bRightTrigger = (BYTE)(CLAMP(in->get_joy_axis(dev, JOY_AXIS_TRIGGER_RIGHT), 0.0f, 1.0f) * 255.0f);
            godot_pad_set(port, &g);
            unsigned short lo, hi;
            if (godot_pad_rumble(port, &lo, &hi)) {
                if (lo || hi) in->start_joy_vibration(dev, hi / 65535.0f, lo / 65535.0f, 0); else in->stop_joy_vibration(dev);
            }
        }
    }
    /* GODOT_RD=1: draws the game's newest finished frame on Godot's own device, here, and returns its picture. */
    RID m_rd_pic;
    Ref<Texture2D> rd_texture()
    {
        RID r; int w = 0, h = 0; m_new = false;
        if (m_bridge < 0) return Ref<Texture2D>();
        if (rsx_godot_drain(RenderingServer::get_singleton()->get_rendering_device(), r, w, h)) { m_shown++; m_new = true; }
        if (!r.is_valid()) return Ref<Texture2D>();
        if (m_tex.is_null()) m_tex.instantiate();
        if (r != m_rd_pic) { m_tex->set_texture_rd_rid(r); m_rd_pic = r; }
        return Ref<Texture2D>(m_tex);
    }
    /* HUD-only pictures while a fight runs (GODOT_RD=1): the game's 3D is not drawn; picture_is_hud() tells which kind the last one is */
    void set_hud_only(bool on) { if (g_godot_rd) rsx_godot_hud_only(on); }
    bool picture_is_hud() const { return g_godot_rd && rsx_godot_picture_is_hud(); }
    /* The last bridge_texture() call brought a new picture: draw it (Godot draws nothing by itself in low-processor mode). */
    bool bridge_new() const { return m_new; }
    /* The game's newest finished picture; null before the first one. May be asked more often than there are pictures. */
    Ref<Texture2D> bridge_texture()
    {
        if (g_godot_rd) return rd_texture();
        if (m_bridge < 0) return Ref<Texture2D>();
        if (!m_bridge) {
            GodotBridgeInfo in;
            if (!godot_bridge_info(&in)) return Ref<Texture2D>();
            m_bridge = -1;
            RenderingDevice* rd = RenderingServer::get_singleton()->get_rendering_device();
            if (!rd || RenderingServer::get_singleton()->get_current_rendering_driver_name() != String("d3d12")) {
                UtilityFunctions::push_error("JspGame: the picture bridge needs Godot's D3D12 driver"); return Ref<Texture2D>(); }
            void* native[GBR_SLOTS] = {};
            const int rc = godot_bridge_open((void*)rd->get_driver_resource(RenderingDevice::DRIVER_RESOURCE_LOGICAL_DEVICE, RID(), 0), native);
            if (rc) { UtilityFunctions::push_error(rc == 1 ? "JspGame: Godot and the game use different graphics cards" : "JspGame: the shared textures did not open"); return Ref<Texture2D>(); }
            for (int i = 0; i < GBR_SLOTS; i++) {
                m_rid[i] = rd->texture_create_from_extension(RenderingDevice::TEXTURE_TYPE_2D, RenderingDevice::DATA_FORMAT_R8G8B8A8_UNORM, RenderingDevice::TEXTURE_SAMPLES_1,
                                                             RenderingDevice::TEXTURE_USAGE_SAMPLING_BIT | RenderingDevice::TEXTURE_USAGE_CAN_COPY_FROM_BIT, (uint64_t)native[i], in.w, in.h, 1, 1);
                if (!m_rid[i].is_valid()) { UtilityFunctions::push_error("JspGame: texture_create_from_extension failed"); return Ref<Texture2D>(); }
            }
            Ref<RDTextureFormat> f; f.instantiate(); f->set_format(RenderingDevice::DATA_FORMAT_R8G8B8A8_UNORM); f->set_width(in.w); f->set_height(in.h);
            f->set_usage_bits(RenderingDevice::TEXTURE_USAGE_SAMPLING_BIT | RenderingDevice::TEXTURE_USAGE_CAN_COPY_TO_BIT);
            Ref<RDTextureView> view; view.instantiate();
            m_own = rd->texture_create(f, view);
            if (!m_own.is_valid()) { UtilityFunctions::push_error("JspGame: no picture texture"); return Ref<Texture2D>(); }
            m_size = Vector3(in.w, in.h, 1);
            m_tex.instantiate(); m_tex->set_texture_rd_rid(m_own);
            m_bridge = 1;
        }
        uint32_t in_use = 0; for (uint32_t u : m_used) in_use |= u;
        uint64_t v = 0; const int s = godot_bridge_take(in_use, &v);
        RenderingDevice* rd = RenderingServer::get_singleton()->get_rendering_device();
        for (uint32_t i = 0; i + 1 < rd->get_captured_timestamps_count(); i++)   /* of an earlier frame */
            if (rd->get_captured_timestamp_name(i) == String("jsp_copy") && rd->get_captured_timestamp_name(i + 1) == String("jsp_copied")) {
                const double us = (double)(rd->get_captured_timestamp_gpu_time(i + 1) - rd->get_captured_timestamp_gpu_time(i)) / 1000.0;
                m_us_sum += us; m_us_n++; if (us > m_us_max) m_us_max = us; break; }
        m_new = s >= 0 && v > m_value;
        if (m_new) {
            m_cur = s; m_value = v; m_shown++;
            rd->capture_timestamp("jsp_copy");
            rd->texture_copy(m_rid[s], m_own, Vector3(), Vector3(), m_size, 0, 0, 0, 0);
            rd->capture_timestamp("jsp_copied");
        }
        if (m_new) { m_used[2] = m_used[1]; m_used[1] = m_used[0]; m_used[0] = 1u << m_cur; }   /* asked often, drawn once per new picture */
        return m_cur >= 0 ? Ref<Texture2D>(m_tex) : Ref<Texture2D>();
    }
    Dictionary bridge_stats()
    {
        if (g_godot_rd) { Dictionary r; rsx_godot_stats(r); r["shown"] = (int64_t)m_shown; r["copied"] = (int64_t)m_shown; return r; }
        double s[4]; godot_bridge_stats(s); Dictionary d;
        d["copied"] = (int64_t)s[0]; d["no_free_slot"] = (int64_t)s[1]; d["shown"] = (int64_t)m_shown; d["gpu_us_avg"] = s[2]; d["gpu_us_max"] = s[3];
        d["godot_us_avg"] = m_us_n ? m_us_sum / (double)m_us_n : -1.0; d["godot_us_max"] = m_us_max; m_us_sum = m_us_max = 0; m_us_n = 0;
        return d;
    }
    void bridge_close()
    {
        RenderingDevice* rd = RenderingServer::get_singleton()->get_rendering_device();
        if (m_tex.is_valid()) { m_tex->set_texture_rd_rid(RID()); m_tex.unref(); }
        if (g_godot_rd) rsx_godot_close();
        if (rd && m_own.is_valid()) rd->free_rid(m_own);
        m_own = RID();
        for (int i = 0; i < GBR_SLOTS; i++) {
            if (rd && m_rid[i].is_valid()) rd->free_rid(m_rid[i]);
            m_rid[i] = RID();
        }
        m_bridge = -1; m_cur = -1;
    }
    /* the fight as of the last game frame (live_link.h: 1024 bytes, then the bones); empty = nothing yet or the link is off */
    PackedByteArray live_block() { PackedByteArray b; b.resize(godot_live_size()); if (!godot_live_copy(b.ptrw())) b.clear(); return b; }
    Ref<AudioStream> audio_stream() { Ref<JspAudioStream> s; s.instantiate(); return s; }
    Dictionary audio_stats()
    {
        double s[5]; godot_audio_stats(s); Dictionary d;
        d["taken"] = (int64_t)s[0]; d["ready"] = (int64_t)s[1]; d["shorts"] = (int64_t)s[2]; d["short_frames"] = (int64_t)s[3]; d["kept_ready"] = (int64_t)s[4];
        return d;
    }
    int64_t guest_u32(int64_t address) const
    {
        if (!vm_base || address < 0 || address > 0xFFFFFFFCll) return 0;
        uint32_t v; std::memcpy(&v, vm_base + address, 4);
        return (int64_t)__builtin_bswap32(v);
    }
};

} // namespace godot

static void jsp_initialize(godot::ModuleInitializationLevel level) {
    if (level != godot::MODULE_INITIALIZATION_LEVEL_SCENE) return;
    GDREGISTER_CLASS(godot::JspAudioPlayback); GDREGISTER_CLASS(godot::JspAudioStream); GDREGISTER_CLASS(godot::JspGame);
}
static void jsp_terminate(godot::ModuleInitializationLevel) {}

extern "C" GDExtensionBool GDE_EXPORT jsp_library_init(GDExtensionInterfaceGetProcAddress get_proc_address, GDExtensionClassLibraryPtr library, GDExtensionInitialization* initialization)
{
    godot::GDExtensionBinding::InitObject init(get_proc_address, library, initialization);
    init.register_initializer(jsp_initialize);
    init.register_terminator(jsp_terminate);
    init.set_minimum_library_initialization_level(godot::MODULE_INITIALIZATION_LEVEL_SCENE);
    return init.init();
}
