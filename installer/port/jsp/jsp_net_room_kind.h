// jsp_net_room_kind.h -- ENHANCEMENT (EXPERIMENTAL rollback lobby): which kind of room each of the game's own Online Battle rooms is (Friendly Match or Rank
// Match), from the scene that drives the game's matching. jsp_net_game.cpp runs the observer in the lobby start only (JSP_ROLLBACK=1, JSP_ROLLBACK_LOBBY=1, no
// role key): an indirect-call hook stamps the scenes' updates and native_poll reads the room the game is in (toolkit patch 7924) and logs each room's kind and
// the scene targets seen in it. In this build the kind is only LOGGED and only read back (jsp_net_room_kind); nothing acts on it. Pure code, host-tested:
// installer/tools/net_room_kind_test.sh. From jamesdwise45-spec's community build (its jsp_net_ranked.h; the ranked rules stay with a later slice).
//
// Evidence and addresses (US 1.00 EBOOT, static analysis):
//   - Ranked and Friendly Match meet in the SAME kind of Matching2 room (the EBOOT imports only SearchRoom, CreateJoinRoom, JoinRoom, LeaveRoom,
//     SetRoomDataExternal, KickoutRoomMember), so the room view (patch 7924) cannot tell them apart. One online battle mode (vtable 0x00878A70).
//   - The scene that drives the game's matching differs: the Friendly Match room scene (vtable 0x008808D0: update 0x00292090, net update 0x002915C8)
//     and its sibling (vtable 0x00880D68: 0x002A95B8, 0x002A8B70), the only two callers of the net front end 0x0044DFBC, which starts the ranked
//     matchmaking op 0x0046F150. ASSUMPTION (TODO-MAPPING): that the sibling is the Rank Match scene is static analysis only. 0x002A8B70 and 0x002915C8
//     are the same instructions, so the sibling may also run in a Friendly flow: hence a room once seen Friendly stays Friendly.
#ifndef JSP_NET_ROOM_KIND_H
#define JSP_NET_ROOM_KIND_H

#include <cstdint>
#include <cstdlib>

namespace jrk {

static const char* const kKeyDetect = "JSP_ROLLBACK_RANKED_DETECT";    // absent: log only (default); 1 = act on the kind (a later slice); 0 = no observer at all
static const char* const kKeyTargets = "JSP_ROLLBACK_RANKED_TG";       // ASSUMPTION (TODO-MAPPING): hex update targets, "ranked1,ranked2;friendly1,friendly2"

inline bool on_flag(const char* v) { return v && v[0] == '1' && !v[1]; }
inline bool off_flag(const char* v) { return v && v[0] == '0' && !v[1]; }

enum class Detect : uint8_t { Off = 0, Log, Act };
inline Detect detect_mode(const char* v) { return off_flag(v) ? Detect::Off : on_flag(v) ? Detect::Act : Detect::Log; }
inline const char* detect_text(Detect d) { return d == Detect::Act ? "on (acts on the room kind)" : d == Detect::Log ? "log only" : "off"; }

// The scene update targets (indirect calls through the scene vtables): seeing one means that scene runs now. A 0 entry is unused and never matches
// (the observer sees NULL indirect calls too).
struct Targets { uint32_t ranked[2] = { 0x002A95B8u, 0x002A8B70u }; uint32_t friendly[2] = { 0x00292090u, 0x002915C8u }; };
// Evidence bits: which target ran (F0 F1 R0 R1); 0 = not a target.
enum : uint8_t { kEvF0 = 1, kEvF1 = 2, kEvR0 = 4, kEvR1 = 8 };
inline uint8_t evidence_of(const Targets& tg, uint32_t t)
{
    if (!t) return 0;
    return (uint8_t)((t == tg.friendly[0] ? kEvF0 : 0) | (t == tg.friendly[1] ? kEvF1 : 0) | (t == tg.ranked[0] ? kEvR0 : 0) | (t == tg.ranked[1] ? kEvR1 : 0));
}
inline bool ev_ranked(uint8_t e) { return (e & (kEvR0 | kEvR1)) != 0; }
inline bool ev_friendly(uint8_t e) { return (e & (kEvF0 | kEvF1)) != 0; }
// "a,b;c,d" (hex, 0x optional; one or two per side, nonzero, no target on both sides). False (t unchanged) when it does not read as that.
inline bool parse_targets(const char* s, Targets* t)
{
    if (!s || !*s) return false;
    Targets n; n.ranked[0] = n.ranked[1] = n.friendly[0] = n.friendly[1] = 0;
    uint32_t* side = n.ranked; int k = 0;
    for (const char* q = s;;) {
        char* e = nullptr;
        const unsigned long v = std::strtoul(q, &e, 16);
        if (e == q || !v || v > 0xFFFFFFFFul || k >= 2) return false;
        side[k++] = (uint32_t)v;
        if (*e == ',') { q = e + 1; continue; }
        if (*e == ';' && side == n.ranked) { side = n.friendly; k = 0; q = e + 1; continue; }
        if (*e) return false;
        break;
    }
    if (!n.ranked[0] || !n.friendly[0]) return false;
    for (uint32_t r : n.ranked) for (uint32_t f : n.friendly) if (r && r == f) return false;
    *t = n;
    return true;
}

enum class Kind : uint8_t { Unknown = 0, Friendly, Ranked };
inline const char* kind_text(Kind k) { return k == Kind::Ranked ? "ranked" : k == Kind::Friendly ? "friendly" : "unknown"; }

// A scene counts while its update ran in the last kFreshMs (a stamp newer than `now`, a read race, has age 0). Both fresh: Friendly wins (a Friendly
// room scene is never part of the Rank Match flow by the static evidence; the sibling may be part of a Friendly one). Neither: Unknown.
constexpr uint64_t kFreshMs = 2000;
inline bool fresh(uint64_t now, uint64_t ts) { return ts && (ts >= now || now - ts < kFreshMs); }
inline Kind kind_now(uint64_t now, uint64_t ranked_ms, uint64_t friendly_ms)
{
    if (fresh(now, friendly_ms)) return Kind::Friendly;
    return fresh(now, ranked_ms) ? Kind::Ranked : Kind::Unknown;
}
// The kind of the native room this game is in, for that room's whole life: Friendly as soon as the Friendly scene was seen in it (then for good), Ranked
// while only the ranked scene was seen. A new room (or none) starts Unknown. ev = the evidence bits seen while in this room (for the log).
struct RoomKind {
    uint64_t room = 0; Kind kind = Kind::Unknown; uint8_t ev = 0;
    // true when the kind changed (one log line)
    bool see(uint64_t r, Kind now, uint8_t evidence = 0)
    {
        if (r != room) { room = r; kind = Kind::Unknown; ev = 0; }
        if (!r) return false;
        ev |= evidence;
        if (kind == Kind::Friendly || now == Kind::Unknown || now == kind) return false;   // Friendly is final
        kind = now;
        return true;
    }
};
// The kind the rules use: the detected one only when the detection acts.
inline Kind effective(Kind k, Detect d) { return d == Detect::Act ? k : Kind::Unknown; }

enum class Reaction : uint8_t { None, LogOnly };
// The room's kind changed while this PC is in it (with or without a link): never a close, never a give-up.
inline Reaction on_kind_change(Kind before, Kind after) { return before == after ? Reaction::None : Reaction::LogOnly; }

}  // namespace jrk

#endif  // JSP_NET_ROOM_KIND_H
