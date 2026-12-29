/* jsp_godot.cpp -- the JspGame node: starts, watches and stops the recompiled game inside Godot's process, and hands
 * over its picture, sound, input and live block. Only the static picture lookup is also called by workers. */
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
#include <godot_cpp/variant/packed_int64_array.hpp>
#include <godot_cpp/variant/packed_string_array.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#    define NOMINMAX
#endif
#include <windows.h>
#include <psapi.h>
#include "bone_pose.h"
#include "godot_input.h"
#include "frame_times.h"
#include "rd_live_api.h"
extern "C" int ps3_savedata_busy(void); /* cellSaveData.c */

int jsp_main(int argc, char** argv); /* port/main.cpp, compiled with -Dmain=jsp_main */
extern "C" {
extern volatile LONG g_jsp_host_ended, g_jsp_host_exit_code;
extern uint8_t* vm_base;
HMODULE jsp_host_module(void);
void ps3_host_quit(const char* why); /* cellSysutil.c: REQUEST_EXITGAME, as the console's Quit Game */
unsigned ppu_boot_frames_presented(void); /* boot_main.cpp */

/* glue/godot_bridge.h, inside the D3D12 backend */
enum { GBR_SLOTS = 6 };

struct GodotBridgeInfo {
    HANDLE tex[GBR_SLOTS];
    HANDLE fence;
    uint32_t w, h;
    LUID luid;
};

int godot_bridge_info(GodotBridgeInfo* out);
int godot_bridge_take(uint32_t in_use, uint64_t* value);
void godot_bridge_stats(double out[4]);
extern volatile int g_pad_cursor_hidden; /* cellPad.c: the mouse pointer should not be seen now */
int cellOskDialog_overlay_active(void);
int cellOskDialog_overlay_key(unsigned vk);
void cellOskDialog_overlay_char(unsigned ch);
extern volatile long g_pad_wheel; /* cellPad.c: mouse wheel notches for the mouse menus */
int godot_bridge_open(void* godot_device, void* out_tex[GBR_SLOTS]);
/* glue/godot_audio.h, inside cellAudio.c */
void godot_audio_pull(float* out, int n);
void godot_audio_stats(double out[5]);
int godot_live_size(void);
void jsp_load_hold(int on); /* port/feat_load_hold.cpp */
int godot_live_copy(void* out); /* glue/live_link.h, inside feat_fps_probe.cpp: 1 = a whole copy */
}

// The same pack as the renderer. The scene reads on several threads.
struct hdtex_provider {
    int (*wait_open)(void);
    void (*entry)(int, uint64_t*, uint32_t*, uint32_t*, uint32_t*);
    uint8_t* (*load)(int, size_t*, const char**);
    const char* name;
};

extern "C" const hdtex_provider* g_hdtex_provider;
extern "C" int (*g_hdtex_in_scene)(uint64_t hash); /* rsx_texpack.h: asked by the game's renderer */

namespace hd_scene {
static uint32_t word(const uint8_t* p)
{
    uint32_t x;
    memcpy(&x, p, sizeof x);
    return x;
}

// XXH64 with seed zero. The bytes in a compressed level are already in file order.
static uint64_t hash_level(const uint8_t* p, size_t n)
{
    constexpr uint64_t a = 11400714785074694791ULL, b = 14029467366897019727ULL, c = 1609587929392839161ULL,
                       d = 9650029242287828579ULL, e = 2870177450012600261ULL;
    auto rot = [](uint64_t x, int k) { return (x << k) | (x >> (64 - k)); };
    auto round = [=](uint64_t x, uint64_t v) { return rot(x + v * b, 31) * a; };
    auto wide = [](const uint8_t* q) {
        uint64_t v;
        memcpy(&v, q, sizeof v);
        return v;
    };
    uint64_t h = e;
    const size_t length = n;
    if (n >= 32) {
        uint64_t v[4] = { a + b, b, 0, 0 - a };
        do {
            for (int i = 0; i < 4; i++) v[i] = round(v[i], wide(p + 8 * i));
            p += 32;
            n -= 32;
        } while (n >= 32);
        h = rot(v[0], 1) + rot(v[1], 7) + rot(v[2], 12) + rot(v[3], 18);
        for (uint64_t x : v) h = (h ^ round(0, x)) * a + d;
    }
    h += length;
    while (n >= 8) {
        h = rot(h ^ round(0, wide(p)), 27) * a + d;
        p += 8;
        n -= 8;
    }
    if (n >= 4) {
        h = rot(h ^ (word(p) * a), 23) * b + c;
        p += 4;
        n -= 4;
    }
    for (; n; n--) h = rot(h ^ (*p++ * e), 11) * a;
    h ^= h >> 33;
    h *= b;
    h ^= h >> 29;
    h *= c;
    return h ^ (h >> 32);
}

struct Entry {
    int index;
    uint32_t w, h, fmt;
};

using Index = std::unordered_multimap<uint64_t, Entry>;

static Index read_index(const hdtex_provider* pack)
{
    Index table;
    const int count = pack->wait_open();
    for (int i = 0; i < count; i++) {
        uint64_t hash = 0;
        uint32_t w = 0, h = 0, fmt = 0;
        pack->entry(i, &hash, &w, &h, &fmt);
        if (!w || !h || hash == 0xd2951b9fd90020a4ULL) continue; // keep the original smoke
        table.emplace(hash, Entry{ i, w, h, fmt & ~0x20u });
    }
    return table;
}

static const Index& pictures(const hdtex_provider* pack)
{
    // Only the first reader waits for the pack and builds the table.
    static const Index table = read_index(pack);
    return table;
}

/* The pictures of the stage Godot is going to show. The game's renderer leaves them as they are on the disc while the
 * scene is what the player sees, or the pack would be in memory twice. */
static std::mutex s_stage_lock;
static std::unordered_set<uint64_t> s_stage;
static std::atomic<int> s_reading{ 0 };
static std::atomic<bool> s_scene_shows{ false };

static uint64_t hash_of_file(const std::filesystem::path& file)
{
    std::ifstream in(file, std::ios::binary);
    uint8_t head[128];
    if (!in.read((char*)head, sizeof head) || memcmp(head, "DDS ", 4) || memcmp(head + 84, "DXT", 3)) return 0;
    const size_t w = word(head + 16), h = word(head + 12);
    if (!w || !h || w > 16384 || h > 16384) return 0;
    std::vector<uint8_t> top((w + 3) / 4 * ((h + 3) / 4) * (head[87] == '1' ? 8 : 16));
    return in.read((char*)top.data(), (std::streamsize)top.size()) ? hash_level(top.data(), top.size()) : 0;
}

static void read_stage(std::filesystem::path folder)
{
    std::unordered_set<uint64_t> all;
    std::error_code bad;
    for (const auto& f : std::filesystem::directory_iterator(folder, bad))
        if (f.path().extension() == ".dds")
            if (const uint64_t hash = hash_of_file(f.path())) all.insert(hash);
    std::lock_guard<std::mutex> g(s_stage_lock);
    s_stage.swap(all);
    s_reading--;
}

/* asked by the game's renderer for every picture of the pack: 1 = not now, ask again */
static int in_scene(uint64_t hash)
{
    if (!s_scene_shows.load(std::memory_order_relaxed)) return 0;
    if (s_reading.load() > 0) return 1; /* the list is there in a moment */
    std::lock_guard<std::mutex> g(s_stage_lock);
    return s_stage.count(hash) != 0;
}

static void warn_once(uint64_t hash, const char* why)
{
    static SRWLOCK lock = SRWLOCK_INIT;
    static std::unordered_set<uint64_t> warned;
    AcquireSRWLockExclusive(&lock);
    const bool first = warned.insert(hash).second;
    ReleaseSRWLockExclusive(&lock);
    if (first) fprintf(stderr, "[HD] %016llx: %s, using the original picture\n", (unsigned long long)hash, why);
}

// One 2D BC7 picture, twice or four times as large, with every level down to 1 x 1.
static bool complete(const uint8_t* p, size_t n, uint32_t w, uint32_t h)
{
    if (n < 148 || memcmp(p, "DDS ", 4) || word(p + 4) != 124 || word(p + 76) != 32 || memcmp(p + 84, "DX10", 4) ||
        (word(p + 128) != 98 && word(p + 128) != 99) || word(p + 132) != 3 || (word(p + 136) & 4) || word(p + 140) != 1)
        return false;
    const uint32_t scale = word(p + 16) == 2 * w ? 2 : 4;
    w *= scale;
    h *= scale;
    if (word(p + 16) != w || word(p + 12) != h) return false;
    uint32_t levels = 0;
    size_t need = 148;
    do {
        need += size_t((w + 3) / 4) * ((h + 3) / 4) * 16;
        levels++;
        if (w == 1 && h == 1) break;
        if (w > 1) w >>= 1;
        if (h > 1) h >>= 1;
    } while (true);
    return levels == word(p + 28) && need == n;
}
} // namespace hd_scene

