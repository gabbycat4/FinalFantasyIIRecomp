/*
 * Final Fantasy II -- late picture recorder (Dec 15 2026; measurement only, changes nothing).
 *
 * The engine counts late pictures but does not say where they happen (its slow-job lines stop after 80, its
 * frame timing after 36000 fields). This one looks at the time between two pictures for the whole session:
 * at exit one line with the totals by scene; with FF2_LATE_LOG=<file> also one CSV line per late picture
 * (more than 1.5 periods after the one before) and per new audio gap. A gap over 0.4 s is a pause (the Comfort menu, a
 * save state, the window moved), counted on its own.
 */
#include "ff2_latelog.h"

#include <stdio.h>
#include <stdlib.h>
#include <time.h>

#include "common_rtl.h"     /* g_ram, g_ppu */
#include "snes/ppu.h"
#include "ff2_screen.h"

extern unsigned long long RtlAudioUnderflows(void);

enum { kMap, kWorld, kBattle, kScenes };
static const char *const kNames[kScenes] = {"towns and dungeons", "world map", "battles"};
static FILE *s_csv;
static double s_start, s_last, s_worst;
static unsigned long long s_pictures[kScenes], s_late[kScenes], s_long[kScenes], s_pauses, s_gaps, s_gap_in[kScenes];

static double Now(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec * 1e-9;
}

static void Report(void)
{
    for (int i = 0; i < kScenes; i++)
        if (s_pictures[i])
            fprintf(stderr, "[ff2_late] %s: %llu pictures, %llu late (over 1.5 periods), %llu of them by 16 ms or more, "
                            "%llu audio gaps\n", kNames[i], s_pictures[i], s_late[i], s_long[i], s_gap_in[i]);
    fprintf(stderr, "[ff2_late] longest gap between pictures %.1f ms; pauses (menu, save states) %llu\n",
            1000.0 * s_worst, s_pauses);
    if (s_csv) fclose(s_csv);
    s_csv = NULL;
}

void Ff2LateLog_Picture(void)
{
    static double period;
    const double now = Now();
    if (!s_start) {
        s_start = s_last = now;
        s_gaps = RtlAudioUnderflows();
        period = 1.0 / Ff2Screen_PicturesPerSecond();
        atexit(Report);
        const char *p = getenv("FF2_LATE_LOG");
        if (p && *p && (s_csv = fopen(p, "w")) != NULL) {
            fprintf(s_csv, "time,seconds,what,gap_ms,scene,map_type,map,mode,brightness\n");
            fprintf(stderr, "[ff2_late] recording late pictures to %s\n", p);
        }
        return;
    }
    const double gap = now - s_last, at = now - s_start;
    s_last = now;
    if (at < 2.0) return;                                   /* window, audio and VSync settling */
    const int scene = g_ram[0x0685] ? kBattle : g_ram[0x1700] < 3 ? kWorld : kMap;
    ++s_pictures[scene];
    const unsigned long long gaps = RtlAudioUnderflows();
    const int new_gap = gaps != s_gaps, pause = gap > 0.4, late = !pause && gap > 1.5 * period;
    if (new_gap) { s_gap_in[scene] += gaps - s_gaps; s_gaps = gaps; }
    if (pause) ++s_pauses;
    if (late) {
        ++s_late[scene];
        if (gap - period >= 0.016) ++s_long[scene];
        if (gap > s_worst) s_worst = gap;
    }
    if (s_csv && (new_gap || late || pause)) {
        const int s = (int)at;
        fprintf(s_csv, "%d:%02d:%02d,%.3f,%s%s%s,%.2f,%s,%d,%02X,%d,%d\n", s / 3600, s / 60 % 60, s % 60, at,
                pause ? "pause" : late ? "late" : "", new_gap && (late || pause) ? "+" : "", new_gap ? "sound" : "",
                1000.0 * gap, kNames[scene], g_ram[0x1700], g_ram[0x1702], g_ppu ? g_ppu->bgmode & 7 : -1,
                g_ppu ? g_ppu->inidisp & 0x8f : -1);
    }
}
