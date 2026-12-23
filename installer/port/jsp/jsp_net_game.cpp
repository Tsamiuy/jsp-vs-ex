// jsp_net_game.cpp -- ENHANCEMENT (EXPERIMENTAL rollback netcode): the game-side glue of the rollback session. OPT-IN: JSP_ROLLBACK=1; with the switch unset
// nothing is installed and nothing changes (the hooks below are never registered). Built with the vendored GekkoNet (gekkonet/, JSP_ROLLBACK_BUILD); without
// JSP_ROLLBACK_BUILD this file is an inert stub. What has run and the known limits: docs/ROLLBACK.md.
// Game-specific; the game-independent logic is in jsp_net_glue.h, jsp_net_session.h, jsp_net_m2_link.h and the settings handshake's jsp_session_*.h.
//
// Switches (JSP_ROLLBACK=1 sets sensible defaults for the snapshot ring, the fight hash and the canonical pad hook before main(); the player never sets those):
//   JSP_ROLLBACK=1            opt-in (any non-zero value: not empty, first character not '0')
//   JSP_ROLLBACK_LISTEN=PORT  host: bind this UDP port and wait for one client (direct-IP host). The in-game Online page (Port Settings - Online: Netcode = Rollback, Role,
//   JSP_ROLLBACK_JOIN=IP:PORT client: join that host (direct-IP join).      Port / Host address, jsp_net_online.h) writes these keys to play_settings.txt; the launcher turns them into
//                             environment variables at the next start (a variable set by hand does the same; the file line wins over an inherited variable, as for every key).
//                             Rollback and the game's own online (PS3_NET_ONLINE) both on: refused before main(), neither runs (docs/ROLLBACK.md).
//   JSP_ROLLBACK_BENCH=N      ENHANCEMENT (test tooling): instead of LISTEN / JOIN, a local stress session rolls the fight back N (1..8) ticks every tick and logs the cost
//                             ([bench] lines, start_bench / bench_iteration); JSP_ROLLBACK_RECORD=1 saves each match's replay (save_replay). docs/ROLLBACK.md
//   JSP_ROLLBACK_BADGE=1      ENHANCEMENT (display, opt-in): the status badge "Rollback | path | delay Nf | last Mf" in the top-left corner while the session
//                             runs, and a "[net] status:" line every 30 s and at the end (jsp_net_badge.h; docs/ROLLBACK.md)
//   JSP_ROLLBACK_ALLOW_DEBUG=1  test tooling only (WORKAROUND to replace): the handshake's debug-switch refusal is off (the two-instance test runs the auto-pilot route; both peers need the same fight
//                             seed until the host's plan seed is applied to the game, see the doc). It also lets the test switches apply (jsp_net_debug_gate.h: JSP_NET_LINK,
//                             JSP_AUDIO_TICKLOCK, JSP_NET_CRI_LOCK, JSP_NET_GUEST_CLOCK, JSP_NET_THREAD_REGS, JSP_ROLLBACK_LIMITED_SAVING, JSP_ROLLBACK_START); without it they are ignored
// Flow: settings handshake on a pump thread (starts at once; survives scene loads) -> Started -> at the first fight tick the session starts: GekkoNet session,
// stepper (frame base = that tick), snapshot ring as save/load (jsp_snapshot_ext_*), canonical pad table, handover() of the handshake on both sides.
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#ifndef JSP_ROLLBACK_BUILD
extern "C" void jsp_net_game_install(void) {}
extern "C" void jsp_net_quitting(void) {}
extern "C" void jsp_net_env_part(int) {}
extern "C" int jsp_net_notice(char*, int, char*, int) { return 0; }
extern "C" unsigned jsp_net_notice_gen(void) { return 0; }
#else

#include <atomic>
#include <memory>
#include <mutex>
#include <random>
#include <array>
#include <cmath>
#include <string>
#include <vector>
#include <utility>
#include <windows.h>

#include "ps3emu/ps3types.h"
#include "ppu_recomp.h"
#include "jsp_region.h"
#include "jsp_hook_chain.h"
#include "jsp_overlay_api.h"
#include "jsp_net_session.h"
#include "jsp_net_online.h"
#include "jsp_net_badge.h"
#include "jsp_net_delay_rule.h"   // ENHANCEMENT (adaptive input delay, rule 2): the decision, shared with the host simulator
#include "jsp_net_ko_rule.h"      // FIX (review of PR 248): the KO / time-up end rules and the live confirmation watermark, shared with net_session_test
#include "jsp_net_repsn_client.h"
#include "jsp_net_glue.h"
#include "jsp_net_team_rule.h"    // FIX (review of PR 248): rollback matches are 2 vs 2 only (3 vs 3 refused at the start)
#include "jsp_net_debug_gate.h"   // FIX (review of PR 248): the test switches apply only with JSP_ROLLBACK_ALLOW_DEBUG=1
#include "jsp_stall_rule.h"       // jsr::stall_cancel_due: the stall's handshake Cancel from the pump thread
extern uint8_t* vm_base;   // the guest address space (DIAGNOSTIC page_dump)
// The per-tick log lines ([net] commit / rollback to tick) cost an unbuffered write each in the hot path: off unless JSP_NET_TICK_LOG=1 (the two-copy test
// compares them, build/bench/iterate.py turns it on). JSP_NET_CLOCK_DIAG=1: count which threads read the guest clock (printed at the end of a match).
static bool tick_log() { static const bool v = [] { const char* e = std::getenv("JSP_NET_TICK_LOG"); return e && e[0] == '1'; }(); return v; }
static bool clock_diag() { static const bool v = [] { const char* e = std::getenv("JSP_NET_CLOCK_DIAG"); return e && e[0] == '1'; }(); return v; }   // ENHANCEMENT (testers): the match report file
#include "jsp_net_m2_link.h"
#include "jsp_session_handshake.h"
#include "jsp_session_reader.h"
#include "jsp_session_manifest.h"
#include "jsp_snapshot_sync.h"
#include "jsp_mods_glue.h"   // rollback_gate, kModsNotAsListed (ENHANCEMENT, mods)
#include "jsp_thread_bit.h"   // jtb::thread_bit: guest thread id 1..64 -> mask bit t - 1 (helper-thread register save / restore)
#include "jsp_thread_hold.h"  // jth::Hold: suspend the helper threads around the register save / write-back (FIX, the CRI threads)
#include "jsp_rb_guard.h"     // NULL-call loop count, desync-first order, register write-back skips, the loader boundary wait rules (pure, host-tested)
#include "jsp_fs_idle.h"      // FIX: the sound barrier's exact idle test, its causes and the middle-wait switch (pure, host-tested)

extern "C" {
void jsp_sound_preload_install(void);        // jsp_sound_preload.cpp (FIX, sound-barrier hitches): the sound archive held in RAM (JSP_SOUND_PRELOAD_MB)
void jsp_sound_preload_fight_start(void);    // jsp_sound_preload.cpp: each session start, how much is still in RAM; the rest read again
int jsp_online_repsn_identity(char* server, int sn, char* name, int nn, char* comm, int cn, int* report_rtt);   // jsp_online.cpp: repsn.ini even with enabled=0
int jsp_online_source(void);   // jsp_online.cpp: where the game's own online came from (jpno::OnlineSource)
extern int (*jsp_session_text_hook)(const char* key, char* out, int n);   // jsp_settings.cpp
int jsp_setting_get(const char* key, char* out, int n);
void jsp_setting_changed(void);   // jsp_settings.cpp: bumps jsp_setting_gen so the cached readers re-read
uint64_t jsp_snapshot_ext_pool_evicted(void);
void jsp_snapshot_ext_set_budget_ms(unsigned ms);   // the commit gate's wall-time budget
void jsp_snapshot_ext_budget_reset(void);           // after every session update: one budget from the last update across all gates
void jsp_snapshot_ext_set_idle_hook(void (*fn)());
void jsp_snapshot_ext_set_stop_hook(int (*fn)());   // the gate gives up at once while this returns nonzero (a guest NULL-call loop)
void jsp_snapshot_ext_guard_summary(void);
void jsp_snapshot_ext_session_end(void);           // FIX (same-link rematch): the next session starts with a full baseline at its tick 1
int jsp_snapshot_ext_rsx_write_hazard(void);      // write guard: the previous capture had RSX commands pending and an RSX-side write into saved memory landed after it
int rsx_d3d12_pipe_effective_state(void);
void jsp_stepper_abort(void);
struct JspTickState { uint32_t done; uint32_t anc_done; uint8_t anc_set, anc_skip; };
void jsp_fight_hash_get_state(JspTickState* s);
void jsp_stepper_net_enable(void* table);
void jsp_stepper_net_disable(void);
int jsp_stepper_local_pad(int port, uint8_t canon[8]);
void jsp_stepper_replay(int on, uint32_t done);
int jsp_snapshot_ext_active(void);
int jsp_snapshot_ext_commit(uint32_t k, ppu_context* c, uint32_t* hash);
uint32_t jsp_snapshot_ext_hash(uint32_t k);
int jsp_snapshot_ext_rollback(uint32_t k, uint32_t to, ppu_context* c);
void ppu_register_function(uint64_t addr, void (*fn)(ppu_context*));
void jsp_fight_hash_reset_fight(void);   // jsp_fight_hash.cpp (ENHANCEMENT, online rematch): forget the fight that ended, the next one anchors again
int jsp_fight_end_state(void);           // jsp_fight_hash.cpp (ENHANCEMENT, time-up): -1 unknown, 0 running, 1 red, 2 blue, 3 time up (winner not written yet)
int jsp_fight_ko_winner(void);           // jsp_fight_hash.cpp (ENHANCEMENT, online match end): -1 unknown, 0 nobody yet, 1 red won, 2 blue won (guest words: rolled back)
extern volatile int g_ko_track;          // jsp_game.cpp: 1 = find the KO counters even with the default KO count (a rollback match)
}