std::wstring jsp_windows_path(std::wstring path); /* hlsl_spirv.h in rd_backend.cpp */

static std::wstring module_folder()
{
    std::vector<wchar_t> name(512);
    for (;;) {
        const DWORD n = GetModuleFileNameW(jsp_host_module(), name.data(), (DWORD)name.size());
        if (!n) return {};
        if (n < name.size()) {
            std::wstring path = jsp_windows_path(std::wstring(name.data(), n));
            const auto slash = path.rfind(L'\\');
            return slash == std::wstring::npos ? std::wstring() : path.substr(0, slash + 1);
        }
        name.resize(name.size() * 2);
    }
}

static std::vector<std::string> s_args;
static std::vector<char*> s_argv;
static volatile LONG s_started = 0;

static volatile LONG s_not_begun = 0; /* the end was asked for while the shader programs were still being prepared */

static DWORD WINAPI game_main(LPVOID)
{
    rsx_godot_prepare_wait();
    if (s_not_begun) {
        InterlockedExchange(&g_jsp_host_exit_code, 0);
        InterlockedExchange(&g_jsp_host_ended, 1);
        return 0;
    }
    const int rc = jsp_main((int)s_args.size(), s_argv.data());
    fflush(stdout);
    fflush(stderr);
    if (!InterlockedExchange(&g_jsp_host_ended, 1)) InterlockedExchange(&g_jsp_host_exit_code, rc);
    return (DWORD)rc;
}

namespace godot {

static std::wstring file_name(const String& name)
{
    const Char16String u = name.utf16();
    return jsp_windows_path(std::wstring(u.get_data(), u.get_data() + u.length()));
}

/* The game's sound as a Godot stream: Godot's audio thread asks for frames and gets them from the port's mixer at 48
 * kHz; Godot turns that into the rate of the sound device (44100 on some PCs). */
class JspAudioPlayback : public AudioStreamPlaybackResampled {
    GDCLASS(JspAudioPlayback, AudioStreamPlaybackResampled)
    bool m_on = false;

protected:
    static void _bind_methods() {}

public:
    void _start(double) override
    {
        m_on = true;
        begin_resample();
    }

    void _stop() override { m_on = false; }

    bool _is_playing() const override { return m_on; }

    float _get_stream_sampling_rate() const override { return 48000.0; }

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
    Ref<AudioStreamPlayback> _instantiate_playback() const override
    {
        Ref<JspAudioPlayback> p;
        p.instantiate();
        return p;
    }

    double _get_length() const override { return 0.0; }

