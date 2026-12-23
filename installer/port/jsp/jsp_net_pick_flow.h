// jsp_net_pick_flow.h -- ENHANCEMENT (experimental rollback netcode; JSP_ROLLBACK_PICK=1, default 0 until a mapping run proves the game side): the
// wiring of the after-match prompt (jsp_net_postgame.h: Fight again / Select character / Leave) and the character pick (jsp_net_pick.h) on one
// rollback link of 2 players, as pure code (no Windows, no game memory), so installer/tools/net_pick_flow_test.cpp runs both PCs of it on the host.
// The net code is meant to hold one Flow per link under the pump mutex, route the link's 'P' / 'C' datagrams into it, send what it hands out,
// and act on what poll() returns; the battle builder's hook is meant to apply the agreed roster (apply_pair below). Nothing includes this header
// yet: those callers come in later changes, so it changes nothing in the game. The choice of 3..4 players is a later change too: open()
// refuses any other player count than 2 here.
//
// Four parts:
//   1. The switch handshake (below): the prompt opens only when both PCs have JSP_ROLLBACK_PICK=1.
//   2. Postgame: jspg::Agreement for the 2 players, behind the interface the flow uses.
//   3. Flow: one per PC and link. open() when the plan is known (player index = peer id, 0 = the host; battle slot of every player), route() every
//      datagram of the link's settings channel, pump() every pump tick, match_end() at a normal match end, poll() on the main thread. After a
//      Fight again AND after a Select character a pick round (jspk::PickAgreement) runs: for Fight again every player's last pick is locked at
//      once (the round only carries the "in the room" flags the host's start waits for); for Select character each player picks on its own PC.
//      hold() says when the native re-arm of the next match waits. pair() is what the builder applies: the last committed pair (a round is
//      committed when it becomes READY on this PC), else nothing (native roster). The SAME on every PC at the build because the fight cannot
//      start before every PC is READY: a PC sends "in the room" only once its round is READY, the host's start waits for every player's flag
//      (start_ok), and the net code is to swallow the host's own Cross on the room page while a round runs and start_ok is false (block_start).
//      route() takes the sender's peer id: a message whose player index is not its sender's is refused (counted in spoofed()).
//      The freeze owner while the menu is up: the frame clock's 60 s failure (jsp_stall_rule.h kFailMs) is watched only while a match runs,
//      and between matches the pump thread would keep answering for a game that no longer runs: the prompt's datagrams, the hellos and the
//      pick messages would go on, so the other PC would wait in its prompt for the idle timeout, and a host in a READY round with a frozen
//      joiner would never get its start (start_ok) and keep its Cross blocked. So the pump thread feeds game_alive() with every new flip; with
//      the menu up and no flip for kFreezeMs (= kFailMs) the pump thread leaves for this PC: Leave when no choice was made, no more pick
//      messages, and "gone" in every hello. The other PC closes its round at once (Act::PeerFroze); this PC's main thread, if it comes back,
//      gets Act::Froze and closes the link too.
//   4. apply_pair(): the roster write on a room image. Player i's room member id is the member id in the record at its battle slot (slot = record
//      index; 2 players: host slot 0, joiner slot 1). TODO-MAPPING (U5): if that record is a COM or has member id 0, the human records in
//      record order are given to the players in slot order (fallback, logged); both are functions of R and the plan only.
//      Agreed mode ROOM (the default: the host's pick carries the room-teams bit, JSP_PICK_ROOM_TEAMS): the record team bytes are the players'
//      choice in the room and are KEPT when they are a valid 2 + 2 (jsp_net_pick.h 3.; else the nearest valid layout). They are the host's
//      broadcast, the same bytes the game's own builder places from on every PC. Agreed mode VERSUS / TOGETHER (JSP_PICK_ROOM_TEAMS=0 on the
//      host, the versus safeguard on, or the picker's Together row): the record team bytes are cleared to "unset" before roster_apply, so the
//      teams come only from the member ids, the record order and the agreed mode (anchor team 0). This PC's own pick block (R+0x08 / +0x0C)
//      is NOT written: it would differ between PCs.
// ASSUMPTION: the after-fight menu, the room page and the builder entry behave as described in jsp_net_postgame.h and jsp_net_pick.h; none
// of it has run in a game yet.
#pragma once

