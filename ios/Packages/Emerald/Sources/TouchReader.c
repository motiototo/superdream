// The cartridge's interaction rules, evaluated without pressing anything.
// Hidden items are deliberately not reported: the picture must not give away
// what the Itemfinder is for. A tap on that tile still presses A.
#include "GameRead.h"
#include "Game.h"
#include "EmeraldVersion.h"
#include "TouchReader.h"
#include "PyramidGrid.h"

static unsigned byte(const GameReadPort *c, unsigned a) { return c->byte(a); }
static unsigned half(const GameReadPort *c, unsigned a) { return c->half(a); }
static unsigned word(const GameReadPort *c, unsigned a) { return c->word(a); }
static bool rom(unsigned p, unsigned size) { return p >= 0x08000000 && p <= 0x09000000 - size; }

enum {
    header = 0x02037318, objects = 0x02037350, avatar = 0x02037590,
    partyCount = 0x020244e9, party = 0x020244ec,
    badge = 0x867, strengthOn = 0x889, dash = 0x8c0
};
static const int step[5][2] = {{0,0},{0,1},{0,-1},{-1,0},{1,0}};

typedef struct {
    const GameReadPort *c;
    unsigned save, events, width, height, traits[2];
    unsigned hero;       // object address
    unsigned elevation;  // the player's previous elevation
    int x, z;
} Field;

static bool begin(Field *f) {
    const GameReadPort *c = gameReadFrame();
    // English-only addresses. Since stage 6 regionMap() also answers for
    // Japanese Emerald, so refuse a Japanese CRC here explicitly.
    if (!c || emeraldCrcIsJP(c))
      return false;
    int map = regionMap();
    if (map < 0 || gameLocked())
      return false;
    *f = (Field){.c = c, .save = word(c, 0x03005d8c), .events = word(c, header + 4)};
    unsigned layout = word(c, header);
    if (!rom(f->events, 20) || !rom(layout, 24)) return false;
    f->width = word(c, layout);
    f->height = word(c, layout + 4);
    if (map == PyramidFloorMap && !pyramidGridSize(c, &f->width, &f->height))
      return false;
    if (!f->width || !f->height || f->width > 1024 || f->height > 1024 ||
        (f->width + 15)*(f->height + 14) > 10240) return false;
    for (int k = 0; k < 2; k++) {
        unsigned set = word(c, layout + 16 + 4*k);
        if (!rom(set, 24) || !rom(f->traits[k] = word(c, set + 16), 1024)) return false;
    }
    for (unsigned i = 0; i < 16 && !f->hero; i++) {
        unsigned o = objects + 36*i;
        if ((byte(c, o) & 1) && byte(c, o + 8) == 255) f->hero = o;
    }
    if (!f->hero) return false;
    f->elevation = byte(c, f->hero + 11) >> 4;
    f->x = (int16_t)half(c, f->hero + 16) - 7;
    f->z = (int16_t)half(c, f->hero + 18) - 7;
    return true;
}

static bool flag(Field *f, unsigned id) {
    return byte(f->c, f->save + 0x1270 + id/8) & (1u << (id % 8));
}

// Party moves are stored encrypted, in one of 24 block orders.
static bool knows(Field *f, unsigned move) {
    static const uint8_t place[24] = {1,1,2,3,2,3,0,0,0,0,0,0,2,3,1,1,3,2,2,3,1,1,3,2};
    const GameReadPort *c = f->c;
    unsigned count = byte(c, partyCount);
    for (unsigned i = 0; i < count && i < 6; i++) {
        unsigned mon = party + 100*i, info = byte(c, mon + 19);
        if (!(info & 2) || (info & 5)) continue;
        unsigned personality = word(c, mon), key = personality ^ word(c, mon + 4);
        unsigned block = mon + 32 + 12*place[personality % 24];
        unsigned a = word(c, block) ^ key, b = word(c, block + 4) ^ key;
        if ((a & 0xffff) == move || a >> 16 == move || (b & 0xffff) == move || b >> 16 == move)
            return true;
    }
    return false;
}

static unsigned cell(Field *f, int x, int z) {
    if (x < -7 || z < -7 || x >= (int)f->width + 8 || z >= (int)f->height + 7) return 0x3ff;
    return half(f->c, 0x02032318 + 2*((z + 7)*(f->width + 15) + x + 7));
}
static unsigned behavior(Field *f, unsigned cell) {
    unsigned tile = cell & 0x3ff;
    if (tile == 0x3ff) return 0xff;
    return byte(f->c, f->traits[tile >> 9] + 2*(tile & 511));
}
static bool surfable(unsigned b) {
    return (b >= 0x10 && b <= 0x15) || (b >= 0x50 && b <= 0x53) || b == 0x19 || b == 0x22 || b == 0x2a;
}

static bool holds(Field *f, unsigned pocket, unsigned count, unsigned item) {
    for (unsigned i = 0; i < count; i++) {
        unsigned id = half(f->c, f->save + pocket + 4*i);
        if (item ? id == item : id != 0) return true;
    }
    return false;
}

