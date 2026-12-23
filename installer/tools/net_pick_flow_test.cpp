// Host test of the post-game / pick wiring of 2 players (installer/port/jsp/jsp_net_pick_flow.h): the 2-player choice through the flow's
// interface, the routing of the link's 'P' / 'C' tags, the switch handshake (the prompt opens only when both PCs have JSP_ROLLBACK_PICK=1;
// with one PC on, no prompt and no stall on either), the freeze owner while the menu is up, the window closing at the menu, an abnormal match
// end on one PC, and the whole state flow of 2 PCs over a lossy link (prompt -> Fight again / Select character -> pick round -> the host's
// start -> the roster write at the builder), checking that both PCs apply the same roster bytes. No game, no GPU.
#include "../port/jsp/jsp_net_pick_flow.h"
#include "../port/jsp/jsp_stall_rule.h"   // jsr::kFailMs: the frame clock's deadline the menu's freeze owner uses too
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <string>
#include <vector>

static int fails = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL line %d: %s\n", __LINE__, #c); fails++; } } while (0)
using namespace jspf;

// ---- Postgame with 2 players is jspg::Agreement ----
static void test_postgame_two()
{
    Postgame a, b; a.configure(0, 2); b.configure(1, 2);
    CHECK(a.start(2, 0) && b.start(2, 0));
    CHECK(a.pick(jspg::REMATCH, 1) && b.pick(jspg::REMATCH, 1));
    uint8_t buf[Postgame::kMaxMsg];
    for (uint64_t t = 2; t < 2000; t += 100) {
        size_t n = a.take(t, buf); if (n) { CHECK(n == jspg::kMsgLen); b.receive_bytes(buf, n, t); }
        n = b.take(t, buf); if (n) a.receive_bytes(buf, n, t);
    }
    CHECK(a.outcome() == jspg::O_REMATCH && b.outcome() == jspg::O_REMATCH);
    CHECK(std::string(a.outcome_text()) == "Rematch: same characters and stage");
}


// ---- the flow of 2 PCs ----
struct Net {
    struct Pkt { uint64_t t; int to, from; std::vector<uint8_t> d; };
    std::vector<Pkt> q; std::mt19937 r; int loss = 5, dup = 8; uint32_t maxd = 200;
    explicit Net(uint32_t s) : r(s) {}
    void send(int from, int n, const uint8_t* b, size_t len, uint64_t t)
    {
        for (int j = 0; j < n; j++) {
            if (j == from || (loss && r() % (uint32_t)loss == 0)) continue;
            q.push_back({ t + r() % maxd, j, from, std::vector<uint8_t>(b, b + len) });
            if (dup && r() % (uint32_t)dup == 0) q.push_back({ t + r() % (2 * maxd), j, from, std::vector<uint8_t>(b, b + len) });
        }
    }
    template <class F> void deliver(uint64_t t, F&& f)
    {
        std::vector<Pkt> rest, now;
        for (Pkt& p : q) (p.t <= t ? now : rest).push_back(std::move(p));
        q.swap(rest);
        std::shuffle(now.begin(), now.end(), r);
        for (const Pkt& p : now) f(p.to, p.from, p.d.data(), p.d.size());
    }
};

// A room image as the host's broadcast leaves it on every PC: players' records at their battle slots (member ids), COMs elsewhere.
// teams: record r's team byte (nullptr = 0, 0, 1, 1).
static void make_room(uint8_t img[jspk::kRoomSize], int n, const uint8_t* slots, const uint16_t* members, uint32_t seed, const uint8_t* teams = nullptr)
{
    std::mt19937 r(seed);
    for (uint32_t i = 0; i < jspk::kRoomSize; i++) img[i] = (uint8_t)r();
    jspk::put_be32(img + jspk::kOffTeamSupport0, 0xC9); jspk::put_be32(img + jspk::kOffTeamSupport1, 0xCA);
    for (int i = 0; i < 4; i++) img[jspk::kOffSlotTeam + i] = 2;
    int t[4] = { 0, 0, 1, 1 };
    if (teams) for (int i = 0; i < 4; i++) t[i] = teams[i];
    for (int rcd = 0; rcd < 4; rcd++) {
        uint8_t* p = img + jspk::kOffRecords + jspk::kRecSize * rcd;
        jspk::put_be16(p + jspk::kRecMember, 0); p[jspk::kRecCom] = 1; p[jspk::kRecTeam] = (uint8_t)t[rcd];
        jspk::put_be16(p + jspk::kRecFighter, (uint16_t)(0x10 + rcd)); jspk::put_be16(p + jspk::kRecSupport, (uint16_t)(t[rcd] == 1 ? 0xCA : 0xC9));
    }
    for (int i = 0; i < n; i++) {
        uint8_t* p = img + jspk::kOffRecords + jspk::kRecSize * slots[i];
        jspk::put_be16(p + jspk::kRecMember, members[i]); p[jspk::kRecCom] = 0;
    }
}

struct Pc { Flow f; bool chose = false, over = false; uint64_t over_at = 0, choose_at = 0, pick_at = 0, room_at = 0; jspg::Choice want = jspg::NONE; jspk::Pick pick; Act last = Act::None; bool ready = false; };

