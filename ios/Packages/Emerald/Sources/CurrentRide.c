#include "GameRead.h"
#include "EmeraldVersion.h"
#include "CurrentRide.h"
#include "Game.h"

enum { Avatar = 0x02037590, Objects = 0x02037350, Sprites = 0x02020630,
       Layout = 0x02037318, Grid = 0x02032318 };

static const int dx[] = {0, 0, 0, -1, 1};
static const int dz[] = {0, 1, -1, 0, 0};

static bool ocean(int map) {
    return map == 0x2f00 || map == 0x3000 || map == 0x3100;
}

// regionMap verifies the field callback and compares the loaded layout to
// the cartridge header. In particular, don't read old objects during Dive.
static unsigned surfer(const GameReadPort *c, int map) {
    if ((!ocean(map) && map != 0x2118 && map != 0x2218) ||
        !c || !emeraldCodeIsBPEE(c) || gameLocked() ||
        (c->byte(Avatar) & 0x18) != 8 || c->byte(Avatar+2) != 2)
        return 0;
    unsigned index = c->byte(Avatar+5);
    if (index >= 16) return 0;
    unsigned o = Objects + 36*index;
    unsigned graphic = c->byte(o+5), slot = c->byte(o+4);
    if (!(c->byte(o) & 1) || (c->byte(o+1) & 32) ||
        !(c->byte(o+2) & 1) || c->byte(o+8) != 255 ||
        (graphic != 2 && graphic != 92) || slot >= 64 ||
        (c->byte(Sprites + 68*slot + 62) & 5) != 1) return 0;
    return o;
}

static bool water(unsigned cell) { return (cell & 0xfc00) == 0x1000; }

// Use the live padded grid, including the source just beyond an ocean
// connection. Both tileset halves have their own behavior table.
static int direction(const GameReadPort *c, unsigned layout, unsigned cell) {
    if (!water(cell)) return 0;
    unsigned set = c->word(layout + 16 + ((cell & 512) ? 4 : 0));
    if (set < 0x08000000 || set > 0x08ffffec) return 0;
    unsigned traits = c->word(set+16);
    if (traits < 0x08000000 || traits > 0x08fffc00) return 0;
    unsigned behavior = c->byte(traits + 2*(cell & 511));
    static const int faces[] = {4, 3, 2, 1};
    return behavior >= 0x50 && behavior <= 0x53 ? faces[behavior-0x50] : 0;
}

bool fieldCurrentRead(FieldCurrent *out) {
    if (!out) return false;
    *out = (FieldCurrent){0};
    const GameReadPort *c = gameReadFrame();
    int map = regionMap();
    unsigned o = surfer(c, map);
    if (!o) return false;
    bool forced = (c->byte(Avatar) & 64) != 0;
    int face = (int)c->byte(o+28) - (forced ? 40 : 20);
    if (face < 1 || face > 4 || c->byte(o+24) >> 4 != face) return false;

    unsigned layout = c->word(Layout);
    int w = c->word(layout), h = c->word(layout+4);
    int x = (int)c->half(o+16)-7, z = (int)c->half(o+18)-7;
    if (w <= 0 || h <= 0 || w > 1024 || h > 1024 || (w+15)*(h+14) > 10240 ||
        x < 0 || x >= w || z < 0 || z >= h) return false;

    // Sprite data[5] counts completed substeps. On the last tick BPEE has
    // already collapsed previousCoords onto currentCoords and overwritten
    // the cached source behavior. Recover the source from the live action.
    unsigned s = Sprites + 68*c->byte(o+4);
    int frame = c->half(s+56), duration = forced ? 6 : 8;
    if (frame < 1 || frame > duration || (int)c->half(s+52) != face ||
        c->half(s+54) != (forced ? 2 : 1)) return false;
    int before = frame < duration;
    if ((int)c->half(o+20) != x+7-before*dx[face] ||
        (int)c->half(o+22) != z+7-before*dz[face]) return false;
    unsigned at = Grid + 2*((z+7)*(w+15)+x+7);
    unsigned cell = c->half(at);
    if (!water(cell)) return false;
    if (forced) {
        unsigned from = at - 2*(dx[face] + dz[face]*(w+15));
        if (direction(c, layout, c->half(from)) != face) return false;
    }
    int next = direction(c, layout, cell);
    if (!forced && !next) return false;
    if (next && !water(c->half(at + 2*(dx[next] + dz[next]*(w+15)))))
        next = 0;
    int incoming = c->byte(o+32);
    if (incoming < 1 || incoming > 4) incoming = face;
    // The bow crosses a route boundary before the rider. Sample the
    // cartridge's border here so drawing never queries a different frame.
    uint64_t footprint = 0;
    for (int i = 0; i < 64; ++i) {
        int offset = (i/8 - 4)*(w+15) + (i%8 - 4);
        if (water(c->half(at + 2*offset))) footprint |= UINT64_C(1) << i;
    }
    *out = (FieldCurrent){map, x, z, incoming, face, next, frame, duration, forced, footprint};
    return true;
}
