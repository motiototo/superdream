#pragma once
#include "GameRead.h"
#include "EmeraldVersion.h"

// BPEE keeps the entrance and inner room event headers at both tides.
// The two unused map numbers supply the mounted high-water meshes only.
enum {
  ShoalEntrance = 0x2e18,
  ShoalInner = 0x2f18,
  ShoalStairs = 0x3018,
  ShoalLower = 0x3118,
  ShoalHighEntrance = 0x3218,
  ShoalHighInner = 0x3318
};

static inline int shoalScene(int map) {
  return map == ShoalEntrance ? ShoalHighEntrance
         : map == ShoalInner  ? ShoalHighInner
                              : map;
}

typedef struct {
  int x, z;
  bool shell;
} ShoalDeposit;

// On-load scripts set 358/359, and the successful item scripts restore
// 35a/35b. Inspect the connected grid, not elapsed hours or inventory.
static inline bool shoalTile(unsigned tile) {
  return (tile & 0x3ff) == 0x358 || (tile & 0x3ff) == 0x359;
}

static inline bool shoalRoom(int map) {
  return map == ShoalInner || map == ShoalStairs || map == ShoalLower;
}

static inline int shoalRead(int map, ShoalDeposit out[6]) {
  if (!shoalRoom(map))
    return 0;
  const GameReadPort *g = gameReadFrame();
  if (!g || !g->advanced || !emeraldCrcIsEN0(g))
    return 0;
  unsigned save = g->word(0x03005d8c);
  if (save < 0x02000000 || save > 0x02040000 - 6 || g->half(save + 4) != map)
    return 0;
  unsigned events = g->word(0x0203731c), layout = g->word(0x02037318);
  if (events < 0x08000000 || events > 0x08ffffec || layout < 0x08000000 ||
      layout > 0x08ffffe8)
    return 0;
  unsigned n = g->byte(events + 3), p = g->word(events + 16);
  unsigned w = g->word(layout), h = g->word(layout + 4);
  if (n > 6 || p < 0x08000000 || p > 0x09000000 - n * 12 || w > 46 || h > 38)
    return 0;
  int count = 0;
  for (unsigned i = 0; i < n; i++, p += 12) {
    unsigned x = g->half(p), z = g->half(p + 2);
    if (x >= w || z >= h || g->byte(p + 5))
      continue;
    unsigned tile = g->half(0x02032318 + 2 * ((z + 7) * (w + 15) + x + 7));
    if (shoalTile(tile))
      out[count++] = (ShoalDeposit){x, z, (tile & 0x3ff) == 0x359};
  }
  return count;
}