static TouchKind objectKind(Field *f, unsigned graphic, unsigned template) {
    switch (graphic) {
    case 59: return TouchPickUp;
    case 60: case 61: case 62: {
        unsigned slot = half(f->c, template + 14);
        if (slot >= 128) return TouchCheck;
        unsigned stage = byte(f->c, f->save + 0x169c + 8*slot + 1) & 0x7f;
        if (!stage) return holds(f, 0x790, 46, 0) ? TouchPlant : TouchCheck;
        if (stage == 5) return TouchPickBerry;
        return holds(f, 0x5d8, 30, 268) ? TouchWater : TouchCheck;
    }
    case 82: return flag(f, badge) && knows(f, 15) ? TouchCut : TouchCheck;
    case 86: return flag(f, badge + 2) && knows(f, 249) ? TouchSmash : TouchCheck;
    case 87:
        return !flag(f, strengthOn) && flag(f, badge + 3) && knows(f, 70)
            ? TouchStrength : TouchCheck;
    case 97: return TouchOpen; // Birch's bag
    case 76: case 77: case 78: case 79: case 80: case 81:
    case 88: case 94: case 113: case 114: case 140: case 141:
    case 199: case 224: case 233:
        return TouchCheck;
    default: return graphic >= 142 && graphic <= 186 ? TouchCheck : TouchTalk;
    }
}

static bool level(unsigned a, unsigned b) { return !a || !b || a == b; }

static bool objectAt(Field *f, int x, int z, unsigned elevation, TouchTarget *out) {
    const GameReadPort *c = f->c;
    for (unsigned i = 0; i < 16; i++) {
        unsigned o = objects + 36*i;
        if (!(byte(c, o) & 1) || o == f->hero) continue;
        if ((int16_t)half(c, o + 16) != x + 7 || (int16_t)half(c, o + 18) != z + 7) continue;
        if (!level(byte(c, o + 11) & 15, elevation)) continue;
        unsigned id = byte(c, o + 8), count = byte(c, f->events);
        TouchKind kind = TouchCheck; // A copied object without a template
        for (unsigned j = 0; j < count && j < 64; j++) {
            unsigned t = f->save + 0xc70 + 24*j;
            if (byte(c, t) != id) continue;
            // Scenery has no script. Facility trainers get theirs at run time.
            if (!word(c, t + 16) && !half(c, t + 12)) return false;
            if (!(byte(c, o + 1) & 32)) kind = objectKind(f, byte(c, o + 5), t);
            // Picking hides the sprite, but the empty soil still accepts A.
            else if (byte(c, t + 1) == 60 && byte(c, o + 6) == 12 &&
                     objectKind(f, 60, t) == TouchPlant)
              kind = TouchPlant;
            break;
        }
        out->kind = kind;
        out->object = id;
        out->x = x;
        out->z = z;
        return true;
    }
    return false;
}

static TouchKind tileKind(unsigned b, int face, bool sameLevel) {
    switch (b) {
    case 0x83: return TouchPC;
    case 0x86: return face == 2 ? TouchWatch : TouchNothing;
    case 0x84: case 0x85: case 0x8e: case 0xe0: case 0xe1: case 0xe2: case 0xe5: case 0xe6:
    case 0xe7: case 0xe9:
        return TouchRead;
    case 0xe8: return face == 2 ? TouchRead : TouchNothing;
    case 0x8c: return TouchOpen;
    case 0x87: case 0x8b: case 0x8f: case 0xe3: case 0xe4: case 0xea: return TouchCheck;
    }
    if (!sameLevel) return TouchNothing;
    switch (b) {
    case 0xb0: case 0xb1: return TouchPC;
    case 0xbf: case 0xc4: case 0xc6: case 0xc7: return TouchCheck;
    default: return TouchNothing;
    }
}

static bool panelAt(Field *f, int x, int z, unsigned elevation, int face, unsigned b, TouchTarget *out) {
    const GameReadPort *c = f->c;
    unsigned count = byte(c, f->events + 3), p = word(c, f->events + 16);
    if (!count || !rom(p, 12*count)) return false;
    for (unsigned i = 0; i < count; i++, p += 12) {
        if ((int16_t)half(c, p) != x || (int16_t)half(c, p + 2) != z) continue;
        unsigned high = byte(c, p + 4), kind = byte(c, p + 5);
        if (high && high != elevation) continue;
        static const int facing[5] = {0, 2, 1, 4, 3};
        if (kind > 4) {
            if (kind != 8 || face != 2) return false;
            out->kind = TouchCheck; // Secret Base wall
            return true;
        }
        if (kind && facing[kind] != face) return false;
        unsigned script = word(c, p + 8);
        // msgbox(..., MSGBOX_SIGN): load the text, call the sign routine.
        bool sign = rom(script, 8) && byte(c, script) == 0x0f && byte(c, script + 1) == 0
            && byte(c, script + 6) == 0x09 && byte(c, script + 7) == 3;
        unsigned map = half(c, f->save + 4);
        if (shoalRoom(map) && shoalTile(cell(f, x, z))) {
          out->kind = TouchPickUp;
          return true;
        }
        TouchKind known = tileKind(b, face, false);
        out->kind = sign ? TouchRead : b == 0x89 || b == 0x8a ? TouchPlay
            : b == 0x8d ? TouchOpen : known != TouchNothing ? known : TouchCheck;
        return true;
    }
    return false;
}

