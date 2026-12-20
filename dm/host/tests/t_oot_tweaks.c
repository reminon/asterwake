// Ocarina of Time tweaks (android/oot_tweaks.c): each gate changes one register when its switch is set and the call is one the game made, and does nothing otherwise (unset, invalid,
// another main build, a component that is not Link's, a heal, a spend). Each case runs in its own process.
#include "../android/oot_tweaks.c"
#include <assert.h>
#include <stdio.h>
#include <sys/wait.h>
#include <unistd.h>

static module_t test_modules[1];
static _Alignas(16) uint8_t img[0x4d00000];   // a stand-in for main's image (offsets up to 0x4c86bc0)
module_t *g_mod = test_modules;
int g_nmod;
static void (*callbacks[OBS_MAX])(uint64_t *, int);
void gate_obs_set(int id, void (*fn)(uint64_t *, int)) { assert(id > 0 && id < OBS_MAX); callbacks[id] = fn; }

typedef struct { uint64_t r[100]; } regs_t;
static void gate(regs_t *g, int kind) { callbacks[OBS_OOT_TWEAKS](g->r, kind); }

// a fake life component: resource at +0x10 (name at +0x58 of it), the life parameter at +0x1c10 (value at +8)
static _Alignas(16) uint8_t comp[0x1d00], resource[0x100], param[16];
static void make_comp(const char *name) {
    memset(comp, 0, sizeof comp); memset(resource, 0, sizeof resource); memset(param, 0, sizeof param);
    strcpy((char *)resource + 0x58, name);
    *(uint64_t *)(comp + 0x10) = (uintptr_t)resource;
    *(uint64_t *)(comp + 0x1c10) = (uintptr_t)param;
}
static void life_regs(regs_t *g, uint32_t old, uint32_t next, uint32_t hit) {
    memset(g, 0, sizeof *g);
    g->r[19] = (uintptr_t)comp; g->r[13] = (uintptr_t)param + 8; g->r[11] = old; g->r[12] = next; g->r[9] = hit;
}
static void clear(void) {
    static const char *n[] = {"DM_OOT_SKIP_OPENING", "DM_OOT_FOV", "DM_OOT_MOVE_SPEED", "DM_OOT_TEXT_SPEED", "DM_OOT_INVINCIBLE", "DM_OOT_DAMAGE_TAKEN", "DM_OOT_FALL_DAMAGE", "DM_OOT_RUPEE_GAIN", "DM_OOT_PRICE_SCALE", "DM_OOT_TIME_SPEED"};
    for (unsigned i = 0; i < sizeof n / sizeof *n; i++) unsetenv(n[i]);
}