#include "jsp_net_pick.h"
#include "jsp_net_postgame.h"

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <string>

namespace jspf {

inline constexpr uint8_t kTagPostgame = 'P', kTagPick = jspk::kTag;   // jsp_net_session.h kLinkTagPostgame / kLinkTagPick
inline constexpr const char* kKey = "JSP_ROLLBACK_PICK";
// JSP_ROLLBACK_PICK: exactly "1" turns the prompt, the pick and the roster write on; anything else (unset, 0, junk) = off (today's behaviour).
inline bool key_on(const char* v) { return v && v[0] == '1' && !v[1]; }

// ---- 1. the switch handshake ----
// JSP_ROLLBACK_PICK is read on each PC and is not one of the session handshake's values. With it on one PC only, that PC opened the prompt with
// the pad captured, never got an answer and sat in it until the idle + silence timeout (about 188 s) while the other PC was back in its room.
// Now every PC with the switch on sends a hello on its link (tag 'P', kHelloLen bytes) every kHelloMs until it agrees, then every kHelloSlowMs:
// heard = the players whose hello it holds; declined = the match (seq + 1) whose prompt it did not open (0 = none). A PC agrees once it holds
// every other player's hello AND every other player's hello says it heard this PC's. The prompt of a match opens only on agreement
// (Flow::match_end); a PC without agreement declines that match and says so in its hellos. A PC that opened its prompt and then hears that
// another player declined the same match closes it at once (Act::PeerOff), so a last hello lost at the very end of a match cannot leave one
// PC in a prompt the other never opened. A PC with the switch off sends nothing (its Flow is closed) and only counts the hellos it drops
// (off_hellos, logged once by jsp_net_game.cpp). Either way both PCs behave as off for that match and the log says why.
// Wire (kHelloLen = 11 bytes): [0] 0xBA [1] version 1 [2..5] session tag (u32 LE, never 0) [6] heard (bits 0-3), bit 4 gone (see 3: the freeze owner), bits 5-7 zero [7] player
// index 0..3 (bits 2-7 zero) [8..9] declined (u16 LE) [10] check: XOR of bytes 0..9 with 0x69. Its length and magic tell it from the
// 2-player choice (8 bytes, 0xB7).
inline constexpr uint8_t kHelloMagic = 0xBA, kHelloVersion = 1;
inline constexpr size_t kHelloLen = 11;
inline constexpr uint64_t kHelloMs = 1000, kHelloSlowMs = 3000;
inline constexpr uint64_t kFreezeMs = 60000;   // no flip this long with the menu up: the pump thread leaves for this PC (= jsr::kFailMs)
struct Hello { uint32_t session = 0; uint8_t heard = 0, player = 0; uint16_t declined = 0; bool gone = false; };
inline void hello_encode(const Hello& h, uint8_t out[kHelloLen])
{
    out[0] = kHelloMagic; out[1] = kHelloVersion;
    for (int i = 0; i < 4; i++) out[2 + i] = (uint8_t)(h.session >> (8 * i));
    out[6] = (uint8_t)((h.heard & 0x0F) | (h.gone ? 0x10 : 0)); out[7] = (uint8_t)(h.player & 3);
    out[8] = (uint8_t)h.declined; out[9] = (uint8_t)(h.declined >> 8);
    uint8_t x = 0x69; for (size_t i = 0; i < kHelloLen - 1; i++) x ^= out[i];
    out[10] = x;
}
inline bool hello_decode(const uint8_t* p, size_t n, Hello* h)
{
    if (!p || !h || n != kHelloLen || p[0] != kHelloMagic || p[1] != kHelloVersion || (p[6] & 0xE0) || (p[7] & 0xFC)) return false;
    uint8_t x = 0x69; for (size_t i = 0; i < kHelloLen - 1; i++) x ^= p[i];
    if (x != p[10]) return false;
    const uint32_t s = (uint32_t)p[2] | (uint32_t)p[3] << 8 | (uint32_t)p[4] << 16 | (uint32_t)p[5] << 24;
    if (!s) return false;
    h->session = s; h->heard = (uint8_t)(p[6] & 0x0F); h->gone = (p[6] & 0x10) != 0; h->player = p[7]; h->declined = (uint16_t)(p[8] | p[9] << 8);
    return true;
}

// ---- 2. the 2-player choice behind one interface ----
class Postgame {
public:
    static constexpr size_t kMaxMsg = kHelloLen > jspg::kMsgLen ? kHelloLen : jspg::kMsgLen;   // the largest 'P' message (the hello)
    void configure(int me, int n, uint32_t session = 1) { me_ = me; n_ = n; session_ = session; on_ = false; }
    bool start(uint16_t seq, uint64_t now, const jspg::Config& c = jspg::Config())
    {
        on_ = n_ == 2;
        if (on_) two_.start(seq, now, c);
        return on_;
    }
    void stop() { on_ = false; }
    bool on() const { return on_; }
    uint16_t seq() const { return two_.seq(); }
    bool pick(jspg::Choice c, uint64_t now) { return on_ && two_.pick(c, now); }
    bool receive_bytes(const uint8_t* p, size_t n, uint64_t now) { return n_ == 2 && two_.receive_bytes(p, n, now); }   // also before start(): kept aside for that seq
    void link_alive(uint64_t now) { if (on_) two_.link_alive(now); }
    void tick(uint64_t now) { if (on_) two_.tick(now); }
    // The message to send now (its length, 0 = none) into out[kMaxMsg].
    size_t take(uint64_t now, uint8_t* out)
    {
        if (!on_) return 0;
        jspg::Msg m; if (!two_.take(now, &m)) return 0;
        jspg::encode(m, out); return jspg::kMsgLen;
    }
    jspg::Outcome outcome() const { return on_ ? two_.outcome() : jspg::PENDING; }
    jspg::Reason reason() const { return on_ ? two_.reason() : jspg::R_NONE; }
    jspg::Choice mine() const { return on_ ? two_.mine() : jspg::NONE; }
    jspg::View view(int sel, uint64_t now) const { return two_.view(sel, now); }
    const char* outcome_text() const { return jspg::Agreement::outcome_text(outcome(), reason()); }

private:
    jspg::Agreement two_;
    int me_ = 0, n_ = 0;
    uint32_t session_ = 1;
    bool on_ = false;
};

// ---- 3. the flow of one link ----
// What the builder applies: n players (0 = nothing: the native roster stands), each one's battle slot and agreed pick, this PC's slot.
struct PairOut {
    int n = 0;
    uint8_t self_slot = 0;
    uint8_t slot[jspk::kMaxPlayers] = {};
    jspk::Pick pick[jspk::kMaxPlayers];
    jspk::TeamMode mode() const { return n ? jspk::agreed_mode(pick) : jspk::VERSUS; }
};
// What the main thread must do now (poll): each is returned once per post-game.
enum class Act : uint8_t {
    None = 0,
    LeaveGiveUp,   // this player left (its choice or the idle timeout): close the link, no rollback again in this native room
    LeaveClose,    // another player left or the link went silent: close the link; native pairing may open a new one for whoever stays
    Rematch,       // Fight again: back to the room (auto-skip), the round only carries "in the room"
    CharSelect,    // Select character: back to the room, then this player picks
    Ready,         // every player's pick is locked and every PC holds them all (the host may start)
    Lost,          // the pick round lost a player: like LeaveClose
    PeerOff,       // another PC did not open its prompt for this match (no switch agreement there): this prompt closed, the link stays
    Froze,         // this PC's game made no flip for kFreezeMs with the menu up: the pump thread left for it (see 3); close the link
    PeerFroze      // another PC's game froze with the menu up (its hello says gone): close the link, like LeaveClose
};
inline const char* act_name(Act a)
{
    switch (a) {
    case Act::None: return "none"; case Act::LeaveGiveUp: return "leave (this player)"; case Act::LeaveClose: return "leave (another player / link)";
    case Act::Rematch: return "fight again"; case Act::CharSelect: return "select character"; case Act::Ready: return "picks agreed"; case Act::Lost: return "pick round lost";
    case Act::PeerOff: return "the other PC's menu is off for this match";
    case Act::Froze: return "this game froze in the menu"; case Act::PeerFroze: return "the other PC's game froze in the menu";
    }
    return "?";
}

class Flow {
public:
    // A rollback link's plan is known: me = this PC's player index (its peer id; 0 = the host), n = players 2..4, slots[i] = player i's battle slot
    // (its room record index). false: refused (bad sizes, slots not distinct). The pick messages carry session_tag(plan_session): an older link's are refused.
    bool open(uint64_t plan_session, int me, int n, const uint8_t* slots)
    {
        *this = Flow();
        if (n != 2 || me < 0 || me >= n || !slots) return false;   // 2 players only in this build (the 3..4 player choice is a later change)
        for (int i = 0; i < n; i++) { if (slots[i] > 3) return false; for (int j = 0; j < i; j++) if (slots[i] == slots[j]) return false; }
        tag_ = jspk::session_tag(plan_session); me_ = me; n_ = n;
        for (int i = 0; i < n; i++) slots_[i] = slots[i];
        pg_.configure(me, n, tag_);
        room_teams_ = jspk::room_teams_from(std::getenv(jspk::kRoomTeamsKey), std::getenv(jspk::kVersusKey));
        return true;
    }
    void close() { *this = Flow(); }
    bool is_open() const { return n_ >= 2; }
    int players() const { return n_; }
    int me() const { return me_; }
    bool host() const { return is_open() && me_ == 0; }
    void set_config(const jspg::Config& pc, const jspk::Config& kc) { pcfg_ = pc; kcfg_ = kc; }
    // This PC's room-teams switch (open() reads JSP_PICK_ROOM_TEAMS; only the host's counts, jspk::agreed_mode). Before a round.
    void set_room_teams(bool on) { room_teams_ = on; }
    bool room_teams() const { return room_teams_; }

