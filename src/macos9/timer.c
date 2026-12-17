/* Mac OS 9 Microseconds() timer & StageTimer implementation for FunkyMac. */
#include "mac_sys.h"
#include "../timer.h"
#include "../stage.h"
#include "../audio.h"

#include <stdio.h>

Timer timer;

static uint64_t g_start_us = 0;
static uint64_t g_last_ticks = 0;
static int g_delta = 0;
static int g_curfps = 60;
static uint64_t g_next_fps_tick = 0;
static int g_framecount = 0;
static uint64_t g_prof_start_us = 0;
static uint64_t g_prof_total_us = 16667;

typedef struct {
    uint32_t hi, lo;
} FmWide;
extern pascal void Microseconds(FmWide *us);

static uint64_t now_us(void)
{
    FmWide uw;
    Microseconds(&uw);
    return ((uint64_t)uw.hi << 32) | (uint64_t)uw.lo;
}

void Timer_StartProfile(void)
{
    uint64_t cur = now_us();
    g_prof_total_us = (cur > g_prof_start_us) ? (cur - g_prof_start_us) : 16667;
    g_prof_start_us = cur;
}

int Timer_EndProfile(void)
{
    uint64_t cur = now_us();
    uint64_t used = (cur > g_prof_start_us) ? (cur - g_prof_start_us) : 0;
    return (int)((used * 100ULL) / (g_prof_total_us + 1ULL));
}

void Timer_Init(void)
{
    g_start_us = now_us();
    timer.timer_irq_count = 0;
    g_last_ticks = 0;
    g_delta = 0;
    g_curfps = 60;
    g_next_fps_tick = TICKS_PER_SEC;
    g_framecount = 0;
}

void Timer_incrementFrameCount(void) { g_framecount++; }

void Timer_CalcFPS(void)
{
    uint64_t cur_t = Timer_GetTime();
    if (cur_t > g_next_fps_tick) {
        g_curfps = g_framecount;
        g_framecount = 0;
        g_next_fps_tick = cur_t + TICKS_PER_SEC;
    }
}

int Timer_GetFPS(void) { return g_curfps; }

uint32_t Timer_GetAnimfCount(void)
{
    if (stage.paused)
        return 0;
    return (uint32_t)((Timer_GetTime() * 24ULL) / (uint64_t)TICKS_PER_SEC);
}

uint64_t Timer_GetTime(void)
{
    uint64_t elapsed_us = now_us() - g_start_us;
    return (elapsed_us * (uint64_t)TICKS_PER_SEC) / 1000000ULL;
}

uint32_t Timer_GetTimeint32(void) { return (uint32_t)Timer_GetTime(); }

uint64_t Timer_GetTimeMS(void)
{
    uint64_t elapsed_us = now_us() - g_start_us;
    return elapsed_us / 1000ULL;
}

void Timer_Reset(void)
{
    g_start_us = now_us();
    timer.timer_irq_count = 0;
    g_last_ticks = 0;
    g_delta = (int)(TICKS_PER_SEC / 60);
    g_next_fps_tick = TICKS_PER_SEC;
    g_framecount = 0;
}

void Timer_CalcDT(void)
{
    uint64_t t = Timer_GetTime();
    uint64_t diff = (t > g_last_ticks) ? (t - g_last_ticks) : 0;
    if (diff > (uint64_t)(TICKS_PER_SEC / 10))
        diff = (uint64_t)(TICKS_PER_SEC / 10);
    g_delta = (int)diff;
    g_last_ticks = t;
}

int Timer_GetDT(void) { return g_delta > 0 ? g_delta : 0; }

void StageTimer_Tick(void)
{
    timer.timer = (int)Audio_GetInitialTime() - ((stage.song_time >= 0) ? (int)(stage.song_time / 1000) : 0);
    if (timer.timer < 0)
        timer.timer = 0;
    timer.timermin = timer.timer / 60;
    timer.timersec = timer.timer % 60;
}

void StageTimer_Draw(void)
{
    RECT bar_fill = {252, 252, 1, 1};
    RECT_FIXED bar_dst = {FIXED_DEC(-70, 1), FIXED_DEC(-110, 1), FIXED_DEC(140, 1), FIXED_DEC(11, 1)};

    sprintf(timer.timer_display, "%d", timer.timermin);
    stage.font_cdr.draw(&stage.font_cdr, timer.timer_display, FIXED_DEC(-1 - 10, 1) + stage.noteshakex,
                        FIXED_DEC(-109, 1) + stage.noteshakey, FontAlign_Left);

    sprintf(timer.timer_display, ":");
    stage.font_cdr.draw(&stage.font_cdr, timer.timer_display, FIXED_DEC(-1, 1) + stage.noteshakex,
                        FIXED_DEC(-109, 1) + stage.noteshakey, FontAlign_Left);

    if (timer.timersec >= 10)
        sprintf(timer.timer_display, "%d", timer.timersec);
    else
        sprintf(timer.timer_display, "0%d", (timer.timersec > 0 ? timer.timersec : 0));

    stage.font_cdr.draw(&stage.font_cdr, timer.timer_display, FIXED_DEC(-1 + 7, 1) + stage.noteshakex,
                        FIXED_DEC(-109, 1) + stage.noteshakey, FontAlign_Left);

    if (stage.prefs.downscroll)
        bar_dst.y = FIXED_DEC(99, 1);

    Stage_BlendTex(&stage.tex_hud0, &bar_fill, &bar_dst, stage.bump, 1);
}
