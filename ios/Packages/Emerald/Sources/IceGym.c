#include "GameRead.h"
#include "EmeraldVersion.h"
#include "Game.h"
#include "IceGym.h"
#include "MirageTower.h"
#include <string.h>

static unsigned byte(const GameReadPort *c, unsigned p) { return c->byte(p); }
static unsigned half(const GameReadPort *c, unsigned p) { return c->half(p); }
static unsigned word(const GameReadPort *c, unsigned p) { return c->word(p); }
enum {
    script = 0x03000e48, pauseTicks = 0x020375c8, palette = 0x02037fd4,
    nextWarp = 0x020322e4, grid = 0x02032318
};

static unsigned tile(const GameReadPort *c, unsigned width, unsigned x, unsigned z) {
    return half(c,grid+2*((z+7)*(width+15)+x+7)) & 1023;
}

// Only the walkable ice and three pairs of waterfall/stair tiles are dynamic.
// In particular 0x216 is a boulder, despite sharing the ice's glacial edge.
static bool readFloor(const GameReadPort *c, IceGymState *s, IceGymCell *cells) {
    if (s->map == IceGymMap) {
        unsigned ice = 0;
        for (unsigned z = 4; z <= 19; ++z) for (unsigned x = 3; x <= 13; ++x) {
            unsigned kind, t = tile(c,17,x,z);
            switch (t) {
            case 0x20d: case 0x215: kind = IceSheet; break;
            case 0x20e: kind = IceBroken; break;
            case 0x206: kind = IceHole; break;
            case 0x20f: case 0x207:
                if (x != 8 || !(z == 4 || z == 5 || z == 10 || z == 11 ||
                                z == 15 || z == 16)) return false;
                kind = t == 0x207 ? IceStair : IceChute;
                break;
            default: continue;
            }
            if (s->count >= IceCellLimit) return false;
            if (kind <= IceHole) ++ice;
            cells[s->count++] = (IceGymCell){x,z,kind};
        }
        return s->count == 70 && ice == 64;
    }
    if (mirageFloor(s->map))
      return mirageCells(c, s, cells);
    if (s->map == IcePillar) {
        for (unsigned z = 0; z < 14; ++z) for (unsigned x = 0; x < 14; ++x) {
            unsigned t = tile(c,14,x,z);
            if (t != 0x236 && t != 0x237) continue;
            if (s->count >= IceCellLimit) return false;
            cells[s->count++] = (IceGymCell){x,z,t == 0x236 ? IceStone : IceShaft};
        }
    }
    return true;
}

static bool transfer(const GameReadPort *c, const IceGymState *s, unsigned to) {
    return half(c,nextWarp) == to && byte(c,nextWarp+2) == 255 &&
           half(c,nextWarp+4) == s->x && half(c,nextWarp+6) == s->z;
}

static unsigned task(const GameReadPort *c, unsigned callback) {
    for (unsigned i = 0; i < 16; ++i) {
        unsigned p = 0x03005e00+40*i;
        if (byte(c,p+4) == 1 && word(c,p) == callback) return p+8;
    }
    return 0;
}

// Read the script's own clock so a mid-fall restore has the same height.
// Mirage Tower shares Sky Pillar's script and the same landing task.
static void readScript(const GameReadPort *c, IceGymState *s) {
    if (!gameLocked()) return;
    unsigned pc = word(c,script), timer = half(c,pauseTicks);
    bool gym = s->map == IceGymMap;
    if (gym && s->x == 8) {
        unsigned end = s->z == 17 ? 0x08224ef5 : s->z == 12 ? 0x08224f09 :
                       s->z == 6 ? 0x08224f1d : 0;
        if (end && timer <= 40 && (pc == end || pc == end+11)) {
            s->phase = IceUnlock;
            s->progress = 40-timer;
            return;
        }
    }
    bool tower = mirageFloor(s->map);
    unsigned under = tile(c, tower ? 21 : gym ? 17 : 14, s->x, s->z);
    unsigned hole = gym || tower ? 0x206 : 0x237;
    unsigned cracked = tower ? 0x22f : gym ? 0x20e : 0x236;
    if (under != hole && under != cracked)
      return;
    unsigned below = tower ? s->map - 256 : gym ? IceGymBelow : IcePillarBelow;
    unsigned start = gym ? 0x08224f2a : 0x082a8338;
    switch (pc - start) {
    case 0:
        s->phase = IceFracture;
        return;
    case 3:
        if (timer > 20) return;
        s->phase = IceGive;
        s->progress = 20-timer;
        return;
    case 13:
        s->phase = IcePlunge;
        return;
    case 19:
        if (timer > 60) return;
        s->phase = IcePlunge;
        s->progress = 63-timer;
        return;
    case 22: case 23:
      if (!transfer(c, s, below) || !task(c, 0x080afa0d))
        return;
      s->phase = IceCover;
      s->fade = (half(c, palette + 4) >> 6) & 31;
      return;
    }
}