    // One datagram of the link's settings channel from peer id `peer` (the link's sender, = that player's index). true: a 'P' / 'C' message,
    // consumed here (also when this link runs no prompt, so the handshake objects never see one). A message whose player index is not its
    // sender's (or from no other player of this link) is dropped and counted (spoofed). Any datagram proves the link alive for the 2-player choice.
    bool route(int peer, const uint8_t* d, size_t len, uint64_t ms)
    {
        if (!d || !len) return false;
        if (d[0] != kTagPostgame && d[0] != kTagPick) { if (is_open()) pg_.link_alive(ms); return false; }
        routed_++;
        Hello h;
        const bool hello = d[0] == kTagPostgame && hello_decode(d + 1, len - 1, &h);
        if (!is_open()) { if (hello) off_hellos_++; return true; }   // this PC runs no prompt; the other PC's hello is counted
        if (peer < 0 || peer >= n_ || peer == me_) { spoofed_++; return true; }
        if (hello) {
            if (h.player != peer) { spoofed_++; return true; }
            if (h.session != tag_) return true;   // an older link's
            pg_.link_alive(ms);
            const uint8_t bit = (uint8_t)(1u << peer);
            if (!(hello_heard_ & bit)) { hello_heard_ |= bit; hello_dirty_ = true; }   // answer at once: the other PC learns it was heard
            if (h.heard & (1u << me_)) peer_heard_me_ |= bit;
            if (h.gone && pg_.on() && !peer_gone_) peer_gone_ = true;   // that PC's game froze with the menu up
            if (h.declined) {
                peer_declined_[peer] = h.declined;
                if (pg_.on() && pg_.outcome() == jspg::PENDING && h.declined == (uint16_t)(pg_.seq() + 1u)) { pg_.stop(); peer_off_ = true; reset_pair_teams(); }
            }
            return true;
        }
        pg_.link_alive(ms);
        if (d[0] == kTagPick) {
            jspk::Msg m;
            if (!jspk::decode(d + 1, len - 1, &m)) return true;
            if (m.player != peer) { spoofed_++; return true; }
            pick_.receive(m, ms);
            on_round_change();
            return true;
        }
        pg_.receive_bytes(d + 1, len - 1, ms);
        return true;
    }
    // Every pump tick: the timeouts, and the messages to send (send(bytes, n) to every other player, the tag byte included).
    template <class Send> void pump(uint64_t t, Send&& send)
    {
        if (!is_open()) return;
        uint8_t b[1 + (Postgame::kMaxMsg > jspk::kMsgLen ? Postgame::kMaxMsg : jspk::kMsgLen)];
        static_assert(kHelloLen <= Postgame::kMaxMsg, "the hello fits the send buffer");
        // The freeze owner while the menu is up (see 3 at the top): no flip for kFreezeMs since the later of the last one and the
        // match end. The prompt's own choice becomes Leave when none was made; the pick round sends nothing more; every hello says gone.
        if (!frozen_ && pg_.on() && alive_ms_ && t >= alive_ms_ + kFreezeMs) {
            frozen_ = true; froze_new_ = true; hello_dirty_ = true;
            if (pg_.outcome() == jspg::PENDING && pg_.mine() == jspg::NONE) pg_.pick(jspg::LEAVE, t);
            if (pick_on_) pick_.stop();
        }
        if (hello_dirty_ || t >= hello_next_) {   // the switch handshake
            Hello h; h.session = tag_; h.heard = hello_heard_; h.player = (uint8_t)me_; h.declined = declined_; h.gone = frozen_;
            b[0] = kTagPostgame; hello_encode(h, b + 1); send(b, 1 + kHelloLen); sent_++;
            hello_dirty_ = false; hello_next_ = t + (agreed() && !frozen_ ? kHelloSlowMs : kHelloMs);
        }
        pg_.tick(t);
        if (const size_t n = pg_.take(t, b + 1)) { b[0] = kTagPostgame; send(b, n + 1); sent_++; }
        if (pick_on_) {
            pick_.tick(t);
            on_round_change();
            jspk::Msg m;
            if (pick_.take(t, &m)) { b[0] = kTagPick; jspk::encode(m, b + 1); send(b, 1 + jspk::kMsgLen); sent_++; }
        }
    }
    // A match of this link ended normally (seq = its match number, the same on every PC): the prompt opens.
    void match_over(uint16_t seq, uint64_t now)
    {
        if (!is_open()) return;
        pick_.stop(); pick_on_ = false; acted_ = false; ready_said_ = false; rematch_ = false; round_pair_ = false; pg_left_ = false;
        committed_ = false; want_room_ = false; peer_off_ = false; peer_off_said_ = false; decline_why_ = 0;
        frozen_ = froze_new_ = froze_said_ = peer_gone_ = peer_gone_said_ = false; if (now > alive_ms_) alive_ms_ = now;
        pg_.start(seq, now, pcfg_);
    }
    // The match end as the game calls it: the prompt opens only when every PC agreed on the switch (see 1) and no other PC
    // declined this match already. Else this match is declined (said in the next hello, at once) and false is returned: no prompt, no hold,
    // the game goes on as with the switch off. decline_why(): 1 = no agreement, 2 = another PC declined this match first.
    bool match_end(uint16_t seq, uint64_t now)
    {
        if (!is_open()) return false;
        int why = agreed() ? 0 : 1;
        for (int i = 0; i < n_ && !why; i++) if (i != me_ && peer_declined_[i] == (uint16_t)(seq + 1u)) why = 2;
        match_over(seq, now);
        if (!why) return true;
        pg_.stop(); decline_why_ = why; declined_ = (uint16_t)(seq + 1u); hello_dirty_ = true;
        reset_pair_teams();   // no round for this match on any PC
        return false;
    }
    // This PC's match `seq` ended abnormally (a refused rollback restore, the NULL-call guard, a desync, a failure: not jkr::normal_end)
    // after it ran, so this PC opens no menu for it. Without a word the other PC, which ended that match normally, would sit in its prompt
    // until the idle timeout (180 s) and then give the room up. So the next hello (at once) declines the match: a prompt open elsewhere closes
    // (Act::PeerOff, no hold, the link stays), and a PC that ends it normally later declines too (match_end, why 2). The net code's match end
    // is to call it under the pump mutex.
    void decline(uint16_t seq)
    {
        if (!is_open()) return;
        declined_ = (uint16_t)(seq + 1u); hello_dirty_ = true;
        reset_pair_teams();
    }
    // Every other player's hello is held and says it heard this PC's.
    bool agreed() const
    {
        if (!is_open()) return false;
        for (int i = 0; i < n_; i++) if (i != me_ && (!(hello_heard_ & (1u << i)) || !(peer_heard_me_ & (1u << i)))) return false;
        return true;
    }
    int decline_why() const { return decline_why_; }
    uint64_t off_hellos() const { return off_hellos_; }
    // The freeze owner. game_alive: the game made a new flip (the pump thread polls the flip count; any thread under the caller's
    // lock). take_froze: the freeze was found since the last call (the pump thread logs it). frozen: it was found for this match.
    void game_alive(uint64_t now) { if (now > alive_ms_) alive_ms_ = now; }
    bool take_froze() { const bool f = froze_new_; froze_new_ = false; return f; }
    bool frozen() const { return frozen_; }
    // Main thread: the next step to act on (each one once).
    Act poll(uint64_t now)
    {
        if (peer_off_ && !peer_off_said_) { peer_off_said_ = true; return Act::PeerOff; }   // another PC declined this match
        if (frozen_ && !froze_said_) { froze_said_ = true; end_round(); return Act::Froze; }             // the freeze owner left for this PC
        if (peer_gone_ && !peer_gone_said_) {
            peer_gone_said_ = true;
            // The gone hello came with that player's Leave (a window closed, or a freeze with no choice made): the normal outcome below
            // says "Opponent left" (Act::LeaveClose); the link closes the same way
            const bool left = pg_.on() && !acted_ && pg_.outcome() == jspg::O_LEAVE && pg_.reason() == jspg::R_PEER_LEFT;
            if (!left) { end_round(); return Act::PeerFroze; }
        }
        if (!is_open() || !pg_.on()) return Act::None;
        const jspg::Outcome o = pg_.outcome();
        if (o == jspg::PENDING) return Act::None;
        if (!acted_) {
            acted_ = true;
            if (o == jspg::O_LEAVE) { pg_left_ = true; return pg_.reason() == jspg::R_SELF || pg_.reason() == jspg::R_IDLE ? Act::LeaveGiveUp : Act::LeaveClose; }
            rematch_ = o == jspg::O_REMATCH;
            round_pair_ = !rematch_ || pair_.n > 0;   // Fight again without an earlier pick: the native roster stands
            jspk::Pick prev = pair_.n ? pair_.pick[me_] : jspk::Pick();
            // Every round starts from the room's teams (Versus without room teams): an earlier round's explicit Versus /
            // Together never carries on, and a Fight again (prev locked at once) always plays the room's teams
            jspk::set_choice(prev, room_teams_ ? jspk::CHOICE_ROOM : jspk::CHOICE_VERSUS);
            pick_.start(tag_, pg_.seq(), me_, n_, prev, now, kcfg_);
            pick_on_ = true;
            if (rematch_) pick_.lock();
            return rematch_ ? Act::Rematch : Act::CharSelect;
        }
        if (pick_on_ && !ready_said_) {
            if (pick_.state() == jspk::READY) { ready_said_ = true; on_round_change(); return Act::Ready; }
            if (pick_.state() == jspk::LOST) { ready_said_ = true; return Act::Lost; }
        }
        return Act::None;
    }
    // The native re-arm of the next match waits: the choice is open, or the pick round has not finished.
    bool hold() const
    {
        if (!is_open() || !pg_.on() || pg_left_) return false;
        if (pg_.outcome() == jspg::PENDING || !acted_) return true;
        return pick_on_ && pick_.state() != jspk::READY && pick_.state() != jspk::LOST;
    }
    // The next fight runs (pump thread): the round stops (a READY round was committed when it became READY).
    void fight_running()
    {
        if (!pick_on_) { pg_.stop(); return; }
        on_round_change();
        pick_.stop(); pick_on_ = false; pg_.stop(); want_room_ = false;
    }