// One post-game on n PCs. force: every PC's choice (NONE = random). Returns false on a failed check (printed by the caller).
static bool flow_round(std::mt19937& r, Net& net, Pc* pc, int n, uint16_t seq, jspg::Choice force, const uint8_t* slots, const uint16_t* members, uint64_t* clock, bool* had_pair, bool verbose)
{
    uint64_t t = *clock;
    for (int i = 0; i < n; i++) {
        Pc& p = pc[i]; p.chose = false; p.over = false; p.over_at = t + r() % 500; p.ready = false; p.last = Act::None;
        p.want = force != jspg::NONE ? force : (r() % 3 == 0 ? jspg::CHARSELECT : jspg::REMATCH);
        p.choose_at = p.over_at + 100 + r() % 3000; p.pick_at = 0; p.room_at = 0;
        p.pick.fighter = (uint16_t)(r() % 3 == 0 ? jspk::kRandom : 0x20 + r() % 40); p.pick.support = (uint16_t)(r() % 2 ? jspk::kRandom : 0xC8 + r() % 14);
        p.pick.mode = r() % 2 ? jspk::TOGETHER : jspk::VERSUS;
    }
    bool any_cs = false; for (int i = 0; i < n; i++) any_cs |= pc[i].want == jspg::CHARSELECT;
    const Act expect = any_cs ? Act::CharSelect : Act::Rematch;
    bool started = false; PairOut at_start[4]; bool have[4] = {};
    for (int step = 0; step < 6000 && !started; step++, t += 10) {
        net.deliver(t, [&](int to, int from, const uint8_t* d, size_t len) { if (!pc[to].f.route(from, d, len, t)) { std::printf("FAIL: a tagged message was not routed\n"); fails++; } });
        if (t % 100 == 0) for (int i = 0; i < n; i++) pc[i].f.pump(t, [&](const uint8_t* b, size_t len) { net.send(i, n, b, len, t); });
        for (int i = 0; i < n; i++) {
            Pc& p = pc[i];
            if (!p.over) {   // the PCs end the match at different times; the switch handshake agreed before the first match (flow_random)
                if (t < p.over_at) continue;
                p.over = true;
                if (!p.f.match_end(seq, t)) { std::printf("FAIL: PC %d declined match %u (why %d)\n", i, seq, p.f.decline_why()); return false; }
            }
            if (!p.chose && t >= p.choose_at) { p.chose = true; if (!p.f.choose(p.want, t)) { std::printf("FAIL: choose refused\n"); return false; } }
            if (!p.f.hold() && p.last == Act::None && p.f.postgame().outcome() == jspg::PENDING) { std::printf("FAIL: no hold while the prompt is open\n"); return false; }
            const Act a = p.f.poll(t);
            if (a == Act::Rematch || a == Act::CharSelect) {
                if (a != expect) { std::printf("FAIL: PC %d act %s, expected %s\n", i, act_name(a), act_name(expect)); return false; }
                p.last = a; p.room_at = t + 200 + r() % 4000; if (a == Act::CharSelect) p.pick_at = t + 300 + r() % 5000;
                if (!p.f.hold()) { std::printf("FAIL: no hold during the pick round\n"); return false; }
            } else if (a == Act::Ready) p.ready = true;
            else if (a != Act::None) { std::printf("FAIL: PC %d act %s\n", i, act_name(a)); return false; }
            if (p.room_at && t >= p.room_at) { p.f.in_room(true); p.room_at = 0; }
            if (p.pick_at && t >= p.pick_at) { if (!p.f.submit(p.pick, true)) { std::printf("FAIL: submit refused\n"); return false; } p.pick_at = 0; }
        }
        if (pc[0].f.start_ok()) {   // the host presses "Go to battle": from here every PC must already have committed the round
            started = true;
            for (int i = 0; i < n; i++) if (pc[i].f.round().state() != jspk::READY) { std::printf("FAIL: the host may start while PC %d is not READY\n", i); return false; }
            for (int i = 0; i < n; i++) have[i] = pc[i].f.pair(&at_start[i]);
        }
    }
    *clock = t;
    if (!started) { std::printf("FAIL: the host never got to start (n=%d)\n", n); return false; }
    const bool want_pair = expect == Act::CharSelect || *had_pair;
    for (int i = 0; i < n; i++) if (have[i] != want_pair) { std::printf("FAIL: PC %d pair %d, expected %d\n", i, (int)have[i], (int)want_pair); return false; }
    if (want_pair) {
        // the room's teams as the players chose them: a random 2 + 2 (3 in 4), else random bytes 0..2 (not valid)
        uint8_t teams[4] = { 0, 0, 1, 1 };
        if (r() % 4) std::shuffle(teams, teams + 4, r); else for (uint8_t& x : teams) x = (uint8_t)(r() % 3);
        uint8_t base[jspk::kRoomSize]; make_room(base, n, slots, members, (uint32_t)r(), teams);
        const bool valid = jspk::room_teams_valid(jspk::roster_read(base));
        uint8_t out[4][jspk::kRoomSize];
        for (int i = 0; i < n; i++) {
            std::memcpy(out[i], base, sizeof base);
            MemberMap how; const jspk::Result res = apply_pair(out[i], at_start[i], nullptr, &how);
            if (res != jspk::Result::Ok || how != MemberMap::Slot) { std::printf("FAIL: apply %s %s\n", jspk::result_text(res), member_map_text(how)); return false; }
        }
        for (int i = 1; i < n; i++) {   // every byte is the same everywhere (the own pick block R+0x08 / +0x0C is not written)
            for (uint32_t b = 0; b < jspk::kRoomSize; b++) {
                if (out[i][b] != out[0][b]) { std::printf("FAIL: PC %d roster byte %03X differs\n", i, b); return false; }
            }
        }
        for (int i = 0; i < n; i++) {   // each PC's own record carries its own pick (unless Random)
            const jspk::Pick pk = at_start[i].pick[i];
            const uint8_t* rec = out[i] + jspk::kOffRecords + jspk::kRecSize * slots[i];
            if (pk.fighter != jspk::kRandom && jspk::be16(rec + jspk::kRecFighter) != pk.fighter) { std::printf("FAIL: PC %d fighter\n", i); return false; }
            if (std::memcmp(out[i] + jspk::kOffSelfFighter, base + jspk::kOffSelfFighter, 8)) { std::printf("FAIL: PC %d own pick block written\n", i); return false; }
            // the host's pick decides: Together, else ROOM when the host's room-teams bit is on, else Versus (the joiners' bits never count)
            const jspk::TeamMode want = pc[0].pick.mode == jspk::TOGETHER ? jspk::TOGETHER : pc[0].f.room_teams() ? jspk::ROOM : jspk::VERSUS;
            if (at_start[i].mode() != want && expect == Act::CharSelect) { std::printf("FAIL: mode is not the host's\n"); return false; }
            if (at_start[i].mode() != at_start[0].mode()) { std::printf("FAIL: PC %d mode differs\n", i); return false; }
        }
        // the layout: a valid 2 + 2 of the room stands as it is in ROOM; the fight is always 2 + 2
        int c[2] = { 0, 0 };
        for (int k = 0; k < 4; k++) { const uint8_t tk = out[0][jspk::kOffRecords + jspk::kRecSize * k + jspk::kRecTeam]; if (tk > 1) { std::printf("FAIL: team byte %u\n", tk); return false; } c[tk]++; }
        if (c[0] != 2 || c[1] != 2) { std::printf("FAIL: not 2 + 2 after the write\n"); return false; }
        if (at_start[0].mode() == jspk::ROOM && valid)
            for (int k = 0; k < 4; k++) if (out[0][jspk::kOffRecords + jspk::kRecSize * k + jspk::kRecTeam] != teams[k]) { std::printf("FAIL: the room's teams were changed\n"); return false; }
        *had_pair = true;
    }
    // the fight runs everywhere: the round stops, the pair stays for the next Fight again
    for (int i = 0; i < n; i++) { pc[i].f.fight_running(); PairOut p; if (pc[i].f.pair(&p) != *had_pair || pc[i].f.hold()) { std::printf("FAIL: after the fight starts\n"); return false; } }
    if (verbose) std::printf("  n=%d seq %u %s\n", n, seq, act_name(expect));
    return true;
}

