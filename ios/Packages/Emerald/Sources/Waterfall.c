// English Emerald v0. Presentation only. Never write the map, the badge,
// the party, input or an effect timer, including during a mid-step restore.
#include "GameRead.h"
#include "EmeraldVersion.h"
#include "Game.h"
#include "Waterfall.h"

enum {
    mapHeader = 0x02037318, grid = 0x02032318, mapView = 0x03005dc0,
    avatar = 0x02037590, objects = 0x02037350, sprites = 0x02020630,
    effects = 0x03000f58, arguments = 0x02038c08, lastSpecies = 0x0203ccee,
    tasks = 0x03005e00, script = 0x03000e40,
    useWaterfall = 43, showMon = 6, taskWaterfall = 0x080b7385,
    showOutside = 0x080b8555, showInside = 0x080b88b5,
    surfing = 8, forced = 0x40, slowNorth = 5, fastSouth = 21, currentSouth = 41
};

typedef struct {
    const GameReadPort *reader;
    int width, height;
    unsigned traits[2];
} Grid;

static int behavior(const Grid *g, int x, int z) {
    if (x < 0 || z < 0 || x >= g->width || z >= g->height) return -1;
    const GameReadPort *c = g->reader;
    unsigned p = grid + 2*((z + 7)*(g->width + 15) + x + 7);
    unsigned cell = c->half(p);
    if ((cell & 0xfc00) != 0x1000) return -1; // blocked or above water
    unsigned id = cell & 1023;
    return c->byte(g->traits[id >> 9] + 2*(id & 511));
}

// One interior probe per BPEE chute bounds the cost even on 40x140 Route
// 119. Reconstruct the extent from the live padded grid and both tilesets.
// Never treat the impassable southern cascade on 119 as a Surf lane.
static WaterfallSpan span(const Grid *g, int x, int z) {
    WaterfallSpan empty = {0};
    if (behavior(g,x,z) != 0x13) return empty;
    int a = x, b = x, top = z - 1, bottom = z + 1;
    while (behavior(g,x,top) == 0x13) --top;
    while (behavior(g,x,bottom) == 0x13) ++bottom;
    while (behavior(g,a-1,z) == 0x13) --a;
    while (behavior(g,b+1,z) == 0x13) ++b;
    if (bottom - top > 9 || b - a >= 20) return empty;
    for (int i = a; i <= b; ++i) {
        if (behavior(g,i,top) != 0x15 || behavior(g,i,bottom) != 0x15) return empty;
        for (int k = top + 1; k < bottom; ++k)
            if (behavior(g,i,k) != 0x13) return empty;
    }
    return (WaterfallSpan){a,b,top,bottom};
}

static bool spans(const GameReadPort *c, WaterfallState *s) {
    if (!emeraldHeaderIsBPEE0(c))
        return false;
    int id = regionMap(); // checks field callback and live layout against SaveBlock1
    int x, z, otherX = 0, otherZ = 0;
    switch (id) {
    case 0x1d00: x=10; z=11; break;  // Route 114
    case 0x2200: x=18; z=26; break;  // Route 119
    case 0x0800: x=20; z=62; break;  // Ever Grande
    case 0x0018: x=11; z=12; otherX=21; otherZ=26; break; // Meteor Falls
    case 0x2d18: x=8; z=12; otherX=26; otherZ=10; break;  // Victory Road
    case 0x0d1a: x=22; z=17; break;  // Safari Zone
    case 0x0e1a: x=44; z=65; break;  // Battle Frontier
    default: return false;
    }
    unsigned layout = c->word(mapHeader);
    unsigned w = c->word(layout), h = c->word(layout+4);
    if (!w || w > 1024 || !h || h > 1024 || (w+15)*(h+14) > 10240 ||
        c->word(mapView) != w+15 || c->word(mapView+4) != h+14 ||
        c->word(mapView+8) != grid) return false;
    Grid g = {c,(int)w,(int)h,{0}};
    for (int i = 0; i < 2; ++i) {
        unsigned set = c->word(layout+16+i*4);
        if (set < 0x08000000 || set > 0x08ffffec) return false;
        g.traits[i] = c->word(set+16);
        if (g.traits[i] < 0x08000000 || g.traits[i] > 0x08fffc00) return false;
    }
    s->map = id;
    s->first = span(&g,x,z);
    if (otherX) s->second = span(&g,otherX,otherZ);
    return s->first.bottom || s->second.bottom;
}