    bool _is_monophonic() const override { return true; }
};

class JspGame : public Node {
    GDCLASS(JspGame, Node)

protected:
    static void _bind_methods()
    {
        ClassDB::bind_method(D_METHOD("start", "args", "env", "run_dir", "out_log", "err_log"), &JspGame::start);
        ClassDB::bind_method(D_METHOD("start_error"), &JspGame::start_error);
        ClassDB::bind_method(D_METHOD("dll_loads", "path"), &JspGame::dll_loads);
        ClassDB::bind_method(D_METHOD("request_stop", "why"), &JspGame::request_stop);
        ClassDB::bind_method(D_METHOD("has_started"), &JspGame::has_started);
        ClassDB::bind_method(D_METHOD("preparing"), &JspGame::preparing);
        ClassDB::bind_method(D_METHOD("prepare_skip"), &JspGame::prepare_skip);
        ClassDB::bind_method(D_METHOD("has_ended"), &JspGame::has_ended);
        ClassDB::bind_method(D_METHOD("exit_code"), &JspGame::exit_code);
        ClassDB::bind_method(D_METHOD("frames"), &JspGame::frames);
        ClassDB::bind_method(D_METHOD("guest_u32", "address"), &JspGame::guest_u32);
        ClassDB::bind_method(D_METHOD("program_memory"), &JspGame::program_memory);
        ClassDB::bind_method(D_METHOD("place_quiet", "hwnd", "x", "y"), &JspGame::place_quiet);
        ClassDB::bind_method(D_METHOD("input_begin"), &JspGame::input_begin);
        ClassDB::bind_method(D_METHOD("input_char", "unicode"), &JspGame::input_char);
        ClassDB::bind_method(D_METHOD("input_key", "keycode", "location", "pressed"), &JspGame::input_key);
        ClassDB::bind_method(D_METHOD("input_mouse", "button", "pressed"), &JspGame::input_mouse);
        ClassDB::bind_method(D_METHOD("input_focus", "focused"), &JspGame::input_focus);
        ClassDB::bind_method(D_METHOD("input_poll", "test_pads"), &JspGame::input_poll);
        ClassDB::bind_method(D_METHOD("input_pads_need_focus", "on"), &JspGame::input_pads_need_focus);
        ClassDB::bind_method(D_METHOD("input_end"), &JspGame::input_end);
        ClassDB::bind_method(D_METHOD("place_play", "hwnd", "x", "y", "front"), &JspGame::place_play);
        ClassDB::bind_method(D_METHOD("cursor_hidden"), &JspGame::cursor_hidden);
        ClassDB::bind_method(D_METHOD("bridge_texture"), &JspGame::bridge_texture);
        ClassDB::bind_method(D_METHOD("bridge_new"), &JspGame::bridge_new);
        ClassDB::bind_method(D_METHOD("set_hud_only", "on"), &JspGame::set_hud_only);
        ClassDB::bind_method(D_METHOD("set_split_live", "on"), &JspGame::set_split_live);
        ClassDB::bind_method(D_METHOD("picture_is_hud"), &JspGame::picture_is_hud);
        ClassDB::bind_method(D_METHOD("picture_is_other"), &JspGame::picture_is_other);
        ClassDB::bind_method(D_METHOD("bridge_stats"), &JspGame::bridge_stats);
        ClassDB::bind_method(D_METHOD("bridge_close"), &JspGame::bridge_close);
        ClassDB::bind_method(D_METHOD("audio_stream"), &JspGame::audio_stream);
        ClassDB::bind_method(D_METHOD("audio_stats"), &JspGame::audio_stats);
        ClassDB::bind_method(D_METHOD("has_hd_pack"), &JspGame::has_hd_pack);
        ClassDB::bind_static_method("JspGame", D_METHOD("hd_picture", "original"), &JspGame::hd_picture);
        ClassDB::bind_method(D_METHOD("scene_shows_stage", "on", "folder"), &JspGame::scene_shows_stage);
        ClassDB::bind_method(D_METHOD("live_block"), &JspGame::live_block);
        ClassDB::bind_method(D_METHOD("set_bones", "block", "offset", "count", "skeleton", "map", "up"),
                             &JspGame::set_bones);
        ClassDB::bind_method(D_METHOD("hold_loading", "on"), &JspGame::hold_loading);
        ClassDB::bind_method(D_METHOD("saving"), &JspGame::saving);
        ClassDB::bind_method(D_METHOD("stay_back"), &JspGame::stay_back);
        ClassDB::bind_method(D_METHOD("end_within", "ms", "code", "dump"), &JspGame::end_within);
        ClassDB::bind_method(D_METHOD("process_runs", "pid"), &JspGame::process_runs);
    }

    int m_bridge = 0; /* 0 not yet, 1 open, -1 failed or closed */
    /* The way "bridge" (GODOT_RD=1 uses the slots, the copy and its times not at all). Godot 4.7's D3D12 driver cannot
     * make the second view a Texture2DRD needs of a texture that Godot did not allocate
     * ("!owner_info.allocation"), so the shared picture is copied once more, into this one, which Godot owns. */
    Ref<Texture2DRD> m_tex;
    RID m_own;
    Vector3 m_size;
    double m_us_sum = 0, m_us_max = 0;
    int64_t m_us_n = 0;
    RID m_rid[GBR_SLOTS];
    uint32_t m_used[3] = {}; /* the last three slots copied from: Godot's GPU work (two frames at most) may still read
                                them */
    bool m_new = false;
    int m_cur = -1;
    uint64_t m_value = 0, m_shown = 0;

    String m_start_error;

public:
    String start_error() const { return m_start_error; }