static bool flow_random(uint32_t seed, int n)
{
    std::mt19937 r(seed);
    Net net(seed * 31u + 7u);
    Pc pc[4];
    uint8_t slots[4] = { 0, 1, 2, 3 };
    std::shuffle(slots, slots + 4, r);
    if (n == 2 && seed % 2) { slots[0] = 0; slots[1] = 1; }   // the 2-player plan: host slot 0, joiner slot 1
    uint16_t members[4]; for (int i = 0; i < 4; i++) members[i] = (uint16_t)(1 + i + (r() % 3) * 4);
    const uint64_t sid = ((uint64_t)r() << 32) | r();
    jspg::Config pcf; pcf.idle_ms = 3600000; jspk::Config kcf; kcf.idle_ms = 600000;
    for (int i = 0; i < n; i++) { if (!pc[i].f.open(sid, i, n, slots)) return false; pc[i].f.set_config(pcf, kcf); pc[i].f.set_room_teams(r() % 4 != 0); }
    uint64_t t = 1000; bool had_pair = false;
    {   // the first match runs (here 30 s) while the switch handshake agrees over the same lossy link
        uint64_t t0 = 0;
        for (; t0 < 30000; t0 += 10) {
            net.deliver(t0, [&](int to, int from, const uint8_t* d, size_t len) { pc[to].f.route(from, d, len, t0); });
            if (t0 % 100 == 0) for (int i = 0; i < n; i++) pc[i].f.pump(t0, [&](const uint8_t* b, size_t len) { net.send(i, n, b, len, t0); });
        }
        for (int i = 0; i < n; i++) if (!pc[i].f.agreed()) { std::printf("FAIL: PC %d of %d not agreed after 30 s\n", i, n); return false; }
        t = t0;
    }
    // match 1 ends: Fight again without an earlier pick (the native roster stands), then random rounds, then a forced Select character and two Fight agains
    if (!flow_round(r, net, pc, n, 1, jspg::REMATCH, slots, members, &t, &had_pair, false)) return false;
    for (uint16_t s = 2; s < 5; s++) if (!flow_round(r, net, pc, n, s, jspg::NONE, slots, members, &t, &had_pair, false)) return false;
    if (!flow_round(r, net, pc, n, 5, jspg::CHARSELECT, slots, members, &t, &had_pair, false)) return false;
    PairOut before; pc[0].f.pair(&before);
    for (uint16_t s = 6; s < 8; s++) if (!flow_round(r, net, pc, n, s, jspg::REMATCH, slots, members, &t, &had_pair, false)) return false;
    PairOut after; pc[0].f.pair(&after);
    for (int i = 0; i < n; i++) if (before.pick[i].fighter != after.pick[i].fighter || before.pick[i].support != after.pick[i].support) { std::printf("FAIL: Fight again changed a pick\n"); return false; }
    // a Fight again never carries an explicit Versus / Together on: the room's teams (Versus without room teams)
    if (after.mode() != (pc[0].f.room_teams() ? jspk::ROOM : jspk::VERSUS)) { std::printf("FAIL: Fight again kept a team choice\n"); return false; }
    return true;
}


static void test_flow_leave()
{
    {
        const int n = 2;
        Flow f[2]; uint8_t slots[2] = { 0, 1 };
        for (int i = 0; i < n; i++) CHECK(f[i].open(77, i, n, slots));
        for (int i = 0; i < n; i++) f[i].match_over(3, 0);
        CHECK(f[1].choose(jspg::LEAVE, 10));
        Act seen[4] = {};
        for (uint64_t t = 10; t < 3000; t += 10) {
            for (int i = 0; i < n; i++) {
                f[i].pump(t, [&](const uint8_t* b, size_t len) { for (int j = 0; j < n; j++) if (j != i) f[j].route(i, b, len, t); });
                const Act a = f[i].poll(t); if (a != Act::None) seen[i] = a;
            }
        }
        CHECK(seen[1] == Act::LeaveGiveUp);
        for (int i = 0; i < n; i++) if (i != 1) { CHECK(seen[i] == Act::LeaveClose); CHECK(!f[i].hold()); }
    }
    // the link goes silent during the prompt: LeaveClose (no give-up); idle: LeaveGiveUp
    Flow a, b; uint8_t slots[2] = { 0, 1 };
    jspg::Config pc; pc.idle_ms = 20000; jspk::Config kc;
    CHECK(a.open(5, 0, 2, slots) && b.open(5, 1, 2, slots)); a.set_config(pc, kc); b.set_config(pc, kc);
    a.match_over(1, 0);
    Act got = Act::None;
    for (uint64_t t = 0; t <= 9000 && got == Act::None; t += 100) { a.pump(t, [](const uint8_t*, size_t) {}); got = a.poll(t); }
    CHECK(got == Act::LeaveClose);
    a.match_over(2, 10000); b.match_over(2, 10000);
    got = Act::None;
    for (uint64_t t = 10000; t <= 31000 && got == Act::None; t += 100) {
        a.pump(t, [&](const uint8_t* d, size_t n) { b.route(0, d, n, t); }); b.pump(t, [&](const uint8_t* d, size_t n) { a.route(1, d, n, t); });
        got = a.poll(t); b.poll(t);
    }
    CHECK(got == Act::LeaveGiveUp);
    // the pick round loses a player (nothing heard for 8 s while picking): Lost
    Flow c, d;
    CHECK(c.open(6, 0, 2, slots) && d.open(6, 1, 2, slots)); c.set_config(pc, kc); d.set_config(pc, kc);
    c.match_over(1, 0); d.match_over(1, 0);
    CHECK(c.choose(jspg::CHARSELECT, 1) && d.choose(jspg::CHARSELECT, 1));
    Act lc = Act::None;
    for (uint64_t t = 0; t < 30000 && lc != Act::Lost; t += 100) {
        c.pump(t, [&](const uint8_t* x, size_t n) { d.route(0, x, n, t); });
        if (t < 2000) d.pump(t, [&](const uint8_t* x, size_t n) { c.route(1, x, n, t); });   // d dies after 2 s
        const Act a1 = c.poll(t); if (a1 != Act::None) lc = a1; d.poll(t);
    }
    CHECK(lc == Act::Lost && !c.hold());
}

