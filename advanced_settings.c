// Advanced Settings 1.0.1: an ADVANCED section at the end of the game's own Settings window, after the "Half-rate physics" row (the GRAPHICS
// section), drawn in the game's own style: label, dotted leader line, widget. Requires the Mod Settings library (mods\mod_settings).
// Built for Dirt Town 0.2.0, game id 8bc760ee0dcf, Dirt Town Mod Loader 4.1.1 or newer.
//
// All addresses are RVAs of dirttown.exe, found by disassembly of that build.
//   0x1337920..0x133B81D   the Settings window function. Its frame holds the layout, read through the hook's caller:
//       [rsp+0x180] float* row width   [rsp+0x188] float* row height   [rsp+0x190] float* UI scale
//       [rsp+0x198] void** draw list   [rsp+0x1A0] colour block (u32 at +8: the leader line colour)
//   0xCB432A   call 0xEF5F0 (the camera's projection: Mat4* f(Mat4* out, const Cam*, float aspect, float far)), the main
//              view's call in the frame function (0x97AFA8, in another function, is never reached in play). Hooked to lower far (xmm3) to the render distance.
//   0xCC7DE1   call 0xCC3490 (parse look.toml into the renderer's "look" table: rcx = the table, rdx = the path).
//              Hooked to learn where the table lives. Its fields are plain floats (offsets below, found from the
//              parser's name -> field calls), read by the renderer; each frame the options write them from the
//              game's own value times the option's percentage.
#include <windows.h>
#include <intrin.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "modloader.h"

#include "mod_settings.h"
#define MOD "advanced_settings"
#define GAME_ID "8bc760ee0dcf"

#define RVA_LOOK_SITE    0xCC7DE1u
#define RVA_LOOK_PARSE   0xCC3490u
#define RVA_CAM_SITE     0xCB432Au   // the frame function's view: far = max(2000, the site's diagonal), aspect = window w / h
#define RVA_CAM_FN       0xEF5F0u
#define RVA_SETCUR       0x18494B0u   // void SetCursorPos(const float xy[2])
#define RVA_GETCUR       0x1849490u   // uint64 GetCursorPos(): x in the low float, y in the high one
#define RVA_DUMMY        0x18D9790u   // void Dummy(const float size[2])
#define RVA_TR           0x13BE2D0u   // const char* translate(const char*)
#define RVA_HEADING      0x133C880u   // void heading(const char*)
#define RVA_TEXT         0x133C440u   // void text(int font, uint64 pos, const char*, float, int)
#define RVA_TEXTW        0x133C350u   // uint64 text width(int font, const char*, float): width in the low float
#define RVA_LEADER       0x1376FC0u   // void dotted line(void* drawlist, float x1, float x2, float y, uint32 colour)
#define RVA_TOGGLE       0x137BB70u   // void toggle(const char* id, bool* v)
#define RVA_TOGGLE_W     0x137C210u   // float toggle width()
#define RVA_SLIDER       0x137C230u   // bool slider(const char* id, float* v, float min, float max, int, int)
#define RVA_K_SLIDER_W   0x1E54424u   // float 8.0: slider width in UI scales
#define RVA_K_TEXT_Y     0x1E543D0u   // float 0.3
#define RVA_K_HALF       0x1E543E0u   // float 0.5
#define RVA_K_LINE_Y     0x1E543D8u   // float 0.9
#define RVA_K_WIDGET_Y   0x1E543DCu   // float 0.18

typedef uint64_t (*GetCurFn)(void);
typedef void (*SetCurFn)(const float*);
typedef void (*DummyFn)(const float*);
typedef const char* (*TrFn)(const char*);
typedef void (*HeadingFn)(const char*);
typedef void (*TextFn)(int, uint64_t, const char*, float, int);
typedef uint64_t (*TextWFn)(int, const char*, float);
typedef void (*LeaderFn)(void*, float, float, float, uint32_t);
typedef void (*ToggleFn)(const char*, uint8_t*);
typedef float (*ToggleWFn)(void);
typedef uint8_t (*SliderFn)(const char*, float*, float, float, int, int);

static const MLApi* ml;
static uint8_t* base;

#define FN(T, rva) ((T)(base + (rva)))
#define KF(rva) (*(const float*)(base + (rva)))

static float lo(uint64_t p) { float f; memcpy(&f, &p, 4); return f; }
static float hi(uint64_t p) { float f; memcpy(&f, (uint8_t*)&p + 4, 4); return f; }
static uint64_t pack(float x, float y) { uint64_t p; memcpy(&p, &x, 4); memcpy((uint8_t*)&p + 4, &y, 4); return p; }

