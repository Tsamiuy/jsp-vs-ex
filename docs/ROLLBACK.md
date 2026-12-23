# Rollback netcode: how it works and how this port does it

Status: **experimental, opt-in.** A first version for two PCs connected by IP address is in the build, off unless you turn
it on ([section 5](#5-try-it-experimental-direct-ip-rollback)). Turned off, the game runs exactly as before. Today's
online play is still the game's own Online Battle over a [re-psn](https://github.com/undecuple/re-psn) server
([ONLINE.md](ONLINE.md)). That uses the game's original peer-to-peer code, not rollback. This page explains rollback in
general, then how this port adds it, what it is built on, and what we fall back to. The roadmap item is
[ROADMAP.md, section 4](ROADMAP.md).

## 1. What rollback netcode is

In a fighting game every player's machine runs the whole match. Only the **inputs** (buttons and sticks) travel over the
network, never the fight itself. The hard part is that a remote player's input for a frame arrives some milliseconds late.

There are two ways to deal with that.

**Delay-based netcode** holds the game back until both inputs for a frame have arrived. Every local input is delayed by
the network latency, so the game feels sluggish, and any stall stops it.

**Rollback netcode** never waits:

1. Each frame, your own input is used at once.
2. For the remote player, the game **predicts** the input. The usual guess is "the same as last frame", which is right most
   of the time, because buttons are held for many frames.
3. The game keeps a **snapshot** of the fight state for each recent frame.
4. When the real remote input arrives and differs from the guess, the game **rolls back**: it loads the snapshot of that
   frame, replays the frames from there with the correct inputs, and shows the corrected present. This happens within one
   frame, so the player sees at most a small correction instead of lag.

Most implementations also add a small fixed input delay (1 to 3 frames) to make rollbacks shorter and rarer.

```mermaid
sequenceDiagram
    participant A as Player A's game
    participant B as Player B's game
    Note over A,B: frame 100
    A->>A: use A's input, predict B = last input
    A->>B: send A's input for frame 100
    B->>A: send B's input for frame 100 (arrives during frame 102)
    Note over A: frame 102: B's real input for 100 differs from the guess
    A->>A: load the snapshot of frame 100
    A->>A: re-run frames 100, 101, 102 with B's real input (no drawing)
    A->>A: draw frame 102 as corrected
```

Rollback only works if three things hold:

- **Determinism:** the same starting state and the same inputs must give exactly the same result on every machine, every
  time. Any hidden input (a clock, a random number not shared, a thread running at a different speed) makes the games drift
  apart.
- **Save and load:** the fight state must be saved and restored quickly, every frame, completely.
- **Fast re-simulation:** replaying several frames must fit inside one frame's time, without drawing them.

## 2. How it fits J-Stars Victory VS+

### What the game already gives us

| Property | What we found | Why it matters |
|---|---|---|
| Fixed step | The game runs its fight simulation at a fixed 30 ticks per second, one step per loop, with no real-time clock read in the step | Rollback counts in ticks, and every machine steps the same way |
| One random number source | Fights draw from one xorshift128 generator, seeded per scene from a value stored in the match setup | We share the seed, so both machines draw the same numbers |
| No clock in fighter code | Fighter logic reads no wall-clock time | No hidden input |
| Pads read once per tick | Inputs enter the simulation at one place per tick | That is where remote inputs are fed in |
| Recorded inputs replay the same | Two runs with the same seed and the same per-tick inputs gave the same per-tick state hashes, with ticks counted from the fight's start. The fight starts a few ticks earlier or later from run to run, before any input matters. | The determinism check that rollback needs |

The original game's online mode (PSN) is not used for rollback. Rollback matches use the **local versus mode**. The remote
player is fed in at the pad layer, as if a second controller were plugged in. The original online menus stay as they are
for re-psn play.

### The plan

```mermaid
flowchart LR
    subgraph PC_A[Player A's PC]
        PadA[Local pad] --> Sess[Rollback session<br/>GekkoNet]
        Sess -->|inputs for tick N| Pads[Pad layer of the port]
        Pads --> Sim[Game simulation<br/>30 ticks/s]
        Sess -->|save / load requests| Snap[Snapshot module<br/>of the port]
        Snap <--> Sim
        Sim --> Draw[Draw the frame]
    end
    Sess <-->|inputs only| Net[Transport:<br/>direct UDP, then relay]
    Net <--> PeerB[Player B's PC<br/>same parts]
```

Each tick:

1. The port reads the local pad and hands it to the **rollback session**. The session sends it to the other players and
   returns the inputs to use for this tick: real ones where they have arrived, predicted ones where not.
2. If a late input contradicts an earlier prediction, the session asks the port to **load** the snapshot of that tick and
   **advance** again with the corrected inputs, without drawing, up to the current tick.
3. The session asks the port to **save** the state of the new tick.
4. The game draws the current tick.

The session library does the bookkeeping: inputs, prediction, when to roll back, and how far. The port does the
game-specific part: feeding inputs at the pad layer, saving and loading the fight state, and advancing a tick without
drawing.

### Saving the fight state: two routes

| Route | What is saved | Pros | Cons |
|---|---|---|---|
| **A: guest memory** | The game's memory, as the port's runtime holds it: program data, thread stacks and the heap, minus the regions that the graphics side reads while the game runs | Needs no knowledge of the game's objects; it misses nothing that lives in memory | Large. The heap alone is about 135 MB, too much to copy every tick. A shipping version would copy only the pages that changed since the last save. |
| **B: the game's own fight state** | Only the objects that make up a fight: the random number generator, the match setup, fighters, cameras, projectiles and so on | Small and fast | Every piece must be found and understood first, and missing one causes a desync |

We prototype **route A first**. It answers the real questions with numbers: does a restore plus a replay give the same
per-tick hashes, what does a save and a restore cost, and how much memory changes per tick. If it fails, the first
mismatching hash component tells us which piece of state is missing. Route B, or route A made incremental, is chosen from
those numbers.

What route A must handle besides memory: the main thread's registers at the save point, other game threads (they must be
idle or parked at the same point), and host state outside guest memory (timers, audio, files). The prototype keeps the
graphics, audio and file state out of the snapshot. The fight does not read them, so they must not be rewound.

### Higher frame rates

A planned display option draws at 60 frames per second by interpolating between 30 Hz simulation ticks. Rollback stays at
the 30 Hz tick: the extra frames are drawing only. A native 60 Hz simulation would double the rollback cost and is not
planned for rollback play.

## 3. What we use, and what we fall back to

```mermaid
flowchart TD
    Lib{Rollback session library}
    Lib -->|primary| Gekko[GekkoNet<br/>C/C++, BSD-2-Clause<br/>pluggable network adapter, spectators]
    Lib -->|fallback 1| GGPO[GGPO<br/>C++, MIT, the original SDK<br/>needs a patch to run over our transport]
    Lib -->|fallback 2| GGRS[GGRS<br/>Rust, MIT or Apache-2.0<br/>only if a Rust toolchain becomes acceptable]
    Tr{Transport}
    Tr -->|first| UDP[Direct UDP]
    Tr -->|when direct fails| Relay[Relay through the re-psn server]
    Tr -->|later, candidate| Iroh[iroh: dial by key,<br/>hole punching, relay fallback]
    State{Fight state}
    State -->|prototype| RA[Route A: guest memory]
    State -->|shipping| RB[Route A incremental or Route B,<br/>chosen by measured numbers]
```

| Part | Primary | Fallback | Why |
|---|---|---|---|
| Session library | **GekkoNet** | GGPO, then GGRS | GekkoNet is C/C++ with no Rust toolchain, so the Windows build on players' PCs stays simple. Its network adapter is pluggable, so our transport sits under it without patching the library. It supports spectators with late join. It passed our acceptance test: it builds with MinGW, and a headless loopback test passed for 2 players, 2v2 with 5 % packet loss and jitter, a spectator rejoining, and determinism, natively and under Proton. GGPO is the most proven but has its own UDP code built in. GGRS needs Rust. |
| Transport | **Direct UDP** | The re-psn server's relay; later iroh | Direct is simplest and fastest. A relay covers players behind routers that block direct links. iroh (peer-to-peer by public key, with hole punching and its own relays) is a candidate. Before we can use it, its unreliable datagrams must be reachable from C, and its build cost on Windows must be acceptable. |
| Matchmaking and lobbies | **re-psn** | | The same server the game's own Online Battle already uses here |
| Fight state | **Route A** prototype | Route B | See section 2 |

Rollback inputs go out every tick as small unreliable packets. A lost packet is covered by the next one, which repeats the
recent inputs. Inputs never wait for a retransmit.

## 4. Steps and where we are

```mermaid
flowchart LR
    S1[1 Determinism<br/>replay check] --> S2[2 Library choice<br/>GekkoNet gate]
    S2 --> S3[3 Snapshot prototype<br/>route A in game]
    S3 --> S4[4 Shipping snapshot<br/>incremental A or B]
    S4 --> S5[5 Local loopback<br/>2 games, 1 PC]
    S5 --> S6[6 Two PCs<br/>direct UDP]
    S6 --> S7[7 Relay, lobby,<br/>spectators]
```

| Step | State |
|---|---|
| 1. Determinism | Done: two runs with the same seed and inputs gave identical per-tick state hashes from the fight's start |
| 2. Library | Done: GekkoNet passed the acceptance test above |
| 3. Snapshot prototype (route A) | Done for correctness. The first run missed the heap and did not match. With the heap saved, the game was restored 60 ticks back and replayed them, and every per-tick state hash matched the first pass. Saving the full 144 MB takes 15 ms and restoring it 23 ms, more than one 33 ms tick together, so copying everything each tick is too slow. Over those 60 ticks, 1,634 of 35,278 memory pages changed. |
| 4. Shipping snapshot | In the build, experimental: each tick saves only the memory pages written since the last save (Windows write watch) into a ring of the last 12 ticks |
| 5. Local loopback | Passed twice, on two successive development builds: two copies of the game on one PC, with 30 ms ± 10 ms of simulated network delay and a warm pipeline cache, played a Free Battle to tick 3329. The 3,299 compared ticks had equal state hashes on both copies, with 139 and 136 rollbacks and no desync. The second run compared 2,843 ticks, all equal, with 115 and 119 rollbacks |
| 6. Two PCs | Opt-in for testing ([section 5](#5-try-it-experimental-direct-ip-rollback)). One match has run on two PCs on one home network, meeting through a room on a re-psn server, with no desync (see [Tested so far](#tested-so-far)); a typed IP address has not been tried on two PCs |
| 7 | Not started |

What does not change: rollback play stays opt-in. The port connects only when you choose online play, and only to the
players or server you pick. Every gameplay option in a match is the same for all players.

## 5. Try it: experimental direct-IP rollback

This is for testers. Expect rough edges, and report what you see (with the support bundle) in an issue.

**Turn it on** on both PCs by adding lines to `play_settings.txt` (in the install folder, or
`%APPDATA%\JSP Fan Revival\`; the settings windows keep lines they do not know):

| Who | Lines |
|---|---|
| Host | `JSP_ROLLBACK=1` and `JSP_ROLLBACK_LISTEN=36200` (any free UDP port) |
| Client | `JSP_ROLLBACK=1` and `JSP_ROLLBACK_JOIN=<host IP>:36200` |

Remove the lines (or set `JSP_ROLLBACK=0`) to turn it off again. The same choice is also in the game's own menu: see
"Choose it in the game" below.

**Choose it in the game.** Port Settings (Options, the top row, above Control Settings; on by default, `JSP_PORT_MENU=0` hides it) -> Online. The first row is **Netcode**
(Left/Right):

| Netcode | What it is | Rows under it |
|---|---|---|
| Off | no online play | none |
| Delay (the game's own online) | the game's own netcode over re-psn or a community server (`repsn.ini` / `community.ini`, as before) | Method (re-psn / Community server), Server, Online name, Community preset |
| Rollback (experimental) | the rollback path of this section, two players, direct IP or through a re-psn room | Connection (Direct IP / re-psn), Role (Host / Join), then Port (host) or Host address (join) for direct IP, or Allow relay for re-psn |

Cross on Port, Host address, Server or Online name opens the pad letter picker the page already had. **Save (applies on
the next start)** writes the choice; Discard changes reads the files again; Circle leaves without saving. Under the rows
the page says which method is on and what this session runs against what is saved.

- One method at a time. Netcode is one choice, so the page never turns both on. Save writes the method that is going off
  first (Rollback: the online files, then `play_settings.txt`; Delay or Off: `play_settings.txt`, then the online files),
  so a failed or interrupted save never leaves both on.
- Rollback is stored in `play_settings.txt`: `JSP_ROLLBACK=1` plus `JSP_ROLLBACK_LISTEN=PORT` (host) or
  `JSP_ROLLBACK_JOIN=IP:PORT` (join). Turning it off writes `JSP_ROLLBACK=0` when the file already has the line or the
  environment holds `JSP_ROLLBACK` (the launcher's file line wins over an inherited variable, so a removed line could leave
  it on); otherwise the line stays absent. `0` is off for every reader. The remembered port or address stays (inert without
  `JSP_ROLLBACK=1`); other lines of the file are kept. The launcher turns every line into an environment variable before
  the game starts, so a variable set by hand does the same.
- Next start, always. The snapshot defaults are set before `main()` and the hooks are installed once at start-up, and the
  online files are read before `main()`; the page shows "This session: X. Saved: Y. Restart to apply." when they differ.
- A hand-edited pair (a non-zero `JSP_ROLLBACK` and the game's own online both on) is refused before `main()` by one decision
  (`jpno::resolve_env` in `jsp_net_online.h`, taken once both static constructors have run: the rollback one and the online
  boot of `jsp_online.cpp`, whose order is unspecified, so the last to arrive decides; the log line
  `[net] env decision: ...` shows the order). A refusal sets none of the rollback defaults, sets `JSP_ROLLBACK=0` and
  `JSP_NET_REFUSED=1` (for the pair it also removes `PS3_NET_ONLINE`), so neither runs: the game's own online needs
  `PS3_NET_ONLINE` in every gate (`np_psnr_enabled`, the net-control state, the host socket registration), so `PSNR_SERVER`
  and the other online keys stay inert without it. The page then shows "This session: refused" and, for the saved pair, Off
  with a message: it never picks for the player. Because the original value is gone after a refusal, saving Off or Delay
  while `JSP_NET_REFUSED` is set writes `JSP_ROLLBACK=0` even with no line in the file, so the next start is not refused
  again. The same decision refuses Rollback alone when there is not exactly one valid role key (it also sets
  `JSP_NET_REFUSED`). "Online on" is the runtime's own test: any value of `PS3_NET_ONLINE`, even `0`.
- A refused start is shown on screen, not only in the log: see "If rollback does not start" below.
- ASSUMPTION: the runtime reads `PS3_NET_ONLINE` lazily (after `main()`) and nothing in the jsp exe sets it later, so
  removing it before `main()` is enough; the thread registry's TLS callback still reads `JSP_ROLLBACK` at process attach,
  before any decision, and turns the registry on (bookkeeping only) even for a refused start.
- The Rollback choice is in every build of the port (the target always defines `JSP_ROLLBACK_BUILD`), release builds included.
- Both players need the same release. The two games compare a build id before the match and refuse a different one;
  the id comes from the release content (version, game region, glue sources and the patched toolkit's sources,
  `installer/port/jsp/jsp_build_id.cmake`), so two
  PCs that each built the same release agree. Before 0.5.1 it came from the compile time, so two installs refused each
  other. CMake prints it at configure ("Rollback build id"); the game logs it in the `[net] rollback opt-in` line.
- Mods (the mods folder, in progress): a set of gameplay mods is folded into that build id (the first 32 bits of SHA-256 of
  the id and the set's digest, `installer/port/jsp/jsp_mods_glue.h`), so two games match only with the same release and
  the same gameplay mods; with no gameplay mod the id is unchanged. Gameplay mods that were listed but could not all be
  applied refuse rollback (`[mods] rollback refused`), and so does a copy of an archive a gameplay mod changes (the disc copy
  or an hdd0 install copy, all checked at start) that differs from the planned copy. Such a copy that the game first opens
  later stops a rollback session that has not sent its settings Hello yet (`[net] rollback refused: the mod set does not
  run as listed`); a session already past it is not ended. The game logs the folded id as
  `[mods] set: gameplay digest ..., net build 0x... (stock 0x...)`. Host-tested, not yet run in a game.
- Not covered: the page has not been run in the game and there is no screenshot of it (layout is from the code: rows at
  pitch 40, 188 + 40 i; the longest new strings are 38 characters at scale 1.0 and were checked by the host test); the
  start decision and the refusal are host-tested and the wiring is compile-checked, not run in a game; hostnames in the join
  address are not accepted (IPv4 only, like the direct-IP join).

**Network:** the host receives on that one UDP port. On a home network that just works; over the internet the host must
forward the UDP port on the router (and allow it in the firewall). The client needs no open port. There is no lobby yet.
Over re-psn instead of a typed address (with an optional relay): see "Rollback over re-psn" below.

**What happens:**

1. Both games start as usual. Once each has finished starting up, the client connects to the host. The client shows
   *Waiting for host...* and the host *Waiting for client...*; F9 cancels.
2. The host's match rules (input delay `JSP_INPUT_DELAY`, 0 to 8 ticks, default 2; the reconnect grace time
   `JSP_NET_GRACE_S`, 1 to 30 s, default 5; the match timer) are sent to the client for this match only. The client shows
   *Settings received: controlled by host*. Your own settings come back when the match ends; nothing is saved. Settings that
   only apply at start-up must already be the same on both PCs (for example the KO count, the 60 fps drawing mode, and the
   cheats, which must be off); otherwise the match does not start and both PCs show which setting differs.
3. Both players set up the same **Free Battle** fight on their own PC: menus and character select are not linked yet. The
   rollback session starts at the first tick of the fight. The host plays as player 1, the client as player 2.
4. During the fight only inputs travel. If no input arrives for over a second the screen shows *Reconnecting... N s*;
   holding F9 for 1.5 s ends the match. If the other PC stays silent past the grace time (5 s by default), the match ends
   with *Opponent disconnected*. A detected desync ends the match too. After any of these the fight continues offline on each PC.
5. Sound is tied to the game tick, so both PCs' sound library acts on the same ticks. Each tick the mixer is allowed its 6.25
   blocks and the library's sound server runs at that tick's time. The server's manual asks for 60 runs a second, and one run per
   30 Hz tick is half of that. The tick's blocks are now mixed
   in `JSP_NET_CRI_PER_TICK` parts (default 2, 1 to 4; 1 is the old single run) with a server run after each part, at the tick's time
   minus the rest of the tick, so every PC and every re-run makes the same steps. Both PCs must use the same value: it is compared
   before the match, and a difference stops the match start with `JSP_NET_CRI_PER_TICK differs (host ..., peer slot ... = ...)`.
   It only applies while the audio lock and the sound-server lock are both on (they are, unless a test switch turned one off).
   These waits now end the match for both players instead of being logged and passed over: the lock cannot start (a start now needs the
   mixer's acknowledgement within the same 250 ms as the previous lock's last block and the notify receivers), the mixer does not finish
   a part of a tick within 250 ms, the lock refuses a part, the sound server does not come back from a cycle within 250 ms (or does not
   park within 1.5 s at the start), or the sound library's file threads or SPU jobs are still busy after 500 ms before or after a cycle. The
   screen shows *Rollback session ended: ...* (or *could not start*), and the other PC is told the reason by a Cancel that repeats every
   100 ms over the same 5 s as before. Everyday stalls of that size can therefore end a match: an audio device change or re-open, the
   PC going to sleep, a starved audio thread, a long disk stall, and now a file loader or file thread that is not idle within the limit of up to 3 s. The re-run ticks after a rollback run the same parts and cycles (their
   cost has not been measured), and the idle check counts a notify queue whose lock is contended as busy. Rollback audio locking is Windows
   only (as the tick-locked audio always was): other systems' mix thread never acknowledges a lock. Host-tested (the allowance rules, the
   game-side loop against the patch's header, the stalled sound server and file threads); built and run on no machine yet, not run in a
   game, not heard, not tried between two PCs.

**Known limits (experimental):**

- Free Battle only, one player per PC (two players on two PCs). The session layer handles up to four players on two PCs,
  but the game side is not wired for it yet.
- Barely tested on two PCs: one match on one home network, through a re-psn room (see [Tested so far](#tested-so-far)).
  Two copies on one PC have passed two Free Battle runs with rollbacks and no desync (see step 5 above).
- A warm pipeline cache is recommended: on a first launch, building the graphics pipelines can take seconds per frame,
  which stalls the session. Play an offline fight first on each PC.
- Workaround to replace: the snapshot waits for the game's frame threads to pause before each save; if they have not
  paused within 15 s of waiting between two session updates, the match ends as hung. The session keeps its connection
  alive while it waits.
- Menus, character and stage selection are not synchronized; both sides must pick the same fight.
- Every rollback match uses the same fixed random seed (the host's own seed is not applied yet).
- An earlier freeze after a rollback (an SPU job running across the saved tick) is now avoided by waiting for the job
  server before each save; it has not recurred in the runs above.
- When a match ends early (disconnect, desync, F9), the fight continues offline; there is no return to the menu for both.
- The log grows quickly while a match runs (per-tick lines for checking); a support bundle includes it and the one of the launch before, and its `facts.txt` sums up the `[net]` lines (started or refused, path, synchronized, rollback and desync counts, the last status line of the [status badge](#rollback-status-badge)) before the size cap shortens the log.
- Rollback over re-psn has run once against a real server, on one home network; it has not been tried across real routers, and the relay has not been used yet (see its section below).

### When a restore cannot be made safe

These guards only exist inside a rollback match (`JSP_ROLLBACK=1`); none of them runs in the offline game. They were written from field
failures where a rollback went ahead while one of the game's helper threads was in the middle of a job. Their rules are host-tested;
none has run in a real match from this code yet.

- **A restore that cannot be made safe is refused.** Before a restore the snapshot gate checks that every helper thread is parked where it
  was at the saved tick (`JSP_SNAPSHOT_SITE`, on in a rollback match). Threads whose name starts with a prefix in `JSP_SNAPSHOT_SITE_SAFE`
  (default `CRI`, any letter case: the sound library's threads, whose moves came back within the 50 ms in the logs we have) keep the short
  give-up (`JSP_SNAPSHOT_SITE_MS`, 50). Any other moved thread that is parked at another wait site has finished or changed its job and cannot
  come back: it is refused at that point. One that is still running is waited for, unfrozen between freezes, for up to
  `JSP_SNAPSHOT_SITE_REFUSE_MS` (1500 in a rollback match; `0` gives every thread the short give-up as before). The exception is a thread
  that was **idle** at the save (its save-time wait is the file loader's, the job server's, the job workers' or the video server's idle wait)
  and is inside a job now: it comes back to that wait when the job ends, so it gets the long wait too, not the early refusal
  (`JSP_SNAPSHOT_SITE_IDLE=0` removes this). The opposite case (busy at the save, idle now) cannot come back and is still refused at once; the
  loader barrier below makes the saves see the loader idle, so this case is rare, but it can still end a fight. A desync is
  possible too if a job the loader started and finished after the save is not undone by the restore. When the restore
  is refused, no memory is touched (`[snap] site ... REFUSED after N ms`, with the reason), the fight ends with "rollback refused", the
  snapshot is not marked failed (the next match in the same process can roll back), and the other PC is told by the failure message and
  re-arms as after any failure. The refuse time is one of the settings both PCs compare before a match: two PCs with different values are
  refused with the key named, because they would answer the same restore differently; so is `JSP_SNAPSHOT_SITE_IDLE`. `JSP_SNAPSHOT_SITE_SAFE`
  changes the restore outcome of one PC only and is not compared, so it counts as a test switch: it applies only with
  `JSP_ROLLBACK_ALLOW_DEBUG=1` (otherwise the default applies and one `[snap] ... ignored` line says so).
- **A NULL-call loop ends the match at once** (`JSP_NET_NULLCALL_GUARD`, on; `0` turns it off). A guest thread that makes 32 NULL
  indirect calls (or calls to a target that can never be a function: below `0x10000`, or misaligned outside the mapped data range) between
  two tick boundaries is looping on a broken object; the toolkit returns from each such call, so it never ends. The snapshot gate gives up
  on it at once instead of waiting its whole budget, the match ends with one `[net] NULL-call loop` line (printed from whichever path sees
  it first: the boundary, or the commit or rollback the gate stopped) and the other PC is told. A gate that stopped this way is treated like
  a refusal, not as a snapshot failure: memory and the ring are untouched, the threads run again, and the next match in the same process
  starts with a fresh baseline. A bad target is skipped (register 3 untouched, as the toolkit's unresolved path leaves it) so the toolkit's
  own "stuck calling" exit cannot end the process first. **The guard only ends the match: it does not repair anything, and the cause of the
  loop (a thread working on a job queue that was rewound under it) is still there.** The register hold below fixes the cause found so far
  (the sound library's threads); the guard stays as the net under it. The guard keeps the game's own indirect-call hook as its chain and installs itself again at each match start
  if another hook replaced it (it logs this); a hook that replaced ours must not chain back to ours.
- **A desync is named on every PC.** A Desync in the same batch of session events as a Disconnected is handled first, and the session is
  polled once before the abort so every peer receives this PC's checksum while it is still connected and logs the same DESYNC line with
  both hashes.
- **Skipped helper-thread register write-backs are logged** per thread (tick, thread, the wait it was in then and now).
  `JSP_NET_REGS_SKIP_FAIL=1` (off) ends the fight on one.
- **The helper threads are held while their registers are saved and written back** (`jsp_thread_hold.h`, Windows; on in a rollback
  match). The sound library's threads run on other host threads while the main thread copies their registers, so a save could read a
  half-updated set and a write-back could land on a thread that had moved on: that was the cause of the "stuck calling 0x0000000F" loop.
  Both now run with those threads suspended. A write-back is also skipped when a thread's stack depth (r1) is not the one it had at the
  save, as well as its wait site (`[net] helper thread registers NOT written back: ... parked at the same call site at another stack depth`). A thread that could not be suspended is counted, its write-back is
  skipped and logged (`NotHeld`), and the match goes on unless `JSP_NET_REGS_SKIP_FAIL=1`. `JSP_NET_REGS_HOLD=0` (hold off) and
  `JSP_NET_REGS_RACE_US` (a test delay inside the copy) are test switches: honoured only with `JSP_ROLLBACK_ALLOW_DEBUG=1`.
- **The file loader is at its idle wait at every tick boundary** (`JSP_NET_LOADER_WAIT`, on in a rollback match; `0` turns it off). The
  game's loader thread (`sp_file_server_load_thread`) runs its jobs on its own time, so one PC could finish a job a tick before the other,
  or in the middle of a save. At the top of each boundary, before the session update where a tick is saved or a rollback restored, the
  game **waits in place** (1 ms sleeps, the session polled) until the loader is back at its idle wait with no job posted **and** the sound
  library's file threads and SPU jobs are idle, in the same pass (the loader is looked at once more after the file wait). **A tick is never run
  or saved with any of them busy, and there is never a frame without a tick because of it**: such a frame would flip and move the game's
  vblank count, and a slow PC would drift from the other. The limit is for the whole boundary, hold included (a loader that is idle for one look and busy again does not restart it), and the file wait inside it is shortened to what is left of it. The wait ends at the limit, then the match ends for both players
  (`Rollback session ended: the file loader stayed busy for N s (at 0x...)`, the peer told as for an audio failure). The limit is 3 s at most
  and 1.5 s under the match's grace time (`JSP_NET_GRACE_S`, default 5 s, agreed by both PCs), never below 0.5 s. The peer's disconnect
  timer is reset by any packet it receives; this PC keeps polling during the wait and its keepalive thread sends the same health packets, so
  the peer does not time out. The peer predicts up to 8 ticks ahead and then waits; the frame clock's own no-flip failure is 60 s. A closing
  window, an already failed session or the cancel key (F9 held) stops the wait; events that arrive meanwhile (a disconnect, a desync, a KO)
  are handled once, right after it. The window itself keeps answering during the wait (its own thread pumps its messages, toolkit patch 7937,
  on by default); the picture stands still for at most the limit. A slow disk gives a hitch; a hang ends the match, and the end line names
  where the loader stood (its call site, wait kind and job word). A wait over 250 ms is logged once per match with the longest time. The
  loader thread is looked up again whenever its id is gone or renamed (an ended loader waits for nothing), and the file threads are looked up
  again when a thread appears that the last scan did not see. **Not ruled out:** a job that waits for something only the held main thread
  provides (the game's loader state machine is stepped by the main thread): the wait would then run to the limit and end the match. The value
  is compared before the match like the other settings.
- **The sound barrier tests exactly whether the file threads are idle** (`JSP_NET_FS_EXACT`, on in a rollback match; `0` = the earlier
  test). The sound library's file threads may sit in their wait with a request already posted (the toolkit polls that wait every 1 ms), so
  "in the wait" is not "idle". Toolkit patch 7950 counts every lwcond signal and the count each wait went in with, patch 7951 counts SPU
  job starts; a thread counts as idle only if no signal came after its wait began and no SPU job started during the barrier. The wait
  before a sound-server cycle and the one after it keep the 500 ms bound and end the match like the other audio waits. The same wait also runs
  once before the session update (in the in-place wait above), where a tick is saved or a rollback restored, so that a save of tick T cannot
  catch a file thread still working on what tick T - 1 posted (the wait after the update alone left that open). With the exact
  test on, the wait right after the first of two cycles in a tick is skipped (`JSP_NET_FS_MID=1` keeps it): the wait before the second
  cycle covers it. `PS3_LWCOND_WAKE=1` (off) makes a waiting thread wake on its signal instead of after its 1 ms sleep (patch 7952).
  `JSP_NET_FS_EXACT`, `JSP_NET_FS_MID`, `PS3_LWCOND_WAKE` and `JSP_NET_LOADER_WAIT` are tick modes: two PCs with different values (or a
  PC on a build without them, which reports the off values) are refused with the key named.
- **The freeze leaves GPU driver threads running** (`JSP_SNAPSHOT_SKIP_DRIVER`, on; `0` freezes them). A thread whose start address is in
  a GPU user-mode driver or the D3D runtime, or whose description is "D3D Background Thread", waits long to be suspended at idle priority
  and held a freeze for tens of milliseconds. The graphics backend copies guest memory into D3D's own buffers on its own threads and never
  hands guest memory to D3D, so a driver thread only touches the driver's memory (the reasoning is in `jsp_snapshot_hostthr.h`; it has not
  been proved on a game run), and the frozen-interval write check still watches the saved pages. This default also applies to a snapshot
  run without rollback (`JSP_SNAPSHOT=1`).
- **A poll before the final-frame skip test** (`JSP_ROLLBACK_SKIP_FINAL=1`, opt-in): the session is polled once per iteration before the
  test that skips the snapshot of a frame no later rollback can reach, so a remote input that arrived during the tick counts. The match
  end line `[net] predicted saves confirmed after: ...` shows how many ticks the saves of predicted frames took to become final.
- **Not covered:** `JSP_SNAPSHOT_GATE=ev` (the event gate) has no refusal, stop or site-wait handling; the snapshot refuses to start with it
  under a rollback session, so it only exists in snapshot-only measurement runs.

### Pacing two PCs: input delay, time sync, prediction window, stalls

Inside a rollback match only (`JSP_ROLLBACK=1`); the offline game and the game's own Online Battle do not run any of this. Everything in this
list changes **when** a PC waits or which frame its own inputs are stamped with, never which inputs a tick simulates (every input travels with its
frame, so both PCs simulate the same ones), so these keys are **not** compared between the two PCs and not part of the settings handshake
(`kSchema` stays 8). They are listed as local pacing keys in `jsp_session_registry.h` (`kLocalPacing`), and `bash installer/tools/session_manifest_test.sh`
fails when `adapt_settings` reads a key that is neither listed there nor a gated test switch, or when a listed key is a registry field or a debug
switch. The one value here that does change what is simulated, the start delay `JSP_INPUT_DELAY`, stays a host-proposed setting (default 2, unchanged).

- **A deadband on the input delay** (`JSP_INPUT_DELAY_AUTO_DEADBAND_MS`, 4). A reading raises the delay only when the need is more than the
  current ticks x 33.3 ms + 4 ms, and votes to lower it only when the lower tick count covers the need + 4 ms. Before, a link whose need sat
  right on a tick line (66 to 68 ms) changed the delay back and forth every few seconds. `0` removes the band.
- **No depth trigger while the time sync is stretching for a slower PC** (`JSP_INPUT_DELAY_AUTO_DEEP_STRETCH_US`, 9000 us, about 3.1 frames ahead; `0` = never skip). The
  deep-rollback trigger raised the delay and held it for 20 s each time; against a PC that runs at 20 ticks a second that renewed the hold for
  minutes at 4 ticks. While this PC's clock really applies a stretch above the limit (the largest in about the last second), the trigger
  raises and holds nothing and logs `input delay N kept: ... stretches its ticks ... for a slower peer` (the first time in a match, then
  every 20th).
- **A slow-link start** (`JSP_INPUT_DELAY_AUTO_SLOW_START=1`; **off** unless set; `_SLOW_START_MS` 100, `_SLOW_START_DELAY` 3,
  `_SLOW_START_SAMPLES` 3). From the sync until the first reading at 4 s, the smallest measured round trip decides once: 100 ms or more raises
  this PC's delay to 3 at once (never lowers). Each PC decides alone. Not measured on two PCs; a simulation suggested it helps near 100 ms.
- **The time sync follows a slow PC** (`JSP_TIMESYNC_GAIN_US` 5000, `JSP_TIMESYNC_MAX_US` 25000). The PC that runs ahead stretches its next tick
  period. Up to 1.5 frames ahead the stretch is what it was (1 ms a frame, 1 ms at most, so two equal PCs are unchanged); beyond that each
  further frame ahead adds the gain, up to the maximum, so a PC that runs at 20 ticks a second is followed instead of the other PC waiting at the
  prediction window and rolling back every tick. `JSP_TIMESYNC_GAIN_US=1000 JSP_TIMESYNC_MAX_US=2000` is the earlier rule up to 2.5 frames ahead.
  The frame clock applies at most 50000 us a tick and `JSP_TIMESYNC_MAX_US` is clamped to that same number (`jpdr::kTimesyncCapUs`; the
  clock used to cut every stretch at 2000 us), and the depth trigger and the audio are given the stretch the clock actually took. The audio
  output (patch 3008) can play only 8 % of a tick as feed-forward, so it is told at most 2666 us; a longer tick shows up as late blocks, which
  its slow pace (3009, 3012) follows with a short concealed gaps are possible while its buffer adapts, and it recovers when the tick returns
  to normal; this has been worked out from the code and has not been measured on this build. The limit of the depth trigger sits above anything a healthy pair reads: GekkoNet's frames ahead is half the difference of the two
  PCs' (frames behind the other PC's received input frame + own input delay). That received frame carries the other PC's delay, so the delay
  difference counts whole: equal links read about 0 and input delays 1 and 4 read 3.0 frames, 8500 us, under the limit; route asymmetry on top
  is not covered. A PC at 20 ticks a second reads 4 to 5 frames and is skipped. **Limit:** a PC that is only slightly slow (about 25 ticks a
  second, roughly 6700 us) is under the limit, so it is not skipped and keeps the raise-and-hold behaviour.
- **The prediction window** (`JSP_ROLLBACK_PREDICTION`, 1 to 8, default 6) is unchanged from before; it is listed with the others as local.
- **A stall ends the match on both PCs with its reason.** When the frame clock gives up on the guest (no flip or no vblank taken for 60 s) the
  keepalive worker ends the session. The pump thread now sends the handshake Cancel (`SessionFailed`) as soon as the match is running, is not
  the bench, the session has failed **and** the frame clock has failed (`jsr::stall_cancel_due`), once per match; the boundary's own end
  sends it only when the pump thread has not. The other PC then shows the same cancelled-match text instead of a plain "Opponent disconnected".
  Before, the Cancel left only from the main thread's boundary, which a frozen game thread never reaches.
- **`JSP_TEST_SLOW_MS`** (a copy sleeps this many ms at every session update, to play a slow PC in a two-copy run) is a gated test switch: it applies
  only with `JSP_ROLLBACK_ALLOW_DEBUG=1`.

With no switch set, a rollback match now runs the deadband (4 ms), the depth-trigger stretch limit (9000 us), the stronger time-sync
stretch (above 1.5 frames ahead, now really reaching the frame clock) and the pump-thread Cancel; the slow-link start is off. Nothing outside a rollback match changes. Their
rules are host-tested (`net_delay_rule_test.sh`, `stall_rule_test.sh`, `net_debug_gate_test.sh`, `session_manifest_test.sh`); none has run in a
match from this code.

### Rollback status badge

Opt-in, off by default (display only). With `JSP_ROLLBACK_BADGE=1` in `play_settings.txt` (the launcher passes the line on, as
for every key; there is no box in the launcher or row in Port Settings yet), a running rollback match shows one small line in
the top-left corner, above the fight HUD's top bar:

`Rollback | direct | delay 2f | last 3f`

| Part | What it is | Where the value comes from |
|---|---|---|
| path | `direct`, or `relay` when the match goes through the re-psn server; `-` before it is known | direct IP is always direct; over re-psn, the path the rendezvous chose |
| delay | the input delay of this match in game ticks (30 per second) | the host's `JSP_INPUT_DELAY`, sent to the client in the settings handshake, so both PCs show the same |
| last | how many ticks the last rollback went back and ran again; `-` before the first | counted by the port each time the session rolls back |

The text is rebuilt at most four times a second and redrawn only when it changes. It uses the game font of the port's overlay
(ASCII only, hence `|` and not a middle dot) on the same overlay layer as the match messages (*Reconnecting...*, *Opponent
disconnected*), which stay at the bottom left; the badge goes away when the match ends. The switch is read once at start-up.

Whether the switch is on or off, the game writes the same values to its log: `[net] status badge: on` (or `off`) at start,
then `[net] status: path direct, delay 2f, last rollback 3f, largest 7f, rollbacks 12` every 30 s of a match and once when it
ends. A support bundle's `facts.txt` shows, in its Netcode section, whether `JSP_ROLLBACK_BADGE` is on in the settings and, for
each of the last two launches, the last status line (program words and numbers only: no address or name).

What has run and what has not: the text, the values, the refresh gate and the layout have a host test
(`bash installer/tools/net_badge_test.sh`, which also checks that the bundle reads every status line the game can write), the
bundle's summary is tested in `installer/tools/support_bundle_test.py`, and the game code is compile-checked (MinGW-w64). **The
badge has not been seen on screen yet:** no game was run with it. The place above the top bar was measured on a fight screenshot
of the original HUD size; it was not checked against every stage, a smaller HUD size or the training screen. If another part of
the port closes the overlay layer during the match, the badge is drawn again within a quarter of a second; a part that draws
its own page on that layer while a match runs would lose it when the badge text changes (none is known to do so during a fight).

### Rollback over re-psn (experimental)

Instead of typing an address, the two players can meet in a room on a re-psn server (the same server and online name as the
game's own online, `repsn.ini`; see `docs/ONLINE.md`). **It has run once against a real re-psn server, with two PCs on one
home network (see [Tested so far](#tested-so-far)). It has not been tried across real routers (NATs), and the relay has not
been used yet.** Host tests also run it against a fake server that speaks the server's documented wire format (below).

**Start both games at about the same time.** Each game looks for the other one for 2 minutes (120 seconds, the
same for both roles), counted from when it has finished starting up, not from when you start it. Two games meet when they
finish starting up less than about 2 minutes apart (a little less: the host's connection and the 2-second list interval
count too). The joining game reads the room list again every
2 seconds until the host's room appears, so either game may start first; starting the host first is still best, because the
joining game then meets it at its first look. The host's room stays listed the whole time it waits. Start-up takes a
different time on every PC (the first start after an update builds the graphics pipelines), which is why the window is
2 minutes and not shorter. If one side gives up, close both games and start again.

**While they wait,** the main menu's top list shows a notice band ("Rollback: room open, waiting for the other player" or
"Rollback: looking for the host's room", with the seconds waited), updated every 10 seconds, and the log gets one line every
10 seconds (`[net] re-psn: room open, waiting for a player with build xxxxxxxx (40 s of 120 s)` or `[net] re-psn: looking for
a host with build xxxxxxxx (40 s of 120 s, 20 room lists read)`). The build number (8 hex digits) is the same one the
`[net] rollback opt-in: ... build xxxxxxxx` line shows: the two players compare it. It includes the gameplay mods, so two
copies of the same version with different gameplay mods have different numbers. These notices have not been seen in a game yet.

**When they do not meet** (on the same notice band and in the log, after `rendezvous failed:`). The band is drawn on the
main menu's top list only: a player who is in another menu or a fight then sees the message when they return to the top list
(for 15 seconds each time it comes up). Any other re-psn failure (the server cannot be reached, the other player cannot be
reached directly, the other player left) is shown the same way. If rollback ends for another reason while the games are
still waiting (for example a gameplay mod refusal), the waiting band goes and that reason is shown on the message line.

| Line | What happened | What to do |
|---|---|---|
| `re-psn: no host with this version found within 2 minutes: ...` | The joining game read the room list for 2 minutes and found no room from the same build with rollback: the host's game had not started, had already given up, or runs another version or other gameplay mods. When it saw a rollback room of another build it says so: `(seen: a rollback room with build xxxxxxxx)` | Start both games at about the same time; compare the build numbers |
| `re-psn: no player with this version joined within 2 minutes: ...` | The host's room was open for 2 minutes and nobody with the same build joined (a player with another build is refused and counted) | The same |
| `re-psn: the host's room did not answer within 2 minutes: ...` | The joining game joined a room but the host's details for a direct link never came within 2 minutes | Start both games again |
| `re-psn: the re-psn server did not answer within 2 minutes: ...` | The game connected to no server in that time | Check the server in `repsn.ini` (see `docs/ONLINE.md`) |

Each of these lines ends with what to check: `start both games at about the same time (the host first is best; each waits
2 minutes after its own start-up); both need the same version (build xxxxxxxx) and the same gameplay mods (or none)`. Version 0.6.0 used a 30 second window
and the lines `re-psn: timed out waiting for the other player` and `re-psn: no rollback room for this build`; in 0.6.0 the
joining game looked only once and gave up at once when the host's room was not there yet. A 0.6.1 game and a 0.6.0 game
cannot meet (their build numbers differ).

**One home network:** the two games try a direct link first. Only if no direct link comes up within 4 seconds is the
server's relay used (and only when Allow relay is Yes and the server offers it). On one home network the direct link normally
comes up well within that time, so the match runs direct even with the relay allowed; the path shown at the start of the match says which.

#### Tested so far

- One match on two PCs on one home network, through a room on a real re-psn server: the games met, the path was direct
  (the relay was allowed but not needed), and 1,500 ticks compared between the two PCs had equal state hashes, with no
  desync (97 and 37 rollbacks).
- It ran with test-harness settings, not as a player would play: scripted inputs, input delay 0, the fixed seed.
- The match ran slowly, at about 4 ticks a second instead of 30, with long pauses of the game. The cause is not known yet.
  That PC's graphics card was busy with other work at the time, but that has not been shown to be the cause.
- A first attempt failed because the two games were started too far apart (0.6.0 waited only 30 seconds; see the 2 minutes above).
- Not tried yet: across real routers, the relay, a typed IP address on two PCs, a match played by hand.

- Set it up by hand, or check what the page wrote: see "Set up rollback over re-psn" just below.
- Turn it on: Port Settings -> Online -> Netcode = Rollback -> Connection = re-psn, Role = Host (creates a room) or Join (joins the
  oldest matching room), Allow relay Yes or No, Save, restart. The server and online name must already be set in `repsn.ini`
  (set them under Delay first; they are kept). By hand: `play_settings.txt` lines `JSP_ROLLBACK=1`, `JSP_ROLLBACK_VIA=repsn`,
  `JSP_ROLLBACK_ROLE=host` or `join`, `JSP_ROLLBACK_RELAY=1` to allow the server's relay (default 0); optionally
  `JSP_ROLLBACK_LISTEN=PORT` to pin the UDP port (firewalls; otherwise any free port).
- One method at a time still holds: the game's own online stays off while rollback runs (the page saves Rollback with the
  game's own online off, and a start with both on is refused).
- How it works (`jsp_net_repsn.h`, `jsp_net_repsn_client.h`): the rollback session's own UDP socket is the peer-to-peer
  socket. The host creates a room that carries a rollback flag and a record `rb=1;ver=<build>` (ASSUMPTION: room flag bit 30,
  `kRoomFlagRollback`); the joiner searches, keeps only rooms with the flag, the same record and a free seat (it looks at
  most at the first 64 rooms of a search), joins the oldest and checks the owner's record. Both then send punch datagrams
  from that socket every 200 ms while the normal handshake runs. If nothing arrives within 4 s the connection goes
  through the server's relay only when the player allowed it and the server offers it; otherwise it ends with the reason.
  The path ("direct" or "relay") is shown for the first seconds of the match (and never replaces a later message). Nothing
  falls back to the game's own online. The host takes the handshake's first message only from the room's other player (the
  endpoint the server gave for that member), so another machine that knows the UDP port cannot take the seat; ASSUMPTION:
  that endpoint is the one the other player's datagrams come from (a router that maps the port differently per destination
  cannot be punched either). A lost server connection or a failed request before a room exists ends the start with a reason.
  `JSP_ROLLBACK_LISTEN`, if set, must be a port from 1 to 65535, or the start is refused.
- The client is the re-psn v0.8.0 C client, which replaces the vendored copy in the toolkit (toolkit patch 7918). The
  callers in the runtime keep their function signatures (compared by declaration text); the game's own Online Battle goes
  through the same client; the rollback runs above did not exercise that path.
- Tests (no game, no GPU, native Linux, loopback only): `bash installer/tools/net_repsn_test.sh TOOLKIT_DIR` runs the
  rendezvous with a fake transport (room flag and record, roles, punch, relay only when allowed and offered, forged or
  mismatched members ignored) and the real transport over the C client against a fake server (HELLO, CREATE / SEARCH /
  JOIN / LEAVE ROOM and their pushes, UDP probe and relay, room ids above 2^32, request bodies compared with bytes written
  out by hand from the protocol's field tables, control and forged relay datagrams never reaching the session).
- Not covered: real NATs (hole punching and relay; one match against a real server on one home network has run, see
  [Tested so far](#tested-so-far)), the connect timing on slow DNS, more than two players, a room list to choose from (the
  oldest matching room is joined), the page and the "direct / relay" line in a running game.

#### Set up rollback over re-psn

Both players do this, with the same server. Rollback over re-psn uses the server and online name from `repsn.ini`, but
the game's own online in that file must stay **off** (`enabled = 0`): `enabled = 1` turns on the game's own online
(Delay), only one online method can be on at a time, and a start with both on is refused, so neither runs.

1. `repsn.ini` holds the server and your online name, with `enabled = 0`:

   ```ini
   [repsn]
   enabled = 0
   server = your.server.example:36100
   name = yourname
   ```

   It is in `<install folder>\shared\repsn.ini` for a portable install, else in `%APPDATA%\PS3Recomp\repsn.ini`
   (`PS3RECOMP_SHARED_DIR` picks another folder). A second `repsn.ini` in the game folder (`<install folder>` for a
   portable install, else `%APPDATA%\JSP Fan Revival\`) can override these keys, so it must not say `enabled = 1` either.
   The easy way: in the launcher's **Online** tab leave the method on **Off**, fill in Server and Online name and save;
   Off writes `enabled = 0` and keeps a valid server and name. Do not choose re-psn or Community there while rollback
   is on: the launcher refuses to save it ("Rollback is on ... only one online method can be active"), and Start Game
   stops with the same message. To use the game's own online again, turn rollback off in Port Settings > Online first.
2. `play_settings.txt` (in the install folder, or `%APPDATA%\JSP Fan Revival\`) gets these lines:

   ```
   JSP_ROLLBACK=1
   JSP_ROLLBACK_VIA=repsn
   JSP_ROLLBACK_ROLE=host
   JSP_ROLLBACK_RELAY=0
   ```

   One player uses `JSP_ROLLBACK_ROLE=host` (creates the room), the other `JSP_ROLLBACK_ROLE=join`. `JSP_ROLLBACK_RELAY=1`
   allows the server's relay when a direct link fails (the server must offer it). Leave out `JSP_ROLLBACK_LISTEN` unless a
   firewall needs a fixed UDP port.
3. Start the game. Port Settings > Online (on by default) writes the same two files: Netcode = Rollback, Connection =
   re-psn and Save write the `play_settings.txt` lines and `enabled = 0` in `repsn.ini`.

#### If rollback does not start

When rollback was asked for but cannot start, the main menu shows why at the top of the screen for 15 seconds, each time
the menu's top list comes up (ENHANCEMENT, display only, on by default; it needs the US 1.00 build, like Port Settings).
The first line says what is wrong, the second how to fix it, for example:

> Rollback is off: repsn.ini has enabled=1 (the game's own online).
> Set enabled=0 in repsn.ini to use rollback (keep server= and name=).

The same reasons are in the log (`[net] REFUSED: ...` or a `[net] ...: off` line in `game\run\play_stderr.txt`); on the EU build, which has no notice, the log is the only place. When both methods were on, the game's
own online is off for that session too, so Online Battle cannot connect either. Other reasons the notice names: no
`JSP_ROLLBACK_ROLE` with `JSP_ROLLBACK_VIA=repsn`; a `JSP_ROLLBACK_LISTEN` that is not a port from 1 to 65535; not exactly
one of `JSP_ROLLBACK_LISTEN` and `JSP_ROLLBACK_JOIN` for direct IP; a `JSP_ROLLBACK_JOIN` that is not IP:port; no valid
`server` or `name` in `repsn.ini`; an online name longer than 16 characters; a UDP port that could not be opened. The
texts are host-tested (`installer/tools/net_online_test.sh`); the notice was seen in one Proton run on US 1.00 with the both-on refusal (shown on the main menu, gone in Options, back after leaving it); other reasons and the EU build were not run.

**Always on, even with rollback off.** None of this changes what the game does; it is listed so nothing is hidden:

- Toolkit patch 7911: one flag load per HLE call, syscall, lwcond wait, event-queue receive (two sites) and semaphore
  wait; the marker is reset at thread start and exit; each lwmutex slot gets a dead flag set on destroy (the slot grows by
  8 bytes, so the 65,536-slot static table grows by 512 KiB).
- 7912: on every fiber switch the HLE marker stack is swapped (two 72-byte copies through a 96-byte stack buffer) and a
  relaxed atomic counter is incremented; the Fiber struct grows by 96 bytes; two thread-locals.
- 7913: two counters (SPURS jobs in flight, SPU async threads running). 7914: one relaxed load per gate site.
  7915: a delivered-vblank counter.
- 7917: one call, one address compare, one counter increment and one NULL check per RSX store, row or word run into guest
  memory, and one counter increment per FIFO drain pass.
- 7918: the toolkit's psnr client (used by the game's own Online Battle) is the re-psn v0.8.0 one; with no re-psn online
  configured it is not used. The UDP mux has two optional hooks (a null test per datagram received and per send) and a
  64-byte larger receive buffer.
- The port: one call and one relaxed atomic load per frame-clock pass (about every 4 ms), a NULL check per setting read,
  a `getenv` on an F9 binding and at static initialisation (the start decision reads the rollback keys and `PS3_NET_ONLINE`
  there once and sets nothing when `JSP_ROLLBACK` is off); the thread registry's TLS callback (two environment reads at
  process start, then one relaxed load and a return on every thread start and exit); a 64 KiB static ring for the RSX
  write log.

## Further reading

- [Rollback Networking in Fighting Games](https://words.infil.net/w02-netcode.html): an illustrated explanation of rollback.
- [GekkoNet](https://github.com/HeatXD/GekkoNet), [GGPO](https://github.com/pond3r/ggpo), [GGRS](https://github.com/gschup/ggrs), [iroh](https://github.com/n0-computer/iroh)
- [ONLINE.md](ONLINE.md): today's online play over re-psn.