static void check(int which) {
    g_nmod = 1;
    strcpy(g_mod[0].name, "main");
    strcpy(g_mod[0].build_id, which == 9 ? "0000" : OOT_TWEAKS_BUILD);
    clear();
    regs_t g;
    switch (which) {
    case 0: {   // nothing set: nothing changes at any gate
        make_comp("Player");
        life_regs(&g, 12, 8, 4); gate(&g, K_LIFE_HIT); assert(g.r[12] == 8);
        memset(&g, 0, sizeof g); g.r[8] = 4; gate(&g, K_FALL); assert(g.r[8] == 4);
        memset(&g, 0, sizeof g); g.r[28] = 20; gate(&g, K_RUPEE); assert(g.r[28] == 20);
        memset(&g, 0, sizeof g); g.r[0] = 40; gate(&g, K_PRICE); assert(g.r[0] == 40);
        break;
    }
    case 1: {   // text speed: scales s0 when the pane has letters
        static _Alignas(8) uint8_t pane[0x100];
        setenv("DM_OOT_TEXT_SPEED", "4", 1);
        memset(&g, 0, sizeof g); g.r[19] = (uintptr_t)pane; set_s(g.r, 0, 0.5f);
        gate(&g, K_TEXT); assert(get_s(g.r, 0) == 0.5f);   // no letters: untouched
        *(uint16_t *)(pane + 0x6e) = 3;
        gate(&g, K_TEXT); assert(get_s(g.r, 0) == 2.0f);
        memset(&g, 0, sizeof g); g.r[19] = (uintptr_t)pane; set_s(g.r, 0, NAN); gate(&g, K_TEXT); assert(isnan(get_s(g.r, 0)));
        setenv("DM_OOT_TEXT_SPEED", "1000000", 1);
        memset(&g, 0, sizeof g); g.r[19] = (uintptr_t)pane; set_s(g.r, 0, 0.5f); gate(&g, K_TEXT); assert(get_s(g.r, 0) == 500000.0f);
        setenv("DM_OOT_TEXT_SPEED", "0.5", 1);   // below 1: refused
        memset(&g, 0, sizeof g); g.r[19] = (uintptr_t)pane; set_s(g.r, 0, 0.5f); gate(&g, K_TEXT); assert(get_s(g.r, 0) == 0.5f);
        memset(&g, 0, sizeof g); gate(&g, K_TEXT);   // no pane at all
        break;
    }
    case 2: {   // invincible: the life stays, at both writes; a heal and another actor are left
        make_comp("Player");
        setenv("DM_OOT_INVINCIBLE", "1", 1);
        life_regs(&g, 12, 4, 8); gate(&g, K_LIFE_HIT); assert((uint32_t)g.r[12] == 12);
        life_regs(&g, 12, 0, 40); gate(&g, K_LIFE_WRITE); assert((uint32_t)g.r[12] == 12);
        life_regs(&g, 12, 16, 0); gate(&g, K_LIFE_HIT); assert((uint32_t)g.r[12] == 16);   // a heal
        make_comp("Bokoblin");
        life_regs(&g, 12, 4, 8); gate(&g, K_LIFE_HIT); assert((uint32_t)g.r[12] == 4);
        make_comp("Player");
        life_regs(&g, 12, 4, 8); g.r[13] += 4; gate(&g, K_LIFE_HIT); assert((uint32_t)g.r[12] == 4);   // not the component's life parameter
        life_regs(&g, 12, 4, 8); g.r[19] = 0; gate(&g, K_LIFE_HIT); assert((uint32_t)g.r[12] == 4);
        setenv("DM_OOT_INVINCIBLE", "0", 1);
        life_regs(&g, 12, 4, 8); gate(&g, K_LIFE_HIT); assert((uint32_t)g.r[12] == 4);
        break;
    }
    case 3: {   // damage taken: half rounds up, double, none, never below 0; Invincible wins
        make_comp("Player");
        setenv("DM_OOT_DAMAGE_TAKEN", "0.5", 1);
        life_regs(&g, 12, 4, 8); gate(&g, K_LIFE_HIT); assert((uint32_t)g.r[12] == 8);
        life_regs(&g, 12, 11, 1); gate(&g, K_LIFE_HIT); assert((uint32_t)g.r[12] == 11);   // a quarter heart still hurts
        life_regs(&g, 12, 0, 60); gate(&g, K_LIFE_HIT); assert((uint32_t)g.r[12] == 0);   // a 60 hit halved is 30, still lethal
        life_regs(&g, 12, 0, 60); gate(&g, K_LIFE_WRITE); assert((uint32_t)g.r[12] == 6);   // the write's hit is the 12 the life lost, halved
        setenv("DM_OOT_DAMAGE_TAKEN", "2", 1);
        life_regs(&g, 12, 8, 4); gate(&g, K_LIFE_HIT); assert((uint32_t)g.r[12] == 4);
        life_regs(&g, 6, 4, 2); gate(&g, K_LIFE_HIT); assert((uint32_t)g.r[12] == 2);
        setenv("DM_OOT_DAMAGE_TAKEN", "0", 1);
        life_regs(&g, 12, 4, 8); gate(&g, K_LIFE_HIT); assert((uint32_t)g.r[12] == 12);
        setenv("DM_OOT_DAMAGE_TAKEN", "9", 1);   // out of range
        life_regs(&g, 12, 4, 8); gate(&g, K_LIFE_HIT); assert((uint32_t)g.r[12] == 4);
        setenv("DM_OOT_DAMAGE_TAKEN", "4", 1); setenv("DM_OOT_INVINCIBLE", "1", 1);
        life_regs(&g, 12, 8, 4); gate(&g, K_LIFE_HIT); assert((uint32_t)g.r[12] == 12);
        break;
    }
    case 4: {   // fall damage
        setenv("DM_OOT_FALL_DAMAGE", "0", 1);
        memset(&g, 0, sizeof g); g.r[8] = 8; gate(&g, K_FALL); assert(g.r[8] == 0);
        setenv("DM_OOT_FALL_DAMAGE", "0.5", 1);
        memset(&g, 0, sizeof g); g.r[8] = 3; gate(&g, K_FALL); assert(g.r[8] == 2);
        setenv("DM_OOT_FALL_DAMAGE", "2", 1);
        memset(&g, 0, sizeof g); g.r[8] = 3; gate(&g, K_FALL); assert(g.r[8] == 6);
        memset(&g, 0, sizeof g); g.r[8] = 0; gate(&g, K_FALL); assert(g.r[8] == 0);
        memset(&g, 0, sizeof g); g.r[8] = 5000; gate(&g, K_FALL); assert(g.r[8] == 5000);
        break;
    }
    case 5: {   // rupees: gains scale, a spend or zero does not, no overflow
        setenv("DM_OOT_RUPEE_GAIN", "10", 1);
        memset(&g, 0, sizeof g); g.r[28] = 20; gate(&g, K_RUPEE); assert(g.r[28] == 200);
        memset(&g, 0, sizeof g); g.r[28] = (uint32_t)-5; gate(&g, K_RUPEE); assert(g.r[28] == (uint32_t)-5);
        memset(&g, 0, sizeof g); gate(&g, K_RUPEE); assert(g.r[28] == 0);
        memset(&g, 0, sizeof g); g.r[28] = 0x7ffffff0; gate(&g, K_RUPEE); assert(g.r[28] == 0x7fffffff);
        setenv("DM_OOT_RUPEE_GAIN", "0.5", 1);   // below 1: refused
        memset(&g, 0, sizeof g); g.r[28] = 20; gate(&g, K_RUPEE); assert(g.r[28] == 20);
        break;
    }
    case 6: {   // prices
        setenv("DM_OOT_PRICE_SCALE", "0.5", 1);
        memset(&g, 0, sizeof g); g.r[0] = 40; gate(&g, K_PRICE); assert(g.r[0] == 20);
        memset(&g, 0, sizeof g); g.r[0] = 15; gate(&g, K_PRICE); assert(g.r[0] == 8);
        setenv("DM_OOT_PRICE_SCALE", "0", 1);
        memset(&g, 0, sizeof g); g.r[0] = 40; gate(&g, K_PRICE); assert(g.r[0] == 0);
        memset(&g, 0, sizeof g); g.r[0] = 0xffffffff; gate(&g, K_PRICE); assert(g.r[0] == 0xffffffff);   // not a price
        break;
    }
    case 7: {   // time of day
        setenv("DM_OOT_TIME_SPEED", "0", 1);
        memset(&g, 0, sizeof g); set_s(g.r, 0, 2.0f); gate(&g, K_TIME); assert(get_s(g.r, 0) == 0.0f);
        setenv("DM_OOT_TIME_SPEED", "5", 1);
        memset(&g, 0, sizeof g); set_s(g.r, 0, 2.0f); gate(&g, K_TIME); assert(get_s(g.r, 0) == 10.0f);
        memset(&g, 0, sizeof g); set_s(g.r, 0, -1.0f); gate(&g, K_TIME); assert(get_s(g.r, 0) == -1.0f);
        setenv("DM_OOT_TIME_SPEED", "61", 1);
        memset(&g, 0, sizeof g); set_s(g.r, 0, 2.0f); gate(&g, K_TIME); assert(get_s(g.r, 0) == 2.0f);
        break;
    }
    case 8: {   // an unknown kind does nothing
        setenv("DM_OOT_FALL_DAMAGE", "2", 1);
        memset(&g, 0, sizeof g); g.r[8] = 3; gate(&g, 99); assert(g.r[8] == 3);
        break;
    }
    case 9: {   // another main build: nothing changes anywhere
        make_comp("Player");
        setenv("DM_OOT_INVINCIBLE", "1", 1); setenv("DM_OOT_FALL_DAMAGE", "2", 1); setenv("DM_OOT_RUPEE_GAIN", "10", 1); setenv("DM_OOT_PRICE_SCALE", "2", 1); setenv("DM_OOT_TIME_SPEED", "5", 1);
        life_regs(&g, 12, 4, 8); gate(&g, K_LIFE_HIT); assert((uint32_t)g.r[12] == 4);
        memset(&g, 0, sizeof g); g.r[8] = 3; gate(&g, K_FALL); assert(g.r[8] == 3);
        memset(&g, 0, sizeof g); g.r[28] = 20; gate(&g, K_RUPEE); assert(g.r[28] == 20);
        memset(&g, 0, sizeof g); g.r[0] = 40; gate(&g, K_PRICE); assert(g.r[0] == 40);
        memset(&g, 0, sizeof g); set_s(g.r, 0, 2.0f); gate(&g, K_TIME); assert(get_s(g.r, 0) == 2.0f);
        break;
    }
    case 10: {   // skip opening: armed by an opening's name, then the timeline name, the flag and the skip query follow; another name disarms
        static _Alignas(16) uint8_t req[7000], player[0x1000];
        uint64_t name;
        memset(&g, 0, sizeof g); g.r[0] = 0; gate(&g, K_OPEN_QUERY); assert(g.r[0] == 0);   // not set, not armed
        setenv("DM_OOT_SKIP_OPENING", "1", 1);
        memset(&g, 0, sizeof g); gate(&g, K_OPEN_QUERY); assert(g.r[0] == 0);   // not armed yet
        memset(&g, 0, sizeof g); g.r[8] = 1234; g.r[19] = (uintptr_t)player; player[0xf25] = 3; gate(&g, K_OPEN_TIMELINE); assert(g.r[8] == 1234 && player[0xf25] == 3);
        name = (uintptr_t)"Opening_Introduction"; memcpy(req + 6800, &name, 8);
        memset(&g, 0, sizeof g); g.r[1] = (uintptr_t)req; gate(&g, K_OPEN_REQUEST);
        memset(&g, 0, sizeof g); g.r[8] = 1234; g.r[19] = (uintptr_t)player; gate(&g, K_OPEN_TIMELINE);
        assert(g.r[8] != 1234 && !strcmp((const char *)(uintptr_t)g.r[8], "~skip~") && player[0xf25] == 2);
        memset(&g, 0, sizeof g); gate(&g, K_OPEN_QUERY); assert(g.r[0] == 1);
        name = (uintptr_t)"Opening_LoadingKokiriForest"; memcpy(req + 6800, &name, 8);
        memset(&g, 0, sizeof g); g.r[1] = (uintptr_t)req; gate(&g, K_OPEN_REQUEST);
        memset(&g, 0, sizeof g); gate(&g, K_OPEN_QUERY); assert(g.r[0] == 1);
        name = (uintptr_t)"Some_Other_Event"; memcpy(req + 6800, &name, 8);
        memset(&g, 0, sizeof g); g.r[1] = (uintptr_t)req; gate(&g, K_OPEN_REQUEST);
        memset(&g, 0, sizeof g); gate(&g, K_OPEN_QUERY); assert(g.r[0] == 0);   // disarmed
        memset(&g, 0, sizeof g); g.r[1] = 0; gate(&g, K_OPEN_REQUEST);   // no request: nothing happens
        setenv("DM_OOT_SKIP_OPENING", "0", 1);
        name = (uintptr_t)"Opening_Introduction"; memcpy(req + 6800, &name, 8);
        memset(&g, 0, sizeof g); g.r[1] = (uintptr_t)req; gate(&g, K_OPEN_REQUEST);
        setenv("DM_OOT_SKIP_OPENING", "1", 1);
        memset(&g, 0, sizeof g); gate(&g, K_OPEN_QUERY); assert(g.r[0] == 0);   // the request was seen with the switch off: not armed
        break;
    }
    case 11: {   // field of view: the gameplay camera only, none during an event, kept within 5 and 140 degrees
        uint64_t p;
        g_mod[0].base = img;
        uint64_t b = (uintptr_t)img;
        p = b + 0x100000; memcpy(img + OFF_CAM_HOLDER, &p, 8);          // holder cell -> holder
        p = b + 0x100100; memcpy(img + 0x100000, &p, 8);                // holder -> manager
        *(uint32_t *)(img + 0x100100 + 32) = 1;
        p = b + 0x100200; memcpy(img + 0x100100 + 40, &p, 8);           // cameras
        p = b + 0x100300; memcpy(img + 0x100200, &p, 8);                // camera zero
        p = b + 0x100400; memcpy(img + 0x100300 + 120, &p, 8);          // its view
        p = b + 0x100500; memcpy(img + 0x100000 + 0x1000, &p, 8);       // (unused)
        p = b + 0x100600; memcpy(img + 0x100500, &p, 8);                // the camera's views
        memcpy(img + 0x100600 + 0x18, &(uint64_t){b + 0x100700}, 8);
        memcpy(img + 0x100700 + 8, &(uint64_t){b + 0x100400}, 8);       // views' first: the view
        uint64_t vt = b + OFF_LOOKAT_VT; memcpy(img + 0x100400, &vt, 8);
        // the camera is a record whose +0x18 points at views, views +8 at the view
        uint8_t *cam = img + 0x100800; p = b + 0x100700; memcpy(cam + 0x18, &p, 8);
        p = b + 0x100900; memcpy(img + OFF_EVENT_HOLDER, &p, 8); p = b + 0x100a00; memcpy(img + 0x100900, &p, 8);   // event manager, no event
        setenv("DM_OOT_FOV", "1.5", 1);
        memset(&g, 0, sizeof g); g.r[19] = (uintptr_t)cam; set_s(g.r, 0, 1.0f); gate(&g, K_FOV); assert(get_s(g.r, 0) == 1.5f);
        memset(&g, 0, sizeof g); g.r[19] = (uintptr_t)cam; set_s(g.r, 0, 2.0f); setenv("DM_OOT_FOV", "2", 1); gate(&g, K_FOV); assert(get_s(g.r, 0) > 2.44f && get_s(g.r, 0) < 2.4435f);   // clamped to 140 degrees
        setenv("DM_OOT_FOV", "1.5", 1);
        uint64_t one = 1; memcpy(img + 0x100a00 + 104, &one, 8);   // an event plays
        memset(&g, 0, sizeof g); g.r[19] = (uintptr_t)cam; set_s(g.r, 0, 1.0f); gate(&g, K_FOV); assert(get_s(g.r, 0) == 1.0f);
        memset(img + 0x100a00 + 104, 0, 8);
        memset(img + 0x100400, 0, 8);   // not a LookAtCamera
        memset(&g, 0, sizeof g); g.r[19] = (uintptr_t)cam; set_s(g.r, 0, 1.0f); gate(&g, K_FOV); assert(get_s(g.r, 0) == 1.0f);
        memcpy(img + 0x100400, &vt, 8);
        memset(&g, 0, sizeof g); g.r[19] = (uintptr_t)cam; set_s(g.r, 0, 4.0f); gate(&g, K_FOV); assert(get_s(g.r, 0) == 4.0f);   // not a lens
        memset(&g, 0, sizeof g); g.r[19] = 0; set_s(g.r, 0, 1.0f); gate(&g, K_FOV); assert(get_s(g.r, 0) == 1.0f);
        break;
    }
    case 12: {   // movement speed: only the controlled Link's controller, only speeds up to 15 m/s, in both units
        g_mod[0].base = img;
        uint64_t b = (uintptr_t)img, p;
        uint8_t *link = img + 0x200000, *actor = img + 0x200080, *comp = img + 0x200100, *a = img + 0x200180, *c2 = img + 0x200200, *c3 = img + 0x200300, *ctrl = img + 0x200400, *other = img + 0x200500;
        uint8_t *mgr = img + 0x200600, *ctl = img + 0x200700, *holder = img + 0x200800;
        p = b + OFF_LINK_CLASS; memcpy(link, &p, 8);
        p = (uintptr_t)actor; memcpy(link + 0x18, &p, 8);
        p = (uintptr_t)comp; memcpy(actor + 0x270, &p, 8);
        p = (uintptr_t)a; memcpy(comp + 0x50, &p, 8);
        p = (uintptr_t)c2; memcpy(a + 0x20, &p, 8);
        p = (uintptr_t)c3; memcpy(c2 + 0x10, &p, 8);
        p = (uintptr_t)ctrl; memcpy(c3 + 0x08, &p, 8);
        p = (uintptr_t)holder; memcpy(img + OFF_ACTOR_MGR_HOLDER, &p, 8);
        p = (uintptr_t)mgr; memcpy(holder, &p, 8);
        p = b + OFF_ACTOR_MGR_CLASS; memcpy(mgr, &p, 8);
        p = (uintptr_t)ctl; memcpy(mgr + 0x470, &p, 8);
        p = b + OFF_CONTROLLED_CLASS; memcpy(ctl, &p, 8);
        p = (uintptr_t)actor; memcpy(ctl + 0x18, &p, 8);   // the controlled one's actor is this Link's
        memset(&g, 0, sizeof g); g.r[19] = (uintptr_t)link; setenv("DM_OOT_MOVE_SPEED", "2", 1);
        gate(&g, K_LINK);   // the controller has no vtable yet: not kept
        memset(&g, 0, sizeof g); g.r[0] = (uintptr_t)ctrl; set_s(g.r, 0, 0.1f); gate(&g, K_SPEED_FRAME); assert(get_s(g.r, 0) == 0.1f);
        p = b + OFF_CONTROLLER_VT; memcpy(ctrl, &p, 8);
        memset(&g, 0, sizeof g); g.r[19] = (uintptr_t)link; gate(&g, K_LINK);
        memset(&g, 0, sizeof g); g.r[0] = (uintptr_t)ctrl; set_s(g.r, 0, 0.1f); gate(&g, K_SPEED_FRAME); assert(get_s(g.r, 0) == 0.2f);
        memset(&g, 0, sizeof g); g.r[0] = (uintptr_t)other; set_s(g.r, 0, 0.1f); gate(&g, K_SPEED_FRAME); assert(get_s(g.r, 0) == 0.1f);   // another controller
        memset(&g, 0, sizeof g); g.r[0] = (uintptr_t)ctrl; set_s(g.r, 0, 0.5f); gate(&g, K_SPEED_FRAME); assert(get_s(g.r, 0) == 0.5f);   // 30 m/s: a climb
        memset(&g, 0, sizeof g); g.r[0] = (uintptr_t)ctrl; set_s(g.r, 0, 4.0f); gate(&g, K_SPEED_SECOND); assert(get_s(g.r, 0) == 8.0f);
        memset(&g, 0, sizeof g); g.r[0] = (uintptr_t)ctrl; set_s(g.r, 0, 55.0f); gate(&g, K_SPEED_SECOND); assert(get_s(g.r, 0) == 55.0f);
        memset(&g, 0, sizeof g); g.r[0] = (uintptr_t)ctrl; set_s(g.r, 0, NAN); gate(&g, K_SPEED_SECOND); assert(isnan(get_s(g.r, 0)));
        // a Link the player does not control must not take the controller
        uint8_t *link2 = img + 0x201000, *actor2 = img + 0x201080;
        p = b + OFF_LINK_CLASS; memcpy(link2, &p, 8); p = (uintptr_t)actor2; memcpy(link2 + 0x18, &p, 8);
        p = (uintptr_t)comp; memcpy(actor2 + 0x270, &p, 8);
        memset(&g, 0, sizeof g); g.r[0] = (uintptr_t)other; set_s(g.r, 0, 0.1f); gate(&g, K_SPEED_FRAME); assert(get_s(g.r, 0) == 0.1f);
        memset(&g, 0, sizeof g); g.r[19] = (uintptr_t)link2; gate(&g, K_LINK);
        memset(&g, 0, sizeof g); g.r[0] = (uintptr_t)ctrl; set_s(g.r, 0, 0.1f); gate(&g, K_SPEED_FRAME); assert(get_s(g.r, 0) == 0.2f);   // still the controlled Link's
        setenv("DM_OOT_MOVE_SPEED", "5", 1);   // out of range
        memset(&g, 0, sizeof g); g.r[0] = (uintptr_t)ctrl; set_s(g.r, 0, 4.0f); gate(&g, K_SPEED_SECOND); assert(get_s(g.r, 0) == 4.0f);
        break;
    }
    }
}

int main(void) {
    static const int cases[] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12};
    for (unsigned i = 0; i < sizeof cases / sizeof *cases; i++) {
        pid_t child = fork();
        assert(child >= 0);
        if (!child) { check(cases[i]); _exit(0); }
        int status;
        assert(waitpid(child, &status, 0) == child);
        if (!WIFEXITED(status) || WEXITSTATUS(status)) { fprintf(stderr, "oot tweaks case %d failed\n", cases[i]); return 1; }
    }
    puts("oot tweaks: 13 cases passed");
    return 0;
}
