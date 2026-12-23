// ENHANCEMENT: settings registry for host-controlled temporary session settings.
// Classifies every setting as synchronized (must match on all peers) or local-only, and defines the canonical typed
// value of each synchronized one. Header only, no OS calls, no game code: installer/tools/session_manifest_test.cpp runs it on the host.
//
// Values are canonical unsigned 32-bit numbers, never native struct bytes or float text: an enum is its choice index
// in the table the launcher/game readers use, a number is itself, a flag is 0 or 1. The wire order of the synchronized fields is
// the Id order below and never changes within a schema version; a new field needs a new schema.
//
// ASSUMPTION: the ranges marked (A) below are bounds chosen for this contract, not values read from the game.
#ifndef JSP_SESSION_REGISTRY_H
#define JSP_SESSION_REGISTRY_H

#include "jsp_session_settings.h"
#include <array>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <string>

namespace jpsm {

// Settings schema. Every released build up to 0.8.0 and the community builds write 2.
// 8: effective tick and file-barrier modes with refusal receipts, effective capture exclusions and fiber barrier.
// 3-7 are skipped on purpose: unreleased development builds of this and related work used them with other
// layouts, so a peer still running one is refused as SchemaMismatch instead of being read with the wrong layout.
inline constexpr uint16_t kSchema = 8;

// Wire order. Count is the number of synchronized fields every manifest carries exactly once.
enum class Id : uint8_t {
    Rollback,       // rollback netcode on/off (the opt-in; also for room-server play)
    SimRateHz,      // simulation rate, 30 only in schema 1
    InputDelay,     // rollback input delay in ticks
    KoTarget,       // JSP_KO_TARGET, 0 = the game's own
    TimerSeconds,   // match timer, 0 = the game's own
    StageId,        // stage choice id
    TrainInfStamina,  // training/gameplay cheat, forced off online
    TrainNormalGain,  // training/gameplay cheat, forced off online
    UnlockAll,      // JSP_UNLOCK_ALL save cheat, forced off online
    ModelDetail,    // jpss::Key::ModelDetail   (choice index)
    ObjectDistance, // jpss::Key::ObjectDistance
    ShadowRange,    // jpss::Key::ShadowRange
    Pipe,           // jpss::Key::Pipe          (startup)
    Render60,       // jpss::Key::Render60      (startup)
    GraceSeconds,   // reconnect grace window and disconnect timeout of the rollback session, seconds (both peers agree by construction)
    Count
};
inline constexpr size_t kCount = static_cast<size_t>(Id::Count);

// What a setting means for a networked match.
enum class NetClass : uint8_t {
    MatchRule,      // host supplies it, every peer applies the same value
    SharedProfile,  // unproven timing/graphics option held to a conservative shared value
    CheatOff,       // must be 0 in an ordinary online match
    LocalOnly       // never synchronized (video, audio, pads, window, machine)
};
// When the value can take effect.
enum class Boundary : uint8_t {
    Live,           // readers ask the effective-value path on every use
    MatchStart,     // read when the match is created; the session value must be installed before then
    Startup         // static-cached at process start: the session value must equal what is already applied, else restart
};
enum class Type : uint8_t { Flag, Enum, UInt };

struct Rule {
    const char* name;      // the launcher/environment key (or the port name for new fields)
    NetClass cls;
    Type type;
    Boundary boundary;
    uint32_t lo, hi;       // inclusive range of valid canonical values
    uint32_t def;          // canonical value when absent
    uint32_t supported;    // default capability: bit i set = canonical value i supported (values < 32), else all of lo..hi
    const char* restore;   // what restoring means
};
inline constexpr uint32_t kAnyValue = 0xffffffffu;
inline constexpr const char* kRestoreBase = "effective value falls back to the local preference or launcher value";

inline constexpr std::array<Rule, kCount> kRules{{
    { "JSP_ROLLBACK",       NetClass::MatchRule,     Type::Flag, Boundary::MatchStart, 0, 1, 0, kAnyValue, kRestoreBase },
    { "JSP_SIM_RATE_HZ",    NetClass::MatchRule,     Type::UInt, Boundary::MatchStart, 30, 30, 30, kAnyValue, kRestoreBase },   // 30 Hz only
    { "JSP_INPUT_DELAY",    NetClass::MatchRule,     Type::UInt, Boundary::MatchStart, 0, 8, 2, kAnyValue, kRestoreBase },      // (A) range and default
    // The KO target and the training/cheat fields are read ONCE at registration by their reader (the hook is installed only when
    // a value is set), so their effective boundary is Startup: the session value must equal the value the reader already holds.
    // Making them live (hook always installed, value read from the effective path) is a later reader change.
    { "JSP_KO_TARGET",      NetClass::MatchRule,     Type::UInt, Boundary::Startup,    0, 5, 0, kAnyValue, kRestoreBase },
    { "JSP_TIMER_SECONDS",  NetClass::MatchRule,     Type::UInt, Boundary::MatchStart, 0, 999, 0, kAnyValue, kRestoreBase },    // (A)
    { "JSP_STAGE_ID",       NetClass::MatchRule,     Type::UInt, Boundary::MatchStart, 0, 255, 0, kAnyValue, kRestoreBase },    // (A)
    { "JSP_TRAIN_INF_STAMINA", NetClass::CheatOff,   Type::Flag, Boundary::Startup,    0, 0, 0, kAnyValue, kRestoreBase },
    { "JSP_TRAIN_NORMAL_GAIN", NetClass::CheatOff,   Type::Flag, Boundary::Startup,    0, 0, 0, kAnyValue, kRestoreBase },
    { "JSP_UNLOCK_ALL",     NetClass::CheatOff,      Type::Flag, Boundary::Startup,    0, 0, 0, kAnyValue, kRestoreBase },
    { "MODEL_DETAIL",       NetClass::SharedProfile, Type::Enum, Boundary::Live,    0, 2, 0, 0x1, kRestoreBase },
    { "OBJECT_DISTANCE",    NetClass::SharedProfile, Type::Enum, Boundary::Live,    0, 3, 1, 0x2, kRestoreBase },
    { "SHADOW_RANGE",       NetClass::SharedProfile, Type::Enum, Boundary::Live,    0, 1, 0, 0x1, kRestoreBase },
    { "PIPE",               NetClass::SharedProfile, Type::Enum, Boundary::Startup, 0, 1, 1, 0x2, kRestoreBase },
    { "JSP_RENDER60",       NetClass::SharedProfile, Type::Enum, Boundary::Startup, 0, 3, 0, 0x1, kRestoreBase },
    { "JSP_NET_GRACE_S",    NetClass::MatchRule,     Type::UInt, Boundary::MatchStart, 1, 30, 5, kAnyValue, kRestoreBase },    // (A) range; default 5 s = GekkoNet's own
}};

inline const Rule& rule(Id id) { return kRules[static_cast<size_t>(id)]; }
inline bool find_id(const char* name, Id* out)
{
    for (size_t i = 0; i < kCount; ++i)
        if (!std::strcmp(kRules[i].name, name)) { *out = static_cast<Id>(i); return true; }
    return false;
}

// The synchronized graphics-profile fields use the same keys and choice tables as jpss (jsp_session_settings.h).
inline bool shares_jpss(Id id, jpss::Key* k)
{
    if (id < Id::ModelDetail || id > Id::Render60) return false;
    *k = static_cast<jpss::Key>(static_cast<size_t>(id) - static_cast<size_t>(Id::ModelDetail));
    return true;
}

struct LocalSetting { const char* name; const char* why; };
// Everything the launcher, the in-game pages and the controls offer that is not synchronized. The test requires that every key of
// jsp_settings.h (items, launcher-only, actions) is either a registry field or listed here.
inline constexpr LocalSetting kLocalOnly[] = {
    { "HD_TEXTURES", "video: presentation only (HD textures P3: the disc-locked pack, jsp_hdtex.cpp + toolkit 7996; never writes guest memory)" },
    { "HDTEX_RAM_MB", "video: presentation only (toolkit 7996, RAM cache of decrypted HD textures)" },
    { "DOWNSAMPLE", "video: presentation only (toolkit 8001, present-time filter)" },
    { "GRADE", "video: presentation only (toolkit 8003, colour grade; GRADE_EXPOSURE/CONTRAST/SATURATION/WARMTH)" },
    { "BLOOM", "video: presentation only (toolkit 8004, present-time glow; BLOOM_STRENGTH/THRESHOLD)" },
    { "LIGHT", "video: presentation only (toolkit 8005, present-time shadow lift / highlight shoulder; LIGHT_SHADOWS/SHOULDER)" },
    { "HDR", "video: presentation only (toolkit 8007, HDR10 output when the display is in HDR mode; HDR_PAPER_WHITE/PEAK)" },
    { "GLOW_SUBTAP", "video: presentation only (toolkit 8008, sub-sampled taps in the game's glow chain at RES_SCALE; GLOW_SUBTAP_FH/MAX)" },
    { "CEL_SMOOTH", "video: presentation only (toolkit 8012, smooth two-tone terminator; off until its sheet is approved)" },
    { "FX_SOFT", "video: presentation only (toolkit 8021, soft effect edges; off until its before/after sheet is approved)" },
    { "SHADOW_PCF", "video: presentation only (toolkit 8022, filtered shadow edges; off until its before/after sheet is approved)" },
    { "PACE", "video: presentation only (toolkit 8031, when Present is called; the flip/vblank ticks are untouched)" },
    { "PRESENT_TEAR", "video: presentation only (toolkit 7940, tearing-allowed present)" },
    { "WAITABLE_SC", "video: presentation only (toolkit 7940, frame-latency waitable swap chain)" },
    { "STUTTER_CSV", "video: diagnostic (toolkit 8041, per-batch timing CSV; host timers and a log file only)" },
    { "REFRESH_MATCH", "video: presentation only (toolkit 8051, fullscreen sets the screen to 60/120/240 Hz; the game's clock is unchanged)" },
    { "ATMOS_HAZE", "video: presentation only (toolkit 8061, depth haze after the scene copy; ATMOS_HAZE_*)" },
    { "ATMOS_RAYS", "video: presentation only (toolkit 8061, god rays toward the sun from the shadow light matrix; ATMOS_RAYS_*, ATMOS_SUN)" },
    { "ATMOS_DUST", "video: presentation only (toolkit 8061, our own ambient dust / embers, host clock only; ATMOS_DUST_*)" },
    { "ATMOS_SKY", "video: presentation only (toolkit 8061, sky replacement hook for the texture pack; ATMOS_SKY_*)" },
    { "ATMOS_LOG", "video: diagnostic (toolkit 8061 scene hook log / debug view)" },
    { "JSP_GHOST_RECORD", "ghost recorder: this PC's own fights to local files (the Training menu's consented row; never synchronized)" },
    { "JSP_GHOST_NAME_P1", "ghost recorder: the player tag in local recordings" },
    { "JSP_GHOST_NAME_P2", "ghost recorder: the player tag in local recordings" },
    { "JSP_GHOST_LEVEL", "ghost (offline only): a tuning or log key of the ghost driver, never synchronized" },
    { "JSP_GHOST_HOUSE", "ghost (offline only): a tuning or log key of the ghost driver, never synchronized" },
    { "JSP_GHOST_NGRAM", "ghost (offline only): a tuning or log key of the ghost driver, never synchronized" },
    { "JSP_GHOST_NOREPEAT", "ghost (offline only): a tuning or log key of the ghost driver, never synchronized" },
    { "JSP_GHOST_CPU_STARS", "ghost (offline only): a tuning or log key of the ghost driver, never synchronized" },
    { "JSP_GHOST_MODES", "ghost (offline only): a tuning or log key of the ghost driver, never synchronized" },
    { "JSP_GHOST_TRACE", "ghost (offline only): a tuning or log key of the ghost driver, never synchronized" },
    { "JSP_GHOST_LOG", "ghost (offline only): a tuning or log key of the ghost driver, never synchronized" },
    { "RES_SCALE", "video" }, { "FULLSCREEN", "window" }, { "WINDOW_SIZE", "window" }, { "TITLE_STATS", "window" },
    { "SHADOW_SCALE", "video: presentation only" }, { "UI_SCALE", "video: HUD size" }, { "AA_MODE", "video" },
    { "ANISO", "video: presentation only" }, { "SHARPEN", "video: presentation only" },
    { "MODEL_PREVIEW", "video: presentation only (off in a rollback run)" },
    { "FPS_60", "frame rate (offline only): read once at start and left alone in a run for rollback play; its switches (FPS_RATE, FPS_WAIT_N, LATE_FLIP) are debug switches, so a session refuses to start while they are set" },
    { "REMASTER_MENUS", "menus: presentation only (the Training pause menu's look and pages; the menu is off in a rollback run or session)" },
    { "SKIP_LOGOS", "boot: presentation only (the company logos before the title; read once at start, before any session)" },
    { "FX_FULL", "video" }, { "FPS_COUNTER", "overlay" }, { "INPUT_MODE", "pad/device" }, { "MOUSE_SENS", "pad/device" },
    { "BOOST_OFF_ON_EXIT", "machine power plan" }, { "CPU_BOOST", "machine power plan" },
    { "(disc, EBOOT)", "install" }, { "(Online tab)", "network identity: never copied from the host" },
    { "(key and pad bindings)", "pad/device: tick inputs are synchronized, bindings are not" },
    { "(audio)", "audio device and volume" },
};
inline bool is_local_only(const char* name)
{
    for (const LocalSetting& l : kLocalOnly) if (!std::strcmp(l.name, name)) return true;
    return false;
}
// Rollback pacing keys that stay per PC and are NOT synchronized: each one changes only WHEN this PC waits, stretches a tick or which frame its own inputs are
// stamped with (GekkoNet sends every input with its frame, so both PCs simulate the same inputs whatever the two values are), never which inputs a tick
// simulates. Read once by adapt_settings (jsp_net_game.cpp). session_manifest_test.sh requires that every key adapt_settings reads is listed here (or is a gated test
// switch, jsp_net_debug_gate.h) and that every key listed here is read there; session_manifest_test.cpp that none is a registry field or a debug switch.
// JSP_INPUT_DELAY (the start value) is NOT here: it is a registry field the host proposes.
inline constexpr LocalSetting kLocalPacing[] = {
    { "JSP_INPUT_DELAY_AUTO", "adaptive input delay on/off: this PC's own delay only" },
    { "JSP_INPUT_DELAY_RULE", "which decision rule this PC uses for its own delay" },
    { "JSP_INPUT_DELAY_AUTO_MIN", "this PC's own delay range" }, { "JSP_INPUT_DELAY_AUTO_MAX", "this PC's own delay range" },
    { "JSP_INPUT_DELAY_AUTO_MARGIN_MS", "rule 1 margin" }, { "JSP_INPUT_DELAY_AUTO_FIRST_MS", "rule 2 first reading" },
    { "JSP_INPUT_DELAY_AUTO_PCT", "rule 2 percentile" }, { "JSP_INPUT_DELAY_AUTO_SAMPLES", "rule 2 window" },
    { "JSP_INPUT_DELAY_AUTO_HIGH_PING_MS", "rule 2 margin line" }, { "JSP_INPUT_DELAY_AUTO_HIGH_MARGIN_MS", "rule 2 margin" },
    { "JSP_INPUT_DELAY_AUTO_UP_VOTES", "rule 2 votes" }, { "JSP_INPUT_DELAY_AUTO_DOWN_VOTES", "rule 2 votes" },
    { "JSP_INPUT_DELAY_AUTO_DEEP_TICKS", "depth trigger" }, { "JSP_INPUT_DELAY_AUTO_DEEP_COUNT", "depth trigger" },
    { "JSP_INPUT_DELAY_AUTO_DEEP_WINDOW_MS", "depth trigger" }, { "JSP_INPUT_DELAY_AUTO_HOLD_MS", "depth trigger" },
    { "JSP_INPUT_DELAY_AUTO_DEADBAND_MS", "deadband around the tick boundaries of this PC's own delay" },
    { "JSP_INPUT_DELAY_AUTO_DEEP_STRETCH_US", "no depth trigger while this PC's time sync stretches more than this" },
    { "JSP_INPUT_DELAY_AUTO_SLOW_START", "slow-link start on/off: this PC's own delay only (off unless set to 1)" },
    { "JSP_INPUT_DELAY_AUTO_SLOW_START_MS", "slow-link start line" }, { "JSP_INPUT_DELAY_AUTO_SLOW_START_DELAY", "slow-link start delay" },
    { "JSP_INPUT_DELAY_AUTO_SLOW_START_SAMPLES", "slow-link start samples" },
    { "JSP_ROLLBACK_PREDICTION", "prediction window: how far this PC runs ahead on predicted inputs before it waits; the inputs a tick simulates do not change" },
    { "JSP_TIMESYNC_GAIN_US", "time sync: how much longer this PC's tick period gets per frame ahead (a wait, not an input)" },
    { "JSP_TIMESYNC_MAX_US", "time sync: the largest stretch of one tick period on this PC" },
};
inline bool is_local_pacing(const char* name)
{
    for (const LocalSetting& l : kLocalPacing) if (!std::strcmp(l.name, name)) return true;
    return false;
}
// Debug and measurement switches outside jsp_settings.h that change simulation timing, input, randomness or scene flow. They are
// debug-only: a session refuses to start while any is in effect (Reason::DebugSwitch). A switch counts only when its value differs from
// the reader's default behaviour, checked against each reader:
//   NonEmpty         any non-empty value changes behaviour (a script path, a number, a seed)
//   NonZero          set and not starting with '0' (the reader treats "0" as off)
//   StartsWithZero   the default is on; only a value starting with '0' changes behaviour (LATE_FLIP, VBLANK_QPC, TRAINING_MODE, ...)
//   StartsWithOne    the reader reacts only to a value starting with '1' (USLEEP_SPIN, PAD_P2_ALWAYS)
//   NotEqual         a non-empty value other than `arg`, the value the port sets itself when unset (CRI_LEAD, default 12)
// Method (limits): the getenv names in the port's sources (jsp_hle.cpp, main.cpp, jsp_game.cpp, jsp_autopilot.cpp, jsp_fight_hash.cpp and
// the development builds' probe and measurement readers) and the getenv lines added by the toolkit patches were read, and listed those that feed pad input or scripted menus/fights, the simulation seed or anchor, SPU/SPURS timing or
// loss, sleep/flip/vblank/vsync pacing, probes that perturb timing, or training mode. Video, shader, texture, log and snapshot/diagnostic
// names are not listed (the snapshot switches are the rollback machinery's own). Names read only inside the third-party
// runtime sources outside port/ were not searched, so THE LIST MAY STILL MISS SOME. The flag a peer sends is self-reported: it protects
// honest peers from a mistake, not from a modified client.
enum class Trigger : uint8_t { NonEmpty, NonZero, StartsWithZero, StartsWithOne, NotEqual };
struct DebugSwitch { const char* name; Trigger trigger; const char* arg = nullptr; };
inline constexpr DebugSwitch kDebugSwitches[] = {
    { "JSP_FIGHT_SEED", Trigger::NonEmpty }, { "JSP_FIGHT_HASH", Trigger::NonZero }, { "JSP_FIGHT_PROBE", Trigger::NonEmpty },
    { "JSP_PAD_TICKS", Trigger::NonEmpty }, { "JSP_TICK_ANCHOR", Trigger::NonEmpty }, { "JSP_ANCHOR_PRESSES", Trigger::NonEmpty },
    { "JSP_PROBE_ROOT_NUDGE", Trigger::NonZero }, { "JSP_PROBE_SPURS_PHASE", Trigger::NonZero },
    { "PAD_SCRIPT", Trigger::NonEmpty }, { "PAD_SCRIPT2", Trigger::NonEmpty }, { "PAD_CLOCK", Trigger::NonEmpty },
    { "PAD_P2_ALWAYS", Trigger::StartsWithOne },
    { "AUTO_FIGHT", Trigger::NonEmpty }, { "AUTO_MENU", Trigger::NonEmpty }, { "AUTO_FB", Trigger::NonEmpty },
    { "AUTO_FB_P1", Trigger::NonEmpty }, { "AUTO_2P", Trigger::NonEmpty },
    { "TRAINING", Trigger::NonZero }, { "TRAINING_MODE", Trigger::StartsWithZero }, { "TRAINING_TEST", Trigger::NonEmpty },
    { "TRAINING_TEST_LOW", Trigger::NonEmpty }, { "TRAINING_NODUMMY", Trigger::NonEmpty }, { "TRAINING_NOLOCK", Trigger::NonEmpty },
    { "TRAINING_DUMMY_TEST", Trigger::NonEmpty },
    { "JSP_GHOST_PLAY", Trigger::NonEmpty }, { "JSP_GHOST_FEED", Trigger::NonEmpty },   // jsp_ghost.cpp / jsp_ghost_rec.cpp: a ghost or a test feed drives a pad (offline only)
    { "TEX_DUMP", Trigger::NonZero },   // toolkit 7995 (hdtex P1, dev-only): texture dump
    { "TEX_HD_DIR", Trigger::NonEmpty },   // toolkit 7995 (hdtex P1, dev-only): replacement folder
    { "TRAIN_CPU", Trigger::NonZero }, { "TRAIN_NOCOOL", Trigger::NonZero }, { "TRAIN_BURST", Trigger::NonZero },   // feat_training_opts.cpp: a Training state set from the start (the file itself does nothing in a session: jsp_tr_session)
    { "FPS_RATE", Trigger::NonZero }, { "FPS_WAIT_N", Trigger::NonZero }, { "FPS_VBLANK_X", Trigger::NonEmpty },   // feat_fps_probe.cpp: the 60 FPS mode keeps another engine frame rate (offline only; the file itself does nothing in a session). The setting FPS_60=1 sets these at start, except in a run for rollback play.
    { "JSP_GT_TEST_LOWHP", Trigger::NonZero },   // feat_ghost_training.cpp (gt0, test only): holds fighters' health low in a ghost match
    { "JSP_GT_TEST_TIME", Trigger::NonEmpty },   // feat_ghost_training.cpp (gt0, test only): a ghost match's time limit other than 300 s
    { "JSP_GHOST_SLOT", Trigger::NotEqual, "2" },   // jsp_ghost_core.h (ghost P1 test layout): the ghost drives Player 1's port
    { "USLEEP_AFTER_US", Trigger::NonEmpty }, { "USLEEP_GAP_US", Trigger::NonEmpty }, { "USLEEP_REAL_US", Trigger::NonEmpty },
    { "USLEEP_SPIN", Trigger::StartsWithOne },
    { "LATE_FLIP", Trigger::StartsWithZero }, { "LATE_VBLANK_MS", Trigger::NonEmpty }, { "VBLANK_QPC", Trigger::StartsWithZero },
    { "D3D12_VSYNC", Trigger::NonEmpty }, { "CRI_LEAD", Trigger::NotEqual, "12" },
    { "JSP_SPU_HASH", Trigger::NonZero }, { "JSP_SPU_DROP", Trigger::NonEmpty }, { "JSP_SPU_DELAY", Trigger::NonEmpty },
    { "JSP_SPU_JITTER_US", Trigger::NonEmpty }, { "JSP_SPU_JITTER_IMGS", Trigger::NonEmpty }, { "JSP_SPU_JITTER_SEED", Trigger::NonEmpty },
    { "SPURS_JC_DELAY", Trigger::NonEmpty }, { "SPURS_GUARD_EVENT", Trigger::StartsWithZero }, { "SPURS_CTX_PAD", Trigger::StartsWithZero },
    { "JSP_RENDER60_PADROW", Trigger::NonZero },
};
inline bool trigger_hit(Trigger t, const char* v, const char* arg = nullptr)
{
    if (!v || !*v) return false;
    switch (t) {
    case Trigger::NonEmpty: return true;
    case Trigger::NonZero: return v[0] != '0';
    case Trigger::StartsWithZero: return v[0] == '0';
    case Trigger::StartsWithOne: return v[0] == '1';
    case Trigger::NotEqual: return !arg || std::strcmp(v, arg) != 0;
    }
    return false;
}
// Lookup returns nullptr (or an empty string) for an unset name. Returns the first switch in effect, else nullptr.
template<class Lookup> const char* first_debug_switch(Lookup lookup)
{
    for (const DebugSwitch& d : kDebugSwitches) if (trigger_hit(d.trigger, lookup(d.name), d.arg)) return d.name;
    return nullptr;
}

// A key is synchronized when it is a registry field (matching the key name, e.g. "PIPE", "JSP_UNLOCK_ALL").
inline bool is_synchronized(const char* name) { Id id; return find_id(name, &id); }

// Values: canonical, one per synchronized field.
struct Values {
    std::array<uint32_t, kCount> v{};
    bool operator==(const Values&) const = default;
};
inline Values defaults()
{
    Values d;
    for (size_t i = 0; i < kCount; ++i) d.v[i] = kRules[i].def;
    return d;
}
inline bool in_range(Id id, uint32_t v) { const Rule& r = rule(id); return v >= r.lo && v <= r.hi; }
inline bool values_valid(const Values& x, Id* bad = nullptr)
{
    for (size_t i = 0; i < kCount; ++i)
        if (!in_range(static_cast<Id>(i), x.v[i])) { if (bad) *bad = static_cast<Id>(i); return false; }
    return true;
}
// The shared profile in force in schema 1: conservative, rollback off until the host asks for it.
inline Values conservative_profile()
{
    Values d = defaults();
    return d;
}

// What a host proposes. Caps accepts only the shared profile for the Live SharedProfile fields (anything else is Unsupported), so proposing
// the host's own Model detail, Object draw distance or Shadow range would refuse every match it hosts. The SharedProfile fields exist
// to hold every peer to one conservative value, so the host proposes jpss::conservative() for each Live one and
// keeps its own value for everything else (MatchRule fields are the host's to choose). Its own preference is untouched: it comes back when
// the session layer is removed (kRestoreBase). The Startup SharedProfile fields (PIPE, JSP_RENDER60) are set from the value the renderer
// actually started with by the overload in jsp_session_effective.h.
inline Values host_proposal(const Values& local)
{
    Values v = local;
    const jpss::Profile c = jpss::conservative();
    for (size_t i = 0; i < kCount; ++i) {
        const Id id = static_cast<Id>(i);
        jpss::Key k;
        if (rule(id).cls == NetClass::SharedProfile && rule(id).boundary == Boundary::Live && shares_jpss(id, &k)) v.v[i] = c.choices[static_cast<size_t>(k)];
    }
    return v;
}

// Canonical text of a value (what an environment or file reader would see), for the readers that still take text.
inline std::string value_text(Id id, uint32_t v)
{
    jpss::Key k;
    if (shares_jpss(id, &k)) {
        const jpss::Rule* r = jpss::rule(k);
        return v < r->count ? r->values[v] : "";
    }
    return std::to_string(v);
}

// FIX (rollback determinism): these modes describe what a peer already runs. The host compares them without applying an overlay.
enum class TickMode : uint8_t {
    AudioLock, CriLock, CriPerTick, GuestClock, ThreadRegs, ReplayClock, Start, SparseSaving,
    SnapshotLs, SnapshotIo, SnapshotSuspend, SnapshotExclude, HashCount, HashStart, HashScene, HashRngPtrs, HashSetup, HashCamCache, HashFighter,
    SnapshotSite, SnapshotSiteMs, FsExact, FsMid, LwcondWake, LoaderWait, SnapshotSiteIdle, SnapshotQuiesceFibers, SnapshotSiteRefuseMs,
    Count
};
inline constexpr size_t kTickModeCount = static_cast<size_t>(TickMode::Count);
inline constexpr std::array<const char*, kTickModeCount> kTickModeSuffixes{{
    "AUDIO_TICKLOCK", "NET_CRI_LOCK", "NET_CRI_PER_TICK", "NET_GUEST_CLOCK", "NET_THREAD_REGS",
    "STEP_TURBO", "ROLLBACK_START", "ROLLBACK_LIMITED_SAVING",
    "SNAPSHOT_LS", "SNAPSHOT_IO", "SNAPSHOT_SUSPEND", "SNAPSHOT_EXCLUDE",
    "FIGHT_HASH", "FIGHT_HASH_START", "FIGHT_HASH_SCENE", "FIGHT_HASH_RNG_PTRS", "FIGHT_HASH_SETUP",
    "FIGHT_HASH_CAM_CACHE", "FIGHT_HASH_FIGHTER",
    "SNAPSHOT_SITE", "SNAPSHOT_SITE_MS", "NET_FS_EXACT", "NET_FS_MID", "LWCOND_WAKE",
    "NET_LOADER_WAIT", "SNAPSHOT_SITE_IDLE", "SNAPSHOT_QUIESCE_FIBERS", "SNAPSHOT_SITE_REFUSE_MS"
}};
inline std::string tick_mode_key(TickMode mode)
{
    return std::string(mode == TickMode::LwcondWake ? "PS3_" : "JSP_") + kTickModeSuffixes[static_cast<size_t>(mode)];
}

inline uint8_t read_tick_mode(TickMode mode, const char* text)
{
    switch (mode) {
    case TickMode::CriPerTick: {
        const long n = text && *text ? std::strtol(text, nullptr, 10) : 2;
        return n < 1 ? 1 : n > 4 ? 4 : static_cast<uint8_t>(n);
    }
    case TickMode::Start: return !text || std::strcmp(text, "fight") != 0;   // 0 = fight HUD, 1 = camera anchor
    case TickMode::SparseSaving: return text && text[0] == '1';
    case TickMode::HashScene:
    case TickMode::HashRngPtrs:
    case TickMode::HashSetup:
    case TickMode::HashCamCache:
    case TickMode::HashFighter: return text && text[0] == '1';
    case TickMode::ReplayClock: return text && *text && text[0] != '0';   // rollback sets "1" at startup when unset
    case TickMode::SnapshotLs:
    case TickMode::SnapshotSite: return text && *text && text[0] != '0';
    default: return !text || text[0] != '0';
    }
}

inline constexpr int tick_mode_bytes(TickMode mode)
{
    if (mode == TickMode::SnapshotExclude) return 8;
    if (mode == TickMode::HashStart || mode == TickMode::HashCount || mode == TickMode::SnapshotSiteMs || mode == TickMode::SnapshotSiteRefuseMs) return 4;
    return 1;
}

inline bool valid_tick_mode(TickMode mode, uint64_t value)
{
    if (mode == TickMode::SnapshotExclude) return true;   // 0 = no effective exclusions; otherwise a fingerprint of the removed pages and byte masks
    if (mode == TickMode::HashStart || mode == TickMode::HashCount || mode == TickMode::SnapshotSiteMs || mode == TickMode::SnapshotSiteRefuseMs) return value <= UINT32_MAX;
    return mode == TickMode::CriPerTick ? value >= 1 && value <= 4 : value <= 1;
}

struct TickModes {
    std::array<uint64_t, kTickModeCount> values{
        1, 1, 1, 1, 1, 1, 1, 0,            // audio, clocks, registers and session start
        0, 1, 1, 0,                        // snapshot coverage
        1000000, 1, 0, 0, 1, 0, 0,         // hash window and coverage
        1, 50, 0, 0, 0, 0, 0, 1, 0        // restore sites, file and fiber barriers, the restore refusal deadline
    };
    uint64_t& operator[](TickMode mode) { return values[static_cast<size_t>(mode)]; }
    uint64_t operator[](TickMode mode) const { return values[static_cast<size_t>(mode)]; }
    void effective_cadence()   // split cycles only run when both locks are enabled
    {
        if (!(*this)[TickMode::AudioLock] || !(*this)[TickMode::CriLock]) (*this)[TickMode::CriPerTick] = 1;
        if (!(*this)[TickMode::CriLock]) (*this)[TickMode::FsExact] = 0;
        if ((*this)[TickMode::CriPerTick] == 1) (*this)[TickMode::FsMid] = 0;
    }
};

// What one peer can honour, plus the rollback modes it already uses.
struct Caps {
    uint16_t schema = kSchema;
    uint32_t build = 0;            // simulation build/content fingerprint: must be equal on all peers
    bool rollback = true;          // this build contains the rollback netcode
    uint32_t epoch = 0;            // per-join counter chosen by the client; binds repeated/late messages to one join
    bool debug_active = false;     // a debug-only switch is set on this peer (see kDebugSwitches); sessions refuse it
    TickModes tick_modes;
    std::array<uint32_t, kCount> lo{}, hi{}, mask{};
    Caps()
    {
        for (size_t i = 0; i < kCount; ++i) {
            lo[i] = kRules[i].lo; hi[i] = kRules[i].hi; mask[i] = kRules[i].supported;
        }
    }
    bool supports(Id id, uint32_t v) const
    {
        const size_t i = static_cast<size_t>(id);
        if (v < lo[i] || v > hi[i]) return false;
        return mask[i] == kAnyValue || (v < 32 && (mask[i] & (1u << v)));
    }
};

} // namespace jpsm
#endif