static void test_routing()
{
    Flow f; uint8_t slots[2] = { 0, 1 };
    const uint8_t hs[] = { 'J', 'S', 'H', '1', 0 };
    const uint8_t pmsg[1 + jspg::kMsgLen] = { 'P' }, cmsg[1 + jspk::kMsgLen] = { 'C' };
    CHECK(!f.route(1, hs, sizeof hs, 0));   // a handshake message is not ours
    CHECK(f.route(1, pmsg, sizeof pmsg, 0) && f.route(1, cmsg, sizeof cmsg, 0));   // consumed (dropped) even with no link open
    CHECK(!f.route(1, nullptr, 0, 0));
    PairOut p; CHECK(!f.pair(&p) && !f.active() && !f.hold());
    CHECK(!f.open(1, 0, 1, slots) && !f.open(1, 2, 2, slots));
    const uint8_t dupl[2] = { 1, 1 }; CHECK(!f.open(1, 0, 2, dupl));
    // a pick message of an older link (another session tag) never changes this link's round
    Flow h, j, old;
    CHECK(h.open(1000, 0, 2, slots) && j.open(1000, 1, 2, slots) && old.open(999, 1, 2, slots));
    h.match_over(1, 0); j.match_over(1, 0); old.match_over(1, 0);
    CHECK(h.choose(jspg::CHARSELECT, 1) && j.choose(jspg::CHARSELECT, 1) && old.choose(jspg::CHARSELECT, 1));
    for (uint64_t t = 0; t < 1500; t += 100) {
        h.pump(t, [&](const uint8_t* d, size_t n) { j.route(0, d, n, t); old.route(0, d, n, t); });
        j.pump(t, [&](const uint8_t* d, size_t n) { h.route(1, d, n, t); });
        h.poll(t); j.poll(t);
    }
    jspk::Pick stale; stale.fighter = 0x77; old.poll(1500);
    for (uint64_t t = 1500; t < 3000; t += 100) {   // old locks 0x77 and keeps sending: h never takes it
        if (t == 1500) old.submit(stale, true);
        old.pump(t, [&](const uint8_t* d, size_t n) { h.route(1, d, n, t); });
        h.pump(t, [](const uint8_t*, size_t) {});
    }
    CHECK(h.round().state() == jspk::PICKING && !h.round().locked_of(1) && h.round().pick_of(1).fighter != 0x77);
    CHECK(h.routed() > 0 && h.sent() > 0);
}

static void test_members()
{
    // the record at a player's slot is a COM: the fallback gives the human records in record order to the players in slot order
    PairOut p; p.n = 2; p.slot[0] = 0; p.slot[1] = 1; p.self_slot = 1; p.pick[0].fighter = 0x21; p.pick[1].fighter = 0x22;
    uint8_t slots_room[2] = { 1, 3 }; uint16_t mem[2] = { 1, 2 };
    uint8_t img[jspk::kRoomSize]; make_room(img, 2, slots_room, mem, 3);
    jspk::HumanPick hp[4];
    CHECK(members_of(img, p, hp) == MemberMap::Order && hp[0].member == 1 && hp[1].member == 2);
    MemberMap how; CHECK(apply_pair(img, p, nullptr, &how) == jspk::Result::Ok && how == MemberMap::Order);
    CHECK(jspk::be16(img + jspk::kOffRecords + jspk::kRecSize * 3 + jspk::kRecFighter) == 0x22);
    // only one human record for two players: refused, the image is untouched
    uint8_t one_slot[1] = { 2 }; uint16_t one_mem[1] = { 1 };
    make_room(img, 1, one_slot, one_mem, 4);
    uint8_t keep[jspk::kRoomSize]; std::memcpy(keep, img, sizeof keep);
    CHECK(apply_pair(img, p, nullptr, &how) == jspk::Result::HumansMismatch && how == MemberMap::None && !std::memcmp(keep, img, sizeof keep));
    CHECK(key_on("1") && !key_on("0") && !key_on(nullptr) && !key_on("") && !key_on("10") && !key_on("yes"));
}