    // UI
    bool choose(jspg::Choice c, uint64_t now) { return is_open() && pg_.pick(c, now); }
    // This PC's window is closing. As the freeze owner does (pump(), 3 at the top): the prompt's own choice becomes Leave when none was made, the pick round sends nothing
    // more, and every hello says gone, so every other PC closes its round at once (Act::PeerFroze) instead of after silence_ms of nothing
    // ("left or the connection was lost"). The caller pumps at once under the same lock (the pump thread's tick is 100 ms, and the game thread
    // polls in between); the pump thread then keeps resending while the process lives (ps3_host_quit's grace). This PC's poll() is inert from
    // here on (acted_, pg_left_ and the said-flags set), so nothing on the game thread closes the link before those datagrams are out.
    // true = told (once; false before the prompt: a fight is the session's own disconnect).
    bool quitting(uint64_t now)
    {
        if (!is_open() || !pg_.on() || frozen_) return false;
        frozen_ = true; froze_said_ = true; peer_gone_said_ = true; hello_dirty_ = true;   // froze_said_: no Act::Froze for a process that is exiting
        if (pg_.outcome() == jspg::PENDING && pg_.mine() == jspg::NONE) pg_.pick(jspg::LEAVE, now);
        if (pick_on_) pick_.stop();
        acted_ = true; pg_left_ = true;   // no Act::LeaveGiveUp -> native_close on the game thread before the Leave is sent
        return true;
    }
    // The caller's team choice stands (jspk::set_choice: the room's teams by default, an explicit Versus / Together this round);
    // without room teams (JSP_PICK_ROOM_TEAMS=0) the room bit is always off.
    bool submit(jspk::Pick p, bool lock) { if (!room_teams_) p.room = false; if (!pick_on_ || !pick_.set_pick(p)) return false; return !lock || pick_.lock(); }
    // This PC reached its room page. The flag goes out only once this PC's round is READY (see the top: the host's start then proves that
    // every PC committed the same picks).
    void in_room(bool v) { want_room_ = v; on_round_change(); }
    bool picking() const { return pick_on_ && pick_.state() == jspk::PICKING; }
    bool rematch_round() const { return rematch_; }
    // The host may press "Go to battle": every pick agreed and every player in its room.
    bool start_ok() const { return pick_on_ && pick_.state() == jspk::READY && pick_.all_in_room(); }
    // The host's own Cross on the room page must not reach the game: a round runs and the start is not yet safe (the net code is to swallow it).
    bool block_start() const { return host() && pick_on_ && pick_.state() != jspk::LOST && !start_ok(); }
    const Postgame& postgame() const { return pg_; }
    const jspk::PickAgreement& round() const { return pick_; }
    bool pick_on() const { return pick_on_; }

