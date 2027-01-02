// English Emerald, BPEE revision 0. Follow the field's own Flash command.
// Battle results, trainer IDs and the badge flag all change at different times.
#include "GameRead.h"
#include "EmeraldVersion.h"
#include "DojoLight.h"

enum {
    radiusTable = 0x0854fe64, scriptStatus = 0x03000e38, scriptPC = 0x03000e48,
    afterBattle = 0x08271455, firstReveal = 0x081fc720, lastReveal = 0x081fc762,
    useFlash = 0x082926f8, tasks = 0x03005e00, flashTask = 0x080afe09,
    dungeonHeaders = 0x08486118, mapHeader = 0x02037318
};

// In BPEE all requiresFlash headers are in group 24 (108 entries).
// The entrance floors share their section and map type with the dark ones.
static unsigned darkHeader(const GameReadPort *c, unsigned map) {
    unsigned number = map >> 8;
    if (!c || (map & 255) != 24 || number >= 108) return 0;
    unsigned header = c->word(dungeonHeaders + 4 * number);
    if ((header & 3) || header < 0x08000000 || header > 0x09000000 - 28) return 0;
    return c->byte(header + 21) == 1 ? header : 0;
}

bool dojoLightRequired(int map) {
    return map == DojoLightMap || darkHeader(gameReadFrame(), map) != 0;
}

static bool installed(const GameReadPort *c, unsigned map, unsigned layout) {
    if (map == DojoLightMap)
        return layout == 65 && c->word(mapHeader) == 0x08427620;

    unsigned header = darkHeader(c, map);
    return header && c->byte(mapHeader + 21) == 1 &&
           layout == c->half(header + 18) && layout == c->half(mapHeader + 18) &&
           c->word(mapHeader) == c->word(header) &&
           c->word(mapHeader + 4) == c->word(header + 4);
}

// Only this narrow part of the locked script may stand in for a RegionScript
// frame. A visible BG0 window always retains the normal UI/fallback decision.
static bool clearField(const GameReadPort *c) {
    if ((c->half(0x04000000) & 0x180) != 0x100 ||
        c->half(0x04000008) != 0x1f08) return false;
    for (unsigned y = 0; y < 20; ++y)
        for (unsigned x = 0; x < 30; x += 2)
            if (c->word(0x0600f800 + y * 64 + x * 2) & 0x03ff03ff) return false;
    return true;
}

static bool reveal(const GameReadPort *c, DojoLightState *s) {
    unsigned pc = c->word(scriptPC);
    unsigned status = c->byte(scriptStatus);
    if (s->map == DojoLightMap) {
        // One locked frame between the return fade and resuming the trainer script.
        if (pc == afterBattle) return status == 0;
        // Seven branches, 11 bytes apart. The operand also handles skipped students.
        if (pc < firstReveal || pc > lastReveal || (pc - firstReveal) % 11) return false;
    } else {
        // The party menu and field-move cut-in retain their own presentation.
        // HM05 then runs setflashradius 1, never the Gym's full-room reveal.
        if (pc != useFlash + 2) return false;
    }
    if (c->byte(pc - 2) != 0x9a) return false;
    unsigned next = c->byte(pc - 1);
    if (next >= (unsigned)s->level || (s->map != DojoLightMap && next != 1)) return false;
    unsigned end = c->half(radiusTable + next * 2);
    if (end <= s->radiusPixels || end > DojoLightClear) return false;

    // The task has gone away one frame before the script commits flashLevel.
    if (status == 0) {
        s->radiusPixels = end;
        return true;
    }
    if (status != 1) return false;
    for (unsigned task = tasks; task < tasks + 16 * 40; task += 40) {
        if (c->byte(task + 4) != 1 || c->word(task) != flashTask) continue;
        unsigned phase = c->half(task + 8);
        unsigned cursor = c->half(task + 14);
        if (c->half(task + 10) != 120 || c->half(task + 12) != 80 ||
            c->half(task + 16) != end || c->half(task + 18) != 1 ||
            c->half(task + 20) != (next == 0)) return false;
        // Two scanline buffers per pixel. Phase 0 already points at the next
        // pixel. Phase 2 stops DMA after the leader's full-room reveal.
        if (phase == 2 && !next && cursor == end + 1) {
            s->radiusPixels = end;
        } else {
            float radius = cursor - (phase == 0 ? .5f : 0.f);
            if (phase > 1 || radius < s->radiusPixels || radius > end) return false;
            s->radiusPixels = radius;
        }
        return true;
    }
    return false;
}

bool dojoLightRead(DojoLightState *out) {
    const GameReadPort *c = gameReadFrame();
    if (!out || !c || c->word(0x030022c4) != 0x08085e5d ||
        !emeraldHeaderIsBPEE0(c)) return false;
    unsigned save = c->word(0x03005d8c);
    // A warp can publish the saved map before installing the corresponding grid.
    if ((save & 3) || save < 0x02000000 || save > 0x02040000 - 0x34) return false;
    unsigned map = c->half(save + 4);
    if (!installed(c, map, c->half(save + 0x32))) return false;
    unsigned level = c->byte(save + 0x30);
    if (level > 7) return false;
    unsigned radius = c->half(radiusTable + level * 2);
    if (level ? (radius < 24 || radius > 72) : radius != DojoLightClear) return false;
    DojoLightState s = { .level = (int)level, .radiusPixels = radius, .map = map };
    if (level && c->byte(0x03000f2c) == 1)
        s.revealing = reveal(c, &s) && clearField(c);
    *out = s;
    return true;
}