namespace {

// The optional 60 Hz render gate exists only in development builds (JSP_SESSION_RENDER60_PROBE, see jsp_session_startup.cpp); this build has none, so its mode is off.
#if defined(JSP_SESSION_RENDER60_PROBE) && JSP_SESSION_RENDER60_PROBE == 1
extern "C" int jsp_render60_mode(void);
int render60_mode() { return jsp_render60_mode(); }
#else
int render60_mode() { return 0; }
#endif

using namespace jspnet;
using jpsm::TickMode;
constexpr uint32_t kMaxPrediction = 8, kRingDepth = 12;   // ring depth must exceed the prediction window (NetSession::start refuses otherwise)

bool env_on(const char* n) { const char* e = std::getenv(n); return e && *e && e[0] != '0'; }
// FIX (review of PR 248): a test switch of the rollback layer (jpdg::kGated, jsp_net_debug_gate.h) through the gate: its value with JSP_ROLLBACK_ALLOW_DEBUG=1,
// else nothing (the built-in default) and one log line that it was ignored. Every read of a gated key in this file goes through here (net_debug_gate_test.sh).
const char* gated_get(const char* key, char* b, int n)
{
    if (!jsp_setting_get(key, b, n)) b[0] = 0;
    bool ignored = false;
    const char* v = jpdg::honoured(key, b, env_on(jpdg::kAllowKey), &ignored);
    if (ignored) std::fprintf(stderr, "[net] %s=%s ignored: a rollback test switch, honoured only with %s=1 (set on one PC alone it would desync the match)\n", key, b, jpdg::kAllowKey);
    return v;
}
std::vector<std::string> g_own_env;   // names this module set itself: they must not count as debug switches

// ENHANCEMENT (in-game netcode option): ONE place decides the rollback start, before main(), once the online files have been applied (jsp_online.cpp's boot sets PS3_NET_ONLINE).
// The two static constructors (this file's EnvInit and jsp_online_boot, which calls jsp_net_env_part) run in an unspecified order, so each reports in and the last one
// decides (jpno::Rendezvous). The decision (jpno::resolve_env, host-tested) sets the defaults of the snapshot ring, the per-tick fight hash and the turbo stepper
// (what JSP_ROLLBACK=1 always set before) ONLY when it is a valid start; a refused one (the game's own online also on, or not exactly one valid role key) sets none,
// clears JSP_ROLLBACK (sets it to 0) and sets JSP_NET_REFUSED=1; for the pair it also removes PS3_NET_ONLINE so neither runs. Why removing that one variable is enough (toolkit
// libs/network, runtime/ppu/ppu_sysprx.cpp): the game's own online needs PS3_NET_ONLINE in every gate (np_psnr_enabled = PS3_NET_ONLINE and PSNR_SERVER, netctl_online, the host
// socket registration), so PSNR_SERVER and the other keys jsp_online.cpp sets stay inert without it. ASSUMPTION: the runtime reads it lazily (after main()) and nothing in the jsp
// exe sets it later (np_psnr_setup only sets it from a --psnr argument, which the runtime's own boot_main handles, not this exe).
// Remaining: jsp_thread_registry.cpp's TLS callback reads JSP_ROLLBACK at process attach, before any decision, and enables the thread registry (bookkeeping only).
jpno::Rendezvous g_rv;                // constant-initialized (no constructor): safe to use from another translation unit's static constructor
// ENHANCEMENT (display only, default on): why rollback did not start, for the on-screen notice (jsp_net_notice below; jsp_port_menu.cpp draws it on the main menu's top list).
// Plain atomics (constant-initialized): decide_env may run from another translation unit's static constructor, before this file's dynamic initializers.
std::atomic<int> g_refusal{0}, g_refusal_src{0};
void note_off(jpno::Refusal r) { g_refusal_src.store(jsp_online_source()); g_refusal.store(static_cast<int>(r)); }
// ENHANCEMENT (display only, default on): the re-psn rendezvous on the same notice (waiting for the other player, refreshed every 10 s; why the two games
// did not meet). Written by the pump thread (RePsnRendezvous::on_progress, the failure), read by jsp_net_notice; the generation tells the menu to re-read it.
RendezvousNotice g_rdv;
void decide_env()
{
    // US only for now (jsp_region.h): the session's frame hooks, the fight tick hash and the snapshot ranges sit at US 1.00 addresses. An EU
    // build refuses a rollback start here, before anything reads the other switches, with the same two variables resolve_env sets on a refusal
    // (JSP_ROLLBACK=0, JSP_NET_REFUSED=1) and nothing else. Unlike resolve_env's both-methods refusal it does NOT remove PS3_NET_ONLINE: on EU
    // rollback never runs, so the game's own online has nothing to clash with and stays as the player set it. It does not call note_off either:
    // the on-screen notice is drawn by the Port Settings module, which is off on EU, so the reason is in the log only (the [net] REFUSED line).
    // A US build never takes this branch: its decision is unchanged.
    if (!jsp_game_is_us() && jpno::flag_on(std::getenv(jpno::kKeyOn))) {
        _putenv_s(jpno::kKeyOn, "0");
        _putenv_s(jpno::kKeyRefused, "1");
        std::fprintf(stderr, "[net] env decision: REFUSED\n[net] REFUSED: rollback netcode is " JSP_NOT_THIS_DISC "\n");
        return;
    }
    std::string why; jpno::Refusal code = jpno::Refusal::None;
    const jpno::Boot r = jpno::resolve_env([](const char* k) { return std::getenv(k); },
                                           [](const char* k, const char* v) { _putenv_s(k, v ? v : ""); },   // "" removes the variable on Windows
                                           &g_own_env, &why, &code);
    if (r == jpno::Boot::Refused) note_off(code);
    std::fprintf(stderr, "[net] env decision: %s (static constructors arrived: %s first, %s last)\n",
                 r == jpno::Boot::Go ? "rollback start" : r == jpno::Boot::Refused ? "REFUSED" : "rollback not requested",
                 g_rv.order[0] == 1 ? "EnvInit" : "online boot", g_rv.order[1] == 1 ? "EnvInit" : "online boot");
    if (r == jpno::Boot::Refused) std::fprintf(stderr, "[net] REFUSED: %s\n", why.c_str());
}
struct EnvInit { EnvInit() { g_rv.arrive(1, decide_env); } } g_env_init;

// ---- the temporary session layer: what jsp_setting_get answers while a session is installed -----------------------------------------------------------------
std::mutex g_pub_mu;
bool g_pub_active = false;
jpsm::Values g_pub_values;

bool canon_to_text(jpsm::Id id, uint32_t v, char* out, int n)
{
    jpss::Key k;
    if (jpsm::shares_jpss(id, &k)) {
        const auto& r = jpss::kRules[static_cast<size_t>(k)];
        if (v >= r.count) return false;
        std::snprintf(out, (size_t)n, "%s", r.values[v]);
        return true;
    }
    std::snprintf(out, (size_t)n, "%u", v);
    return true;
}
bool text_to_canon(jpsm::Id id, const char* t, uint32_t* out)
{
    jpss::Key k;
    if (jpsm::shares_jpss(id, &k)) {
        const auto& r = jpss::kRules[static_cast<size_t>(k)];
        for (uint8_t i = 0; i < r.count; ++i) if (!std::strcmp(t, r.values[i])) { *out = i; return true; }
        return false;
    }
    char* e = nullptr; const unsigned long v = std::strtoul(t, &e, 10);
    if (e == t || *e) return false;
    *out = (uint32_t)v;
    return true;
}
// Called with the settings mutex held (jsp_settings.cpp): takes only g_pub_mu, never calls back into jsp_setting_*.
int session_text(const char* key, char* out, int n)
{
    jpsm::Id id;
    if (!key || !jpsm::find_id(key, &id) || jpsm::rule(id).boundary == jpsm::Boundary::Startup) return 0;
    std::lock_guard<std::mutex> lk(g_pub_mu);
    if (!g_pub_active) return 0;
    return canon_to_text(id, g_pub_values.v[static_cast<size_t>(id)], out, n) ? 1 : 0;
}

// ---- settings-handshake Reader against the real settings path --------------------------------------------------------------------------------------------------------------
class GameReader : public jpsm::Reader {
public:
    bool startup_value(jpsm::Id id, uint32_t* out) override
    {
        jpss::Key k;
        if (jpsm::shares_jpss(id, &k)) {   // Pipe / Render60: only the actual initialized reader counts, never configuration
            const jpss::ReaderStartup rs = jpss::reader_startup();
            if (!rs.available) return false;
            *out = rs.applied.choices[static_cast<size_t>(k)];
            return true;
        }
        return from_environment(id, out);   // KO target, training cheats, unlock: read once at registration from the environment, so that is their startup value
    }
    bool read_back(jpsm::Id id, uint32_t* out) override
    {
        if (jpsm::rule(id).boundary == jpsm::Boundary::Startup) return startup_value(id, out);
        return from_environment(id, out);   // jsp_setting_get: the session layer (hook) first, else the live value, else the environment
    }
    void applied(const jpsm::Values& v) override { { std::lock_guard<std::mutex> lk(g_pub_mu); g_pub_values = v; g_pub_active = true; } jsp_setting_changed(); }
    // Called only when the layer is removed (the session really ended: end_with calls end_match / match_ended; a mid-match Cancel ends the match, see boundary()).
    void restored() override { { std::lock_guard<std::mutex> lk(g_pub_mu); g_pub_active = false; } jsp_setting_changed(); }
    const char* debug_switch() override
    {
        // WORKAROUND to replace (test tooling only): the two-instance test runs the auto-pilot route and a fixed fight seed, all debug switches by the handshake's list.
        if (env_on("JSP_ROLLBACK_ALLOW_DEBUG")) return nullptr;
        for (const jpsm::DebugSwitch& d : jpsm::kDebugSwitches) {
            bool own = false;
            for (const std::string& s : g_own_env) if (s == d.name) own = true;
            if (own) continue;
            if (jpsm::trigger_hit(d.trigger, std::getenv(d.name), d.arg)) return d.name;
        }
        return nullptr;
    }
private:
    static bool from_environment(jpsm::Id id, uint32_t* out)
    {
        char b[64];
        if (!jsp_setting_get(jpsm::rule(id).name, b, sizeof b) || !b[0]) { *out = jpsm::rule(id).def; return true; }
        return text_to_canon(id, b, out);
    }
};

// ---- state ------------------------------------------------------------------------------------------------------------------------------------------------
enum class Phase { Off, Handshake, Armed, Running, Ended };
struct State {
    bool host = false;
    bool fight_seen = false; uint32_t hud_mark = 0, hud_tick = 0;   // FIX (loading): the fight HUD was drawn since the session started (neutral pad and loading barrier before it)
    uint16_t listen_port = 0; Endpoint join{};
    UdpMux mux; std::unique_ptr<MessageHub> hub; std::unique_ptr<IRendezvous> rz;
    std::unique_ptr<PsnrClientTransport> rp; RePsnRendezvous* rrz = nullptr;   // ENHANCEMENT (rollback over re-psn): the client transport and the rendezvous over it (rz owns the rendezvous)
    std::string path_line; uint64_t path_until = 0;   // the "direct" / "relay" line shown for the first seconds of the match
    std::unique_ptr<M2LinkT<jpsm::Transport>> link; M2Pump pump;
    GameReader reader; jpsm::EffectiveValues ev{&reader}; jpsm::Caps caps;
    std::unique_ptr<jpsm::Host> mh; std::unique_ptr<jpsm::Client> mc;
    SessionPlan plan; bool plan_ready = false, proposed = false; uint32_t propose_tries = 0;
    std::mutex txt_mu; std::string fail_text;          // fail_text / m2_text: written by the pump thread or main, under txt_mu
    std::atomic<Phase> phase{Phase::Off};
    std::atomic<bool> m2_started{false}, m2_ended{false}, evidence_ready{false};
    std::string m2_text, m2_display; uint32_t base = 0;   // m2_display: what the message line shows instead of m2_text ("" with m2_quiet: the menu notice carries it)
    bool m2_quiet = false;
    NetSession sess; jsx::Stepper stepper; std::unique_ptr<Glue> glue;
    ppu_context* ctx = nullptr; uint32_t done_now = 0;
    uint64_t cancel_since = 0;
    bool skip_sim = false, skip_pad = false, was_replaying = false;
    uint64_t last_run_ms = 0, started_ms = 0, settings_shown_ms = 0;
    std::string shown;
    // ENHANCEMENT (status badge, JSP_ROLLBACK_BADGE=1): main-thread only (boundary, the glue's rollback, end_with). path_word is set once the plan exists.
    bool badge_on = false; std::string badge_shown; jpnb::Values bv; jpnb::Every badge_every, status_every;
    std::atomic<int> path_kind{0};   // 0 unknown, 1 direct, 2 relay: written by the pump thread when the rendezvous ends, read by the main thread
    bool record = false;             // ENHANCEMENT (replays, JSP_ROLLBACK_RECORD=1): save the match's recording when it ends (save_replay)
    // ENHANCEMENT (rollback bench, JSP_ROLLBACK_BENCH=N): the fight runs through a local stress session that rolls back N ticks on every tick (no peer, no socket).
    // What it measures, per 10 s window: live ticks per second (30 = the rollback load fits), the wall time of a main-loop iteration that ran a live tick, a re-run tick or
    // no tick, and the snapshot save / restore calls. Main thread only.
    int bench = 0;
    // ENHANCEMENT (replay-driven bench, JSP_ROLLBACK_INPUTS=<inputs csv, see load_feed>; gated, jsp_net_debug_gate.h): player 1's input of every session update comes from a recorded fight instead of the
    // pad, one row per update in order (then a centred, connected pad), so a bench run replays a real human fight with no one at the pad and two runs are comparable.
    std::vector<std::array<uint8_t, 8>> feed; size_t feed_i = 0; bool feed_end_said = false;
    struct Acc { double sum = 0, max = 0; uint64_t n = 0; void add(double v) { sum += v; n++; if (v > max) max = v; } double avg() const { return n ? sum / (double)n : 0; } };
    // ph[k][i]: phase i (1 F.vt[8], 2 F.vt[0xC], 3 pad_update, 4 the scene update) of iterations of kind k (0 live, 1 re-run)
    struct Bench { Acc live, rerun, idle, save, restore; Acc ph[2][5]; uint64_t desyncs = 0; int first_desync = -1; uint64_t win_ms = 0; int64_t last_qpc = 0; int last_kind = -1; } bs, bs_total;
    // ENHANCEMENT (per-match state): state that used to be function statics (boundary's HUD-draw watch before the start; reset by reset_match), and the pump
    // thread's per-connection timers and last logged handshake state (pump_tick; reset by conn_close, with the pump thread stopped).
    uint32_t hud_seen = 0; bool hud_seen_set = false;
    uint64_t ev_first = 0, ev_next = 0, wait_next = 0; int hs_last = -2;
    // ENHANCEMENT (online match end): the KO winner of the first CONFIRMED tick that has one (GameGlue commit / hash_only, main thread): 1 red, 2 blue. boundary
    // ends the match on it. ended_ms: when end_with ran; the session object lingers until kLingerMs after it (boundary), then NetSession::stop().
    int match_winner = 0; uint64_t ended_ms = 0;
    // FIX (a stalled match must end on both PCs with its reason): the handshake Cancel for a frame clock stall went to the peer (pump_tick or the boundary, whichever
    // first); cleared by start_session (jsr::stall_cancel_due)
    std::atomic<bool> stall_told{false};
} g;
// FIX (a missed KO): the KO / time-up winner of EVERY saved tick (commit and hash_only, predicted or not), keyed by tick; a re-save after a
// rollback overwrites its entry and a rollback drops the entries after its target. The boundary ends the match on the earliest recorded winner whose tick is
// confirmed (ko_scan). Before, only saves of ticks that were already final were read, so a tick saved while predicted (its prediction right, never saved
// again) hid the KO on one PC: that PC stalled into "Opponent disconnected" while the other ended normally. Main thread; cleared by reset_match.
// FIX (review of PR 248: a predicted result must not survive a disconnect): the rules are in jsp_net_ko_rule.h (host-tested by net_session_test --ko-from);
// g_ko_live is the live confirmation watermark, read at every boundary whose events showed no disconnect (boundary, before ko_scan).
jkr::Ring g_ko;
jkr::Watermark g_ko_live;
void ko_clear() { g_ko.clear(); g_ko_live.reset(); }
// ENHANCEMENT (session linger): an ended match keeps its GekkoNet session this long (its keepalive thread still answers), so the other PC can confirm the last ticks
// (a natural match end has no abort, see end_match_over) before it is destroyed; stopped earlier by a new session or conn_close.
constexpr uint64_t kLingerMs = 2000;

// ENHANCEMENT (rollback bench): milliseconds from QueryPerformanceCounter (timers only, never simulation).
double qpc_ms(int64_t from, int64_t to) { static LARGE_INTEGER f{}; if (!f.QuadPart) QueryPerformanceFrequency(&f); return (double)(to - from) * 1000.0 / (double)f.QuadPart; }
int64_t qpc_now() { LARGE_INTEGER t; QueryPerformanceCounter(&t); return t.QuadPart; }
void bench_line(const char* what, const State::Bench& b, double secs)
{
    std::fprintf(stderr, "[bench] %s depth=%d secs=%.1f live_ticks=%llu (%.1f/s) rerun_ticks=%llu | iter ms live avg %.2f max %.2f, rerun avg %.2f max %.2f, idle avg %.2f max %.2f"
                 " | save avg %.2f max %.2f (%llu), restore avg %.2f max %.2f (%llu) | desyncs %llu first %d\n",
                 what, g.bench, secs, (unsigned long long)b.live.n, secs > 0 ? (double)b.live.n / secs : 0.0, (unsigned long long)b.rerun.n, b.live.avg(), b.live.max,
                 b.rerun.avg(), b.rerun.max, b.idle.avg(), b.idle.max, b.save.avg(), b.save.max, (unsigned long long)b.save.n, b.restore.avg(), b.restore.max,
                 (unsigned long long)b.restore.n, (unsigned long long)b.desyncs, b.first_desync);
}
void bench_merge(State::Acc& to, const State::Acc& a) { to.sum += a.sum; to.n += a.n; if (a.max > to.max) to.max = a.max; }
// A phase hook's time, filed by what this iteration runs (bench_iteration sets last_kind at the boundary before the phases run).
void bench_phase(int i, double ms) { if (g.bs.last_kind == 1 || g.bs.last_kind == 2) g.bs.ph[g.bs.last_kind - 1][i].add(ms); }
void bench_phase_line(const State::Bench& b)
{
    const State::Acc (&p)[2][5] = b.ph;
    std::fprintf(stderr, "[bench] phases ms (avg/max): live P1 %.2f/%.2f P2 %.2f/%.2f pad %.2f/%.2f scene %.2f/%.2f | rerun P1 %.2f/%.2f P2 %.2f/%.2f pad %.2f/%.2f scene %.2f/%.2f\n",
                 p[0][1].avg(), p[0][1].max, p[0][2].avg(), p[0][2].max, p[0][3].avg(), p[0][3].max, p[0][4].avg(), p[0][4].max,
                 p[1][1].avg(), p[1][1].max, p[1][2].avg(), p[1][2].max, p[1][3].avg(), p[1][3].max, p[1][4].avg(), p[1][4].max);
}

uint32_t build_id()
{
    const char* e = std::getenv("JSP_NET_BUILD");   // test override
    if (e && *e) return (uint32_t)std::strtoul(e, nullptr, 0);
#ifdef JSP_NET_BUILD_ID
    return (uint32_t)JSP_NET_BUILD_ID;              // from the release content (jsp_build_id.cmake): every PC that builds the same release agrees
#else
    uint32_t h = 2166136261u;                       // built outside the project's CMake (syntax checks): FNV-1a of the compile date and time
    for (const char* p = __DATE__ " " __TIME__; *p; ++p) { h ^= (uint8_t)*p; h *= 16777619u; }
    return h;
#endif
}

// ENHANCEMENT (status badge in fights, an optional UI module; the core keeps a no-op when it is absent): the round trip under the fight timer (bottom right)
// belongs to a UI module (feat_fight_status_badge.cpp, may be absent: it is not in this build). Declared weak and null-checked: without the module the calls
// are skipped and nothing is drawn. The core still owns the one overlay layer: the tick tells the module whether a non-bench session runs
// and hands it the session's round trip as a function (called only when the module's refresh is due, at most twice a second, as before: stats() takes the
// session lock); 1 back = draw the layer again. redraw() asks whether it has anything to draw and lets it draw between begin and end. Main thread only.
extern "C" __attribute__((weak)) int jsp_fight_status_update(float (*ping_ms)(void), int running, uint64_t now_ms);
extern "C" __attribute__((weak)) int jsp_fight_status_visible(void);
extern "C" __attribute__((weak)) void jsp_fight_status_draw(void);
float session_ping_ms() { return g.sess.stats().ping_ms; }   // GekkoNet's averaged round trip (< 0: not known yet)
bool fight_status_visible() { return jsp_fight_status_visible && jsp_fight_status_draw && jsp_fight_status_visible(); }

// The glue's overlay layer holds the message line (bottom left), when on the status badge (top left) and the UI module's status badge in fights (under the fight
// timer, bottom right); a change of any redraws all.
// The layer is shared: the Training readout (jsp_game.cpp) yields while this glue holds it (jsp_net_overlay_held, read from the game's pad thread).
std::atomic<bool> g_layer_held{false};
void redraw()
{
    const std::string& s = g.shown; const std::string& b = g.badge_shown; const bool p = fight_status_visible();
    if (s.empty() && b.empty() && !p) { g_layer_held = false; jsp_overlay_close(); return; }
    g_layer_held = true;   // before begin(): the readout must not start a drawing over this one
    if (!jsp_overlay_begin(1280, 720)) { g_layer_held = false; return; }
    if (!b.empty()) {
        const float bw = jsp_overlay_text_width(b.c_str(), jpnb::kScale);
        jsp_overlay_fill_rect(jpnb::kBoxX, jpnb::kBoxY, (int)(bw > 0 ? bw : 360) + 2 * jpnb::kBoxPad, jpnb::kBoxH, JSP_RGBA(0, 0, 0, 160));
        jsp_overlay_text_style(jpnb::kX, jpnb::kY, b.c_str(), jpnb::kScale, JSP_RGBA(255, 255, 255, 255), 0);
    }
    if (p) jsp_fight_status_draw();
    if (!s.empty()) {
        const float w1 = jsp_overlay_text_width(s.c_str(), 1.0f), sc = w1 > 1180 ? 1180 / w1 : 1.0f, w = w1 * sc;   // a long line (the version mismatch) shrinks to fit the width
        jsp_overlay_fill_rect(30, 640, (int)(w > 0 ? w : 800) + 40, 50, JSP_RGBA(0, 0, 0, 190));
        jsp_overlay_text_style(50, 652 + 10.5f * (1 - sc), s.c_str(), sc, JSP_RGBA(255, 255, 255, 255), 0);
    }
    jsp_overlay_end();
}
void show(const std::string& s) { if (s == g.shown) return; g.shown = s; redraw(); }
void badge(const std::string& b) { if (b == g.badge_shown) return; g.badge_shown = b; redraw(); }
void fight_status_hide() { if (jsp_fight_status_update && jsp_fight_status_update(nullptr, 0, GetTickCount64())) redraw(); }   // the session ended: the module hides at once
std::string path_word() { const int k = g.path_kind.load(); return k == 1 ? "direct" : k == 2 ? "relay" : ""; }
// ENHANCEMENT (input lag, smoothness audit cause 2): ON by default since 2026-11-21 (JSP_INPUT_DELAY_AUTO=0 turns it off). On a good link (ping <= ~40 ms with little jitter) it settles on 1 tick (the start value is the
// manifest's InputDelay, default 2), and it only goes higher when the trip needs it. The peers need not agree on it: GekkoNet stamps each input with its
// frame, both PCs simulate the same stamped inputs, and a delay change only moves which frame a local input lands on (sync.cpp SetDelay: a longer delay
// repeats the last input to fill the gap; a shorter one drops local inputs until the clock catches up). So the determinism rule is not touched.
// ENHANCEMENT (adaptive input delay). Every 2 s this peer sets its OWN input delay from the measured round trip: the delay that covers the one-way trip plus
// the jitter, so the other peer's inputs arrive before they are needed and a rollback (whose re-run costs more than a frame in this port today) stays rare.
// The decision is jsp_net_delay_rule.h (pure, so net_four_sim runs the same code): rule 2 by default (since 2026-11-21, tester support bundle 1: the match
// ran at 2 ticks while it needed 3, the averaged jitter hid the spikes, and 5-8 tick rollbacks went unanswered): a percentile of GekkoNet's single round
// trips over the last 8 s instead of its average and an EMA of its jitter, a first reading 4 s after the sync (raising at most one tick before 10 s: the
// fight-start stall), a larger margin from 80 ms, one tick up at once after two rollbacks deeper than 2 ticks within 10 s, and down one tick at a time
// after 10 calm seconds. JSP_INPUT_DELAY_RULE=1 is the earlier rule
// (EMA, first reading at 10 s, two readings to raise). Switches: JSP_INPUT_DELAY_AUTO (0 = off), _MIN, _MAX, _MARGIN_MS, and for rule 2 _FIRST_MS, _PCT,
// _SAMPLES, _HIGH_PING_MS, _HIGH_MARGIN_MS, _UP_VOTES, _DOWN_VOTES, _DEEP_TICKS, _DEEP_COUNT (0 = no depth trigger), _DEEP_WINDOW_MS, _HOLD_MS
// (all JSP_INPUT_DELAY_AUTO_*; see the header for each), and the deadband, the depth trigger's stretch limit and the slow-link start below. Read once per process.
// Each peer changes only its own delay: inputs are stamped with their tick, so the two peers need not agree (the manifest's InputDelay is the start value).
// FIX (rematch inherited delay state): the rule's state is per match (reset_match).
// FIX (fight-start stall, runs native-rb1/rb2: the first reading of a match said ping 243-416 ms on a 60 ms link and jumped the delay to 4): see the guard above.
// FIX (ping includes the answer wait): GekkoNet answers a ping at its next poll, once a tick, so the measured round trip carries up to one tick (33 ms) of
// waiting that is no network time (rb1: 30 ms each way measured 94-100 ms); the rule takes up to half the round trip, capped at one tick, off before halving.
// FIX (delay flapping, two-copy run native-rb1: 2 -> 3 -> 2 every 6-10 s on a steady 30 ms link): lowering needs five calm readings (10 s) in both rules.
// FIX (2 <-> 3 flapping): a deadband (JSP_INPUT_DELAY_AUTO_DEADBAND_MS, 4 ms) around the tick boundaries; see jsp_net_delay_rule.h.
// FIX (delay 4 for 194 s): no depth trigger while this PC stretches its ticks for a slower peer (JSP_INPUT_DELAY_AUTO_DEEP_STRETCH_US, 9000 us): the time sync answers
// a slow peer, not this PC's input delay.
// ENHANCEMENT (slow-link start): rule 2 starts at 3 ticks, before its first reading at 4 s, when the round trips seen from the sync are all 100 ms or more, measured
// (JSP_INPUT_DELAY_AUTO_SLOW_START=1 turns it on, it is OFF unless set; _SLOW_START_MS, _SLOW_START_DELAY, _SLOW_START_SAMPLES). Each PC decides for its own delay.
// Every one of these is per PC (pacing only): which frame a local input lands on moves, never which inputs a tick simulates, so none is compared between peers.
jpdr::State g_ad;   // per match (reset_match)
int g_ad_on = -1;   // the switches are read once per process
jpdr::Params g_ad_p;
// FIX (depth trigger vs a slow peer): the time sync's largest stretch of this PC's ticks in about the last second (us; boundary), for jpdr::Reading. Per match.
uint32_t g_ts_peak_us = 0; uint64_t g_ts_peak_ms = 0;
// ENHANCEMENT (rollback hitches, JSP_ROLLBACK_PREDICTION=N, 1..8, default 6; 8 = as before): how many ticks this PC may run ahead on predicted inputs before
// it waits (GekkoNet's input prediction window, set at the first synced boundary of each match; the session is created with 8). It caps the deepest
// rollback, and so the longest hitch, at N ticks (testers: 8-tick rollbacks). Each PC alone: it only changes when this PC waits, never which inputs a tick
// simulates. Host simulation (PR #248, Update 3): 6 is neutral to slightly better than 8 on 99-129 ms links; 4 or lower is worse (waits replace hitches).
int g_ad_pred = 6;
int g_ts_gain_us = 5000, g_ts_max_us = 25000;   // FIX (time sync can't follow a slow PC): JSP_TIMESYNC_GAIN_US / _MAX_US (jsp_net_delay_rule.h); pacing only, per PC
int g_test_slow_ms = 0;                         // TEST: JSP_TEST_SLOW_MS (gated), ms slept at every session update (a slow PC in two-copy runs)
void adapt_settings()
{
    if (g_ad_on >= 0) return;
    char b[16] = {};
    g_ad_on = !(jsp_setting_get("JSP_INPUT_DELAY_AUTO", b, sizeof b) && b[0] == '0');   // default on (see above)
    auto num = [&b](const char* key, int& v) { b[0] = 0; if (jsp_setting_get(key, b, sizeof b) && b[0]) v = std::atoi(b); };
    jpdr::Params& p = g_ad_p;
    num("JSP_INPUT_DELAY_RULE", p.rule);
    num("JSP_INPUT_DELAY_AUTO_MIN", p.lo); num("JSP_INPUT_DELAY_AUTO_MAX", p.hi); num("JSP_INPUT_DELAY_AUTO_MARGIN_MS", p.margin_ms);
    num("JSP_INPUT_DELAY_AUTO_FIRST_MS", p.first_ms); num("JSP_INPUT_DELAY_AUTO_PCT", p.pct); num("JSP_INPUT_DELAY_AUTO_SAMPLES", p.samples);
    num("JSP_INPUT_DELAY_AUTO_HIGH_PING_MS", p.high_ping_ms); num("JSP_INPUT_DELAY_AUTO_HIGH_MARGIN_MS", p.high_margin_ms);
    num("JSP_INPUT_DELAY_AUTO_UP_VOTES", p.up_votes); num("JSP_INPUT_DELAY_AUTO_DOWN_VOTES", p.down_votes);
    num("JSP_INPUT_DELAY_AUTO_DEEP_TICKS", p.deep_ticks); num("JSP_INPUT_DELAY_AUTO_DEEP_COUNT", p.deep_count);
    num("JSP_INPUT_DELAY_AUTO_DEEP_WINDOW_MS", p.deep_window_ms); num("JSP_INPUT_DELAY_AUTO_HOLD_MS", p.hold_ms);
    num("JSP_INPUT_DELAY_AUTO_DEADBAND_MS", p.deadband_ms); num("JSP_INPUT_DELAY_AUTO_DEEP_STRETCH_US", p.deep_stretch_us);
    // ENHANCEMENT (slow-link start, jsp_net_delay_rule.h): OFF unless JSP_INPUT_DELAY_AUTO_SLOW_START=1 (=0 or unset: off)
    num("JSP_INPUT_DELAY_AUTO_SLOW_START_MS", p.slow_ms); num("JSP_INPUT_DELAY_AUTO_SLOW_START_DELAY", p.slow_delay);
    num("JSP_INPUT_DELAY_AUTO_SLOW_START_SAMPLES", p.slow_samples);
    { b[0] = 0; const bool set = jsp_setting_get("JSP_INPUT_DELAY_AUTO_SLOW_START", b, sizeof b) && b[0]; if (!set || b[0] == '0') p.slow_ms = 0; }
    num("JSP_ROLLBACK_PREDICTION", g_ad_pred);
    num("JSP_TIMESYNC_GAIN_US", g_ts_gain_us); num("JSP_TIMESYNC_MAX_US", g_ts_max_us);
    { char sb[16] = {}; if (const char* sv = gated_get("JSP_TEST_SLOW_MS", sb, sizeof sb); sv && *sv) g_test_slow_ms = std::atoi(sv); }
    g_ts_gain_us = std::min(std::max(g_ts_gain_us, 0), 20000); g_ts_max_us = std::min(std::max(g_ts_max_us, 0), (int)jpdr::kTimesyncCapUs); g_test_slow_ms = std::min(std::max(g_test_slow_ms, 0), 100);
    std::fprintf(stderr, "[net] time sync: up to %d us longer per tick, %d us per frame ahead beyond 1.5 (JSP_TIMESYNC_GAIN_US / _MAX_US)%s\n", g_ts_max_us, g_ts_gain_us,
                 g_test_slow_ms ? " -- TEST: JSP_TEST_SLOW_MS is set, this copy sleeps at every tick" : "");
    g_ad_pred = std::min(std::max(g_ad_pred, 1), 8);
    if (g_ad_pred != 8) std::fprintf(stderr, "[net] prediction window %d ticks (JSP_ROLLBACK_PREDICTION; 8 = as before)\n", g_ad_pred);
    p.clamp();
    if (!g_ad_on) std::fprintf(stderr, "[net] adaptive input delay off (JSP_INPUT_DELAY_AUTO=0: the manifest's InputDelay holds)\n");
    else if (p.rule == 1) std::fprintf(stderr, "[net] adaptive input delay on (%d..%d ticks, margin %d ms; JSP_INPUT_DELAY_AUTO=0 turns it off)\n", p.lo, p.hi, p.margin_ms);
    else std::fprintf(stderr, "[net] adaptive input delay on (%d..%d ticks, margin %d ms; rule 2: p%d of %d round trips, margin %d ms from %d ms, first reading %d ms, "
                      "depth trigger %d rollbacks > %d ticks in %d ms, not while stretching > %d us; deadband %d ms; JSP_INPUT_DELAY_AUTO=0 turns it off)\n", p.lo, p.hi, p.margin_ms, p.pct,
                      p.samples, p.high_margin_ms, p.high_ping_ms, p.first_ms, p.deep_count, p.deep_ticks, p.deep_window_ms, p.deep_stretch_us, p.deadband_ms);
    if (g_ad_on && p.rule == 2) {
        if (p.slow_ms > 0) std::fprintf(stderr, "[net] slow-link start on: %d ticks from the sync when the round trip is %d ms or more (JSP_INPUT_DELAY_AUTO_SLOW_START=0 turns it off)\n",
                                        std::min(p.slow_delay, p.hi), p.slow_ms);
        else std::fprintf(stderr, "[net] slow-link start off (the default; JSP_INPUT_DELAY_AUTO_SLOW_START=1 turns it on)\n");
    }
}
// A rollback of `depth` ticks (the glue's rollback, main thread): rule 2's depth trigger.
void adapt_note_rollback(int64_t depth) { if (g_ad_on > 0 && !g.bench) jpdr::note_rollback(g_ad, g_ad_p, GetTickCount64(), depth); }
void adapt_delay(uint64_t now)
{
    adapt_settings();
    if (!g.sess.synced()) return;
    if (!g_ad.start && g_ad_pred != 8) g.sess.set_prediction_window((uint8_t)g_ad_pred);   // once per match (g_ad is reset per match)
    if (!g_ad_on) { if (!g_ad.start) g_ad.start = now; return; }
    const jpdr::Decision d = jpdr::step(g_ad, g_ad_p, now, [] {
        const SessionStats st = g.sess.stats();
        jpdr::Reading r; r.ping_avg = st.ping_ms; r.jitter = st.jitter_ms; r.last_ping = st.last_ping_ms; r.rtt_seq = st.rtt_seq; r.cur = st.local_delay;
        r.stretch_us = jpdr::stretch_recent(g_ts_peak_us, g_ts_peak_ms, GetTickCount64());   // FIX (depth trigger vs a slow peer): 0 when over ~1 s old
        return r;
    });
    if (std::strcmp(d.why, "slow peer") == 0 && (g_ad.deep_skips == 1 || g_ad.deep_skips % 20 == 0))   // FIX (depth trigger vs a slow peer): the first skip of a match, then every 20th
        std::fprintf(stderr, "[net] input delay %d kept: %d rollbacks deeper than %d ticks, but this PC stretches its ticks %u us for a slower peer (%u skipped this match)\n",
                     d.cur, g_ad_p.deep_count, g_ad_p.deep_ticks, g_ad.stretch_us, g_ad.deep_skips);
    if (d.want < 0 || d.want == d.cur) return;
    g.sess.set_local_delay((uint8_t)d.want); g.bv.delay = d.want;
    // The line starts as before ("input delay A -> B ticks (ping P ms, jitter J ms"): GekkoNet's averages, whatever the rule.
    if (g_ad_p.rule == 1) std::fprintf(stderr, "[net] input delay %d -> %d ticks (ping %.1f ms, jitter %.1f ms)\n", d.cur, d.want, d.ping_avg, d.jitter_avg);
    else if (std::strcmp(d.why, "slow link") == 0) std::fprintf(stderr, "[net] input delay %d -> %d ticks (ping %.1f ms, jitter %.1f ms; slow-link start: round trip %.1f ms >= %d ms)\n",
                                           d.cur, d.want, d.ping_avg, d.jitter_avg, d.ping, g_ad_p.slow_ms);
    else if (d.why[0] == 'r') std::fprintf(stderr, "[net] input delay %d -> %d ticks (ping %.1f ms, jitter %.1f ms; %d rollbacks deeper than %d ticks within %d ms)\n",
                                           d.cur, d.want, d.ping_avg, d.jitter_avg, g_ad_p.deep_count, g_ad_p.deep_ticks, g_ad_p.deep_window_ms);
    else std::fprintf(stderr, "[net] input delay %d -> %d ticks (ping %.1f ms, jitter %.1f ms; round trip median %.1f ms, p%d +%.1f ms, need %.1f ms)\n",
                      d.cur, d.want, d.ping_avg, d.jitter_avg, d.ping, g_ad_p.pct, d.jitter, d.need_ms);
}
void log_status() { g.bv.path = path_word(); std::fprintf(stderr, "[net] %s\n", jpnb::log_line(g.bv).c_str()); }

uint64_t rz_rejected() { if (auto* d = dynamic_cast<DirectRendezvous*>(g.rz.get())) return d->rejected_hello; return g.rrz ? g.rrz->rejected_members : 0; }
// FIX (rollback determinism, JSP_AUDIO_TICKLOCK=0 turns it off): tick-locked audio (patch 3005). The game's sound library advances on the audio device's
// clock, and the game acts on it (a voice line that ends starts the next sound; the pre-fight intro camera waits for one): two PCs did that on ticks 1-4 apart
// (two-copy tests: the playback count at 0x0094DEC4 at ticks 969-1031, then the intro camera at tick 1068). In a match the audio advances 6.25 blocks
// (1/30 s) per tick, and the next tick waits until the game's audio thread took them; a rollback moves the audio back with the tick, re-runs are muted.
extern "C" volatile long long g_ps3_audio_lock_target, g_ps3_audio_lock_done;
extern "C" volatile int g_ps3_audio_lock_mute;
// FIX (choppy fight audio, patch 3008): the time-sync stretch of the tick period that starts at this boundary, in microseconds (0 = none). The output
// side of the lock plays the tick's blocks over the stretched period (AUDIO_LOCK_FF=0 turns that off); written before ps3_audio_lock_set_tick_target, whose
// release store publishes it. Output only: the blocks mixed, the read index and the notify events do not depend on it.
extern "C" volatile int g_ps3_audio_lock_stretch_us;
extern "C" int ps3_audio_lock_idle(void);
extern "C" void ps3_audio_lock_rewind(long long blocks);
extern "C" int ps3_audio_lock_start(void);   // patch 3014: 1 = a lock started (target 0, the mixer will acknowledge it); 0 = a block of the last lock is still retiring
extern "C" int ps3_audio_lock_set_tick_target(long long blocks, long long tick_end);   // patch 3014: publishes the target with its tick's end (-1 = none: the lock ends) and wakes the mix thread; 0 = refused
bool audio_lock_on() { static const bool v = [] { char b[8] = {}; const char* g = gated_get("JSP_AUDIO_TICKLOCK", b, sizeof b); return !(g && g[0] == '0'); }(); return v; }
long long audio_blocks_at(uint32_t done) { return (long long)(done - g.base) * 25 / 4; }   // 48000 / 256 / 30 = 6.25 blocks per tick
uint64_t g_audio_waits = 0, g_audio_timeouts = 0; double g_audio_wait_ms = 0;
// FIX (rollback determinism, patch 3014): true when the mixer took and finished every block it was allowed (and every notify receiver is idle) within 250 ms.
// `starting`: the lock is being started, so the previous lock's last block may still be retiring and the mixer has to acknowledge the new one after its
// last free-running iteration; both, and the notify-queue drain after them, share the one 250 ms budget (the caller ends the session on false).
bool audio_lock_wait(bool starting = false)
{
    const int64_t t0 = qpc_now();
    bool idle = false;
    for (int spins = 0; qpc_ms(t0, qpc_now()) < 250.0; spins++) {
        if (starting && ps3_audio_lock_start()) starting = false;
        if (!starting && ps3_audio_lock_idle()) { idle = qpc_ms(t0, qpc_now()) < 250.0; break; }
        if (spins > 50) { Sleep(0); if ((spins & 63) == 0) g.sess.poll(); }
    }
    g_audio_waits++; g_audio_wait_ms += qpc_ms(t0, qpc_now());
    if (!idle && g_audio_timeouts++ < 5)
        std::fprintf(stderr, "[net] audio lock: %s within 250 ms (target %lld, mixed %lld)\n",
                     starting ? "the previous block did not retire" : "the mixer or its receiver did not become idle",
                     (long long)__atomic_load_n(&g_ps3_audio_lock_target, __ATOMIC_ACQUIRE), (long long)__atomic_load_n(&g_ps3_audio_lock_done, __ATOMIC_ACQUIRE));
    return idle;
}
bool audio_lock_start()
{
    g_ps3_audio_lock_stretch_us = 0;   // FIX (choppy fight audio): no stretch carried over from the last match
    if (!audio_lock_on() || g.bench) return true;
    g_ps3_audio_lock_mute = 0;
    if (!audio_lock_wait(true)) return false;
    std::fprintf(stderr, "[net] audio locked to the game tick (6.25 blocks per tick from base %u)\n", g.base);
    return true;
}
void audio_lock_end()
{
    g_ps3_audio_lock_stretch_us = 0;   // FIX (choppy fight audio): no stretch carried over from the last match
    if (g_ps3_audio_lock_target < 0) return;
    ps3_audio_lock_set_tick_target(-1, -1); g_ps3_audio_lock_mute = 0;
    std::fprintf(stderr, "[net] audio lock ended: %llu waits, mean %.2f ms, %llu timeouts\n", (unsigned long long)g_audio_waits, g_audio_waits ? g_audio_wait_ms / g_audio_waits : 0.0, (unsigned long long)g_audio_timeouts);
}
// FIX (rollback determinism, JSP_NET_GUEST_CLOCK=0 turns it off): the game's main thread reads a clock that advances with the game tick (patch 3006).
// The guest reads the timebase (mftb, 129 sites) and sys_time_get_system_time, both the PC's clock; with the audio locked, the pre-fight intro camera
// still started on different ticks on two copies (tick 879). In a match the main thread's clock is the session start time + 1/30 s per tick + 1 us per read
// within the tick (time still moves for a loop that waits on it); a rollback re-run reads the same times. Other threads keep the real clock.
extern "C" int64_t (*g_ps3_guest_tb_shift)(uint64_t real_tb);
extern "C" void jsp_stepper_lockstep(int on);   // jsp_stepper.cpp
extern "C" void jsp_stepper_lockstep_start(jspnet::HostAbortHandle owner);   // jsp_stepper.cpp: on, with the session's host abort request (jsp_host_abort.h)
extern "C" int jsp_stepper_lockstep_stretch_us(uint32_t us, uint32_t* applied);   // jsp_stepper.cpp: the time-sync stretch of the next lockstep period (0 = lockstep clock off); *applied = what the clock took
extern "C" int jsp_stepper_lockstep_failed(void);   // jsp_stepper.cpp: 1 = the guest took no vblank for 60 s of real ack waiting (drains excluded); cleared by jsp_stepper_lockstep(0)
extern "C" void jsp_stepper_rerun_tick(uint32_t tick, int log);   // jsp_stepper.cpp: DIAGNOSTIC, a re-run tick was granted
extern "C" volatile int g_jsp_main_stage;   // jsp_stepper.cpp: DIAGNOSTIC, where the main thread is in the boundary (the re-run stall lines name it)
extern "C" uint64_t ppu_timebase_real_now(void);
std::atomic<DWORD> g_vc_tid{0}; uint64_t g_vc_t0 = 0; uint32_t g_vc_reads = 0; uint64_t g_vc_total_reads = 0;
constexpr uint64_t kTbPerTick = 79800000ull / 30;   // 2,660,000 timebase ticks
// DIAGNOSTIC (always on while the hook is set, cheap): which other threads read the guest clock in a match, and how often (printed at the end).
struct ClockReader { std::atomic<DWORD> tid{0}; std::atomic<uint64_t> n{0}; };
ClockReader g_clock_readers[64];
void note_clock_reader(DWORD tid)
{
    for (ClockReader& r : g_clock_readers) {
        DWORD cur = r.tid.load(std::memory_order_relaxed);
        if (cur == tid) { r.n.fetch_add(1, std::memory_order_relaxed); return; }
        if (cur == 0) { DWORD z = 0; if (r.tid.compare_exchange_strong(z, tid) || z == tid) { r.n.fetch_add(1, std::memory_order_relaxed); return; } }
    }
}
extern "C" int ps3_ppu_thread_view(uint32_t tid, uint64_t* out, char* name);   // patch 7916: out[0] = host thread id
extern "C" void ps3_hle_thread_census(uint32_t* kind, uint32_t* id, uint32_t* obj, uint32_t* lr, uint8_t* alive, uint8_t* unreliable, uint32_t* overflows, uint32_t* unbalanced);
void print_clock_readers()
{
    for (ClockReader& r : g_clock_readers) {
        const DWORD tid = r.tid.load(); if (!tid) break;
        char nm[64] = "(not a guest thread)"; uint32_t gt = 0;
        for (uint32_t t = 1; t < 65; t++) { uint64_t o[5] = {}; char n2[64] = {}; if (ps3_ppu_thread_view(t, o, n2) && (DWORD)o[0] == tid) { std::snprintf(nm, sizeof nm, "%s", n2); gt = t; break; } }
        std::fprintf(stderr, "[net] clock reads in the match: host tid %lu guest tid %u (%s): %llu%s\n", (unsigned long)tid, gt, nm, (unsigned long long)r.n.load(),
                     tid == g_vc_tid.load() ? " (main thread: game clock)" : "");
        r.tid.store(0); r.n.store(0);
    }
}
// FIX (rollback determinism, JSP_NET_CRI_LOCK=0 turns it off): the sound library's server thread (guest "CRI Server Manager", tid 17) is the only other thread
// that reads the clock in a match (13,000 reads in a fight, the main thread 2,000-3,000): it sleeps (sys_timer_usleep from 0x004D4F2C), reads the time, runs the
// library's timers (voice cues; the fight's idle camera cut waits on one), and sleeps again, on the PC's clock. Two copies started that camera cut 23-25 ticks
// apart with every input equal. In a match its sleep waits for the game instead (patch 3006, g_ps3_usleep_hook): at every tick boundary the game releases
// it for exactly one cycle, with the clock at the tick's time, and waits until it sleeps again before the tick runs.
extern "C" int (*g_ps3_usleep_hook)(ppu_context* ctx, uint64_t usec);
uint64_t g_regs_saved = 0, g_regs_restored = 0, g_regs_skipped = 0, g_regs_allow = 0;
uint64_t g_regs_hold_fail = 0, g_regs_raced = 0;   // FIX: helper threads that could not be held; DIAGNOSTIC: copies during which the marker changed (only without the hold)
bool regs_hold_on();   // below
std::atomic<bool> g_net_quit{false};   // FIX: the window is closing (jsp_net_quitting): the waits that keep the PCs in step stop at once
void regs_prime();    // below
double g_hold_ms = 0; uint64_t g_holds = 0, g_hold_renders = 0;   // FIX (hold at the boundary while no tick may run): totals for the end line   // helper thread registers (regs_save / regs_restore below)
std::atomic<bool> g_cri_on{false}; std::atomic<uint32_t> g_cri_go{0}, g_cri_ack{0}; std::atomic<int> g_cri_parked{0}; std::atomic<DWORD> g_cri_tid{0};
HANDLE g_cri_ev = nullptr; uint64_t g_cri_cycles = 0, g_cri_timeouts = 0; double g_cri_wait_ms = 0;
int cri_per_tick();   // below
int cri_parts() { return audio_lock_on() ? cri_per_tick() : 1; }   // the cycles per tick that really run (the parts need the audio tick lock)
int cri_usleep_hook(ppu_context* c, uint64_t usec)
{
    if ((uint32_t)c->lr != 0x004D4F30u || !g_cri_on.load()) return 0;
    { static std::atomic<int> logged{0}; if (!logged.exchange(1))   // DIAGNOSTIC (once per process): the server's own sleep, what CRI's server_frequency asks for
        std::fprintf(stderr, "[net] sound server sleeps %llu us at its first wait in a match (%.1f Hz); the lock runs it %d times per tick (%d Hz)\n", (unsigned long long)usec,
                     usec ? 1e6 / (double)usec : 0.0, cri_parts(), 30 * cri_parts()); }
    g_cri_tid.store(GetCurrentThreadId());
    const uint32_t my = g_cri_go.load();
    g_cri_ack.store(my); g_cri_parked.store(1);
    while (g_cri_on.load() && g_cri_go.load() == my) WaitForSingleObject(g_cri_ev, 5);
    g_cri_parked.store(0);
    return 1;
}
bool cri_lock_on() { static const bool v = [] { char b[8] = {}; const char* g = gated_get("JSP_NET_CRI_LOCK", b, sizeof b); return !(g && g[0] == '0'); }(); return v; }
// FIX (patch 3014): true when the server acknowledged grant `want` and sits parked again within the budget. A false result ends the match (the callers
// return a reason): a later grant must never be issued while the server may still be inside the earlier cycle, or the two grants would collapse into one
// (the server re-enters its hook with the later count and parks without running a cycle).
bool cri_wait(uint32_t want, double budget_ms)
{
    const int64_t t0 = qpc_now();
    bool parked = false;
    for (int spins = 0; qpc_ms(t0, qpc_now()) < budget_ms; spins++) {
        if (g_cri_ack.load() == want && g_cri_parked.load()) { parked = qpc_ms(t0, qpc_now()) < budget_ms; break; }
        if (spins > 50) { Sleep(0); if ((spins & 63) == 0) g.sess.poll(); }
    }
    g_cri_wait_ms += qpc_ms(t0, qpc_now());
    if (!parked && g_cri_timeouts++ < 5) std::fprintf(stderr, "[net] sound server lock: no cycle within %.0f ms (released %u, done %u)\n", budget_ms, want, g_cri_ack.load());
    return parked;
}
// FIX (rollback determinism, with the sound server lock): the sound library's file threads ("CRI FS File Access" x4, "CRI FS Data Decompression",
// "CRI FS Memory File System") stream voice and music data from disk; a read finishes when the PC's disk is done, so a voice that has to wait for its data
// ended 6 ticks apart on two copies (camera cut at tick 2355 vs 2361, every input equal, sound server already per tick). At every boundary, before and after
// the server's cycle, the game waits until each of them sits in its idle wait (lr 0x004D3D4C, the lwcond wait of the CRI servers) on two samples in a row:
// a read started in one tick is always finished before the next one runs.
uint32_t g_fs_tids[16]; int g_fs_n = 0; uint64_t g_fs_waits = 0, g_fs_timeouts = 0; double g_fs_wait_ms = 0, g_fs_wait_max = 0;
// FIX (rollback determinism, JSP_NET_FS_EXACT=0 turns it off; jsp_fs_idle.h): the exact idle test. A file thread in its wait may already have a
// request posted (sys_lwcond_wait is a 1 ms poll in the toolkit and the CRI event set signals its lwcond, lr 0x004D3EBC); patch 7950 counts every lwcond
// signal and records the counter each wait went in with, patch 7951 counts SPU job starts. DIAGNOSTIC (always): what held each wait, passes that found a
// request already posted, late pickups (one line per match).
jfi::Mode fs_mode() { static const jfi::Mode m = [] { char e[8] = {}, d[8] = {}; jsp_setting_get("JSP_NET_FS_EXACT", e, sizeof e); jsp_setting_get("JSP_NET_FS_MID", d, sizeof d); return jfi::resolve(e, d); }(); return m; }
jfi::Stats g_fs_stats; jfi::PassMark g_fs_pass;
uint64_t g_fs_lwc0[3] = {}; uint32_t g_fs_push0 = 0;   // the lwcond totals and SPU job starts at the match start (the end line prints the match's share)
uint64_t g_fs_seen = 0;   // the guest thread ids that existed at the last scan (a new one means a rescan, jrg::new_threads)
void fs_scan(bool first)
{
    uint32_t found[16] = {};
    static char nmb[65][64];
    const int n = jrg::find_threads_with_prefix([](uint32_t t) -> const char* { uint64_t o[5] = {}; nmb[t][0] = 0; return ps3_ppu_thread_view(t, o, nmb[t]) ? nmb[t] : nullptr; }, "CRI FS", found, 16);
    bool changed = n != g_fs_n; for (int i = 0; i < n && !changed; i++) changed = found[i] != g_fs_tids[i];
    if (first) g_regs_allow = 0;
    g_fs_seen = 0;
    for (uint32_t t = 1; t < 65; t++) { uint64_t o[5] = {}; char nm[64] = {}; if (!ps3_ppu_thread_view(t, o, nm)) continue; g_fs_seen |= jtb::thread_bit(t); if (!std::strncmp(nm, "CRI", 3)) g_regs_allow |= jtb::thread_bit(t); }   // the register save / restore covers the sound library's threads only (a shared wait wrapper); a thread that came back is added, none is removed
    g_fs_n = n; for (int i = 0; i < n; i++) g_fs_tids[i] = found[i];
    if (!first && !changed) return;
    if (first) std::fprintf(stderr, "[net] sound library file threads: %d (guest tids", g_fs_n);
    else std::fprintf(stderr, "[net] sound library file threads changed at tick %u: now %d (guest tids", g.done_now, g_fs_n);
    for (int i = 0; i < g_fs_n; i++) std::fprintf(stderr, " %u", g_fs_tids[i]);
    std::fprintf(stderr, ")\n");
}
void fs_find_threads()
{
    g_fs_n = 0;
    regs_prime();   // FIX (review): the hold's settings are read here, never first inside a hold
    fs_scan(true);
}
// FIX: a file thread that ended and came back (another guest id) or an id reused by another thread: the list is looked up again before a wait that finds one of them
// gone or renamed (a thread that is not alive counts as idle, so the stale id would have passed the barrier for good).
void fs_recheck()
{
    bool stale = g_fs_n == 0;
    static uint32_t kind[65], id[65], obj[65], lr[65]; static uint8_t alive[65], unrel[65]; uint32_t ov = 0, ub = 0;
    if (!stale) {
        ps3_hle_thread_census(kind, id, obj, lr, alive, unrel, &ov, &ub);
        uint64_t now_alive = 0; for (uint32_t t = 1; t < 65; t++) if (alive[t]) now_alive |= jtb::thread_bit(t);
        stale = jrg::new_threads(now_alive, g_fs_seen) != 0;   // a thread that was not there at the last scan: a CRI file thread may have come back next to the old ones
    }
    for (int i = 0; i < g_fs_n && !stale; i++) { uint64_t o[5] = {}; char nm[64] = {}; stale = !alive[g_fs_tids[i]] || !ps3_ppu_thread_view(g_fs_tids[i], o, nm) || std::strncmp(nm, "CRI FS", 6) != 0; }
    if (stale) fs_scan(false);
}
extern "C" uint32_t jsp_snapshot_spu_busy(void);   // jsp_snapshot.cpp: SPU jobs in flight (job chains, HLE queue, the job server's dispatched records)
extern "C" void jsp_snapshot_spu_busy_parts(uint32_t* out3);   // jsp_snapshot.cpp: the same, in its three parts
extern "C" int ps3_lwcond_thread_view(uint32_t tid, uint32_t* out, int64_t* woke_qpc);   // patch 7950: a thread's latest lwcond wait record
extern "C" int ps3_lwcond_thread_wakes(uint32_t tid, int64_t* out, int max, uint32_t* total);   // patch 7950: its latest signalled-wake times, newest first
extern "C" void ps3_lwcond_bump(uint32_t lwcond_ea);   // patch 7950: a host-side signal (after a restore rewrote the guest's predicate)
extern "C" void ps3_lwcond_totals(uint64_t* out);   // patch 7950: signals, waits entered, signalled wakes (all lwconds, since start)
extern "C" int ps3_lwcond_wake_on(void);            // patch 7952: PS3_LWCOND_WAKE=1 (a real wake instead of the 1 ms poll)
extern "C" unsigned ps3_spu_job_push_count(void);   // patch 7951: SPU jobs started since start
extern "C" volatile uint32_t g_vm_layout_gen;        // vm.h: bumped by every guest commit or protection change
// FIX (review): the CRI event's flag word is read from the port thread while the guest runs, so only from a committed, readable guest page. The
// answer is cached per page with the guest layout generation (VirtualQuery on the guest reservation costs about 0.2 ms; the events are long-lived).
bool guest_word_readable(uint32_t ea)
{
    struct Ent { uint32_t page = 0xFFFFFFFFu, gen = 0; bool ok = false; };
    static Ent cache[16];
    const uint32_t pg = ea >> 12, gen = g_vm_layout_gen;
    if ((ea & 0xFFFu) > 0xFFCu) return false;   // the word straddles a page: not read
    Ent& e = cache[pg & 15u];
    if (e.page == pg && e.gen == gen) return e.ok;
    MEMORY_BASIC_INFORMATION mi{};
    const bool ok = VirtualQuery(vm_base + ((uint64_t)pg << 12), &mi, sizeof mi) && mi.State == MEM_COMMIT && mi.Protect && !(mi.Protect & (PAGE_GUARD | PAGE_NOACCESS));
    e.page = pg; e.gen = gen; e.ok = ok;
    return ok;
}
// FIX (rollback determinism): SPU jobs (the sound library decodes on them) also finish on the PC's timing: the barrier waits for them too (two copies were
// still 2 ticks apart on the camera cut with the file threads idle at every boundary).
// One look: the SPU job counter, the SPU parts (a busy SPU ends the look there, as before: no census), then the census, the file threads' wait records and,
// for a thread in the CRI event wait, the event's flag word (jsp_fs_idle.h).
void fs_look(jfi::Look* l)
{
    l->spu_push = ps3_spu_job_push_count();
    uint32_t sp[3] = {}; jsp_snapshot_spu_busy_parts(sp);
    l->spu_chain = sp[0]; l->spu_jq = sp[1]; l->spu_js = sp[2]; l->n = g_fs_n; l->threads = false;
    if (jfi::spu_busy(*l)) return;
    static uint32_t kind[65], id[65], obj[65], lr[65]; static uint8_t alive[65], unrel[65]; uint32_t ov = 0, ub = 0;
    ps3_hle_thread_census(kind, id, obj, lr, alive, unrel, &ov, &ub);
    for (int i = 0; i < g_fs_n; i++) {
        const uint32_t t = g_fs_tids[i]; jfi::Thr& x = l->t[i];
        x.alive = alive[t] != 0; x.kind = kind[t]; x.lr = lr[t]; x.obj = obj[t];
        uint32_t v[5] = {}; int64_t wt = 0;   // read after the marker: a signal since the thread's entry shows here (jsp_fs_idle.h, stale records)
        x.rec = ps3_lwcond_thread_view(t, v, &wt) && v[2] != 0; x.rec_ea = v[0]; x.rec_seq = v[1]; x.sig_now = v[4];
        x.flag_known = false; x.flag = 0;
        if (jfi::in_wait(x) && x.obj >= 0x10000u && guest_word_readable(x.obj + jfi::kCriEventFlag)) { x.flag = vm_read32(x.obj + jfi::kCriEventFlag); x.flag_known = true; }
    }
    l->threads = true;
}
// DIAGNOSTIC (late pickups): each file thread's signalled-wake count and the times of its latest ones (patch 7950 keeps 16 per thread)
struct FsWakes { uint32_t n[16] = {}; int64_t ring[16][jfi::kWakeRing] = {}; int nring[16] = {}; };
void fs_wakes(FsWakes* w)
{
    for (int i = 0; i < g_fs_n; i++) w->nring[i] = ps3_lwcond_thread_wakes(g_fs_tids[i], w->ring[i], jfi::kWakeRing, &w->n[i]);
}
int64_t fs_pickup_window() { static const int64_t w = [] { LARGE_INTEGER f; QueryPerformanceFrequency(&f); return (int64_t)(f.QuadPart / 500); }(); return w; }   // 2 ms in QPC ticks
void fs_check_pickups()   // DIAGNOSTIC: signalled wakes within 2 ms after the latest pass (a pass before the tick is checked at the next boundary)
{
    if (!g_fs_pass.valid) return;
    static FsWakes w; fs_wakes(&w);
    jfi::check_pickups(g_fs_pass, g_fs_stats.pick, w.n, w.ring, w.nring, g_fs_n, fs_pickup_window());
}
// FIX (review, rollback determinism): a restore rewrites guest memory, so a CRI event's flag can come back set with no signal (a read posted in the
// saved tick's last millisecond). Every file thread's lwcond counter is bumped: each counts as "posted" until it went through its flag check again.
void fs_after_restore()
{
    if (!g_cri_on.load()) return;
    uint32_t done[16]; int nd = 0;
    for (int i = 0; i < g_fs_n; i++) {
        uint32_t v[5] = {}; int64_t wt = 0;
        if (!ps3_lwcond_thread_view(g_fs_tids[i], v, &wt) || !v[0]) continue;
        bool seen = false; for (int j = 0; j < nd; j++) seen |= done[j] == v[0];
        if (!seen) { ps3_lwcond_bump(v[0]); done[nd++] = v[0]; }
    }
    g_fs_stats.restores++;
}
// A wait that does not reach idle within bound_ms (500 ms; the boundary wait shortens it to what is left of its limit) returns false: the caller ends the match (patch 3014; a cycle must not run over unfinished reads, and the
// tick must not run with a file thread that may still pick up a request on another tick on the other PC). The wait never goes on after the bound.
bool fs_wait(double bound_ms = 500.0)
{
    fs_recheck();
    const int64_t t0 = qpc_now();
    fs_check_pickups();   // the previous pass's pickups
    jfi::Look a, b; bool timed_out = false;   // the loop is jfi::run_wait (host-tested): two looks in a row pass, 500 ms at most whichever test
    double held[jfi::kMaxFs] = {};
    const jfi::Verdict last = jfi::run_wait([](jfi::Look* l) { fs_look(l); }, [t0] { return qpc_ms(t0, qpc_now()); }, [] { YieldProcessor(); },
                                            [](int spins) { if (spins > 20) { Sleep(0); if ((spins & 63) == 0) g.sess.poll(); } }, fs_mode().exact, bound_ms, a, b, &timed_out, held);
    if (timed_out && g_fs_timeouts++ < 5) std::fprintf(stderr, "[net] file threads or SPU jobs still busy after %.0f ms at tick %u (%s)\n", bound_ms, g.done_now, jfi::cause_name(last.cause));
    const int64_t t1 = qpc_now();
    const double ms = qpc_ms(t0, t1); g_fs_waits++; g_fs_wait_ms += ms; if (ms > g_fs_wait_max) g_fs_wait_max = ms;
    g_fs_stats.add(last, timed_out, ms, held);
    if (!timed_out) {   // DIAGNOSTIC: a pass that found a thread with a request already posted (the leaky test only), and the mark for the pickups
        const int pend = jfi::pending_at_pass(b);
        if (pend) { g_fs_stats.pending_passes++; g_fs_stats.pending_threads += (uint64_t)pend; }
        static FsWakes w; fs_wakes(&w);
        jfi::mark_pass(g_fs_pass, t1, b, w.n, g_fs_n);
    }
    return !timed_out;
}
// FIX (choppy fight audio, JSP_NET_CRI_PER_TICK, default 2): CRI's manual says its server must run at least server_frequency times a second (60 by
// default) or playing sound cuts out, and buffers are sized from that rate. Once per 30 Hz tick is half
// that rate, and the tick's blocks arrive as one burst. Now the boundary mixes the tick's blocks in N parts with a server cycle
// after each part, at the tick's time minus the part of the tick still to come: the same steps on every PC and in a re-run (a function of the tick).
// Every peer must use the same N: it is a tick mode of the settings handshake (jpsm::TickMode::CriPerTick, read by jpsm::read_tick_mode).
std::atomic<int64_t> g_cri_sub_tb{0};   // the server's clock offset within the tick (0 or negative), read by guest_tb_shift
int cri_per_tick()
{
    static const int v = [] { char b[8] = {}; return (int)jpsm::read_tick_mode(TickMode::CriPerTick, jsp_setting_get("JSP_NET_CRI_PER_TICK", b, sizeof b) && b[0] ? b : nullptr); }();
    return v;
}
// wait_after = false (JSP_NET_FS_MID=0, the default with the exact test): a middle cycle skips its second file wait; the wait before the next cycle covers it (only
// the host audio target and the audio wait run in between: no guest work, no notify queue). The skipped wait is counted. Returns nullptr, or the reason the match
// ends (patch 3014; the base logged the timeout and went on).
const char* cri_cycle(int64_t sub_tb = 0, bool wait_after = true)   // boundary, before a tick runs (live or re-run): one server cycle at this tick's time (+ sub_tb, 0 or negative)
{
    if (!g_cri_on.load()) return nullptr;
    if (!fs_wait()) return "Rollback session ended: sound file or SPU work did not finish before the sound server cycle";   // reads started in the tick before are done
    const uint32_t want = g_cri_go.load() + 1;
    g_cri_sub_tb.store(sub_tb);   // the cycle's time within the tick (the go store below publishes it)
    g_cri_go.store(want); SetEvent(g_cri_ev);
    if (!cri_wait(want, 250.0)) return "Rollback session ended: sound server wait timed out";
    g_cri_cycles++;
    if (wait_after) { if (!fs_wait()) return "Rollback session ended: sound file or SPU work did not finish after the sound server cycle"; }   // reads the cycle started are done
    else g_fs_stats.mid_skipped++;
    return nullptr;
}
// FIX (split audio/CRI tick, patch 3014): the tick's blocks in parts (see cri_cycle), a server cycle after each. A part the mixer did not finish within its
// 250 ms, or one the lock refuses (an earlier explicit part is incomplete), fails the session before another part can grant blocks or run a server cycle
// against an unfinished mix; the caller ends the match with the returned text. prev is where the last boundary (or a rollback's rewind) left the audio:
// blocks_at(done_now - 1) on every path. The first tick of a match (no blocks) keeps one cycle at its time.
const char* audio_cri_tick(bool replay)
{
    const bool locked = __atomic_load_n(&g_ps3_audio_lock_target, __ATOMIC_ACQUIRE) >= 0;
    const long long cur = locked ? audio_blocks_at(g.done_now) : 0;
    const long long prev = locked && g.done_now > g.base ? audio_blocks_at(g.done_now - 1) : cur;
    const int parts = g_cri_on.load() && cur > prev ? cri_per_tick() : 1;
    if (locked) __atomic_store_n(&g_ps3_audio_lock_mute, replay ? 1 : 0, __ATOMIC_RELAXED);   // FIX (tick-locked audio): re-runs are muted
    for (int k = 1; k <= parts; k++) {
        if (locked) {
            g_jsp_main_stage = 3;   // DIAGNOSTIC
            if (!ps3_audio_lock_set_tick_target(prev + (cur - prev) * k / parts, cur)) return "Rollback session ended: incomplete audio allowance";
            if (!audio_lock_wait()) return "Rollback session ended: audio block wait timed out";
        }
        g_jsp_main_stage = 4;   // DIAGNOSTIC
        if (const char* why = cri_cycle(-(int64_t)(kTbPerTick * (uint64_t)(parts - k) / (uint64_t)parts), jfi::wait_after_cycle(k, parts, fs_mode().mid))) return why;   // FIX (sound server lock): a cycle at this part's time, after its audio blocks
    }
    return nullptr;
}
const char* cri_lock_start()   // nullptr, or the reason the match does not start (patch 3014: the server must be seen parked within 1.5 s)
{
    if (!cri_lock_on() || g.bench) return nullptr;
    if (!g_cri_ev) g_cri_ev = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    g_cri_sub_tb.store(0); g_cri_go.store(0); g_cri_ack.store(0xFFFFFFFFu); g_cri_parked.store(0); g_cri_cycles = g_cri_timeouts = 0; g_cri_wait_ms = 0;
    g_ps3_usleep_hook = cri_usleep_hook;
    fs_find_threads(); g_fs_waits = g_fs_timeouts = 0; g_fs_wait_ms = g_fs_wait_max = 0;
    g_fs_stats = jfi::Stats{}; g_fs_pass = jfi::PassMark{}; ps3_lwcond_totals(g_fs_lwc0); g_fs_push0 = ps3_spu_job_push_count();
    std::fprintf(stderr, "[net] sound barrier: %s idle test (JSP_NET_FS_EXACT), middle file wait %s (JSP_NET_FS_MID), lwcond wake %s (PS3_LWCOND_WAKE); %s\n",
                 fs_mode().exact ? "exact" : "leaky (old)", fs_mode().mid ? "kept" : "skipped", ps3_lwcond_wake_on() ? "on" : "off (1 ms poll)",
                 jfi::switch_text(fs_mode(), ps3_lwcond_wake_on() != 0, cri_per_tick()).c_str());
    g_cri_on.store(true);
    if (!cri_wait(0, 1500.0)) return "Rollback session could not start: sound server did not park";   // its current sleep (at most 1 s) ends, and the next one is ours
    std::fprintf(stderr, "[net] sound server runs %d cycle%s per game tick\n", cri_parts(), cri_parts() > 1 ? "s" : "");
    return nullptr;
}
void cri_lock_end()
{
    if (!g_cri_on.load()) return;
    g_cri_on.store(false); SetEvent(g_cri_ev);
    std::fprintf(stderr, "[net] sound server lock ended: %llu cycles, mean wait %.2f ms, %llu timeouts\n", (unsigned long long)g_cri_cycles, g_cri_cycles ? g_cri_wait_ms / g_cri_cycles : 0.0, (unsigned long long)g_cri_timeouts);
    std::fprintf(stderr, "[net] helper thread registers: saved at %llu ticks, written back %llu times, %llu not (not parked in the same wait, or no save); hold %s, %llu could not be held, %llu raced (moved during a copy)\n", (unsigned long long)g_regs_saved, (unsigned long long)g_regs_restored, (unsigned long long)g_regs_skipped, regs_hold_on() ? "on" : "off", (unsigned long long)g_regs_hold_fail, (unsigned long long)g_regs_raced);
    std::fprintf(stderr, "[net] waits for a tick at the boundary: %llu, %.0f ms in all, %llu render-only frames after 400 ms\n", (unsigned long long)g_holds, g_hold_ms, (unsigned long long)g_hold_renders);
    std::fprintf(stderr, "[net] file thread waits: %llu, mean %.3f ms, max %.1f ms, %llu timeouts\n", (unsigned long long)g_fs_waits, g_fs_waits ? g_fs_wait_ms / g_fs_waits : 0.0, g_fs_wait_max, (unsigned long long)g_fs_timeouts);
    fs_check_pickups();
    uint32_t eas[16] = {};   // DIAGNOSTIC: which file threads share an lwcond (a shared CRI event)
    for (int i = 0; i < g_fs_n; i++) { uint32_t v[5] = {}; int64_t wt = 0; if (ps3_lwcond_thread_view(g_fs_tids[i], v, &wt) && v[2]) eas[i] = v[0]; }
    std::fprintf(stderr, "[net] file thread lwconds: %s\n", jfi::lwcond_groups(g_fs_tids, eas, g_fs_n).c_str());
    uint64_t lw[3] = {}; ps3_lwcond_totals(lw);
    std::fprintf(stderr, "[net] %s (%s test); lwcond signals %llu, waits entered %llu, signalled wakes %llu, SPU job starts %u in the match\n",
                 g_fs_stats.line(g_fs_tids, g_fs_n).c_str(), fs_mode().exact ? "exact" : "leaky", (unsigned long long)(lw[0] - g_fs_lwc0[0]),
                 (unsigned long long)(lw[1] - g_fs_lwc0[1]), (unsigned long long)(lw[2] - g_fs_lwc0[2]), ps3_spu_job_push_count() - g_fs_push0);
}
int64_t guest_tb_shift(uint64_t real)
{
    if (clock_diag()) note_clock_reader(GetCurrentThreadId());
    if (g_cri_on.load(std::memory_order_relaxed) && GetCurrentThreadId() == g_cri_tid.load(std::memory_order_relaxed))   // the sound server: the tick's time, exactly
        return (int64_t)(g_vc_t0 + (uint64_t)(g.done_now - g.base) * kTbPerTick - real) + g_cri_sub_tb.load(std::memory_order_relaxed);
    if (GetCurrentThreadId() != g_vc_tid.load(std::memory_order_relaxed)) return 0;
    const uint64_t vt = g_vc_t0 + (uint64_t)(g.done_now - g.base) * kTbPerTick + (uint64_t)(++g_vc_reads) * 80;
    g_vc_total_reads++;
    return (int64_t)(vt - real);
}
bool guest_clock_on() { static const bool v = [] { char b[8] = {}; const char* g = gated_get("JSP_NET_GUEST_CLOCK", b, sizeof b); return !(g && g[0] == '0'); }(); return v; }
void guest_clock_start()
{
    if (!guest_clock_on() || g.bench) return;
    g_vc_t0 = ppu_timebase_real_now(); g_vc_reads = 0; g_vc_total_reads = 0;
    g_vc_tid.store(GetCurrentThreadId());
    g_ps3_guest_tb_shift = guest_tb_shift;
    std::fprintf(stderr, "[net] game clock follows the game tick on the main thread (tid %lu)\n", (unsigned long)GetCurrentThreadId());
}
void guest_clock_end()
{
    if (!g_ps3_guest_tb_shift) return;
    g_ps3_guest_tb_shift = nullptr;
    print_clock_readers();
    g_vc_tid.store(0);
    std::fprintf(stderr, "[net] game clock back to the PC clock: %llu main-thread reads in the match\n", (unsigned long long)g_vc_total_reads);
}
// FIX (rollback determinism, JSP_NET_THREAD_REGS=0 turns it off): a rollback restores guest memory, not the registers of the helper threads. A thread parked
// in a wait loop keeps loop values in registers (the sound server's last time and counters): after a rollback it went on with the values of the undone
// timeline, so its timers came out differently with each PC's own rollback history (camera cut 2-8 ticks apart, the copies at 452 and 310 rollbacks). At
// every save the registers of each helper thread parked in an HLE wait are copied (patch 3006, ps3_ppu_thread_ctx); a rollback writes them back to every
// thread that is parked in the same wait (same call site) again. At the boundary those threads are held: the sound server in its lock, the audio thread
// waiting for blocks the mix thread only mixes when asked, the file threads idle.
extern "C" ppu_context* ps3_ppu_thread_ctx(uint32_t tid);
struct ThrRegs { uint32_t kind, lr; uint64_t gpr[32]; double fpr[32]; u128 vr[32]; uint32_t cr, xer, fpscr, vscr; uint64_t lrr, ctr; };
struct TickRegs { uint32_t tick = 0xFFFFFFFFu; uint64_t mask = 0; ThrRegs t[65]; };
constexpr int kRegRing = 16;
TickRegs* g_regs = nullptr;
bool thread_regs_on() { static const bool v = [] { char b[8] = {}; const char* g = gated_get("JSP_NET_THREAD_REGS", b, sizeof b); return !(g && g[0] == '0'); }(); return v; }
// FIX (root cause of a game thread stuck calling 0x0000000F after a rollback; JSP_NET_REGS_HOLD=0 = the old way, only with
// JSP_ROLLBACK_ALLOW_DEBUG=1): the save and the write-back ran while the CRI threads were running. Their wait is the toolkit's 1 ms lwcond poll, so a "parked"
// thread leaves it and runs guest code about 1000 times a second; a thread that left between the census and the copy got registers of another frame (r31 of
// the CRI wait in the server loop: it called through the event's lwmutex owner word, 0x0000000F). Now the threads to save / write back are suspended first
// (jth::Hold), the census is read with them stopped, the copy is done, and only then do they run again; "the same wait" also needs the same r1 (jrg::regs_skip_kind).
bool regs_hold_on() { static const bool v = [] { char b[8] = {}; const char* g = gated_get("JSP_NET_REGS_HOLD", b, sizeof b); return !(g && g[0] == '0'); }(); return v; }
// TEST (repro, only with JSP_ROLLBACK_ALLOW_DEBUG=1): JSP_NET_REGS_RACE_US=N waits N us between the census and the copy (save and write-back). With the hold off
// a CRI thread can leave its wait inside the gap (the race behind that crash); with the hold on it cannot move.
uint32_t regs_race_us() { static const uint32_t v = [] { char b[16] = {}; const char* g = gated_get("JSP_NET_REGS_RACE_US", b, sizeof b); const long n = g && *g ? std::atol(g) : 0; return (uint32_t)(n < 0 ? 0 : n > 20000 ? 20000 : n); }(); return v; }
// FIX (blocker found in review): every setting is read BEFORE the hold. The two above are function-local statics whose first call reads a setting (settings
// mutex, heap, getenv); a held CRI thread can own one of those locks, and the sim thread would then wait forever inside the hold. regs_prime() runs them at
// the match start (fs_find_threads), and regs_save / regs_restore read them again into locals before jth::Hold; the hold region uses only those locals,
// the toolkit's lock-free tables (ps3_ppu_thread_view / _ctx, ps3_hle_thread_census), QueryPerformanceCounter and static PODs.
void regs_prime() { (void)regs_hold_on(); (void)regs_race_us(); (void)thread_regs_on(); (void)qpc_ms(0, 0); }
void regs_race_gap(uint32_t us) { if (!us) return; const int64_t t0 = qpc_now(); while (qpc_ms(t0, qpc_now()) * 1000.0 < (double)us) YieldProcessor(); }
// Suspends the alive guest threads of `mask` (bit tid - 1 set in *held for each one held). No stdio, no allocation.
void regs_hold(jth::Hold& h, uint64_t mask, uint64_t* held, bool hold_on)
{
    *held = 0;
    for (uint32_t t = 1; t < 65; t++) {
        if (!jtb::has_thread(mask, t)) continue;
        uint64_t o[5] = {}; char nm[64];
        if (!ps3_ppu_thread_view(t, o, nm)) continue;
        if (!hold_on) { *held |= jtb::thread_bit(t); continue; }   // the old way: counted as held, nothing suspended
        if (h.add((DWORD)o[0])) *held |= jtb::thread_bit(t); else g_regs_hold_fail++;
    }
}
struct RegsCensus { uint32_t kind[65], id[65], obj[65], lr[65]; uint8_t alive[65], unrel[65]; };
void regs_census(RegsCensus* c) { uint32_t ov = 0, ub = 0; ps3_hle_thread_census(c->kind, c->id, c->obj, c->lr, c->alive, c->unrel, &ov, &ub); }
void regs_save(uint32_t tick)
{
    if (g.bench || !thread_regs_on()) return;
    if (!g_regs) g_regs = new TickRegs[kRegRing];
    TickRegs& R = g_regs[tick % kRegRing]; R.tick = tick; R.mask = 0;
    static RegsCensus C, C2; uint64_t held = 0;
    const bool hold_on = regs_hold_on(); const uint32_t race_us = regs_race_us();   // settings are read before the hold, never inside it
    jth::Hold h; regs_hold(h, g_regs_allow, &held, hold_on);   // nothing below may print, allocate, lock or read a setting until h.release()
    regs_census(&C);
    regs_race_gap(race_us);
    for (uint32_t t = 1; t < 65; t++) {
        if (!jtb::has_thread(g_regs_allow, t) || !jrg::regs_save_ok(jtb::has_thread(held, t), C.alive[t] != 0, C.kind[t], C.unrel[t] != 0)) continue;   // running guest code, unreliable or not held: nothing safe to take
        ppu_context* c = ps3_ppu_thread_ctx(t); if (!c) continue;
        ThrRegs& r = R.t[t]; r.kind = C.kind[t]; r.lr = C.lr[t];
        std::memcpy(r.gpr, c->gpr, sizeof r.gpr); std::memcpy(r.fpr, c->fpr, sizeof r.fpr); std::memcpy(r.vr, c->vr, sizeof r.vr);
        r.cr = c->cr; r.xer = c->xer; r.fpscr = c->fpscr; r.vscr = c->vscr; r.lrr = c->lr; r.ctr = c->ctr;
        R.mask |= jtb::thread_bit(t);
    }
    regs_census(&C2);   // DIAGNOSTIC: a marker that changed while its registers were copied (never with the hold): that save is dropped
    for (uint32_t t = 1; t < 65; t++) if (jtb::has_thread(R.mask, t) && (C2.kind[t] != C.kind[t] || C2.lr[t] != C.lr[t])) { R.mask &= ~jtb::thread_bit(t); g_regs_raced++; }
    h.release();
    g_regs_saved++;
}
// DIAGNOSTIC (three PCs each skipped one write-back at the rollback that preceded a desync, and the log could not say which thread): every skip
// is logged (the first kRegsSkipLines of a match, then a count) with the tick, the depth, the thread and its marker kind, caller lr and r1 at the save and now.
constexpr uint32_t kRegsSkipLines = 16;
uint32_t g_regs_skip_lines = 0;
void regs_skip_line(uint32_t tick, uint32_t t, jrg::RegSkip why, uint32_t kind_was, uint32_t lr_was, uint32_t kind_now, uint32_t lr_now, uint64_t sp_was = 0, uint64_t sp_now = 0)
{
    if (g_regs_skip_lines++ >= kRegsSkipLines) { if (g_regs_skip_lines == kRegsSkipLines + 1) std::fprintf(stderr, "[net] helper thread registers: further skips in this match not shown (count in the end line)\n"); return; }
    char nm[64] = "-"; uint64_t o[5] = {};
    if (t && !ps3_ppu_thread_view(t, o, nm)) std::snprintf(nm, sizeof nm, "(gone)");
    std::fprintf(stderr, "[net] helper thread registers NOT written back: rollback to tick %u (session tick %u, %u deep), tid %u \"%s\": %s; at the save kind %u lr 0x%08X sp 0x%08X, now kind %u lr 0x%08X sp 0x%08X\n",
                 tick, tick - g.base, g.done_now - tick, t, nm, jrg::regs_skip_name(why), kind_was, lr_was, (uint32_t)sp_was, kind_now, lr_now, (uint32_t)sp_now);
}
uint32_t regs_restore(uint32_t tick)   // returns the write-backs skipped by this rollback (JSP_NET_REGS_SKIP_FAIL acts on it)
{
    if (!g_regs || g.bench) return 0;
    TickRegs& R = g_regs[tick % kRegRing];
    if (R.tick != tick) { g_regs_skipped++; regs_skip_line(tick, 0, jrg::RegSkip::NoSave, 0, 0, 0, 0); return 1; }
    static RegsCensus C, C2; uint64_t held = 0;
    struct Skip { uint32_t t, kind, lr; uint64_t sp; jrg::RegSkip why; };
    static Skip sk[65]; int nsk = 0; uint64_t wrote = 0; uint32_t raced = 0;
    const bool hold_on = regs_hold_on(); const uint32_t race_us = regs_race_us();   // settings are read before the hold, never inside it
    {
        jth::Hold h; regs_hold(h, R.mask, &held, hold_on);   // nothing below may print, allocate, lock or read a setting until h.release()
        regs_census(&C);
        regs_race_gap(race_us);
        for (uint32_t t = 1; t < 65; t++) {
            if (!jtb::has_thread(R.mask, t)) continue;
            const ThrRegs& r = R.t[t];
            ppu_context* c = ps3_ppu_thread_ctx(t);
            const uint64_t sp_now = c ? c->gpr[1] : 0;
            jrg::RegSkip why = hold_on ? jrg::regs_skip_kind(true, C.alive[t] != 0 && c, jtb::has_thread(held, t), r.kind, r.lr, r.gpr[1], C.kind[t], C.lr[t], sp_now)
                                              : jrg::regs_skip_kind(true, C.alive[t] != 0, r.kind, r.lr, C.kind[t], C.lr[t]);   // the old rule (JSP_NET_REGS_HOLD=0)
            if (why == jrg::RegSkip::None && !c) why = jrg::RegSkip::Ended;
            if (why != jrg::RegSkip::None) { if (nsk < 65) sk[nsk++] = {t, C.kind[t], C.lr[t], sp_now, why}; continue; }   // not parked in the same wait: leave it
            std::memcpy(c->gpr, r.gpr, sizeof r.gpr); std::memcpy(c->fpr, r.fpr, sizeof r.fpr); std::memcpy(c->vr, r.vr, sizeof r.vr);
            c->cr = r.cr; c->xer = r.xer; c->fpscr = r.fpscr; c->vscr = r.vscr; c->lr = r.lrr; c->ctr = r.ctr;
            wrote |= jtb::thread_bit(t);
        }
        regs_census(&C2);   // DIAGNOSTIC: a thread whose marker changed during its write-back got registers of another frame (never with the hold)
        for (uint32_t t = 1; t < 65; t++) if (jtb::has_thread(wrote, t) && (C2.kind[t] != C.kind[t] || C2.lr[t] != C.lr[t])) { raced++; g_regs_raced++; }
        h.release();
    }
    uint32_t skipped = 0;
    for (int i = 0; i < nsk; i++) { const ThrRegs& r = R.t[sk[i].t]; g_regs_skipped++; skipped++; regs_skip_line(tick, sk[i].t, sk[i].why, r.kind, r.lr, sk[i].kind, sk[i].lr, r.gpr[1], sk[i].sp); }
    for (uint32_t t = 1; t < 65; t++) if (jtb::has_thread(wrote, t)) g_regs_restored++;
    if (raced) std::fprintf(stderr, "[net] helper thread registers: %u thread(s) left their wait DURING the write-back at the rollback to tick %u (registers of another frame)\n", raced, tick);
    return skipped;
}
// JSP_NET_REGS_SKIP_FAIL=1 (off by default): a skipped write-back ends the fight (as a refused restore) instead of going on with a helper thread that keeps
// registers of the undone timeline. Off by default: it is found AFTER the memory went back (it cannot be refused before), and its cause (a race with a thread woken
// after the gate, or a real move) is not known yet. The log lines above come first.
bool regs_skip_fail_on() { static const bool v = [] { char b[8] = {}; return jsp_setting_get("JSP_NET_REGS_SKIP_FAIL", b, sizeof b) && b[0] == '1'; }(); return v; }

// JSP_NET_NULLCALL_GUARD=0 turns it off: after a rollback a job worker can loop on NULL indirect calls (the toolkit's guard returns from each with r3 untouched, so
// the loop never ends), the commit gate then waits its whole budget for a worker that never parks, and the session ends for every PC. An indirect-call hook
// (toolkit patch 0500, chained in front of the hook already set) counts NULL calls per thread between two tick boundaries; at kNullCallsPerTick it raises a flag.
// The commit / restore gate gives up on it at once (jsp_snapshot_ext_set_stop_hook) and the boundary ends the match with one log line.
extern "C" int (*g_ppu_icall_hook)(uint32_t target, uint64_t* gpr);   // patch 0500
std::atomic<int (*)(uint32_t, uint64_t*)> g_nc_prev{nullptr}; bool g_nc_installed = false;
std::atomic<bool> g_nc_armed{false}; std::atomic<uint32_t> g_nc_epoch{0}; std::atomic<int> g_nc_storm{0}; bool g_nc_said = false;
std::atomic<DWORD> g_nc_host_tid{0}; std::atomic<uint32_t> g_nc_r3{0};
// A call to a target jrg::nc_kind() calls Bad (a small integer such as 0x0000000F, a misaligned address) is counted like a NULL call and, while a match runs,
// skipped here (nonzero return, r3 untouched: what the toolkit's unresolved path leaves too), so it never reaches the toolkit's stuck-loop counter, whose exit(3)
// (2000 calls in a row, ps3recomp runtime/ppu/ppu_loader.cpp, not patched) would crash the PC to the desktop. The match then ends as a NULL-call loop (the room stays).
// Outside a match (not armed) and with JSP_NET_NULLCALL_GUARD=0 nothing changes.
// Sticky: once a Bad call was seen in a match, Bad calls stay skipped after the match ended (nullcall_end disarms), as the looping thread goes on looping
// while the room returns to its menu, and the toolkit's counter would abort the process then.
std::atomic<uint32_t> g_nc_target{0}; std::atomic<uint32_t> g_nc_bad{0}; std::atomic<bool> g_nc_bad_said{false}; std::atomic<bool> g_nc_bad_sticky{false};
const char* const kNullCallEnd = "a game thread is stuck calling a NULL function (game state error after a rollback)";
int nc_icall(uint32_t target, uint64_t* gpr)
{
    if (jrg::nc_suspect(target) && !g_nc_armed.load(std::memory_order_relaxed) && g_nc_bad_sticky.load(std::memory_order_relaxed)
        && jrg::nc_kind(target) == jrg::NcKind::Bad) {   // after the match that saw one (see g_nc_bad_sticky): still skipped, not counted
        int (*const prev)(uint32_t, uint64_t*) = g_nc_prev.load(std::memory_order_acquire);
        const int r = prev ? prev(target, gpr) : 0;
        return r ? r : 1;
    }
    if (jrg::nc_suspect(target) && g_nc_armed.load(std::memory_order_relaxed)) {
        const jrg::NcKind k = jrg::nc_kind(target);
        if (k != jrg::NcKind::None) {
            static thread_local jrg::NcThread me;
            const uint32_t ep = g_nc_epoch.load(std::memory_order_relaxed);
            if (jrg::nc_count(me, ep) && !g_nc_storm.load(std::memory_order_relaxed)) {
                g_nc_host_tid.store(GetCurrentThreadId()); g_nc_r3.store((uint32_t)gpr[3]); g_nc_target.store(target);
                g_nc_storm.store(1);
            }
            if (k == jrg::NcKind::Bad) {
                g_nc_bad.fetch_add(1, std::memory_order_relaxed); g_nc_bad_sticky.store(true, std::memory_order_relaxed);
                if (!g_nc_bad_said.exchange(true))
                    std::fprintf(stderr, "[net] bad indirect call target 0x%08X (host tid %lu, r3=0x%08X): skipped and counted as a NULL call while the match runs\n",
                                 target, (unsigned long)GetCurrentThreadId(), (uint32_t)gpr[3]);
                int (*const prev)(uint32_t, uint64_t*) = g_nc_prev.load(std::memory_order_acquire);
                const int r = prev ? prev(target, gpr) : 0;
                return r ? r : 1;   // a chained hook that handles it keeps its answer; else skip (r3 untouched)
            }
        }
    }
    int (*const prev)(uint32_t, uint64_t*) = g_nc_prev.load(std::memory_order_acquire);
    return prev ? prev(target, gpr) : 0;
}
bool nullcall_guard_on() { static const bool v = [] { char b[8] = {}; return !(jsp_setting_get("JSP_NET_NULLCALL_GUARD", b, sizeof b) && b[0] == '0'); }(); return v; }
void nullcall_start()
{
    g_nc_storm.store(0); g_nc_said = false; g_nc_target.store(0); g_nc_bad.store(0); g_nc_bad_said.store(false);
    if (!nullcall_guard_on() || g.bench) return;
    // stays installed (a hook set after it must not chain to it, see below). Installed again when something cleared the hook (the test-only ICALL_OFF_IN_FIGHT); the chained
    // hook is published before the hook itself (release), so a guest thread never sees ours with a stale chain
    // FIX: installed again whenever the hook in place is not ours (cleared, or replaced by another one), chaining from the one now in place. Ours is never its own
    // chain (jrg::hook_plan), so there is no loop through nc_icall itself; a replacing hook must not chain back to ours (none in this tree does).
    int (*const cur)(uint32_t, uint64_t*) = __atomic_load_n(&g_ppu_icall_hook, __ATOMIC_ACQUIRE);
    const jrg::HookPlan<int (*)(uint32_t, uint64_t*)> plan = jrg::hook_plan<int (*)(uint32_t, uint64_t*)>(cur, &nc_icall);
    if (plan.install) {
        if (g_nc_installed) std::fprintf(stderr, "[net] NULL-call guard: the indirect-call hook was %s; installed again, chained from %s\n", cur ? "replaced" : "cleared", cur ? "the new one" : "nothing");
        g_nc_prev.store(plan.prev, std::memory_order_relaxed);
        __atomic_store_n(&g_ppu_icall_hook, &nc_icall, __ATOMIC_RELEASE);
        g_nc_installed = true;
    }
    g_nc_armed.store(true);
    jsp_snapshot_ext_set_stop_hook([] { return g_nc_storm.load(); });
}
void nullcall_end() { g_nc_armed.store(false); jsp_snapshot_ext_set_stop_hook(nullptr); }
// At every boundary of a running match: a new epoch; true when a thread hit the limit (the line is printed once per match).
// The one log line of a NULL-call end, printed once per match from whichever path sees it first: the boundary, a commit the gate stopped, or a rollback it stopped
// (the last two return into the session update, before the next boundary).
void nullcall_say()
{
    if (!g_nc_said) {
        g_nc_said = true;
        const DWORD ht = g_nc_host_tid.load(); uint32_t gt = 0; char nm[64] = "(not a guest thread)";
        for (uint32_t t = 1; t < 65; t++) { uint64_t o[5] = {}; char n2[64] = {}; if (ps3_ppu_thread_view(t, o, n2) && (DWORD)o[0] == ht) { gt = t; std::snprintf(nm, sizeof nm, "%s", n2); break; } }
        std::fprintf(stderr, "[net] NULL-call loop: guest tid %u \"%s\" (host tid %lu) made %u NULL indirect calls within one tick (target 0x%08X, r3=0x%08X, at tick %u, %u bad-target calls skipped): the game state is broken, the match ends now (JSP_NET_NULLCALL_GUARD=0 turns this off)\n",
                     gt, nm, (unsigned long)ht, jrg::kNullCallsPerTick, g_nc_target.load(), g_nc_r3.load(), g.done_now, g_nc_bad.load());
    }
}
bool nullcall_tick()
{
    g_nc_epoch.fetch_add(1, std::memory_order_relaxed);
    if (!g_nc_storm.load()) return false;
    nullcall_say();
    return true;
}

// FIX (JSP_NET_LOADER_WAIT, on by default in a rollback match; compared between the PCs as TickMode::LoaderWait): the file loader thread (guest
// "sp_file_server_load_thread") is in no other boundary barrier. A loader job that spans a tick boundary finishes on the PC's timing, so its result lands on different
// ticks on the two PCs (a desync at the camera, after "loader still busy" on both PCs), and a rollback found it inside a job that the restored memory had not yet given
// it. At the top of the boundary (before the session iteration, where a tick is saved or a rollback restored) the game waits IN PLACE (Sleep(1), poll, the stop checks)
// until the loader sits in its idle wait (lr 0x0052E658) with no job posted AND the file threads and SPU jobs are idle, in the same pass (boundary_wait). There is never a
// frame without a tick because of the loader: a render-only frame flips and moves the vblank count (see the hold below). At jrg::loader_limit_ms (3 s at most, 1.5 s under
// the match's grace) the match ends through the failure path, the end line naming the loader's call site; there is no run-anyway or off switch after misses. A failed
// session, a closing window or the cancel key stops the wait. Whether a loader job can wait for something only the held main thread provides (the game's loader state
// machine is stepped by the main thread) is NOT ruled out (no lift source here); the end line shows where the loader stood if that happens.
extern "C" int ps3_ppu_thread_regs(uint32_t tid, uint64_t* io, int set);   // patch 7916: io[0..17] = r14..r31, io[18] lr, io[19] ctr, io[20] cr, io[21] r1
double g_grace_ms = 5000.0;   // the match's grace time (the disconnect timeout, start_session): the loader wait stays under it
bool g_ld_on = false; uint32_t g_ld_tid = 0; jrg::LoaderGate g_ld; 
uint64_t g_ld_word_unknown = 0, g_ld_posted = 0;   // DIAGNOSTIC: looks at the idle site without a readable job word; looks that found a job posted in the idle wait
uint32_t g_ld_last_lr = 0, g_ld_last_kind = 0, g_ld_last_word = 0; bool g_ld_last_alive = false, g_ld_last_known = false;   // the latest look (the end line names it)
const char* const kLoaderName = "sp_file_server_load_thread";
bool loader_wait_on() { static const bool v = [] { char b[8] = {}; return jpsm::read_tick_mode(TickMode::LoaderWait, jsp_setting_get("JSP_NET_LOADER_WAIT", b, sizeof b) && b[0] ? b : nullptr) != 0; }(); return v; }
uint32_t loader_find()
{
    static char nm[65][64];
    return jrg::find_thread([](uint32_t t) -> const char* { uint64_t o[5] = {}; nm[t][0] = 0; return ps3_ppu_thread_view(t, o, nm[t]) ? nm[t] : nullptr; }, kLoaderName);
}
// The loader (or its id) can change during a match: looked up again whenever the remembered id is gone or no longer has the loader's name (jrg::thread_needs_lookup).
void loader_recheck()
{
    uint64_t o[5] = {}; char nm[64] = {}; const bool have = g_ld_tid && ps3_ppu_thread_view(g_ld_tid, o, nm);
    if (!jrg::thread_needs_lookup(g_ld_tid, have ? nm : nullptr, kLoaderName)) return;
    const uint32_t t = loader_find();
    if (t != g_ld_tid) { g_ld.relooks++; std::fprintf(stderr, "[net] loader thread: guest tid %u -> %u (%s) at tick %u\n", g_ld_tid, t, t ? "found again" : "none now, nothing to wait for", g.done_now); }
    g_ld_tid = t;
}
void loader_start()
{
    g_ld_on = false; g_ld_tid = 0; g_ld = jrg::LoaderGate(); g_ld_word_unknown = g_ld_posted = 0;
    g_ld_last_lr = g_ld_last_kind = g_ld_last_word = 0; g_ld_last_alive = g_ld_last_known = false;
    if (!loader_wait_on() || g.bench) return;
    g_ld_on = true; g_ld_tid = loader_find();
    std::fprintf(stderr, "[net] loader boundary wait (on; JSP_NET_LOADER_WAIT=0 turns it off): %s\n", g_ld_tid ? ("guest tid " + std::to_string(g_ld_tid)).c_str() : "the loader thread was not found yet, looked up again at every wait");
}
bool loader_idle_once()
{
    if (!g_ld_tid) return true;   // no loader thread: nothing to wait for
    static uint32_t kind[65], id[65], obj[65], lr[65]; static uint8_t alive[65], unrel[65]; uint32_t ov = 0, ub = 0;
    ps3_hle_thread_census(kind, id, obj, lr, alive, unrel, &ov, &ub);
    // the exact test (jrg::loader_idle_exact): the job word [r24 + 0x34] of a loader in its idle wait (r24 = io[10]: io[0..17] = r14..r31, patch 7916)
    bool known = false; uint32_t word = 0; const bool at_idle = alive[g_ld_tid] && kind[g_ld_tid] != 0 && lr[g_ld_tid] == jrg::kLoaderIdleLr;
    if (at_idle) {
        uint64_t io[22] = {};
        if (ps3_ppu_thread_regs(g_ld_tid, io, 0)) {
            const uint32_t obj24 = (uint32_t)io[10];
            if (obj24 >= 0x10000u && guest_word_readable(obj24 + jrg::kLoaderJobWord)) { word = vm_read32(obj24 + jrg::kLoaderJobWord); known = true; }
        }
    }
    if (at_idle && !known) g_ld_word_unknown++;   // only a look at the idle site that could not read the word (busy looks never read it)
    if (known && word) g_ld_posted++;
    g_ld_last_alive = alive[g_ld_tid] != 0; g_ld_last_kind = kind[g_ld_tid]; g_ld_last_lr = lr[g_ld_tid]; g_ld_last_known = known; g_ld_last_word = word;
    return jrg::loader_idle_exact(alive[g_ld_tid] != 0, kind[g_ld_tid], lr[g_ld_tid], known, word);
}
// Two idle looks in a row (the second after a yield).
bool loader_idle_pair() { if (!loader_idle_once()) return false; YieldProcessor(); return loader_idle_once(); }
void loader_end()
{
    if (!g_ld_on) return;
    std::fprintf(stderr, "[net] loader boundary waits: %llu, %llu passes, %llu failed, stopped (session failed / quitting / cancel) %llu, thread looked up again %llu; max %.1f ms; job posted in the idle wait %llu looks, job word unreadable at the idle site %llu looks\n",
                 (unsigned long long)g_ld.waits, (unsigned long long)g_ld.passes, (unsigned long long)g_ld.failed, (unsigned long long)g_ld.stopped, (unsigned long long)g_ld.relooks,
                 g_ld.longest_ms, (unsigned long long)g_ld_posted, (unsigned long long)g_ld_word_unknown);
    if (g_ld.longest_ms > 250.0) std::fprintf(stderr, "[net] boundary wait: the longest was %.0f ms (over 250 ms; the limit is %.0f ms); a slow disk can do this, a hang ends the match at the limit\n", g_ld.longest_ms, jrg::loader_limit_ms(g_grace_ms));
    g_ld_on = false; g_ld_tid = 0;
}
// DIAGNOSTIC (JSP_NET_PAGE_DUMP=N, test runs only): every N session ticks of a CONFIRMED tick (a save of a final frame, hash_only), a fingerprint of every committed
// 4 KB guest page below 0x40000000 is appended to pagedump-<host|join>.bin in the run folder: u32 tick, u32 count, then count x (u32 page index, u64 hash).
// Comparing two copies' files (tools: build/bench/pagediff.py) names the first pages that stop matching, long before the checksum's parts show it.
void page_dump(uint32_t tick)
{
    static const uint32_t every = [] { char b[16] = {}; return jsp_setting_get("JSP_NET_PAGE_DUMP", b, sizeof b) ? (uint32_t)std::strtoul(b, nullptr, 10) : 0u; }();
    if (!every || g.bench || (tick - g.base) % every) return;
    static FILE* f = nullptr;
    if (!f) f = std::fopen(g.host ? "pagedump-host.bin" : "pagedump-join.bin", "wb");
    if (!f) return;
    std::vector<uint32_t> idx; std::vector<uint64_t> hs;
    for (uint64_t a = 0x10000; a < 0x40000000ull;) {
        MEMORY_BASIC_INFORMATION mi{};
        if (!VirtualQuery(vm_base + a, &mi, sizeof mi)) break;
        const uint64_t rb = (uint64_t)((uint8_t*)mi.BaseAddress - vm_base), re = rb + mi.RegionSize;
        if (mi.State == MEM_COMMIT && !(mi.Protect & (PAGE_NOACCESS | PAGE_GUARD))) {
            for (uint64_t p = (rb < a ? a : rb) & ~0xFFFull; p < re && p < 0x40000000ull; p += 0x1000) {
                const uint64_t* w = (const uint64_t*)(vm_base + p); uint64_t h = 0x9E3779B97F4A7C15ull;
                for (int i = 0; i < 512; i++) h = (h ^ w[i]) * 0x100000001B3ull + (h >> 29);
                idx.push_back((uint32_t)(p >> 12)); hs.push_back(h);
            }
        }
        a = re;
    }
    const uint32_t hdr[2] = {tick - g.base, (uint32_t)idx.size()};
    std::fwrite(hdr, 4, 2, f);
    for (size_t i = 0; i < idx.size(); i++) { std::fwrite(&idx[i], 4, 1, f); std::fwrite(&hs[i], 8, 1, f); }
    std::fflush(f);
}   // FIX (hold at the boundary while no tick may run): totals for the end line
void log(const char* what, const std::string& s) { std::fprintf(stderr, "[net] %s%s%s\n", what, s.empty() ? "" : ": ", s.c_str()); }
std::string take_text() { std::lock_guard<std::mutex> lk(g.txt_mu); return g.fail_text; }
void set_text(const std::string& t) { std::lock_guard<std::mutex> lk(g.txt_mu); g.fail_text = t; }
// ENHANCEMENT (replays, opt-in: JSP_ROLLBACK_RECORD=1 in play_settings.txt): the session records the confirmed inputs and the checksum of every confirmed tick
// (GekkoNet's replay format). The user data names what a playback must reproduce: "JSPR", format 1, the build word (version and gameplay mods), the base tick,
// the slots, then every agreed setting of the match manifest. Saved when the match ends to JSP_ROLLBACK_RECORD_DIR, else the folder "replays" under the game's
// working folder (next to play_stderr.txt): rollback-<local date>-<time>-<build>-<host|join>.gkrp. The fight start itself (characters, stage, seed) is not in it
// yet: a playback inside the game is a later step (docs/ROLLBACK.md, replays).
std::vector<uint8_t> replay_user_data(const jpsm::Values& vals)
{
    std::vector<uint8_t> b = {'J', 'S', 'P', 'R', 1};
    auto put32 = [&](uint32_t x) { for (int i = 0; i < 4; i++) b.push_back((uint8_t)(x >> (8 * i))); };
    put32(build_id()); put32(g.done_now);
    // players, first local slot, role: 0 join, 1 host, 2 the one-machine rollback bench (no match plan: one player, slot 0)
    if (g.bench) { b.push_back(1); b.push_back(0); b.push_back(2); }
    else { b.push_back(g.plan.total_players); b.push_back(g.plan.local_first); b.push_back(g.host ? 1 : 0); }
    put32((uint32_t)vals.v.size());
    for (uint32_t x : vals.v) put32(x);
    return b;
}
// final = the match ended (logged, never written again); otherwise a periodic copy (the rollback bench writes one every 10 s, so a run that is ended by
// closing the game keeps its replay). One file per match: the name is fixed at the first write.
std::string g_replay_path;
void save_replay(bool final = true)
{
    if (!g.record || !g.started_ms) return;
    if (final) g.record = false;   // once per match
    std::vector<uint8_t> bytes;
    if (!g.sess.recording(bytes)) { if (final) log("replay", "nothing recorded"); return; }
    if (g_replay_path.empty()) {
        char dir[260] = {};
        if (!jsp_setting_get("JSP_ROLLBACK_RECORD_DIR", dir, sizeof dir) || !dir[0]) std::snprintf(dir, sizeof dir, "replays");
        CreateDirectoryA(dir, nullptr);   // fails harmlessly when it exists
        SYSTEMTIME t; GetLocalTime(&t);
        char path[400];
        std::snprintf(path, sizeof path, "%s\\%s-%04u%02u%02u-%02u%02u%02u-%08x-%s.gkrp", dir, g.bench ? "bench" : "rollback", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond,
                      build_id(), g.bench ? "local" : g.host ? "host" : "join");
        g_replay_path = path;
    }
    FILE* f = std::fopen(g_replay_path.c_str(), "wb");
    const bool ok = f && std::fwrite(bytes.data(), 1, bytes.size(), f) == bytes.size();
    if (f) std::fclose(f);
    if (final || !ok) log(ok ? "replay saved" : "replay NOT saved", g_replay_path + " (" + std::to_string(bytes.size()) + " bytes)");
    if (final) g_replay_path.clear();
}

// ENHANCEMENT (per-match state): the per-match state back to what a fresh process has, so another session can start in this process (a runtime lobby or a
// rematch, neither in this build). Main thread; the audio / clock / sound-server locks are already ended (end_with runs their end functions first). The GekkoNet session itself
// is stopped separately (kLingerMs, boundary / conn_close / the next start), so the other PC can still confirm the last ticks.
void reset_match()
{
    g.glue.reset();   // holds references to sess and stepper; a new one is made at the next start
    g.base = 0; g.fight_seen = false; g.hud_mark = g.hud_tick = 0; g.hud_seen = 0; g.hud_seen_set = false;
    g.skip_sim = g.skip_pad = g.was_replaying = false; g.cancel_since = 0;
    g.last_run_ms = g.started_ms = 0; g.settings_shown_ms = 0;
    g.bv = jpnb::Values(); g.badge_every = jpnb::Every(); g.status_every = jpnb::Every();
    g.record = false; g.match_winner = 0; ko_clear();
    g_ad = jpdr::State();   // ENHANCEMENT (adaptive input delay): per match
    g_ts_peak_us = 0; g_ts_peak_ms = 0;   // FIX (depth trigger vs a slow peer): per match
    g_audio_waits = g_audio_timeouts = 0; g_audio_wait_ms = 0;
    g_hold_ms = 0; g_holds = g_hold_renders = 0;
    g_regs_saved = g_regs_restored = g_regs_skipped = 0; g_regs_skip_lines = 0; g_regs_hold_fail = g_regs_raced = 0;
    if (g_regs) for (int i = 0; i < kRegRing; i++) { g_regs[i].tick = 0xFFFFFFFFu; g_regs[i].mask = 0; }   // tick numbers repeat in the next fight
    g_ko_track = 0;   // the offline game as before (set again by start_session)
    // The fight that ended is forgotten: the next fight anchors again from done = 0 (without this a second fight never anchors and done stays where it was),
    // so a re-armed session waits for the NEW fight's anchor (ts.done >= 1) and its first HUD draw (hud_seen above).
    jsp_fight_hash_reset_fight();
}

// The match is over (session failure, Cancel, disconnect, End match): the local settings come back (handshake end_match / match_ended), the pad hook goes, the fight runs on locally.
// ENHANCEMENT (per-match state): the link (socket, rendezvous, handshake objects, pump thread) stays open and the per-match state is reset (reset_match), so a new
// session can start in this process; the GekkoNet session lingers kLingerMs (boundary stops it).
void end_with(const std::string& text, bool quiet = false)
{
    audio_lock_end();
    jsp_stepper_lockstep(0);
    cri_lock_end();
    guest_clock_end();
    nullcall_end();
    loader_end();   // its end line (only when it ran)
    save_replay();   // before the stepper is torn down; the session object still holds the recording after a failure
    if (g.glue) std::fprintf(stderr, "[net] saves %llu, of which without a snapshot (final frame) %llu\n", (unsigned long long)g.glue->commits(), (unsigned long long)g.glue->skipped());
    if (g.glue) std::fputs(g.glue->arrival_summary().c_str(), stderr);   // DIAGNOSTIC: how fast predicted frames became final
    if (g.bench && g.started_ms) bench_line("total", g.bs_total, (double)(GetTickCount64() - g.started_ms) / 1000.0);
    jsp_snapshot_ext_set_idle_hook(nullptr);   // the gate must not call into a finished session
    jsp_snapshot_ext_guard_summary();
    if (g.started_ms) log_status();   // the session ran: its last status line
    badge(""); fight_status_hide();
    set_text(text); g.phase = Phase::Ended; g.skip_sim = g.skip_pad = false;
    if (g.was_replaying || g.stepper.replaying()) jsp_stepper_replay(0, g.done_now);   // an end during a replay: gate, clock and flag off
    g.was_replaying = false;
    jsp_stepper_abort();
    jsp_stepper_net_disable();
    jsp_snapshot_ext_session_end();   // FIX (same-link rematch, run native-rm1): the snapshot ring of this session goes; the next match baselines afresh at its tick 1
    { std::lock_guard<std::mutex> lk(g.pump.mutex()); if (g.host && g.mh) g.mh->end_match(); else if (!g.host && g.mc) g.mc->match_ended(); }
    log("ended", text);
    if (quiet) set_text(""); else show(text);   // quiet: the rendezvous texts are on the main menu's notice (jsp_net_notice); the message line stays empty so it does not clear that layer
    g.ended_ms = GetTickCount64();   // ENHANCEMENT (session linger): the session is stopped kLingerMs from now (boundary)
    reset_match();
}
// After a local failure the peer is told WHY by a handshake Cancel (Gekko's disconnect alone would show it only 'Opponent disconnected'). The peer waits a moment for it.
void send_failure_cancel()
{
    std::lock_guard<std::mutex> lk(g.pump.mutex());
    if (g.host && g.mh) g.mh->cancel(jpsm::Reason::SessionFailed); else if (!g.host && g.mc) g.mc->abort(jpsm::Reason::SessionFailed);
}
// A local audio failure (the lock did not start, or a part of a tick was not mixed in time): the peer is told why, the session aborts and the match ends.
void end_on_audio_error(const char* why)
{
    send_failure_cancel();
    g.sess.abort(why);
    end_with(why);
}
// A boundary wait that cannot be confirmed (the loader barrier): same failure path as an audio failure, named for what it is.
void end_on_barrier_error(const char* why)
{
    end_on_audio_error(why);
}
bool m2_cancelled_within(int ms, std::string* text)
{
    for (int waited = 0;; waited += 20) {
        { std::lock_guard<std::mutex> lk(g.pump.mutex());
          if (g.plan_ready) {
              const jpsm::State st = g.host ? g.mh->state() : g.mc->state();
              if (jpsm::terminal(st) && st != jpsm::State::Ended) {
                  *text = "match cancelled: " + (g.host ? g.mh->reason_text() : g.mc->reason_text());
                  return true;
              }
          } }
        if (waited >= ms) return false;
        Sleep(20);
    }
}
extern "C" int jsp_mods_copy_mismatch(void);   // jsp_mods.cpp: 1 = a gameplay archive copy opened after start differs from the planned copy
void pump_fail(const std::string& t);
// True (and the session ends with the start-up refusal's text) when the mod set no longer runs as listed. Pump thread only.
bool mods_refuse_now()
{
    const char* why = jmods::rollback_gate(jsp_mods_copy_mismatch() != 0);
    if (!why) return false;
    std::fprintf(stderr, "[net] rollback refused: %s: off\n", why);
    pump_fail(std::string("rollback refused: ") + why);
    return true;
}
void pump_fail(const std::string& t, bool quiet)
{
    log("settings layer / rendezvous ended", t);
    if (!quiet && g.rrz && !g.plan_ready) g_rdv.ended();   // ended before the games met by another path (a mods refusal, the startup-evidence wait): no "waiting" band is left behind
    { std::lock_guard<std::mutex> lk(g.txt_mu); if (!g.m2_ended.load()) { g.m2_text = t; g.m2_quiet = quiet; } }
    g.m2_ended = true;   // the main thread acts on it (boundary)
}
void pump_fail(const std::string& t) { pump_fail(t, false); }

uint64_t random_session_id()
{
    uint64_t r = 0;
    try { std::random_device rd; r = ((uint64_t)rd() << 32) | rd(); } catch (...) {}
    r ^= now_ms() * 0x9e3779b97f4a7c15ull;
    return r ? r : 1;
}

// ---- the pump thread: rendezvous, handshake objects, handshake driving (everything under the pump mutex) ----------------------------------------------------------
// True once nothing more is driven: no connection, or the match ended (settings refusal or failure). An ended match still repeats the Cancel of its
// handshake object, on either role, until the bounded repeats are used up (jpsm::pump_ended_match).
bool pump_match_stopped(uint64_t t)
{
    if (g.phase.load() == Phase::Off) return true;
    const bool ended = g.m2_ended.load();
    jpsm::pump_ended_match(ended, g.mh.get(), t);
    return jpsm::pump_ended_match(ended, g.mc.get(), t);
}
void pump_tick(uint64_t t)
{
    if (pump_match_stopped(t)) return;
    // FIX (a stalled match must end on both PCs with its reason): the keepalive worker ended the session on the frame clock's failure (jsp_host_abort.h) but only
    // disconnected; tell the peer why at once (handshake Cancel, SessionFailed). This tick runs under the pump mutex (M2Pump), so the handshake objects are called
    // directly, not through the main thread's helper (which takes that mutex). Sent once per match (stall_told: the boundary's own end does not send again).
    const bool stall_run = g.phase.load() == Phase::Running && !g.bench;   // the session is asked only in a running, non-bench match
    if (stall_run && jsr::stall_cancel_due(true, false, g.sess.failed(), jsp_stepper_lockstep_failed() != 0, g.stall_told.load()) &&
        g.plan_ready && !g.stall_told.exchange(true)) {
        std::fprintf(stderr, "[net] the frame clock failed and the session ended on it: the pump thread tells the other PC (handshake Cancel)\n");
        if (g.host && g.mh) g.mh->cancel(jpsm::Reason::SessionFailed); else if (!g.host && g.mc) g.mc->abort(jpsm::Reason::SessionFailed);
    }
    if (g.rp) g.rp->pump();   // re-psn: from the very first tick, BEFORE the startup-evidence wait (up to 240 s): the server drops a client that does not poll for 90 s (heartbeat inside psnr_poll); this thread is the only one that calls the psnr client
    if (!g.evidence_ready.load()) {   // the handshake belongs after boot: Startup-field evidence (renderer pipe state, installed render60 mode) must exist when a proposal is checked
        uint64_t& first = g.ev_first; uint64_t& next = g.ev_next;   // per connection (conn_close resets them)
        if (!first) first = t;
        if (!jpss::reader_startup().available) {
            if (t >= next) { next = t + 5000; std::fprintf(stderr, "[net] waiting for startup evidence (render60 mode=%d, pipe state=%d, %llu s)\n", render60_mode(), rsx_d3d12_pipe_effective_state(), (unsigned long long)((t - first) / 1000)); }
            // Cases where it can never arrive: another render60 mode is installed (no canonical choice), or the renderer's pipe witness stays unavailable past a generous bound.
            if (render60_mode() != 0) pump_fail(std::string(jpsm::explain(jpsm::Reason::NoStartupEvidence)) + " (render60 mode is on: rollback needs it off)");
            else if (t - first > 240000) pump_fail(std::string(jpsm::explain(jpsm::Reason::NoStartupEvidence)) + " (the renderer pipe state never became available)");
            return;
        }
        g.evidence_ready = true; log("startup evidence available", "starting the rendezvous");
    }
    g.hub->pump();   // channels keep retransmitting / acknowledging after the plan too
    {   // one line every 5 s: where a failed run stopped
        uint64_t& next = g.wait_next;
        if (t >= next) {
            next = t + (g.phase.load() == Phase::Running ? 30000 : 5000);   // dense before the session starts, sparse after
            std::fprintf(stderr, "[net] waiting: phase=%d plan=%d m2=%d m2_started=%d m2_ended=%d sent=%llu recv=%llu dropped=%llu unknown_tag=%llu send_fail=%llu (err %d) hub_ignored=%llu rz_rejected=%llu\n",
                         (int)g.phase.load(), (int)g.plan_ready, g.plan_ready ? (int)(g.host ? g.mh->state() : g.mc->state()) : -1, (int)g.m2_started.load(), (int)g.m2_ended.load(),
                         (unsigned long long)g.mux.sent, (unsigned long long)g.mux.received, (unsigned long long)g.mux.dropped, (unsigned long long)g.mux.unknown_tag,
                         (unsigned long long)g.mux.send_fail, g.mux.last_send_err, (unsigned long long)g.hub->ignored, (unsigned long long)rz_rejected());
        }
    }
    if (g.m2_ended.load()) return;
    {   // every state change of the handshake, both roles
        int& last = g.hs_last;
        const int cur = g.plan_ready ? (int)(g.host ? g.mh->state() : g.mc->state()) : -1;
        if (cur != last) { last = cur; std::fprintf(stderr, "[net] handshake state -> %d (%s)\n", cur, g.host ? "host" : "client"); }
    }
    if (!g.plan_ready) {
        // ENHANCEMENT (mods, D40): a gameplay archive copy that was first opened after start and differs (jsp_mods.cpp) means this process
        // no longer runs the set its build word names: no rendezvous and no Hello from then on. A session already past its Hello is not ended here.
        if (mods_refuse_now()) return;
        const int r = g.rz->poll();
        if (r < 0) {
            if (g.rrz && !g.rrz->notice1().empty()) { g_rdv.failed(g.rrz->notice1(), g.rrz->notice2()); pump_fail("rendezvous failed: " + g.rz->error(), true); }   // on the menu notice
            else pump_fail("rendezvous failed: " + g.rz->error());
            return;
        }
        if (r == 0) return;
        if (g.rrz) g_rdv.met();   // met: the waiting notice goes
        g.plan = g.rz->plan();
        g.link->set_peer(g.host ? 1 : 0, g.plan.remotes[0].ep);
        if (mods_refuse_now()) return;   // the same check right before the Hello (begin / join send it)
        if (g.host) {
            g.mh.reset(new jpsm::Host(*g.link, g.ev, g.caps, 0));
            if (g.mh->begin(g.plan.session_id, 0b11, g.plan.session_id ^ 0x5eedull, t) != jpsm::Reason::None) { pump_fail("settings handshake: cannot begin"); return; }
        } else {
            g.mc.reset(new jpsm::Client(*g.link, g.ev, g.caps, 1));
            if (g.mc->join(g.plan.session_id, 0, t) != jpsm::Reason::None) { pump_fail("settings handshake: cannot join"); return; }
        }
        g.plan_ready = true;
        log("rendezvous", to_string(g.plan.remotes[0].ep) + (g.rrz ? std::string(" via re-psn, path ") + path_name(g.rrz->path()) + ", room " + std::to_string((unsigned long long)g.rrz->room_id()) : std::string()));
        if (g.rrz) g.path_line = g.rrz->path() == Path::Relay ? std::string("Rollback on: connected through the server") : std::string("Rollback on: ") + path_name(g.rrz->path()) + " connection";   // FIX (player wording): no "re-psn" jargon on screen
        g.path_kind = !g.rrz ? 1 : g.rrz->path() == Path::Direct ? 1 : g.rrz->path() == Path::Relay ? 2 : 0;   // direct IP is always direct
        return;
    }
    // The handshake keeps ticking for the whole match (keep-alives, Start retransmits, Cancel handling); after handover() it only stops its own silence checks.
    if (g.host) {
        g.mh->tick(t);
        jpsm::State st = g.mh->state();
        if (st == jpsm::State::Open && (g.mh->hellos() & 0b10) && g.propose_tries < 20) {
            // The shared graphics profile, not the host's own Model detail / Object draw distance / Shadow range (Caps accepts only the
            // shared value for those); PIPE and render60 as the renderer started (startup evidence is ready here, above).
            jpsm::Values v = jpsm::host_proposal(g.ev.local_values(), g.reader);
            v.v[static_cast<size_t>(jpsm::Id::Rollback)] = 1;
            const jpsm::Reason r = g.mh->propose(v, t);
            g.propose_tries++;
            if (r != jpsm::Reason::None && r != jpsm::Reason::TickModeMismatch) {
                const jpsm::Id bad = g.mh->bad_id();   // Host::bad_id names the field of a capability / range refusal (ev.fail_id() is only for install failures)
                log("propose refused", std::string(jpsm::explain(r)) + " (field " + jpsm::rule(bad).name + ")");
                if (r != jpsm::Reason::NotReady || g.propose_tries >= 20) {   // only NotReady can change by waiting; every other refusal is deterministic: no retry
                    g.mh->cancel(r);   // the client gets a handshake Cancel with this reason and ends at once with its text
                    pump_fail(r == jpsm::Reason::CheatActive
                                  ? jpsm::cheat_text(jpsm::Where::Here, bad)
                                  : std::string("host settings refused: ") + jpsm::explain(r));
                    return;
                }
            }
            st = g.mh->state();
        }
        if (st == jpsm::State::Ready) g.mh->start(0);
        if (jpsm::terminal(st) && st != jpsm::State::Ended) {
            const auto where = jpsm::cheat_where_host(g.mh->bad_peer(), g.mh->host_slot());
            pump_fail(g.mh->reason() == jpsm::Reason::CheatActive
                          ? jpsm::cheat_text(where, g.mh->bad_id())
                          : "match cancelled: " + g.mh->reason_text());
        }
        if (st == jpsm::State::Started) g.m2_started = true;
    } else {
        g.mc->tick(t);
        const jpsm::State st = g.mc->state();
        if (jpsm::terminal(st) && st != jpsm::State::Ended) {
            const bool cancelled = st == jpsm::State::Cancelled;
            if (g.mc->reason() == jpsm::Reason::CheatActive) {
                pump_fail(jpsm::cheat_text(jpsm::cheat_where_client(cancelled, 2), g.mc->bad_id()));
            } else {
                std::string why = g.mc->reason_text();
                if (!cancelled && g.mc->reason() != jpsm::Reason::SchemaMismatch)
                    why += std::string(" (field ") + jpsm::rule(g.mc->bad_id()).name + ")";
                pump_fail("match cancelled: " + why);
            }
        }
        if (st == jpsm::State::Started) g.m2_started = true;
    }
}

// ---- the game side of the glue ----------------------------------------------------------------------------------------------------------------------------
class GameGlue : public IGlueGame {
public:
    uint32_t done() override { return g.done_now; }
    bool commit(uint32_t tick, uint32_t* hash, uint32_t* token) override
    {
        const int64_t t0 = g.bench ? qpc_now() : 0;
        const int r = jsp_snapshot_ext_commit(tick, g.ctx, hash);
        if (g.bench) g.bs.save.add(qpc_ms(t0, qpc_now()));
        if (r == 0 && g_nc_storm.load()) { nullcall_say(); log("snapshot commit stopped", kNullCallEnd); g.sess.abort(kNullCallEnd); return false; }   // the gate stopped on a NULL-call loop
        if (r == 0) { log("snapshot commit failed", std::to_string(tick)); return false; }
        if (r == 2) { log("snapshot layout changed", "older rollback targets are gone: ending the session"); return false; }
        const uint32_t raw = *hash;
        if (raw == 0) { log("no per-tick hash (the fight hash tap gave 0): the session cannot check state", std::to_string(tick)); return false; }   // raw 0 is never mixed or hidden
        if (jsp_snapshot_ext_rsx_write_hazard()) { log("RSX wrote into guest memory with a commit pending (JSP_NET_RSX_WRITE_GUARD=0 turns the guard off)", std::to_string(tick)); return false; }
        if (jsp_snapshot_ext_pool_evicted() != 0) { log("snapshot ring pool too short: an entry was evicted early", std::to_string(tick)); return false; }
        *hash = raw ^ ((tick - g.base) * 2654435761u);   // the session-relative tick number is part of the checksum (the base is each PC's own tick count at the session start)
        if (*hash == 0) *hash = 1;
        *token = ++serial_;
        regs_save(tick);
        if ((int)(tick - g.base) - 1 < g.sess.final_frame()) page_dump(tick);   // DIAGNOSTIC (JSP_NET_PAGE_DUMP): only a confirmed tick (its save frame is final)
        ko_record(tick);   // FIX (a missed KO): every save, predicted or not (ko_scan ends the match once the tick is confirmed)
        if (!g.bench && tick_log()) std::fprintf(stderr, "[net] commit tick=%u hash=%08x raw=%08x\n", tick, *hash, raw);   // a two-instance test compares the LAST commit line per tick across the two peers (the bench: no per-tick lines, they would be timed)
        return true;
    }
    // ENHANCEMENT (rollback latency, JSP_ROLLBACK_SKIP_FINAL): a save GekkoNet can never load again: the same checksum as commit(), no snapshot (no freeze, no copy).
    bool hash_only(uint32_t tick, uint32_t* hash) override
    {
        const uint32_t raw = jsp_snapshot_ext_hash(tick);
        if (raw == 0) return false;   // no hash for this tick: the full commit runs (and reports it)
        *hash = raw ^ ((tick - g.base) * 2654435761u);
        if (*hash == 0) *hash = 1;
        regs_save(tick);
        page_dump(tick);   // DIAGNOSTIC (JSP_NET_PAGE_DUMP): a confirmed tick
        ko_record(tick);
        if (!g.bench && tick_log()) std::fprintf(stderr, "[net] commit tick=%u hash=%08x raw=%08x final-no-snapshot\n", tick, *hash, raw);
        return true;
    }
    bool rollback(uint32_t tick) override
    {
        // A rollback to the tick just completed restores nothing the simulation did: it would only undo what background threads (the file loader, decoders)
        // wrote since that tick's save, while their host-side state (file offsets, signalled events) moves on, and a loading screen then never finishes
        // (the depth-1 bench stalled before every fight). Kept as it is, at no cost.
        if (tick == g.done_now) return true;
        const int64_t t0 = g.bench ? qpc_now() : 0;
        const int rr = jsp_snapshot_ext_rollback(g.done_now, tick, g.ctx);
        const bool ok = rr == 1;
        if (g.bench) g.bs.restore.add(qpc_ms(t0, qpc_now()));
        // Refused before any memory was touched (a helper thread is still away from where the save saw it): this fight ends in order, the snapshot is not failed,
        // so the room and the link go on (the other PCs are told by the failure Cancel and re-arm, as after any failure on another player)
        if (rr == 3 && !g_nc_storm.load()) {
            std::fprintf(stderr, "[net] rollback to tick %u (session tick %u, %u deep) refused: a game helper thread was busy; nothing was restored, this fight ends, the room stays\n",
                         tick, tick - g.base, g.done_now - tick);
            g.sess.abort("rollback refused (a game helper thread was busy at the restore; nothing was restored)");
            return false;
        }
        if (!ok && g_nc_storm.load()) { nullcall_say(); log("snapshot rollback stopped", kNullCallEnd); g.sess.abort(kNullCallEnd); return false; }   // 0 or 3: the gate stopped (not a failure of the snapshot)
        if (!ok) { log("snapshot rollback failed", std::to_string(tick)); return false; }
        jpnb::note_rollback(g.bv, (int64_t)g.done_now - (int64_t)tick);
        adapt_note_rollback((int64_t)g.done_now - (int64_t)tick);   // ENHANCEMENT (adaptive input delay, rule 2): the depth trigger
        fs_after_restore();   // the restored CRI events count as posted until each file thread checked its flag again
        // the audio goes back with the tick (the mix thread is idle here). FIX (audio rewind dropped blocks): the save of tick T is taken at the boundary BEFORE that boundary raises
        // the audio to blocks_at(T), so the snapshot holds the guest's audio at blocks_at(T - 1): rewinding to blocks_at(T) dropped 6-7 blocks per rollback
        // (voices ended later on the copy with more rollbacks). The boundary that follows mixes them again.
        if (g_ps3_audio_lock_target >= 0) ps3_audio_lock_rewind(tick > g.base ? audio_blocks_at(tick - 1) : 0);
        g_ko.drop_after(tick);   // FIX (a missed KO): those ticks run again; their re-saves record them anew
        const uint32_t regs_skips = regs_restore(tick);   // FIX (helper thread registers): back to what they held at that save   // the audio goes back with the tick (the mix thread is idle here)   // the ticks gone back and run again (status badge and status line)
        // the memory is already at `tick`: the end (stepper replay off, the local continuation) must see that tick
        if (regs_skips && regs_skip_fail_on()) { g.done_now = tick; g.sess.abort("helper thread registers could not be written back after a rollback (JSP_NET_REGS_SKIP_FAIL=1)"); return false; }
        g.done_now = tick;
        if (!g.bench && tick_log()) std::fprintf(stderr, "[net] rollback to tick=%u (longest game-thread stretch without a session call since the last rollback: %u ms, keepalive polls so far: %llu)\n", tick, g.sess.take_max_gap_ms(), (unsigned long long)g.sess.keepalive_polls());
        return true;
    }
    void local_pad(uint8_t, uint8_t wire[8]) override
    {
        uint8_t canon[8];
        if (!jsp_stepper_local_pad(0, canon)) { jsi::Pad n; n.connected = true; const auto b = n.pack(); for (int i = 0; i < 8; i++) canon[i] = b[i]; }
        if (!g.feed.empty()) {   // replay-driven bench: the recorded fight's input of this update
            if (g.feed_i < g.feed.size()) { for (int i = 0; i < 8; i++) canon[i] = g.feed[g.feed_i][i]; g.feed_i++; }
            else { jsi::Pad n; n.connected = true; const auto b = n.pack(); for (int i = 0; i < 8; i++) canon[i] = b[i];
                   if (!g.feed_end_said) { g.feed_end_said = true; std::fprintf(stderr, "[net] rollback bench: the recorded inputs ended at update %zu\n", g.feed_i); } }
        }
        // ENHANCEMENT (rollback, A/B, off by default): JSP_NET_STICK_DEADZONE=N (0..64) sends a stick within N of centre as centred, and
        // JSP_NET_STICK_LEVELS=L (2..128) rounds each axis's deflection to L steps over the full range. The value sent is what both PCs simulate, so nothing has to
        // agree; it removes the mispredictions of stick jitter. Measured on the inputs of one recorded fight: 954 input changes, 731 with
        // dead zone 24 and 4 levels, 782 with 8 levels; the dead zone alone 901. Not a default until a fight confirms the game ignores the dropped precision.
        { static const int dz = [] { char b[16] = {}; const int v = jsp_setting_get("JSP_NET_STICK_DEADZONE", b, sizeof b) ? std::atoi(b) : 0; return v < 0 ? 0 : v > 64 ? 64 : v; }();
          static const int lv = [] { char b[16] = {}; const int v = jsp_setting_get("JSP_NET_STICK_LEVELS", b, sizeof b) ? std::atoi(b) : 0; return v < 2 ? 0 : v > 128 ? 128 : v; }();
          for (int i = 2; i <= 5 && (dz || lv); i++) {
              int d = (int)canon[i] - 128;
              if (d > -dz && d < dz) d = 0;
              else if (lv) { const int step = 256 / lv; d = (d >= 0 ? d + step / 2 : d - step / 2) / step * step; }
              canon[i] = (uint8_t)(d + 128 < 0 ? 0 : d + 128 > 255 ? 255 : d + 128);
          } }
        // TEST (A/B, JSP_NET_LOAD_NEUTRAL=1): until the fight HUD is drawn, the input sent is the neutral pad (no rollback before the fight). Not usable as is:
        // the first pre-fight step (task count 0x0B) waits for a press; with neutral input a two-copy match stayed there 4,700 ticks (0 desyncs, 30 ticks/s).
        { static const bool ln = [] { char b[8] = {}; return jsp_setting_get("JSP_NET_LOAD_NEUTRAL", b, sizeof b) && b[0] == '1'; }();
          if (ln && !g.fight_seen && !g.bench) { jsi::Pad n; n.connected = true; const auto b = n.pack(); for (int i = 0; i < 8; i++) canon[i] = b[i]; } }
        pad_pack_to_wire(canon, wire);   // the device is physical port 0 on every machine; the table slot it feeds is the plan's local slot
    }
private:
    // ENHANCEMENT (online match end): the guest memory now holds a CONFIRMED tick's state (both PCs simulated it with the same inputs), so the KO counters read
    // here agree on both: the first confirmed tick with a winner ends the match (boundary, end_match_over). The counters are guest heap words and roll back
    // with the snapshot, so a predicted KO that a rollback undoes is never seen here. Time-up: the round result object (jsp_fight_end_state), also guest heap.
    // FIX (a missed KO): recorded on every save (the guest memory holds that tick's state, predicted or confirmed); ko_scan decides once the tick is final.
    static void ko_record(uint32_t tick)
    {
        // not before this session saw the fight HUD drawn: jsp_game.cpp finds the KO counters at that draw, and until then the addresses may still name the
        // previous fight's (freed) objects. ASSUMPTION: the HUD draw re-finds them for every fight.
        if (g.bench || g.match_winner || !g.fight_seen) return;
        int w = jsp_fight_ko_winner();
        if (w <= 0) { const int e = jsp_fight_end_state(); if (e > 0) w = e; }   // 1 / 2: the game's judge named the winner; 3: time up, winner not written yet
        g_ko.record(tick, w);
    }
    uint32_t serial_ = 100;
} g_game_glue;
// FIX (a missed KO): the earliest recorded winner whose tick is confirmed (its save frame is below GekkoNet's final frame, the test confirmed() used) ends the
// match: both PCs confirm the same ticks with the same inputs, so they end on the same tick whichever of them saved it while predicted. Main thread (boundary).
void ko_scan()
{
    if (g.bench || g.match_winner) return;
    const int ff = g.sess.final_frame();
    if (ff < 0) return;
    uint32_t best = 0;
    const int bw = g_ko.earliest_covered(g.base, ff, &best);
    if (!bw) return;
    g.match_winner = bw;
    std::fprintf(stderr, "[net] match over at confirmed tick %u (session-relative): %s\n", best - g.base, bw == 1 ? "red wins" : bw == 2 ? "blue wins" : "time up");
}
// FIX (review of PR 248): the result a disconnect may keep, only one covered by the live confirmation watermark (jkr::disconnect_result). A predicted
// KO / time-up above it ends the match as a disconnect, as a disconnect without any recorded result. Main thread (boundary, the Disconnected event).
int ko_after_disconnect()
{
    g_ko_live.lost();
    uint32_t at = 0, any_at = 0;
    const int w = jkr::disconnect_result(g_ko, g.base, g_ko_live, &at);
    const int any = g_ko.earliest_any(&any_at);
    if (w) std::fprintf(stderr, "[net] the opponent left after a confirmed result at tick %u (session-relative; live confirmed up to frame %d)\n", at - g.base, g_ko_live.ff);
    else if (any) std::fprintf(stderr, "[net] the opponent left; %d predicted result(s) from tick %u (session-relative) are above the live confirmed frame %d: ignored, a disconnect\n",
                               g_ko.uncovered(g.base, g_ko_live.ff), any_at - g.base, g_ko_live.ff);
    return w;
}
std::string match_over_text(int w) { return jkr::match_over_text(w); }

// WORKAROUND TO REPLACE (a bound, not a cause): the commit gate waits for the frame pipeline threads to reach their park points; a slow frame (a cold pipeline build took 4.4 s on a client and
// 14 s on a host in two-copy tests) keeps them away. The session network is polled while the gate waits (idle hook); every other long stretch on the game thread (a replayed
// frame, flips, vblank acks, a pipeline build before the boundary) is NOT covered by the hook: NetSession's keepalive thread polls whenever the game thread has not (GekkoNet's Poll
// sends the 250-500 ms health ping the peer's disconnect timer counts). This constant is only the point where a gate that never clears is declared hung. Warm pipeline caches shorten the frames.
constexpr unsigned kGateBudgetMs = 15000;

// ENHANCEMENT (replay-driven tests): JSP_ROLLBACK_INPUTS=<csv> feeds this copy's local player from a recorded fight, one row per session update
// ("tick,buttons,lx,ly,rx,ry[,connected]"; lines not starting with a digit are skipped; load_feed). JSP_ROLLBACK_INPUTS_SKIP=N starts N rows in, so two
// copies fed from one recording do not press alike. Bench and two-copy test runs only, and only with JSP_ROLLBACK_ALLOW_DEBUG=1; the pad is not read.
// DIAGNOSTIC (JSP_NET_TASK_WATCH=1, local test only): a hardware write watchpoint (DR0) on the game's task count 0x0094DEC4, set on every thread of the
// process when a session starts. Each write logs the writing thread, the new count, the tick and the host call stack as jsp+0xRVA frames (the recompiled
// functions func_XXXXXXXX, symbolized afterwards with llvm-nm), i.e. the guest call chain that added or removed a task.
} // namespace
#include <tlhelp32.h>
extern uint8_t* vm_base;
namespace {
std::atomic<uint32_t> g_wp_tick{0};
struct WpHit { uint32_t tid, tick, count, nf; uint64_t fr[24]; };
uint32_t g_wp_addr[4] = {0, 0, 0, 0}; uint64_t g_wp_last[4] = {0, 0, 0, 0};
WpHit g_wp_ring[256]; std::atomic<uint32_t> g_wp_w{0}; uint32_t g_wp_r = 0;
// No formatting, lock or allocation here: a rollback writes the word while the other threads are frozen (one may hold the stdio lock); printed by task_watch_flush.
LONG CALLBACK task_watch_veh(EXCEPTION_POINTERS* ep)
{
    if (ep->ExceptionRecord->ExceptionCode != EXCEPTION_SINGLE_STEP || !(ep->ContextRecord->Dr6 & 0xF)) return EXCEPTION_CONTINUE_SEARCH;
    const int which = (ep->ContextRecord->Dr6 & 1) ? 0 : (ep->ContextRecord->Dr6 & 2) ? 1 : (ep->ContextRecord->Dr6 & 4) ? 2 : 3;
    ep->ContextRecord->Dr6 = 0;
    if (g.stepper.replaying()) return EXCEPTION_CONTINUE_EXECUTION;   // restores and re-runs: not the question
    if (g_wp_addr[which]) {   // camera watch: only a change of the watched 8 bytes, and at most 48 records
        const uint64_t v = vm_read64(g_wp_addr[which]);
        if (v == g_wp_last[which]) return EXCEPTION_CONTINUE_EXECUTION;
        g_wp_last[which] = v;
        if (g_wp_w.load() >= 48) return EXCEPTION_CONTINUE_EXECUTION;
    }
    const uint32_t i = g_wp_w.fetch_add(1);
    if (i - g_wp_r >= 256) return EXCEPTION_CONTINUE_EXECUTION;
    WpHit& h = g_wp_ring[i & 255];
    const uint64_t base = (uint64_t)GetModuleHandleA(nullptr);
    h.tid = GetCurrentThreadId(); h.tick = g_wp_tick.load(); h.count = (uint32_t)which; h.nf = 0;
    CONTEXT cx = *ep->ContextRecord;   // walk the WRITER's stack (x64 unwind data), not the handler's
    for (int f = 0; f < 24 && cx.Rip; f++) {
        h.fr[h.nf++] = cx.Rip - base;
        DWORD64 ib = 0; PRUNTIME_FUNCTION rf = RtlLookupFunctionEntry(cx.Rip, &ib, nullptr);
        if (!rf) { cx.Rip = *(DWORD64*)cx.Rsp; cx.Rsp += 8; continue; }   // leaf function
        void* hd = nullptr; DWORD64 est = 0;
        RtlVirtualUnwind(UNW_FLAG_NHANDLER, ib, cx.Rip, rf, &cx, &hd, &est, nullptr);
    }
    return EXCEPTION_CONTINUE_EXECUTION;
}
void task_watch_flush()   // boundary, main thread, nothing frozen
{
    const uint32_t w = g_wp_w.load();
    for (; g_wp_r != w; g_wp_r++) {
        const WpHit& h = g_wp_ring[g_wp_r & 255];
        char line[700]; int n = std::snprintf(line, sizeof line, "[taskwp] thread=%lu main=%d tick=%u dr=%u stack", (unsigned long)h.tid, h.tid == GetCurrentThreadId() ? 1 : 0, h.tick, h.count);
        for (uint32_t f = 0; f < h.nf && n < (int)sizeof line - 24; f++) if (h.fr[f] < 0x10000000ull) n += std::snprintf(line + n, sizeof line - n, " jsp+0x%llx", (unsigned long long)h.fr[f]);
        std::fprintf(stderr, "%s%c", line, 10);
    }
}
DWORD WINAPI task_watch_arm(void*)
{
    const DWORD self = GetCurrentThreadId(), pid = GetCurrentProcessId();
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    if (snap == INVALID_HANDLE_VALUE) return 0;
    THREADENTRY32 te; te.dwSize = sizeof te; int armed = 0;
    for (BOOL ok = Thread32First(snap, &te); ok; ok = Thread32Next(snap, &te)) {
        if (te.th32OwnerProcessID != pid || te.th32ThreadID == self) continue;
        HANDLE h = OpenThread(THREAD_GET_CONTEXT | THREAD_SET_CONTEXT | THREAD_SUSPEND_RESUME, FALSE, te.th32ThreadID);
        if (!h) continue;
        if (SuspendThread(h) != (DWORD)-1) {
            CONTEXT c = {}; c.ContextFlags = CONTEXT_DEBUG_REGISTERS;
            if (GetThreadContext(h, &c)) {
                if (g_wp_addr[0]) {   // camera watch: DR0 = cam+0x10, DR1 = cam+0xF0, 8 bytes each, write
                    c.Dr0 = (DWORD64)(vm_base + g_wp_addr[0]); c.Dr1 = (DWORD64)(vm_base + g_wp_addr[1]);
                    c.Dr7 = (c.Dr7 & ~0xFF000Full) | 1ull | 4ull | (1ull << 16) | (2ull << 18) | (1ull << 20) | (2ull << 22);
                } else {
                    c.Dr0 = (DWORD64)(vm_base + 0x0094DEC4u);
                    c.Dr7 = (c.Dr7 & ~0xF0003ull) | 1ull | (1ull << 16) | (3ull << 18);   // L0, write, 4 bytes
                }
                if (SetThreadContext(h, &c)) armed++;
            }
            ResumeThread(h);
        }
        CloseHandle(h);
    }
    CloseHandle(snap);
    std::fprintf(stderr, "[taskwp] watchpoint on 0x0094DEC4 armed on %d threads\n", armed);
    return 0;
}
extern "C" uint32_t jsp_fight_hash_cam_addr(int i);
// DIAGNOSTIC (JSP_NET_CAM_WATCH=1): 60 ticks after the fight HUD, watch camera 0 (+0x10 and +0xF0) and log the first changes with the writer's stack.
void cam_watch_maybe(uint32_t hud_tick)
{
    static bool done = false;
    char b[8] = {};
    if (done || !(jsp_setting_get("JSP_NET_CAM_WATCH", b, sizeof b) && b[0] == '1') || g.done_now != hud_tick + 60) return;
    const uint32_t c = jsp_fight_hash_cam_addr(0);
    if (!c) return;
    done = true;
    g_wp_addr[0] = c + 0x10; g_wp_addr[1] = c + 0xF0; g_wp_last[0] = vm_read64(c + 0x10); g_wp_last[1] = vm_read64(c + 0xF0);
    AddVectoredExceptionHandler(1, task_watch_veh);
    HANDLE t = CreateThread(nullptr, 0, task_watch_arm, nullptr, 0, nullptr);
    if (t) { WaitForSingleObject(t, 5000); CloseHandle(t); }
    std::fprintf(stderr, "[taskwp] camera watch armed at tick %u on %08X\n", g.done_now, c);
}
void task_watch_start()
{
    char b[8] = {};
    if (!(jsp_setting_get("JSP_NET_TASK_WATCH", b, sizeof b) && b[0] == '1')) return;
    AddVectoredExceptionHandler(1, task_watch_veh);
    HANDLE t = CreateThread(nullptr, 0, task_watch_arm, nullptr, 0, nullptr);
    if (t) { WaitForSingleObject(t, 5000); CloseHandle(t); }
}
// TEST (A/B): JSP_ROLLBACK_START=fight starts a match session at the first fight HUD draw instead of the camera anchor (see boundary()). Not the default: the
// tick count spent loading then differs between the PCs, and per-tick state the checksum does not cover drifts (the CPU opponent acted 1 tick apart, two-copy test).
extern "C" volatile uint32_t g_hud_calls;   // jsp_game.cpp: calls of the fight HUD draw
bool start_at_anchor() { static const bool v = [] { char b[16] = {}; const char* g = gated_get("JSP_ROLLBACK_START", b, sizeof b); return !(g && !std::strcmp(g, "fight")); }(); return v; }
bool sparse_saving_on()
{
    char text[8] = {};
    return jpsm::read_tick_mode(TickMode::SparseSaving, gated_get("JSP_ROLLBACK_LIMITED_SAVING", text, sizeof text));
}
void load_feed()
{
    char fp[400] = {}, sk[16] = {};
    // FIX (review of split PR A): both are gated (jsp_net_debug_gate.h): set on one PC alone, that PC would play the recording while the match goes on.
    if (!g.feed.empty() || !gated_get("JSP_ROLLBACK_INPUTS", fp, sizeof fp)) return;
    const char* sv = gated_get("JSP_ROLLBACK_INPUTS_SKIP", sk, sizeof sk);
    const unsigned skip = sv ? (unsigned)std::strtoul(sv, nullptr, 10) : 0u;
    unsigned row = 0;
    if (FILE* fi = std::fopen(fp, "rb")) {
        char line[256];
        while (std::fgets(line, sizeof line, fi)) {
            if (line[0] < '0' || line[0] > '9') continue;   // "# meta" and the header
            unsigned t = 0, bt = 0, lx = 128, ly = 128, rx = 128, ry = 128, cn = 1;
            if (std::sscanf(line, "%u,%u,%u,%u,%u,%u,%u", &t, &bt, &lx, &ly, &rx, &ry, &cn) < 6) continue;
            if (row++ < skip) continue;
            jsi::Pad pd; pd.buttons = (uint16_t)bt; pd.lx = (uint8_t)lx; pd.ly = (uint8_t)ly; pd.rx = (uint8_t)rx; pd.ry = (uint8_t)ry; pd.connected = cn != 0;
            g.feed.push_back(pd.pack());
        }
        std::fclose(fi);
    }
    std::fprintf(stderr, "[net] TEST: %zu recorded input ticks from %s drive the local player (skipped %u)%s\n", g.feed.size(), fp, skip,
                 g.feed.empty() ? " (NONE: the file is missing or empty; the pad is used)" : "");
}
void start_session(ppu_context* c)
{
    load_feed();   // TEST: a recorded fight drives the local player (JSP_ROLLBACK_INPUTS; nothing without it)
    (void)c;
    jpsm::Values vals;
    { std::lock_guard<std::mutex> lk(g.pump.mutex()); vals = g.host ? g.mh->manifest().values : g.mc->manifest().values; }
    g.base = g.done_now;
    jsp_snapshot_ext_set_budget_ms(kGateBudgetMs);   // gate time between two session updates; the network is polled while the gate waits, so the grace window is not the limit
    jsp_snapshot_ext_set_idle_hook([] { g.sess.poll(); });
    SessionConfig cfg;
    cfg.max_prediction = (uint8_t)kMaxPrediction; cfg.ring_depth = kRingDepth;
    cfg.local_delay.assign(g.plan.local_count, (uint8_t)vals.v[static_cast<size_t>(jpsm::Id::InputDelay)]);          // from the manifest: both peers agree
    g.bv.delay = (int)vals.v[static_cast<size_t>(jpsm::Id::InputDelay)];   // status badge: the match's input delay (the same on both PCs)
    g_grace_ms = (double)vals.v[static_cast<size_t>(jpsm::Id::GraceSeconds)] * 1000.0;   // the loader wait stays under it (jrg::loader_limit_ms)
    cfg.disconnect_timeout_ms = vals.v[static_cast<size_t>(jpsm::Id::GraceSeconds)] * 1000u;                          // the grace window = the disconnect timeout
    cfg.limited_saving = g.caps.tick_modes[TickMode::SparseSaving];
    if (cfg.limited_saving) std::fprintf(stderr, "[net] TEST: sparse saving on (JSP_ROLLBACK_LIMITED_SAVING=1)\n");
    { char rb[16] = {}; g.record = jsp_setting_get("JSP_ROLLBACK_RECORD", rb, sizeof rb) && rb[0] && rb[0] != '0'; }   // ENHANCEMENT (replays): see save_replay
    if (g.record) { cfg.record = true; cfg.record_user_data = replay_user_data(vals); }
    std::string why;
    g.sess.stop(); g.ended_ms = 0;   // ENHANCEMENT (session linger): a previous match's lingering session goes (no-op for the first match)
    {   // FIX (review of PR 248): 3 vs 3 is refused (jsp_net_team_rule.h: its in-fight hooks are not rollback-safe); an unreadable team size goes on, logged
        const jptr::Teams tm = jptr::classify([](uint32_t ea) { return vm_read32(ea); });
        if (tm == jptr::Teams::ThreeVsThree) why = jptr::kRefusal;
        else if (tm == jptr::Teams::Unknown) std::fprintf(stderr, "[net] team size: the battle world is not readable at the session start; assumed 2 vs 2\n");
    }
    if (why.empty()) {
        if (!jsp_snapshot_ext_active()) why = "the snapshot ring is not active (JSP_SNAPSHOT_EXT/WW did not start)";
        else if (!g.sess.start(g.mux, g.plan, cfg)) why = "session refused: " + g.sess.error();
    }
    if (!why.empty()) {   // a refusal becomes a handshake Cancel with a reason, so the other side learns why (and the layer is removed on both)
        { std::lock_guard<std::mutex> lk(g.pump.mutex()); if (g.host) g.mh->cancel(jpsm::Reason::SessionRefused); else g.mc->abort(jpsm::Reason::SessionRefused); }
        end_with(std::string("Rollback session could not start: ") + why);   // (the handshake Cancel above already told the other side)
        return;
    }
    // TEST ONLY (two copies on one PC): JSP_NET_LINK="delay_ms,jitter_ms,loss_permille" impairs every datagram this copy sends from here on (the plan
    // exchange before it is not impaired), so a loopback match sees a real link's latency. Unset: nothing changes. Logged, so a run says it was impaired.
    char lb[64] = {};
    if (const char* le = gated_get("JSP_NET_LINK", lb, sizeof lb); le && *le) {
        LinkModel lm; unsigned d = 0, j = 0, l = 0;
        std::sscanf(le, "%u,%u,%u", &d, &j, &l);
        lm.delay_ms = d; lm.jitter_ms = j; lm.loss_permille = l > 1000 ? 1000 : l; lm.seed = g.host ? 11 : 12;
        g.mux.set_link_model(lm);
        std::fprintf(stderr, "[net] TEST link impairment on this copy's sends: delay %u ms + jitter 0..%u ms, loss %u per mille\n", d, j, lm.loss_permille);
    }
    g.stepper.begin(g.done_now, kRingDepth);
    g.stepper.table().set_mask((1u << g.plan.total_players) - 1);
    jsp_stepper_net_enable(&g.stepper.table());
    g.glue.reset(new Glue(g.sess, g.stepper, g_game_glue));
    {   // ENHANCEMENT (rollback latency, JSP_ROLLBACK_SKIP_FINAL=1): saves GekkoNet can never load again take no snapshot (jsp_net_glue.h); each PC decides alone
        char sf[8] = {}; const bool on = jsp_setting_get("JSP_ROLLBACK_SKIP_FINAL", sf, sizeof sf) && sf[0] == '1';
        g.glue->set_skip_final(on);
        if (on) std::fprintf(stderr, "[net] saves of final frames take no snapshot (JSP_ROLLBACK_SKIP_FINAL=1)\n");
    }
    { std::lock_guard<std::mutex> lk(g.pump.mutex()); if (g.host) g.mh->handover(); else g.mc->handover(); }   // the rollback session owns liveness from here
    g.fight_seen = false; g.hud_mark = 0;
    g.stall_told = false;   // FIX (a stalled match must end on both PCs with its reason): the stall's handshake Cancel, per match
    g_ko_track = 1;   // ENHANCEMENT (online match end): the KO counters are found even with the default KO count (jsp_fight_ko_winner, GameGlue::confirmed)
    g.phase = Phase::Running; g.last_run_ms = GetTickCount64(); g.started_ms = g.last_run_ms;
    log("session started", std::string(start_at_anchor() ? "at the camera anchor, " : "at the fight scene, ") + "base tick " + std::to_string(g.done_now) + " slots " + std::to_string(g.plan.local_first) + " of " + std::to_string(g.plan.total_players));
    task_watch_start();   // DIAGNOSTIC (JSP_NET_TASK_WATCH=1)
    if (!audio_lock_start()) {   // FIX (patch 3014): the previous lock's last block, the mixer's acknowledgement and the notify receivers share one 250 ms budget
        end_on_audio_error("Rollback session could not start: audio lock did not become idle");
        return;
    }
    jsp_stepper_lockstep_start(g.sess.host_abort_handle());   // FIX (rollback determinism): 2 vblanks per flip in the live ticks too (jsp_stepper.cpp); the frame clock's failure goes to this session's keepalive worker
    guest_clock_start();
    regs_prime();   // the register hold's settings, read before any hold (also when the sound barrier is off)
    if (const char* why = cri_lock_start()) { end_on_audio_error(why); return; }
    nullcall_start();   // the NULL-call loop guard (JSP_NET_NULLCALL_GUARD)
    loader_start();     // the loader boundary wait (on unless JSP_NET_LOADER_WAIT=0)
    jsp_sound_preload_fight_start();   // FIX (sound-barrier hitches): logs how much of the sound archive is still in RAM, reads the rest again
    show("Connecting to opponent...");
}

// ENHANCEMENT (rollback bench): the first fight tick starts a local stress session instead of a peer session. One local player (slot 0, physical port 0) is fed through
// the table, so the opponent must be the CPU: a second human pad would be read live on a re-run and give a different tick. Same stepper, glue and snapshot ring as a match.
void start_bench()
{
    g.base = g.done_now;
    jsp_snapshot_ext_set_budget_ms(kGateBudgetMs);
    SessionConfig cfg;
    cfg.max_prediction = (uint8_t)kMaxPrediction; cfg.ring_depth = kRingDepth;
    // ENHANCEMENT (replays): JSP_ROLLBACK_RECORD=1 records the bench fight's inputs (no checksums in a stress session), written every 10 s and at the end
    { char rb[16] = {}; g.record = jsp_setting_get("JSP_ROLLBACK_RECORD", rb, sizeof rb) && rb[0] && rb[0] != '0'; }
    if (g.record) { cfg.record = true; cfg.record_copy_every = 30; cfg.record_user_data = replay_user_data(jpsm::defaults()); }
    std::string why;
    g.sess.stop(); g.ended_ms = 0;   // ENHANCEMENT (session linger): no-op for the first run
    if (!jsp_snapshot_ext_active()) why = "the snapshot ring is not active (JSP_SNAPSHOT_EXT/WW did not start)";
    else if (!g.sess.start_stress(1, (uint32_t)g.bench, cfg)) why = "session refused: " + g.sess.error();
    if (!why.empty()) { end_with("Rollback bench could not start: " + why); return; }
    g.plan = g.sess.plan();
    g.stepper.begin(g.done_now, kRingDepth);
    g.stepper.table().set_mask(1u);
    jsp_stepper_net_enable(&g.stepper.table());
    g.glue.reset(new Glue(g.sess, g.stepper, g_game_glue));
    g.phase = Phase::Running; g.last_run_ms = GetTickCount64(); g.started_ms = g.last_run_ms;
    g.bs = State::Bench(); g.bs_total = State::Bench(); g.bs.win_ms = g.started_ms;
    log("bench started", "rolling back " + std::to_string(g.bench) + " ticks on every tick from base tick " + std::to_string(g.done_now) + " (F9 held: end)");
    show("Rollback bench: " + std::to_string(g.bench) + " ticks re-run every tick");
}
// Called at the top of every Running boundary: the time since the previous boundary is the cost of the iteration that just ended, filed by what it ran.
void bench_iteration()
{
    const int64_t now = qpc_now();
    if (g.bs.last_qpc && g.bs.last_kind >= 0) {
        const double ms = qpc_ms(g.bs.last_qpc, now);
        (g.bs.last_kind == 1 ? g.bs.live : g.bs.last_kind == 2 ? g.bs.rerun : g.bs.idle).add(ms);
    }
    g.bs.last_qpc = now;
    const uint64_t t = GetTickCount64();
    if (t - g.bs.win_ms >= 10000) {
        bench_line("window", g.bs, (double)(t - g.bs.win_ms) / 1000.0);
        bench_phase_line(g.bs);
        save_replay(false);   // ENHANCEMENT (replays): the bench is usually ended by closing the game, so keep the file current
        bench_merge(g.bs_total.live, g.bs.live); bench_merge(g.bs_total.rerun, g.bs.rerun); bench_merge(g.bs_total.idle, g.bs.idle);
        bench_merge(g.bs_total.save, g.bs.save); bench_merge(g.bs_total.restore, g.bs.restore);
        g.bs_total.desyncs += g.bs.desyncs; if (g.bs_total.first_desync < 0) g.bs_total.first_desync = g.bs.first_desync;
        const int64_t q = g.bs.last_qpc; const int k = g.bs.last_kind;
        g.bs = State::Bench(); g.bs.win_ms = t; g.bs.last_qpc = q; g.bs.last_kind = k;
    }
}

// The cancel / end-match key is F9 (Esc quits the game: patch 2500). Held for 1.5 s while a match runs; a press while waiting.
bool window_focused() { DWORD pid = 0; GetWindowThreadProcessId(GetForegroundWindow(), &pid); return pid == GetCurrentProcessId(); }
bool cancel_key() { return window_focused() && (GetAsyncKeyState(VK_F9) & 0x8000) != 0; }
void ui_and_cancel()
{
    const Phase ph = g.phase;
    if (ph == Phase::Handshake || ph == Phase::Armed) {
        // FIX (tester video: an F9 tap at fight start cancelled rollback): F9 must be held 1.5 s here too, as in a running match (jpno::cancel_held)
        const bool held = jpno::cancel_held(cancel_key(), GetTickCount64(), g.cancel_since);
        std::lock_guard<std::mutex> lk(g.pump.mutex());
        if (g.host) {
            if (held && g.plan_ready) { std::fprintf(stderr, "[net] F9 held 1.5 s: the player cancelled rollback (host)\n"); g.mh->cancel(); g.phase = Phase::Ended; set_text("Rollback cancelled (F9 held): local settings restored"); show(take_text()); return; }
            if (ph == Phase::Handshake && g.plan_ready) { show("Waiting for client... (hold F9 to cancel)"); return; }   // only until Start
        } else if (g.plan_ready) {
            const auto hw = g.mc->host_wait(now_ms());
            const jpsm::State st = g.mc->state();
            if (held) { std::fprintf(stderr, "[net] F9 held 1.5 s: the player left the rollback session (client)\n"); g.mc->leave(); g.phase = Phase::Ended; set_text("Left the rollback session (F9 held): local settings restored"); show(take_text()); return; }
            if (g.mc->applied() && g.ev.active()) {
                if (!g.settings_shown_ms) g.settings_shown_ms = GetTickCount64();
                if (GetTickCount64() - g.settings_shown_ms < 6000) { show("Settings received: controlled by host"); return; }
            }
            if (hw.waiting && st != jpsm::State::Started) { show("Waiting for host... (" + std::to_string(hw.waited_ms / 1000) + " s, hold F9 to cancel)"); return; }
        }
        if (ph == Phase::Armed) show("");
    }
    if (ph == Phase::Ended) { const std::string t = take_text(); if (!t.empty()) show(t); }
}
// FIX (the saves and restores see an idle machine): everything that must be quiet before the session iteration, which is where a tick is saved or a rollback restored,
// waited for in place. One pass looks at the loader, then runs fs_wait (the sound library's file threads and SPU jobs: the same idle test the sound barrier uses after the
// iteration, which alone left a save of tick T able to catch a file thread still working on what tick T - 1 posted), then looks at the loader again: the tick runs only when
// all of them were idle in the same pass (jrg::barrier_step). The loop ends at jrg::loader_limit_ms; fs_wait's own 500 ms bound ends the match as the other sound waits do.
// Events (a disconnect, a desync, a KO) that arrive meanwhile stay queued in the session and are taken once, right after, by the iteration and the event loop below, as after
// the hold. carried_ms = what the earlier waits of the same boundary and hold already spent (a loader idle for one look and busy again cannot keep the boundary forever: the limit is for the sum). Returns true = go on; false = the match was ended here (or the window is closing) and the boundary returns. *waited_ms = the time spent here.
bool boundary_wait(double carried_ms, double* waited_ms)
{
    if (waited_ms) *waited_ms = 0.0;
    if (g.bench) return true;
    const bool ld = g_ld_on, fs = g_cri_on.load();
    if (!ld && !fs) return true;
    const int64_t t0 = qpc_now(); const double limit = jrg::loader_limit_ms(g_grace_ms);   // the limit counts the time of earlier waits of the same hold (carried_ms)
    bool cleared = false; const char* why = nullptr;
    for (;;) {
        const double waited = jrg::barrier_waited_ms(carried_ms, qpc_ms(t0, qpc_now()));
        const bool cancel = jpno::cancel_held(cancel_key(), GetTickCount64(), g.cancel_since);
        const bool quitting = g_net_quit.load(std::memory_order_relaxed);
        const bool stopped = cancel || jrg::loader_wait_stop(g.sess.failed(), quitting);
        bool a = true, b = true, fs_ok = true;
        if (!stopped) {
            g_ld.passes++;
            if (ld) { loader_recheck(); a = loader_idle_pair(); }
            if (a && fs) fs_ok = fs_wait(jrg::fs_bound_ms(waited, limit));   // never past the limit by another 500 ms
            b = a && fs_ok && (!ld || loader_idle_pair());   // the loader once more, after the file wait
        }
        const jrg::BarrierStep st = !fs_ok ? jrg::BarrierStep::End : jrg::barrier_step(a, b, waited, limit, stopped);
        if (st == jrg::BarrierStep::Wait) {
            if (!cleared) { g_ps3_audio_lock_stretch_us = 0; cleared = true; }   // the stretch of the last update is stale for the whole wait (the next update sets it again)
            Sleep(1); g.sess.poll();
            continue;
        }
        const double ms = qpc_ms(t0, qpc_now()); if (waited_ms) *waited_ms = ms;
        if (cleared || ms > 0.0) g_ld.done(st, ms);
        if (st == jrg::BarrierStep::Go) return true;
        if (st == jrg::BarrierStep::Stop) {
            if (cancel) { g.sess.abort("match ended by the player"); end_with("Match ended"); }
            else if (g.sess.failed()) {
                // the frame clock's failure ended the session on the keepalive worker: the pump thread sends the Cancel once (stall_told), the same end as the boundary's own check below
                if (jsp_stepper_lockstep_failed()) { g.sess.abort("frame clock stalled"); if (!g.stall_told.exchange(true)) send_failure_cancel(); end_with("Match ended: the game stopped taking vblanks"); }
                else { send_failure_cancel(); end_with("Rollback session ended: " + g.sess.failure()); }
            }
            else { g.skip_sim = true; g.skip_pad = true; }   // the window is closing: no tick runs
            return false;
        }
        // the match ends: the file threads did not idle within the sound wait's bound, or the loader did not within the limit
        if (!fs_ok) why = "Rollback session ended: sound file or SPU work did not finish before the tick was saved";
        else {
            static char reason[200];
            const double total = jrg::barrier_waited_ms(carried_ms, ms);
            std::snprintf(reason, sizeof reason, "Rollback session ended: the file loader stayed busy for %.1f s (at 0x%08X)", total / 1000.0, g_ld_last_lr);
            std::fprintf(stderr, "[net] loader barrier: not idle in the same pass after %.0f ms in all (limit %.0f ms) at tick %u; the match ends (its load would land on a different tick on the other PC). Loader tid %u: %s, kind %u, lr 0x%08X, job word %s%08X\n",
                         total, limit, g.done_now, g_ld_tid, g_ld_last_alive ? "alive" : "not alive", g_ld_last_kind, g_ld_last_lr, g_ld_last_known ? "0x" : "unreadable 0x", g_ld_last_word);
            why = reason;
        }
        end_on_barrier_error(why);
        return false;
    }
}

// DIAGNOSTIC (loading, JSP_NET_LOAD_DIAG=1): while the fight loads, one line per boundary: the tick, the game's task count and the HLE marker of threads 10-17
// (the CRI servers and its polling thread: kind 0 = running guest code, else the HLE call it is inside and the call site). Racy reads, log only.
extern "C" void ps3_hle_thread_census(uint32_t* kind, uint32_t* id, uint32_t* obj, uint32_t* lr, uint8_t* alive, uint8_t* unreliable, uint32_t* overflows, uint32_t* unbalanced);
void load_diag()
{
    static const bool on = [] { char b[8] = {}; return jsp_setting_get("JSP_NET_LOAD_DIAG", b, sizeof b) && b[0] == '1'; }();
    if (!on) return;
    static uint32_t kind[65], id[65], obj[65], lr[65]; static uint8_t alive[65], unrel[65]; uint32_t ov = 0, ub = 0;
    ps3_hle_thread_census(kind, id, obj, lr, alive, unrel, &ov, &ub);
    char line[600]; int n = std::snprintf(line, sizeof line, "[load] tick=%u tasks=%02x rep=%d", g.done_now, vm_read32(0x0094DEC4u), g.stepper.replaying() ? 1 : 0);
    for (int t = 4; t <= 20 && n < (int)sizeof line - 40; t++)
        if (alive[t]) n += std::snprintf(line + n, sizeof line - n, " %d:%x:%x", t, kind[t], lr[t]);
    std::fprintf(stderr, "%s\n", line);
}
// Boundaries in a row without a fight HUD draw (g_hud_calls unchanged): the fight scene is not on screen. Main thread.
uint32_t g_hud_last = 0, g_hud_idle = 0;
constexpr uint32_t kHudIdleFrames = 45;   // about 1.5 s: never (re)open a link or let a re-armed match anchor while a fight is drawn
constexpr uint64_t kSyncDeadlineMs = 45000;   // FIX (a peer that never reaches the fight): the session must synchronize this long after it started on this PC
// ---- the boundary: BeginFrame entry, once per main-loop iteration ------------------------------------------------------------------------------------------------
// DIAGNOSTIC (re-run stalls, jsp_stepper.cpp): the game's frame-pacing vblank counter *(*(TOC - 0x4A80)) (func_006507DC waits until it is >= N, then zeroes
// it). The TOC is r2 at BeginFrame. Read by the frame clock thread for a log line only (a racy read of guest memory); -1 = not known yet.
std::atomic<uint32_t> g_toc{0};
extern "C" int32_t jsp_net_vblank_counter(void)
{
    const uint32_t toc = g_toc.load(std::memory_order_relaxed);
    if (toc < 0x10000u) return -1;
    const uint32_t p = vm_read32(toc - 0x4A80u);
    return (p >= 0x10000u && p < 0xC0000000u) ? (int32_t)vm_read32(p) : -1;
}
struct MainStage { MainStage() { g_jsp_main_stage = 1; } ~MainStage() { g_jsp_main_stage = 0; } };   // 1 = in the boundary; 0 = back in guest code
void boundary(ppu_context* c)
{
    g_toc.store((uint32_t)c->gpr[2], std::memory_order_relaxed);
    const MainStage stage_mark;
    { const uint32_t hc = g_hud_calls; if (hc != g_hud_last) { g_hud_last = hc; g_hud_idle = 0; } else if (g_hud_idle < 0x7FFFFFFFu) g_hud_idle++; }
    JspTickState ts; jsp_fight_hash_get_state(&ts);
    g.ctx = c; g.done_now = ts.done;
    g_wp_tick.store(ts.done);
    g_vc_reads = 0;   // FIX (game clock): the reads of the tick about to run start at its time
    task_watch_flush();
    if (g.fight_seen && g.phase == Phase::Running) cam_watch_maybe(g.hud_tick);
    Phase ph = g.phase;
    if (g.ended_ms && GetTickCount64() - g.ended_ms > kLingerMs) { g.sess.stop(); g.ended_ms = 0; }   // ENHANCEMENT (session linger): the ended match's session goes after its linger
    if (ph == Phase::Off) return;
    if (g.m2_ended.load() && ph != Phase::Ended) {   // a Cancel / failure of the settings layer while waiting, armed or in the match: the match ends on this side too
        std::string t; bool quiet = false; { std::lock_guard<std::mutex> lk(g.txt_mu); t = g.m2_text; quiet = g.m2_quiet; }
        if (ph == Phase::Running) g.sess.abort("settings layer ended: " + t);
        end_with(t, quiet); return;
    }
    if (ph == Phase::Handshake && g.m2_started.load()) { g.phase = Phase::Armed; ph = Phase::Armed; log("phase", "armed (settings agreed, waiting for the first fight tick)"); }
    // done >= 1 already implies the camera anchor (g_done counts only after it is set; the hash tap needs the cameras), so tick `done` has a raw hash. ts.anc_set is the PRESS anchor and is never set here.
    // FIX (pre-fight loading desync): a match session starts at the first boundary after the game drew the fight HUD (func_00085CEC, counted by the guest
    // call, not timed), not at the camera anchor. While the fight loads, the game adds a task (count at 0x0094DEC4) when a file read finishes, which is timed
    // by the host: two PCs added the 0x0E -> 0x0F task on different ticks (two-copy tests, every desync seen). The hashed state does not change from tick to
    // tick while loading, so the tick count spent loading does not matter, and the checksum's tick number is session-relative. (The task count is no scene
    // id: it stayed at 0x0D through a whole fight in one test.) JSP_ROLLBACK_START=anchor: the old start (A/B). The bench keeps the anchor start.
    if (ph == Phase::Armed && ts.done >= 1 && !g.bench && !start_at_anchor()) {
        uint32_t& seen = g.hud_seen; bool& seen_set = g.hud_seen_set;   // ENHANCEMENT (per-match state): per match (reset_match), so a second session waits for its own fight's HUD
        const uint32_t n = g_hud_calls;
        const bool drawn = seen_set && n != seen;
        seen = n; seen_set = true;
        if (!drawn) { ui_and_cancel(); return; }
    }
    if (ph == Phase::Armed && ts.done >= 1) { if (g.bench) start_bench(); else start_session(c); ph = g.phase; if (ph != Phase::Running) return; }
    else if (ph != Phase::Running) { ui_and_cancel(); return; }
    if (g.bench) bench_iteration();
    if (!g.fight_seen) {   // FIX (loading): the first fight HUD draw since the session started
        const uint32_t n = g_hud_calls;
        if (g.hud_mark == 0) g.hud_mark = n + 1;   // (+1: 0 means unset)
        else if (n + 1 != g.hud_mark) { g.fight_seen = true; g.hud_tick = g.done_now; std::fprintf(stderr, "[net] fight HUD drawn: loading is over (tick %u)\n", g.done_now); }
        load_diag();
    }
    if (jpno::cancel_held(cancel_key(), GetTickCount64(), g.cancel_since)) { g.sess.abort("match ended by the player"); end_with("Match ended"); return; }   // End match: F9 held 1.5 s
    if (g.path_until && GetTickCount64() > g.path_until) { g.path_until = 0; if (g.shown == g.path_line) show(""); }   // never blanks a later message (a reconnect or an end line)
    // a guest thread loops on NULL calls (the guest state is broken): end now, the other PCs are told why (the gate gave up on it already)
    if (nullcall_tick()) { g.sess.abort(kNullCallEnd); send_failure_cancel(); end_with(std::string("Match ended: ") + kNullCallEnd); return; }
    double carried = 0; if (!boundary_wait(0.0, &carried)) return;   // the saves / restores of this iteration see an idle loader, idle file threads and no SPU job in flight (waited for in place, never a frame without a tick)
    const uint64_t u0 = g.glue->updates();
    jsx::Op op = g.glue->iteration(true);   // update is called whenever the stepper has nothing queued (skipping it for pacing stalled both peers in a two-copy test)
    // FIX (time sync, smoothness audit cause 4): GekkoNet's frames-ahead slowdown was a Sleep here, swallowed by the lockstep clock's 33.3 ms hold, so the
    // peer that ran ahead never slowed down (it predicted every tick, saved a snapshot every tick and took every rollback). In a match it now stretches the
    // next lockstep period instead: (frames ahead - 0.5) ms per tick, only on the peer that is ahead (jpdr::timesync_stretch_us: beyond 1.5 frames ahead each further frame adds
    // JSP_TIMESYNC_GAIN_US, up to JSP_TIMESYNC_MAX_US a tick, so a PC that runs at 20 ticks/s can be followed; the clock's cap is the same constant). Timing only: the vblanks per flip and
    // the inputs do not change, so determinism is untouched. Without the lockstep clock (the bench) the old proportional sleep stays.
    uint32_t audio_stretch_us = 0;   // FIX (choppy fight audio): the stretch the lockstep clock took for the next period, for the audio output (0: none, the bench, clock off)
    if (g.glue->updates() != u0) {
        jsp_snapshot_ext_budget_reset();
        adapt_settings();   // the time-sync switches (read once)
        const float ahead = g.bench ? 0.f : g.sess.frames_ahead();
        const uint32_t us = jpdr::timesync_stretch_us(ahead, g_ts_gain_us, g_ts_max_us);   // FIX (time sync can't follow a slow PC): jsp_net_delay_rule.h
        uint32_t applied = 0;   // what the lockstep clock takes of it (0 without the clock: the bench sleeps instead)
        const bool clocked = !g.bench && jsp_stepper_lockstep_stretch_us(us, &applied);
        { const uint64_t tn = GetTickCount64(); if (applied >= g_ts_peak_us || tn - g_ts_peak_ms > 1000) { g_ts_peak_us = applied; g_ts_peak_ms = tn; } }   // FIX (depth trigger vs a slow peer): the applied stretch
        if (g_test_slow_ms > 0) Sleep((DWORD)g_test_slow_ms);   // TEST (JSP_TEST_SLOW_MS, gated): this copy plays a slow PC (two-copy runs only; default 0)
        if (!clocked) { if (const uint32_t ms = g.sess.pace_sleep_ms(33)) Sleep(ms); }
        else audio_stretch_us = jpdr::audio_stretch_us(applied);   // what the output can play (patch 3008 caps its feed-forward at 8 %)
    }
    else g.sess.poll();   // replay / regrant / stall iterations: the network is still serviced
    g_ps3_audio_lock_stretch_us = (int)audio_stretch_us;
    // FIX (rollback determinism: a render-only frame flipped): an iteration where no tick may run still ran the game's frame outside the simulation phases and flipped, and every
    // flip is 2 vblanks the game counts; how many such iterations a PC has depends on its timing. While the session is synchronized, the main thread now waits
    // here (polling, asking the session again every millisecond) for up to 400 ms before a render-only frame is let through (below the 500 ms idle vblank).
    if (op.kind != jsx::OpKind::Run && g.sess.synced() && !g.bench) {
        g_jsp_main_stage = 2;   // DIAGNOSTIC: the hold for a tick (the replay clock is still on here after a replay's last tick)
        const int64_t h0 = qpc_now();
        double barrier_ms = 0;   // waited for the loader and file threads in place: no render-only frame comes of it
        while (op.kind != jsx::OpKind::Run && qpc_ms(h0, qpc_now()) - barrier_ms < 400.0 && !g.sess.failed()) {
            Sleep(1); g.sess.poll();
            { double w = 0; if (!boundary_wait(carried, &w)) return; barrier_ms += w; carried += w; }   // as before the first iteration; the time spent there is not part of the 400 ms
            const uint64_t u1 = g.glue->updates();
            op = g.glue->iteration(true);
            if (g.glue->updates() != u1) jsp_snapshot_ext_budget_reset();
        }
        g_hold_ms += qpc_ms(h0, qpc_now()) - barrier_ms; g_holds++; if (op.kind != jsx::OpKind::Run) g_hold_renders++;
        g_jsp_main_stage = 5;
    }
    int events_ff = -1;   // FIX (review of PR 248): GekkoNet's final frame read with the events, under the session lock (the live watermark below)
    std::vector<SessionEvent> evs = g.sess.take_events(&events_ff);
    // a Desync in the same batch as a Disconnected (the PC that found the split leaves right after it) is handled first, so this PC names it
    jrg::desync_first(evs, [](const SessionEvent& x) { return x.kind == SessionEventKind::Desync; });
    for (const SessionEvent& e : evs) {
        switch (e.kind) {
        case SessionEventKind::Started: log("gekko session synchronized", ""); if (!g.path_line.empty()) { show(g.path_line); g.path_until = GetTickCount64() + 6000; } else show(""); break;
        case SessionEventKind::Disconnected:   // GekkoNet fires it after the disconnect timeout = the grace window: the match is over
            { std::string why; if (m2_cancelled_within(300, &why)) { g.sess.abort(why); end_with(why); return; } }   // the peer's handshake Cancel (a local failure there) names the reason
            // FIX (a missed KO): a KO was already recorded here: the other PC ended its match on it and its session went; this is a normal end, not a failure.
            // FIX (review of PR 248): only a result the live confirmation watermark covers; a predicted one is not a completed match (ko_after_disconnect).
            if (const int w = ko_after_disconnect()) { g.sess.abort("match over (the opponent ended on the KO)"); std::fprintf(stderr, "[net] match over, not a disconnect\n"); end_with(jkr::disconnect_end_text(w), true); return; }
            g.sess.abort("opponent disconnected"); end_with(jkr::disconnect_end_text(0)); return;
        case SessionEventKind::Desync:   // includes a base-tick mismatch: the per-tick hash carries the tick number
            if (g.bench) {   // ENHANCEMENT (rollback bench): a re-run tick differed from its first run (non-determinism the snapshot misses): counted, logged, the bench goes on
                if (g.bs.first_desync < 0) g.bs.first_desync = e.tick;
                if (g.bs.desyncs++ < 20) std::fprintf(stderr, "[bench] RE-RUN DIFFERS at tick %d (session-relative; base %u): first run %08x, re-run %08x\n", e.tick, g.base, e.remote_hash, e.local_hash);
                break;
            }
            std::fprintf(stderr, "[net] DESYNC at tick %u (stepper tick numbering, session-relative; add the base %u): local=%08x remote=%08x\n", (unsigned)e.tick, g.base, e.local_hash, e.remote_hash);
            if (e.tick <= 3) std::fprintf(stderr, "[net] base mismatch suspected: the desync is at the first compared ticks; the two peers probably armed at different ticks (local base %u; the base is part of the per-tick hash, it is not exchanged)\n", g.base);
            // GekkoNet queues this PC's checksum of the compared frame in the same update that found the split and sends it at the next poll. The abort below
            // leaves the session (gekko_disconnect_actor), which marks every peer disconnected BEFORE it flushes, and a disconnected peer gets no broadcast
            // (backend.cpp SendDataToAll): the checksum would never leave. One poll first sends it to every peer while they are still connected, so each of them
            // finds the same split and logs DESYNC with both hashes (instead of "Connection lost").
            g.sess.poll();
            g.sess.abort("desync detected"); end_with("Desync detected: match ended"); return;
        default: break;
        }
    }
    // FIX (frame clock stall): the lockstep clock gave up on the guest (no vblank taken for 60 s); end_with's jsp_stepper_lockstep(0) clears the flag.
    // FIX (review of PR 248): checked before the session failure, because the session's keepalive worker may have ended the session on it already (the host
    // abort request, jsp_host_abort.h: the peer saw the disconnect there); the handshake Cancel names the reason to the peer once this boundary runs.
    if (jsp_stepper_lockstep_failed()) { g.sess.abort("frame clock stalled"); if (!g.stall_told.exchange(true)) send_failure_cancel(); end_with("Match ended: the game stopped taking vblanks"); return; }
    if (g.sess.failed()) { send_failure_cancel(); end_with("Rollback session ended: " + g.sess.failure()); return; }
    // FIX (a peer that never reaches the fight): handover() switched the handshake's silence checks off, so a peer that never reaches its fight left this PC on "Connecting to
    // opponent..." for good. GekkoNet's own disconnect timer only runs once the session is synchronized; until then this deadline ends the match.
    if (!g.bench && g.started_ms && !g.sess.synced() && GetTickCount64() - g.started_ms > kSyncDeadlineMs) {
        std::fprintf(stderr, "[net] the opponent's game did not join the fight within %u s of this one (no session sync)\n", (unsigned)(kSyncDeadlineMs / 1000));
        send_failure_cancel(); g.sess.abort("no session sync"); end_with("Opponent did not reach the fight: match ended"); return;
    }
    // ENHANCEMENT (online match end): a confirmed tick had a KO winner (GameGlue::confirmed). Ended quietly (no UI yet: the post-game menu is a later step) and
    // with NO abort: the GekkoNet session lingers kLingerMs and its keepalive thread keeps answering, so the other PC confirms the same tick and ends the same way
    // instead of seeing a disconnect. Without this end the boundary would wait for ticks forever once the fight scene goes and done stops.
    // FIX (review of PR 248): no Disconnected among this boundary's events (it returned above), so GekkoNet's final frame here is confirmed by every peer's
    // real inputs: the live watermark a later disconnect may end on (a disconnect fills the gone peer's slots with neutral input INSIDE an update, and
    // that update's Disconnected event is always taken before this line). The frame is the one read with the events under the session lock
    // (take_events(&ff)): a keepalive poll that queues a disconnect after them cannot move it.
    if (!g.bench) g_ko_live.live(events_ff);
    ko_scan();   // FIX (a missed KO): the earliest confirmed tick among the recorded winners
    if (g.match_winner > 0) { end_with(match_over_text(g.match_winner), true); return; }
    const uint64_t now = GetTickCount64();
    if (g.bench) g.bs.last_kind = op.kind != jsx::OpKind::Run ? 0 : op.replay ? 2 : 1;   // what this iteration runs (bench_iteration files its time at the next boundary)
    if (op.kind == jsx::OpKind::Run) {
        g.skip_sim = false; g.skip_pad = op.regrant;
        if (!op.regrant) g.last_run_ms = now;
        if (g.shown.rfind("Reconnecting", 0) == 0) show("");
    } else {
        g.skip_sim = true; g.skip_pad = true;   // no tick may run: skip phases 1, 2 and the pad poll (a render-only iteration) and keep presenting
        if (g.sess.synced() && now - g.last_run_ms > 1000)
            show("Reconnecting... " + std::to_string((now - g.last_run_ms) / 1000) + " s (F9 held: end match)");
    }
    if (op.kind == jsx::OpKind::Run && !op.regrant) {   // FIX (tick-locked audio, sound server lock): the audio of every tick before this one, taken, a server cycle after each part
        if (const char* why = audio_cri_tick(op.replay)) { end_on_audio_error(why); return; }
    }
    g_jsp_main_stage = 5;
    if (op.kind == jsx::OpKind::Run && op.replay && !op.regrant) jsp_stepper_rerun_tick(op.tick, (!g.bench && tick_log()) ? 1 : 0);   // DIAGNOSTIC (re-run stalls)
    const bool rep = g.stepper.replaying();
    if (g.was_replaying && !rep) jsp_stepper_replay(0, g.done_now);   // the replay's last tick is done: fast clock and effect gate off
    g.was_replaying = rep;
    if (g.badge_every.due(now, jpnb::kRefreshMs)) {   // the status badge: at most four times a second; drawn again if another layer user closed the layer
        g.bv.path = path_word();
        if (g.badge_on) { const std::string b = jpnb::text(g.bv); if (b != g.badge_shown || !jsp_overlay_active()) { g.badge_shown = b; redraw(); } }
    }
    if (jsp_fight_status_update && jsp_fight_status_update(session_ping_ms, g.bench ? 0 : 1, now)) redraw();   // the UI module's badge (its own refresh gate)
    if (g.status_every.due(now, jpnb::kLogMs) && now - g.started_ms >= 1000) {
        log_status();
    }
    if (!g.bench) adapt_delay(now);   // not at the session's first iteration: the line at the end covers a short one
}

// ---- hooks ------------------------------------------------------------------------------------------------------------------------------------------------
typedef void (*fn_t)(ppu_context*);
enum Ev { E_BEGIN, E_P1, E_P2, E_PAD };
struct Ent { uint32_t addr; Ev ev; const char* name; };
constexpr Ent k_ents[] = { {0x00642C3C, E_BEGIN, "BeginFrame"}, {0x0064EBEC, E_P1, "F.vt[8]"}, {0x0064EF10, E_P2, "F.vt[0xC]"}, {0x003F7E2C, E_PAD, "pad_update"} };

template <int I> struct Hook {
    static fn_t orig;
    static void run(ppu_context* c)
    {
        const Ev ev = k_ents[I].ev;
        if (ev == E_BEGIN) boundary(c);
        else if (g.phase == Phase::Running) {
            if ((ev == E_P1 || ev == E_P2) && g.skip_sim) return;
            if (ev == E_PAD && (g.skip_sim || g.skip_pad)) return;   // regrant: the pad must not be polled twice for one tick (see Stepper::boundary)
        }
        if (g.bench && ev != E_BEGIN && g.phase == Phase::Running) {   // ENHANCEMENT (rollback bench): the phase's cost, filed under live or re-run (bench_phase)
            const int64_t t0 = qpc_now(); orig(c); bench_phase((int)ev, qpc_ms(t0, qpc_now())); return;
        }
        orig(c);
    }
    static void install()
    {
        if (!jsp_hook_chain::install(k_ents[I].addr, &run, &orig)) std::fprintf(stderr, "[net] no lifted function at %08X (%s)\n", k_ents[I].addr, k_ents[I].name);
    }
};
template <int I> fn_t Hook<I>::orig;
// DIAGNOSTIC (JSP_NET_LOAD_DIAG=1): the game's task list (count at 0x0094DEC4): who adds (func_00662784, func_00662F94) and removes (func_006624DC) a task
// while a session runs. One line per call: the tick, replay flag, count before and after, lr and a guest back-chain of 6 frames.
template <uint32_t A> struct TaskDiag {
    static fn_t orig;
    static void run(ppu_context* c)
    {
        const uint32_t before = vm_read32(0x0094DEC4u);
        char ch[120]; int n = 0; ch[0] = 0;
        uint32_t sp = (uint32_t)c->gpr[1];
        for (int i = 0; i < 6 && sp && !(sp & 7) && sp < 0xF0000000u; i++) {
            const uint32_t next = (uint32_t)vm_read64(sp);
            if (!next || next <= sp) break;
            n += std::snprintf(ch + n, sizeof ch - n, " %08X", (uint32_t)vm_read64(next + 0x10));
            sp = next;
        }
        const uint32_t lr = (uint32_t)c->lr;
        orig(c);
        if (g.phase == Phase::Running)
            std::fprintf(stderr, "[task] %08X tick=%u rep=%d count %x->%x lr=%08X chain%s\n", A, g.done_now, g.stepper.replaying() ? 1 : 0, before, vm_read32(0x0094DEC4u), lr, ch);
    }
    static void install() { if (!jsp_hook_chain::install(A, &run, &orig)) std::fprintf(stderr, "[task] no function at %08X\n", A); }
};
template <uint32_t A> fn_t TaskDiag<A>::orig;
// DIAGNOSTIC (local build only: the lifted file ppu_recomp_056.cpp is edited by hand to call it at the three stores to the task count 0x0094DEC4).
extern "C" void jsp_task_note(ppu_context* c, uint32_t fn, uint32_t newcount)
{
    if (g.phase != Phase::Running) return;
    char ch[160]; int n = 0; ch[0] = 0;
    uint32_t sp = (uint32_t)c->gpr[1];
    for (int i = 0; i < 10 && sp && !(sp & 7) && sp < 0xF0000000u; i++) {
        const uint32_t next = (uint32_t)vm_read64(sp);
        if (!next || next <= sp) break;
        n += std::snprintf(ch + n, sizeof ch - n, " %08X", (uint32_t)vm_read64(next + 0x10));
        sp = next;
    }
    std::fprintf(stderr, "[task] %08X tick=%u rep=%d thread=%lu count %x->%x lr=%08X chain%s%c", fn, g.done_now, g.stepper.replaying() ? 1 : 0,
                 GetCurrentThreadId(), vm_read32(0x0094DEC4u), newcount, (uint32_t)c->lr, ch, 10);
}
void task_diag_install()
{
    char b[8] = {};
    if (!(jsp_setting_get("JSP_NET_LOAD_DIAG", b, sizeof b) && b[0] == '1')) return;
    TaskDiag<0x00662784u>::install(); TaskDiag<0x00662F94u>::install(); TaskDiag<0x006624DCu>::install();
}
template <int... Is> void install_all(std::integer_sequence<int, Is...>) { (Hook<Is>::install(), ...); }
// ENHANCEMENT (rollback bench only): times the fight's scene update @0x0014EA68 (the simulation tick, also hooked by the fight hash; chained, so both run).
struct SceneTimer {
    static fn_t orig;
    static void run(ppu_context* c) { if (g.phase != Phase::Running) { orig(c); return; } const int64_t t0 = qpc_now(); orig(c); bench_phase(4, qpc_ms(t0, qpc_now())); }
    static void install() { if (!jsp_hook_chain::install(0x0014EA68u, &run, &orig)) std::fprintf(stderr, "[bench] no function at 0014EA68: no scene timing\n"); }
};
fn_t SceneTimer::orig;

// ---- the process-wide install and the per-session connection ------------------------------------------------------------------------------------------------
// The process-wide part and the per-session part are separate (a runtime lobby, later, opens sessions with conn_open too). jsp_net_game_install does both:
//   install_process_wide  once per process: the frame hooks, the F9 binding, the settings text hook, the badge switch (nothing per peer)
//   conn_open / conn_close  per session: role, socket, re-psn client and room, rendezvous, link, handshake objects, pump thread; Phase Off <-> Handshake
// The start-up role paths (LISTEN / JOIN, VIA=repsn + ROLE) call conn_open.
struct Conn { bool host = true, repsn = false, relay = false; uint16_t port = 0; Endpoint join{}; };
uint32_t g_net_build = 0;     // build_id() with the mod set folded in (jsp_net_game_install)
bool g_installed = false;     // install_process_wide ran: a rollback-capable process (not the bench)

void install_process_wide()
{
    if (g_installed) return;
    g_installed = true;
    // F9 is the cancel key: a VK 0x78 binding (settings pages save PAD_KEY_* as 0x78 / decimal) is dropped from the environment the pad layer reads.
    for (char** e = environ; e && *e; ++e) {
        if (std::strncmp(*e, "PAD_KEY_", 8) != 0) continue;
        const char* eq = std::strchr(*e, '='); if (!eq) continue;
        char* end = nullptr; const long vk = std::strtol(eq + 1, &end, 0);
        if (end != eq + 1 && vk == 0x78) { const std::string name(*e, (size_t)(eq - *e)); _putenv_s(name.c_str(), ""); std::fprintf(stderr, "[net] binding %s = F9 dropped (F9 is the rollback cancel key)\n", name.c_str()); e = environ - 1; }
    }
    { char bb[16] = {}; g.badge_on = jsp_setting_get(jpnb::kKey, bb, sizeof bb) && jpnb::key_on(bb); }
    jsp_session_text_hook = session_text;
    install_all(std::make_integer_sequence<int, sizeof k_ents / sizeof k_ents[0]>());   // inert while the phase is Off (boundary returns, the phase hooks run the original)
    task_diag_install();
}

// These startup switches are exported before main. Use the same sources and defaults as the
// existing capture readers. The CRI loop runs JSP_NET_CRI_PER_TICK cycles per tick. The sound barrier's switches (JSP_NET_FS_EXACT, JSP_NET_FS_MID, PS3_LWCOND_WAKE)
// and the loader barrier (JSP_NET_LOADER_WAIT) change when background work lands relative to the ticks, so the host compares them: a PC with another value is refused.
jpsm::TickModes local_tick_modes()
{
    jpsm::TickModes modes;
    modes[TickMode::AudioLock] = audio_lock_on();
    modes[TickMode::CriLock] = cri_lock_on();
    modes[TickMode::CriPerTick] = static_cast<uint64_t>(cri_per_tick());
    const jfi::Mode fm = fs_mode();
    modes[TickMode::FsExact] = fm.exact;
    modes[TickMode::FsMid] = fm.mid;
    modes[TickMode::LwcondWake] = ps3_lwcond_wake_on() != 0;
    modes[TickMode::LoaderWait] = loader_wait_on();
    modes[TickMode::GuestClock] = guest_clock_on();
    modes[TickMode::ThreadRegs] = thread_regs_on();
    modes[TickMode::Start] = start_at_anchor();
    modes[TickMode::SparseSaving] = sparse_saving_on();
    modes[TickMode::ReplayClock] = env_on("JSP_STEP_TURBO");
    modes[TickMode::SnapshotLs] = env_on("JSP_SNAPSHOT_LS");
    const char* suspend = std::getenv("JSP_SNAPSHOT_SUSPEND");
    modes[TickMode::SnapshotSuspend] = !suspend || suspend[0] != '0';
    const char* io = std::getenv("JSP_SNAPSHOT_IO");
    modes[TickMode::SnapshotIo] = io && *io ? io[0] != '0' : env_on("JSP_SNAPSHOT_WW");
    const char* quiesce = std::getenv("JSP_SNAPSHOT_QUIESCE");
    const char* sync = std::getenv("JSP_SNAPSHOT_SYNC");
    const bool quiesce_enforced = modes[TickMode::SnapshotIo] || (quiesce && quiesce[0] == '2');
    const bool wait = quiesce_enforced || (sync && sync[0] == '2');
    modes[TickMode::SnapshotQuiesceFibers] = jsy::blocks_away_fibers(quiesce_enforced, std::getenv("JSP_SNAPSHOT_QUIESCE_FIBERS"));
    modes[TickMode::SnapshotSite] = wait && env_on("JSP_SNAPSHOT_SITE");
    const char* site_ms = std::getenv("JSP_SNAPSHOT_SITE_MS");
    modes[TickMode::SnapshotSiteMs] = !modes[TickMode::SnapshotSite] ? 0 :
        site_ms && *site_ms ? static_cast<uint32_t>(std::strtoul(site_ms, nullptr, 10)) : jsy::Cfg{}.site_wait_ms;

    // JSP_SNAPSHOT_SITE_REFUSE_MS (jsp_snapshot.cpp): how long a restore waits for a moved thread outside the safe prefixes before it is refused; 0 = never refused.
    // Part of the comparison: a PC that gives up at 50 ms restores with a helper thread out of step, a PC that waits longer refuses, and the two timelines differ.
    const char* refuse_ms = std::getenv("JSP_SNAPSHOT_SITE_REFUSE_MS");
    modes[TickMode::SnapshotSiteRefuseMs] = !modes[TickMode::SnapshotSite] ? 0 :
        refuse_ms && *refuse_ms ? static_cast<uint32_t>(std::strtoul(refuse_ms, nullptr, 10)) : 0;
    // JSP_SNAPSHOT_SITE_IDLE (jsp_snapshot.cpp): whether a thread idle at the save gets the long wait. Compared like the refuse time: it changes which restores are refused.
    const char* site_idle = std::getenv("JSP_SNAPSHOT_SITE_IDLE");
    modes[TickMode::SnapshotSiteIdle] = modes[TickMode::SnapshotSite] && modes[TickMode::SnapshotSiteRefuseMs] && !(site_idle && site_idle[0] == '0');
    modes[TickMode::SnapshotExclude] = jpsm::snapshot_exclusion_fingerprint(
        std::getenv("JSP_SNAPSHOT_EXCLUDE"), modes[TickMode::SnapshotLs]);
    for (const auto mode : {TickMode::HashScene, TickMode::HashRngPtrs, TickMode::HashCamCache, TickMode::HashFighter}) {
        const auto key = jpsm::tick_mode_key(mode);
        const char* value = jpdg::honoured(key.c_str(), std::getenv(key.c_str()), env_on(jpdg::kAllowKey), nullptr);
        modes[mode] = jpsm::read_tick_mode(mode, value);
    }
    const char* hash_start = std::getenv("JSP_FIGHT_HASH_START");
    const char* hash_count = std::getenv("JSP_FIGHT_HASH");
    const bool hashing = hash_count && *hash_count && hash_count[0] != '0';
    const unsigned long count = hashing ? std::strtoul(hash_count, nullptr, 10) : 0;
    modes[TickMode::HashStart] = !hashing ? 0 :
        hash_start && *hash_start ? static_cast<uint32_t>(std::strtoul(hash_start, nullptr, 10)) : 3880;
    modes[TickMode::HashCount] = !hashing ? 0 : count > 1 ? static_cast<uint32_t>(count) : 3000;
    modes.effective_cadence();
    return modes;
}

// Opens the connection of one session and enters Phase::Handshake, as the start-up path always did. false + why / code: nothing is left open (the caller logs
// why and calls conn_close to be sure). Main thread, with the pump thread stopped.
bool conn_open(const Conn& c, std::string* why, jpno::Refusal* code)
{
    RepsnIdentity rid;
    g.host = c.host; g.listen_port = c.port; g.join = c.join;
    if (c.repsn) {   // ENHANCEMENT (rollback over re-psn): a room on the player's re-psn server arranges the session; our UdpMux socket is the P2P socket
        char srv[160] = {}, nm[64] = {}, cid[24] = {}; int rep_rtt = 0;
        if (!jsp_online_repsn_identity(srv, sizeof srv, nm, sizeof nm, cid, sizeof cid, &rep_rtt) || !parse_server(srv, rid.host, rid.port) || !nm[0]) {
            *code = jpno::Refusal::RepsnNoIdentity; *why = "re-psn: no server / online name in repsn.ini (set them on the Online page under Delay)"; return false;
        }
        if (std::strlen(nm) > 16) { *code = jpno::Refusal::RepsnLongName; *why = std::string("re-psn: the online name '") + nm + "' is longer than 16 characters (repsn.ini name=)"; return false; }
        rid.name = nm; if (cid[0]) rid.comm_id = cid; rid.report_rtt = rep_rtt != 0;
    }
    std::string err;
    // the host binds its port; over re-psn a fixed port is optional (0 = any, firewalls); a direct join takes any port
    if (!g.mux.open(c.host || c.repsn ? c.port : 0, &err)) { *code = jpno::Refusal::NoSocket; *why = "cannot open the UDP socket: " + err; return false; }
    g.caps.build = g_net_build;   // build_id() with the mod set folded in
    g.caps.tick_modes = local_tick_modes();
    // local preferences into the effective-value object (the proposal of a host starts from these; a client's own layer sits under the host's). Read per
    // session.
    for (size_t i = 0; i < jpsm::kCount; ++i) {
        const jpsm::Id id = static_cast<jpsm::Id>(i);
        char t[64]; uint32_t v;
        if (jsp_setting_get(jpsm::rule(id).name, t, sizeof t) && t[0] && text_to_canon(id, t, &v) && jpsm::in_range(id, v)) g.ev.set_local(id, v);
    }
    g.ev.set_local(jpsm::Id::Rollback, 1);
    g.hub.reset(new MessageHub(g.mux));
    if (c.repsn) {
        g.rp.reset(new PsnrClientTransport(g.mux, rid));
        RePsnRendezvous::Config rc; rc.host = c.host; rc.build = g.caps.build; rc.allow_relay = c.relay; rc.local_count = 1;
        // TEST ONLY (JSP_ROLLBACK_FORCE_RELAY=1, gated by JSP_ROLLBACK_ALLOW_DEBUG=1 like the other test knobs): skip the direct try, use the relay at once
        if (env_on("JSP_ROLLBACK_ALLOW_DEBUG") && env_on("JSP_ROLLBACK_FORCE_RELAY")) {
            rc.force_relay = true;
            std::fprintf(stderr, "[net] TEST: re-psn relay forced (JSP_ROLLBACK_FORCE_RELAY=1; used only when relay is allowed (%s) and the server offers it)\n", c.relay ? "yes" : "no");
        }
        g.rrz = new RePsnRendezvous(*g.rp, g.mux, *g.hub, rc);
        g.rrz->on_progress = [](const std::string& line, const std::string& n1, const std::string& n2) {   // runs inside rz->poll() (the pump thread): every 10 s while waiting
            std::fprintf(stderr, "[net] %s\n", line.c_str());
            g_rdv.waiting(n1, n2);
        };
        g.rrz->on_path = [](Path p, uint32_t peer_user) {   // runs inside rz->poll() (the pump thread)
            g.rp->set_peer_user(peer_user);
            g.rp->set_relay_mode(p == Path::Relay);   // Relay: every datagram to the peer goes through the server from now on, until the session ends
            std::fprintf(stderr, "[net] re-psn path: %s\n", path_name(p));
        };
        g.rz.reset(g.rrz);
        g.rp->start(c.relay);
    } else g.rz.reset(g.host ? new DirectRendezvous(g.mux, *g.hub, 1, random_session_id()) : new DirectRendezvous(g.mux, *g.hub, 1, g.join));
    g.link.reset(new M2LinkT<jpsm::Transport>(g.mux));
    g.phase = Phase::Handshake;
    if (c.repsn) std::fprintf(stderr, "[net] re-psn: %s a room on %s:%u as %s (relay %s), local UDP port %u\n", g.host ? "creating" : "joining", rid.host.c_str(), (unsigned)rid.port, rid.name.c_str(), c.relay ? "allowed" : "not allowed", (unsigned)g.mux.local_port());
    else std::fprintf(stderr, "[net] listening/joining: %s, local UDP port %u\n", g.host ? "host" : to_string(g.join).c_str(), (unsigned)g.mux.local_port());
    g.pump.start(g.mux, *g.link,
        [](uint8_t peer, const uint8_t* d, size_t n, uint64_t ms) {   // runs on the pump thread under its mutex
            if (g.host && g.mh) g.mh->on_message(peer, d, n, ms);
            else if (!g.host && g.mc) g.mc->on_message(peer, d, n, ms);
        },
        [](uint64_t t) { pump_tick(t); }, 100);
    return true;
}

// Tears down what conn_open built and returns to Phase::Off with the per-connection state reset. Tell the peer BEFORE (a Cancel / leave, or the session's
// abort): this only closes. Main thread. A match must already be ended (end_with): the stepper hook, the locks and the settings layer are its business.
void conn_close()
{
    g.pump.stop();                    // joins the pump thread: nothing touches the handshake objects, the rendezvous or the re-psn client after this
    if (g.mh && g.mh->settings_refusal_pending()) {
        // Keep the old socket and room open until receipts arrive or the remaining retries are used.
        g.mux.set_link_model(LinkModel());
        g.mh->finish_settings_refusal([] {
            const uint64_t until = now_ms() + 100;
            while (now_ms() < until) {
                g.mux.pump();
                g.link->drain([](uint8_t peer, const uint8_t* d, size_t n, uint64_t ms) { g.mh->on_message(peer, d, n, ms); });
                const uint64_t t = now_ms();
                if (!g.mh->settings_refusal_pending() || t >= until) break;
                Sleep(static_cast<DWORD>(std::min<uint64_t>(10, until - t)));
            }
        });
    }
    g.ev.clear();                     // a settings layer still installed (closed mid-handshake) is removed; restored() tells the settings reader
    g.mh.reset(); g.mc.reset(); g.link.reset();
    g.rz.reset(); g.rrz = nullptr;    // the rendezvous uses the re-psn client and the hub: first
    g.rp.reset();                     // leaves the room, closes the server connection, takes its hooks off the mux
    g.hub.reset();
    g.sess.stop(); g.ended_ms = 0;    // GekkoNet's adapter is bound to this mux: before the socket goes
    g.mux.close(); g.mux.set_link_model(LinkModel());   // a TEST link impairment (JSP_NET_LINK) does not carry over to the next session
    g_rdv.ended();
    g.path_kind = 0; g.path_line.clear(); g.path_until = 0;
    g.plan = SessionPlan(); g.plan_ready = g.proposed = false; g.propose_tries = 0;
    g.m2_started = false; g.m2_ended = false; g.evidence_ready = false;
    { std::lock_guard<std::mutex> lk(g.txt_mu); g.fail_text.clear(); g.m2_text.clear(); }
    g.m2_display.clear(); g.m2_quiet = false;
    g.ev_first = g.ev_next = g.wait_next = 0; g.hs_last = -2;
    g.listen_port = 0; g.join = Endpoint{};
    g.phase = Phase::Off;
    show(""); badge(""); fight_status_hide();
}

}  // namespace