// ---- the options of the section.
//   K_TOGGLE  the game's own toggle; 1 = the game's behaviour
//   K_STEPS   a slider that snaps to levels (grass density: the game reads it as a whole number of layers)
//   K_PCT     a slider 0..100 on screen = 0..200 % of the game's own value
//   K_DIST    the render distance: 0..99 = 50..1000 m in a straight line, 100 = unlimited
enum { K_TOGGLE, K_STEPS, K_PCT, K_DIST };
enum { O_SHADOWS, O_SHADOW_DIST, O_GRASS_DENS, O_GRASS_DIST, O_TREES, O_MACHINES, O_RENDER, O_FOG, O_OUTLINE, O_DETAILS, O_TERRAIN, O_ROCKS, O_WEATHER, O_LOWEND, NOPTS };
typedef struct {
    const char* id;       // mod.toml [[setting]] name
    const char* label;
    const char* desc;     // small grey line under the row
    int kind;
    int probe;            // look offset of a float checked against [lo, hi] to catch a wrong table
    float lo, hi;
    float def;            // default of val
    int nlev;             // K_STEPS: number of levels, spread over 0..100
    const char* const* names;   // K_STEPS: their names
    float pmax;           // K_PCT: the top of the slider in percent (200, or more: 100 % stays in the middle)
    float val;            // toggle 0/1, steps and pct 0..100
    DWORD changed;        // GetTickCount() of the last change not yet saved, 0 if none
    int ok;
    char text[64];
} Opt;

static const char* const kGrass[5]   = { "level.off", "level.low", "level.normal", "level.high", "level.max" };
static const char* const kShadows[3] = { "level.off", "shadows.ao", "level.on" };

static Opt g_opts[NOPTS] = {
    [O_SHADOWS]     = { .id = "shadow level", .label = "shadow_level.label", .kind = K_STEPS, .probe = 0x5F8, .lo = 0, .hi = 3, .def = 100, .nlev = 3, .names = kShadows,
        .desc = "shadow_level.desc" },
    [O_SHADOW_DIST] = { .id = "shadow distance", .label = "shadow_distance.label", .kind = K_PCT, .probe = 0x5EC, .lo = 5, .hi = 5000, .def = 50, .pmax = 200,
        .desc = "shadow_distance.desc" },
    [O_GRASS_DENS]  = { .id = "grass density", .label = "grass_density.label", .kind = K_STEPS, .probe = 0x44C, .lo = 0, .hi = 100, .def = 50, .nlev = 5, .names = kGrass,
        .desc = "grass_density.desc" },
    [O_GRASS_DIST]  = { .id = "grass distance", .label = "grass_distance.label", .kind = K_PCT, .probe = 0x478, .lo = 1, .hi = 5000, .def = 50, .pmax = 200,
        .desc = "grass_distance.desc" },
    [O_TREES]       = { .id = "tree detail distance", .label = "tree_detail_distance.label", .kind = K_PCT, .probe = 0x48C, .lo = 1, .hi = 100000, .def = 50, .pmax = 200,
        .desc = "tree_detail_distance.desc" },
    [O_RENDER]      = { .id = "render distance", .label = "render_distance.label", .kind = K_DIST, .probe = 0, .def = 100,
        .desc = "render_distance.desc" },
    [O_FOG]         = { .id = "fog", .label = "fog.label", .kind = K_TOGGLE, .probe = 0x09C, .lo = 0, .hi = 1, .def = 1,
        .desc = "fog.desc" },
    [O_DETAILS]     = { .id = "ground details", .label = "ground_details.label", .kind = K_TOGGLE, .probe = 0x7D0, .lo = 0, .hi = 100, .def = 1,
        .desc = "ground_details.desc" },
    [O_MACHINES]    = { .id = "machine detail distance", .label = "machine_detail_distance.label", .kind = K_PCT, .probe = 0x4E4, .lo = 1, .hi = 5000, .def = 50, .pmax = 200,
        .desc = "machine_detail_distance.desc" },
    [O_OUTLINE]     = { .id = "outlines", .label = "outlines.label", .kind = K_TOGGLE, .probe = 0x59C, .lo = 0, .hi = 50, .def = 1,
        .desc = "outlines.desc" },
    [O_WEATHER]     = { .id = "clear weather", .label = "clear_weather.label", .kind = K_TOGGLE, .probe = 0, .def = 0,
        .desc = "clear_weather.desc" },
    [O_LOWEND]      = { .id = "low end mode", .label = "low_end_mode.label", .kind = K_TOGGLE, .probe = 0, .def = 0,
        .desc = "low_end_mode.desc" },
    [O_TERRAIN]     = { .id = "quick terrain formation", .label = "quick_terrain_formation.label", .kind = K_TOGGLE, .probe = 0, .def = 0,
        .desc = "quick_terrain_formation.desc" },
    [O_ROCKS]       = { .id = "quick rocks formation", .label = "quick_rocks_formation.label", .kind = K_TOGGLE, .probe = 0, .def = 0,
        .desc = "quick_rocks_formation.desc" },
};

