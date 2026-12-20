// SPDX-License-Identifier: GPL-3.0-or-later
// The Legend of Zelda: Ocarina of Time (Switch 2), main v131072 (build ID e0f3ccfaf50065ae4ea01eb5aeb13b1a): the game tweaks that are one value changed at one place each.
//   DM_OOT_TEXT_SPEED     how fast the letters of a text box appear (1 the game's own, 2, 4, or 1000000 for a whole page at once)
//   DM_OOT_INVINCIBLE     Link takes no damage while it is on
//   DM_OOT_DAMAGE_TAKEN   a factor on the life Link loses to a hit (0..8; 0.5 half, 2 double); Invincible wins
//   DM_OOT_FALL_DAMAGE    a factor on fall damage (0..8; 0 none)
//   DM_OOT_RUPEE_GAIN     a factor on the rupees the wallet gains (1..100); a spend is never touched
//   DM_OOT_PRICE_SCALE    a factor on shop prices (0..8; 0 free)
//   DM_OOT_TIME_SPEED     a factor on the time of day's pace (0..60; 0 stops the clock)
// Each is read at every use, so the in-game panel's slider or `nxctl.sh env` changes it live; unset, empty, out of range or exactly 1 (0 for the toggle) leaves the game's own value.
//
// The levers (patches.py OBS rows, OBS_OOT_TWEAKS; the parameter says which). Each gate is on one instruction whose original word is position independent; the callback changes a
// register before it runs and the game then carries on with the changed value. Nothing is written into the game's memory.
//   K_TEXT 0        main+0xafe1b4, `ldrh w9, [x19, #0x6e]` in the text pane's letter step (main+0xafe140): s0 is the step's time and x19 the pane's LetterAnimControl, whose letter count is
//                   at +0x6e. With letters, s0 is scaled, so the letters come that much faster. (Not the sages' last words, which Longshot leaves at the game's pace; not done here.)
//   K_LIFE_HIT 1    main+0x49dcf8, the damage's `cas w11, w12, [x13]` (function main+0x49d8c0): x19 the life component, x13 the life's address, w11 the life before, w12 the life the
//                   game writes, w9 the hit whole (before the game clamped the life at 0). Link is told by his life component's resource name "Player" (resource at +0x10, name inline at
//                   +0x58 of it) and the life address being the component's life parameter (+0x1c10) + 8. Invincible writes w12 = w11; Damage taken writes w12 = w11 - ceil(hit * factor).
//   K_LIFE_WRITE 2  main+0x49ded0, the function's other `cas` (`add w12, w11, w10` just before it): the same registers without w9; the hit is w11 - w12.
//   K_FALL 3        main+0x482930, `mov w9, #0x400` just after `ldr w8, [x19, #0xc]` loaded a fall's damage (function main+0x482740): w8 is scaled.
//   K_RUPEE 4       main+0x110de20, `mov w8, #0x3bd4` in the pouch's add (function main+0x110d570): w28 is the amount the wallet gains; scaled while it is above 0.
//   K_PRICE 5       main+0x2889e60, `cmp x26, #8` just after the shop entry's price came back in w0 (function main+0x2889d40): w0 is scaled.
//   K_TIME 6        main+0x3cdfc0, `fcvtzs w8, s0` in the world clock's step (function main+0x3cdf70): s0 is the step's game seconds (twice the step), about to be cut to whole ones.
//                   Whole seconds only: a factor under 1 that cuts a frame's share below 1 second stops the clock (use 0.5 or 0).
//
// Sites and the idea: Longshot (GPL-3.0-or-later) text.letterStep, player.lifeHit / player.lifeWrite, rules.fall / rules.rupees / rules.price and frame.wholeTimeOfDay, same game build.
// UNVERIFIED on a device. Not done: the sages' pace, the text size, healing, set-time (it calls a game function).
#include "hle.h"
#include "dm.h"
#include <math.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define OOT_TWEAKS_BUILD "e0f3ccfaf50065ae4ea01eb5aeb13b1a"
enum { K_TEXT = 0, K_LIFE_HIT = 1, K_LIFE_WRITE = 2, K_FALL = 3, K_RUPEE = 4, K_PRICE = 5, K_TIME = 6 };
enum { REG_W9 = 9, REG_W11 = 11, REG_W12 = 12, REG_W28 = 28, REG_COMPONENT = 19, REG_LIFE_ADDR = 13, REG_Q = 32 };   // r[REG_Q + 2n] is the low half of q(n), s(n) its low word

static _Atomic int g_build_ok = -1;     // -1 not checked yet, 0 another main build, 1 main v131072
static _Atomic unsigned g_told;         // one bit a kind: its first change is said in the log

static int build_ok(void) {
    int ok = g_build_ok;
    if (ok < 0) {
        ok = !strcmp(dm_main_build(), OOT_TWEAKS_BUILD);
        if (!ok) LOG("[RED] oot tweaks: a gate ran outside main %s; the game's own values", OOT_TWEAKS_BUILD);
        g_build_ok = ok;
    }
    return ok;
}

// the factor an env var gives: true when it is set, a number in lo..hi and not exactly 1 (the game's own)
static int env_factor(const char *name, double lo, double hi, double *out) {
    const char *e = getenv(name);
    if (!e || !*e) return 0;
    char *end;
    double v = strtod(e, &end);
    if (*end || !(v >= lo && v <= hi) || v == 1.0) return 0;
    *out = v;
    return 1;
}
static int env_on(const char *name) {
    const char *e = getenv(name);
    return e && *e && strcmp(e, "0");
}

