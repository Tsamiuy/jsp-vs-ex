/* Test of toolkit patch 3013 (AUDIO_REC, the recorder of the WASAPI submissions). audio_rec_test.sh cuts the patch's recorder
 * block out of the exported cellAudio.c and includes it here, so the code under test is the patch's own. One mode per process
 * (the recorder starts once per process):  off | record | exists | full
 * Usage: audio_rec_test MODE FILE */
#include <windows.h>
#include <process.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include AUDIO_REC_BLOCK

static int fails;
#define CHECK(c) do { if (!(c)) { fprintf(stdout, "FAIL line %d: %s\n", __LINE__, #c); fails++; } } while (0)

static void fill(float* p, unsigned first, unsigned n)
{
    for (unsigned i = 0; i < n; i++) { p[2 * i] = (float)(first + i); p[2 * i + 1] = -(float)(first + i); }
}

/* wait until the writer has taken everything that was queued */
static void drain(void)
{
    for (int i = 0; i < 5000; i++) {
        if (__atomic_load_n(&s_rec_read, __ATOMIC_ACQUIRE) == (__atomic_load_n(&s_rec_written, __ATOMIC_ACQUIRE) & AUDIO_REC_COUNT)) return;
        Sleep(1);
    }
}

static long long file_size(const char* path, void** data)
{
    FILE* f = fopen(path, "rb");
    if (!f) return -1;
    fseek(f, 0, SEEK_END);
    long long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    *data = malloc(n ? (size_t)n : 1);
    if (fread(*data, 1, (size_t)n, f) != (size_t)n) n = -2;
    fclose(f);
    return n;
}

int main(int argc, char** argv)
{
    if (argc < 3) { fprintf(stderr, "usage: audio_rec_test off|record|exists|full FILE\n"); return 2; }
    const char* mode = argv[1];
    const char* path = argv[2];
    static float buf[20000 * 2];
    void* data = NULL;

    if (!strcmp(mode, "off")) {
        /* AUDIO_REC unset or empty: no thread, no queue, no file */
        audio_rec_start();
        fill(buf, 0, 1000);
        audio_rec_submit(buf, 1000);
        CHECK(s_rec_thread == NULL);
        CHECK(__atomic_load_n(&s_rec_written, __ATOMIC_ACQUIRE) == 0);
        audio_rec_stop();
        CHECK(file_size(path, &data) == -1);
    } else if (!strcmp(mode, "record")) {
        /* three bursts of 20000 frames: the third wraps the 32768-frame ring; the file holds every frame in order */
        audio_rec_start();
        CHECK(s_rec_thread && s_rec_thread != INVALID_HANDLE_VALUE);
        for (unsigned b = 0; b < 3; b++) {
            fill(buf, b * 20000, 20000);
            audio_rec_submit(buf, 20000);
            drain();
        }
        audio_rec_stop();
        long long n = file_size(path, &data);
        CHECK(n == 60000LL * 2 * (long long)sizeof(float));
        if (n == 60000LL * 2 * (long long)sizeof(float)) {
            const float* f = (const float*)data;
            int ok = 1;
            for (unsigned i = 0; i < 60000 && ok; i++) ok = f[2 * i] == (float)i && f[2 * i + 1] == -(float)i;
            CHECK(ok);
        }
        CHECK(__atomic_load_n(&s_rec_dropped, __ATOMIC_RELAXED) == 0);
        /* after the stop the recorder takes nothing more and a second stop is harmless */
        const unsigned long long dropped = __atomic_load_n(&s_rec_dropped, __ATOMIC_RELAXED);
        audio_rec_submit(buf, 100);
        audio_rec_stop();
        free(data); data = NULL;
        CHECK(file_size(path, &data) == 60000LL * 2 * (long long)sizeof(float));
        CHECK(__atomic_load_n(&s_rec_dropped, __ATOMIC_RELAXED) == dropped);
    } else if (!strcmp(mode, "exists")) {
        /* an existing file is left as it is */
        audio_rec_start();
        fill(buf, 0, 1000);
        audio_rec_submit(buf, 1000);
        drain();
        audio_rec_stop();
        long long n = file_size(path, &data);
        CHECK(n == 4 && data && !memcmp(data, "KEEP", 4));
    } else if (!strcmp(mode, "full")) {
        /* a submission that does not fit the ring is dropped and counted, never blocks; later ones are still recorded */
        audio_rec_start();
        static float big[(AUDIO_REC_FRAMES + 8) * 2];
        fill(big, 0, AUDIO_REC_FRAMES + 8);
        const DWORD t0 = GetTickCount();
        audio_rec_submit(big, AUDIO_REC_FRAMES + 8);
        CHECK(GetTickCount() - t0 < 1000);
        CHECK(__atomic_load_n(&s_rec_dropped, __ATOMIC_RELAXED) == AUDIO_REC_FRAMES + 8);
        fill(buf, 500, 100);
        audio_rec_submit(buf, 100);
        drain();
        audio_rec_stop();
        long long n = file_size(path, &data);
        CHECK(n == 100LL * 2 * (long long)sizeof(float));
        if (n == 100LL * 2 * (long long)sizeof(float)) CHECK(((const float*)data)[0] == 500.0f);
    } else {
        fprintf(stderr, "unknown mode %s\n", mode);
        return 2;
    }
    if (fails) return 1;
    printf("audio rec %s: ok\n", mode);
    return 0;
}