static float g_limit;        // render distance in metres, 0 = no limit (read by the camera hook)
static uint8_t* g_look;      // the renderer's look table (null until the game has parsed look.toml)

// Slider position 0..100 -> percent of the game's value. Up to 200 it is linear (50 = 100 %). Above that, the lower
// half is linear up to 100 % and the upper half climbs by powers up to pmax (Fog: 1000 %).
static float Pct(const Opt* o) {
    if (o->pmax > 200.0f) return o->val <= 50.0f ? o->val * 2.0f : 100.0f * powf(o->pmax / 100.0f, (o->val - 50.0f) / 50.0f);
    return o->val * 2.0f;
}
static int LevelOf(const Opt* o, float v) {
    float step = 100.0f / (o->nlev - 1);
    int l = (int)(v / step + 0.5f);
    return l < 0 ? 0 : l > o->nlev - 1 ? o->nlev - 1 : l;
}
static int Level(const Opt* o) { return LevelOf(o, o->val); }
// Render distance in metres for a slider position: 0..99 is 50..1000 m (shown to 10 m), 100 is unlimited (0).
static float DistM(const Opt* o) {
    if (o->val >= 99.5f) return 0.0f;
    float m = 50.0f + o->val / 99.0f * 950.0f;
    m = (float)((int)(m / 10.0f + 0.5f)) * 10.0f;
    return m < 50.0f ? 50.0f : m > 1000.0f ? 1000.0f : m;
}

static void Save(Opt* o) {
    char t[32];
    snprintf(t, sizeof t, "%d", (int)(o->val + 0.5f));
    ml->SetSetting(MOD, o->id, t);
    o->changed = 0;
}

static void Load(Opt* o) {
    char t[64] = {0};
    o->val = o->def;
    if (ml->Setting(MOD, o->id, t, sizeof t) && t[0]) {
        float v = (float)atof(t); if (v < 0) v = 0; if (v > 100) v = 100;
        if (o->kind == K_TOGGLE) v = v > 0.5f ? 1.0f : 0.0f;
        o->val = v;
    }
    o->changed = 0;
}

// ---- writing the look table. Each field the mod touches keeps the game's own value (its "base"): it is taken when the
// table is parsed, and again whenever the game itself changes the field, so the mod never works from a stale number.
typedef struct { int off; float base, wrote; int init; } Slot;
static Slot g_slots[48];
static int g_nslots;

static void Put(int off, int n, float v, int absolute) {
    for (int j = 0; j < n; j++) {
        int o = off + 4 * j;
        Slot* s = 0;
        for (int i = 0; i < g_nslots; i++) if (g_slots[i].off == o) { s = &g_slots[i]; break; }
        if (!s) { if (g_nslots >= 48) return; s = &g_slots[g_nslots++]; s->off = o; s->init = 0; }
        float* p = (float*)(g_look + o);
        if (!s->init) { s->base = *p; s->init = 1; }
        else if (*p != s->wrote) s->base = *p;           // the game wrote it: that is the new base
        float w = absolute ? v : s->base * v;
        *p = w; s->wrote = w;
    }
}

