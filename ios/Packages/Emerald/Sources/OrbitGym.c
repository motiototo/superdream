#include "GameRead.h"
#include "EmeraldVersion.h"
#include "OrbitGym.h"
#include <string.h>

enum {
    layout = 0x0842cdb4, events = 0x08532964, mapHeader = 0x02037318,
    destination = 0x020322e4, grid = 0x02032318, paletteFade = 0x02037fd4,
    fieldCB = 0x08085e5d, switchScript = 0x08220c67, returnScript = 0x08220af1,
    width = 26, height = 36
};

static unsigned tile(const GameReadPort *c, unsigned x, unsigned z) {
    return c->half(grid + 2 * ((z + 7) * (width + 15) + x + 7)) & 1023;
}

// Each bank starts with four arrows (SW, NW, NE, SE), followed by one
// or two appearances of the matching switch. Both blue buttons drive the
// same group. The metatile under a held switch never changes collision.
static unsigned bank(unsigned t, bool button) {
    if (t < 0x250 || t > 0x274) return 0;
    unsigned index = (t - 0x250) / 8;
    unsigned part = t & 7;
    if (button ? !(part == 4 || t == 0x25d || t == 0x26d) : part > 3) return 0;
    return index + 1;
}

static void readSwitch(const GameReadPort *c, unsigned script, OrbitGymState *s) {
    unsigned color = bank(tile(c, s->x, s->z), true);
    if (!color) return;
    // BPEE's five consecutive 22-byte scripts yield at waitse, then
    // waitmovement twice (the translation and the final change of facing).
    switch (script - (switchScript + 22 * (color - 1))) {
    case 4:  s->phase = OrbitPress; break;
    case 16: s->phase = OrbitSlide; s->travel = 16; break;
    case 20: s->phase = OrbitTurn; s->travel = 16; break;
    default: return;
    }
    s->bank = color;
}

static bool at(const GameReadPort *c, unsigned event, unsigned x, unsigned z) {
    return c->half(event) == x && c->half(event + 2) == z;
}

// Use the actual destination warp, including the coordinate warp from
// behind the twins. The two exterior exits share the same fade callback.
// Menus, battle returns and a stationary player on a pad are not transfers.
static void readWarp(const GameReadPort *c, unsigned save, unsigned script, OrbitGymState *s) {
    bool leaving = false, arriving = false;
    for (unsigned i = 0; i < 16; ++i) {
        unsigned t = 0x03005e00 + 40*i;
        if (c->byte(t + 4) != 1) continue;
        unsigned fn = c->word(t);
        leaving |= fn == 0x080afa0d;
        arriving |= fn == 0x080af611;
    }
    if (leaving == arriving || c->half(destination) != OrbitGymMap) return;
    unsigned index = c->byte(destination + 2);
    unsigned x, z, u, v;
    if (index == 255) {
        if (!at(c, destination + 4, 7, 30) ||
            (leaving && script != returnScript + 9 && script != returnScript + 10)) return;
        x = 21; z = 6; u = 7; v = 30;
    } else {
        if (index < 2 || index >= 14) return;
        unsigned warps = c->word(events + 8);
        unsigned target = warps + index * 8;
        unsigned sourceID = c->byte(target + 5);
        if (sourceID < 2 || sourceID >= 14) return;
        unsigned source = warps + sourceID * 8;
        if (c->byte(source + 5) != index ||
            c->half(source + 6) != 0x0e00 ||
            c->half(target + 6) != 0x0e00) return;
        x = c->half(source);
        z = c->half(source + 2);
        u = c->half(target);
        v = c->half(target + 2);
    }
    if (leaving ? (s->x != x || s->z != z)
                : (s->x != u || s->z != v || c->byte(save + 6) != index)) return;

    // BPEE blends alternate halves of the palette on successive VBlanks.
    // Reading the coefficient alone produces a visible two-frame staircase.
    unsigned mix = (c->half(paletteFade + 4) >> 6) & 31;
    unsigned flags = c->byte(paletteFade + 10);
    if (mix > 16) return;
    int frame = leaving ? (int)mix - 2 : 15 - (int)mix;
    if (flags & 4) ++frame;
    if ((flags & 2) || !(c->byte(paletteFade + 7) & 128)) frame = 16;
    s->fade = frame < 0 ? 0 : frame;
    s->warp = leaving ? OrbitDepart : OrbitArrive;
    s->fromX = x; s->fromZ = z;
    s->toX = u; s->toZ = v;
}

