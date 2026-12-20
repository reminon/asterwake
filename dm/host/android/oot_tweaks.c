// SPDX-License-Identifier: GPL-3.0-or-later
// The Legend of Zelda: Ocarina of Time (Switch 2), main v131072 (build ID e0f3ccfaf50065ae4ea01eb5aeb13b1a): the game tweaks that are one value changed at one place each.
//   DM_OOT_TEXT_SPEED     how fast the letters of a text box appear (1 the game's own, 2, 4, or 1000000 for a whole page at once)
//   DM_OOT_INVINCIBLE     Link takes no damage while it is on
//   DM_OOT_DAMAGE_TAKEN   a factor on the life Link loses to a hit (0..8; 0.5 half, 2 double); Invincible wins
//   DM_OOT_FALL_DAMAGE    a factor on fall damage (0..8; 0 none)
//   DM_OOT_RUPEE_GAIN     a factor on the rupees the wallet gains (1..100); a spend is never touched
//   DM_OOT_PRICE_SCALE    a factor on shop prices (0..8; 0 free)
//   DM_OOT_TIME_SPEED     a factor on the time of day's pace (0..60; 0 stops the clock)
//   DM_OOT_SKIP_OPENING   skips the opening cutscenes (the introduction and the Kokiri Forest arrival) while it is on
//   DM_OOT_FOV            a factor on the gameplay camera's vertical field of view (0.5..2; kept within 5 and 140 degrees), not during an event
//   DM_OOT_MOVE_SPEED     a factor on Link's own walking and running speed (0.25..4)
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
//   K_OPEN_REQUEST 7  main+0xd7a83c (`add x29, sp, #0x10` in the event request, main+0xd7a820): x1 the request, whose event name pointer is at +6800. "Opening_Introduction" or
//                   "Opening_LoadingKokiriForest" arms the skip for 30 s; any other non-empty name disarms it. The request itself always goes on.
//   K_OPEN_TIMELINE 8 main+0x3b3bff0 (`stur x8, [x29, #-0x28]` in the timeline start, main+0x3b3bfb0): x8 the timeline's name, x19 the player. Armed, x8 points at a name no timeline
//                   has, so the manager's lookup (main+0x3b3bf30) answers -1 and the function leaves without starting it; bit 0 of [x19+0xf25] is cleared as Longshot does.
//   K_OPEN_QUERY 9    main+0xdc6cdc (`ldp x29, x30, [sp, #0x10]`, the end of the game's skip-allowed query): armed, w0 = 1, "the cutscene may be skipped".
//   K_FOV 10          main+0x4c52fc (`fmul s8, s0, s1`, camera lens update main+0x4c48c0): s0 the vertical angle just loaded from [x19+0x13c], x19 the camera. Scaled (and kept within 5 to
//                   140 degrees) only for the gameplay camera: its first view is a sead::LookAtCamera and the main camera manager's first camera's view, and no event plays. The lens fields
//                   written after it (+0xa0..+0xac) follow from s0.
//   K_LINK 11         main+0x4ae798 (`ldr x10, [x10]` in Link's movement update): x19 is Link, the one the actor manager says the player controls ([Link+0x18] the actor, [actor+0x270] the components).
//                   His character controller (components chain +0x50, +0x20, +0x10, +0x08, its vtable checked) is kept.
//   K_SPEED_FRAME 12  main+0x935428 and +0x9354e0 (`mov w9, #0x42700000` in the controller's step, main+0x9352f0): x0 the controller, s0 the forward speed in metres a frame.
//   K_SPEED_SECOND 13 main+0x539e08 (`ldr w9, [x8, #0x20]`...) and +0x944bf4: the same, s0 in metres a second. Only Link's own controller, and only a speed up to 15 m/s (a ledge climb
//                   sets about 55), is scaled; a scene's walk is scaled too (Longshot leaves it: it reads whether the stick is held, not read here).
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
#include <time.h>