static void ApplyAll(void) {
    const Opt* o = g_opts;
    float k;
    // shadows. Level 2 is on. The others take the darkness out (strength 0). Off also shrinks the zones the shadow map
    // covers, which is what loses the ambient occlusion; "ambient occlusion only" leaves the zones alone.
    if (o[O_SHADOWS].ok) {
        int lv = Level(&o[O_SHADOWS]);
        if (lv == 2) {
            k = Pct(&o[O_SHADOW_DIST]) / 100.0f; if (k < 0.10f) k = 0.10f;          // never 0: the ground would turn all shadow
            Put(0x5F8, 1, 1.0f, 0); Put(0x5EC, 1, k, 0); Put(0x5FC, 1, 1.0f, 0); Put(0x610, 1, 1.0f, 0);
        } else if (lv == 1) {
            Put(0x5F8, 1, 0.0f, 1); Put(0x5EC, 1, 1.0f, 0); Put(0x5FC, 1, 1.0f, 0); Put(0x610, 1, 1.0f, 0);
        } else {
            Put(0x5F8, 1, 0.0f, 1); Put(0x5EC, 1, 1.0f, 1); Put(0x5FC, 1, 1.0f, 1); Put(0x610, 1, 1.0f, 1);
        }
    }
    // grass: a level (the game reads whole numbers), and a distance whose 0 % means none
    int none = o[O_GRASS_DIST].ok && Pct(&o[O_GRASS_DIST]) < 1.0f;
    if (o[O_GRASS_DENS].ok) Put(0x44C, 1, none ? 0.0f : (float)Level(&o[O_GRASS_DENS]), 1);
    if (o[O_GRASS_DIST].ok) {
        k = Pct(&o[O_GRASS_DIST]) / 100.0f; if (k < 0.02f) k = 0.02f;
        Put(0x458, 4, k, 0); Put(0x468, 4, k, 0); Put(0x478, 4, k, 0);
    }
    if (o[O_TREES].ok) { k = Pct(&o[O_TREES]) / 100.0f; if (k < 0.05f) k = 0.05f; Put(0x48C, 1, k, 0); Put(0x490, 1, k, 0); }
    // outlines: Off takes the strength to 0 (the game's white selection outline is drawn separately and stays)
    if (o[O_OUTLINE].ok) {
        if (o[O_OUTLINE].val > 0.5f) Put(0x5A0, 1, 1.0f, 0); else Put(0x5A0, 1, 0.0f, 1);
    }
    // machine detail distance: the distances at which each machine switches to its simple model (one per Graphics level)
    if (o[O_MACHINES].ok) { k = Pct(&o[O_MACHINES]) / 100.0f; if (k < 0.10f) k = 0.10f; Put(0x4E4, 4, k, 0); }
    // render distance: the camera hook reads g_limit; the fog is thickened so the edge fades (2.5 / distance), unless Fog is off
    g_limit = DistM(&o[O_RENDER]);
    if (o[O_FOG].ok) {
        if (o[O_FOG].val < 0.5f) Put(0x09C, 1, 0.0f, 1);
        else if (g_limit >= 50.0f) {
            Slot* sl = 0; for (int i = 0; i < g_nslots; i++) if (g_slots[i].off == 0x09C) sl = &g_slots[i];
            float need = 2.5f / g_limit, baseFog = sl ? sl->base : 0.0003f;
            Put(0x09C, 1, need > baseFog ? need : baseFog, 1);
        }
        else Put(0x09C, 1, 1.0f, 0);
    }
    if (o[O_DETAILS].ok) Put(0x7D0, 1, o[O_DETAILS].val < 0.5f ? 0.0f : 1.0f, o[O_DETAILS].val < 0.5f);
}

// ---- render distance: the main view's projection is built by one call per frame; its fourth argument is the far
// distance. Lowering it clips everything past it (the projection is reversed-Z: near/(far-near)).
static int g_camHits;
static void* (*g_origCam)(void*, void*, float, float);
static void* HookCam(void* out, void* cam, float aspect, float far_) {
    float f = far_;
    if (g_limit >= 50.0f && g_limit < f) f = g_limit;
    if (g_camHits < 3) { ml->Log(MOD, "camera projection: aspect %.3f, far %.1f m, limit %.0f m -> far %.1f m", aspect, far_, g_limit, f); g_camHits++; }
    return g_origCam(out, cam, aspect, f);
}

// ---- quick terrain / rocks formation: numbers the game read from its toml files into the site object (found from the
// parsers' field stores; the values are logged and range-checked at the first frame of each site):
//   grains.toml     site+0x4ACC: +0x34 sleep_move (float), +0x38 sleep_wake (float), +0x3C sleep_ticks (int)
//   grains.toml     site+0x5B78: +0x08 still_m (float), +0x0C still_s (float): a grain still this long is deposited into the ground
//   rock.toml       site+0x5C18: +0x24 park_after (float s), +0x28 park_speed (float m/s): a rock slower than that for that long is parked
#define SITE_GRAINS  0x4ACC
#define SITE_DEPOSIT 0x5B78
#define SITE_ROCKS   0x5C18
#define TERRAIN_X    16.0f
#define ROCKS_X      4.0f
static uintptr_t g_site;
static int g_siteChecked;

typedef struct { float base, wrote; int init; } FSlot;      // a float of the site the mod scales, with the game's own value
static FSlot g_f[6];
static int g_tBase, g_tWrote, g_tInit;

static void Scale(FSlot* s, float* p, float mul) {
    if (!s->init) { s->base = *p; s->init = 1; }
    else if (*p != s->wrote) s->base = *p;                // the game wrote it: that is the new base
    *p = s->wrote = s->base * mul;
}