// ---- the host's start vs a late lock; spoofed senders ----
static void test_late_lock()
{
    // two PCs; the joiner locks late and the host's answer to it is held back: the host cannot start, nothing is committed early, and the
    // joiner's early "in the room" goes out only once its round is READY
    Flow h, j; uint8_t slots[2] = { 0, 1 };
    jspg::Config pc; pc.idle_ms = 600000; jspk::Config kc; kc.idle_ms = 600000;
    CHECK(h.open(42, 0, 2, slots) && j.open(42, 1, 2, slots)); h.set_config(pc, kc); j.set_config(pc, kc);
    uint64_t t = 0;
    auto both = [&](bool h_to_j, bool j_to_h) {
        h.pump(t, [&](const uint8_t* d, size_t n) { if (h_to_j) j.route(0, d, n, t); });
        j.pump(t, [&](const uint8_t* d, size_t n) { if (j_to_h) h.route(1, d, n, t); });
        h.poll(t); j.poll(t); t += 100;
    };
    h.match_over(1, 0); j.match_over(1, 0);
    CHECK(h.choose(jspg::CHARSELECT, 1) && j.choose(jspg::CHARSELECT, 1));
    for (int k = 0; k < 20; k++) both(true, true);
    CHECK(h.pick_on() && j.pick_on() && h.block_start() && !j.block_start());   // only the host's start is held
    jspk::Pick hp; hp.fighter = 7; jspk::Pick jp; jp.fighter = 4;
    CHECK(h.submit(hp, true));
    h.in_room(true); j.in_room(true);   // both in the room early
    for (int k = 0; k < 10; k++) both(false, true);   // from here the host's messages do not reach the joiner
    CHECK(!h.start_ok() && h.block_start() && !h.round().in_room_of(1) && !h.round().in_room_of(0));   // nobody READY: no flag out
    CHECK(j.submit(jp, true));
    both(false, true);   // the joiner's lock reaches the host, the host's answer does not reach the joiner
    PairOut p;
    for (int k = 0; k < 10; k++) {
        both(false, true);
        CHECK(h.round().state() != jspk::READY && !h.start_ok() && h.block_start());   // host holds all locked picks, but the joiner has not seen them
        CHECK(!h.pair(&p) && !j.pair(&p) && h.round().locked_count() == 2);       // nothing committed on either PC
    }
    for (int k = 0; k < 10 && !h.start_ok(); k++) both(true, true);
    CHECK(h.start_ok() && !h.block_start() && j.round().state() == jspk::READY && h.round().in_room_of(1));
    PairOut ph, pj; CHECK(h.pair(&ph) && j.pair(&pj));
    CHECK(ph.n == 2 && pj.n == 2 && ph.pick[0] == pj.pick[0] && ph.pick[1] == pj.pick[1] && ph.pick[0].fighter == 7 && ph.pick[1].fighter == 4);
    // a round that never became READY here (the fight started by hand anyway) leaves the previous pair
    h.fight_running(); j.fight_running();
    h.match_over(2, t); j.match_over(2, t);
    CHECK(h.choose(jspg::CHARSELECT, t) && j.choose(jspg::CHARSELECT, t));
    for (int k = 0; k < 20; k++) both(true, true);
    jspk::Pick other; other.fighter = 9; CHECK(h.submit(other, true));
    h.fight_running();
    CHECK(h.pair(&p) && p.pick[0].fighter == 7);   // still the committed pick of match 1
    CHECK(h.active());
}
static void test_spoofed()
{
    // 2 players: the 'P' message has no player field; only the one other peer may send it
    Flow a; uint8_t s2[2] = { 0, 1 }; CHECK(a.open(5, 0, 2, s2)); a.match_over(1, 0);
    jspg::Msg pm; pm.seq = 1; pm.rev = 3; pm.pick = jspg::LEAVE; uint8_t pb[1 + jspg::kMsgLen]; pb[0] = kTagPostgame; jspg::encode(pm, pb + 1);
    CHECK(a.route(0, pb, sizeof pb, 1) && a.spoofed() == 1 && a.postgame().outcome() == jspg::PENDING);   // from this PC's own peer id
    CHECK(a.route(5, pb, sizeof pb, 1) && a.spoofed() == 2 && a.postgame().outcome() == jspg::PENDING);   // from no player of the link
    CHECK(a.route(1, pb, sizeof pb, 1) && a.postgame().outcome() == jspg::O_LEAVE);
    // a pick message that claims to be player 1's from this PC's own peer id is refused; from player 1 it counts
    Flow h, j; CHECK(h.open(78, 0, 2, s2) && j.open(78, 1, 2, s2));
    h.match_over(2, 100); j.match_over(2, 100); CHECK(h.choose(jspg::CHARSELECT, 100) && j.choose(jspg::CHARSELECT, 100));
    for (uint64_t t = 100; t < 2000; t += 100) {
        h.pump(t, [&](const uint8_t* d, size_t n) { j.route(0, d, n, t); }); j.pump(t, [&](const uint8_t* d, size_t n) { h.route(1, d, n, t); });
        h.poll(t); j.poll(t);
    }
    CHECK(h.round().state() == jspk::PICKING);
    jspk::Msg m; m.session = jspk::session_tag(78); m.seq = 2; m.rev = 500; m.pick.fighter = 0x13; m.locked = true; m.player = 1; m.saw = 3;
    uint8_t cb[1 + jspk::kMsgLen]; cb[0] = kTagPick; jspk::encode(m, cb + 1);
    const uint64_t before = h.spoofed();
    CHECK(h.route(0, cb, sizeof cb, 2000) && h.spoofed() == before + 1 && !h.round().locked_of(1));
    CHECK(h.route(1, cb, sizeof cb, 2000) && h.round().locked_of(1) && h.round().pick_of(1).fighter == 0x13);   // from its real sender
    // 3 or 4 players are not in this build: open() refuses them
    Flow x; uint8_t s3[3] = { 0, 1, 2 }; CHECK(!x.open(9, 0, 3, s3) && !x.is_open());
}
// VERSUS / TOGETHER (the host's JSP_PICK_ROOM_TEAMS=0, or the versus safeguard on): the roster write ignores the record team bytes (a PC whose
// versus_apply swapped them writes the same roster) and leaves R+0x08 / +0x0C
static void test_apply_teams()
{
    uint8_t slots[2] = { 0, 1 }; uint16_t mem[2] = { 1, 2 };
    uint8_t a[jspk::kRoomSize], b2[jspk::kRoomSize]; make_room(a, 2, slots, mem, 11); std::memcpy(b2, a, sizeof a);
    // b2: as if this PC's versus_apply swapped the second human with a COM of the other team
    std::swap(b2[jspk::kOffRecords + jspk::kRecSize * 1 + jspk::kRecTeam], b2[jspk::kOffRecords + jspk::kRecSize * 2 + jspk::kRecTeam]);
    b2[jspk::kOffSelfFighter + 3] ^= 0x5A;   // and its own pick block differs (it is per PC)
    const uint8_t self_a = a[jspk::kOffSelfFighter + 3], self_b = b2[jspk::kOffSelfFighter + 3];
    for (int mode = 0; mode < 2; mode++) {
        uint8_t x[jspk::kRoomSize], y[jspk::kRoomSize]; std::memcpy(x, a, sizeof a); std::memcpy(y, b2, sizeof b2);
        PairOut p; p.n = 2; p.slot[0] = 0; p.slot[1] = 1; p.pick[0].fighter = 3; p.pick[1].fighter = 5; p.pick[0].mode = mode ? jspk::TOGETHER : jspk::VERSUS;
        p.pick[0].room = false;   // the host's room-teams bit off
        CHECK(p.mode() == (mode ? jspk::TOGETHER : jspk::VERSUS));
        p.self_slot = 0; CHECK(apply_pair(x, p) == jspk::Result::Ok);
        p.self_slot = 1; CHECK(apply_pair(y, p) == jspk::Result::Ok);
        for (uint32_t i = 0; i < jspk::kRoomSize; i++) if (i != jspk::kOffSelfFighter + 3) CHECK(x[i] == y[i]);
        CHECK(x[jspk::kOffSelfFighter + 3] == self_a && y[jspk::kOffSelfFighter + 3] == self_b);   // not written
        const uint8_t t0 = x[jspk::kOffRecords + jspk::kRecTeam], t1 = x[jspk::kOffRecords + jspk::kRecSize + jspk::kRecTeam];
        CHECK(t0 == 0 && (mode ? t1 == 0 : t1 == 1));
    }
}


static void set_env(const char* k, const char* v)
{
#ifdef _WIN32
    _putenv_s(k, v ? v : "");
#else
    if (v) setenv(k, v, 1); else unsetenv(k);
#endif
}
static void test_open_env()
{
    const uint8_t slots[2] = { 0, 1 };
    struct Case { const char* room; const char* versus; bool want; };
    const Case cases[] = {
        { nullptr, nullptr, true }, { "0", nullptr, false }, { "1", nullptr, true }, { nullptr, "1", false }, { "1", "1", true },
        { nullptr, "0", true }, { "junk", nullptr, true }, { "0", "1", false },
    };
    for (const Case& c : cases) {
        set_env(jspk::kRoomTeamsKey, c.room); set_env(jspk::kVersusKey, c.versus);
        Flow f; CHECK(f.open(0x9900u, 0, 2, slots) && f.room_teams() == c.want);
        f.set_room_teams(!c.want); CHECK(f.open(0x9901u, 0, 2, slots) && f.room_teams() == c.want);   // open() reads it again (a new link)
    }
    set_env(jspk::kRoomTeamsKey, nullptr); set_env(jspk::kVersusKey, nullptr);
}