#define OOT_TWEAKS_BUILD "e0f3ccfaf50065ae4ea01eb5aeb13b1a"
enum { K_TEXT = 0, K_LIFE_HIT = 1, K_LIFE_WRITE = 2, K_FALL = 3, K_RUPEE = 4, K_PRICE = 5, K_TIME = 6,
       K_OPEN_REQUEST = 7, K_OPEN_TIMELINE = 8, K_OPEN_QUERY = 9, K_FOV = 10, K_LINK = 11, K_SPEED_FRAME = 12, K_SPEED_SECOND = 13 };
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
    if (!(atomic_fetch_or_explicit(&g_told, bit, memory_order_relaxed) & bit)) LOG("oot tweaks: %s %.3f -> %.3f", what, was, now);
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


// ---- skip opening, field of view and movement speed
#define OFF_CAM_HOLDER 0x4c86bc0     // Longshot 0x84ca6bc0: a pointer to a pointer to the camera manager
#define OFF_EVENT_HOLDER 0x4c7e090   // Longshot 0x84c9e090: the same for the event manager (its active event at +104)
#define OFF_LOOKAT_VT 0x4bf8a88      // sead::LookAtCamera's vtable
#define OFF_CONTROLLER_VT 0x4c34f10  // the character controller's vtable
#define OFF_LINK_CLASS 0x4b4dfc0     // Link's class
#define OFF_ACTOR_MGR_HOLDER 0x4c7e0d0   // a pointer to the actor manager's pointer
#define OFF_ACTOR_MGR_CLASS 0x4bdfe68
#define OFF_CONTROLLED_CLASS 0x4b49698   // the class of the manager's controlled one (its actor at +0x18)
static const char SKIP_NAME[] = "~skip~";   // a timeline name nothing has

static uint8_t *main_base(void) { for (int i = 0; i < g_nmod; i++) if (!strcmp(g_mod[i].name, "main")) return g_mod[i].base; return NULL; }
static int readable(uint64_t p) { return p && !(p & 7); }
static int rd64(uint64_t p, uint64_t off, uint64_t *out) { if (!readable(p)) return 0; memcpy(out, (const void *)(uintptr_t)(p + off), 8); return *out != 0; }
static uint64_t mono_ns(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (uint64_t)t.tv_sec * 1000000000ull + (uint64_t)t.tv_nsec; }

static _Atomic uint64_t g_arm_until;    // the skip is armed until this time (0 not armed)
static _Atomic uint64_t g_link_ctrl;    // Link's character controller (0 not found)
#define ARM_NS 30000000000ull

static int armed(void) { uint64_t u = g_arm_until; return u && mono_ns() < u; }

static void open_request(uint64_t *r) {
    uint64_t req = r[1], name;
    if (!readable(req) || !rd64(req, 6800, &name)) return;
    const char *n = (const char *)(uintptr_t)name;
    if (!strcmp(n, "Opening_Introduction") || !strcmp(n, "Opening_LoadingKokiriForest")) {
        if (!armed()) told(K_OPEN_REQUEST, "skip opening armed", 0, 1);
        g_arm_until = mono_ns() + ARM_NS;
    } else if (*n) g_arm_until = 0;
}

// the gameplay camera: its first view a LookAtCamera, the main manager's first camera's view, and no event playing
static int gameplay_camera(uint64_t cam) {
    uint8_t *base = main_base();
    uint64_t views, view, vt, h, m, cams, first, mview, eh, em, ev;
    if (!base || !rd64(cam, 0x18, &views) || !rd64(views, 8, &view) || !rd64(view, 0, &vt) || vt != (uint64_t)(uintptr_t)base + OFF_LOOKAT_VT) return 0;
    if (!rd64((uint64_t)(uintptr_t)base + OFF_CAM_HOLDER, 0, &h) || !rd64(h, 0, &m)) return 0;
    if (!readable(m) || !*(const uint32_t *)(uintptr_t)(m + 32)) return 0;
    if (!rd64(m, 40, &cams) || !rd64(cams, 0, &first) || !rd64(first, 120, &mview) || mview != view) return 0;
    if (rd64((uint64_t)(uintptr_t)base + OFF_EVENT_HOLDER, 0, &eh) && rd64(eh, 0, &em) && readable(em)) {
        memcpy(&ev, (const void *)(uintptr_t)(em + 104), 8);
        if (ev) return 0;
    }
    return 1;
}

