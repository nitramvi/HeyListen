// Copyright (C) 2026 Sacrappy

/* nn::vi for MKW (TOTKPort's nn_vi.c is bound to its renderer and TOTK's frame pacing): the default display, one
   layer, and the display's vsync event, signaled at 60 Hz by a host thread. HDR and VRR are reported unsupported,
   so the game takes its SDR path. Frames are paced at the native NVN layer's window acquire (the end of this file). */
#include "hos.h"
#include "../gpu/vk/vk_opt_ids.h"   /* (HL_OPT_FPS_LIMIT, HL_OPT_BASE_LIMIT) */
#include "../gpu/vk/vk_api.h"   /* (HOS_OPT_HDR_*: the Insert menu's HDR, answered by the renderer) */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void hos_system_event_init(uint64_t key, int autoclear);   /* nn_os_sync.c */
void hos_system_event_signal(uint64_t key);

static uint64_t display, layer;
static uint64_t vsync_events[8];
static volatile LONG nvsync;
static HANDLE vsync_thread;

static DWORD WINAPI vsync_main(void *p) {
    (void)p;
    const int64_t period = 1000000000LL / 60;
    int64_t next = hos_now_ns() + period;
    for (;;) {
        const int64_t now = hos_now_ns();
        if (next > now) hos_sleep_ns(next - now);
        next += period;
        if (next < hos_now_ns()) next = hos_now_ns() + period;   /* (fell behind: no burst of vsyncs) */
        for (LONG i = 0; i < nvsync; i++) hos_system_event_signal(vsync_events[i]);
    }
    return 0;
}

/* nn::vi::Initialize() */
HLE(_ZN2nn2vi10InitializeEv) {}

/* nn::vi::OpenDefaultDisplay(nn::vi::Display**) -> Result */
HLE(_ZN2nn2vi18OpenDefaultDisplayEPPNS0_7DisplayE) {
    if (!display) display = hos_sys_alloc(0x100, 16);
    G64(ARG(0)) = display;
    RET(0);
}

/* nn::vi::CreateLayer(nn::vi::Layer**, nn::vi::Display*) -> Result */
HLE(_ZN2nn2vi11CreateLayerEPPNS0_5LayerEPNS0_7DisplayE) {
    if (!layer) layer = hos_sys_alloc(0x100, 16);
    G64(ARG(0)) = layer;
    RET(0);
}

/* nn::vi::GetDisplayVsyncEvent(nn::os::SystemEventType*, nn::vi::Display*) -> Result */
HLE(_ZN2nn2vi20GetDisplayVsyncEventEPNS_2os15SystemEventTypeEPNS0_7DisplayE) {
    hos_system_event_init(ARG(0), 1);
    {   /* (hookshot) under a lock: two threads checked the count at once and wrote past the table */
        static SRWLOCK vsync_lock = SRWLOCK_INIT;
        AcquireSRWLockExclusive(&vsync_lock);
        if (nvsync < (LONG)(sizeof vsync_events / sizeof vsync_events[0])) {
            vsync_events[nvsync] = ARG(0);
            InterlockedIncrement(&nvsync);
        }
        ReleaseSRWLockExclusive(&vsync_lock);
    }
    if (!vsync_thread) vsync_thread = CreateThread(NULL, 0, vsync_main, NULL, 0, NULL);
    RET(0);
}

/* nn::vi::QueryDisplayHdrStatus(bool* on, HdrOutputFormat*, unsigned short* max nits, Display const*) -> Result */
/* (hookshot) the Insert menu's HDR set to Native on an HDR10 swapchain: an HDR10 display (format 1, which makes the game present PQ
   codes in 10 bits) of the menu's peak; otherwise SDR, as a desktop window is */
HLE(_ZN2nn2vi21QueryDisplayHdrStatusEPbPNS0_15HdrOutputFormatEPtPKNS0_7DisplayE) {
    const int native = rx_option(HOS_OPT_HDR_NATIVE, 0);
    *(uint8_t *)GP(ARG(0)) = (uint8_t)native;
    if (ARG(1)) G32(ARG(1)) = native ? 1 : 0;
    if (ARG(2)) *(uint16_t *)GP(ARG(2)) = native ? (uint16_t)rx_option(HOS_OPT_HDR_PEAK, 1000) : 0;
    static int logged = -1;
    if (logged != native) logged = native, hos_log("vi: QueryDisplayHdrStatus -> %s", native ? "HDR10 (the game's native HDR)" : "SDR");
    RET(0);
}
/* nn::vi::QueryDisplayHdrPaperWhite(unsigned short*, Display const*) -> Result */
HLE(_ZN2nn2vi25QueryDisplayHdrPaperWhiteEPtPKNS0_7DisplayE) {
    *(uint16_t *)GP(ARG(0)) = rx_option(HOS_OPT_HDR_NATIVE, 0) ? (uint16_t)rx_option(HOS_OPT_HDR_WHITE, 203) : 203;
    RET(0);
}
/* nn::vi::QueryDisplayVrrSupported(bool*, Display const*) -> Result */
HLE(_ZN2nn2vi24QueryDisplayVrrSupportedEPbPKNS0_7DisplayE) {
    *(uint8_t *)GP(ARG(0)) = 0;
    RET(0);
}
HLE(_ZN2nn2vi23SetDisplayVrrCapabilityEPNS0_7DisplayEb) { RET(0); }
HLE(_ZN2nn2vi28SetLayerExtendedSwapIntervalEPNS0_5LayerEii) { RET(0); }
HLE(_ZN2nn2vi30ClearLayerExtendedSwapIntervalEPNS0_5LayerE) { RET(0); }

