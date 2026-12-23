// Host test of installer/port/jsp/jsp_ghost_gt.h (Ghost Training GT0, the pure part): the offline gate refuses every online state, a
// ghost match forces the standard match rules (the owner 2026-11-29: no Lab rules) and puts the Training settings back as they were, the
// flow (Start Ghost Match / level restart / Back to Training through the game's Restart and its Yes / No), the menu rows (no ghost
// installed, no "L0..L3" words, "Record my fights" off by default with its consent step), the ghost list, and "What would they do here?"
// against the policy's own key. Uses the builder's synthetic ghost (ghost_build.py synth). No game, no GPU.
//   ghost_gt_test <synth.jghost>
#include <cstring>
#include "../port/jsp/jsp_ghost_gt.h"
#include "../port/jsp/jsp_ghost_drill.h"   // lane 4: from_advice / place_kind (the glue's advice drills)
#include "../port/jsp/jsp_ghost_stats.h"   // lane 1: the per-match counts the glue feeds beside MatchLog
#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>
static int fails = 0, checks = 0;
#define CHECK(c) do { checks++; if (!(c)) { std::printf("FAIL line %d: %s\n", __LINE__, #c); fails++; } } while (0)
using namespace jgt;

static std::vector<uint8_t> slurp(const char* p)
{
    std::ifstream f(p, std::ios::binary);
    return std::vector<uint8_t>((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
}
static bool ascii(const std::string& s) { for (char c : s) if ((unsigned char)c < 0x20 || (unsigned char)c > 0x7E) return false; return true; }

int main(int argc, char** argv)
{
    if (argc < 2) { std::printf("usage: ghost_gt_test synth.jghost\n"); return 2; }
    // ---- the offline gate: any online state refuses
    {
        Gate g; CHECK(offline(g)); CHECK(std::string(refusal(g)).empty());
        Gate a = g; a.session = true; CHECK(!offline(a)); CHECK(!std::string(refusal(a)).empty());
        Gate b = g; b.lobby = true; CHECK(!offline(b));
        Gate c = g; c.online_mode = true; CHECK(!offline(c));
        Gate d = g; d.native_online = true; CHECK(!offline(d));
        for (int m = 1; m < 16; m++) { Gate x; x.session = m & 1; x.lobby = m & 2; x.online_mode = m & 4; x.native_online = m & 8; CHECK(!offline(x)); }
    }
    // ---- a ghost match forces the standard match rules; practice keeps Training's
    {
        const MatchRules gm = rules_for(true), tr = rules_for(false);
        CHECK(!gm.no_ko && !gm.refill && !gm.time_unlimited && !gm.resets && !gm.readout && gm.time_s == 300);
        CHECK(tr.no_ko && tr.refill && tr.time_unlimited && tr.resets && tr.time_s == 0);
        TrainState mine; mine.stamina = 1; mine.freecam = 1; mine.nocool = 1; mine.burst = 1; mine.stars = 0; mine.behavior = 2;
        for (int lv = 1; lv <= 4; lv++) {
            Rules r;
            const TrainState s = r.enter(mine, lv);
            CHECK(r.active());
            CHECK(s.stamina == 0 && s.freecam == 0 && s.nocool == 0 && s.burst == 0);   // nothing infinite, no free camera
            CHECK(s.stars >= 1 && s.stars == fallback_stars(lv));                      // never the training dummy
            CHECK(r.enter(s, lv == 4 ? 1 : lv + 1).stamina == 0 && r.saved() == mine);   // a second enter keeps the player's own settings
            CHECK(r.leave() == mine && !r.active());                                     // put back exactly as they were
        }
        CHECK(fallback_stars(1) < fallback_stars(4) && fallback_stars(1) >= 1 && fallback_stars(4) <= 5);
    }
    // ---- the flow
    {
        Flow f;
        CHECK(!f.armed() && !f.live() && f.level() == kDefaultLevel && f.next_time() == 0);   // Normal by default, practice timer
        CHECK(f.restart_at() == 0 && f.back() == 0);           // no match: nothing to restart
        f.set_next(3);
        CHECK(f.start() == kGameRestart && f.next_time() == 300);
        CHECK(f.start() == 0);                                 // one request at a time
        f.revert();                                            // the game's No
        CHECK(!f.armed() && !f.live() && f.pending() == kReqNone && f.next_time() == 0);
        CHECK(f.start() == kGameRestart); f.commit();          // the game's Yes
        CHECK(f.armed() && f.live() && f.level() == 3 && f.next_time() == 300);
        f.set_next(1);                                         // a level change in a match waits for the restart
        CHECK(f.level() == 3 && f.next_level() == 1);
        CHECK(f.restart_at() == kGameRestart); f.revert();     // No: the old level stays
        CHECK(f.level() == 3 && f.next_level() == 3);
        f.set_next(4); CHECK(f.restart_at() == kGameRestart); f.commit();
        CHECK(f.level() == 4 && f.live());
        f.fight_open(); CHECK(f.live());                       // Fight again: still a ghost match
        CHECK(f.back() == kGameRestart && f.next_time() == 0); f.commit();
        CHECK(!f.live() && !f.armed() && f.next_time() == 0);
        f.fight_open(); CHECK(!f.live());
        f.cs_arm(true); CHECK(f.armed() && !f.live() && f.next_time() == 300);   // COM row: Stage Select keeps 300 s
        f.fight_open(); CHECK(f.live());
        f.off(); CHECK(!f.armed() && !f.live() && f.next_time() == 0);
    }
    // ---- the menu rows
    {
        for (int m = 0; m < 2; m++) {
            const std::vector<int> rows = rows_for(m != 0);
            CHECK(!rows.empty());
            bool rec = false, start = false, back = false, think = false;
            for (int id : rows) {
                const std::string l = row_label(id), h = row_help(id);
                CHECK(ascii(l) && ascii(h) && !l.empty() && l.size() <= 24);
                CHECK(l.find("L0") == std::string::npos && h.find("L0") == std::string::npos && h.find("Lab") == std::string::npos);
                CHECK(cat_of(id, m != 0) < cats_for(m != 0));
                rec |= id == G_RECORD; start |= id == G_START; back |= id == G_BACK; think |= id == G_THINK1;
            }
            CHECK(rec);
            CHECK(m ? (back && think && !start) : (start && !back && !think));   // practice: Start; a match: Back and the panel
        }
        for (int c = 0; c < 3; c++) CHECK(ascii(cat_name(c)));
        for (int l = 1; l <= 4; l++) { CHECK(ascii(level_name(l)) && ascii(level_help(l))); CHECK(level_step(l, 1) != l && level_step(level_step(l, 1), -1) == l); }
        CHECK(std::string(level_name(2)) == "Normal");
        CHECK(std::string(sure_word(0, false)) == "High" && std::string(sure_word(3, false)) == "Guess" && std::string(sure_word(2, true)) == "Guess");
    }
    // ---- Record my fights: off by default, the consent text first, a second press agrees
    {
        Consent c;
        CHECK(!c.on() && std::string(c.value()) == "Off");
        CHECK(!c.press(1) && c.state() == Consent::kAsked && std::string(c.help()).find("Support bundles include") != std::string::npos);
        CHECK(std::string(c.help()).find("never uploaded") != std::string::npos && ascii(c.help()));
        CHECK(!c.press(-1) && !c.on());                         // Left: no
        c.press(2); c.forget_ask(); CHECK(!c.on());             // the menu closed: not agreed
        c.press(1); CHECK(c.press(1) && c.on());               // agreed
        CHECK(c.press(-1) && !c.on());                          // one press turns it off
        Consent on(true); CHECK(on.on());
    }
    // ---- the ghost list and "What would they do here?"
    {
        const std::vector<uint8_t> d = slurp(argv[1]);
        CHECK(d.size() > 1000);
        Entry e; std::string why;
        CHECK(entry_of("x.jghost", d.data(), d.size(), 39, &e, &why) && e.character == 39 && e.alias == "synth test" && e.house);
        CHECK(!entry_of("x.jghost", d.data(), d.size(), 17, &e, &why) && !why.empty());   // another fighter's ghost is not listed
        std::vector<uint8_t> bad = d; bad[12] ^= 1;                                         // another game build
        CHECK(!entry_of("y.jghost", bad.data(), bad.size(), 39, &e, &why) && why.rfind("built for gameplay", 0) == 0);
        CHECK(is_ghost_name("a.jghost") && is_ghost_name("A.JGHOST") && !is_ghost_name("a.jghost.txt") && !is_ghost_name(".jghost"));
        std::vector<Entry> v(3); v[0].alias = "b"; v[0].house = true; v[1].alias = "z"; v[2].alias = "a";
        sort_entries(&v); CHECK(v[0].alias == "a" && v[1].alias == "z" && v[2].house);   // player ghosts first

        jgh::Ghost g; CHECK(jgh::load(d.data(), d.size(), &g, &why));
        // the pause panel's key = the policy's key: run the policy at level 4 with delay 0 (opp_then = opp) and compare at each decision
        for (auto& l : g.lev) { l.delay_mode = 2; l.delay_add = 0; l.mistakes = 0; }
        jgh::Policy pol; pol.reset(&g, nullptr, 4, 12345);
        int compared = 0, same = 0, found = 0, same_words = 0, multi = 0;
        for (int t = 0; t < 4000; t++) {
            jgh::Obs me, op;
            me.ok = op.ok = true; me.hp_max = op.hp_max = 10000; me.hp = 10000 - (t % 50) * 100; op.hp = 10000 - (t % 70) * 90;
            me.x = 0; me.z = 0; me.yaw = float((t * 7) % 360);
            op.x = float((t % 40) * 0.6); op.z = float(((t / 40) % 10) - 5); op.y = 0;
            me.act = g.move.empty() ? 0 : (int32_t)g.move[(size_t)(t / 13) % g.move.size()].first;
            op.act = g.move.empty() ? 0 : (int32_t)g.move[(size_t)(t / 7) % g.move.size()].first;
            const int prev = pol.prev_cls();
            jgh::Trace tr{}; bool dec = false;
            pol.tick(me, op, 5000, &tr, &dec);
            if (!dec) continue;
            const Think th = what_would(g, nullptr, me, op, 5000, prev < 0 ? jgh::kU : prev);
            compared++;
            if (tr.src <= jgh::kSrcL3) {   // the policy found a key: the panel finds the same key at the same ladder step
                if (th.ok && th.key == tr.key && th.level == tr.level) same++;
            } else if (!th.ok) same++;     // neither found one
            if (th.ok) {
                found++;
                double sum = 0; for (int i = 0; i < th.n; i++) { sum += th.r[i].share; CHECK(th.r[i].share > 0 && th.r[i].share <= 1); if (i) CHECK(th.r[i].count <= th.r[i - 1].count); }
                CHECK(th.n >= 1 && th.n <= 3 && sum <= 1.0000001);
                CHECK(ascii(reply_value(th, 0)) && ascii(confidence_value(th)) && ascii(situation_words(th)));
                // GT1: the words fit the value column and say more than the class
                for (int i = 0; i < th.n; i++) { CHECK(reply_value(th, i).size() <= 24); CHECK(reply_words(th.r[i]) != "Wait"); }
                if (th.n >= 2) { bool all = true; for (int i = 1; i < th.n; i++) if (reply_words(th.r[i]) != reply_words(th.r[0])) all = false;
                                 if (all) same_words++; multi++; }
            }
        }
        std::printf("what-would: %d decisions compared, %d same key, %d with an answer; %d of %d multi-reply answers read the same words\n", compared, same, found, same_words, multi);
        CHECK(compared > 50 && same == compared && found > 0);
        CHECK(multi == 0 || same_words * 10 <= multi);   // g8: all three read "Wait"; now at most 1 in 10 answers repeats one text
        // no situation yet / no answer
        Think none; CHECK(reply_value(none, 0) == "The CPU fills in" && confidence_value(none) == "No answer");
        pol.set_level(1); CHECK(pol.level() == 1); pol.set_level(9); CHECK(pol.level() == 4);
    }
    // ---- the summary and the win count
    {
        jgh::Stats s; s.decisions = 100; s.src[jgh::kSrcL0] = 50; s.src[jgh::kSrcL2] = 20; s.src[jgh::kSrcHouse] = 10; s.src[jgh::kSrcCpu] = 15; s.src[jgh::kSrcMistake] = 5; s.punished = 3;
        CHECK(summary_played(s) == "75%" && summary_house(s) == "10%" && summary_cpu(s) == "15%" && summary_punished(s) == "3 times");
        CHECK(summary_line(s, 2).find("Normal") != std::string::npos);
        jgh::Stats z; CHECK(summary_played(z) == "-");
        jgh::Obs a, b; a.ok = b.ok = true; a.hp = 0; b.hp = 500; CHECK(winner_of(a, b) == 1); CHECK(winner_of(b, a) == 2); a.hp = 10; CHECK(winner_of(a, b) == 0);
        // GT1: a time-up goes to the side with more health left (a share of its own maximum); the game's own result word wins first
        a.hp_max = 1000; b.hp_max = 2000; a.hp = 600; b.hp = 1000;   // ghost 60 %, player 50 %
        CHECK(winner_of(a, b, 3) == 2); CHECK(winner_of(a, b, 0) == 0); CHECK(winner_of(a, b, -1) == 0);
        b.hp = 1400; CHECK(winner_of(a, b, 3) == 1); b.hp = 1200; CHECK(winner_of(a, b, 3) == 0);   // 70 % wins; 60 / 60 a draw
        CHECK(winner_of(a, b, 1) == 1 && winner_of(a, b, 2) == 2);
        jgh::Obs n; CHECK(winner_of(n, b, 1) == 1 && winner_of(n, b, 3) == 0);
    }
    // ---- GT1: the reply words say the move, its length or presses, and its way
    {
        Reply r; r.cls = jgh::kNeutral; r.dir = 0; r.ticks = 24; CHECK(reply_words(r) == "Wait 0.8s");
        r.dir = 1; r.ticks = 30; CHECK(reply_words(r) == "Walk in 1.0s");
        r.dir = 5; CHECK(reply_words(r) == "Walk back 1.0s");
        r.dir = 3; CHECK(reply_words(r) == "Walk around 1.0s");
        Reply m; m.cls = jgh::kMove; m.dir = 1; m.ticks = 15; CHECK(reply_words(m) == "Dash in 0.5s");
        Reply l; l.cls = jgh::kLight; l.presses = 3; l.dir = 1; CHECK(reply_words(l) == "Light x3 in");
        l.presses = 1; l.dir = 0; CHECK(reply_words(l) == "Light");
        Reply h; h.cls = jgh::kHeavy; h.presses = 2; h.dir = 5; CHECK(reply_words(h) == "Heavy x2 back");
        Reply s; s.cls = jgh::kSpecial; s.mod = 0x0800; s.presses = 1; CHECK(reply_words(s) == "Special R1");
        Reply j; j.cls = jgh::kAir; j.attack_btn = true; j.dir = 2; CHECK(reply_words(j) == "Jump attack in");
        Reply gd; gd.cls = jgh::kGuard; gd.ticks = 45; CHECK(reply_words(gd) == "Guard 1.5s");
        // describe(): presses are press edges of attack buttons; the modifier held with them; the length
        jgh::Action a; a.steps = 4; a.cls = jgh::kLight; a.ticks = 0;
        a.s[0] = { 0x8000, 1, 2, 3 }; a.s[1] = { 0, 1, 2, 2 }; a.s[2] = { 0x8000, 0, 0, 3 }; a.s[3] = { 0x8800, 0, 0, 4 };
        Reply d; describe(a, &d); CHECK(d.presses == 2 && d.ticks == 12 && d.mod == 0x0800 && d.attack_btn);
        a.ticks = 20; describe(a, &d); CHECK(d.ticks == 20);
        // three different waits no longer read the same
        Think t; t.ok = true; t.n = 3;
        for (int i = 0; i < 3; i++) { t.r[i].cls = jgh::kNeutral; t.r[i].ticks = 10 + 20 * i; t.r[i].share = 0.3; }
        t.r[2].dir = 1;
        CHECK(reply_value(t, 0) != reply_value(t, 1) && reply_value(t, 1) != reply_value(t, 2) && reply_value(t, 0) == "Wait 0.3s 30%");
    }
    // ---- GT1: the live fight timer (TimerFix): a ghost match's 300 s go into the fight's own time rule, practice gets Unlimited back
    {
        TimerFix f; RuleTime r; r.unlimited = 1; r.c0 = r.c1 = 500;
        TimerWrite w = f.step(300, 60, 0x1000, r);   // Training's fight: no limit -> 300 s from now
        CHECK(w.write && w.v.unlimited == 0 && w.v.secs == 300 && w.v.t1 == 500 + 18000 && w.v.t0 == 500 + 18000 && f.ours());
        r = w.v; r.c0 = r.c1 = 900;
        CHECK(!f.step(300, 60, 0x1000, r).write);   // running: left alone
        r.c0 = r.c1 = 3;                             // the game's Restart set the counter back, the limit stayed: 300 s again
        w = f.step(300, 60, 0x1000, r); CHECK(w.write && w.v.t1 == 3 + 18000);
        r = w.v; r.unlimited = 1; r.secs = 0;        // a Restart that set the rule up again from the world (Unlimited)
        w = f.step(300, 60, 0x1000, r); CHECK(w.write && w.v.unlimited == 0 && w.v.secs == 300);
        r = w.v;
        w = f.step(0, 60, 0x1000, r);                // Back to Training: Unlimited again
        CHECK(w.write && w.v.unlimited == 1 && w.v.t0 == 0 && w.v.t1 == 0 && w.v.secs == 0 && !f.ours());
        r = w.v; CHECK(!f.step(0, 60, 0x1000, r).write);
        RuleTime own; own.unlimited = 0; own.secs = 99; own.t1 = 5940; own.c1 = 10;   // a fight with the game's own limit: never touched in practice
        TimerFix g; CHECK(!g.step(0, 60, 0x2000, own).write);
        CHECK(!g.step(300, 60, 0x2000, [&] { RuleTime x = own; x.secs = 300; return x; }()).write);   // already 300 s by the game: left as it is
        TimerFix h; RuleTime u; u.unlimited = 1; u.c1 = 0;
        w = h.step(300, 0, 0x3000, u); CHECK(w.write && w.v.t1 == 18000);       // no rate read: 60
        w = h.step(300, 9999, 0x3000, u); CHECK(!w.write || w.v.t1 == 18000);
        // a new fight's object: starts afresh
        TimerFix k; RuleTime a; a.unlimited = 1; CHECK(k.step(300, 30, 0x4000, a).write); RuleTime b2; b2.unlimited = 1; w = k.step(300, 30, 0x5000, b2);
        CHECK(w.write && w.v.t1 == 9000);
        CHECK(kRuleVt == 0x00879730u && kRuleUpdate == 0x001015E4u);
    }
    // ---- GT1: your record against each ghost (ghost_progress.txt) and the two-press delete
    {
        Progress p;
        p.add("synth test", 39, 2, 1); p.add("synth test", 39, 2, 1); p.add("synth test", 39, 2, 2); p.add("synth test", 39, 2, 1);
        p.add("synth test", 39, 3, 2); p.add("synth test", 39, 2, 0);   // 0 (no KO seen) is not counted
        const Progress::Row* r = p.find("synth test", 39, 2);
        CHECK(r && r->wins == 3 && r->losses == 1 && r->streak == 1 && r->best == 2);
        CHECK(p.find("synth test", 39, 3) && p.find("synth test", 39, 3)->losses == 1 && !p.find("synth test", 17, 2));
        const std::string t = p.text();
        Progress q = Progress::parse(t + "garbage line\r\nbad\t1\t9\t0\t0\t0\t0\r\n# a comment\r\n");
        CHECK(q.rows.size() == 2 && q.find("synth test", 39, 2) && q.find("synth test", 39, 2)->best == 2);
        CHECK(q.other.size() >= 2 && q.text().find("garbage line") != std::string::npos);   // unknown lines are kept
        CHECK(Progress::parse(q.text()).rows.size() == 2);
        // (no vs_value: the owner 2026-11-30 wants no win / loss shown; the counts stay in ghost_progress.txt)
        Progress big; for (int i = 0; i < 600; i++) big.add("a" + std::to_string(i), 1, 1, 1);
        CHECK(big.rows.size() == kMaxProgress);
        Confirm c;
        CHECK(!c.press(2) && c.asked() && c.press(2) && !c.asked());   // Cross, Cross: do it
        CHECK(!c.press(2) && !c.press(1) && !c.asked());               // anything else: the ask is gone
        c.press(2); c.forget(); CHECK(!c.asked());
        CHECK(delete_value(0, false) == "None on this PC" && delete_value(1, false) == "1 recording" && delete_value(14, true) == "Delete 14? Cross");
    }
    // ---- GT1: style tags, the explainer, the first-time flow's box nudge, the "Fight <alias>" label
    {
        const std::vector<uint8_t> d = slurp(argv[1]);
        jgh::Ghost g; std::string why; CHECK(jgh::load(d.data(), d.size(), &g, &why));
        const std::vector<std::string> t = style_tags(g);
        CHECK(!t.empty() && t.size() <= 2);
        if (g.matches < kLearnMatches) CHECK(t.size() == 1 && t[0].rfind("Learning (", 0) == 0);
        jgh::Ghost g2 = g; g2.matches = 50;
        const std::vector<std::string> t2 = style_tags(g2);
        static const char* known[] = { "Rushdown", "Zoner", "Defensive", "Aerial", "Combo", "Wild", "All-round" };
        CHECK(!t2.empty() && t2.size() <= 2);
        for (const std::string& x : t2) { bool k = false; for (const char* n : known) k |= x == n; CHECK(k); }
        CHECK(style_counts(g2).total > 0 && style_counts(g2).keys > 0);
        CHECK(style_tags(g2) == t2);                                         // the same tables, the same tags
        Entry e; CHECK(entry_of("x.jghost", d.data(), d.size(), 39, &e, &why) && e.tags == t);   // the list carries them
        CHECK(tags_text({}).empty() && tags_text({ "A", "B" }) == "A, B");
        Progress p; CHECK(!explainer_seen(p));
        mark_explainer_seen(&p); mark_explainer_seen(&p); CHECK(explainer_seen(p) && p.other.size() == 1);
        CHECK(explainer_seen(Progress::parse(p.text())));                   // kept in ghost_progress.txt
        for (const char* l : kExplain) CHECK(ascii(l) && std::strlen(l) < 90);
        {   // the box nudge: nothing before the box or before 250 ms; Up until the cursor moves; then never again
            BoxNudge n;
            CHECK(!n.poll(0, false, 0) && !n.poll(10, true, 1) && !n.poll(100, true, 1));
            CHECK(n.poll(300, true, 1) == 0x0010 && n.poll(316, true, 1) == 0x0010);
            CHECK(!n.poll(333, true, 0) && n.done && !n.poll(400, true, 0) && !n.poll(500, true, 1));
            BoxNudge m; m.poll(0, true, 1); CHECK(m.poll(1400, true, 1) == 0x0010 && !m.poll(1600, true, 1) && m.done);   // gives up
            m.reset(); CHECK(!m.done && !m.seen);
        }
        {   // the reload watch (walkthrough 11-30): a Start Ghost Match whose reload came early or inside a load is never undone
            RestartWatch w;   // the HUD blink before the commit (inside the 400 ms) still counts
            w.begin(1000); w.see(1016, true, false); w.see(1033, false, false); w.see(1050, true, false);
            CHECK(w.reloaded && !w.undo_due(60000));
            RestartWatch s;   // a load that stops the ticks for 6 s, the HUD back after it: a stall is the reload
            s.begin(1000); s.see(1016, true, false); s.see(7016, true, false);
            CHECK(s.reloaded && !s.undo_due(60000));
            RestartWatch n;   // no reload at all (the pause closed another way): undone only after 600 running ticks and 15 s
            n.begin(0); unsigned long long t = 0;
            for (int i = 0; i < 599; i++) { t += 16; n.see(t, true, false); }
            CHECK(!n.reloaded && !n.undo_due(t) && !n.undo_due(14999));
            for (int i = 0; i < 400; i++) { t += 16; n.see(t, true, false); }
            CHECK(!n.undo_due(14000) && n.undo_due(15000) && n.undo_due(t));
            RestartWatch p;   // paused ticks do not count toward the undo; a slow PC (34 ms ticks) waits its 600 ticks
            p.begin(0); t = 0;
            for (int i = 0; i < 1000; i++) { t += 34; p.see(t, true, true); }
            CHECK(p.steady == 0 && !p.undo_due(t));
            for (int i = 0; i < 600; i++) { t += 34; p.see(t, true, false); }
            CHECK(p.undo_due(t));
            p.stop(); CHECK(!p.on && !p.undo_due(t));
            RestartWatch q;   // SGM: started at the seen Yes, under the pause: the HUD is not drawn there, that is no reload; a stall still is
            q.begin(0); q.see(16, false, true); q.see(33, false, true); CHECK(!q.reloaded);
            q.see(50, true, false); CHECK(!q.reloaded); q.see(66, false, false); CHECK(q.reloaded);
            RestartWatch r; r.begin(0); r.see(16, false, true); r.see(1100, false, true); CHECK(r.reloaded);
        }
        {   // SGM (test17 blocker): Cross on the box's Yes is seen on its rising edge, never a held Cross, never on No, never off the box
            YesEdge e;
            CHECK(!e.poll(false, 0, 0x4000));                       // the Cross that asked the request, still down: not a press
            CHECK(!e.poll(true, kBoxNo, 0x4000) && !e.poll(true, kBoxYes, 0x4000));   // held through the box and the nudge: still not
            CHECK(!e.poll(true, kBoxYes, 0)); CHECK(e.poll(true, kBoxYes, 0x4000));    // released, pressed on Yes: the Yes
            CHECK(!e.poll(true, kBoxYes, 0x4000));                  // held: once
            YesEdge f; f.poll(true, kBoxNo, 0); CHECK(!f.poll(true, kBoxNo, 0x4000));  // Cross on No: no Yes
            YesEdge g; g.poll(false, 0, 0); CHECK(!g.poll(false, kBoxYes, 0x4000));   // no box (the pause list): no Yes
            YesEdge h; h.poll(true, kBoxYes, 0); CHECK(h.poll(true, kBoxYes, 0x4010));  // Cross with Up (the nudge's last word): still the Yes
            h.reset(); CHECK(!h.poll(true, kBoxYes, 0x4000));       // after a reset a Cross already down is not a press
        }
        {   // SGM: the Restart's proof is the fighters (it resets them in place): put away from where they stood, or health back to full
            FighterSnap a; a.n = 2; a.hp[0] = 4000; a.mx[0] = 400000; a.hp[1] = 4000; a.mx[1] = 400000; a.x[0] = 3.0f; a.z[0] = 1.0f; a.x[1] = 5.0f;
            FighterSnap b = a; CHECK(!fight_reset(a, b));                       // nothing moved, nothing refilled: no Restart
            b.x[0] = 3.1f; CHECK(!fight_reset(a, b));                           // a step on the first running tick: not one
            b = a; b.hp[1] = 400000; CHECK(fight_reset(a, b));                  // health back to full
            b = a; b.x[0] = -4.0f; b.z[0] = 0.0f; CHECK(fight_reset(a, b));     // put back on the spawn point
            FighterSnap full = a; full.hp[0] = full.mx[0]; full.hp[1] = full.mx[1];
            CHECK(!fight_reset(full, full));                                    // already full and still: nothing to tell
            FighterSnap none; CHECK(!fight_reset(none, b) && !fight_reset(a, none));   // fighters not found: no proof either way
        }
        CHECK(fight_label("synth test", 2) == std::string("Fight synth test (") + level_name(2) + ")");
        CHECK(fight_label("a very long alias name", 1).find("a very long ") != std::string::npos && fight_label("a very long alias name", 1).find("alias") == std::string::npos);
        CHECK(record_name_help("") == "On. Your ghost will be called MyGhost. Left: off." && record_name_help(kDefaultTag) == record_name_help("") && record_name_help("ace").find("saved as ace.") != std::string::npos);
        CHECK(record_name_help("").find("play_settings") == std::string::npos);   // no step needs a text file
        CHECK(ascii(record_name_help("")) && record_name_help(std::string(80, 'x')).size() < 90);
        Panel pn; CHECK(!pn.match && pn.level == kDefaultLevel && !pn.have_vs);
        std::printf("style tags of the synth ghost: %s (as if from 50 matches: %s)\n", tags_text(t).c_str(), tags_text(t2).c_str());
    }
    // ---- GT1: the after-match panel (MatchLog / Report) and "Practice this" (the owner's ruling: drills use practice rules)
    {
        MatchLog lg;
        uint8_t f[jgh::kFeats] = {};
        jgh::Action heavy; heavy.steps = 2; heavy.cls = jgh::kHeavy; heavy.s[0] = { 0x1000, 1, 2, 4 }; heavy.s[1] = { 0, 0, 0, 6 };
        jgh::Action light; light.steps = 3; light.cls = jgh::kLight; light.s[0] = { 0x8000, 0, 0, 3 }; light.s[1] = { 0, 0, 0, 2 }; light.s[2] = { 0x8000, 0, 0, 3 };
        int32_t hp = 10000;
        auto run = [&](int d, int o, const jgh::Action* g, int ticks_before, int hits, int32_t each) {
            for (int t = 0; t < ticks_before; t++) { f[jgh::fD] = (uint8_t)d; f[jgh::fO] = (uint8_t)o; lg.tick(f, g, hp); }
            for (int t = 0; t < hits; t++) { f[jgh::fO] = jgh::kHit; hp -= each; lg.tick(f, g, hp); lg.tick(f, g, hp); }
            for (int t = 0; t < kQuiet + 2; t++) { f[jgh::fO] = jgh::kNeutral; lg.tick(f, nullptr, hp); }
        };
        CHECK(!lg.report().have && lost_value(lg.report()) == "No damage taken" && !drill_of(lg.report()).ok);
        run(1, jgh::kLight, &heavy, 30, 3, 300);    // close, the player attacking: a heavy punish (900)
        run(1, jgh::kHeavy, &heavy, 30, 2, 400);    // close, attacking: heavy again (800)
        run(4, jgh::kMove, &light, 30, 2, 100);     // far, moving: a light string, not a punish (200)
        run(1, jgh::kSpecial, &light, 30, 1, 250);  // close, attacking: a light punish (250)
        const Report r = lg.report();
        CHECK(r.have && r.runs == 4 && r.punish_runs == 3 && r.damage == 2150);
        CHECK(r.band == 0 && attacking(r.doing) && r.spot_damage >= 900);
        CHECK(r.punishes.size() == 2 && r.punishes[0].words == "Heavy in" && r.punishes[0].times == 2 && r.punishes[0].damage == 1700);
        CHECK(r.punishes[1].words == "Light x2" && r.punishes[1].times == 1);
        CHECK(lost_value(r).rfind("Close, attacking", 0) == 0 && lost_help(r).find("up close while you were attacking") != std::string::npos);
        CHECK(goto_value(r) == "Heavy in (2x)" && goto_help(r).find("Heavy in (2x), Light x2 (1x)") != std::string::npos);
        const Drill d = drill_of(r); CHECK(d.ok && d.place == 3 && d.text == "Close, attacking, vs Heavy in");
        CHECK(drill_value(r, false) == "Cross" && drill_value(r, true) == "On" && drill_help(r, false).find("Practice rules") != std::string::npos);
        CHECK(ascii(lost_help(r)) && ascii(goto_help(r)) && ascii(drill_help(r, true)) && goto_value(r).size() <= 24 && lost_value(r).size() <= 24);
        // a refill (practice) ends a run; a far spot is drilled from the start positions
        MatchLog l2; hp = 5000; f[jgh::fD] = 5; f[jgh::fO] = jgh::kNeutral;
        for (int t = 0; t < 12; t++) l2.tick(f, nullptr, hp);
        hp -= 500; l2.tick(f, nullptr, hp); hp = 5000; l2.tick(f, nullptr, hp); hp -= 100; l2.tick(f, nullptr, hp);
        const Report r2 = l2.report(); CHECK(r2.runs == 2 && r2.punishes.empty() && r2.band == 2 && drill_of(r2).place == 1 && goto_value(r2) == "No punishes seen");
        // the flow: Practice this goes through the Restart; the drill is practice (no 300 s), the ghost stays armed, End drill needs no restart
        Flow fl; fl.set_next(2);
        CHECK(fl.start() == kGameRestart); fl.commit(); CHECK(fl.live() && fl.armed() && fl.next_time() == 300);
        CHECK(fl.drill_req() == kGameRestart && fl.next_time() == 0); fl.revert(); CHECK(fl.live() && !fl.drill() && !fl.pending());
        CHECK(fl.drill_req() == kGameRestart); fl.commit(); CHECK(!fl.live() && fl.drill() && fl.armed() && fl.next_time() == 0);
        fl.fight_open(); CHECK(!fl.live() && fl.drill());           // a drill's fight is never a ghost match
        CHECK(fl.drill_req() == 0 && fl.back() == 0 && fl.restart_at() == 0);
        CHECK(fl.start() == kGameRestart); fl.commit(); CHECK(fl.live() && !fl.drill());   // fight for real again
        CHECK(fl.drill_req() == kGameRestart); fl.commit(); CHECK(fl.end_drill() && !fl.drill() && !fl.armed() && !fl.live() && !fl.end_drill());
        CHECK(fl.drill_req() == kGameRestart); fl.off(); CHECK(!fl.drill() && !fl.pending());
        // rules: a drill keeps the player's practice settings but the CPU fights (the ghost rides its driver)
        Rules ru; TrainState mine; mine.stamina = 1; mine.freecam = 0; mine.nocool = 1; mine.burst = 1; mine.stars = 0; mine.behavior = 2;
        const TrainState dr = ru.enter_drill(mine, 3);
        CHECK(dr.stamina == 1 && dr.nocool == 1 && dr.burst == 1 && dr.behavior == 2 && dr.stars == fallback_stars(3));
        CHECK(ru.leave() == mine);
        // the rows: the panel shows after a match, the drill has its own short list, a practice fight without a panel is unchanged
        const std::vector<int> none = rows_for(false, false, false), after = rows_for(false, false, true), dl = rows_for(false, true, true), mt = rows_for(true, false, true);
        CHECK(none == rows_for(false) && none[0] == G_START);
        CHECK(after[0] == G_START && after[1] == G_LOST && after[2] == G_GOTO && after[3] == G_DRILL);
        CHECK(dl[0] == G_DRILL && dl[1] == G_START && dl[2] == G_BACK);
        CHECK(mt.back() == G_DRILL && cat_of(G_DRILL, true) == 2 && cat_of(G_DRILL, false) == 0 && cat_of(G_LOST, false) == 0);
        for (int id : { (int)G_LOST, (int)G_GOTO, (int)G_DRILL }) { CHECK(std::string(row_label(id)) != "Ghost" && ascii(row_help(id))); }
        Panel pn; CHECK(!pn.have_report && !pn.drill && pn.result == 0);
    }
    // lane 5
    // ---- creative control (lane 5): the rows of the Ghost screens and their words ----
    {
        // the owner 2026-11-30: no win / loss data shown: "Wins - losses" and "Your record" are in no row list
        for (bool m : { false, true }) for (bool d : { false, true }) for (bool r : { false, true }) for (int n = 0; n <= 3; n++) {
            for (const std::vector<int>& v : { rows_for(m, d, r), rows_cc(m, d, r, n) })
                for (int id : v) { CHECK(id != G_WINS && id != G_VS); CHECK(cat_of(id, m) < cats_for(m)); }
            const std::vector<int> c = rows_cc(m, d, r, n);
            size_t lv = 99; for (size_t i = 0; i < c.size(); i++) if (c[i] == G_LEVEL) lv = i;
            CHECK(lv + 2 < c.size() && c[lv + 1] == G_STYLE && c[lv + 2] == G_MYGHOST);
            CHECK(c.size() <= 32);
        }
        CHECK(rows_for(false)[0] == G_START && rows_cc(false, false, false, 0)[0] == G_START);
        // advice words never print a win / loss count or record (the play numbers stay)
        CHECK(no_record("In your 6 wins you guarded 31 %.") == "In your stronger matches you guarded 31 %.");
        CHECK(no_record("your 5 losses: 12 % (41 of 340)") == "your tougher matches: 12 % (41 of 340)");
        CHECK(no_record("your 6 best matches") == "your 6 best matches" && no_record("your 1 win") == "your stronger match" && no_record("your 3 winsome") == "your 3 winsome");
        Panel p; jga::Advice a{}; a.headline = "Close range: your 4 losses 12 %, your 6 wins 31 %."; a.action_word = "Practice: close guard"; p.advice.push_back(a);
        CHECK(adv_help(p, 0).find("wins") == std::string::npos && adv_help(p, 0).find("losses") == std::string::npos && adv_help(p, 0).find("31 %") != std::string::npos);
        CHECK(adv_label(p, 0) == "Close range" && adv_value(p, 0) == "Practice: close guard" && adv_kind(p, 0) == kAction && adv_kind(p, 1) == kInfo);
        for (int id = G_STYLE; id <= G_ADV3; id++) CHECK(std::strlen(row_help(id)) <= kTipMax && ascii(row_help(id)) && std::string(row_label(id)) != "Ghost");
        CHECK(tip(std::string(200, 'a')).size() == kTipMax && style_value(p) == "Like me" && preset_index("defensive") == 3 && std::string(preset_name("custom")) == "Custom");
    }
    // lane 4 (ghost creative control glue, feat_ghost_training.cpp): the per-match counts ride the after-match panel's own feed, so they
    // must see the same damage and hit runs as jgt::MatchLog; an advice drill on the panel's worst spot is placed as gt0's Practice this
    {
        MatchLog lg; jgs::MatchStats ms;
        uint32_t seed = 99; auto rnd = [&seed]() { seed = seed * 1103515245u + 12345u; return (seed >> 16) & 0x7FFF; };
        int32_t hp = 10000, ghp = 10000;
        for (int t = 0; t < 6000; t++) {
            uint8_t f[jgh::kFeats]; for (int i = 0; i < jgh::kFeats; i++) f[i] = jgh::kU;
            f[jgh::fD] = uint8_t(rnd() % 6); const int pc = int(rnd() % 8), gc = int(rnd() % 8); f[jgh::fO] = uint8_t(pc);
            if (rnd() % 40 == 0) hp -= int32_t(20 + rnd() % 200);
            if (rnd() % 50 == 0) ghp -= int32_t(20 + rnd() % 200);
            if (hp < 1) hp = 10000;   // a refill (practice): neither feed counts it as a hit
            lg.tick(f, nullptr, hp);
            jgs::Tick k; std::memcpy(k.f, f, sizeof k.f); k.player_cls = pc; k.ghost_cls = gc;
            k.player_hp = hp; k.player_hp_max = 10000; k.ghost_hp = ghp; k.ghost_hp_max = 10000;
            ms.tick(k);
        }
        ms.finish();
        const Report r = lg.report();
        CHECK(r.have && ms.dmg_taken == r.damage);
        CHECK(r.band >= 0 && ms.dmg_taken_spot[r.band][r.doing & 15] == r.spot_damage);
        const Drill d = drill_of(r);
        jga::Advice a{}; a.ev = jga::Evidence{ "spot", 0, 0, 0, 0, 0, 0, "", "" }; a.act = jga::kActDrill;
        a.drill_band = r.band; a.drill_doing = r.doing; a.drill_goal = jga::kGoalNoHit;
        const jgd::DrillSpec s = jgd::from_advice(a, 39);
        CHECK(d.ok && jgd::place_kind(s.band) == d.place && jgd::d3_of_band(s.band) == r.band);
        CHECK(ascii(jgd::words(s)) && jgd::words(s).size() <= 90 && jgd::name_ok(s.name));
        for (int b = 0; b < 3; b++) { Report x; x.have = true; x.band = b; x.doing = jgh::kLight; x.spot_damage = 1; x.damage = 1;
            jga::Advice y = a; y.drill_band = b; CHECK(jgd::place_kind(jgd::from_advice(y, 39).band) == drill_of(x).place); }
        std::printf("lane 4: stats feed = MatchLog (%u damage taken, worst spot %s), advice drill placed as Practice this\n", r.damage, lost_value(r).c_str());
    }
    // rebuild (Rebuild my ghost, feat/ghost-cc-rb): the row, confirm, progress and result words. Plain words, ASCII, help lines <= 90,
    // never a win / loss word (owner 2026-11-30), "how many more" said in numbers
    {
        auto clean = [](const std::string& s) {
            std::string l = s; for (char& c : l) c = char(std::tolower((unsigned char)c));
            const bool rec = l.find(" win") != std::string::npos || l.find("won") != std::string::npos || l.find("loss") != std::string::npos ||
                             l.find("lost") != std::string::npos || (l.find("record") != std::string::npos && l.find("record my fights") == std::string::npos);
            return ascii(s) && s.size() <= kTipMax && !rec;
        };
        CHECK(std::string(rebuild_label()) == "Rebuild my ghost");
        CHECK(rebuild_value(3, false) == "Needs 2 more" && rebuild_value(0, false) == "Needs 5 more" && rebuild_value(5, false) == "5 matches");
        CHECK(rebuild_value(1, false) == "Needs 4 more" && rebuild_value(31, true) == "After this match" && rebuild_value(-3, false) == "Needs 5 more");
        CHECK(rebuild_need_words(3, "Goku", true) == "Needs 5 matches with Goku: 3 so far. Play 2 more.");
        CHECK(rebuild_need_words(0, "", false) == "Needs 5 matches: 0 so far. Play 5 more with Record my fights on.");
        CHECK(rebuild_help(12, 4, false, "Goku", true) == "Learns again from your 12 matches (4 online). Your old ghost and your edits are kept.");
        CHECK(rebuild_help(12, 0, false, "Goku", true).find("online") == std::string::npos);
        CHECK(rebuild_help(2, 1, false, "Goku", false) == rebuild_need_words(2, "Goku", false) && rebuild_help(30, 0, true, "", true).find("between matches") != std::string::npos);
        CHECK(rebuild_step_words(0, 12, 31, false) == "Reading 12 of 31 matches" && rebuild_step_words(0, 0, 0, false) == "Reading your matches");
        CHECK(rebuild_step_words(0, 40, 1, false) == "Reading 1 of 1 match" && rebuild_step_words(1, 0, 0, false) == "Counting what you do in each spot");
        CHECK(rebuild_step_words(2, 0, 0, false) == "Checking the new ghost plays like you" && rebuild_step_words(3, 0, 0, true) == "Done" && rebuild_step_words(-1, 0, 0, false) == "Stopped");
        CHECK(rebuild_step_words(0, 3, 9, true) == "Stopping..." && rebuild_step_words(2, 3, 9, true) == "Stopping...");
        double last = -1; bool mono = true;   // the bar never goes back while the steps go forward
        for (int st = 0; st <= 3; st++) for (int d = 0; d <= 10; d++) { const double v = rebuild_fill(st, d, 10); if (v + 1e-12 < last || v < 0 || v > 1) mono = false; last = v; }
        CHECK(mono && rebuild_fill(0, 0, 10) == 0 && rebuild_fill(3, 0, 0) == 1 && rebuild_fill(-1, 5, 10) == 0 && rebuild_fill(0, 5, 0) == 0);
        CHECK(rebuild_used_words(31, 12) == "Learned from 31 of your matches, 12 of them online." && rebuild_used_words(31, 0) == "Learned from 31 of your matches.");
        CHECK(rebuild_used_words(6, 6) == "Learned from 6 of your matches, all online." && rebuild_used_words(1, 1) == "Learned from 1 of your matches, online.");
        CHECK(rebuild_change_words(0.02).rfind("It hardly changed: 2%", 0) == 0 && rebuild_change_words(0.12).rfind("It changed a little: 12%", 0) == 0);
        CHECK(rebuild_change_words(0.3).rfind("It changed a fair bit", 0) == 0 && rebuild_change_words(0.7).rfind("It changed a lot: 70%", 0) == 0);
        CHECK(rebuild_change_words(-1).find("no old one") != std::string::npos);
        CHECK(rebuild_since_words(25, 31) == "6 more matches than the last build." && rebuild_since_words(31, 30) == "1 fewer match than the last build."
              && rebuild_since_words(30, 31) == "1 more match than the last build." && rebuild_since_words(37, 31) == "6 fewer matches than the last build.");
        CHECK(rebuild_since_words(0, 31).empty() && rebuild_since_words(31, 31).find("same number") != std::string::npos);
        CHECK(rebuild_cover_words(0.93, 0.04) == "It answers 93% of situations itself. The CPU fills in 4%." && rebuild_cover_words(0, 0).empty());
        CHECK(rebuild_fail_words("") == "Your ghost could not be rebuilt." && rebuild_fail_words("no recordings of this character") == "Not rebuilt: no recordings of this character.");
        CHECK(rebuild_fail_words(std::string(300, 'x')).size() <= kTipMax);
        std::vector<std::string> all = { rebuild_value(3, false), rebuild_value(40, false), rebuild_value(9, true), rebuild_need_words(4, "Pegasus Seiya", false),
            rebuild_help(4000, 3999, false, "Pegasus Seiya", true), rebuild_help(9, 0, true, "", false), rebuild_used_words(4000, 3999), rebuild_since_words(1, 4000),
            rebuild_cover_words(1, 1), rebuild_fail_words("the new ghost file could not be read") };
        for (int st = -1; st <= 3; st++) all.push_back(rebuild_step_words(st, 4000, 4000, false));
        for (double c : { -1.0, 0.0, 0.049, 0.05, 0.199, 0.2, 0.449, 0.45, 1.0 }) all.push_back(rebuild_change_words(c));
        int bad = 0; for (const std::string& s : all) if (!clean(s)) { bad++; std::printf("  rebuild words: \"%s\"\n", s.c_str()); }
        CHECK(bad == 0);
        std::printf("rebuild: %zu row / card words checked (ASCII, <= 90, no win / loss words)\n", all.size());
    }
    // ---- Make my ghost (the first ghost of a player who has none): when the row is there, what it says, the tag and file name, how a build ends
    {
        auto clean = [](const std::string& s) {
            std::string l = s; for (char& c : l) c = char(std::tolower((unsigned char)c));
            return ascii(s) && s.size() <= kTipMax && l.find(" win") == std::string::npos && l.find("won") == std::string::npos && l.find("loss") == std::string::npos &&
                   l.find("lost") == std::string::npos && (l.find("record") == std::string::npos || l.find("record my fights") != std::string::npos);
        };
        // the tag: JSP_GHOST_NAME_P1 when set, else a fixed neutral name (never read from the PC)
        CHECK(own_tag("") == "MyGhost" && own_tag("ace") == "ace" && own_tag(std::string(40, 'x')) == std::string(31, 'x') && std::string(kDefaultTag) == "MyGhost");
        CHECK(jgh::alias_ok(own_tag("")) && jgh::alias_ok(own_tag("a_b-9")));
        // the row is in the list under Record my fights, only on the practice and after-match pages, never in a ghost match or a drill
        for (bool m : { false, true }) for (bool d : { false, true }) for (bool r : { false, true }) for (int n = 0; n <= 3; n++) {
            const std::vector<int> off = rows_cc(m, d, r, n), on = rows_cc(m, d, r, n, true);
            const bool want = !m && !d;
            size_t rec = 99, mk = 99, cnt = 0; for (size_t i = 0; i < on.size(); i++) { if (on[i] == G_RECORD) rec = i; if (on[i] == G_MAKE) { mk = i; cnt++; } }
            CHECK(want ? (cnt == 1 && mk == rec + 1) : cnt == 0);
            CHECK(on.size() == off.size() + (want ? 1 : 0) && cat_of(G_MAKE, m) == 0);
            for (int id : off) CHECK(id != G_MAKE);
        }
        CHECK(std::string(row_label(G_MAKE)) == "Make my ghost" && ascii(row_help(G_MAKE)) && std::strlen(row_help(G_MAKE)) <= kTipMax);
        // has_own_ghost: a ghost under the player's tag; a foreign ghost, a house ghost and an empty tag do not count
        {
            Entry mine; mine.alias = "MyGhost"; Entry other; other.alias = "Ann"; Entry house; house.alias = "MyGhost"; house.house = true;
            CHECK(has_own_ghost({ mine }, "MyGhost") && has_own_ghost({ other, mine }, "MyGhost"));
            CHECK(!has_own_ghost({}, "MyGhost") && !has_own_ghost({ other }, "MyGhost") && !has_own_ghost({ house }, "MyGhost") && !has_own_ghost({ other, house }, "MyGhost"));
            CHECK(!has_own_ghost({ mine }, "") && !has_own_ghost({ mine }, "Ann"));
        }
        // 0, 4 and 5 matches, recording off and on, an empty fighter name
        auto plan = [](int usable, bool rec, const char* fighter, bool own = false, bool match = false, bool offline = true) {
            MakeIn in; in.usable = usable; in.recording_on = rec; in.fighter = fighter; in.has_own = own; in.match_on = match; in.offline_1p = offline; in.online = usable / 2;
            return make_plan(in);
        };
        {
            const MakePlan p0 = plan(0, false, "Goku");
            CHECK(p0.shown && p0.kind == kInfo && !p0.can_start && p0.label == "Make my ghost" && p0.value == "Goku: 0 of 5");
            CHECK(p0.help == "Turn on Record my fights, then fight 5 matches as Goku.");
            const MakePlan p0r = plan(0, true, "Goku");
            CHECK(p0r.kind == kInfo && p0r.value == "Goku: 0 of 5" && p0r.help == "Record my fights is on. Fight 5 more matches as Goku to make your ghost.");
            const MakePlan p4 = plan(4, true, "Goku");
            CHECK(p4.kind == kInfo && !p4.can_start && p4.value == "Goku: 4 of 5" && p4.help == "Record my fights is on. Fight 1 more match as Goku to make your ghost.");
            const MakePlan p4o = plan(4, false, "Goku");
            CHECK(p4o.help == "Turn on Record my fights, then fight 1 more match as Goku." && p4o.kind == kInfo);
            const MakePlan p3 = plan(3, false, "");
            CHECK(p3.help == "Turn on Record my fights, then fight 2 more matches as this fighter." && p3.value == "3 of 5 matches");
            const MakePlan p5 = plan(5, true, "Goku");
            CHECK(p5.kind == kAction && p5.can_start && p5.value == "Goku: 5 matches" && p5.help == "Cross: make your ghost from your 5 matches as Goku. It stays on this PC.");
            const MakePlan p9 = plan(9, false, "");   // recording is off now but the matches are there: it builds
            CHECK(p9.kind == kAction && p9.can_start && p9.value == "9 matches" && p9.help.find("as ") == std::string::npos);
            const MakePlan pn = plan(-3, true, "Goku");
            CHECK(pn.kind == kInfo && pn.value == "Goku: 0 of 5");
            for (const MakePlan* p : { &p0, &p0r, &p4, &p4o, &p3, &p5, &p9, &pn }) CHECK(clean(p->help) && clean(p->value) && p->value.size() <= 28 && p->label.size() <= 28);
            // a long fighter name still fits the help bar
            CHECK(clean(plan(0, false, "Pegasus Seiya and Friends").help) && clean(plan(7, true, "Pegasus Seiya and Friends").help));
        }
        // the row names the fighter that fits; a long name is cut so the value stays short; no name: the plain count
        CHECK(plan(3, false, "").value == "3 of 5 matches" && plan(7, true, "").value == "7 matches");
        CHECK(plan(2, true, "Pegasus Seiya").value == "Pegasus Seiya: 2 of 5" && plan(2, true, std::string(40, 'W').c_str()).value.size() <= 28 && plan(12, true, std::string(40, 'W').c_str()).value.size() <= 28);
        // the player's fighter and the opponent's: the row follows the PLAYER's fighter (Goku, 7) whatever the opponent (Luffy, 8)
        {
            Entry gk; gk.alias = "MyGhost"; gk.character = 7; Entry lf; lf.alias = "MyGhost"; lf.character = 8; Entry gh; gh.alias = "Ann"; gh.character = 7; Entry hs; hs.alias = "MyGhost"; hs.character = 7; hs.house = true;
            CHECK(own_ghost_chars({}, "MyGhost").empty() && own_ghost_chars({ gk }, "").empty() && own_ghost_chars({ gh, hs }, "MyGhost").empty());
            CHECK(own_ghost_chars({ gk, lf, gk }, "MyGhost") == std::vector<int>({ 7, 8 }));
            // same fighter on both sides: the usual case; no own ghost yet: the row, counting that fighter
            std::vector<int> none; MakeIn in; in.fighter = "Goku"; in.usable = 3; in.has_own = fighter_has_own(none, 7);
            CHECK(make_plan(in).shown && make_plan(in).value == "Goku: 3 of 5" && own_elsewhere_char(none, 7, 7) == -1);
            // different fighters, 0 / 4 / 5 matches as the PLAYER's fighter: the count is Goku's, not Luffy's
            for (int n : { 0, 4, 5 }) { MakeIn d; d.fighter = "Goku"; d.usable = n; d.has_own = fighter_has_own(none, 7);
                const MakePlan p = make_plan(d); CHECK(p.shown && p.can_start == (n >= 5) && p.value == (n >= 5 ? "Goku: 5 matches" : "Goku: " + std::to_string(n) + " of 5")); }
            // an own ghost of the player's fighter (Goku) but not the opponent's (Luffy): no row; Start's help names Goku
            const std::vector<int> g7 = own_ghost_chars({ gk }, "MyGhost");
            MakeIn o; o.fighter = "Goku"; o.usable = 9; o.has_own = fighter_has_own(g7, 7);
            CHECK(!make_plan(o).shown && own_elsewhere_char(g7, 7, 8) == 7 && own_elsewhere_char(g7, 7, 7) == -1);
            { LockedIn li; li.own_elsewhere = "Goku"; CHECK(locked_help(li) == "You have a ghost of Goku: put Goku on the other side with Quick Select."); }
            // the other way round: an own ghost of the opponent's fighter (Luffy) but not of the player's (Goku): the row is there for Goku
            const std::vector<int> g8 = own_ghost_chars({ lf }, "MyGhost");
            MakeIn r; r.fighter = "Goku"; r.usable = 5; r.has_own = fighter_has_own(g8, 7);
            CHECK(make_plan(r).shown && make_plan(r).can_start && own_elsewhere_char(g8, 7, 8) == -1 && own_elsewhere_char(g8, 7, 7) == 8);
            { LockedIn a; a.list_has_own = true; a.own_in_picker = true; LockedIn b = a; b.own_elsewhere = "Goku";
              CHECK(locked_help(a) == "Pick your ghost with the Ghost row first." && locked_help(b) == locked_help(a)); }
            // own ghosts of several fighters: the player's own fighter is the one named, else the first that is not the opponent
            const std::vector<int> two = { 8, 7, 9 };
            CHECK(own_elsewhere_char(two, 7, 8) == 7 && own_elsewhere_char(two, 5, 8) == 7 && own_elsewhere_char(two, 5, 7) == 8 && own_elsewhere_char({ 8 }, 5, 8) == -1);
            { LockedIn li; li.own_elsewhere = "Pegasus Seiya"; CHECK(clean(locked_help(li)) && locked_help(li).size() <= kTipMax); }
        }
        // 65 and more ghosts in the folder: "has the player a ghost of this fighter" is decided from every header, so an own ghost in position 70
        // is found (the picker list stops at 64 files and would not see it)
        {
            auto hdr = [](const char* alias, int ch, int flags, int ver = 2, bool badmagic = false) {
                std::vector<uint8_t> b(160, 0); std::memcpy(b.data(), badmagic ? "NOTAGHST" : "JGHOST\r\n", 8);
                b[8] = (uint8_t)ver; b[10] = 160; for (int i = 0; i < 4; i++) { b[12 + i] = (uint8_t)(jgh::kGameplayId >> (8 * i)); b[16 + i] = (uint8_t)(jgh::kSchemaId >> (8 * i)); }
                b[22] = (uint8_t)(ch & 255); b[23] = (uint8_t)(ch >> 8); b[28] = 2; b[29] = (uint8_t)flags; std::memcpy(b.data() + 32, alias, std::strlen(alias)); return b; };
            const std::vector<uint8_t> g = hdr("MyGhost", 39, 0);
            const HeaderInfo h = header_info(g.data(), 64);
            CHECK(h.ok && h.alias == "MyGhost" && h.character == 39 && !h.house && header_info(hdr("MyGhost", 39, 1).data(), 64).house);
            CHECK(!header_info(g.data(), 63).ok && !header_info(nullptr, 64).ok && !header_info(hdr("MyGhost", 39, 0, 2, true).data(), 64).ok);
            CHECK(!header_info(hdr("MyGhost", 39, 0, 3).data(), 64).ok && !header_info(hdr("MyGhost", 1000, 0).data(), 64).ok && !header_info(hdr("My/Ghost", 5, 0).data(), 64).ok);
            CHECK(!header_info(hdr("", 5, 0).data(), 64).ok && !header_info(hdr("MyGhost", 5, 8).data(), 64).ok);
            std::vector<HeaderInfo> all;
            for (int i = 0; i < 69; i++) { const std::string a = "Other" + std::to_string(i); all.push_back(header_info(hdr(a.c_str(), 7, 0).data(), 64)); }   // 69 ghosts of other people
            const std::string myid = std::string(32, 'a'), otherid = std::string(32, 'b');
            const std::vector<std::string> ids = { myid };
            CHECK(all.size() == 69 && own_chars_of_headers(all, "MyGhost", ids).empty());
            HeaderInfo mine = h; mine.id = myid; HeaderInfo dl = h; dl.id = otherid;
            all.push_back(dl);                                                                                     // a downloaded MyGhost of the same fighter: its id is not noted
            CHECK(own_chars_of_headers(all, "MyGhost", ids).empty());
            all.push_back(mine);                                                                                      // the own ghost is file number 70
            { HeaderInfo hh = header_info(hdr("MyGhost", 8, 1).data(), 64); hh.id = myid; all.push_back(hh); }      // a house ghost of the same alias and id: not the player's
            all.push_back(header_info(hdr("MyGhost", 9, 0, 2, true).data(), 64));                                 // an unreadable header: not counted
            const std::vector<int> own = own_chars_of_headers(all, "MyGhost", ids);
            CHECK(own == std::vector<int>({ 39 }) && fighter_has_own(own, 39) && !fighter_has_own(own, 8) && !fighter_has_own(own, 9));
            CHECK(own_chars_of_headers(all, "", ids).empty() && own_chars_of_headers(all, "Ann", ids).empty());
            CHECK(own_chars_of_headers(all, "MyGhost", {}).empty());                                              // no list (a missing or damaged progress file): none counts
            // so with 70 ghosts the row stays away for that fighter (no _2, _3 copies) and stays for another one
            MakeIn a; a.usable = 9; a.fighter = "Fighter 39"; a.has_own = fighter_has_own(own, 39); MakeIn b2 = a; b2.has_own = fighter_has_own(own, 40);
            CHECK(!make_plan(a).shown && make_plan(b2).shown);
        }
        // whose is a ghost called MyGhost: its id must be in the local list (ghost_progress.txt); a named player keeps the alias-only rule
        {
            const std::string id1(32, '1'), id2(32, '2'), id3(32, '3');
            const std::vector<std::string> ids = { id1 };
            CHECK(is_own_ghost("MyGhost", "MyGhost", false, id1, ids));                                           // the player's own
            CHECK(!is_own_ghost("MyGhost", "MyGhost", false, id2, ids));                                          // a downloaded MyGhost: an id nobody noted
            CHECK(!is_own_ghost("MyGhost", "MyGhost", false, "", ids) && !is_own_ghost("MyGhost", "MyGhost", false, id1, {}));   // no id read, no list
            CHECK(!is_own_ghost("MyGhost", "MyGhost", true, id1, ids) && !is_own_ghost("MyGhost", "Ann", false, id1, ids) && !is_own_ghost("", "", false, id1, ids));
            CHECK(is_own_ghost("ace", "ace", false, id2, ids) && is_own_ghost("ace", "ace", false, "", {}));      // named: alias alone, an old file still counts
            CHECK(!is_own_ghost("ace", "MyGhost", false, id1, ids) && !is_own_ghost("ace", "ace", true, id1, ids));
            // a rebuild that changes the id (a format 1 ghost gets a new one): own only once the new id is noted; the old one stays listed
            Progress p; CHECK(own_ids_of(p).empty() && own_id_add(&p, id1) && own_ids_of(p) == std::vector<std::string>({ id1 }));
            CHECK(!is_own_ghost("MyGhost", "MyGhost", false, id2, own_ids_of(p)));
            CHECK(own_id_add(&p, id2) && own_id_add(&p, id2) && own_ids_of(p) == std::vector<std::string>({ id1, id2 }) && is_own_ghost("MyGhost", "MyGhost", false, id2, own_ids_of(p)));
            // a rebuild that keeps its id (format 2): nothing new is listed
            CHECK(own_id_add(&p, id1) && own_ids_of(p).size() == 2);
            // the file is rewritten (a win counted, the setup note, a new ghost) and read again: the list, the rows and the other lines survive
            p.other.push_back("# setup done"); p.add("Ann", 7, 2, 1);
            Progress q = Progress::parse(p.text());
            CHECK(own_ids_of(q) == own_ids_of(p) && q.rows.size() == 1 && q.find("Ann", 7, 2) && !q.other.empty());
            CHECK(own_id_add(&q, id3)); Progress r = Progress::parse(q.text());
            CHECK(own_ids_of(r) == std::vector<std::string>({ id1, id2, id3 }) && Progress::parse(r.text()).text() == r.text());
            bool setup = false; for (const std::string& l : r.other) setup |= l == "# setup done"; CHECK(setup);
            // a damaged line (short, upper case, not hex, a stray prefix) is not an id, is kept as it was, and does not stop a good one
            Progress d = Progress::parse("# own ghost zz\r\n# own ghost " + std::string(31, '1') + "\r\n# own ghost " + std::string(32, 'A') + "\r\n# own ghost\r\n# own ghost " + id1 + "x\r\n");
            CHECK(own_ids_of(d).empty() && d.other.size() == 5);
            CHECK(own_id_add(&d, id2) && own_ids_of(d) == std::vector<std::string>({ id2 })); { size_t kept = 0; for (const std::string& l : Progress::parse(d.text()).other) if (l.rfind("# own ghost", 0) == 0) kept++; CHECK(kept == 6); }   // all six lines survive a rewrite
            CHECK(!own_id_add(&d, "nothex") && !own_id_add(&d, std::string(33, 'a')) && !own_id_add(&d, ""));
            // a missing file: nothing is listed, so a MyGhost is not the player's (it still plays: it is in the list as any ghost)
            CHECK(own_ids_of(Progress::parse("")).empty() && !is_own_ghost("MyGhost", "MyGhost", false, id1, own_ids_of(Progress::parse(""))));
            // bounded: the oldest ids go when more than kMaxOwnIds are noted
            Progress big; for (size_t i = 0; i < kMaxOwnIds + 5; i++) { char b[40]; std::snprintf(b, sizeof b, "%032zx", i + 1); own_id_add(&big, b); }
            const std::vector<std::string> bi = own_ids_of(big);
            char first[40], last[40]; std::snprintf(first, sizeof first, "%032zx", (size_t)6); std::snprintf(last, sizeof last, "%032zx", kMaxOwnIds + 5);
            CHECK(bi.size() == kMaxOwnIds && bi.front() == first && bi.back() == last);   // ids 1..5 were dropped, 6.. kept
        }
        // gates: a player with a ghost of their own has no row; a ghost match, Training with 2 Players and an online session lock it with their reasons
        {
            const MakePlan own = plan(9, true, "Goku", true);
            CHECK(!own.shown && !own.can_start && !make_row_shown([] { MakeIn i; i.has_own = true; return i; }()));
            const MakePlan lk = plan(9, true, "Goku", false, true);
            CHECK(lk.shown && lk.kind == kLocked && !lk.can_start && lk.value == "After this match" && lk.help.find("between matches") != std::string::npos && clean(lk.help));
            const MakePlan off = plan(9, true, "Goku", false, false, false);
            CHECK(off.shown && off.kind == kLocked && !off.can_start && off.help.find("offline") != std::string::npos && clean(off.help));
            CHECK(plan(9, true, "Goku", false, true, false).kind == kLocked);                         // both: still locked, never startable
            // a foreign or a house ghost installed does not hide the row: the caller passes has_own false for them
            Entry foreign; foreign.alias = "Ann"; Entry hs; hs.alias = "MyGhost"; hs.house = true;
            MakeIn in; in.usable = 6; in.has_own = has_own_ghost({ foreign, hs }, own_tag("")); in.fighter = "Goku";
            CHECK(make_plan(in).shown && make_plan(in).can_start);
        }
        // every locked row says what to do
        {   // every state a locked row can be in: the line names only what can be done then (the Make row only when it is listed)
            for (int m = 0; m < 2; m++) for (int bad = 0; bad < 2; bad++) for (int listed = 0; listed < 3; listed++) for (int el = 0; el < 2; el++) for (int ho = 0; ho < 2; ho++) {
                LockedIn li; li.make_shown = m; li.picked_bad = bad; li.listed = listed; li.own_elsewhere = el ? "Goku" : ""; li.list_has_own = ho;
                const std::string h = locked_help(li);
                CHECK(clean(h) && !h.empty());
                CHECK(!(h.find("Make my ghost") != std::string::npos && !m));                     // never "use Make my ghost" when the row is hidden
                CHECK(!(h.find("below") != std::string::npos));                                    // no position words
                CHECK(!(h.find("Pick another") != std::string::npos && listed <= 1));              // no other ghost to pick
            }
            LockedIn none; CHECK(locked_help(none).find("Add a .jghost") != std::string::npos);    // row hidden, nothing else: the file
            LockedIn mk; mk.make_shown = true; mk.usable = 9; CHECK(locked_help(mk).find("Make my ghost row") != std::string::npos);
            LockedIn bd; bd.picked_bad = true; bd.listed = 1; bd.make_shown = true; bd.usable = 9; CHECK(locked_help(bd).find("cannot be read") != std::string::npos && locked_help(bd).find("Make my ghost") != std::string::npos);
            {   // round 4: under 5 matches the help counts, it does not name the action; the Ghost row only when the ghost is in the picker
                LockedIn c; c.make_shown = true; c.usable = 3; c.fighter = "Goku"; c.recording_on = true;
                CHECK(locked_help(c).find("2 more") != std::string::npos && locked_help(c).find("Make my ghost row") == std::string::npos && clean(locked_help(c)));
                c.recording_on = false; CHECK(locked_help(c).find("Record my fights") != std::string::npos && locked_help(c).find("2 more") != std::string::npos);
                c.usable = 5; CHECK(locked_help(c).find("Make my ghost row") != std::string::npos);
                LockedIn g; g.list_has_own = true; CHECK(locked_help(g).find("Ghost row") == std::string::npos && locked_help(g).find("64") != std::string::npos && clean(locked_help(g)));
                g.own_in_picker = true; CHECK(locked_help(g).find("Ghost row") != std::string::npos);
                LockedIn bd2; bd2.picked_bad = true; bd2.listed = 1; bd2.make_shown = true; bd2.usable = 2; CHECK(locked_help(bd2).find("Make my ghost") == std::string::npos);
            }
            {   // an own ghost not read yet is never "none"; a damaged body is not a ghost to own; the 2P/online gate answers from the cache
                std::vector<int> o39 = { 39 }, none;
                CHECK(make_has_own_rule(false, true, true, false, none, 7));                       // unreadable fighter: hidden
                CHECK(make_has_own_rule(true, true, false, false, none, 7));                       // gate open, nothing read yet: not "none"
                CHECK(make_has_own_rule(true, true, true, true, none, 7));                         // read only in part: not "none"
                CHECK(!make_has_own_rule(true, true, true, false, none, 7));                       // all read, none: the row may show
                CHECK(make_has_own_rule(true, true, true, true, o39, 39));                         // found already: own, even if more is unread
                CHECK(make_has_own_rule(true, false, true, false, o39, 39));                       // 2 Players / online: the cached own ghost hides the locked row
                CHECK(!make_has_own_rule(true, false, false, false, none, 39) && !make_has_own_rule(true, false, true, true, none, 7));   // nothing known there: unchanged
                std::vector<HeaderInfo> hs; HeaderInfo h; h.ok = true; h.alias = "MyGhost"; h.character = 39; h.id = std::string(32, 'a'); hs.push_back(h);
                const std::vector<std::string> ids = { std::string(32, 'a') };
                CHECK(own_scan_pending(hs) == false && fighter_has_own(own_chars_of_headers(hs, "MyGhost", ids), 39));
                hs[0].body_ok = false; CHECK(!fighter_has_own(own_chars_of_headers(hs, "MyGhost", ids), 39));   // a damaged body does not count
                hs[0].body_ok = true; hs[0].unread = true; CHECK(own_scan_pending(hs) && !fighter_has_own(own_chars_of_headers(hs, "MyGhost", ids), 39));
                CHECK(join_notes("", "") == "" && join_notes("a", "") == "a" && join_notes("", "b") == "b" && join_notes("a", "b") == "a\nb");
            }
            CHECK(no_ghost_row_help(true).find("Make my ghost") != std::string::npos && no_ghost_row_help(false).find("Make my ghost") == std::string::npos);
            CHECK(clean(no_ghost_row_help(true)) && clean(no_ghost_row_help(false)));
        }
        CHECK(clean(unusable_help(true)) && clean(unusable_help(false)));
        CHECK(std::string(unusable_help(true)).find("Leave it") != std::string::npos && std::string(unusable_help(false)).find("switch Training back to 1 Player") != std::string::npos);
        // the file name: <tag>_<fighter id>.jghost, never a name that is taken
        {
            std::vector<std::string> taken;
            auto ex = [&](const std::string& f) { for (const std::string& t : taken) if (t == f) return true; return false; };
            CHECK(make_file_name("MyGhost", 39, ex) == "MyGhost_39.jghost" && is_ghost_name(make_file_name("MyGhost", 39, ex)));
            taken.push_back("MyGhost_39.jghost");
            CHECK(make_file_name("MyGhost", 39, ex) == "MyGhost_39_2.jghost");
            taken.push_back("MyGhost_39_2.jghost");
            CHECK(make_file_name("MyGhost", 39, ex) == "MyGhost_39_3.jghost" && make_file_name("MyGhost", 7, ex) == "MyGhost_7.jghost");
            CHECK(make_file_name("a b/c\\d:e", 5, ex) == "a_b_c_d_e_5.jghost" && make_file_name("", 5, ex) == "MyGhost_5.jghost" && make_file_name("x", -4, ex) == "x_0.jghost");
            CHECK(make_file_name(std::string(60, 'z'), 1, ex) == std::string(31, 'z') + "_1.jghost");
            CHECK(make_file_name("MyGhost", 1, [](const std::string&) { return true; }).empty());   // everything taken: no name, so no build and no overwrite
            int asked = 0; make_file_name("MyGhost", 1, [&](const std::string&) { asked++; return true; }); CHECK(asked == 99);
        }
        // how a build ends: only a built, placed and readable ghost is kept; a cancel wins; a temp file is never the result
        {
            const MakeEnd ok = make_end(true, false, "", true, kReadOk);
            CHECK(ok.keep && !ok.cancelled && ok.why.empty());
            const MakeEnd c1 = make_end(true, true, "", true, kReadOk), c2 = make_end(false, true, "cancelled", false, kReadOk);
            CHECK(!c1.keep && c1.cancelled && !c2.keep && c2.cancelled);                       // a cancel after the build finished keeps nothing
            const MakeEnd f1 = make_end(false, false, "the builder found nothing to learn from", false, kReadOk);
            CHECK(!f1.keep && !f1.cancelled && f1.why == "the builder found nothing to learn from");
            const MakeEnd f2 = make_end(false, false, "", false, kReadOk);
            CHECK(!f2.keep && f2.why == "the builder stopped");
            const MakeEnd f3 = make_end(true, false, "", false, kReadOk), f4 = make_end(true, false, "", true, kReadRefused);
            CHECK(!f3.keep && f3.why.find("saved") != std::string::npos && !f4.keep && f4.why.find("read") != std::string::npos);
            // a file that cannot be opened for the check is KEPT (only one whose own bytes were read and refused is deleted), with a note
            const MakeEnd f5 = make_end(true, false, "", true, kReadNoOpen);
            CHECK(f5.keep && !f5.note.empty() && clean(f5.note) && make_end(true, false, "", true, kReadOk).note.empty() && !f4.keep);
            for (const MakeEnd* e : { &f1, &f2, &f3, &f4 }) CHECK(clean(make_fail_words(e->why)) && make_fail_words(e->why).find("Not made: ") == 0);
            CHECK(make_fail_words("") == "Your ghost could not be made." && make_fail_words(std::string(300, 'x')).size() <= kTipMax);
        }
        CHECK(make_need_words(5, "Goku", true) == "You have enough matches. Try Make my ghost again." && make_need_words(40, "", false) == make_need_words(5, "", true));
        // the words of a short run: a count that grows reaches the row's action at exactly 5
        { bool started_at_5 = true; for (int n = 0; n <= 12; n++) started_at_5 &= plan(n, true, "Goku").can_start == (n >= kRebuildMin); CHECK(started_at_5); }
        std::printf("make my ghost: rows, words, tag, file names and the ways a build ends checked\n");
    }
    std::printf("ghost_gt_test: %d checks, %d failures\n", checks, fails);
    return fails ? 1 : 0;
}