static void ApplySite(uintptr_t site) {
    Opt* ot = &g_opts[O_TERRAIN]; Opt* orr = &g_opts[O_ROCKS];
    if (!site) return;
    uint8_t* g = (uint8_t*)site + SITE_GRAINS; uint8_t* dp = (uint8_t*)site + SITE_DEPOSIT; uint8_t* rk = (uint8_t*)site + SITE_ROCKS;
    float* mv = (float*)(g + 0x34); float* wk = (float*)(g + 0x38); int* tk = (int*)(g + 0x3C);
    float* stm = (float*)(dp + 0x08); float* sts = (float*)(dp + 0x0C);
    float* pa = (float*)(rk + 0x24); float* ps = (float*)(rk + 0x28);
    if (site != g_site) { g_site = site; g_siteChecked = 0; memset(g_f, 0, sizeof g_f); g_tInit = 0; ot->ok = orr->ok = 0; g_opts[O_WEATHER].ok = 0; }
    if (!g_siteChecked) {
        g_siteChecked = 1;
        ot->ok = *mv > 0 && *mv < 10 && *wk > 0 && *wk < 50 && *tk >= 1 && *tk <= 100000 && *stm > 0 && *stm < 50 && *sts > 0 && *sts < 3600;
        { Opt* ow = &g_opts[O_WEATHER]; uint8_t* b = (uint8_t*)site;
          float sr = *(float*)(b + 0x824), tmp = *(float*)(b + 0x82C), rr = *(float*)(b + 0x880), st = *(float*)(b + 0x894), ri = *(float*)(b + 0x89C), rs = *(float*)(b + 0x8A0); int se = b[0x8A4];
          ow->ok = se >= 0 && se <= 3 && tmp > -100 && tmp < 100 && sr >= 0 && sr < 1000 && rr >= 0 && rr < 1000 && st >= 0 && st < 100 && ri >= 0 && ri < 1000 && rs >= 0 && rs < 1000;
          ml->Log(MOD, "site %p: weather season %d, temperature %g, rain_rate %g, snow_rate %g, storm %g, rain_intensity %g, rain_shown %g (%s)", (void*)site, se, tmp, rr, sr, st, ri, rs, ow->ok ? "ok" : "OUT OF RANGE: clear weather off"); }
        orr->ok = *pa > 0.05f && *pa < 600 && *ps > 0 && *ps < 50;
        ml->Log(MOD, "site %p: grain rest sleep_move %g sleep_wake %g sleep_ticks %d, deposit still_m %g still_s %g (%s)", (void*)site,
                *mv, *wk, *tk, *stm, *sts, ot->ok ? "ok" : "OUT OF RANGE: quick terrain formation off");
        ml->Log(MOD, "site %p: rocks park_after %g s, park_speed %g m/s (%s)", (void*)site, *pa, *ps, orr->ok ? "ok" : "OUT OF RANGE: quick rocks formation off");
    }
    if (ot->ok) {
        float f = ot->val > 0.5f ? TERRAIN_X : 1.0f;
        Scale(&g_f[0], mv, f); Scale(&g_f[1], wk, f);
        if (!g_tInit) { g_tBase = *tk; g_tInit = 1; } else if (*tk != g_tWrote) g_tBase = *tk;
        int t = (int)(g_tBase / f); if (t < 1) t = 1;
        *tk = g_tWrote = t;
        Scale(&g_f[2], sts, 1.0f / f);                       // deposited into the ground sooner (the radius stays)
        (void)stm;
    }
    if (orr->ok) {
        int on = orr->val > 0.5f;
        Scale(&g_f[3], pa, on ? 1.0f / ROCKS_X : 1.0f);      // parked after a quarter of the time ...
        Scale(&g_f[4], ps, on ? 2.0f : 1.0f);                // ... and from up to twice the speed
    }
}

static void CheckLook(void) {
    g_nslots = 0;
    for (int k = 0; k < NOPTS; k++) {
        Opt* o = &g_opts[k];
        if (!o->probe) continue;
        float v = *(float*)(g_look + o->probe);
        o->ok = (v >= o->lo && v <= o->hi);
        ml->Log(MOD, "look %-22s first value %g (%s)", o->id, v, o->ok ? "ok" : "OUT OF RANGE: option off");
    }
}