static bool warpAt(Field *f, int x, int z) {
    const GameReadPort *c = f->c;
    unsigned count = byte(c, f->events + 1), p = word(c, f->events + 8);
    if (!count || !rom(p, 8*count)) return false;
    for (unsigned i = 0; i < count; i++, p += 8)
        if ((int16_t)half(c, p) == x && (int16_t)half(c, p + 2) == z) return true;
    return false;
}

static TouchTarget look(Field *f, int face) {
    int x = f->x + step[face][0], z = f->z + step[face][1];
    TouchTarget t = {.key = 1, .face = face, .x = x, .z = z};
    unsigned tile = cell(f, x, z), b = behavior(f, tile);
    unsigned ground = tile >> 12, elevation = ground ? f->elevation : 0;
    if (objectAt(f, x, z, elevation, &t)) return t;
    if (b == 0x80 && objectAt(f, x + step[face][0], z + step[face][1], elevation, &t)) return t;
    if (panelAt(f, x, z, elevation, face, b, &t)) return t;
    t.kind = tileKind(b, face, elevation == ground);
    if (t.kind != TouchNothing) return t;
    bool surfing = byte(f->c, avatar) & 8;
    if (!surfing && surfable(b) && f->elevation == 3 && !(tile & 0xc00) && ground && ground != 3
        && ground != 15 && flag(f, badge + 4) && knows(f, 57)) t.kind = TouchSurf;
    else if (b == 0x13)
        t.kind = surfing && face == 2 && flag(f, badge + 7) && knows(f, 127) ? TouchClimb : TouchCheck;
    else if (face == 2 && (b == 0x60 || b == 0x69) && warpAt(f, x, z)) {
        t.kind = TouchEnter;
        t.key = 64;
    }
    return t;
}

bool touchPassage(int face) {
    Field f;
    if (face < 1 || face > 4 || !begin(&f)) return false;
    int x = f.x + step[face][0], z = f.z + step[face][1];
    unsigned under = behavior(&f, cell(&f, f.x, f.z)), b = behavior(&f, cell(&f, x, z));
    static const uint8_t jump[5] = {0, 0x3b, 0x3a, 0x39, 0x38};
    static const uint8_t mat[5] = {0, 0x65, 0x64, 0x63, 0x62};
    if (b == jump[face]) return true;
    if (face == 1 && under == 0x1c && half(f.c, f.save + 4) == ShoalEntrance)
      return warpAt(&f, f.x, f.z);
    if (under == mat[face] || (face == 1 && under == 0x6d)) return warpAt(&f, f.x, f.z);
    TouchTarget t = {0};
    return flag(&f, strengthOn) && objectAt(&f, x, z, f.elevation, &t) && t.object
        && !(cell(&f, x + step[face][0], z + step[face][1]) & 0xc00) && ({
            unsigned graphic = 0;
            for (unsigned i = 0; i < 16; i++) {
                unsigned o = objects + 36*i;
                if ((byte(f.c, o) & 1) && (int)byte(f.c, o + 8) == t.object) graphic = byte(f.c, o + 5);
            }
            graphic == 87;
        });
}

bool touchFieldRead(TouchField *out) {
    Field f;
    if (!out || !begin(&f)) return false;
    const GameReadPort *c = f.c;
    unsigned state = byte(c, avatar), b = behavior(&f, cell(&f, f.x, f.z));
    *out = (TouchField){
        .x = f.x, .z = f.z,
        .face = byte(c, f.hero + 24) & 15, .still = byte(c, avatar + 3) != 1,
        .mach = state & 2, .acro = state & 4, .surfing = state & 8, .underwater = state & 16,
        .shoes = flag(&f, dash), .registered = half(c, f.save + 0x496),
    };
    if (out->registered >= 377) out->registered = 0;
    for (int face = 1; face <= 4; face++) out->around[face - 1] = look(&f, face);
    if (flag(&f, badge + 6)) {
        bool below = byte(c, header + 23) == 5;
        if (below && b != 0x19 && b != 0x2a)
            out->here = (TouchTarget){TouchSurface, 2, 0, f.x, f.z, 0};
        else if (!below && (b == 0x11 || b == 0x12 || b == 0x14))
            out->here = (TouchTarget){knows(&f, 291) ? TouchDive : TouchCheck, 1, 0, f.x, f.z, 0};
    }
    return true;
}