    // What the builder applies now: the last committed pair (a round is committed when it becomes READY on this PC; a round of Fight again
    // without an earlier pick commits nothing). false: nothing (the native roster stands).
    bool pair(PairOut* out) const
    {
        if (!pair_.n) return false;
        *out = pair_;
        return true;
    }
    // The native room code's versus_apply (a later change) stays out: a pair was committed on this link, or this post-game's round will commit one (decided by the agreed outcome, the
    // same on every PC, not by when each PC locks). apply_pair sets the teams itself, whatever versus_apply did before.
    bool active() const { return pair_.n > 0 || (pick_on_ && round_pair_); }
    uint64_t spoofed() const { return spoofed_; }
    uint64_t routed() const { return routed_; }
    uint64_t sent() const { return sent_; }

private:
    PairOut round_out() const
    {
        PairOut p; p.n = n_; p.self_slot = slots_[me_];
        for (int i = 0; i < n_; i++) { p.slot[i] = slots_[i]; p.pick[i] = pick_.pick_of(i); }
        return p;
    }
    // A match that ends without a round on every PC (this PC or another declined it: an abnormal end, a
    // missing switch) keeps the committed pair for the next fight's builder, but its team choice goes back to the room default (the room's
    // teams, Versus without them), so an earlier round's explicit Together / Versus never carries past its own fight ("team choice per round").
    // Every PC does this for the same match (decline, match_end's decline, the PeerOff of an open prompt), so every builder applies the same pair.
    void reset_pair_teams()
    {
        for (int i = 0; i < pair_.n; i++) jspk::set_choice(pair_.pick[i], room_teams_ ? jspk::CHOICE_ROOM : jspk::CHOICE_VERSUS);
    }
    // The menu of this match is over for this PC without an agreed outcome (a freeze here or there): no hold, no round, no messages.
    void end_round() { acted_ = true; pg_left_ = true; pick_.stop(); pick_on_ = false; pg_.stop(); want_room_ = false; }
    // READY: the round is committed (once); then this PC's "in the room" flag may go out.
    void on_round_change()
    {
        if (!pick_on_ || pick_.state() != jspk::READY) return;
        if (round_pair_ && !committed_) { pair_ = round_out(); committed_ = true; }
        if (want_room_ && !pick_.in_room_of(me_)) pick_.set_in_room(true);
    }