/* nn::vi::GetNativeWindow(void**, nn::vi::Layer*) -> Result: a window object (NVN builds its window on it; the
   native NVN layer only keeps the pointer) */
HLE(_ZN2nn2vi15GetNativeWindowEPPvPNS0_5LayerE) {
    static uint64_t window;
    if (!window) window = hos_sys_alloc(0x100, 16);
    G64(ARG(0)) = window;
    hos_log("vi: GetNativeWindow -> %#llx", (unsigned long long)window);
    RET(0);
}

/* ---- frame pacing for the native NVN layer's window (nvn_native.c) ----
   The game acquires a window texture before each frame and presents it after; on the console the acquire blocks
   while every texture waits for the display. Here the acquire waits for the frame's display time: the present
   interval's vsyncs (1: 60 fps, 2: 30) after the last present, so the game runs at the display's rate.
   HOS_NO_PACING=1: as fast as it can. */
static volatile int present_interval = 1;
/* (hookshot) The frame rate limit: 60, or what the Insert menu's Frame rate limit (HOS_FPS_LIMIT=<30..360> over it) gives. The limit
   is the rate PRESENTED (HeyListen): the game's frames and the frames the frame generation makes between them. Frame generation
   Off or Auto, the game runs at the limit; at a fixed multiplier m (HL_OPT_FRAMEGEN_MULT: the multiplier that runs, which the
   renderer has already lowered so that this stays at 20 or more) the game runs at the limit over m, and m - 1 made frames fill
   each of its frames. Unlimited (the row's: HL_OPT_FPS_LIMIT answers 0): the game is not held at all, and the frame generation
   multiplies what it gets. The game runs its frames at that rate with its time following the clock (Game speed Real time): the
   display queue, the step (realtime_step) and the game's own limiter (+0xfc) are all at the game's rate. (Sync 11: upstream's Frame
   rate cap, frame_rate_cap= / HOS_FPS_MAX read once at the start, is the same feature; ours is kept, read live, and HOS_FPS_MAX is
   taken as HOS_FPS_LIMIT). The Base frame rate limit row (HL_OPT_BASE_LIMIT), when it is on, is the game's own rate instead: the game
   runs at it whatever the limit says, and the rate shown is it times m (60 at 2x: 120; 48 at 3x: 144; Frame generation Off: the base
   itself); the game's frames are paced at the acquire below, one base frame, so frame generation gets an even rate to work from */
static void fps_plan(int *limit, int *mult) {
    static int env = -1;
    if (env < 0) {
        const char *e = getenv("HOS_FPS_LIMIT") ? getenv("HOS_FPS_LIMIT") : getenv("HOS_FPS_MAX");
        env = e ? atoi(e) : 0;
    }
    int rx_option(int id, int otherwise);
    int v = env > 0 ? env : rx_option(HL_OPT_FPS_LIMIT, 60);
    int m = rx_option(HL_OPT_FRAMEGEN_MULT, 1);
    m = m < 2 ? 1 : m > 8 ? 8 : m;
    if (!rx_option(0, 1)) v = 60, m = 1;   /* (Per frame: the game's steps are whole frames of 1/60 s: 60, with the frames made on top) */
    else if (env <= 0 && rx_option(HL_OPT_BASE_LIMIT, 0) > 0) {
        /* (the Base frame rate limit: the game's OWN rate, before the frames made. The rate shown is that times the multiplier that
           runs, so the game's period below, 1e9 * m / v, is exactly the base's, whatever the multiplier. The VRR row's cap holds the
           shown rate under the refresh as it holds a limit, and the game keeps its 20 frames a second. An environment limit stands
           over the row) */
        const int base = rx_option(HL_OPT_BASE_LIMIT, 0);
        v = (base < 20 ? 20 : base > 360 ? 360 : base) * m;
        if (v > 60) {
            const int cap = rx_option(HL_OPT_VRR_CAP, 0);
            if (cap >= 60 && cap < v) v = cap;
        }
        if (v < 20 * m) v = 20 * m;
    }
    else if (v > 0) {
        v = v < 30 ? 30 : v > 360 ? 360 : v;
        if (v > 60) {   /* (the VRR row: a few fps under the refresh; 0 when VRR is off, which leaves the limit alone) */
            const int cap = rx_option(HL_OPT_VRR_CAP, 0);
            if (cap >= 60 && cap < v) v = cap;
        }
    }
    else v = 0;   /* (Unlimited) */
    *limit = v, *mult = m;
}
/* The game's rate in frames a second, as the engine's own limiter and its step want it: up to 360; 360 for Unlimited */
static int fps_limit(void) {
    int v, m;
    fps_plan(&v, &m);
    if (v <= 0) return 360;
    const int g = (v + m / 2) / m;
    return g < 20 ? 20 : g;
}
static int fps_unlimited(void) {
    int v, m;
    fps_plan(&v, &m);
    return v <= 0;
}
/* The time between the game's frames, exact for a limit that does not divide by the multiplier (165 / 4), 0 for Unlimited */
static int64_t fps_period_ns(void) {
    int v, m;
    fps_plan(&v, &m);
    if (v <= 0) return 0;
    const int64_t period = 1000000000LL * m / v;
    return period < 1000000000LL / 360 ? 1000000000LL / 360 : period > 1000000000LL / 20 ? 1000000000LL / 20 : period;
}
int hos_vi_game_fps(void) { return fps_limit(); }   /* (HeyListen: host/nn_audio_in.c paces the microphone above 60) */
static int64_t next_frame_at, window_start, frames_in_window;
static volatile LONG64 presents;
/* (HL_STEP_SCAN, hl_trace.c: the frames presented so far) */
int64_t hos_vi_presents(void) { return presents; }
int hos_vi_native_interval(Ctx *c, int requested) {
    (void)c;
    /* (hookshot) OoT's frame-rate controller asks for 2, 3 or 4 vsyncs a frame whenever one runs long (480 changes a minute
       in Kokiri): paced to them, frames snapped to 33, 50 and 67 ms, the stutter, and the frame rate sat far under what the
       PC managed. With game time following the clock (the Insert menu's Real time, realtime_step), a frame is shown as soon
       as it is ready, 60 at most; the game still reads back its own interval. HOS_GAME_INTERVAL=1, or Game speed Per frame:
       paced to the game's interval, as before */
    static int game_interval = -1;
    if (game_interval < 0) game_interval = getenv("HOS_GAME_INTERVAL") && atoi(getenv("HOS_GAME_INTERVAL")) != 0;
    int rx_option(int id, int otherwise);
    const int clamped = requested < 1 ? 1 : requested > 4 ? 4 : requested;
    present_interval = game_interval || !rx_option(0, 1) ? clamped : 1;
    return requested;
}
/* (hookshot) The window's textures as the console's display queue has them: each present is shown at its display
   time, the later of its present and one interval after the frame shown before it, and a texture is free again once
   the frame presented after it is shown. The acquire of a frame waits for its texture: with `active` textures, the
   texture of the frame `active` back, freed when the frame after that one is shown. With three (OoT) a frame slower
   than the display waits for nothing and a fast one is held to the display's rate, two frames queued at most;
   the acquire waited for one interval after the last present before (two textures' behaviour), which held every
   frame over 16.7 ms to the next vsync step (gameplay at 27 ms frames, 5 ms of them in this sleep). HOS_VI_DOUBLE=1:
   that behaviour */