    /* false: Windows cannot load this DLL, so a start can say so before anything long begins */
    bool dll_loads(const String& path) const
    {
        const HMODULE h = LoadLibraryExW(file_name(path).c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
        if (h) FreeLibrary(h);
        return h != nullptr;
    }

    /* args: as jsp.exe takes them, the EBOOT first. One start per process: the runtime's state is global. */
    bool start(const PackedStringArray& args, const Dictionary& env, const String& run_dir, const String& out_log,
               const String& err_log)
    {
        if (InterlockedExchange(&s_started, 1)) {
            UtilityFunctions::push_error("JspGame: the game was already started in this process");
            return false;
        }

        /* The game's threads run until the process ends, so the DLL must never be unloaded under them. */
        HMODULE pin = nullptr;
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_PIN | GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS,
                           (LPCWSTR)(void*)&game_main, &pin);

        const Array keys = env.keys();
        for (int i = 0; i < keys.size(); i++) {
            const String key = String(keys[i]), value = String(env[keys[i]]);
            if (key == "GODOT_RD_SHADERC" || key == "RSX_RD_CACHE" || key == "RSX_RD_LIST") {
                if (_wputenv_s((LPCWSTR)key.wide_string().get_data(), (LPCWSTR)value.wide_string().get_data())) {
                    m_start_error =
                        String("Cannot set the Windows path for ") + key + ". --way bridge works without shaderc.";
                    InterlockedExchange(&s_started, 0);
                    return false;
                }
            } else
                _putenv_s(key.utf8().get_data(), value.utf8().get_data());
        }

        const String cwd = run_dir.replace("/", "\\");
        if (!cwd.is_empty() && !SetCurrentDirectoryW((LPCWSTR)cwd.wide_string().get_data()) &&
            !SetCurrentDirectoryW(file_name(cwd).c_str())) {
            UtilityFunctions::push_error("JspGame: no run folder ", run_dir);
            return false;
        }
        if ((!out_log.is_empty() && !_wfreopen(file_name(out_log).c_str(), L"w", stdout)) ||
            (!err_log.is_empty() && !_wfreopen(file_name(err_log).c_str(), L"w", stderr))) {
            m_start_error = "Cannot open stdout.txt or stderr.txt. Check the play folder and free space.";
            InterlockedExchange(&s_started, 0);
            return false;
        }

        /* Load the video decoder from beside the extension. */
        const std::wstring dir = module_folder();
        if (dir.empty()) {
            m_start_error = "Cannot find the folder of jsp.dll. Check the project bin folder.";
            InterlockedExchange(&s_started, 0);
            return false;
        }
        for (const wchar_t* d : { L"avutil-61.dll", L"swresample-7.dll", L"avcodec-63.dll" }) {
            const std::wstring p = jsp_windows_path(dir + d);
            if (!LoadLibraryExW(p.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH))
                fprintf(stderr, "[godot] %ls not loaded (error %lu)\n", d, (unsigned long)GetLastError());
        }

        s_args.clear();
        s_args.emplace_back("jsp.dll");
        for (int i = 0; i < args.size(); i++) s_args.emplace_back(args[i].utf8().get_data());
        s_argv.clear();
        for (auto& a : s_args) s_argv.push_back(a.data());
        s_argv.push_back(nullptr);

        fprintf(stderr, "[godot] JspGame: starting the game inside Godot, process %lu\n",
                (unsigned long)GetCurrentProcessId());
        const char* mode = getenv("GODOT_RD");
        const bool wants_rd = mode && *mode == '1';
        ft_begin(); /* JSP_FRAME_TIMES */
        if (!rsx_godot_register() && wants_rd) {
            const String dll = String(env.get("GODOT_RD_SHADERC", ""));
            m_start_error =
                String("Godot drawing could not start. Check the 64-bit shaderc_shared.dll and its "
                       "dependencies at ") +
                (dll.is_empty() ? String("(no path given)") : dll) +
                ". See stdout.txt for the compiler or draw engine error. --way bridge works without shaderc.";
            fprintf(stderr, "%s\n", m_start_error.utf8().get_data());
            fprintf(stdout, "[godot] Start failed. No fallback renderer was started.\n");
            fflush(stderr);
            fflush(stdout);
            InterlockedExchange(&s_started, 0);
            return false;
        }
        /* 256 MB reserved for the stack: what every guest thread gets (sys_ppu_thread.c) */
        HANDLE h =
            CreateThread(nullptr, (SIZE_T)256 << 20, game_main, nullptr, STACK_SIZE_PARAM_IS_A_RESERVATION, nullptr);
        if (!h) {
            UtilityFunctions::push_error("JspGame: no game thread");
            return false;
        }
        CloseHandle(h);
        return true;
    }

    /* The game waits until its shader programs are made: (made, all). (0, 0) when it does not wait. Go on asking for
     * bridge_texture(). */
    Vector2i preparing() const
    {
        int a = 0, b = 0;
        return rsx_godot_preparing(&a, &b) ? Vector2i(a, b) : Vector2i();
    }

    void prepare_skip() { rsx_godot_prepare_skip(); }

    /* asks the game to end by itself, as the console's Quit Game does; has_ended() says when it is done */
    void request_stop(const String& why)
    {
        int a, b;
        if (rsx_godot_preparing(&a, &b)) {
            s_not_begun = 1;
            rsx_godot_prepare_skip();
            return;
        }
        static std::string w;
        w = why.utf8().get_data();
        if (s_started && !g_jsp_host_ended) ps3_host_quit(w.c_str());
    }

    bool has_started() const { return s_started != 0; }

    bool has_ended() const { return g_jsp_host_ended != 0; }

    int exit_code() const { return (int)g_jsp_host_exit_code; }

    /* Presents since the start. The game presents most pictures twice, so this is not its picture rate. */
    int frames() const { return (int)ppu_boot_frames_presented(); }