static void speed_gate(uint64_t *r, int kind, int second) {
    double f;
    if (!env_factor("DM_OOT_MOVE_SPEED", 0.25, 4, &f) || !build_ok()) return;
    uint64_t c = g_link_ctrl;
    if (!c || r[0] != c) return;
    float s = get_s(r, 0);
    if (!isfinite(s) || fabsf(s) * (second ? 1.0f : 60.0f) > 15.0f) return;
    set_s(r, 0, (float)(s * f));
    told(kind, "move speed", s, s * f);
}

static void gate2(uint64_t *r, int kind) {
    double f;
    switch (kind) {
    case K_OPEN_REQUEST:
        if (env_on("DM_OOT_SKIP_OPENING") && build_ok()) open_request(r);
        break;
    case K_OPEN_TIMELINE: {
        if (!env_on("DM_OOT_SKIP_OPENING") || !build_ok() || !armed()) return;
        r[8] = (uint64_t)(uintptr_t)SKIP_NAME;
        if (readable(r[19])) *(uint8_t *)(uintptr_t)(r[19] + 0xf25) &= (uint8_t)~1u;
        told(kind, "skip opening: timeline", 0, 1);
        break;
    }
    case K_OPEN_QUERY:
        if (!env_on("DM_OOT_SKIP_OPENING") || !build_ok() || !armed()) return;
        r[0] = 1;
        told(kind, "skip opening: may skip", 0, 1);
        break;
    case K_FOV: {
        if (!env_factor("DM_OOT_FOV", 0.5, 2, &f) || !build_ok()) return;
        float a = get_s(r, 0);
        if (!isfinite(a) || !(a > 0) || !(a < 3.14159265f) || !gameplay_camera(r[19])) return;
        float n = (float)(a * f);
        n = n < 0.08726646f ? 0.08726646f : n > 2.443461f ? 2.443461f : n;
        set_s(r, 0, n);
        told(kind, "field of view", a, n);
        break;
    }
    case K_LINK: {
        // x19 is Link (the object the player's movement update runs on): its class, the actor manager's controlled one naming the same actor, then actor +0x270 the components
        // and the controller from them (Longshot's player_controller)
        uint8_t *base = main_base();
        uint64_t link = r[19], b = (uint64_t)(uintptr_t)base, v, holder, mgr, ctl, actor, ca, p;
        static const unsigned chain[4] = {0x50, 0x20, 0x10, 0x08};
        if (!env_factor("DM_OOT_MOVE_SPEED", 0.25, 4, &f) || !base || !build_ok()) return;
        if (!rd64(link, 0, &v) || v != b + OFF_LINK_CLASS) return;
        if (!rd64(b + OFF_ACTOR_MGR_HOLDER, 0, &holder) || !rd64(holder, 0, &mgr) || !rd64(mgr, 0, &v) || v != b + OFF_ACTOR_MGR_CLASS) return;
        if (!rd64(mgr, 0x470, &ctl) || !rd64(ctl, 0, &v) || v != b + OFF_CONTROLLED_CLASS) return;
        if (!rd64(ctl, 0x18, &ca) || !rd64(link, 0x18, &actor) || actor != ca) return;   // the Link the player does not control is left alone
        if (!rd64(actor, 0x270, &p)) return;
        for (int i = 0; i < 4 && p; i++) { uint64_t q; if (!rd64(p, chain[i], &q)) { p = 0; break; } p = q; }
        if (p && rd64(p, 0, &v) && v == b + OFF_CONTROLLER_VT) { if (g_link_ctrl != p) told(kind, "link controller found", 0, 1); g_link_ctrl = p; }
        break;
    }
    case K_SPEED_FRAME: speed_gate(r, kind, 0); break;
    case K_SPEED_SECOND: speed_gate(r, kind, 1); break;
    }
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
    case K_OPEN_REQUEST: case K_OPEN_TIMELINE: case K_OPEN_QUERY: case K_FOV: case K_LINK: case K_SPEED_FRAME: case K_SPEED_SECOND:
        gate2(r, param);
        break;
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