// ---- the switch handshake (JSP_ROLLBACK_PICK on one PC only must not leave it in a prompt) ----
static void test_hello_wire()
{
    Hello h; h.session = 0x12345678u; h.heard = 0x5; h.player = 2; h.declined = 0x1234;
    uint8_t b[kHelloLen]; hello_encode(h, b);
    Hello o; CHECK(hello_decode(b, kHelloLen, &o) && o.session == h.session && o.heard == 5 && o.player == 2 && o.declined == 0x1234);
    for (size_t i = 0; i < kHelloLen; i++) for (int bit = 0; bit < 8; bit++) { uint8_t c[kHelloLen]; std::memcpy(c, b, sizeof c); c[i] ^= (uint8_t)(1u << bit); CHECK(!hello_decode(c, kHelloLen, &o)); }
    CHECK(!hello_decode(b, kHelloLen - 1, &o) && !hello_decode(nullptr, kHelloLen, &o));
    Hello z; z.session = 0; uint8_t zb[kHelloLen]; hello_encode(z, zb); CHECK(!hello_decode(zb, kHelloLen, &o));   // session tag 0 never
    // a hello is never a choice message, and the choice messages are never hellos (length and magic)
    jspg::Msg pm; CHECK(!jspg::decode(b, kHelloLen, &pm));
    uint8_t p8[jspg::kMsgLen]; pm.seq = 1; pm.rev = 2; jspg::encode(pm, p8); CHECK(!hello_decode(p8, jspg::kMsgLen, &o));
}
// a and b are players 0 and 1 of one link; a_to_b / b_to_a: whether this tick's messages arrive
static void pump2(Flow& a, Flow& b, uint64_t t, bool a_to_b = true, bool b_to_a = true)
{
    a.pump(t, [&](const uint8_t* d, size_t n) { if (a_to_b) b.route(0, d, n, t); });
    b.pump(t, [&](const uint8_t* d, size_t n) { if (b_to_a) a.route(1, d, n, t); });
}
static void test_switch()
{
    uint8_t slots[2] = { 0, 1 };
    jspg::Config pc; jspk::Config kc;   // the shipped timeouts (prompt idle 180 s)
    {   // only A has JSP_ROLLBACK_PICK=1: B's Flow stays closed (jsp_net_game.cpp opens it only with the switch on)
        Flow a, b; CHECK(a.open(900, 0, 2, slots)); a.set_config(pc, kc);
        for (uint64_t t = 0; t < 30000; t += 100) pump2(a, b, t);
        CHECK(!a.agreed() && !b.is_open() && b.off_hellos() >= 25);   // B saw A's hellos (logged once there) and sent nothing
        CHECK(!a.match_end(1, 30000) && a.decline_why() == 1);           // no prompt on A: both behave as off
        CHECK(!a.hold() && !a.postgame().on() && a.poll(30000) == Act::None && !a.active());
        for (uint64_t t = 30000; t < 300000; t += 100) { pump2(a, b, t); CHECK(a.poll(t) == Act::None); }
        CHECK(!a.hold());
        // without the switch handshake the same match end would open opened the prompt on A and hold it for the idle timeout (the stall): the link is alive (B's other
        // traffic), so only idle_ms ends it
        Flow old; CHECK(old.open(900, 0, 2, slots)); old.set_config(pc, kc);
        old.match_over(1, 0);
        const uint8_t hs[] = { 'J', 'S', 'H', '1', 0 };
        uint64_t left_at = 0;
        for (uint64_t t = 0; t < 300000 && !left_at; t += 100) { old.route(1, hs, sizeof hs, t); old.pump(t, [](const uint8_t*, size_t) {}); if (old.poll(t) != Act::None) left_at = t; }
        CHECK(left_at >= 179000);
    }
    {   // both on, a clean link: agreed within 2 s, the prompt opens on both
        Flow a, b; CHECK(a.open(901, 0, 2, slots) && b.open(901, 1, 2, slots)); a.set_config(pc, kc); b.set_config(pc, kc);
        uint64_t t = 0;
        for (; t < 10000 && !(a.agreed() && b.agreed()); t += 100) pump2(a, b, t);
        CHECK(a.agreed() && b.agreed() && t <= 2000);
        CHECK(a.match_end(1, t) && b.match_end(1, t) && a.hold() && b.hold());
        CHECK(a.choose(jspg::REMATCH, t) && b.choose(jspg::REMATCH, t));
        Act aa = Act::None, ab = Act::None;
        for (uint64_t e = t + 2000; t < e; t += 100) { pump2(a, b, t); const Act x = a.poll(t), y = b.poll(t); if (x != Act::None && aa == Act::None) aa = x; if (y != Act::None && ab == Act::None) ab = y; }
        CHECK(aa == Act::Rematch && ab == Act::Rematch);
    }
    {   // both on, but B never got A's hello that says A heard B (lost at the end of the match): A agreed, B did not
        Flow a, b; CHECK(a.open(902, 0, 2, slots) && b.open(902, 1, 2, slots)); a.set_config(pc, kc); b.set_config(pc, kc);
        pump2(a, b, 0, true, false);   // A's first hello (heard nothing) reaches B; B's first reaches nobody
        for (uint64_t t = 100; t < 5000; t += 100) pump2(a, b, t, false, true);   // from here only B -> A
        CHECK(a.agreed() && !b.agreed());
        CHECK(a.match_end(1, 5000) && a.hold());                                  // A opens its prompt ...
        CHECK(!b.match_end(1, 5000) && b.decline_why() == 1 && !b.hold());        // ... B declines it (its next hello says so at once)
        uint64_t off_at = 0;
        for (uint64_t t = 5000; t < 8000 && !off_at; t += 100) { pump2(a, b, t); if (a.poll(t) == Act::PeerOff) off_at = t; b.poll(t); }
        CHECK(off_at && off_at <= 5200 && !a.hold() && !a.postgame().on());       // A's prompt closed within one hello
        for (uint64_t t = 8000; t < 9000; t += 100) { pump2(a, b, t); CHECK(a.poll(t) == Act::None); }   // once
        CHECK(a.agreed() && b.agreed());                                          // the next match has the menu on both
        CHECK(a.match_end(2, 9000) && b.match_end(2, 9000) && a.hold() && b.hold());
    }
    {   // B's decline reaches A before A's own match end: A does not open its prompt at all
        Flow a, b; CHECK(a.open(903, 0, 2, slots) && b.open(903, 1, 2, slots)); a.set_config(pc, kc); b.set_config(pc, kc);
        pump2(a, b, 0, true, false);
        for (uint64_t t = 100; t < 5000; t += 100) pump2(a, b, t, false, true);
        CHECK(!b.match_end(4, 5000));
        for (uint64_t t = 5000; t < 5300; t += 100) pump2(a, b, t, false, true);
        CHECK(!a.match_end(4, 5300) && a.decline_why() == 2 && !a.hold() && a.poll(5300) == Act::None);
    }
    {   // an older link's hello and a forged sender change nothing
        Flow a, b, old; CHECK(a.open(904, 0, 2, slots) && b.open(904, 1, 2, slots) && old.open(903, 1, 2, slots));
        for (uint64_t t = 0; t < 5000; t += 100) old.pump(t, [&](const uint8_t* d, size_t n) { a.route(1, d, n, t); });
        CHECK(!a.agreed());
        Hello h; h.session = jspk::session_tag(904); h.player = 0; h.heard = 3; uint8_t hb[1 + kHelloLen]; hb[0] = kTagPostgame; hello_encode(h, hb + 1);
        const uint64_t sp = a.spoofed();
        CHECK(a.route(1, hb, sizeof hb, 10) && a.spoofed() == sp + 1 && !a.agreed());   // claims player 0 from peer 1
    }
}