    /* A window in the background (--background) opens without the focus and never stays over other windows. The project
     * opens with Godot's no_focus flag, minimised; here the window goes to its place behind all others. It keeps
     * WS_EX_NOACTIVATE: Windows gives the focus to the next window when the one in use closes, and must not pick this
     * one. WS_EX_APPWINDOW gives it a taskbar button all the same. A click on its picture takes the flag off (play.gd).
     * A window put far outside the screen (x <= -5000: the process of prepare_shaders.gd) has no taskbar button. */
    void place_quiet(int64_t hwnd, int x, int y)
    {
        HWND h = (HWND)(intptr_t)hwnd;
        ShowWindow(h, SW_HIDE); /* hidden for the style change, so the taskbar gives the window its button */
        const LONG_PTR ex = GetWindowLongPtrW(h, GWL_EXSTYLE) & ~(LONG_PTR)(WS_EX_TOPMOST | WS_EX_APPWINDOW);
        SetWindowLongPtrW(h, GWL_EXSTYLE, ex | WS_EX_NOACTIVATE | (x <= -5000 ? WS_EX_TOOLWINDOW : WS_EX_APPWINDOW));
        SetWindowPos(h, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        SetWindowPos(h, HWND_BOTTOM, x, y, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE | SWP_FRAMECHANGED);
        ShowWindow(h, SW_SHOWNOACTIVATE);
        SetWindowPos(h, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    }

    /* The window of a game somebody plays: a normal window, in front with the focus (front), or shown without it. */
    void place_play(int64_t hwnd, int x, int y, bool front)
    {
        HWND h = (HWND)(intptr_t)hwnd;
        ShowWindow(h, SW_HIDE);
        SetWindowLongPtrW(h, GWL_EXSTYLE,
                          GetWindowLongPtrW(h, GWL_EXSTYLE) &
                              ~(LONG_PTR)(WS_EX_NOACTIVATE | WS_EX_TOPMOST | WS_EX_TOOLWINDOW));
        SetWindowPos(h, front ? HWND_NOTOPMOST : HWND_BOTTOM, x, y, 0, 0,
                     SWP_NOSIZE | SWP_FRAMECHANGED | SWP_NOACTIVATE);
        ShowWindow(h, front ? SW_SHOW : SW_SHOWNOACTIVATE);
        if (front) SetForegroundWindow(h);
    }

    bool cursor_hidden() const { return g_pad_cursor_hidden != 0; }

    /* ---- keyboard, mouse buttons and controllers from Godot ---- */
    void input_begin() { InterlockedExchange(&g_godot_input, 1); } /* before start() */

    void input_focus(bool on)
    {
        if (!on)
            for (volatile unsigned char& k : g_godot_key)
                k = 0; /* a key held while switching away must not stay down */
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
        case KEY_UP: return VK_UP;
        case KEY_DOWN: return VK_DOWN;
        case KEY_LEFT: return VK_LEFT;
        case KEY_RIGHT: return VK_RIGHT;
        case KEY_ENTER:
        case KEY_KP_ENTER: return VK_RETURN;
        case KEY_TAB:
        case KEY_BACKTAB: return VK_TAB;
        case KEY_ESCAPE: return VK_ESCAPE;
        case KEY_BACKSPACE: return VK_BACK;
        case KEY_INSERT: return VK_INSERT;
        case KEY_DELETE: return VK_DELETE;
        case KEY_HOME: return VK_HOME;
        case KEY_END: return VK_END;
        case KEY_PAGEUP: return VK_PRIOR;
        case KEY_PAGEDOWN: return VK_NEXT;
        case KEY_SHIFT: return loc == KEY_LOCATION_RIGHT ? VK_RSHIFT : VK_LSHIFT;
        case KEY_CTRL: return loc == KEY_LOCATION_RIGHT ? VK_RCONTROL : VK_LCONTROL;
        case KEY_ALT: return loc == KEY_LOCATION_RIGHT ? VK_RMENU : VK_LMENU;
        case KEY_CAPSLOCK: return VK_CAPITAL;
        case KEY_NUMLOCK: return VK_NUMLOCK;
        case KEY_SCROLLLOCK: return VK_SCROLL;
        case KEY_PAUSE: return VK_PAUSE;
        case KEY_PRINT: return VK_SNAPSHOT;
        case KEY_MENU: return VK_APPS;
        case KEY_KP_ADD: return VK_ADD;
        case KEY_KP_SUBTRACT: return VK_SUBTRACT;
        case KEY_KP_MULTIPLY: return VK_MULTIPLY;
        case KEY_KP_DIVIDE: return VK_DIVIDE;
        case KEY_KP_PERIOD: return VK_DECIMAL;
        }
        /* punctuation and letters outside A-Z depend on the keyboard layout: ask Windows */
        if (c > 32 && c < 0x10000) {
            const SHORT v = VkKeyScanW((WCHAR)c);
            if (v != -1) return v & 255;
        }
        return 0;
    }

    /* plain values, not the event objects: the lookup of an event's class fails in this build of godot-cpp (error text
     * per event) */
    void input_key(int keycode, int location, bool down)
    {
        const int vk = vk_of((Key)keycode, (KeyLocation)location);
        if (!vk) return;
        g_godot_key[vk] = down;
        if (down && cellOskDialog_overlay_active())
            cellOskDialog_overlay_key((unsigned)vk); /* the text panel is up: as d3d12_wndproc */
        if (vk == VK_LSHIFT || vk == VK_RSHIFT) g_godot_key[VK_SHIFT] = down;
        if (vk == VK_LCONTROL || vk == VK_RCONTROL) g_godot_key[VK_CONTROL] = down;
        if (vk == VK_LMENU || vk == VK_RMENU) g_godot_key[VK_MENU] = down;
    }

    /* a typed character (event.unicode), for the text panel */
    void input_char(int c)
    {
        if (c > 0 && c < 0x10000 && cellOskDialog_overlay_active()) cellOskDialog_overlay_char((unsigned)c);
    }

    void input_mouse(int button, bool down)
    {
        switch (button) {
        case MOUSE_BUTTON_LEFT: g_godot_key[VK_LBUTTON] = down; break;
        case MOUSE_BUTTON_RIGHT: g_godot_key[VK_RBUTTON] = down; break;
        case MOUSE_BUTTON_MIDDLE: g_godot_key[VK_MBUTTON] = down; break;
        case MOUSE_BUTTON_XBUTTON1: g_godot_key[VK_XBUTTON1] = down; break;
        case MOUSE_BUTTON_XBUTTON2: g_godot_key[VK_XBUTTON2] = down; break;
        case MOUSE_BUTTON_WHEEL_UP:
            if (down) InterlockedIncrement((volatile LONG*)&g_pad_wheel);
            break;
        case MOUSE_BUTTON_WHEEL_DOWN:
            if (down) InterlockedDecrement((volatile LONG*)&g_pad_wheel);
            break;
        default: break;
        }
    }

    /* true: controllers count only while the window has the focus. The port itself reads them always. */
    bool m_pads_focus = false, m_pads_rest = false;

    void input_pads_need_focus(bool on) { m_pads_focus = on; }

    /* A controller keeps its port for as long as it is connected, also when one before it is pulled out. */
    int m_pad_dev[GIN_PADS] = { -1, -1, -1, -1 };

    void pad_ports(const TypedArray<int>& pads)
    {
        for (int& d : m_pad_dev)
            if (d >= 0 && !pads.has(d)) d = -1;
        for (int i = 0; i < pads.size(); i++) {
            const int dev = pads[i];
            int* free_port = nullptr;
            bool known = false;
            for (int& d : m_pad_dev) {
                known |= d == dev;
                if (d < 0 && !free_port) free_port = &d;
            }
            if (!known && free_port) *free_port = dev;
        }
    }

    void input_end() /* no controller goes on shaking after the game */
    {
        for (const int d : m_pad_dev)
            if (d >= 0) Input::get_singleton()->stop_joy_vibration(d);
    }

    /* Controllers, once per Godot frame: Godot's button names are positions, as XInput's (A = bottom = Cross). */
    void input_poll(int test_pads) /* test_pads: ports that exist without a controller, for scripted presses */
    {
        Input* in = Input::get_singleton();
        pad_ports(in->get_connected_joypads());
        const bool rest = m_pads_focus && !g_godot_focus;
        if (rest && !m_pads_rest) input_end();
        m_pads_rest = rest;
        for (int port = 0; port < GIN_PADS; port++) {
            const int dev = m_pad_dev[port] >= 0 ? m_pad_dev[port] : port;
            if (m_pad_dev[port] < 0 && port >= test_pads) {
                godot_pad_set(port, nullptr);
                continue;
            }
            if (rest) { /* still connected, nothing pressed, no rumble */
                const XINPUT_GAMEPAD none = {};
                unsigned short lo, hi;
                godot_pad_set(port, &none);
                if (godot_pad_rumble(port, &lo, &hi)) in->stop_joy_vibration(dev);
                continue;
            }

            static const struct {
                JoyButton b;
                WORD x;
            } map[] = { { JOY_BUTTON_A, XINPUT_GAMEPAD_A },
                        { JOY_BUTTON_B, XINPUT_GAMEPAD_B },
                        { JOY_BUTTON_X, XINPUT_GAMEPAD_X },
                        { JOY_BUTTON_Y, XINPUT_GAMEPAD_Y },
                        { JOY_BUTTON_LEFT_SHOULDER, XINPUT_GAMEPAD_LEFT_SHOULDER },
                        { JOY_BUTTON_RIGHT_SHOULDER, XINPUT_GAMEPAD_RIGHT_SHOULDER },
                        { JOY_BUTTON_LEFT_STICK, XINPUT_GAMEPAD_LEFT_THUMB },
                        { JOY_BUTTON_RIGHT_STICK, XINPUT_GAMEPAD_RIGHT_THUMB },
                        { JOY_BUTTON_START, XINPUT_GAMEPAD_START },
                        { JOY_BUTTON_BACK, XINPUT_GAMEPAD_BACK },
                        { JOY_BUTTON_DPAD_UP, XINPUT_GAMEPAD_DPAD_UP },
                        { JOY_BUTTON_DPAD_DOWN, XINPUT_GAMEPAD_DPAD_DOWN },
                        { JOY_BUTTON_DPAD_LEFT, XINPUT_GAMEPAD_DPAD_LEFT },
                        { JOY_BUTTON_DPAD_RIGHT, XINPUT_GAMEPAD_DPAD_RIGHT } };

            XINPUT_GAMEPAD g = {};
            for (const auto& m : map)
                if (in->is_joy_button_pressed(dev, m.b)) g.wButtons |= m.x;
            auto axis = [&](JoyAxis a, float s) {
                return (SHORT)(CLAMP(in->get_joy_axis(dev, a) * s, -1.0f, 1.0f) * 32767.0f);
            };
            g.sThumbLX = axis(JOY_AXIS_LEFT_X, 1);
            g.sThumbLY = axis(JOY_AXIS_LEFT_Y, -1); /* Godot: down is positive */
            g.sThumbRX = axis(JOY_AXIS_RIGHT_X, 1);
            g.sThumbRY = axis(JOY_AXIS_RIGHT_Y, -1);
            g.bLeftTrigger = (BYTE)(CLAMP(in->get_joy_axis(dev, JOY_AXIS_TRIGGER_LEFT), 0.0f, 1.0f) * 255.0f);
            g.bRightTrigger = (BYTE)(CLAMP(in->get_joy_axis(dev, JOY_AXIS_TRIGGER_RIGHT), 0.0f, 1.0f) * 255.0f);
            godot_pad_set(port, &g);
            unsigned short lo, hi;
            if (godot_pad_rumble(port, &lo, &hi)) {
                if (lo || hi)
                    in->start_joy_vibration(dev, hi / 65535.0f, lo / 65535.0f, 0);
                else
                    in->stop_joy_vibration(dev);
            }
        }
    }

    /* GODOT_RD=1: draws the game's newest finished frame on Godot's own device, here, and returns its picture. */
    RID m_rd_pic;

    Ref<Texture2D> rd_texture()
    {
        RID r;
        int w = 0, h = 0;
        m_new = false;
        if (m_bridge < 0) return Ref<Texture2D>();
        if (rsx_godot_drain(RenderingServer::get_singleton()->get_rendering_device(), r, w, h)) {
            m_shown++;
            m_new = true;
        }
        if (!r.is_valid()) return Ref<Texture2D>();
        if (m_tex.is_null()) m_tex.instantiate();
        if (r != m_rd_pic) {
            m_tex->set_texture_rd_rid(r);
            m_rd_pic = r;
        }
        return Ref<Texture2D>(m_tex);
    }

    /* HUD-only pictures while a fight runs (GODOT_RD=1): the game's 3D is not drawn; picture_is_hud() tells which kind
     * the last one is */
    void set_hud_only(bool on)
    {
        if (g_godot_rd) rsx_godot_hud_only(on);
    }

    /* a split screen (2 Players): its two halves are drawn by a scene, so HUD-only pictures come there too */
    void set_split_live(bool on)
    {
        if (g_godot_rd) rsx_godot_split_live(on);
    }

    bool picture_is_hud() const { return g_godot_rd && rsx_godot_picture_is_hud(); }

    /* false: the last bridge_texture() call brought the picture again that was up already */
    bool picture_is_other() const { return !g_godot_rd || rsx_godot_picture_is_other(); }

    /* The last bridge_texture() call brought a new picture: draw it (Godot draws nothing by itself in low-processor
     * mode). */
    bool bridge_new() const { return m_new; }

    /* The game's newest finished picture; null before the first one. May be asked more often than there are pictures.
     */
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
                UtilityFunctions::push_error("JspGame: the picture bridge needs Godot's D3D12 driver");
                return Ref<Texture2D>();
            }
            void* native[GBR_SLOTS] = {};
            const int rc = godot_bridge_open(
                (void*)rd->get_driver_resource(RenderingDevice::DRIVER_RESOURCE_LOGICAL_DEVICE, RID(), 0), native);
            if (rc) {
                UtilityFunctions::push_error(rc == 1 ? "JspGame: Godot and the game use different graphics cards"
                                                     : "JspGame: the shared textures did not open");
                return Ref<Texture2D>();
            }
            for (int i = 0; i < GBR_SLOTS; i++) {
                m_rid[i] = rd->texture_create_from_extension(
                    RenderingDevice::TEXTURE_TYPE_2D, RenderingDevice::DATA_FORMAT_R8G8B8A8_UNORM,
                    RenderingDevice::TEXTURE_SAMPLES_1,
                    RenderingDevice::TEXTURE_USAGE_SAMPLING_BIT | RenderingDevice::TEXTURE_USAGE_CAN_COPY_FROM_BIT,
                    (uint64_t)native[i], in.w, in.h, 1, 1);
                if (!m_rid[i].is_valid()) {
                    UtilityFunctions::push_error("JspGame: texture_create_from_extension failed");
                    return Ref<Texture2D>();
                }
            }
            Ref<RDTextureFormat> f;
            f.instantiate();
            f->set_format(RenderingDevice::DATA_FORMAT_R8G8B8A8_UNORM);
            f->set_width(in.w);
            f->set_height(in.h);
            f->set_usage_bits(RenderingDevice::TEXTURE_USAGE_SAMPLING_BIT |
                              RenderingDevice::TEXTURE_USAGE_CAN_COPY_TO_BIT);
            Ref<RDTextureView> view;
            view.instantiate();
            m_own = rd->texture_create(f, view);
            if (!m_own.is_valid()) {
                UtilityFunctions::push_error("JspGame: no picture texture");
                return Ref<Texture2D>();
            }
            m_size = Vector3(in.w, in.h, 1);
            m_tex.instantiate();
            m_tex->set_texture_rd_rid(m_own);
            m_bridge = 1;
        }
        uint32_t in_use = 0;
        for (uint32_t u : m_used) in_use |= u;
        uint64_t v = 0;
        const int s = godot_bridge_take(in_use, &v);
        RenderingDevice* rd = RenderingServer::get_singleton()->get_rendering_device();
        for (uint32_t i = 0; i + 1 < rd->get_captured_timestamps_count(); i++) /* of an earlier frame */
            if (rd->get_captured_timestamp_name(i) == String("jsp_copy") &&
                rd->get_captured_timestamp_name(i + 1) == String("jsp_copied")) {
                const double us =
                    (double)(rd->get_captured_timestamp_gpu_time(i + 1) - rd->get_captured_timestamp_gpu_time(i)) /
                    1000.0;
                m_us_sum += us;
                m_us_n++;
                if (us > m_us_max) m_us_max = us;
                break;
            }
        m_new = s >= 0 && v > m_value;
        if (m_new) {
            m_cur = s;
            m_value = v;
            m_shown++;
            rd->capture_timestamp("jsp_copy");
            rd->texture_copy(m_rid[s], m_own, Vector3(), Vector3(), m_size, 0, 0, 0, 0);
            rd->capture_timestamp("jsp_copied");
            ft_row(FT_GODOT, (uint32_t)v, 0.0, 0.0);
        }
        if (m_new) {
            m_used[2] = m_used[1];
            m_used[1] = m_used[0];
            m_used[0] = 1u << m_cur;
        }
        return m_cur >= 0 ? Ref<Texture2D>(m_tex) : Ref<Texture2D>();
    }

    /* counts and times of the picture's way to Godot; the names depend on the way that draws */
    Dictionary bridge_stats()
    {
        if (g_godot_rd) {
            Dictionary r;
            rsx_godot_stats(r);
            r["shown"] = (int64_t)m_shown;
            r["copied"] = (int64_t)m_shown;
            return r;
        }
        double s[4];
        godot_bridge_stats(s);
        Dictionary d;
        d["copied"] = (int64_t)s[0];
        d["no_free_slot"] = (int64_t)s[1];
        d["shown"] = (int64_t)m_shown;
        d["gpu_us_avg"] = s[2];
        d["gpu_us_max"] = s[3];
        d["godot_us_avg"] = m_us_n ? m_us_sum / (double)m_us_n : -1.0;
        d["godot_us_max"] = m_us_max;
        m_us_sum = m_us_max = 0;
        m_us_n = 0;
        return d;
    }

    /* before Godot quits: gives its textures back; no picture comes after it */
    void bridge_close()
    {
        RenderingDevice* rd = RenderingServer::get_singleton()->get_rendering_device();
        if (m_tex.is_valid()) {
            m_tex->set_texture_rd_rid(RID());
            m_tex.unref();
        }
        if (g_godot_rd) rsx_godot_close();
        ft_end();
        if (rd && m_own.is_valid()) rd->free_rid(m_own);
        m_own = RID();
        for (int i = 0; i < GBR_SLOTS; i++) {
            if (rd && m_rid[i].is_valid()) rd->free_rid(m_rid[i]);
            m_rid[i] = RID();
        }
        m_bridge = -1;
        m_cur = -1;
    }

    /* true: the player sees Godot's stage or will after the loading, so the game's renderer need not load the pack's
     * pictures of it. folder: where the stage's pictures are, "" = as before. After false it loads them when it draws
     * them. */
    void scene_shows_stage(bool on, const String& folder)
    {
        using namespace hd_scene;
        if (!folder.is_empty()) {
            s_reading++;
            std::thread(read_stage, std::filesystem::path(folder.wide_string().get_data())).detach();
        }
        g_hdtex_in_scene = in_scene;
        s_scene_shows = on;
    }

    bool has_hd_pack() const { return g_hdtex_provider && !hd_scene::pictures(g_hdtex_provider).empty(); }

    // Borrow the converted DDS so that the first level need not be copied for the lookup.
    static PackedByteArray hd_picture(const PackedByteArray& original)
    {
        using namespace hd_scene;
        const hdtex_provider* pack = g_hdtex_provider;
        if (!pack || original.size() < 128) return {};
        const uint8_t* p = original.ptr();
        if (memcmp(p, "DDS ", 4) || word(p + 4) != 124 || word(p + 76) != 32 || memcmp(p + 84, "DXT", 3)) return {};
        const uint32_t fmt = p[87] == '1' ? 0x86 : p[87] == '3' ? 0x87 : p[87] == '5' ? 0x88 : 0;
        const uint32_t w = word(p + 16), h = word(p + 12);
        if (!fmt || !w || !h || w > 16384 || h > 16384) return {};
        const size_t size = size_t((w + 3) / 4) * ((h + 3) / 4) * (fmt == 0x86 ? 8 : 16);
        if (size > size_t(original.size() - 128)) return {};

        const Index& table = pictures(pack);
        if (table.empty()) return {};
        const uint64_t hash = hash_level(p + 128, size);
        const auto range = table.equal_range(hash);
        if (range.first == range.second) return {};
        for (auto it = range.first; it != range.second; ++it) {
            const Entry& entry = it->second;
            if (entry.w != w || entry.h != h || entry.fmt != fmt) continue;
            size_t n = 0;
            const char* why = nullptr;
            std::unique_ptr<uint8_t, decltype(&std::free)> data(pack->load(entry.index, &n, &why), &std::free);
            if (!data || !complete(data.get(), n, w, h)) {
                warn_once(hash, !data && why ? why : "bad BC7 file, size or mip levels");
                return {};
            }
            PackedByteArray out;
            out.resize(n);
            if (size_t(out.size()) != n) {
                warn_once(hash, "not enough memory");
                return {};
            }
            memcpy(out.ptrw(), data.get(), n);
            return out;
        }
        warn_once(hash, "size or format does not match");
        return {};
    }

    bone_pose::Solver m_pose;

    Array set_bones(const PackedByteArray& block, int64_t offset, int64_t count, Skeleton3D* skeleton,
                    const PackedInt32Array& map, const PackedInt32Array& up)
    {
        return m_pose.apply(block, offset, count, skeleton, map, up);
    }

    /* the fight as of the last game frame (ll_full in live_link.h); empty = nothing yet, the link is off, or the game
     * was writing it at that moment */
    PackedByteArray live_block()
    {
        PackedByteArray b;
        b.resize(godot_live_size());
        if (!godot_live_copy(b.ptrw())) b.clear();
        return b;
    }

    Ref<AudioStream> audio_stream()
    {
        Ref<JspAudioStream> s;
        s.instantiate();
        return s;
    }

    Dictionary audio_stats()
    {
        double s[5];
        godot_audio_stats(s);
        Dictionary d;
        d["taken"] = (int64_t)s[0];
        d["ready"] = (int64_t)s[1];
        d["shorts"] = (int64_t)s[2];
        d["short_frames"] = (int64_t)s[3];
        d["kept_ready"] = (int64_t)s[4];
        return d;
    }

    bool process_runs(int64_t pid) const /* Godot's own question only knows processes it started itself */
    {
        HANDLE h = OpenProcess(SYNCHRONIZE, FALSE, (DWORD)pid);
        if (!h) return false;
        const bool runs = WaitForSingleObject(h, 0) == WAIT_TIMEOUT;
        CloseHandle(h);
        return runs;
    }

    /* The game is writing its save right now */
    bool saving() const { return ps3_savedata_busy() != 0; }

    /* A safety net for closing: should Godot itself hang while it ends, the process ends ms later, but never while a
     * save is being written. dump: a small file with what every thread was waiting for then, "" = none */
    void end_within(int64_t ms, int64_t code, const String& dump)
    {
        static struct {
            int64_t ms, code;
            std::wstring dump;
        } v;

        v.ms = ms;
        v.code = code;
        v.dump = dump.is_empty() ? std::wstring() : file_name(dump);
        HMODULE m;
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN, (LPCWSTR)&v,
                           &m); /* the library stays loaded for the thread */
        if (HANDLE t = CreateThread(
                nullptr, 0,
                [](void*) -> DWORD {
                    Sleep((DWORD)v.ms);
                    while (ps3_savedata_busy()) Sleep(50);
                    if (!v.dump.empty()) {
                        typedef BOOL(WINAPI * write_t)(HANDLE, DWORD, HANDLE, int, void*, void*, void*);
                        HMODULE h = LoadLibraryW(L"dbghelp.dll");
                        write_t w = h ? (write_t)(void*)GetProcAddress(h, "MiniDumpWriteDump") : nullptr;
                        HANDLE f = w ? CreateFileW(v.dump.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr)
                                     : INVALID_HANDLE_VALUE;
                        if (f != INVALID_HANDLE_VALUE) {
                            /* 0x1000 = MiniDumpWithThreadInfo */
                            w(GetCurrentProcess(), GetCurrentProcessId(), f, 0x1000, nullptr, nullptr, nullptr);
                            CloseHandle(f);
                        }
                    }
                    TerminateProcess(GetCurrentProcess(), (UINT)v.code);
                    return 0;
                },
                nullptr, 0, nullptr))
            CloseHandle(t);
    }

    /* for a second process: runs only when nothing else wants the processor */
    void stay_back() { SetPriorityClass(GetCurrentProcess(), IDLE_PRIORITY_CLASS); }

    /* true: the loading screen before a match stays up until false comes, 90 s at most (JSP_LOAD_HOLD_S) */
    void hold_loading(bool on) { jsp_load_hold(on ? 1 : 0); }

    /* one word of game memory, for tests; 0 before the game has started */
    /* bytes the whole program has asked for: now, and the most so far */
    PackedInt64Array program_memory() const
    {
        PROCESS_MEMORY_COUNTERS m = {};
        m.cb = sizeof m;
        K32GetProcessMemoryInfo(GetCurrentProcess(), &m, sizeof m);
        PackedInt64Array a;
        a.push_back((int64_t)m.PagefileUsage);
        a.push_back((int64_t)m.PeakPagefileUsage);
        return a;
    }

    int64_t guest_u32(int64_t address) const
    {
        if (!vm_base || address < 0 || address > 0xFFFFFFFCll) return 0;
        uint32_t v;
        std::memcpy(&v, vm_base + address, 4);
        return (int64_t)__builtin_bswap32(v);
    }
};

} // namespace godot

