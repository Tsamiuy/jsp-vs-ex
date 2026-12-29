/* godot_audio.h -- included by our copy of cellAudio.c: the mixed sound, handed to Godot instead of to Windows.
 *
 * Off unless GODOT_AUDIO=1. The mix thread writes its blocks into a ring; Godot's audio thread takes them out in
 * JspAudioPlayback::_mix_resampled (jsp_godot.cpp). The mixer is paced by the room in the ring, so by Godot's sound
 * clock, as it otherwise is by the Windows device. When Godot takes nothing for 200 ms the mixer goes by the PC clock
 * and the blocks are dropped, so the game never waits for Godot. One writer, one reader, no lock. */
#define GAU_RING 16384u /* frames, a power of two */

static struct {
    int on; /* -1 = not asked yet */
    volatile u32 target; /* frames to keep ready */
    volatile LONG64 w, r; /* frames written and read since the start */
    volatile ULONGLONG t_pull; /* when Godot last took something, ms */
    HANDLE ev; /* set when Godot took something: there is room again */
    float buf[GAU_RING * 2];
    volatile LONG64 short_frames; /* frames that were missing */
    volatile LONG shorts; /* times something was missing */
    int fed; /* Godot has had its first sound; silence before that is not counted */
} s_gau = { .on = -1 };

static int gau_on(void)
{
    if (s_gau.on < 0) {
        const char* e = getenv("GODOT_AUDIO");
        s_gau.on = (e && *e == '1') ? 1 : 0;
    }
    return s_gau.on;
}

static void gau_init(void)
{
    const char* e = getenv("GODOT_AUDIO_MS");
    int ms = e ? atoi(e) : 0;
    if (ms < 10 || ms > 300) ms = 48; /* Godot takes about 1024 frames (21 ms) at a time */
    s_gau.target = (u32)ms * 48u;
    if (!s_gau.ev) s_gau.ev = CreateEventW(NULL, FALSE, FALSE, NULL);
    fprintf(stderr, "[godot-audio] on: the mix goes to Godot, %d ms kept ready%c", ms, 10);
}

/* frames the mixer may add now; -1 = Godot takes nothing, go by the PC clock */
static int gau_room(void)
{
    if (GetTickCount64() - s_gau.t_pull > 200) return -1;
    const LONG64 q = s_gau.w - s_gau.r;
    return q >= (LONG64)s_gau.target ? 0 : (int)(s_gau.target - q);
}

/* until Godot takes something, 10 ms at most */
static void gau_wait(void)
{
    if (s_gau.ev)
        WaitForSingleObject(s_gau.ev, 10);
    else
        Sleep(1);
}

/* the mix thread: n stereo frames into the ring, dropped when Godot takes nothing or the ring is full */
static void gau_push(const float* s, u32 n)
{
    const LONG64 w = s_gau.w;
    if (GetTickCount64() - s_gau.t_pull > 200 || w - s_gau.r + n > GAU_RING) {
        g_audio_dropped += n;
        return;
    }
    for (u32 i = 0; i < n; i++) {
        const u32 k = (u32)((w + i) & (GAU_RING - 1)) * 2;
        s_gau.buf[k] = s[2 * i];
        s_gau.buf[k + 1] = s[2 * i + 1];
    }
    __atomic_store_n(&s_gau.w, w + n, __ATOMIC_RELEASE);
}

/* Godot's audio thread: n stereo frames, silence where there is nothing yet. */
void godot_audio_pull(float* out, int n)
{
    /* A driver may take several pieces at once (Godot's silent one: 4096 frames): keep that much ready and a little
     * more. Pieces less than 2 ms apart count as one. */
    static LARGE_INTEGER f, last;
    static u32 burst;
    LARGE_INTEGER t;
    if (!f.QuadPart) QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&t);
    burst = (t.QuadPart - last.QuadPart) * 500 < f.QuadPart ? burst + (u32)n : (u32)n;
    last = t;
    if (burst + 1024 > s_gau.target && burst + 1024 <= GAU_RING / 2) s_gau.target = burst + 1024;
    s_gau.t_pull = GetTickCount64();
    const LONG64 r = s_gau.r, have = __atomic_load_n(&s_gau.w, __ATOMIC_ACQUIRE) - r;
    int m = have < n ? (int)have : n;
    for (int i = 0; i < m; i++) {
        const u32 k = (u32)((r + i) & (GAU_RING - 1)) * 2;
        out[2 * i] = s_gau.buf[k];
        out[2 * i + 1] = s_gau.buf[k + 1];
    }
    if (m < n) {
        memset(out + 2 * m, 0, (size_t)(n - m) * 8);
        if (s_gau.fed) {
            s_gau.short_frames += n - m;
            InterlockedIncrement(&s_gau.shorts);
        }
    }
    if (m > 0) s_gau.fed = 1;
    __atomic_store_n(&s_gau.r, r + m, __ATOMIC_RELEASE);
    if (s_gau.ev) SetEvent(s_gau.ev);
}

/* frames taken, frames waiting, times it ran short, frames missing then, frames to keep ready */
void godot_audio_stats(double out[5])
{
    out[0] = (double)s_gau.r;
    out[1] = (double)(s_gau.w - s_gau.r);
    out[2] = (double)s_gau.shorts;
    out[3] = (double)s_gau.short_frames;
    out[4] = (double)s_gau.target;
}