static int64_t shown_at[16];
static volatile LONG64 shown_count;
/* (heylisten) the pacing sleeps since the present before, us: the performance summary's pace part (gpu/vk/perf_parts.h),
   taken by nvn_native.c at each present and handed to the renderer there. The presenting thread's own */
static int64_t pace_since_present_us;
int64_t hos_vi_pace_us(void) {
    const int64_t us = pace_since_present_us;
    pace_since_present_us = 0;
    return us;
}
void hos_vi_native_acquire(int active) {
    static int no_pacing = -1, double_buffered = -1;
    if (no_pacing < 0) no_pacing = getenv("HOS_NO_PACING") != NULL;
    if (double_buffered < 0) double_buffered = getenv("HOS_VI_DOUBLE") != NULL;
    if (no_pacing || !next_frame_at) return;
    {   /* (HL_PRESENT_PACE=4, the present pacer's slot line: gpu/vk/present_pace_rule.h free_wait) the wait is the line's own:
           the game's frame starts one period after the slot of the frame `back` hand-overs ago, on the clock that shows the
           frames. -1: the slot line is not pacing, the wait below holds.
           HL_PRESENT_PACE_AHEAD=<1-3> (1): how many frames the game may run ahead of the display. 1: a frame starts when the
           one before it is shown and waits its slack (the period less its work, a few ms) before its own slot; 2 (what the
           window's three textures allow, and what the host's own wait does): a frame slower than the period is taken by the
           run-ahead and never shown late, but every frame waits a whole period more before it is shown (25 ms of delay
           measured in the Market at 60, against 4) */
        int rx_option(int id, int otherwise);
        static int ahead = -1;
        if (ahead < 0) {
            const char *e = getenv("HL_PRESENT_PACE_AHEAD");
            ahead = e && *e ? atoi(e) : 1;
            ahead = ahead < 1 ? 1 : ahead > 3 ? 3 : ahead;
        }
        const int textures = active < 1 ? 1 : active > 4 ? 4 : active;
        const int back = textures < ahead + 1 ? textures : ahead + 1;
        const int wait_ns = rx_option(HL_OPT_PACE_FREE_NS + back - 1, -1);
        if (wait_ns >= 0) {
            if (wait_ns > 0) {
                const int64_t t0 = hos_now_ns();
                hos_sleep_ns(wait_ns);
                pace_since_present_us += (hos_now_ns() - t0) / 1000;
            }
            return;
        }
    }
    int64_t until = next_frame_at;
    if (!double_buffered && active >= 2) {
        const int64_t n = shown_count, frame = n - active + 1;   /* (the frame whose showing frees this texture) */
        until = frame >= 0 && frame < n ? shown_at[frame & 15] : 0;
    }
    const int64_t now = hos_now_ns();
    if (until > now) {
        hos_sleep_ns(until - now);
        pace_since_present_us += (hos_now_ns() - now) / 1000;
    }
}
/* (mkw-recomp) MKW's frame pacer (0x806bcbb0, x19 when it sets the interval: nvn_native.c): its measured frame time
   (+0x128, ticks), its running excess (+0x218) and interval (+0x214), logged with the frame rate */
volatile uint64_t hos_mkw_pacer;
/* HOS_SCAN_DT=<file prefix> (diagnostic): writes every float in guest memory between ~0.015 and ~0.04, with its
   address, four times 300 presents apart: the game's frame step is either one exact 1/60 or follows the frames */