static bool prompt(const GameReadPort *c) {
    // msgbox uses the same printer for all field scripts. Its return PC
    // identifies the question, the move announcement or the refusal.
    unsigned pc = c->word(script+8);
    if (pc == 0x08290a4a || pc == 0x08290a84) return true;
    if (c->byte(script) != 1) return false;
    switch (c->word(script+12)) {
    case 0x08290a68: return pc == 0x08271338 || pc == 0x0827133b;
    case 0x08290a7b: case 0x08290a8c: return pc >= 0x0827132f && pc <= 0x08271331;
    default: return false;
    }
}

static int waterfallTask(const GameReadPort *c, WaterfallState *s) {
    bool active = false, child = false;
    for (unsigned i = 0; i < 32; ++i) {
        unsigned effect = c->byte(effects+i);
        active |= effect == useWaterfall;
        child |= effect == showMon;
    }
    if (!active || !c->byte(avatar+6)) return 0;
    int step = 0;
    float charge = child ? -1 : 1;
    for (unsigned p = tasks; p < tasks + 16*40; p += 40) {
        if (c->byte(p+4) != 1) continue;
        unsigned fn = c->word(p);
        if (fn == taskWaterfall && c->half(p+10) < 6) step = c->half(p+8);
        if (!child || (fn != showOutside && fn != showInside)) continue;
        // Outside uses data[5]. In caves the shutter scroll is data[1].
        bool cave = fn == showInside;
        int scroll = -(int16_t)c->half(p+(cave ? 10 : 18));
        int extent = cave ? 1376 : 1248;
        if (scroll >= 0 && scroll <= extent) charge = (float)scroll / extent;
    }
    if ((step != 2 && step != 4) || charge < 0) return 0;
    unsigned mon = c->half(arguments);
    if (mon && mon <= 411 && (mon <= 251 || mon >= 277) && mon == c->half(lastSpecies))
        s->partner = (int)mon;
    s->charge = charge;
    return step;
}

static void movement(const GameReadPort *c, WaterfallState *s) {
    unsigned flags = c->byte(avatar), index = c->byte(avatar+5);
    if (!(flags & surfing) || index >= 16) return;
    unsigned a = objects + 36*index;
    unsigned graphic = c->byte(a+5), slot = c->byte(a+4);
    if (!(c->byte(a)&1) || c->byte(a+8) != 255 || slot >= 64 ||
        (graphic != 2 && graphic != 92) || c->byte(avatar+4) != slot) return;
    int x = c->half(a+16)-7, z = c->half(a+18)-7;
    int oldX = c->half(a+20)-7, oldZ = c->half(a+22)-7;
    WaterfallSpan lane = s->first;
    if (x < lane.left || x > lane.right || z < lane.top || z > lane.bottom) lane = s->second;
    if (!lane.bottom || x < lane.left || x > lane.right || z < lane.top ||
        z > lane.bottom || x != oldX) return;
    unsigned face = c->byte(a+24)&15, action = c->byte(a+28);
    unsigned sprite = sprites + 68*slot;
    s->x = x;
    s->z = z;
    if (face == 2 && !(flags & forced)) {
        if (!gameLocked()) {
            if (z == lane.bottom && z == oldZ) s->phase = WaterfallApproach;
            return;
        }
        if (z == lane.bottom && z == oldZ && prompt(c)) {
            s->phase = WaterfallPrompt;
            return;
        }
        int task = waterfallTask(c,s);
        if (task == 2 && z == lane.bottom && z == oldZ) s->phase = WaterfallCall;
        if (task != 4 || action != slowNorth || z >= lane.bottom) return;
        // The sprite moves one pixel on alternate frames. data[4] advances
        // on BOTH halves, including the last frame when prevCoords collapses.
        unsigned tick = c->half(sprite+54);
        if (!tick || tick > 31 || oldZ != z + (tick < 31)) return;
        s->z = z + 1 - tick/31.f;
        s->phase = WaterfallClimb;
    } else if (face == 1 && !gameLocked()) {
        // The player's first step over the lip is regular Surf. Subsequent
        // steps are ROM-forced, including the step OFF the last falls tile.
        bool entry = action == fastSouth && !(flags & forced) && z == lane.top+1;
        bool down = action == currentSouth && (flags & forced) && z > lane.top+1;
        if (!entry && !down) return;
        unsigned tick = c->half(sprite+56), count = entry ? 8 : 6;
        if (!tick || tick > count || oldZ != z - (tick < count)) return;
        s->z = z - 1 + (float)tick/count;
        s->phase = entry ? WaterfallLip : WaterfallDown;
    }
}

bool fieldWaterfallRead(WaterfallState *out) {
    if (!out) return false;
    *out = (WaterfallState){0};
    const GameReadPort *c = gameReadFrame();
    WaterfallState sample = {0};
    if (!c || !spans(c,&sample)) return false;
    movement(c,&sample);
    *out = sample;
    return true;
}
