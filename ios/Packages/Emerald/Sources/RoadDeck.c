#include "GameRead.h"
#include "EmeraldVersion.h"
#include "RoadDeck.h"
#include <string.h>

enum {
    layout = 0x083f5744, events = 0x085291dc, grid = 0x02032318,
    width = 40, height = 100, objects = 0x02037350
};

static uint16_t cell(const GameReadPort *c, int x, int z) {
    if ((unsigned)x >= width || (unsigned)z >= height) return 0;
    return c->half(grid + 2*((z+7)*(width+15)+x+7));
}

bool roadDeckRead(RoadDeckLevel *out) {
    const GameReadPort *c = gameReadFrame();
    if (!out || !c || !emeraldHeaderIsBPEE0(c) || c->word(0x030022c4) != 0x08085e5d)
        return false;
    unsigned save = c->word(0x03005d8c);
    if ((save & 3) || save < 0x02000000 || save > 0x02040000-0x1270 ||
        c->half(save+4) != RoadDeckMap || c->half(save+0x32) != 26 ||
        c->word(0x02037318) != layout || c->word(0x0203731c) != events ||
        c->byte(events) != RoadDeckCount-1)
        return false;

    RoadDeckLevel levels[RoadDeckCount] = {0};
    // Match Emerald.c's far actors by event ID, never by a graphics ID or
    // a sprite slot. Only townActors decides which poses are actually drawn.
    for (unsigned i = 0; i < RoadDeckCount-1; ++i) {
        unsigned p = save + 0xc70 + 24*i, id = c->byte(p);
        if (!id || id > 8) continue;
        uint8_t level = c->byte(p+8) & 15;
        uint16_t tile = cell(c, c->half(p+4), c->half(p+6));
        levels[id] = (RoadDeckLevel){tile, tile, level, level, false};
    }
    for (unsigned i = 0; i < 16; ++i) {
        unsigned o = objects + 36*i;
        if (!(c->byte(o) & 1)) continue;
        unsigned slot = c->byte(o+4), id = c->byte(o+8);
        if (slot >= 64 || !id) continue;
        if (id == 255) {
            // An avatar can still carry the map number of the last warp
            // after a seamless connection. Its player flag is authoritative.
            if (!(c->byte(o+2) & 1) || (c->byte(o+1) & 32) ||
                (c->byte(0x02020630 + 68*slot + 62) & 4)) return false;
            id = 0;
        } else if (id >= RoadDeckCount || c->byte(o+9) != 25 || c->byte(o+10)) {
            continue;
        }
        // +16 is the committed destination even on pixel one. On F the
        // object retains its own floor. On the stair (0) the high nibble
        // retains the approach floor, including after a mid-step restore.
        unsigned pair = c->byte(o+11);
        uint16_t from = cell(c, c->half(o+20)-7, c->half(o+22)-7);
        uint16_t to = cell(c, c->half(o+16)-7, c->half(o+18)-7);
        levels[id] = (RoadDeckLevel){from, to, pair & 15, pair >> 4, true};
    }
    if (!levels[0].live) return false;
    memcpy(out, levels, sizeof levels);
    return true;
}