static uintptr_t (*g_origLook)(void*, void*);
static uintptr_t HookLook(void* look, void* path) {
    uintptr_t r = g_origLook(look, path);
    __try {
        g_look = (uint8_t*)look;
        ml->Log(MOD, "look table at %p (renderer+0x148)", look);
        CheckLook();
    } __except (EXCEPTION_EXECUTE_HANDLER) { g_look = 0; ml->Log(MOD, "fault reading the look table: options off"); }
    return r;
}

// ---- clear weather: the site's weather state (its debug dump prints these): snow_rate +0x824, rain_rate +0x880,
// storm_intensity +0x894, rain_intensity +0x89C, rain_shown +0x8A0 (floats); temperature +0x82C, season +0x8A4 (byte).
// Held at 0 every tick and every frame while the option is on. A guest in a session does not own the weather.
static void ApplyWeather(uintptr_t site) {
    Opt* o = &g_opts[O_WEATHER];
    if (!site || !o->ok || o->val < 0.5f) return;
    int p = 0;
    if (ml->version >= 5 && ml->Session && ml->Session(&p) && p != 0) return;
    uint8_t* b = (uint8_t*)site;
    *(float*)(b + 0x824) = 0.0f; *(float*)(b + 0x880) = 0.0f; *(float*)(b + 0x894) = 0.0f;
    *(float*)(b + 0x89C) = 0.0f; *(float*)(b + 0x8A0) = 0.0f;
}

static void OnTick(uintptr_t site) {
    __try { ApplyWeather(site); } __except (EXCEPTION_EXECUTE_HANDLER) { g_opts[O_WEATHER].ok = 0; }
}

// ---- Low End Mode: the game asks SDL for a swapchain present mode (vsync) at two places; the mode is changed to
// mailbox (the newest frame at each refresh) or, if the display cannot, immediate. SDL_SetGPUSwapchainParameters is
// then called with the game's own device and window, so the switch also works while playing. Without the display's
// wait the game would run as fast as it can (it does one physics step a frame), so frames are held to 60 a second.
#define RVA_SWAP          0x1453F90u   // bool SDL_SetGPUSwapchainParameters(device, window, composition, present mode)
#define RVA_SWAP_SUPPORTS 0x1453E30u   // bool SDL_WindowSupportsGPUPresentMode(device, window, mode)
#define RVA_SWAP_SITE_A   0x14A5864u
#define RVA_SWAP_SITE_B   0x14A51CEu
typedef uint8_t (*SwapFn)(void*, void*, uint32_t, uint32_t);
typedef uint8_t (*SupportsFn)(void*, void*, uint32_t);
static SwapFn g_origSwapA, g_origSwapB;
static void* g_dev; static void* g_win; static uint32_t g_comp, g_gameMode; static int g_lowApplied;

static uint32_t LowMode(void* dev, void* win) {
    SupportsFn sup = FN(SupportsFn, RVA_SWAP_SUPPORTS);
    if (sup(dev, win, 2)) return 2;      // mailbox
    if (sup(dev, win, 1)) return 1;      // immediate
    return 0;
}
static uint8_t SwapCommon(SwapFn orig, void* dev, void* win, uint32_t comp, uint32_t mode) {
    g_dev = dev; g_win = win; g_comp = comp; g_gameMode = mode;
    int low = g_opts[O_LOWEND].val > 0.5f;
    uint32_t m = low ? LowMode(dev, win) : mode;
    g_lowApplied = low;
    return orig(dev, win, comp, m);
}
static uint8_t HookSwapA(void* d, void* w, uint32_t c, uint32_t m) { return SwapCommon(g_origSwapA, d, w, c, m); }
static uint8_t HookSwapB(void* d, void* w, uint32_t c, uint32_t m) { return SwapCommon(g_origSwapB, d, w, c, m); }

static void Limit60(void) {
    static LARGE_INTEGER freq, last;
    LARGE_INTEGER now;
    if (!freq.QuadPart) QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&now);
    if (last.QuadPart) {
        double target = 1.0 / 60.0;
        for (;;) {
            double dt = (double)(now.QuadPart - last.QuadPart) / (double)freq.QuadPart;
            if (dt >= target || dt < 0) break;
            if (target - dt > 0.002) Sleep(1);
            QueryPerformanceCounter(&now);
        }
    }
    last = now;
}

static void ApplyLowEnd(void) {
    Opt* o = &g_opts[O_LOWEND];
    if (!o->ok || !g_dev || !g_win) return;
    int want = o->val > 0.5f;
    if (want != g_lowApplied) {
        uint32_t m = want ? LowMode(g_dev, g_win) : g_gameMode;
        uint8_t r = FN(SwapFn, RVA_SWAP)(g_dev, g_win, g_comp, m);
        ml->Log(MOD, "low end mode %s: present mode %u (%s)", want ? "on" : "off", m, r ? "done" : "refused by SDL");
        g_lowApplied = want;
    }
    if (want) Limit60();
}