// The Training readout (jsp_game.cpp) asks before it draws: 1 while the message line or a status badge is on the shared overlay layer.
extern "C" int jsp_net_overlay_held(void) { return g_layer_held.load() ? 1 : 0; }

extern "C" int jsp_mods_net_build(uint32_t stock, uint32_t* out);   // jsp_mods.cpp: the build word with the mod set folded in; 0 = refused

extern "C" void jsp_net_game_install(void)
{
    if (!env_on("JSP_ROLLBACK")) return;
    // ENHANCEMENT (mods, D40): two peers must run the same gameplay mod set. The set's digest is folded into the build word both sides
    // compare (Hello/Propose BuildMismatch, the re-psn room filter); with no gameplay digest it is exactly build_id(). Gameplay mods that
    // were listed but not all applied refuse rollback here, before any socket opens (jsp_mods.cpp logs why).
    uint32_t net_build = 0;
    if (!jsp_mods_net_build(build_id(), &net_build)) { std::fprintf(stderr, "[net] rollback refused: %s: off\n", jmods::kModsNotAsListed); return; }
    g_net_build = net_build;
    jsp_sound_preload_install();   // FIX (sound-barrier hitches): before the guest opens the sound archive
    {   // ENHANCEMENT (rollback bench): no socket, no handshake; armed at once, the first fight tick starts the local stress session (start_bench)
        char bb[8] = {};
        if (jsp_setting_get(jpno::kKeyBench, bb, sizeof bb) && jpno::flag_on(bb)) {
            g.bench = jpno::bench_depth(bb);
            if (!g.bench) { std::fprintf(stderr, "[net] JSP_ROLLBACK_BENCH must be 1 to 8: off\n"); return; }
            g.phase = Phase::Armed;
            load_feed();
            install_all(std::make_integer_sequence<int, sizeof k_ents / sizeof k_ents[0]>());
            SceneTimer::install();
            std::fprintf(stderr, "[net] rollback bench armed: depth %d, build %08x, hooks installed (play a fight against the CPU)\n", g.bench, net_build);
            return;
        }
    }
    // The start-up role (play_settings.txt keys, validated before main() by jpno::resolve_env) -> conn_open.
    char b[96] = {};
    const bool have_listen = jsp_setting_get("JSP_ROLLBACK_LISTEN", b, sizeof b) && b[0];
    char j[96] = {};
    const bool have_join = jsp_setting_get("JSP_ROLLBACK_JOIN", j, sizeof j) && j[0];
    char via[24] = {}, role[24] = {}, relay[8] = {};
    Conn c;
    c.repsn = jsp_setting_get(jpno::kKeyVia, via, sizeof via) && jps::ieq(via, "repsn");
    if (c.repsn) {
        jsp_setting_get(jpno::kKeyRole, role, sizeof role);
        c.host = jps::ieq(role, "host");
        c.relay = jsp_setting_get(jpno::kKeyRelay, relay, sizeof relay) && jpno::flag_on(relay);
        c.port = have_listen ? (uint16_t)std::atoi(b) : 0;   // a fixed UDP port is optional (firewalls); 0 = any
    } else {
        if (have_listen == have_join) { std::fprintf(stderr, "[net] BUG: the start decision (jpno::resolve_env) let JSP_ROLLBACK=1 through without exactly one role key: off\n"); return; }   // unreachable: refused before main()
        c.host = have_listen;
        if (c.host) c.port = (uint16_t)std::atoi(b);
        else if (!parse_endpoint(j, c.join)) { std::fprintf(stderr, "[net] JSP_ROLLBACK_JOIN is not IP:PORT: off\n"); note_off(jpno::Refusal::BadJoin); return; }
    }
    std::string why; jpno::Refusal code = jpno::Refusal::None;
    if (!conn_open(c, &why, &code)) { std::fprintf(stderr, "[net] %s: off\n", why.c_str()); note_off(code); conn_close(); return; }   // nothing installed, as before
    install_process_wide();
    std::fprintf(stderr, "[net] rollback opt-in: %s, build %08x, hooks installed\n", g.host ? "host" : "client", g.caps.build);
    std::fprintf(stderr, "[net] status badge: %s\n", g.badge_on ? "on" : "off");
}

