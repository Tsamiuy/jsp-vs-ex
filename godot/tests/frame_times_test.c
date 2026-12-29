/* Host test of glue/frame_times.h: built and run by frame_times_test.py. argv[1] = "off": no file must be made. */
#define _GNU_SOURCE
#define FRAME_TIMES_IMPL
#include "../extension/glue/frame_times.h"
#include <pthread.h>
#include <string.h>

static void* godot_side(void* p) { (void)p; for (uint32_t n = 1; n <= 2000; n++) if (n % 10) ft_row(FT_GODOT, n, 1.5, 0.0); return 0; }
static void burn(double ms) { const double t = ft_cpu(); while (ft_cpu() - t < ms) {} }
int main(int argc, char** argv)
{
    pthread_t t; struct timespec nap = { 0, 20 * 1000000 };
    ft_begin();
    pthread_create(&t, 0, godot_side, 0);
    ft_row(FT_GAME, 1, 0, 0);
    burn(5.0); ft_row(FT_GAME, 2, 0, 0);                 /* work counts as processor time */
    nanosleep(&nap, 0); ft_row(FT_GAME, 3, 0, 7.25);      /* standing still does not */
    for (uint32_t n = 4; n <= 2000; n++) ft_row(FT_GAME, n, 0, 0);
    pthread_join(t, 0);
    if (argc > 1 && !strcmp(argv[1], "full")) for (uint32_t n = 0; n < FT_ROWS; n++) ft_row(FT_GAME, 2001 + n, 0, 0);
    ft_end(); ft_row(FT_GAME, 9999999, 0, 0); ft_end();
    return 0;
}