static void jsp_initialize(godot::ModuleInitializationLevel level)
{
    if (level != godot::MODULE_INITIALIZATION_LEVEL_SCENE) return;
    /* godot-cpp's own list of classes is empty here: its --gc-sections drops the entries when lld links for MinGW.
     * Without them Godot writes an error for every object of these classes that it hands over. */
    godot::internal::EngineClassRegistration<godot::Object>::callback();
    godot::internal::EngineClassRegistration<godot::RefCounted>::callback();
    godot::internal::EngineClassRegistration<godot::Skeleton3D>::callback();
    godot::internal::EngineClassRegistration<godot::RenderingDevice>::callback();
    godot::internal::EngineClassRegistration<godot::RDTextureFormat>::callback();
    GDREGISTER_CLASS(godot::JspAudioPlayback);
    GDREGISTER_CLASS(godot::JspAudioStream);
    GDREGISTER_CLASS(godot::JspGame);
}

static void jsp_terminate(godot::ModuleInitializationLevel) {}

extern "C" GDExtensionBool GDE_EXPORT jsp_library_init(GDExtensionInterfaceGetProcAddress get_proc_address,
                                                       GDExtensionClassLibraryPtr library,
                                                       GDExtensionInitialization* initialization)
{
    godot::GDExtensionBinding::InitObject init(get_proc_address, library, initialization);
    init.register_initializer(jsp_initialize);
    init.register_terminator(jsp_terminate);
    init.set_minimum_library_initialization_level(godot::MODULE_INITIALIZATION_LEVEL_SCENE);
    return init.init();
}