// ---- the freeze owner while the menu is up ----
static_assert(kFreezeMs == jsr::kFailMs, "the menu's freeze deadline is the frame clock's");
// Two agreed PCs at the prompt of match seq; both games flip until `froze_at` (A only stops flipping then). Returns the time B got its act.
struct FreezeRun { Act a = Act::None, b = Act::None; uint64_t b_at = 0, a_froze_at = 0; bool a_hold = true, b_hold = true, b_block = true; };
static FreezeRun freeze_run(int stage, uint64_t froze_at, uint64_t end)
{
    // stage 0: nobody chose; 1: A chose Fight again, B not yet; 2: Select character, both picking; 3: READY, B (the host) in the room, A (joiner) not
    FreezeRun r; uint8_t slots[2] = { 0, 1 };
    Flow b, a;   // b = player 0 (host), a = player 1 (joiner): the joiner's game freezes
    jspg::Config pc; jspk::Config kc;   // shipped timeouts: prompt idle 180 s, pick idle 120 s + wait 60 s
    CHECK(b.open(950, 0, 2, slots) && a.open(950, 1, 2, slots)); b.set_config(pc, kc); a.set_config(pc, kc);
    uint64_t t = 0;
    auto tick = [&](bool a_main) {
        if (t < froze_at) a.game_alive(t);
        b.game_alive(t);
        b.pump(t, [&](const uint8_t* d, size_t n) { a.route(0, d, n, t); });
        a.pump(t, [&](const uint8_t* d, size_t n) { b.route(1, d, n, t); });   // the pump thread runs on, frozen game or not
        if (a.take_froze() && !r.a_froze_at) r.a_froze_at = t;
        const Act y = b.poll(t); if (y != Act::None && y != Act::CharSelect && y != Act::Rematch && y != Act::Ready && r.b == Act::None) { r.b = y; r.b_at = t; }   // the first leave-like act
        if (a_main) a.poll(t);
        t += 100;
    };
    for (; t < 3000;) tick(true);
    CHECK(a.agreed() && b.agreed() && a.match_end(1, t) && b.match_end(1, t));
    if (stage == 1) CHECK(a.choose(jspg::REMATCH, t));
    if (stage >= 2) { CHECK(a.choose(jspg::CHARSELECT, t) && b.choose(jspg::CHARSELECT, t)); for (int k = 0; k < 10; k++) tick(true); }
    if (stage == 3) {
        jspk::Pick p; p.fighter = 7;
        CHECK(a.submit(p, true) && b.submit(p, true));
        for (int k = 0; k < 20; k++) tick(true);
        b.in_room(true);
        for (int k = 0; k < 10; k++) tick(true);
        CHECK(b.round().state() == jspk::READY && !b.start_ok() && b.block_start());   // the host waits for the joiner's room flag
    }
    while (t < end) tick(t < froze_at);   // A's main thread is stuck too (no poll) once its game froze
    r.a = a.poll(t); r.a_hold = a.hold(); r.b_hold = b.hold(); r.b_block = b.block_start();
    return r;
}
static void test_freeze()
{
    for (int stage = 0; stage <= 3; stage++) {
        const FreezeRun r = freeze_run(stage, 10000, 120000);
        CHECK(r.a_froze_at >= 10000 + kFreezeMs - 100 && r.a_froze_at <= 10000 + kFreezeMs + 200);   // found by the pump thread, on time
        CHECK(r.b == Act::PeerFroze || (stage == 0 && r.b == Act::LeaveClose));                    // the other PC closes at once ...
        CHECK(r.b_at >= r.a_froze_at && r.b_at <= r.a_froze_at + 300);                              // ... not after the idle timeout
        CHECK(!r.b_hold && !r.b_block);                                                             // no hold, the host's Cross is free
        CHECK(r.a == Act::Froze && !r.a_hold);                                                      // the frozen PC's main thread, back
        if (r.b == Act::None) std::printf("  freeze stage %d: no act on the other PC\n", stage);
    }
    {   // a game that runs (flips) never trips it: the prompt left alone ends by the idle timeout (180 s) as before
        const FreezeRun r = freeze_run(0, 1000000, 200000);
        CHECK(r.a_froze_at == 0 && (r.b == Act::LeaveGiveUp || r.b == Act::LeaveClose) && r.b_at >= 180000);
    }
    {   // no flip while the match ran is not counted: the deadline starts at the match end (the prompt), not at the last flip before it
        Flow a; uint8_t slots[2] = { 0, 1 }; CHECK(a.open(951, 0, 2, slots));
        a.game_alive(1000);
        a.match_over(1, 500000);
        for (uint64_t t = 500000; t < 500000 + kFreezeMs - 100; t += 100) { a.pump(t, [](const uint8_t*, size_t) {}); CHECK(!a.frozen()); }
        // and a declined match (no menu) is never watched
        Flow c; CHECK(c.open(952, 0, 2, slots)); c.game_alive(1); CHECK(!c.match_end(1, 1000));
        for (uint64_t t = 1000; t < 200000; t += 100) { c.pump(t, [](const uint8_t*, size_t) {}); CHECK(!c.frozen() && !c.take_froze()); }
    }
    {   // the gone bit on the wire
        Hello h; h.session = 9; h.gone = true; h.heard = 0xF; uint8_t b[kHelloLen]; hello_encode(h, b);
        Hello o; CHECK(hello_decode(b, kHelloLen, &o) && o.gone && o.heard == 0xF);
        b[6] |= 0x20; CHECK(!hello_decode(b, kHelloLen, &o));
    }
}