static void OnFrame(uintptr_t site) {
    __try { ApplySite(site); ApplyWeather(site); } __except (EXCEPTION_EXECUTE_HANDLER) { g_opts[O_TERRAIN].ok = g_opts[O_ROCKS].ok = g_opts[O_WEATHER].ok = 0; g_siteChecked = 1; ml->Log(MOD, "fault in the site settings: quick terrain, rocks and clear weather off"); }
    __try { ApplyLowEnd(); } __except (EXCEPTION_EXECUTE_HANDLER) { g_opts[O_LOWEND].ok = 0; ml->Log(MOD, "fault in Low End Mode: off"); }
    if (!g_look) return;
    __try { ApplyAll(); } __except (EXCEPTION_EXECUTE_HANDLER) { g_look = 0; ml->Log(MOD, "fault writing the look table: options off"); }
}

typedef struct { float *W, *rowH, *scale; void** dl; uint8_t* col; } Frame;

// One row in the game's style (what its own "Mirrors" row does): label at the left, a dotted line to the widget at
// the right. Leaves the cursor where the widget goes; the caller draws it, then calls RowEnd.
static void RowBegin(const Frame* F, const char* text, float widgetW, float* x0, float* y0) {
    const char* label = FN(TrFn, RVA_TR)(MS_Tr(MOD, text));
    uint64_t p = FN(GetCurFn, RVA_GETCUR)();
    *x0 = lo(p); *y0 = hi(p);
    float s = *F->scale, W = *F->W, size[2] = { W, *F->rowH };
    FN(DummyFn, RVA_DUMMY)(size);
    FN(TextFn, RVA_TEXT)(2, pack(*x0, *y0 + KF(RVA_K_TEXT_Y) * s), label, 0.0f, 0);
    float tw = lo(FN(TextWFn, RVA_TEXTW)(2, label, 0.0f));
    FN(LeaderFn, RVA_LEADER)(*F->dl, s * KF(RVA_K_HALF) + (*x0 + tw), (*x0 + W - widgetW) - s * KF(RVA_K_HALF),
                             *y0 + s * KF(RVA_K_LINE_Y), *(uint32_t*)(F->col + 8));
    float at[2] = { *x0 + W - widgetW, *y0 + KF(RVA_K_WIDGET_Y) * s };
    FN(SetCurFn, RVA_SETCUR)(at);
}

static void RowEnd(const Frame* F, float x0, float y0, int valueLine) {   // a slider's value sits on a second line: leave some room before the description
    float at[2] = { x0, y0 + *F->rowH + (valueLine ? 0.4f * *F->scale : 0.0f) };
    FN(SetCurFn, RVA_SETCUR)(at);
}

// A description under a row, as the game does it for "Half-rate physics": font 4, wrapped to the row width, then the
// cursor moves under it by 0.3 UI scales.
static void DescDraw(const Frame* F, const char* text) {
    const char* s = FN(TrFn, RVA_TR)(MS_Tr(MOD, text));
    uint64_t p = FN(GetCurFn, RVA_GETCUR)();
    float W = *F->W, sc = *F->scale;
    float h = hi(FN(TextWFn, RVA_TEXTW)(4, s, W));
    float size[2] = { W, KF(RVA_K_TEXT_Y) * sc + h };
    FN(DummyFn, RVA_DUMMY)(size);
    FN(TextFn, RVA_TEXT)(4, p, s, W, 0);
    float at[2] = { lo(p), hi(p) + h + KF(RVA_K_TEXT_Y) * sc };
    FN(SetCurFn, RVA_SETCUR)(at);
}