static void scan_dt(long long presents) {
    static long long first; static const char *prefix; static int scans, read_env;
    if (!read_env) read_env = 1, prefix = getenv("HOS_SCAN_DT");
    if (!prefix) return;
    if (!first) {   /* (once <prefix>go exists) */
        if (presents % 60) return;
        char go[512];
        snprintf(go, sizeof go, "%sgo", prefix);
        FILE *g = fopen(go, "r");
        if (!g) return;
        fclose(g);
        first = presents;
    }
    if (presents < first + scans * 300 || scans >= 4) return;
    char name[512];
    snprintf(name, sizeof name, "%s%d.txt", prefix, scans++);
    FILE *f = fopen(name, "w");
    if (!f) return;
    size_t hits = 0;
    for (uint64_t a = 0x80000000ULL; a < 0x2000000000ULL && hits < 4000000;) {
        MEMORY_BASIC_INFORMATION m;
        if (!VirtualQuery(GP(a), &m, sizeof m)) break;
        const uint64_t size = m.RegionSize;
        if (m.State == MEM_COMMIT && (m.Protect & PAGE_READWRITE)) {
            const uint32_t *w = (const uint32_t *)m.BaseAddress;
            for (size_t i = 0; i < size / 4; i++)
                if (w[i] >= 0x3c800000 && w[i] <= 0x3d230000) {
                    fprintf(f, "%llx %08x\n", (unsigned long long)((uint8_t *)&w[i] - (uint8_t *)GP(0)), w[i]);
                    if (++hits >= 4000000) break;
                }
        }
        a = (uint64_t)((uint8_t *)m.BaseAddress - (uint8_t *)GP(0)) + size;
    }
    fclose(f);
    hos_log("vi: scan %s: %zu floats", name, hits);
}
/* (hookshot) Game time follows the clock. The engine steps every frame by ratio = 60 / <the graphics module's nominal fps,
   an int at +0x2c8> (main+0x6e6cc4, f_83b6e300 makes seconds = ratio / 60 and the rest), so at 50 fps the game ran at 83%
   speed: walking the same 8 s at 52 and 33 fps went as far as those rates. Each present writes the rate of the last 5
   display intervals there, the rounding error carried to the next frame so that no time is lost; a step is at most
   1/15 s, as TotK Recomp's frame_rate.c (slower frames slow the game down, as on the console), at least 1/60 s (the game's
   own limit holds it at 60). HOS_REALTIME_STEP=0: the shipping whole steps. */
extern volatile uint64_t hos_gfx_module;
extern volatile int hos_realtime_fps;   /* (nn_os_sync.c) */
extern volatile uint32_t hos_frame_seconds_bits;   /* (hl_step.c) */
extern volatile int hos_frame_carry_step;   /* (hl_step.c: 1 while a step under the cap of 60 is not a whole frame) */
extern volatile uint64_t hos_step_probe;
volatile int hos_fixed_resolution = 0;   /* (the lifted code reads these: nx2/oot_patches.py) */
volatile uint32_t hos_fixed_scale_bits = 0x3f800000;   /* (HOS_RES_SCALE: the fixed path's scale) */
volatile int hos_dynres_runs = 0;   /* (the dynamic path's frames: it fills fields the 3D reads, +8 +16 +168) */
volatile float hos_text_scale = 1.0f;   /* (the letters' clock of a text pane, f_80b1e140: nx2/oot_patches.py) */
/* The Insert menu's Text speed (0 Normal, 1 2x, 2 4x, 3 Instant), HOS_TEXT_SPEED=<0..3> over it: what the time of a letter
   animation's step is multiplied by. Instant: the page at once, as the game's own skip on A */
static float text_scale(const char *env, int menu) {
    const int v = env && *env ? atoi(env) : menu;
    return v == 1 ? 2.0f : v == 2 ? 4.0f : v >= 3 ? 1e6f : 1.0f;
}
volatile uint64_t hos_res_module = 0;   /* (f_831f3200's object, whose +0xe5c is the 3D's scale: nx2/oot_patches.py) */
volatile int hos_scene_rgba16f = 0;   /* (HeyListen, after Longshot ddb156df: the scene buffer RGBA16F, not R11G11B10F, f_80672260:
                                         nx2/oot_patches.py; HDR set to Native with the PsychoV35 tone mapper: the temporal upscalers
                                         take only R11G11B10F, so Vanilla keeps it) */