static float get_s(const uint64_t *r, int n) { float f; memcpy(&f, &r[REG_Q + 2 * n], 4); return f; }
static void set_s(uint64_t *r, int n, float f) { memcpy(&r[REG_Q + 2 * n], &f, 4); }

static void told(int kind, const char *what, double was, double now) {
    unsigned bit = 1u << kind;
    if (!(atomic_fetch_or_explicit(&g_told, bit, memory_order_relaxed) & bit)) LOGQ(misc, "oot tweaks: %s %.3f -> %.3f", what, was, now);
}

// Link's life component: x19 the component, field the address the game writes; the component's life parameter (+0x1c10) names it (+8) and its resource (+0x10) is "Player"
static int is_link(uint64_t comp, uint64_t field) {
    if (!comp || (comp & 7) || !field || (field & 3)) return 0;
    uint64_t cur = *(const uint64_t *)(uintptr_t)(comp + 0x1c10);
    if (!cur || (cur & 3) || cur + 8 != field) return 0;
    uint64_t res = *(const uint64_t *)(uintptr_t)(comp + 0x10);
    if (!res || (res & 7)) return 0;
    return !strncmp((const char *)(uintptr_t)(res + 0x58), "Player", 7);
}

static uint32_t scaled_hit(uint32_t hit, double factor) {
    double q = ceil((double)hit * factor);
    return q <= 0 ? 0 : q >= 4294967295.0 ? 0xffffffffu : (uint32_t)q;
}

static void life_gate(uint64_t *r, int kind) {
    uint32_t old = (uint32_t)r[REG_W11], next = (uint32_t)r[REG_W12];
    if (next >= old) return;   // a heal, or no change
    int invincible = env_on("DM_OOT_INVINCIBLE");
    double f = 1;
    int scaled = !invincible && env_factor("DM_OOT_DAMAGE_TAKEN", 0, 8, &f);
    if (!invincible && !scaled) return;
    if (!build_ok() || !is_link(r[REG_COMPONENT], r[REG_LIFE_ADDR])) return;
    uint32_t hit = kind == K_LIFE_HIT ? (uint32_t)r[REG_W9] : old - next;
    if (kind == K_LIFE_HIT && hit < old - next) hit = old - next;   // the hit is whole, never less than what lowers the life
    uint32_t q = invincible ? 0 : scaled_hit(hit, f);
    uint32_t out = q >= old ? 0 : old - q;
    r[REG_W12] = out;
    told(kind, invincible ? "invincible: life" : "damage taken: life", old - next, old - out);
}

static void oot_tweaks_gate(uint64_t *r, int param) {
    double f;
    switch (param) {
    case K_TEXT: {
        if (!env_factor("DM_OOT_TEXT_SPEED", 1, 1e6, &f) || !build_ok()) return;
        uint64_t pane = r[REG_COMPONENT];
        if (!pane || (pane & 7) || !*(const uint16_t *)(uintptr_t)(pane + 0x6e)) return;   // no letters: the game goes on to its return
        float s = get_s(r, 0);
        if (!isfinite(s) || s < 0 || s > 1e6f) return;
        set_s(r, 0, (float)(s * f));
        told(K_TEXT, "text speed step", s, s * f);
        break;
    }
    case K_LIFE_HIT:
    case K_LIFE_WRITE:
        life_gate(r, param);
        break;
    case K_FALL: {
        if (!env_factor("DM_OOT_FALL_DAMAGE", 0, 8, &f) || !build_ok()) return;
        uint32_t d = (uint32_t)r[8];
        if (!d || d > 1000) return;   // none, or not a damage the game made
        uint32_t n = scaled_hit(d, f);
        r[8] = n;
        told(K_FALL, "fall damage", d, n);
        break;
    }
    case K_RUPEE: {
        if (!env_factor("DM_OOT_RUPEE_GAIN", 1, 100, &f) || !build_ok()) return;
        int32_t a = (int32_t)r[REG_W28];
        if (a <= 0) return;   // a spend, or nothing
        double v = (double)a * f;
        r[REG_W28] = v >= 2147483647.0 ? 2147483647u : (uint32_t)v;
        told(K_RUPEE, "rupee gain", a, (double)(uint32_t)r[REG_W28]);
        break;
    }
    case K_PRICE: {
        if (!env_factor("DM_OOT_PRICE_SCALE", 0, 8, &f) || !build_ok()) return;
        uint32_t p = (uint32_t)r[0];
        if (!p || p > 9999) return;   // no price, or not one the game made
        uint32_t n = (uint32_t)(p * f + 0.5);
        r[0] = n;
        told(K_PRICE, "shop price", p, n);
        break;
    }
    case K_TIME: {
        if (!env_factor("DM_OOT_TIME_SPEED", 0, 60, &f) || !build_ok()) return;
        float s = get_s(r, 0);
        if (!isfinite(s) || s < 0 || s > 1e6f) return;
        set_s(r, 0, (float)(s * f));
        told(K_TIME, "time of day step", s, s * f);
        break;
    }
    }
}

__attribute__((constructor)) static void oot_tweaks_attach(void) { gate_obs_set(OBS_OOT_TWEAKS, oot_tweaks_gate); }
