#include "GameRead.h"
#include "EmeraldVersion.h"
#include "AshField.h"
#include <string.h>

static unsigned byte(const GameReadPort *c, unsigned p) { return c->byte(p); }
static unsigned half(const GameReadPort *c, unsigned p) { return c->half(p); }
static unsigned word(const GameReadPort *c, unsigned p) { return c->word(p); }

static unsigned cell(const GameReadPort *c, unsigned x, unsigned z) {
    return half(c, 0x02032318 + 2*((z+7)*115 + x+7));
}

static bool hasSack(const GameReadPort *c, unsigned save, unsigned player) {
    unsigned mask = half(c, player+0xac);
    for (unsigned i = 0; i < 30; ++i) {
        unsigned p = save+0x5d8+4*i;
        if (half(c, p) == 270 && (half(c, p+2) ^ mask) == 1) return true;
    }
    return false;
}

// The two 24.104 warps exist even on solid cliffs. VAR_ABNORMAL_WEATHER_LOCATION
// 1..8 actually selects sites on 114, 115, 116 and 118. Require the live
// passable MB_NON_ANIMATED_DOOR and its matching wall, never a weather flag.
static bool entrance(unsigned top, unsigned bottom) {
    if ((bottom & 0xc00) || !(top & 0xc00)) return false;
    switch (bottom & 1023) {
    case 0x0a7: case 0x261: case 0x34f:
        return (top & 1023) + 8 == (bottom & 1023);
    default: return false;
    }
}

// FLDEFF_ASH changes the tile several ticks after committing the step (and
// crediting the sack). Ignore tall-grass overlays and hidden trainers' puffs.
static bool shedding(const GameReadPort *c, unsigned x, unsigned z) {
    for (unsigned p = 0x02020630; p < 0x02020630+64*68; p += 68) {
        if (word(c, p+28) == 0x08155461 && (byte(c, p+62) & 5) == 1 &&
            half(c, p+46) == 2 && half(c, p+48) == x+7 && half(c, p+50) == z+7 &&
            half(c, p+52) == AshGreen) return true;
    }
    return false;
}

static void stride(const GameReadPort *c, AshFieldState *s) {
    if (byte(c, 0x03000f2c) || (byte(c, 0x02037590) & 31) != 1) return;
    // The object can retain Route 111's creation map after a connection.
    // Bind by the player flag, local ID, sprite backlink and saved coords.
    for (unsigned i = 0; i < 16; ++i) {
        unsigned o = 0x02037350 + 36*i;
        if (!(byte(c, o) & 1) || !(byte(c, o+2) & 1) || byte(c, o+8) != 255) continue;
        unsigned slot = byte(c, o+4), action = byte(c, o+28);
        if (slot >= 64 || (byte(c, o+1) & 32) ||
            !((action >= 8 && action <= 11) || (action >= 53 && action <= 56)) ||
            half(c, o+16) != s->x+7 || half(c, o+18) != s->z+7) return;
        unsigned sprite = 0x02020630 + 68*slot;
        if ((byte(c, sprite+62) & 5) != 1 || half(c, sprite+46) != i) return;
        // On the last tick of a run the previous coordinate already
        // equals the destination. The same ash sprite is still visible.
        s->shedding = s->tile == AshGreen && shedding(c, s->x, s->z);
        int dx = s->x + 7 - (int)half(c, o+20), dz = s->z + 7 - (int)half(c, o+22);
        if (!((dx == 0 && (dz == -1 || dz == 1)) ||
              (dz == 0 && (dx == -1 || dx == 1)))) return;
        s->dx = dx;
        s->dz = dz;
        return;
    }
}

bool ashFieldRead(AshFieldState *out, uint32_t green[AshPatchCount]) {
    const GameReadPort *c = gameReadFrame();
    if (!c || !out || !green || word(c, 0x030022c4) != 0x08085e5d ||
        !emeraldHeaderIsBPEE0(c) ||
        word(c, 0x02037318) != 0x083fa5c4 || word(c, 0x0203731c) != 0x08529e54)
        return false;
    unsigned save = word(c, 0x03005d8c), player = word(c, 0x03005d90);
    if ((save & 3) || save < 0x02000000 || save > 0x02040000-0x142e ||
        (player & 3) || player < 0x02000000 || player > 0x02040000-0xb0 ||
        half(c, save+4) != AshFieldMap || half(c, save+0x32) != 29) return false;
    unsigned x = half(c, save), z = half(c, save+2);
    if (x >= 100 || z >= 20) return false;

    // Read the authored footprint from the cartridge. Only the padded
    // running grid says what survived a battle, map load or cold Continue.
    uint32_t mask[AshPatchCount] = {0};
    unsigned sites = 0;
    for (unsigned j = 2; j <= 14; ++j) for (unsigned i = 19; i <= 84; ++i) {
        if (half(c, 0x083f9624 + 2*(j*100+i)) != (0x3000 | AshCovered)) continue;
        ++sites;
        unsigned t = cell(c, i, j);
        if (t == (0x3000 | AshGreen)) mask[j/5*20+i/5] |= 1u << (j%5*5+i%5);
        else if (t != (0x3000 | AshCovered)) return false;
    }
    if (sites != 270) return false;
    AshFieldState s = {
        .tick = word(c, 0x030022e0), .count = half(c, save+0x139c+2*0x48),
        .x = x, .z = z, .tile = cell(c, x, z) & 1023,
        .west = cell(c, 41, 12), .east = cell(c, 88, 5),
        .weather = byte(c, save+0x2e), .sack = hasSack(c, save, player)
    };
    bool west = entrance(cell(c, 41, 11), s.west);
    bool east = entrance(cell(c, 88, 4), s.east);
    if (west != east) s.cave = west ? AshWest : AshEast;
    stride(c, &s);
    if (!(mask[z/5*20+x/5] & (1u << (z%5*5+x%5)))) s.shedding = false;
    *out = s;
    memcpy(green, mask, sizeof(mask));
    return true;
}