static bool readTemplates(const GameReadPort *c, unsigned save, OrbitGymPiece *pieces) {
    for (unsigned i = 0; i < OrbitGymCount; ++i) {
        unsigned t = save + 0xc70 + 24*i;
        unsigned x = c->half(t + 4), z = c->half(t + 6);
        if (c->byte(t) != i + 1 || x >= width || z >= height) return false;
        unsigned movement = c->byte(t + 9);
        static const uint8_t facing[] = {2, 1, 3, 4};
        OrbitGymPiece *p = pieces + i;
        p->graphic = c->byte(t + 1);
        p->x = p->prevX = x;
        p->z = p->prevZ = z;
        p->face = movement >= 7 && movement <= 10 ? facing[movement - 7] : 1;
        p->action = 255;
        p->step = 16;
        p->trainer = c->byte(t + 12) == 1;
        if (p->trainer) {
            unsigned script = c->word(t + 16);
            if (script < 0x08220afd || script > 0x08220bfa ||
                c->byte(script) != 0x5c) return false;
            // Bytecode operands can be odd-aligned. A GBA halfword load
            // there rotates the preceding byte into the trainer number.
            unsigned flag = 0x500 + c->byte(script + 2)
                            + (c->byte(script + 3) << 8);
            if (flag >= 0x900) return false;
            p->defeated = (c->byte(save + 0x1270 + flag / 8) >> (flag % 8)) & 1;
        }
    }
    return true;
}

static bool readObjects(const GameReadPort *c, OrbitGymState *s, OrbitGymPiece *pieces) {
    bool avatar = false;
    for (unsigned i = 0; i < 16; ++i) {
        unsigned o = 0x02037350 + 36*i;
        if (!(c->byte(o) & 1)) continue;
        unsigned id = c->byte(o + 8), slot = c->byte(o + 4);
        if (slot >= 64 || c->byte(o + 9) || c->byte(o + 10) != OrbitGymMap)
            return false;
        unsigned sprite = 0x02020630 + 68*slot;
        if (!(c->byte(sprite + 62) & 1) || c->half(sprite + 46) != i)
            return false;
        unsigned x = c->half(o + 16) - 7, z = c->half(o + 18) - 7;
        if (id == 255) {
            avatar = (c->byte(o + 2) & 1) && x == s->x && z == s->z;
            continue;
        }
        if (!id || id > OrbitGymCount || x >= width || z >= height) return false;
        OrbitGymPiece *p = &pieces[id - 1];
        if (p->live || p->graphic != c->byte(o + 5)) return false;
        p->live = true;
        p->hidden = (c->byte(o + 1) & 32) != 0;
        p->face = c->byte(o + 24) & 15;
        p->action = c->byte(o + 28);
        p->x = x; p->z = z;
        unsigned a = c->half(o + 20) - 7, b = c->half(o + 22) - 7;
        if (a >= width || b >= height) return false;
        p->prevX = a; p->prevZ = b;
        int dx = (int)x - (int)a, dz = (int)z - (int)b;
        if (dx || dz) {
            if (dx*dx + dz*dz != 1) return false;
            int px = (int)c->half(sprite + 32) - 8;
            int pz = c->half(sprite + 34);
            p->step = (px*dx + pz*dz) & 15;
        }
        if (s->phase == OrbitSlide && bank(tile(c, x, z), false) == s->bank) {
            // The action first locks the facing (148), then slides 16
            // pixels and unlocks (149). The template is already ahead.
            if (p->action == 148) s->travel = 0;
            else if (p->action >= 8 && p->action <= 11) s->travel = p->step;
        }
    }
    return avatar;
}

bool orbitGymRead(OrbitGymState *state, OrbitGymPiece pieces[OrbitGymCount]) {
    const GameReadPort *c = gameReadFrame();
    if (!state || !pieces || !c || !emeraldHeaderIsBPEE0(c) || c->word(0x030022c4) != fieldCB ||
        c->word(mapHeader) != layout || c->word(mapHeader + 4) != events ||
        c->word(events) != 0x02090e24) return false;
    unsigned save = c->word(0x03005d8c);
    if ((save & 3) || save < 0x02000000 || save > 0x02040000 - 0x139c ||
        c->half(save + 4) != OrbitGymMap || c->half(save + 0x32) != 108)
        return false;
    unsigned x = c->half(save), z = c->half(save + 2);
    if (x >= width || z >= height) return false;
    OrbitGymState s = {.tick = c->word(0x030022e0), .x = x, .z = z};
    if (c->byte(0x03000f2c)) {
        unsigned script = c->word(0x03000e48);
        readSwitch(c, script, &s);
        readWarp(c, save, script, &s);
    }
    OrbitGymPiece sample[OrbitGymCount] = {0};
    if (!readTemplates(c, save, sample) || !readObjects(c, &s, sample)) return false;
    for (unsigned i = 0; i < OrbitGymCount; ++i) {
        OrbitGymPiece *p = &sample[i];
        unsigned t = tile(c, p->x, p->z);
        p->bank = bank(t, false);
        // A wider camera can see a second island outside the sixteen OBJ
        // slots. Its template already contains the END of the same slide.
        // Invert that one arrow for the visual origin only. No pathfinding.
        if (!p->live && s.phase == OrbitSlide && p->bank == s.bank && s.travel < 16) {
            static const int dx[] = {0, 1, 0, -1}, dz[] = {-1, 0, 1, 0};
            p->prevX = p->x + dx[t & 3];
            p->prevZ = p->z + dz[t & 3];
            p->step = s.travel;
        }
    }
    *state = s;
    memcpy(pieces, sample, sizeof(sample));
    return true;
}
