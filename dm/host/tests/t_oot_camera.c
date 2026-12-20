// Ocarina of Time camera (android/oot_camera.c): the speed gate points x0 at a scaled copy and leaves the game's table alone, the stick gate flips the yaw and pitch flag bits, and
// both do nothing while their switch is unset or invalid, outside the game's build, or on a value the game did not make. Each case runs in its own process.
#include "../android/oot_camera.c"
#include <assert.h>
#include <stdio.h>
#include <sys/wait.h>
#include <unistd.h>

static module_t test_modules[1];
module_t *g_mod = test_modules;
int g_nmod;
static void (*callbacks[OBS_MAX])(uint64_t *, int);

void gate_obs_set(int id, void (*fn)(uint64_t *, int)) {
    assert(id > 0 && id < OBS_MAX);
    callbacks[id] = fn;
}

static _Alignas(16) float table = 90.0f;   // the game's speed

static float run_speed(uint64_t *x0_out) {
    uint64_t r[31] = {0};
    r[0] = (uintptr_t)&table;
    callbacks[OBS_OOT_CAMERA](r, K_SPEED);
    *x0_out = r[0];
    float v;
    memcpy(&v, (void *)(uintptr_t)r[0], 4);   // what `ldr s0, [x0]` then reads
    return v;
}
static uint64_t run_stick(uint64_t x2) {
    uint64_t r[31] = {0};
    r[2] = x2;
    callbacks[OBS_OOT_CAMERA](r, K_STICK);
    return r[2];
}

static void check(int which) {
    g_nmod = 1;
    strcpy(g_mod[0].name, "main");
    strcpy(g_mod[0].build_id, which == 9 ? "0000" : OOT_CAMERA_BUILD);
    unsetenv("DM_OOT_CAMERA_SPEED"); unsetenv("DM_OOT_CAMERA_INVERT_X"); unsetenv("DM_OOT_CAMERA_INVERT_Y");
    uint64_t x0;
    switch (which) {
    case 0:   // nothing set: the game's own table, x0 untouched, flags untouched
        assert(run_speed(&x0) == 90.0f && x0 == (uintptr_t)&table);
        assert(run_stick(0x5) == 0x5);
        break;
    case 1:   // speed 1.5 and 0.5: a copy, never the game's table, never accumulating
        setenv("DM_OOT_CAMERA_SPEED", "1.5", 1);
        for (int i = 0; i < 50; i++) { assert(run_speed(&x0) == 135.0f); assert(x0 != (uintptr_t)&table); assert(table == 90.0f); }
        setenv("DM_OOT_CAMERA_SPEED", "0.5", 1);
        assert(run_speed(&x0) == 45.0f && table == 90.0f);
        unsetenv("DM_OOT_CAMERA_SPEED");   // live reset
        assert(run_speed(&x0) == 90.0f && x0 == (uintptr_t)&table);
        break;
    case 2: {   // invalid values: the game's own
        static const char *bad[] = {"", "abc", "0", "0.05", "9", "-1", "nan", "1.5x"};
        for (unsigned i = 0; i < sizeof bad / sizeof *bad; i++) { setenv("DM_OOT_CAMERA_SPEED", bad[i], 1); assert(run_speed(&x0) == 90.0f && x0 == (uintptr_t)&table); }
        break;
    }
    case 3:   // invert yaw only, pitch only, both; the zero-stick bit and the high half of x2 stay; the game's own invert is cancelled
        setenv("DM_OOT_CAMERA_INVERT_X", "1", 1);
        assert(run_stick(0) == 2 && run_stick(2) == 0 && run_stick(1) == 3 && run_stick(0xdead00000000ull | 4) == (0xdead00000000ull | 6));
        unsetenv("DM_OOT_CAMERA_INVERT_X");
        setenv("DM_OOT_CAMERA_INVERT_Y", "1", 1);
        assert(run_stick(0) == 4 && run_stick(4) == 0);
        setenv("DM_OOT_CAMERA_INVERT_X", "1", 1);
        assert(run_stick(0) == 6 && run_stick(6) == 0 && run_stick(7) == 1);
        setenv("DM_OOT_CAMERA_INVERT_X", "0", 1); setenv("DM_OOT_CAMERA_INVERT_Y", "", 1);   // "0" and empty: off
        assert(run_stick(5) == 5);
        break;
    case 4: {   // a value the game did not make (NaN, absurd) or a null / unaligned pointer: x0 untouched
        setenv("DM_OOT_CAMERA_SPEED", "2", 1);
        float bad[] = {NAN, 1e9f, INFINITY};
        for (int i = 0; i < 3; i++) { float keep = table; table = bad[i]; run_speed(&x0); assert(x0 == (uintptr_t)&table); table = keep; }
        uint64_t r[31] = {0}; callbacks[OBS_OOT_CAMERA](r, K_SPEED); assert(r[0] == 0);
        r[0] = (uintptr_t)&table + 1; callbacks[OBS_OOT_CAMERA](r, K_SPEED); assert(r[0] == (uintptr_t)&table + 1);
        break;
    }
    case 5:   // an unknown parameter does nothing
        setenv("DM_OOT_CAMERA_SPEED", "2", 1); setenv("DM_OOT_CAMERA_INVERT_X", "1", 1);
        { uint64_t r[31] = {0}; r[0] = (uintptr_t)&table; r[2] = 1; callbacks[OBS_OOT_CAMERA](r, 7); assert(r[0] == (uintptr_t)&table && r[2] == 1); }
        break;
    case 6:   // a second call after the first: the same copy, the same answer
        setenv("DM_OOT_CAMERA_SPEED", "2", 1);
        assert(run_speed(&x0) == 180.0f);
        break;
    case 9:   // another main build: nothing changes
        setenv("DM_OOT_CAMERA_SPEED", "2", 1); setenv("DM_OOT_CAMERA_INVERT_X", "1", 1);
        assert(run_speed(&x0) == 90.0f && x0 == (uintptr_t)&table);
        assert(run_stick(0) == 0);
        break;
    }
}

int main(void) {
    static const int cases[] = {0, 1, 2, 3, 4, 5, 6, 9};
    for (unsigned i = 0; i < sizeof cases / sizeof *cases; i++) {
        pid_t child = fork();
        assert(child >= 0);
        if (!child) { check(cases[i]); _exit(0); }
        int status;
        assert(waitpid(child, &status, 0) == child);
        if (!WIFEXITED(status) || WEXITSTATUS(status)) { fprintf(stderr, "oot camera case %d failed\n", cases[i]); return 1; }
    }
    puts("oot camera: 8 camera cases passed");
    return 0;
}