static void realtime_step(int64_t now) {
    int rx_option(int id, int otherwise);
    /* (Resolution 100% from the start: the fixed path skipped the dynamic block from the first frame, its fields stayed
       unset and the 3D came out black. The dynamic path runs a few frames first, as when the menu turns it on in game) */
    hos_fixed_resolution = !rx_option(2, 1) && hos_dynres_runs >= 30;
    {
        static const char *env;
        static int looked;
        if (!looked) looked = 1, env = getenv("HOS_TEXT_SPEED");
        hos_text_scale = text_scale(env, rx_option(5, 0));
    }
    hos_scene_rgba16f = rx_option(HL_OPT_HDR_TONEMAP, 0) != 0;
    {   /* (the Insert menu's Resolution: the fixed path's scale in 1/10000, live; HOS_RES_SCALE
           below stays over it) */
        const int scale = rx_option(3, 0);
        if (scale > 0 && !getenv("HOS_RES_SCALE")) {
            const float v = scale / 10000.0f;
            memcpy((void *)&hos_fixed_scale_bits, &v, 4);
        }
    }
    {
        static int read_scale;
        if (!read_scale) {
            read_scale = 1;
            if (getenv("HOS_RES_SCALE")) { float v = (float)atof(getenv("HOS_RES_SCALE")); memcpy((void *)&hos_fixed_scale_bits, &v, 4); }
        }
    }
    {   /* HOS_RES_LOG=1: the 3D's scale every 300 presents. +0xe20: flags (bit 3: 0.75, bit 4: 0.5 in place of the scale),
           +0xe2c bit 3: recompute asked, +0xe50/+0xe54/+0xe58: the sizes the scale is taken against, +0xe5c: the scale */
        static int on = -1;
        static long long n;
        if (on < 0) on = getenv("HOS_RES_LOG") != NULL;
        const uint64_t m = hos_res_module;
        if (on && m && !(n++ % 300)) {
            float f[4], s;
            memcpy(f, GP(m + 0xe50), sizeof f);
            memcpy(&s, (const void *)&hos_fixed_scale_bits, 4);
            hos_log("vi: res: fixed %d (scale %.3f), +0xe20 %llx, +0xe2c %x, +0xe50 %.0f %.0f %.0f, 3D scale %.3f", hos_fixed_resolution, s,
                    (unsigned long long)*(uint64_t *)GP(m + 0xe20), *(uint32_t *)GP(m + 0xe2c), f[0], f[1], f[2], f[3]);
        }
    }
    const uint64_t mod = hos_gfx_module;
    if (!mod) return;
    {   /* (hookshot) The frame limiter (f_8042cd20 sleeps to 1 / +0xfc). The engine's adaptive controller writes +0xfc when
           variable refresh is on (+0x231, f_804fc0f0), any rate from 40 up. HOS_FPS_TARGET=<fps>: that rate kept, 0: left alone;
           HOS_FPS_LOG=1: what the game asks for, every 300 presents */
        static int target = -1, log_on = -1;
        static long long n;
        if (target < 0) target = getenv("HOS_FPS_TARGET") ? atoi(getenv("HOS_FPS_TARGET")) : 0, log_on = getenv("HOS_FPS_LOG") != NULL;
        int *limit = (int *)GP(mod + 0xfc);
        if (log_on && !(n++ % 300))
            hos_log("vi: frame limiter %d, vrr %d %d, nominal %d, controller +0x58.. %d %d %d %d", *limit, *(uint8_t *)GP(mod + 0x231),
                    *(uint8_t *)GP(mod + 0x232), *(int *)GP(mod + 0x2c8), *(int *)GP(mod + 0x270 + 0x58), *(int *)GP(mod + 0x270 + 0x28),
                    *(int *)GP(mod + 0x270 + 0x2c), *(int *)GP(mod + 0x270 + 0x30));
        /* (HeyListen) and the global step (f_83b6ea90's float at 0x84d61fc8, 60 / nominal or 60 x the frame's seconds) summed
           over the same frames: what reads it runs at that speed (TICK-014's old way timed the clock, not this one) */
        static double global_sum;
        if (log_on) {
            float g;
            memcpy(&g, GP(0x84d61fc8), 4);
            global_sum += g;
        }
        if (log_on && !((n - 1) % 300) && hos_step_probe) {   /* (game speed: the game clock's 1/60 s a second of wall time) */
            static double clock_before;
            static int64_t at_before;
            double game_clock;
            memcpy(&game_clock, GP(hos_step_probe + 0xd58), 8);
            if (at_before && now > at_before) {
                const double rate = (game_clock - clock_before) * 1e9 / (double)(now - at_before);
                const double global = global_sum * 1e9 / (double)(now - at_before);
                hos_log("vi: game clock %.1f: %.2f a second of wall time (speed %.3f) at %.1f fps; global step %.2f a second (speed "
                        "%.3f)", game_clock, rate, rate / 60.0, 300e9 / (double)(now - at_before), global, global / 60.0);
            }
            clock_before = game_clock, at_before = now, global_sum = 0;
        }
        const int cap = fps_limit();
        if (cap > 60 && target < cap) target = fps_unlimited() ? 1000 : cap;   /* (the Insert menu's limit raises the game's own limiter too: Unlimited, out of the way) */
        if (target && *limit > 0 && *limit < target) *limit = target;
    }
    /* (the Insert menu's Game speed "per frame": a frame is a 60th of a second of game time; fps_limit() is 60 then) */
    if (!rx_option(0, 1)) {
        int *slot = (int *)GP(mod + 0x2c8);
        if (*slot >= 15 && *slot <= 60) *slot = 60;
        hos_realtime_fps = 0;
        hos_frame_seconds_bits = 0;
        hos_frame_carry_step = 0;
        return;
    }
    static int64_t last;
    static double samples[5], carry;
    static unsigned count, next;
    static long long steps;
    const double dt = (now - last) / 1e9;
    last = now;
    if (dt <= 0 || dt > 0.25) {   /* (a load: the average starts again) */
        count = next = 0, carry = 0, hos_realtime_fps = 0, hos_frame_seconds_bits = 0, hos_frame_carry_step = 0;
        return;
    }
    /* (HOS_REALTIME_WINDOW=<1-5>: frames averaged for the step; 1: each step the last frame's own time) */
    static int window = -1;
    if (window < 0) {
        window = getenv("HOS_REALTIME_WINDOW") ? atoi(getenv("HOS_REALTIME_WINDOW")) : 5;
        window = window < 1 ? 1 : window > 5 ? 5 : window;
    }
    samples[next++ % window] = dt;
    if (count < (unsigned)window) count++;
    double sum = 0;
    for (unsigned i = 0; i < count; i++) sum += samples[i];
    {   /* (HL_PRESENT_PACE=4, the present pacer's slot line) the step follows the frames as they are SHOWN: the mean of the last
           five intervals between the pacer's show times, not between this thread's present calls, which carry each frame's
           change of work while the pictures go out evenly (the game then moved by uneven steps between even pictures).
           HL_PRESENT_PACE_STEP=0: the present calls' times as before */
        static int follow = -1;
        if (follow < 0) follow = !(getenv("HL_PRESENT_PACE_STEP") && !atoi(getenv("HL_PRESENT_PACE_STEP")));
        const int shown_ns = follow ? rx_option(HL_OPT_PACE_STEP_NS, 0) : 0;
        if (shown_ns > 0) sum = shown_ns / 1e9 * count;
    }
    /* (TICK-014: the carry is kept against the unclamped time; clamped first, a frame shorter than 1 / cap lost its
       difference and one longer kept it: +0.9% speed at the 60 limit) */
    const double owed = sum / count * 60.0 + carry;
    const int cap = fps_limit();
    /* (HeyListen, after upstream Hookshot a2a89ae11) A cap above 60: the engine's own rate is 60 / <whole display intervals>
       and its controller puts 60 back over a higher +0x2c8 before its global step is made from it (f_83b6ea90), so what
       reads that step ran fps / 60 too fast. The step is then the frames' own time at the two places the engine makes it
       (host/hl_step.c: lines nx2/hl_gates.py puts after the two divides): this same average, at most 4/60 s and at least
       1/480 s, and the rate under it stays the engine's, 60 at most. (Upstream's floor of 1/240 s raised the game's speed
       to 1.024 at a cap of 240 in the market, about 237 fps: frames averaged shorter than it were counted as 1/240 s; the
       limit here goes to 360.) HOS_FPS_STEP=0, or a lift without the hooks (hos_step_probe unset): the rate up to the cap,
       as before */
    static int timed_step = -1;
    if (timed_step < 0) timed_step = !(getenv("HOS_FPS_STEP") && !atoi(getenv("HOS_FPS_STEP")));
    const int timed = cap > 60 && timed_step && hos_step_probe;
    if (timed) {
        const double secs = sum / count;
        const float f = (float)(secs > 4.0 / 60.0 ? 4.0 / 60.0 : secs < 1.0 / 480.0 ? 1.0 / 480.0 : secs);
        uint32_t bits;
        memcpy(&bits, &f, 4);
        hos_frame_seconds_bits = bits;
    } else {
        hos_frame_seconds_bits = 0;
    }
    const int top = timed ? 60 : cap;
    double ratio = owed < 60.0 / top ? 60.0 / top : owed > 4.0 ? 4.0 : owed;
    int fps = (int)(60.0 / ratio + 0.5);
    fps = fps < 15 ? 15 : fps > top ? top : fps;
    int *slot = (int *)GP(mod + 0x2c8);
    if (*slot < 15 || *slot > 360) {
        static int logged;
        if (!logged++) hos_log("vi: the graphics module's frame rate reads %d: no real-time step", *slot);
        return;
    }
    {   /* (TICK-014 diagnostic, HOS_SPEED_LOG) whether the game rewrote the slot since the last present */
        static int on = -1, written;
        static long same, changed, last_seen;
        if (on < 0) on = getenv("HOS_SPEED_LOG") != NULL;
        if (on && written) {
            if (*slot == written) same++; else changed++, last_seen = *slot;
            if (same + changed >= 600) hos_log("vi: slot: kept %ld, rewritten %ld (last to %ld) of 600; written %d", same, changed, last_seen, written), same = changed = 0;
        }
        written = fps;
    }
    carry = owed - 60.0 / fps;
    carry = carry > 0.5 ? 0.5 : carry < -0.5 ? -0.5 : carry;
    *slot = fps;
    hos_realtime_fps = fps;   /* (and at the game's read of it: nn_os_sync.c) */
    {   /* (Longshot 2ae9bffcf, SadTransGirl, #1828; HOS_FRAME_CARRY, on) At a cap of 60 a rate under 60 that is not 30, 20 or 15 makes the game
           step 60 / rate, not a whole frame: 46 fps steps 1.30. The game's cuts to whole frames then dropped the fraction each frame
           and counted 46 whole frames a second, not 60: the time of day, the water's ripples, the floor web and the Scarecrow's
           Song ran at 77 %. host/hl_step.c keeps their fractions then (hos_frame_carry_step), as it does above a cap of 60.
           A rate of 60, 30, 20 or 15, Per frame, and a cap above 60 without the frames' time (HOS_FPS_STEP=0) are cut as before.
           (Upstream reads the rate where the game reads it; here it is the one written at this present.) */
        static int on = -1;
        /* HOS_FRAME_CARRY (default on): at a cap of 60 with a rate under 60 that is not a whole step, the game's whole-frame counters keep
           their fractions; 0 cuts them as the game does (46 whole frames a second at 46 fps). */
        if (on < 0) on = !(getenv("HOS_FRAME_CARRY") && !atoi(getenv("HOS_FRAME_CARRY")));
        hos_frame_carry_step = on && !timed && cap == 60 && fps >= 15 && fps <= 60 && 60 % fps != 0;
    }
    if (!(steps++ % 3000)) hos_log("vi: real-time step on: ratio %.3f, game's frame rate %d", ratio, fps);
}
extern volatile int hos_talk_armed;   /* (host/hl_talklog.c: a talk request waits for its box) */
extern void hos_talk_poll(void);
/* HOS_PRESENT_TRACE=<csv>: native game present-call returns, not GPU completion or display times.
   Uses the existing frame ID/clock; a forced stop can lose the last second of buffered present records. */
