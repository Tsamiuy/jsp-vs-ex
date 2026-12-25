// ENHANCEMENT (Discord status): the pure parts of jsp_discord.cpp, no Windows and no game state, so a host test can check them
// (installer/tools/discord_test.sh). Taken from the Discord presence of the online drafts #248 / #249, without Join / Invite.
#pragma once
#include "jsp_discord.h"
#include "jsp_unit_names.h"
#include <cstdint>
#include <string>

namespace jdp {

// An application ID is a nonzero, unsigned 64-bit Discord snowflake. "" = no status on Discord.
inline std::string presence_app_id(const std::string& enabled, const std::string& id)
{
    if (enabled == "0" || id.empty()) return {};
    uint64_t value = 0;
    for (char c : id) {
        if (c < '0' || c > '9') return {};
        const unsigned digit = static_cast<unsigned>(c - '0');
        if (value > (UINT64_MAX - digit) / 10) return {};
        value = value * 10 + digit;
    }
    return value ? id : std::string();
}
constexpr size_t kTextMax = 128;     // Discord's limit for details / state

// By stage select's value, the same order as the Training menu's stage list (feat_training_swap.cpp).
inline const char* stage_name(int i)
{
    static const char* const k[12] = {
        "Planet Namek", "Hidden Leaf Village", "Alabasta", "Vegetable Sky", "Penguin Village", "Kameari Police Station",
        "Temple of Athena", "Soul Society", "Inferno Crags", "Dark Tournament Stadium", "Tenraikyousintojo", "Yoshiwara Paradise"};
    return i >= 0 && i < 12 ? k[i] : nullptr;
}

// The online side, read each update: the runtime's Matching2 room (patch 7924) and whether a rollback session runs.
struct Online {
    int m2 = 0;                    // ps3_np_matching2_room: 0 no started context, 1 started outside a room, 2 in a room
    unsigned long long room = 0;   // the room id (m2 == 2)
    int members = 0, max = 0;      // members in the room, its slots
    int owner = 0;                 // this game created the room
    int session = 0;               // a rollback session runs the fight
};

// What happened in the current room: "After an online match" needs to know a fight was seen there.
struct Track { unsigned long long room = 0; bool fought = false; };
inline void note(Track& t, const JspPresenceRaw& r, const Online& o)
{
    if (o.m2 != 2 || !o.room) { t = Track{}; return; }
    if (o.room != t.room) { t.room = o.room; t.fought = false; }
    if (r.fight) t.fought = true;
}

enum class Phase { Offline, OnlineMenu, Hosting, Room, Select, Fight, After };
inline Phase phase(const JspPresenceRaw& r, const Online& o, const Track& t)
{
    if (o.m2 == 2) {
        if (r.fight) return Phase::Fight;
        if (r.charsel || r.stagesel) return Phase::Select;
        if (t.fought && t.room == o.room) return Phase::After;
        if (o.members < 2 && o.owner) return Phase::Hosting;
        return Phase::Room;
    }
    // a started context can outlive the online menus, so the main menu list wins over it
    if (o.m2 == 1 && !r.fight && !r.charsel && !r.stagesel && !r.title && !r.main_list) return Phase::OnlineMenu;
    return Phase::Offline;
}

// One team of the fight: leader, then partner, joined with ", " (some names hold a "&"); with_support adds " (+Support)". "" when no fighter has a known name.
inline std::string team_text(const JspPresenceRaw& r, int team, bool with_support)
{
    std::string t, sup;
    const int n = r.units < 0 ? 0 : r.units > 6 ? 6 : r.units;
    for (int role : {1, 2})
        for (int i = 0; i < n; i++) {
            if (r.u_team[i] != team || r.u_role[i] != role) continue;
            const char* nm = jnames::fighter_name(r.u_chr[i]);
            if (!nm) continue;
            if (!t.empty()) t += ", ";
            t += nm;
        }
    for (int i = 0; i < n && with_support; i++)
        if (r.u_team[i] == team && r.u_role[i] == 3) {
            const char* nm = jnames::fighter_name(r.u_chr[i]);   // a fighter in the Support slot, or a Support (200+)
            if (!nm) nm = jnames::support_name(r.u_chr[i]);
            if (nm) { sup = nm; break; }
        }
    if (!t.empty() && !sup.empty()) t += " (+" + sup + ")";
    return t;
}
// "Luffy, Naruto vs Goku, Ichigo", red first, with the Supports when that fits; "" when a team is unknown.
inline std::string matchup(const JspPresenceRaw& r)
{
    for (bool sup : {true, false}) {
        const std::string a = team_text(r, 0, sup), b = team_text(r, 1, sup);
        if (a.empty() || b.empty()) return {};
        const std::string s = a + " vs " + b;
        if (s.size() <= kTextMax) return s;
    }
    return {};
}
// Who is in the fight, as one number (0 = no units): a new line-up starts a new fight for the timer.
inline uint32_t lineup_sig(const JspPresenceRaw& r)
{
    uint32_t h = 2166136261u;
    const int n = r.units < 0 ? 0 : r.units > 6 ? 6 : r.units;
    for (int i = 0; i < n; i++)
        for (int v : {r.u_chr[i], r.u_team[i], r.u_role[i]}) { h ^= (uint32_t)v; h *= 16777619u; }
    return n ? (h ? h : 1u) : 0u;
}

// The fight's elapsed-time start. A fight starts when the HUD comes up after none for `gap` ms (cut-ins hide it for less), or when the
// line-up changes. Returns the fight's start (seconds), 0 outside a fight.
struct FightClock { bool in = false; uint64_t start_s = 0, last_ms = 0; uint32_t sig = 0; };
inline uint64_t fight_start(FightClock& c, bool fight, uint32_t sig, uint64_t now_ms, uint64_t now_s, uint64_t gap = 10000)
{
    if (!fight) {
        if (c.in && now_ms - c.last_ms >= gap) c.in = false;
        return 0;
    }
    if (!c.in || now_ms - c.last_ms >= gap || (sig && c.sig && sig != c.sig)) { c.start_s = now_s; c.sig = 0; }
    c.in = true; c.last_ms = now_ms;
    if (sig) c.sig = sig;
    return c.start_s;
}
// Keep showing the fight while the HUD is gone for a moment and no other screen is up, so the profile does not flip back and forth, and
// for as long as the pause menu is up (the pause does not count towards a new fight).
inline bool hold_fight(FightClock& c, const JspPresenceRaw& r, uint64_t now_ms, uint64_t hold = 6000)
{
    if (!r.fight && c.in && r.paused) { c.last_ms = now_ms; return true; }
    return !r.fight && c.in && !r.charsel && !r.stagesel && !r.title && !r.main_list && now_ms - c.last_ms < hold;
}

// The offline mode: Training, or the main menu entry that was opened (only the tested rows are named).
inline const char* offline_mode(const JspPresenceRaw& r)
{
    if (r.training) return "Training";
    if (r.menu_row == 0) return "J-Adventure";
    if (r.menu_row == 3) return "Free Battle";
    return "Offline battle";
}

struct Activity {
    std::string details, state, party_id;
    int size = 0, max = 0;
    uint64_t start = 0;   // the elapsed-time start (unix seconds): the fight's in a fight, 0 = the caller's session start
};

// The activity for one update. fight_s: the fight's start (fight_start; 0 = none). The other player's online name is never shown.
inline Activity build(const JspPresenceRaw& r, const Online& o, const Track& t, uint64_t fight_s = 0)
{
    Activity a;
    const Phase ph = phase(r, o, t);
    if (r.fight) {
        const std::string m = matchup(r);
        a.details = r.paused ? "Paused" : m.empty() ? "In battle" : m;
        a.state = (ph == Phase::Fight || o.session) ? "Online match" : offline_mode(r);
        if (r.ko[0] >= 0 && r.ko[1] >= 0 && r.ko[0] <= 20 && r.ko[1] <= 20)
            a.state += " - " + std::to_string(r.ko[0]) + "-" + std::to_string(r.ko[1]) + " KOs";
        // Training's Quick Select changes the stage without stage select, so no stage there
        if (const char* st = r.training ? nullptr : stage_name(r.stage)) a.state += std::string(" - ") + st;
        a.start = fight_s;
    } else {
        switch (ph) {
        case Phase::Select: a.details = r.stagesel ? "Online stage select" : "Online character select"; break;
        case Phase::After: a.details = "After an online match"; break;
        case Phase::Hosting: a.details = "Hosting an online room"; a.state = "Waiting for an opponent"; break;
        case Phase::Room: a.details = "In an online room"; break;
        case Phase::OnlineMenu: a.details = "Online Battle menu"; break;
        default:
            if (r.charsel) a.details = "Character select";
            else if (r.stagesel) a.details = "Stage select";
            else if (r.title) a.details = "Title screen";
            else if (r.main_list) a.details = "Main menu";
            else if (r.menu) a.details = r.training ? "Training menu" : "In the menus";
            else a.details = "Loading";
            if (r.charsel || r.stagesel) a.state = offline_mode(r);
        }
    }
    if (o.m2 == 2 && o.room) {   // the room is the party: both games show the same id, so Discord groups them
        a.max = o.max > 0 ? o.max : 2;
        a.size = o.members < 1 ? 1 : o.members > a.max ? a.max : o.members;
        a.party_id = "jsp-room-" + std::to_string(o.room);
    }
    return a;
}

}  // namespace jdp
