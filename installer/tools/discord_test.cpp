// Host test of the Discord status texts (installer/port/jsp/jsp_discord_state.h). No game, no Discord: run installer/tools/discord_test.sh.
#include "../port/jsp/jsp_discord_state.h"
#include <cstdio>
#include <string>

static int g_fail = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL line %d: %s\n", __LINE__, #c); g_fail = 1; } } while (0)

static void unit(JspPresenceRaw& r, int chr, int team, int role)
{
    r.u_chr[r.units] = chr; r.u_team[r.units] = team; r.u_role[r.units] = role; r.units++;
}

int main()
{
    using namespace jdp;
    // the application ID
    CHECK(presence_app_id("", "").empty());
    CHECK(presence_app_id("0", "123456789012345678").empty());
    CHECK(presence_app_id("", "123456789012345678") == "123456789012345678");
    CHECK(presence_app_id("1", "12a").empty() && presence_app_id("1", "0").empty() && presence_app_id("1", "99999999999999999999").empty());

    Online off;
    Track t;
    // menus
    JspPresenceRaw r;
    CHECK(build(r, off, t).details == "Loading");
    r.title = 1; r.menu = 1;
    CHECK(build(r, off, t).details == "Title screen");
    r = JspPresenceRaw{}; r.menu = 1; r.main_list = 1;
    CHECK(build(r, off, t).details == "Main menu");
    r.main_list = 0; r.charsel = 1; r.menu_row = 3;
    CHECK(build(r, off, t).details == "Character select" && build(r, off, t).state == "Free Battle");
    r.charsel = 0; r.stagesel = 1;
    CHECK(build(r, off, t).details == "Stage select");

    // an offline 2v2 fight: names, mode, KOs, stage
    JspPresenceRaw f;
    f.fight = 1; f.menu_row = 3; f.stage = 0;
    unit(f, 0, 0, 1); unit(f, 4, 0, 2); unit(f, 7, 1, 1); unit(f, 15, 1, 2);
    Activity a = build(f, off, t, 1000);
    CHECK(a.details == "Luffy, Naruto vs Goku, Ichigo");
    CHECK(a.state == "Free Battle - Planet Namek" && a.start == 1000 && a.party_id.empty());
    f.ko[0] = 2; f.ko[1] = 1;
    CHECK(build(f, off, t).state == "Free Battle - 2-1 KOs - Planet Namek");
    f.training = 1;
    CHECK(build(f, off, t).state == "Training - 2-1 KOs");
    f.training = 0; f.stage = -1; f.ko[0] = f.ko[1] = -1;
    CHECK(build(f, off, t).state == "Free Battle");
    f.paused = 1;
    a = build(f, off, t, 1000);
    CHECK(a.details == "Paused" && a.state == "Free Battle" && a.start == 1000);
    f.paused = 0;
    unit(f, 200, 0, 3); unit(f, 201, 1, 3);
    CHECK(build(f, off, t).details == "Luffy, Naruto (+Neuro) vs Goku, Ichigo (+Kumagawa)");
    JspPresenceRaw u; u.fight = 1;
    CHECK(build(u, off, t).details == "In battle");
    CHECK(stage_name(11) && std::string(stage_name(11)) == "Yoshiwara Paradise" && !stage_name(12) && !stage_name(-1));

    // an online room
    Online o; o.m2 = 1;
    JspPresenceRaw m; m.menu = 1;
    CHECK(build(m, o, t).details == "Online Battle menu");
    m.main_list = 1;
    CHECK(build(m, o, t).details == "Main menu");   // a context that outlives the online menus
    m.main_list = 0;
    o.m2 = 2; o.room = 42; o.members = 1; o.max = 2; o.owner = 1;
    note(t, m, o);
    a = build(m, o, t);
    CHECK(a.details == "Hosting an online room" && a.state == "Waiting for an opponent" && a.party_id == "jsp-room-42" && a.size == 1 && a.max == 2);
    o.members = 2;
    CHECK(build(m, o, t).details == "In an online room");
    m.charsel = 1;
    CHECK(build(m, o, t).details == "Online character select");
    f.units = 4; note(t, f, o);
    a = build(f, o, t);
    CHECK(a.state == "Online match" && a.size == 2);
    m.charsel = 0; note(t, m, o);
    CHECK(build(m, o, t).details == "After an online match");
    o.room = 43; note(t, m, o);
    CHECK(build(m, o, t).details == "In an online room");
    Online s; s.session = 1;
    CHECK(build(f, s, Track{}).state == "Online match");

    // the fight's timer: one start per fight, a short gap keeps the fight on the profile
    FightClock c;
    CHECK(fight_start(c, true, 1, 1000, 100) == 100);
    CHECK(fight_start(c, true, 1, 3000, 102) == 100);
    JspPresenceRaw gap;
    CHECK(fight_start(c, false, 0, 5000, 104) == 0 && hold_fight(c, gap, 5000));
    CHECK(!hold_fight(c, gap, 20000));
    gap.main_list = 1;
    CHECK(!hold_fight(c, gap, 5000));
    CHECK(fight_start(c, true, 1, 6000, 105) == 100);
    CHECK(fight_start(c, true, 2, 8000, 107) == 107);      // a new line-up
    CHECK(fight_start(c, false, 0, 30000, 129) == 0);
    CHECK(fight_start(c, true, 2, 31000, 130) == 130);     // the same line-up after a long gap
    JspPresenceRaw p; p.paused = 1;
    for (uint64_t ms = 33000; ms <= 61000; ms += 2000) CHECK(fight_start(c, false, 0, ms, ms / 1000) == 0 && hold_fight(c, p, ms));
    CHECK(fight_start(c, true, 2, 62000, 161) == 130);     // a long pause is the same fight

    std::printf(g_fail ? "discord_test: FAILED\n" : "discord_test: ok\n");
    return g_fail;
}