// ---- the window closes at the menu (jsp_net_quitting's call): the other PC closes its round at once ----
static void test_quitting()
{
    uint8_t slots[2] = { 0, 1 };
    for (int stage = 0; stage <= 3; stage++)
        for (int quitter = 0; quitter < 2; quitter++) {   // the host and the joiner
            Flow f[2]; jspg::Config pc; jspk::Config kc;
            for (int i = 0; i < 2; i++) { CHECK(f[i].open(9600u + (uint64_t)(stage * 10 + quitter), i, 2, slots)); f[i].set_config(pc, kc); }
            uint64_t t = 0;
            Act act[2] = {}; uint64_t act_at[2] = {};
            auto tick = [&](bool q_alive) {
                for (int i = 0; i < 2; i++) {
                    if (i == quitter && !q_alive) continue;
                    f[i].pump(t, [&](const uint8_t* d, size_t n) { f[i ^ 1].route(i, d, n, t); });
                }
                for (int i = 0; i < 2; i++) {
                    if (i == quitter && !q_alive) continue;
                    const Act a = f[i].poll(t);
                    if (a != Act::None && a != Act::Rematch && a != Act::CharSelect && a != Act::Ready && act[i] == Act::None) { act[i] = a; act_at[i] = t; }
                }
                t += 100;
            };
            for (; t < 3000;) tick(true);
            Flow& a = f[quitter];
            CHECK(!a.quitting(t));   // no menu yet: nothing to tell
            CHECK(f[0].match_end(1, t) && f[1].match_end(1, t));
            if (stage == 1) CHECK(a.choose(jspg::REMATCH, t));
            if (stage >= 2) for (int i = 0; i < 2; i++) CHECK(f[i].choose(jspg::CHARSELECT, t));
            for (int k = 0; k < 10; k++) tick(true);
            if (stage == 3) {
                jspk::Pick p; p.fighter = 9;
                for (int i = 0; i < 2; i++) CHECK(f[i].submit(p, true));
                for (int k = 0; k < 20; k++) tick(true);
                for (int i = 0; i < 2; i++) CHECK(f[i].round().state() == jspk::READY);
            }
            for (int i = 0; i < 2; i++) CHECK(act[i] == Act::None);
            const uint64_t quit_at = t + 30;   // between two pump ticks (the game thread polls in between)
            bool gone = false, leave = false;
            CHECK(a.quitting(quit_at));
            a.pump(quit_at, [&](const uint8_t* b, size_t len) {   // at once, under the same lock
                Hello h; if (b[0] == kTagPostgame && hello_decode(b + 1, len - 1, &h) && h.gone) gone = true;
                if (b[0] == kTagPostgame && len == 1 + jspg::kMsgLen) { jspg::Msg pm; if (jspg::decode(b + 1, len - 1, &pm) && pm.pick == jspg::LEAVE) leave = true; }
                f[quitter ^ 1].route(quitter, b, len, quit_at);
            });
            CHECK(gone);
            if (stage == 0) CHECK(leave);
            CHECK(!a.quitting(quit_at));   // told once
            for (int k = 0; k < 30; k++) CHECK(a.poll(quit_at + (uint64_t)k) == Act::None);   // inert: nothing on the game thread closes the link
            t = quit_at;   // the clock moves on to the moment the window closed; the other PC's reaction is timed from here
            const uint64_t dead_at = quit_at + 3000;   // the process's exit grace: the pump thread resends until then
            for (uint64_t e = t + 10000; t < e;) tick(t < dead_at);
            const int o = quitter ^ 1;
            CHECK(act[o] == Act::PeerFroze || act[o] == Act::LeaveClose);
            CHECK(act_at[o] >= quit_at && act_at[o] <= quit_at + 300);
            CHECK(!f[o].hold() && !f[o].block_start());
        }
}

// ---- one PC's match ends abnormally (Flow::decline): the other PC's open prompt closes at once ----
static void test_abnormal_end()
{
    uint8_t slots[2] = { 0, 1 };
    for (int bad = 0; bad < 2; bad++) {
        Flow f[2]; jspg::Config pc; jspk::Config kc;
        for (int i = 0; i < 2; i++) { CHECK(f[i].open(9900u + (uint64_t)bad, i, 2, slots)); f[i].set_config(pc, kc); }
        uint64_t t = 0; Act act[2] = {}; uint64_t act_at[2] = {};
        auto tick = [&]() {
            pump2(f[0], f[1], t);
            for (int i = 0; i < 2; i++) { const Act a = f[i].poll(t); if (a == Act::PeerOff || a == Act::LeaveClose || a == Act::LeaveGiveUp || a == Act::PeerFroze) { if (act[i] == Act::None) { act[i] = a; act_at[i] = t; } } }
            t += 100;
        };
        for (; t < 3000;) tick();
        // match 1: Select character with the host's explicit Together; committed on both PCs
        CHECK(f[0].match_end(1, t) && f[1].match_end(1, t));
        for (int i = 0; i < 2; i++) CHECK(f[i].choose(jspg::CHARSELECT, t));
        for (int k = 0; k < 10; k++) tick();
        for (int i = 0; i < 2; i++) {
            jspk::Pick p; p.fighter = (uint16_t)(0x20 + i);
            if (i == 0) { p.mode = jspk::TOGETHER; p.room = false; }
            CHECK(f[i].submit(p, true));
        }
        for (int k = 0; k < 30; k++) tick();
        for (int i = 0; i < 2; i++) { PairOut po; CHECK(f[i].round().state() == jspk::READY && f[i].pair(&po) && po.mode() == jspk::TOGETHER); }
        for (int i = 0; i < 2; i++) f[i].fight_running();
        for (int k = 0; k < 10; k++) tick();
        // match 2: PC `bad` ends abnormally, the other one ended it normally first and opened its prompt
        const int good = bad ^ 1;
        CHECK(f[good].match_end(2, t) && f[good].hold());
        for (int k = 0; k < 5; k++) tick();
        const uint64_t at = t;
        f[bad].decline(2);
        CHECK(!f[bad].hold() && f[bad].poll(t) == Act::None);
        for (int k = 0; k < 30; k++) tick();
        CHECK(act[good] == Act::PeerOff && act_at[good] <= at + 300);
        CHECK(act[bad] == Act::None);
        PairOut p0; CHECK(f[0].pair(&p0));
        for (int i = 0; i < 2; i++) {
            CHECK(!f[i].hold() && !f[i].postgame().on());
            PairOut po; CHECK(f[i].pair(&po));
            CHECK(po.mode() == jspk::ROOM && jspk::choice_of(po.pick[0]) == jspk::CHOICE_ROOM);   // the explicit Together does not carry on
            for (int j = 0; j < 2; j++) CHECK(po.pick[j] == p0.pick[j] && po.pick[j].fighter == 0x20 + j);   // same pair on both PCs, fighters kept
        }
        // the link goes on: match 3 ends normally on both PCs and the menu opens again
        for (int i = 0; i < 2; i++) f[i].fight_running();
        for (int k = 0; k < 10; k++) tick();
        CHECK(f[0].match_end(3, t) && f[1].match_end(3, t));
        for (int i = 0; i < 2; i++) CHECK(f[i].hold() && f[i].postgame().on());
    }
}

int main()
{
    test_hello_wire();
    test_switch();
    test_freeze();
    test_quitting();
    test_abnormal_end();
    test_postgame_two();
    test_routing();
    test_members();
    test_late_lock();
    test_spoofed();
    test_apply_teams();
    test_open_env();
    test_flow_leave();
    int fbad = 0, runs = 0;
    for (uint32_t s = 1; s <= 200; s++, runs++) if (!flow_random(s * 7919u + 26u, 2)) { if (fbad++ < 3) std::printf("FAIL flow run seed %u\n", s); fails++; }
    if (fails) { std::printf("net pick flow: %d failure(s)\n", fails); return 1; }
    std::printf("net pick flow (2 players): switch handshake (one PC on, a lost last hello, an early decline, old link, forged sender), freeze owner (prompt, chosen, picking, READY; no false trip), window close at the menu (4 stages, host and joiner, inert poll, sent at once), abnormal end on one PC, 2-player choice, routing, spoofed senders, late lock vs the host's start, member map, team bytes, Flow::open reads the room-teams switch, leave / silence / idle / lost, %d flow runs of 8 post-games ok\n", runs);
    return 0;
}