// Called by jsp_online.cpp's boot when the online files and --psnr have been applied; EnvInit reports through the same rendezvous.
extern "C" void jsp_net_env_part(int part) { g_rv.arrive(part, decide_env); }

// ENHANCEMENT (display only): the two lines of the refused-rollback notice (jpno::notice_text), else of the re-psn rendezvous notice (waiting / why the games did not meet),
// for jsp_port_menu.cpp. 1 = there is one, 0 = none (rollback not requested, or it started and the rendezvous is not waiting or failed). Any thread; the code is written before main() or by jsp_net_game_install, before the menu exists.
extern "C" int jsp_net_notice(char* line1, int n1, char* line2, int n2)
{
    const int c = g_refusal.load();
    if (c <= 0 || c >= static_cast<int>(jpno::Refusal::Count)) {   // not refused: the re-psn rendezvous notice, if any (waiting, or why the games did not meet)
        std::string a, b;
        if (!g_rdv.read(a, b)) return 0;
        std::snprintf(line1, (size_t)n1, "%s", a.c_str()); std::snprintf(line2, (size_t)n2, "%s", b.c_str());
        return 1;
    }
    const jpno::Notice t = jpno::notice_text(static_cast<jpno::Refusal>(c), g_refusal_src.load());
    if (!t.any()) return 0;
    std::snprintf(line1, (size_t)n1, "%s", t.line1.c_str()); std::snprintf(line2, (size_t)n2, "%s", t.line2.c_str());
    return 1;
}

// Changes whenever the rendezvous notice text changes (jsp_port_menu.cpp re-reads jsp_net_notice while the top list is up). Any thread.
extern "C" unsigned jsp_net_notice_gen(void) { return g_rdv.gen(); }
// main.cpp calls this when the game window is closed, before it quits the process: the waits that keep the PCs in step (the loader barrier) stop at once.
extern "C" void jsp_net_quitting(void) { g_net_quit.store(true); }
#endif  // JSP_ROLLBACK_BUILD