static void present_trace(int64_t frame, int64_t now) {
    static FILE *file;
    static char buffer[64 * 1024];
    static int looked;
    static int64_t last, flushed;
    if (!looked) {
        const char *path = getenv("HOS_PRESENT_TRACE");
        looked = 1;
        if (path && *path) {
            file = fopen(path, "w");
            if (!file) hos_log("vi: could not open present trace %s", path);
        }
        if (file) {
            setvbuf(file, buffer, _IOFBF, sizeof buffer);
            fputs("frame,return_ns,interval_ns\n", file);
            flushed = now;
        }
    }
    if (!file) return;
    /* (STUT3) the record goes into the stream's 64 KB buffer; a full buffer or the once-a-second flush writes to the disk, and that
       write is made without the virtual core: on the PC 3050, with its commit at the limit, the presenting thread sat 2-12 s in it
       (WriteFile) holding core 4, and the game's threads waited for the core. Test runs only (HOS_PRESENT_TRACE) */
    char rec[64];
    const int n = snprintf(rec, sizeof rec, "%lld,%lld,%lld\n", (long long)frame, (long long)now, (long long)(frame > 1 ? now - last : 0));
    static size_t buffered;
    last = now;
    const int flush = now - flushed >= 1000000000LL;
    if (flush || buffered + (size_t)n >= sizeof buffer) {
        const int away = hos_vcore_away();
        fputs(rec, file);
        if (flush) fflush(file);
        if (away) hos_vcore_back();
        buffered = flush ? 0 : buffered + (size_t)n;
        if (flush) flushed = now;
        if (buffered >= sizeof buffer) buffered = 0;
    } else {
        fputs(rec, file);
        buffered += (size_t)n;
    }
}
/* (hookshot, TICK-014) HOS_SPEED_LOG=1: the game's clock against the wall clock, once a second. The frame-time block
   (*(*0x84c9e890), the object f_80706be0 hands f_83b6e300 each frame) holds the step the engine advances by, in 1/60 s:
   +16 the ratio (60 / nominal fps, from +0x2c8), +0 the step after the game's own time scales. Summed over the frames
   of a second they are the game-seconds of that wall second x 60: 60.0 is real speed */