static void DrawSection(const Frame* F) {
    FN(HeadingFn, RVA_HEADING)(FN(TrFn, RVA_TR)(MS_Tr(MOD, "category")));
    for (int i = 0; i < NOPTS; i++) {
        Opt* o = &g_opts[i];
        float x0, y0;
        if (o->kind == K_TOGGLE) {
            RowBegin(F, o->label, FN(ToggleWFn, RVA_TOGGLE_W)(), &x0, &y0);
            uint8_t b = o->val > 0.5f;
            FN(ToggleFn, RVA_TOGGLE)(o->id, &b);
            if ((b != 0) != (o->val > 0.5f)) { o->val = b ? 1.0f : 0.0f; Save(o); }
        } else {
            if (o->kind == K_STEPS) snprintf(o->text, sizeof o->text, "%s  %s", MS_Tr(MOD, o->label), MS_Tr(MOD, o->names[Level(o)]));
            else if (o->kind == K_DIST) { float m = DistM(o); if (m > 0) snprintf(o->text, sizeof o->text, "%s  %d m", MS_Tr(MOD, o->label), (int)m); else snprintf(o->text, sizeof o->text, "%s  %s", MS_Tr(MOD, o->label), MS_Tr(MOD, "unlimited")); }
            else snprintf(o->text, sizeof o->text, "%s  %d%%", MS_Tr(MOD, o->label), (int)(Pct(o) + 0.5f));
            RowBegin(F, o->text, *F->scale * KF(RVA_K_SLIDER_W), &x0, &y0);
            float v = o->val;
            if (FN(SliderFn, RVA_SLIDER)(o->id, &v, 0.0f, 100.0f, 0, 0)) {
                if (o->kind == K_STEPS) v = (float)LevelOf(o, v) * (100.0f / (o->nlev - 1));   // snap to the level
                o->val = v; o->changed = GetTickCount() | 1;
            }
        }
        RowEnd(F, x0, y0, o->kind != K_TOGGLE);
        int pending = o->probe ? !g_look : !g_siteChecked;
        DescDraw(F, o->ok || pending ? o->desc : "unavailable");
        if (o->changed && GetTickCount() - o->changed > 400) Save(o);   // write once the value stops moving
    }
}

// The section is drawn through the Mod Settings library (mods\mod_settings), which owns the hook at the end of the Settings window: it is required.
// If it is not there after 20 s, the options go back to the game's own behaviour (the .ini is not touched), since they could not be seen or changed.
static void SectionCb(const MSFrame* f) { DrawSection((const Frame*)f); }
static DWORD WINAPI SectionThread(LPVOID p) {
    (void)p;
    for (int i = 0; i < 40; i++) { if (MS_RegisterSection(MOD, "category", SectionCb)) { ml->Log(MOD, "ADVANCED section registered with Mod Settings"); return 0; } Sleep(500); }
    for (int i = 0; i < NOPTS; i++) { g_opts[i].val = g_opts[i].def; g_opts[i].changed = 0; }
    ml->Log(MOD, "Mod Settings is required and was not found: install it (mods/mod_settings). Every option is off.");
    return 0;
}

BOOL WINAPI DllMain(HINSTANCE h, DWORD why, LPVOID r) {
    (void)h; (void)r;
    if (why != DLL_PROCESS_ATTACH) return TRUE;
    if (!(ml = MLBind())) return TRUE;
    if (ml->version < 3 || !ml->game_id || strcmp(ml->game_id, GAME_ID)) {
        ml->Log(MOD, "game id '%s' is not %s: off", ml->version >= 3 && ml->game_id ? ml->game_id : "?", GAME_ID);
        return TRUE;
    }
    base = ml->game;
    ml->Log(MOD, "1.0.1 on game %s, loader %s (API %d)", ml->game_id, ml->loader_version, ml->version);
    for (int i = 0; i < NOPTS; i++) Load(&g_opts[i]);
    ml->Subscribe(MOD, ML_FRAME, (void*)&OnFrame);
    ml->Subscribe(MOD, ML_TICK, (void*)&OnTick);
    CreateThread(0, 0, SectionThread, 0, 0, 0);   // waits for the Mod Settings library, then registers the section
    int ok3 = ml->HookCall(MOD, RVA_CAM_SITE, RVA_CAM_FN, (void*)&HookCam, (void**)&g_origCam) && g_origCam;
    g_opts[O_RENDER].ok = ok3;
    ml->Log(MOD, "hook on the camera projection: %s", ok3 ? "in" : "NOT in: render distance off");
    int sa = ml->HookCall(MOD, RVA_SWAP_SITE_A, RVA_SWAP, (void*)&HookSwapA, (void**)&g_origSwapA) && g_origSwapA;
    int sb = ml->HookCall(MOD, RVA_SWAP_SITE_B, RVA_SWAP, (void*)&HookSwapB, (void**)&g_origSwapB) && g_origSwapB;
    g_opts[O_LOWEND].ok = sa || sb;
    ml->Log(MOD, "hooks on the swapchain parameters: %s, %s", sa ? "in" : "NOT in", sb ? "in" : "NOT in");
    int ok2 = ml->HookCall(MOD, RVA_LOOK_SITE, RVA_LOOK_PARSE, (void*)&HookLook, (void**)&g_origLook) && g_origLook;
    ml->Log(MOD, "hook on the look table parse: %s", ok2 ? "in" : "NOT in");
    return TRUE;
}
