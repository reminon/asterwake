// SPDX-License-Identifier: GPL-3.0-or-later
// The Legend of Zelda: Ocarina of Time (Switch 2), main v131072 (build ID e0f3ccfaf50065ae4ea01eb5aeb13b1a): the camera's stick speed and its axes' direction
// (DM_OOT_CAMERA_SPEED, DM_OOT_CAMERA_INVERT_X, DM_OOT_CAMERA_INVERT_Y).
//
// Where the game turns its camera. Four small functions work out how fast the right stick turns it and return that in s0: the player camera's yaw speed (main+0x623f10) and pitch
// speed (main+0x623b60), and two level-2 ones (main+0x2e821f0, +0x2e82220). Each ends by loading the speed from the game's option table through x0 (`ldr s0, [x0]`, the yaw one then
// multiplying by the value it loaded first); the callers multiply that by the stick, the frame time and -0.5. The stick is stored by main+0x37c300 (x1 the raw input, x2 the flags the
// game builds from its own options) at +0x538 (yaw axis) and +0x53c (pitch axis) of the camera state; flag bit 0 zeroes it, bit 1 negates the yaw axis and bit 2 the pitch axis.
//
// The levers (patches.py OBS rows, OBS_OOT_CAMERA). Parameter 0, on each speed load: the callback reads the game's value from [x0], writes value * DM_OOT_CAMERA_SPEED into a
// thread-local copy and points x0 at it, so the load reads the scaled speed; the game's table is never written, so nothing accumulates (x0 is not read again after the load on any
// path of the four functions). Parameter 1, on the stick update's `mov x21, x2`: the callback flips flag bits 1 and 2 of x2 for DM_OOT_CAMERA_INVERT_X / _Y, so a game whose own
// invert option is on is inverted back. Read at every use, so the in-game panel's slider or `nxctl.sh env` changes them live; unset or invalid leaves the game's own.
//
// Sites and the idea: Longshot (GPL-3.0-or-later) camera.yawSpeed / pitchSpeed (+ Level2) and camera.gyroStick, same game build. UNVERIFIED on a device. Not covered yet: the camera's
// own recentring (camera.followYaw, needs a stub) and the stick's dead zone.
#include "hle.h"
#include "dm.h"
#include <math.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define OOT_CAMERA_BUILD "e0f3ccfaf50065ae4ea01eb5aeb13b1a"
enum { K_SPEED = 0, K_STICK = 1, FLAG_YAW = 2, FLAG_PITCH = 4 };

static _Thread_local _Alignas(16) float t_speed[4];   // the scaled speed the next load reads
static _Atomic int g_build_ok = -1;                    // -1 not checked yet, 0 another main build, 1 main v131072
static _Atomic float g_logged_scale = -1;

static int build_ok(void) {
    int ok = g_build_ok;
    if (ok < 0) {
        ok = !strcmp(dm_main_build(), OOT_CAMERA_BUILD);
        if (!ok) LOG("[RED] oot camera: the gate ran outside main %s; the game's own camera", OOT_CAMERA_BUILD);
        g_build_ok = ok;
    }
    return ok;
}

// 1 = the game's own: unset, empty, a number that is not in 0.1..8, or exactly 1
static float camera_scale(void) {
    const char *e = getenv("DM_OOT_CAMERA_SPEED");
    if (!e || !*e) return 1.0f;
    char *end;
    double v = strtod(e, &end);
    if (*end || !(v >= 0.1 && v <= 8.0)) return 1.0f;
    return (float)v;
}

static int flag_on(const char *name) {
    const char *e = getenv(name);
    return e && *e && strcmp(e, "0");
}

static void oot_camera_gate(uint64_t *r, int param) {
    if (param == K_SPEED) {
        float scale = camera_scale();
        if (scale == 1.0f || !build_ok()) return;
        uint64_t p = r[0];
        if (!p || (p & 3)) return;
        float v;
        memcpy(&v, (void *)(uintptr_t)p, 4);
        if (!isfinite(v) || fabsf(v) > 1e6f) return;   // no speed the game made
        t_speed[0] = v * scale;
        r[0] = (uint64_t)(uintptr_t)t_speed;
        if (atomic_exchange_explicit(&g_logged_scale, scale, memory_order_relaxed) != scale)
            LOGQ(misc, "oot camera: speed %.3f -> %.3f (x%.2f)", v, t_speed[0], scale);
    } else if (param == K_STICK) {
        uint64_t flip = (flag_on("DM_OOT_CAMERA_INVERT_X") ? FLAG_YAW : 0) | (flag_on("DM_OOT_CAMERA_INVERT_Y") ? FLAG_PITCH : 0);
        if (!flip || !build_ok()) return;
        r[2] ^= flip;   // only the two low flag bits of w2; the upper half of x2 is not read
    }
}

__attribute__((constructor)) static void oot_camera_attach(void) { gate_obs_set(OBS_OOT_CAMERA, oot_camera_gate); }