    uint32_t tag_ = 0;
    int me_ = 0, n_ = 0;
    uint8_t slots_[jspk::kMaxPlayers] = {};
    jspg::Config pcfg_;
    jspk::Config kcfg_;
    Postgame pg_;
    jspk::PickAgreement pick_;
    bool room_teams_ = true;
    bool pick_on_ = false, acted_ = false, ready_said_ = false, rematch_ = false, round_pair_ = false, pg_left_ = false, committed_ = false, want_room_ = false;
    PairOut pair_;
    uint64_t routed_ = 0, sent_ = 0, spoofed_ = 0;
    // the switch handshake (1)
    uint8_t hello_heard_ = 0, peer_heard_me_ = 0;
    uint16_t declined_ = 0, peer_declined_[jspk::kMaxPlayers] = {};
    uint64_t hello_next_ = 0, off_hellos_ = 0;
    bool hello_dirty_ = true, peer_off_ = false, peer_off_said_ = false;
    int decline_why_ = 0;
    // the freeze owner (3)
    uint64_t alive_ms_ = 0;
    bool frozen_ = false, froze_new_ = false, froze_said_ = false, peer_gone_ = false, peer_gone_said_ = false;
};

// ---- 4. the roster write of an agreed pair on a room image ----
enum class MemberMap : uint8_t { Slot = 0, Order = 1, None = 2 };
inline const char* member_map_text(MemberMap m) { return m == MemberMap::Slot ? "by battle slot" : m == MemberMap::Order ? "by record order (fallback, U5)" : "none"; }
// hp[i] = player i's member id and pick. Slot: the record at its battle slot is a human with a member id. Order (fallback): the n human records in
// record order go to the players in battle-slot order. None: not n human records.
inline MemberMap members_of(const uint8_t* img, const PairOut& p, jspk::HumanPick* hp)
{
    auto rec = [img](int r) { return img + jspk::kOffRecords + jspk::kRecSize * (uint32_t)r; };
    bool ok = true;
    for (int i = 0; i < p.n; i++) {
        const uint8_t* r = rec(p.slot[i] & 3);
        hp[i].pick = p.pick[i]; hp[i].member = r[jspk::kRecCom] ? 0 : jspk::be16(r + jspk::kRecMember);
        if (!hp[i].member) ok = false;
    }
    if (ok) return MemberMap::Slot;
    int hum[4], nh = 0;
    for (int r = 0; r < 4; r++) if (!rec(r)[jspk::kRecCom] && jspk::be16(rec(r) + jspk::kRecMember)) hum[nh++] = r;
    if (nh != p.n) return MemberMap::None;
    int order[4] = { 0, 1, 2, 3 };
    for (int i = 1; i < p.n; i++) for (int j = i; j > 0 && p.slot[order[j]] < p.slot[order[j - 1]]; j--) { const int t = order[j]; order[j] = order[j - 1]; order[j - 1] = t; }
    for (int k = 0; k < p.n; k++) hp[order[k]].member = jspk::be16(rec(hum[k]) + jspk::kRecMember);
    return MemberMap::Order;
}
// The roster write on a whole room image (the builder hook's copy of R). self = this PC's member id gets its own pick block (R+0x08 / +0x0C).
inline jspk::Result apply_pair(uint8_t img[jspk::kRoomSize], const PairOut& p, jspk::ApplyInfo* info = nullptr, MemberMap* how = nullptr)
{
    jspk::HumanPick hp[jspk::kMaxPlayers];
    const MemberMap m = members_of(img, p, hp);
    if (how) *how = m;
    if (m == MemberMap::None) return jspk::Result::HumansMismatch;
    // ROOM (the default): the room's own record teams (see the top). VERSUS / TOGETHER: the teams only from the member ids, the record
    // order and the mode: the record team bytes as "unset" (see the top); the slot team bytes keep whether they are set (0/1) or not (2),
    // which versus_apply never changes
    const jspk::TeamMode mode = p.mode();
    jspk::Roster in = jspk::roster_read(img), out;
    if (mode != jspk::ROOM) for (int r = 0; r < 4; r++) in.rec[r].set_team(2);
    const jspk::Result res = jspk::roster_apply(in, hp, p.n, mode, &out, info);
    if (res == jspk::Result::Ok) jspk::roster_write(out, img);   // the own pick block R+0x08 / +0x0C stays as it is (it differs between PCs)
    return res;
}


}  // namespace jspf
