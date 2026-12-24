// ENHANCEMENT (Discord status): off unless JSP_DISCORD_APP_ID is set in play_settings.txt. A background thread connects to the local
// Discord app over its IPC pipe (\\.\pipe\discord-ipc-0..9, the Discord client's RPC transport; no network access of our own, no SDK
// DLL) and keeps the player's activity up to date (the texts are built in jsp_discord_state.h). The large picture is the application's
// asset "logo". JSP_DISCORD_LOG=1 writes every change to the log, with or without Discord. No Join or Invite. Nothing here writes game
// or online state.
#include "jsp_discord.h"
#include "jsp_discord_state.h"
#include <cstdio>
#include <cstring>
#include <ctime>
#include <string>
#include <thread>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

extern "C" int jsp_setting_get(const char* key, char* out, int n);
extern "C" volatile int g_ko_track;   // jsp_game.cpp: 1 while a rollback session runs
// the runtime's Matching2 emulation (toolkit patch 7924), any thread
extern "C" int ps3_np_matching2_room(uint64_t* room, int* members, int* max, int* is_owner, char* peer, int peer_n);

namespace {

std::string setting(const char* k) { char b[256] = {}; return jsp_setting_get(k, b, sizeof b) ? std::string(b) : std::string(); }
std::string esc(const std::string& s)
{
    std::string o;
    for (char c : s) {
        if (c == '"' || c == '\\') o += '\\';
        if ((unsigned char)c >= 0x20) o += c;
    }
    return o;
}

jdp::Online read_online()
{
    jdp::Online o;
    uint64_t room = 0;
    o.m2 = ps3_np_matching2_room(&room, &o.members, &o.max, &o.owner, nullptr, 0);
    o.room = room;
    o.session = g_ko_track != 0;
    return o;
}

class Ipc {
public:
    bool connected() const { return h_ != INVALID_HANDLE_VALUE; }
    bool connect(const std::string& app_id)
    {
        for (int i = 0; i < 10 && !connected(); i++) {
            char p[64]; std::snprintf(p, sizeof p, "\\\\.\\pipe\\discord-ipc-%d", i);
            h_ = CreateFileA(p, GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
        }
        if (!connected()) return false;
        if (!send(0, "{\"v\":1,\"client_id\":\"" + esc(app_id) + "\"}")) return false;
        std::string ready;
        for (int t = 0; t < 50 && ready.empty(); t++) { if (!poll(&ready)) break; if (ready.empty()) Sleep(20); }
        if (ready.find("\"READY\"") == std::string::npos) { std::fprintf(stderr, "[discord] no READY from the Discord app (wrong JSP_DISCORD_APP_ID?): %.200s\n", ready.c_str()); close(); return false; }
        return true;
    }
    void close() { if (connected()) CloseHandle(h_); h_ = INVALID_HANDLE_VALUE; }
    bool send(int op, const std::string& json)
    {
        std::string f(8, '\0');
        const uint32_t o = (uint32_t)op, n = (uint32_t)json.size();
        std::memcpy(&f[0], &o, 4); std::memcpy(&f[4], &n, 4); f += json;
        DWORD w = 0;
        if (!WriteFile(h_, f.data(), (DWORD)f.size(), &w, nullptr) || w != f.size()) { close(); return false; }
        return true;
    }
    // One frame if one is waiting (never blocks): out = its JSON. False when the pipe is gone.
    bool poll(std::string* out)
    {
        out->clear();
        DWORD avail = 0;
        if (!PeekNamedPipe(h_, nullptr, 0, nullptr, &avail, nullptr)) { close(); return false; }
        if (avail < 8) return true;
        uint32_t hdr[2]; DWORD r = 0;
        if (!ReadFile(h_, hdr, 8, &r, nullptr) || r != 8 || hdr[1] > (1u << 20)) { close(); return false; }
        out->resize(hdr[1]);
        for (DWORD got = 0; got < hdr[1]; got += r) if (!ReadFile(h_, &(*out)[got], hdr[1] - got, &r, nullptr) || !r) { close(); return false; }
        if (hdr[0] == 2) { close(); return false; }   // CLOSE from Discord
        if (hdr[0] == 3) send(4, *out);               // PING -> PONG
        return true;
    }
private:
    HANDLE h_ = INVALID_HANDLE_VALUE;
};

// The "activity" object of SET_ACTIVITY.
std::string activity_json(const jdp::Activity& a, uint64_t start_s)
{
    std::string j = "{\"details\":\"" + esc(a.details) + "\"";
    if (!a.state.empty()) j += ",\"state\":\"" + esc(a.state) + "\"";
    j += ",\"timestamps\":{\"start\":" + std::to_string(a.start ? a.start : start_s) + "}";
    j += ",\"assets\":{\"large_image\":\"logo\",\"large_text\":\"J-Stars Victory VS EX\"}";
    if (!a.party_id.empty()) j += ",\"party\":{\"id\":\"" + esc(a.party_id) + "\",\"size\":[" + std::to_string(a.size) + "," + std::to_string(a.max) + "]}";
    j += ",\"instance\":false}";
    return j;
}

void run(std::string app_id, bool log)
{
    const uint64_t start_s = (uint64_t)time(nullptr);
    Ipc ipc; int nonce = 0; std::string sent, logged; ULONGLONG last_sent = 0, next_try = 0;
    bool accepted = false;
    jdp::Track track;
    jdp::FightClock clock;
    JspPresenceRaw last_fight;   // the last update with the fight HUD up (hold_fight)
    for (;; Sleep(2000)) {
        const ULONGLONG now = GetTickCount64();
        if (!app_id.empty() && !ipc.connected() && now >= next_try) {
            next_try = now + 15000;
            if (ipc.connect(app_id)) { std::fprintf(stderr, "[discord] connected to the Discord app\n"); sent.clear(); }
        }
        std::string f;
        while (ipc.connected() && ipc.poll(&f) && !f.empty()) {
            if (f.find("\"evt\":\"ERROR\"") != std::string::npos) std::fprintf(stderr, "[discord] error from the Discord app: %.300s\n", f.c_str());
            else if (!accepted && f.find("\"SET_ACTIVITY\"") != std::string::npos) { accepted = true; std::fprintf(stderr, "[discord] activity accepted by the Discord app\n"); }
        }
        JspPresenceRaw r; jsp_game_presence(&r);
        const jdp::Online o = read_online();
        jdp::note(track, r, o);
        uint64_t fight_s = jdp::fight_start(clock, r.fight != 0, jdp::lineup_sig(r), now, (uint64_t)time(nullptr));
        if (r.fight) last_fight = r;
        else if (last_fight.fight && jdp::hold_fight(clock, r, now)) { const int paused = r.paused; r = last_fight; r.paused = paused; fight_s = clock.start_s; }
        const jdp::Activity act = jdp::build(r, o, track, fight_s);
        const std::string j = activity_json(act, start_s);
        if (log && j != logged) {
            logged = j;
            std::fprintf(stderr, "[discord] status: details=\"%s\" state=\"%s\" party=%d/%d\n", act.details.c_str(), act.state.c_str(), act.size, act.max);
        }
        // only on a change (Discord limits how often it takes updates), and once a minute to keep it
        if (ipc.connected() && (j != sent || now - last_sent > 60000)) {
            sent = j; last_sent = now;
            ipc.send(1, "{\"cmd\":\"SET_ACTIVITY\",\"args\":{\"pid\":" + std::to_string(GetCurrentProcessId()) + ",\"activity\":" + j +
                            "},\"nonce\":\"" + std::to_string(++nonce) + "\"}");
        }
    }
}

}  // namespace

extern "C" void jsp_discord_start(void)
{
    const std::string id = jdp::presence_app_id(setting("JSP_DISCORD"), setting("JSP_DISCORD_APP_ID"));
    const bool log = setting("JSP_DISCORD") != "0" && setting("JSP_DISCORD_LOG") == "1";
    if (id.empty() && !log) return;
    jsp_game_presence_on();
    std::fprintf(stderr, "[discord] status on (%s%s)\n", id.empty() ? "no application ID: log only" : "Discord", log && !id.empty() ? " and log" : "");
    std::thread(run, id, log).detach();
}
#else
extern "C" void jsp_discord_start(void) {}
#endif