static void speed_log(int64_t now) {
    static int on = -1;
    static int64_t start;
    static double sum_ratio, sum_step;
    static long frames;
    if (on < 0) on = getenv("HOS_SPEED_LOG") != NULL;
    if (!on) return;
    const uint64_t holder = G64(0x84c9e890), t = holder ? G64(holder) : 0;
    if (!t) return;
    float ratio, step;
    memcpy(&ratio, GP(t + 16), 4);
    memcpy(&step, GP(t + 0), 4);
    sum_ratio += ratio, sum_step += step, frames++;
    if (!start) start = now;
    if (now - start >= 1000000000LL) {
        const double s = (now - start) / 1e9;
        const uint64_t mod = hos_gfx_module;
        hos_log("vi: speed: %.3f s, %ld frames (%.1f fps), game 1/60 s a second: ratio %.2f, step %.2f, nominal %d", s, frames,
                frames / s, sum_ratio / s, sum_step / s, mod ? *(int *)GP(mod + 0x2c8) : -1);
        start = now, sum_ratio = sum_step = 0, frames = 0;
    }
}
/* (Claw 20/12) The stall watch, HOS_STALL_MS=<ms> (100 by default; 0: off): a host thread looks every 20 ms how long since the
   game's last present. Past that, and again at 500 ms, 1 s, 2 s and every 2 s after, it logs where the game's threads are
   (HOS_STALL_THREADS, names with commas: sead::MainThread and BaseProcExecutor0 by default; host/hos_thread.c's hos_thread_where:
   HeyListen.exe+<offset> and the guest lr, the guest frame chain too from 2 s) and the file call in progress (host/nn_fs.c), and
   how long the stop lasted once the presents come back. On the MSI Claw the game stopped for 0.3 to 17.7 s with no cause in the
   renderer's lines, one of them over a save */