static bool landing(const GameReadPort *c, IceGymState *s, unsigned sprite) {
    if (!gameLocked() || !transfer(c,s,s->map)) return false;
    unsigned p = task(c,0x080b6b95);
    if (!p) return false;
    switch (half(c,p)) {
    case 0: case 1: case 2:
        s->phase = IceReveal;
        s->fade = (half(c,palette+4) >> 6) & 31;
        return s->fade <= 16;
    case 3: {
        int height = -(int16_t)half(c,sprite+38);
        if (height < 0 || height > 88) return false;
        s->phase = IceDescent;
        s->progress = 88-height;
        return true;
    }
    case 4:
        s->phase = IceImpact;
        return true;
    case 5: case 6:
        if (half(c,p+4) > 12) return false;
        s->phase = IceImpact;
        s->progress = half(c,p+4);
        return true;
    default: return false;
    }
}

bool iceGymRead(IceGymState *out, IceGymCell cells[IceCellLimit]) {
    const GameReadPort *c = gameReadFrame();
    if (!c || !out || !cells) return false;
    int id = regionMap();
    if (id != IceGymMap && id != IceGymBelow && id != IcePillar &&
        id != IcePillarBelow && id != MirageFirst && !mirageFloor(id))
      return false;
    unsigned save = word(c,0x03005d8c), layout = word(c,0x02037318);
    if (!emeraldHeaderIsBPEE0(c) ||
        (save & 3) || save < 0x02000000 || save > 0x02040000-52) return false;
    unsigned x = half(c,save), z = half(c,save+2);
    bool tower = id == MirageFirst || mirageFloor(id);
    unsigned width = tower                                  ? 21
                     : id == IceGymMap || id == IceGymBelow ? 17
                                                            : 14;
    if (word(c, layout) != width ||
        word(c, layout + 4) != (tower         ? 17
                                : width == 17 ? 26
                                              : 14) ||
        x >= width || z >= word(c, layout + 4))
      return false;
    IceGymState s = {.tick=word(c,0x030022e0), .map=id, .x=x, .z=z};
    unsigned sprite = 0;
    for (unsigned i = 0; i < 16; ++i) {
        unsigned o = 0x02037350+36*i;
        if (!(byte(c,o)&1) || byte(c,o+8) != 255 || !(byte(c,o+2)&1)) continue;
        unsigned slot = byte(c,o+4);
        if (slot >= 64 || byte(c,o+9) != (id>>8) || byte(c,o+10) != (id&255) ||
            half(c,o+16) != x+7 || half(c,o+18) != z+7) return false;
        sprite = 0x02020630+68*slot;
        if (!(byte(c,sprite+62)&1) || half(c,sprite+46) != i) return false;
        s.graphic = byte(c,o+5);
        s.face = byte(c,o+24)&15;
        break;
    }
    if (!sprite) return false;
    if (id == IceGymBelow || id == IcePillarBelow || id == MirageFirst ||
        (id == MirageSecond && task(c, 0x080b6b95))) {
      if (!landing(c, &s, sprite))
        return false;
    } else
      readScript(c, &s);
    IceGymCell panel[IceCellLimit];
    if (s.fade > 16 || !readFloor(c,&s,panel)) return false;
    *out = s;
    memcpy(cells,panel,s.count*sizeof(*cells));
    return true;
}
