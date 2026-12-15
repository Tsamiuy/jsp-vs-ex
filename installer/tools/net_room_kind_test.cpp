// Host test of installer/port/jsp/jsp_net_room_kind.h (the rollback lobby's room-kind observer, log only). From jamesdwise45-spec's community build
// (its net_ranked_test.cpp, the room-kind cases). No game: build with any C++20 compiler and run.
//   bash installer/tools/net_room_kind_test.sh
#include "../port/jsp/jsp_net_room_kind.h"
#include <cstdio>
#include <cstring>
#include <initializer_list>
static int fails = 0, checks = 0;
#define CHECK(c) do { checks++; if (!(c)) { std::printf("FAIL line %d: %s\n", __LINE__, #c); fails++; } } while (0)

int main()
{
    using namespace jrk;
    // ---- switches ----
    CHECK(on_flag("1") && !on_flag("0") && !on_flag("") && !on_flag(nullptr) && !on_flag("11") && !on_flag("yes"));
    CHECK(off_flag("0") && !off_flag("1") && !off_flag(nullptr) && !off_flag(""));
    // JSP_ROLLBACK_RANKED_DETECT: absent or anything else = log only (the default), 1 = act, 0 = no observer
    CHECK(detect_mode(nullptr) == Detect::Log && detect_mode("") == Detect::Log && detect_mode("2") == Detect::Log && detect_mode("yes") == Detect::Log);
    CHECK(detect_mode("1") == Detect::Act && detect_mode("0") == Detect::Off);
    CHECK(std::strstr(detect_text(Detect::Log), "log only") && std::strstr(detect_text(Detect::Off), "off"));
    // log only (and off): whatever was detected, a rule sees Unknown
    for (Kind k : {Kind::Unknown, Kind::Friendly, Kind::Ranked})
        for (Detect d : {Detect::Off, Detect::Log}) CHECK(effective(k, d) == Kind::Unknown);
    CHECK(effective(Kind::Ranked, Detect::Act) == Kind::Ranked && effective(Kind::Friendly, Detect::Act) == Kind::Friendly);

    // ---- the scene targets (ASSUMPTION, TODO-MAPPING) and the evidence bits ----
    { Targets t; CHECK(t.ranked[0] == 0x002A95B8u && t.ranked[1] == 0x002A8B70u && t.friendly[0] == 0x00292090u && t.friendly[1] == 0x002915C8u);
      CHECK(evidence_of(t, 0x00292090u) == kEvF0 && evidence_of(t, 0x002915C8u) == kEvF1 && evidence_of(t, 0x002A95B8u) == kEvR0 && evidence_of(t, 0x002A8B70u) == kEvR1);
      CHECK(evidence_of(t, 0) == 0 && evidence_of(t, 0x00292094u) == 0);
      CHECK(ev_friendly(kEvF1) && !ev_friendly(kEvR0) && ev_ranked(kEvR1) && !ev_ranked(kEvF0)); }
    { Targets t; CHECK(parse_targets("2A95B8,2A8B70;292090,2915C8", &t) && t.ranked[1] == 0x2A8B70u && t.friendly[1] == 0x2915C8u); }
    {   // one target per side leaves the second 0, and a 0 target never matches (a NULL indirect call is not "the ranked scene")
        Targets t; CHECK(parse_targets("0x1000;0x2000", &t) && t.ranked[0] == 0x1000u && t.ranked[1] == 0 && t.friendly[0] == 0x2000u && t.friendly[1] == 0);
        CHECK(evidence_of(t, 0) == 0 && evidence_of(t, 0x1000u) == kEvR0 && evidence_of(t, 0x2000u) == kEvF0);
    }
    { Targets t; CHECK(!parse_targets("", &t) && !parse_targets(nullptr, &t) && !parse_targets("1000", &t) && !parse_targets("1000;", &t) && !parse_targets("1,2,3;4", &t)
                       && !parse_targets("x;y", &t) && !parse_targets("1;2;3", &t) && !parse_targets("0;5", &t) && !parse_targets("5;0", &t) && !parse_targets("5,0;6", &t)
                       && !parse_targets("5;5", &t) && !parse_targets("5,6;7,6", &t) && t.ranked[0] == 0x002A95B8u); }

    // ---- the room's kind ----
    CHECK(kind_now(10000, 0, 0) == Kind::Unknown);
    CHECK(kind_now(10000, 9500, 0) == Kind::Ranked);
    CHECK(kind_now(10000, 0, 9990) == Kind::Friendly);
    CHECK(kind_now(10000, 7000, 0) == Kind::Unknown);                  // stale (> kFreshMs)
    CHECK(kind_now(10000, 10000 - kFreshMs, 0) == Kind::Unknown && kind_now(10000, 10000 - kFreshMs + 1, 0) == Kind::Ranked);   // the edge
    CHECK(kind_now(10000, 9999, 9000) == Kind::Friendly);              // both fresh: Friendly wins, however recent the ranked stamp
    CHECK(kind_now(10000, 12000, 0) == Kind::Ranked);                  // a stamp newer than `now` (read race) is fresh, not "from the future"
    CHECK(kind_now(10000, 0, 10001) == Kind::Friendly);
    {   // Friendly is final for the room's life
        RoomKind rk;
        CHECK(!rk.see(0, Kind::Ranked, kEvR0) && rk.kind == Kind::Unknown && rk.ev == 0);   // no room: nothing
        CHECK(rk.see(41, Kind::Friendly, kEvF0) && rk.kind == Kind::Friendly);
        CHECK(!rk.see(41, Kind::Ranked, kEvR1) && rk.kind == Kind::Friendly);              // a ranked stamp later in a Friendly room: still Friendly
        CHECK(rk.ev == (kEvF0 | kEvR1));                                                   // ... but both targets are in the evidence (the log)
        for (int i = 0; i < 100; i++) CHECK(!rk.see(41, i & 1 ? Kind::Ranked : Kind::Unknown) && rk.kind == Kind::Friendly);
        CHECK(!rk.see(42, Kind::Unknown) && rk.kind == Kind::Unknown && rk.ev == 0);       // another room starts unknown
        CHECK(rk.see(42, Kind::Ranked, kEvR0) && rk.kind == Kind::Ranked);                 // only the ranked scene: Ranked ...
        CHECK(!rk.see(42, Kind::Unknown) && rk.kind == Kind::Ranked);                      // ... the fight hides both scenes: the kind stays
        CHECK(rk.see(42, Kind::Friendly, kEvF0) && rk.kind == Kind::Friendly);             // ... the Friendly scene shows up: Friendly, for good
        CHECK(!rk.see(42, Kind::Ranked) && rk.kind == Kind::Friendly);
        CHECK(!rk.see(0, Kind::Unknown) && rk.kind == Kind::Unknown && rk.room == 0);
    }
    // a change of kind is logged only, never a close or a give-up, whichever way it goes
    for (Kind a : {Kind::Unknown, Kind::Friendly, Kind::Ranked})
        for (Kind b : {Kind::Unknown, Kind::Friendly, Kind::Ranked})
            CHECK(on_kind_change(a, b) == (a == b ? Reaction::None : Reaction::LogOnly));
    CHECK(!std::strcmp(kind_text(Kind::Friendly), "friendly") && !std::strcmp(kind_text(Kind::Ranked), "ranked") && !std::strcmp(kind_text(Kind::Unknown), "unknown"));
    // the export's numbering (jsp_net_room_kind: 0 unknown, 1 Friendly, 2 Ranked)
    CHECK((int)Kind::Unknown == 0 && (int)Kind::Friendly == 1 && (int)Kind::Ranked == 2);

    std::printf("%s: %d checks, %d failed\n", fails ? "FAIL" : "ok", checks, fails);
    return fails ? 1 : 0;
}