extern volatile const char *hos_fs_busy_op, *hos_fs_busy_what;
extern volatile int64_t hos_fs_busy_since;
int hos_thread_where(const char *name, char *out, size_t cap, int frames);
static volatile int64_t stall_present_at;
static DWORD WINAPI stall_watch(LPVOID arg) {
    (void)arg;
    const int64_t first = (int64_t)(atof(getenv("HOS_STALL_MS")) * 1e6);
    char names[256];
    snprintf(names, sizeof names, "%s", getenv("HOS_STALL_THREADS") ? getenv("HOS_STALL_THREADS") : "sead::MainThread,BaseProcExecutor0");
    int64_t seen = 0, next = 0, logged_for = 0;
    for (;;) {
        Sleep(20);
        const int64_t last = __atomic_load_n(&stall_present_at, __ATOMIC_ACQUIRE), now = hos_now_ns();
        if (!last) continue;
        if (last != seen) {
            if (logged_for && logged_for == seen) hos_log("stall: the presents came back after %.0f ms", (last - seen) / 1e6);
            seen = last, next = first, logged_for = 0;
        }
        const int64_t gap = now - last;
        if (gap < next) continue;
        logged_for = last;
        next = next < 500000000LL ? 500000000LL : next < 1000000000LL ? 1000000000LL : next < 2000000000LL ? 2000000000LL : next + 2000000000LL;
        char fsnow[200] = "none";
        const int64_t fsat = __atomic_load_n(&hos_fs_busy_since, __ATOMIC_ACQUIRE);
        if (fsat) {
            const char *op = (const char *)hos_fs_busy_op, *what = (const char *)hos_fs_busy_what;
            snprintf(fsnow, sizeof fsnow, "%s %.120s for %.0f ms", op ? op : "?", what ? what : "?", (now - fsat) / 1e6);
        }
        hos_log("stall: no present for %.0f ms; file call now: %s", gap / 1e6, fsnow);
        char list[256];
        snprintf(list, sizeof list, "%s", names);
        for (char *tok = strtok(list, ","); tok; tok = strtok(NULL, ",")) {
            char where[700];
            if (hos_thread_where(tok, where, sizeof where, gap >= 2000000000LL)) hos_log("stall:   %s%s", tok, where);
        }
    }
    return 0;
}
static void stall_note_present(int64_t now) {
    static int on = -1;
    if (on < 0) {
        if (!getenv("HOS_STALL_MS")) _putenv("HOS_STALL_MS=100");
        on = atof(getenv("HOS_STALL_MS")) > 0;
        if (on) {
            HANDLE h = CreateThread(NULL, 64 * 1024, stall_watch, NULL, 0, NULL);
            if (h) CloseHandle(h), hos_log("stall: watching the presents (HOS_STALL_MS=%s, 0: off)", getenv("HOS_STALL_MS"));
            else on = 0;
        }
    }
    if (on) __atomic_store_n(&stall_present_at, now, __ATOMIC_RELEASE);
}
void hos_vi_native_presented(void) {
    static long long scan_n;
    const int64_t presented_at = hos_now_ns();   /* (one clock read for the stall watch and speed_log) */
    stall_note_present(presented_at);
    scan_dt(++scan_n);
    speed_log(presented_at);
    {   /* HOS_FRAME_SLEEP_MS (diagnostic): slower frames, for game speed against frame rate */
        static int ms = -1;
        if (ms < 0) ms = getenv("HOS_FRAME_SLEEP_MS") ? atoi(getenv("HOS_FRAME_SLEEP_MS")) : 0;
        if (ms) hos_sleep_ns(ms * 1000000LL);
    }
    const int limit = fps_limit();
    int rx_option(int id, int otherwise);
    /* (the game's rate above or below 60: its exact period, 0 for Unlimited; at 60, and in Per frame, the console's 1/60 s a display
       interval (present_interval is 1 in Real time, where the limit applies)) */
    const int64_t now = hos_now_ns();
    const int64_t period = limit == 60 || !rx_option(0, 1) ? 1000000000LL / 60 * present_interval : fps_period_ns();
    realtime_step(now);
    /* (behind by more than a frame: the next one is paced from now, with no burst to catch up) */
    next_frame_at = next_frame_at && now - next_frame_at < period ? next_frame_at + period : now + period;
    {   /* (the display queue: this frame is shown one interval after the last, or now when the display waits) */
        const int64_t n = shown_count, last = n ? shown_at[(n - 1) & 15] : 0;
        shown_at[n & 15] = last + period > now ? last + period : now;
        shown_count = n + 1;
    }
    const int64_t n = InterlockedIncrement64(&presents);
    present_trace(n, now);
    if (hos_talk_armed) hos_talk_poll();   /* (host/hl_talklog.c: a talk request still without its box after 10 s says so) */
    {   /* HOS_MKW_INTERVAL=<0|1|2>: the interval MKW's pacer is held at, through its own override (+0x210, any
           non-zero value is used as the interval): 1 (the default): a steady 60 fps; 2: 30; 0: the game's choice,
           which with frames between 16.7 and 33 ms swings between the two (25-27 fps, stutters). Its timing counts
           vsyncs, so an interval the renderer cannot keep slows the game down rather than dropping frames */
        static int forced = -1;
        if (forced < 0) forced = getenv("HOS_MKW_INTERVAL") ? atoi(getenv("HOS_MKW_INTERVAL")) : 1;
        if (hos_mkw_pacer && forced >= 0 && forced <= 2) G32(hos_mkw_pacer + 0x210) = (uint32_t)forced;
    }
    if (!window_start) window_start = now;
    frames_in_window++;
    /* (present-to-present intervals of the window, in buckets: which frames miss their vsync) */
    static int64_t last_present;
    static int hist[6];
    if (last_present) {
        const int64_t d = now - last_present;
        hist[d < 15500000 ? 0 : d < 17800000 ? 1 : d < 22000000 ? 2 : d < 30000000 ? 3 : d < 40000000 ? 4 : 5]++;
    }
    last_present = now;
    if (now - window_start >= 5000000000LL) {
        hos_log("vi: %lld frames presented (%.1f fps over the last %.1f s, interval %d)", (long long)n,
                frames_in_window * 1e9 / (double)(now - window_start), (now - window_start) / 1e9, present_interval);
        hos_log("vi: present intervals: <15.5 ms %d, 15.5-17.8 %d, 17.8-22 %d, 22-30 %d, 30-40 %d, over 40 %d", hist[0],
                hist[1], hist[2], hist[3], hist[4], hist[5]);
        memset(hist, 0, sizeof hist);
        window_start = now, frames_in_window = 0;
        const uint64_t pacer = hos_mkw_pacer, freq = pacer ? G64(0x837de940) : 0;   /* (MKW only: nvn_native.c) */
        if (pacer && freq)
            hos_log("vi: the game's pacer: frame work %.1f ms, excess %.1f ms, interval %d",
                    (double)(int64_t)G64(pacer + 0x128) * 1e3 / (double)freq,
                    (double)(int64_t)G64(pacer + 0x218) * 1e3 / (double)freq, (int)G32(pacer + 0x214)),
            hos_log("vi: pacer raw: now %llx f0 %llx 128 %llx e8 %llx 50 %x 210 %x 22c %x freq %llu", (unsigned long long)hos_ticks(),
                    (unsigned long long)G64(pacer + 0xf0), (unsigned long long)G64(pacer + 0x128),
                    (unsigned long long)G64(pacer + 0xe8), G32(pacer + 0x50), G32(pacer + 0x210), *(const uint8_t *)GP(pacer + 0x22c),
                    (unsigned long long)freq);
    }
}
